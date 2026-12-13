# -*- coding: utf-8 -*-
"""SoftBox 本地控制台：127.0.0.1:8120 / 局域网 :8120。"""
import json
import sys
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from pathlib import Path
from urllib.parse import urlparse

sys.path.insert(0, str(Path(__file__).resolve().parent))
import core  # noqa: E402

WEB = Path(__file__).resolve().parent.parent / "web"
PORT = 8120

MIME = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".png": "image/png",
    ".svg": "image/svg+xml",
    ".ico": "image/x-icon",
}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _json(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False, indent=2).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _file(self, path: Path):
        if not path.exists() or not path.is_file():
            return self._json({"error": "not found"}, 404)
        data = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", MIME.get(path.suffix.lower(), "application/octet-stream"))
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        p = urlparse(self.path).path
        if p in ("/", "/index.html"):
            return self._file(WEB / "index.html")
        if p.startswith("/web/"):
            return self._file(WEB / p[len("/web/"):])
        if p == "/api/apps":
            return self._json({
                "apps": core.load_apps(),
                "settings": core.load_settings(),
                "stats": core.stats(),
                "driver": core.driver_status(),
            })
        if p == "/api/settings":
            return self._json(core.load_settings())
        if p == "/api/stats":
            return self._json(core.stats())
        return self._json({"error": "not found"}, 404)

    def do_POST(self):
        p = urlparse(self.path).path
        try:
            length = int(self.headers.get("Content-Length", 0))
            body = json.loads(self.rfile.read(length) or b"{}")
        except Exception:
            return self._json({"error": "bad json"}, 400)
        try:
            if p == "/api/action":
                return self._json(self._action(body))
            return self._json({"error": "not found"}, 404)
        except ValueError as e:
            return self._json({"error": str(e)}, 400)
        except Exception as e:  # noqa: BLE001
            return self._json({"error": repr(e)}, 500)

    def _action(self, body):
        action = body.get("action")
        app_id = body.get("id")
        if action == "add":
            return {"app": core.add_app(body.get("name"), body.get("exe"), body.get("args"))}
        if action == "run":
            return core.run_app(app_id)
        if action in ("hide", "show"):
            return {"app": core.set_flags(app_id, hidden=(action == "hide"))}
        if action in ("fav", "unfav"):
            return {"app": core.set_flags(app_id, favorite=(action == "fav"))}
        if action == "remove":
            return core.remove_app(app_id)
        if action == "export":
            return core.export_app(app_id)
        if action == "import":
            return {"app": core.import_app(body.get("path"))}
        if action == "reset":
            return core.reset_app(app_id)
        if action == "settings":
            s = core.load_settings()
            if body.get("cacheDir"):
                s["cacheDir"] = body["cacheDir"]
            core.save_settings(s)
            return {"settings": s}
        if action == "driver_status":
            return core.driver_status()
        if action == "driver_install":
            return core.driver_install()
        if action == "driver_uninstall":
            return core.driver_uninstall()
        raise ValueError("未知操作：" + str(action))


def main():
    srv = ThreadingHTTPServer(("0.0.0.0", PORT), Handler)
    print(f"SoftBox console: http://127.0.0.1:{PORT}")
    srv.serve_forever()


if __name__ == "__main__":
    main()
