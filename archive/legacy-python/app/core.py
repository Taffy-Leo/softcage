# -*- coding: utf-8 -*-
"""SoftBox 核心：应用库 / 启动 / 隐藏 / 重置 / 导出导入 / 缓存统计。

A 阶段（管理壳）：UI 级隐藏、目录管理、备份恢复；不依赖内核驱动。
"""
import json
import os
import shutil
import subprocess
import threading
import time
import uuid
import zipfile
from pathlib import Path

BASE = Path(__file__).resolve().parent.parent
DATA = BASE / "data"
APPS = DATA / "apps"
BACKUPS = DATA / "backups"
LIB = DATA / "library.json"
SETTINGS = DATA / "settings.json"

for _p in (DATA, APPS, BACKUPS):
    _p.mkdir(parents=True, exist_ok=True)

_lock = threading.Lock()


def _now():
    return int(time.time())


def _ts(ts):
    if not ts:
        return ""
    return time.strftime("%Y-%m-%d %H:%M", time.localtime(ts))


def load_settings():
    if SETTINGS.exists():
        try:
            return json.loads(SETTINGS.read_text(encoding="utf-8"))
        except Exception:
            pass
    s = {
        "cacheDir": str(APPS),
        "support": "Win10 19045+ / Win11 23H2+（A 阶段：管理壳，系统级虚拟化在 B 阶段接入）",
    }
    save_settings(s)
    return s


def save_settings(s):
    SETTINGS.write_text(json.dumps(s, ensure_ascii=False, indent=2), encoding="utf-8")


def load_apps():
    if LIB.exists():
        try:
            return json.loads(LIB.read_text(encoding="utf-8"))
        except Exception:
            pass
    return []


def save_apps(apps):
    LIB.write_text(json.dumps(apps, ensure_ascii=False, indent=2), encoding="utf-8")


def find_app(apps, app_id):
    return next((a for a in apps if a.get("id") == app_id), None)


def _dir_size(path):
    total = 0
    try:
        for root, _dirs, files in os.walk(path):
            for f in files:
                try:
                    total += os.path.getsize(os.path.join(root, f))
                except OSError:
                    pass
    except OSError:
        pass
    return total


def stats():
    settings = load_settings()
    cache = Path(settings.get("cacheDir", str(APPS)))
    apps = load_apps()
    return {
        "cacheDir": str(cache),
        "cacheSize": _dir_size(cache) if cache.exists() else 0,
        "appCount": len(apps),
    }


def add_app(name, exe, args="", source="manual", notes=""):
    exe = os.path.abspath(exe) if exe else ""
    if exe and not os.path.exists(exe):
        raise ValueError("程序文件不存在：" + exe)
    with _lock:
        apps = load_apps()
        app = {
            "id": "app-" + uuid.uuid4().hex[:8],
            "name": (name or Path(exe).stem or "未命名").strip(),
            "exe": exe,
            "args": args or "",
            "source": source,
            "notes": notes or "",
            "hidden": False,
            "favorite": False,
            "added": _now(),
            "lastRun": None,
            "size": os.path.getsize(exe) if exe and os.path.exists(exe) else 0,
        }
        apps.append(app)
        save_apps(apps)
        return app


def run_app(app_id):
    apps = load_apps()
    app = find_app(apps, app_id)
    if not app:
        raise ValueError("应用不存在")
    exe = app.get("exe") or ""
    if not exe or not os.path.exists(exe):
        raise ValueError("程序文件不存在：" + exe)
    cmd = [exe]
    if app.get("args"):
        cmd.append(app["args"])
    subprocess.Popen(cmd, cwd=os.path.dirname(exe))
    app["lastRun"] = _now()
    save_apps(apps)
    return {"ok": True, "id": app_id}


def set_flags(app_id, hidden=None, favorite=None):
    with _lock:
        apps = load_apps()
        app = find_app(apps, app_id)
        if not app:
            raise ValueError("应用不存在")
        if hidden is not None:
            app["hidden"] = bool(hidden)
        if favorite is not None:
            app["favorite"] = bool(favorite)
        save_apps(apps)
        return app


def remove_app(app_id):
    with _lock:
        apps = load_apps()
        app = find_app(apps, app_id)
        if not app:
            raise ValueError("应用不存在")
        apps = [a for a in apps if a.get("id") != app_id]
        save_apps(apps)
        d = APPS / app_id
        if d.exists():
            shutil.rmtree(d, ignore_errors=True)
    return {"ok": True}


def _manifest(app):
    return {
        "format": "softbox-app",
        "version": 1,
        "app": {
            "name": app["name"],
            "exe": app["exe"],
            "args": app.get("args", ""),
            "source": app.get("source", "manual"),
            "notes": app.get("notes", ""),
            "hidden": app.get("hidden", False),
            "favorite": app.get("favorite", False),
            "added": app.get("added"),
        },
    }


def export_app(app_id):
    apps = load_apps()
    app = find_app(apps, app_id)
    if not app:
        raise ValueError("应用不存在")
    BACKUPS.mkdir(parents=True, exist_ok=True)
    safe = "".join(c for c in app["name"] if c not in '\\/:*?"<>|').strip() or app_id
    out = BACKUPS / f"{safe}-{time.strftime('%Y%m%d-%H%M%S')}.softbox.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("manifest.json", json.dumps(_manifest(app), ensure_ascii=False, indent=2))
        app_dir = APPS / app_id
        if app_dir.exists():
            for root, _dirs, files in os.walk(app_dir):
                for f in files:
                    full = Path(root) / f
                    z.write(full, "files/" + str(full.relative_to(app_dir)))
    return {"ok": True, "path": str(out), "size": out.stat().st_size}


def import_app(zip_path):
    zp = Path(zip_path)
    if not zp.exists():
        raise ValueError("备份文件不存在：" + str(zp))
    with zipfile.ZipFile(zp) as z:
        manifest_raw = z.read("manifest.json").decode("utf-8")
        manifest = json.loads(manifest_raw)
        if manifest.get("format") != "softbox-app":
            raise ValueError("不是 SoftBox 备份包")
        meta = manifest["app"]
        with _lock:
            apps = load_apps()
            app_id = "app-" + uuid.uuid4().hex[:8]
            app = {
                "id": app_id,
                "name": meta.get("name", "导入应用"),
                "exe": meta.get("exe", ""),
                "args": meta.get("args", ""),
                "source": "import",
                "notes": meta.get("notes", ""),
                "hidden": bool(meta.get("hidden", False)),
                "favorite": bool(meta.get("favorite", False)),
                "added": _now(),
                "lastRun": None,
                "size": 0,
            }
            # 解包文件层
            target = APPS / app_id
            first = True
            for name in z.namelist():
                if not name.startswith("files/"):
                    continue
                rel = name[len("files/"):]
                if not rel:
                    continue
                dest = target / rel
                dest.parent.mkdir(parents=True, exist_ok=True)
                with z.open(name) as src, open(dest, "wb") as dst:
                    shutil.copyfileobj(src, dst)
                first = False
            # 如果原 exe 不存在但包里有，指向包内
            if (not app["exe"] or not os.path.exists(app["exe"])) and not first:
                candidates = list(target.rglob("*.exe"))
                if candidates:
                    app["exe"] = str(candidates[0])
            apps.append(app)
            save_apps(apps)
            return app


def reset_app(app_id):
    """A 阶段：从应用目录的 .softbox-backup 恢复（如果存在）；否则提示。"""
    d = APPS / app_id / ".softbox-backup"
    if not d.exists():
        raise ValueError("该应用没有可用备份（导出备份后可用于换机恢复）")
    target = APPS / app_id
    for item in target.iterdir():
        if item.name == ".softbox-backup":
            continue
        if item.is_dir():
            shutil.rmtree(item, ignore_errors=True)
        else:
            item.unlink(missing_ok=True)
    for item in d.iterdir():
        if item.is_dir():
            shutil.copytree(item, target / item.name)
        else:
            shutil.copy2(item, target / item.name)
    return {"ok": True}


# ---------------- 内核驱动（B 阶段 / 系统级虚拟化） ----------------

def _run_hidden(cmd, timeout=20):
    try:
        p = subprocess.run(cmd, capture_output=True, text=True,
                           encoding="gbk", errors="ignore", timeout=timeout)
        return (p.stdout or "") + (p.stderr or "")
    except Exception as e:  # noqa: BLE001
        return "ERR " + repr(e)


def driver_status():
    flt = _run_hidden(["fltmc.exe", "filters"])
    sc = _run_hidden(["sc.exe", "query", "SoftBox"])
    bcd = _run_hidden(["bcdedit.exe", "/enum", "{current}"])
    sc_installed = "SERVICE_NAME: SoftBox" in sc
    sc_running = "RUNNING" in sc
    flt_ok = "SoftBox" in flt and "Access is denied" not in flt
    return {
        "installed": sc_installed or flt_ok,
        "serviceRunning": sc_running,
        "testSigning": "Yes" in bcd,
        "detail": (sc.strip() or flt.strip())[:1000],
    }


def driver_install():
    script = BASE / "scripts" / "install_driver.ps1"
    if not script.exists():
        raise ValueError("找不到安装脚本：" + str(script))
    subprocess.Popen(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)])
    return {"ok": True, "message": "已启动安装，若弹出 UAC 请确认；安装后可在设置里刷新状态"}


def driver_uninstall():
    script = BASE / "scripts" / "uninstall_driver.ps1"
    if not script.exists():
        raise ValueError("找不到卸载脚本：" + str(script))
    subprocess.Popen(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)])
    return {"ok": True, "message": "已启动卸载，若弹出 UAC 请确认"}
