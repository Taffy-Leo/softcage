const $ = (s) => document.querySelector(s);
const state = { apps: [], settings: {}, stats: {} };
let currentTab = "library";
let searchText = "";

const TEMPLATES = [
  { icon: "📝", name: "Notepad++", desc: "轻量文本/代码编辑器，便携版可直接运行", url: "https://notepad-plus-plus.org" },
  { icon: "🗜️", name: "7-Zip", desc: "开源压缩解压工具", url: "https://www.7-zip.org" },
  { icon: "🎬", name: "VLC", desc: "万能播放器，便携版", url: "https://www.videolan.org" },
  { icon: "🔍", name: "Everything", desc: "本地文件秒搜", url: "https://www.voidtools.com" },
  { icon: "📄", name: "SumatraPDF", desc: "轻量 PDF/电子书阅读器", url: "https://www.sumatrapdfreader.org" },
  { icon: "🎧", name: "Audacity", desc: "开源音频编辑", url: "https://www.audacityteam.org" },
];

async function api(payload) {
  const r = await fetch("/api/action", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(payload),
  });
  const j = await r.json();
  if (j.error) { toast(j.error, true); return null; }
  return j;
}

async function load() {
  try {
    const r = await fetch("/api/apps");
    const data = await r.json();
    state.apps = data.apps || [];
    state.settings = data.settings || {};
    state.stats = data.stats || {};
    state.driver = data.driver || {};
    render();
  } catch (e) {
    toast("连接服务失败：" + e.message, true);
  }
}

function toast(msg, err = false) {
  const t = $("#toast");
  t.textContent = msg;
  t.className = "toast" + (err ? " err" : "");
  t.hidden = false;
  clearTimeout(window._toastTimer);
  window._toastTimer = setTimeout(() => { t.hidden = true; }, 3600);
}

function fmtSize(n) {
  if (!n) return "0 B";
  const u = ["B", "KB", "MB", "GB"];
  let i = 0, v = n;
  while (v >= 1024 && i < u.length - 1) { v /= 1024; i++; }
  return v.toFixed(1) + " " + u[i];
}

function esc(s) {
  return String(s ?? "").replace(/[&<>"']/g, (c) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
  }[c]));
}

function render() {
  renderMeter();
  renderLibrary();
  renderApps();
  renderPanel();
  renderSettings();
}

function renderMeter() {
  $("#meter").textContent = "缓存 " + fmtSize(state.stats.cacheSize) + " · " + state.stats.appCount + " 个应用";
}

function renderLibrary() {
  const g = $("#library-grid");
  g.innerHTML = TEMPLATES.map((t) => `
    <div class="tpl">
      <div class="icon">${t.icon}</div>
      <div class="name">${esc(t.name)}</div>
      <div class="desc">${esc(t.desc)}</div>
      <span class="tag">本地模板 · 需添加本机程序</span>
      <div class="actions">
        <button class="small" data-add="${esc(t.name)}">添加本机程序</button>
        <a href="${t.url}" target="_blank" rel="noreferrer"><button class="small">官网</button></a>
      </div>
    </div>
  `).join("");
  g.querySelectorAll("[data-add]").forEach((b) => {
    b.addEventListener("click", () => openAdd(b.dataset.add));
  });
}

function renderApps() {
  const list = $("#app-list");
  const kw = searchText.trim().toLowerCase();
  const apps = state.apps.filter((a) => !kw || a.name.toLowerCase().includes(kw));
  $("#apps-empty").hidden = apps.length > 0;
  list.innerHTML = apps.map((a) => `
    <div class="app-row">
      <div class="meta">
        <div class="title">
          ${esc(a.name)}
          ${a.hidden ? '<span class="badge hidden">已隐藏</span>' : ""}
          ${a.favorite ? '<span class="badge fav">收藏</span>' : ""}
        </div>
        <div class="path">${esc(a.exe)}</div>
      </div>
      <div class="actions">
        <button class="small primary" data-run="${a.id}">启动</button>
        <button class="small" data-hide="${a.id}">${a.hidden ? "显示" : "隐藏"}</button>
        <button class="small" data-fav="${a.id}">${a.favorite ? "取消收藏" : "收藏"}</button>
        <button class="small" data-export="${a.id}">导出</button>
        <button class="small" data-reset="${a.id}">重置</button>
        <button class="small danger" data-remove="${a.id}">移除</button>
      </div>
    </div>
  `).join("");
  list.querySelectorAll("[data-run]").forEach((b) => b.addEventListener("click", () => doRun(b.dataset.run)));
  list.querySelectorAll("[data-hide]").forEach((b) => b.addEventListener("click", () => doHide(b.dataset.hide)));
  list.querySelectorAll("[data-fav]").forEach((b) => b.addEventListener("click", () => doFav(b.dataset.fav)));
  list.querySelectorAll("[data-export]").forEach((b) => b.addEventListener("click", () => doExport(b.dataset.export)));
  list.querySelectorAll("[data-reset]").forEach((b) => b.addEventListener("click", () => doReset(b.dataset.reset)));
  list.querySelectorAll("[data-remove]").forEach((b) => b.addEventListener("click", () => doRemove(b.dataset.remove)));
}

function renderPanel() {
  const g = $("#panel-grid");
  const apps = state.apps.filter((a) => !a.hidden && (a.favorite || a.lastRun));
  $("#panel-empty").hidden = apps.length > 0;
  g.innerHTML = apps.map((a) => `
    <div class="tile" data-run="${a.id}" title="${esc(a.exe)}">
      <div class="icon">${a.favorite ? "⭐" : "▦"}</div>
      <div class="name">${esc(a.name)}</div>
    </div>
  `).join("");
  g.querySelectorAll("[data-run]").forEach((el) => el.addEventListener("click", () => doRun(el.dataset.run)));
}

function renderSettings() {
  $("#cache-dir").value = state.settings.cacheDir || "";
  $("#support-line").textContent = state.settings.support || "";
  $("#stats-line").textContent = "当前缓存：" + (state.settings.cacheDir || "—") + "，占用 " + fmtSize(state.stats.cacheSize);
  const d = state.driver || {};
  let text = "未安装";
  if (d.installed && d.serviceRunning) text = "运行中（minifilter 已加载）";
  else if (d.installed) text = "已安装，未运行";
  text += " · 测试模式：" + (d.testSigning ? "已开" : "未开");
  $("#driver-state").textContent = text;
  $("#driver-detail").textContent = d.detail ? d.detail.split("\n").slice(0, 3).join(" | ") : "";
}

async function doRun(id) {
  const r = await api({ action: "run", id });
  if (r) toast("已启动");
}

async function doHide(id) {
  const app = state.apps.find((a) => a.id === id);
  if (!app) return;
  if (!app.hidden) {
    if (!confirm("隐藏后应用会从快捷面板收起，本地内容保留。继续？")) return;
  }
  const r = await api({ action: app.hidden ? "show" : "hide", id });
  if (r) await load();
}

async function doFav(id) {
  const app = state.apps.find((a) => a.id === id);
  if (!app) return;
  const r = await api({ action: app.favorite ? "unfav" : "fav", id });
  if (r) await load();
}

async function doExport(id) {
  const r = await api({ action: "export", id });
  if (r) toast("已导出：" + r.path);
}

async function doReset(id) {
  if (!confirm("重置会恢复该应用的默认数据（个人文档保留）。继续？")) return;
  const r = await api({ action: "reset", id });
  if (r) toast("已重置");
}

async function doRemove(id) {
  const app = state.apps.find((a) => a.id === id);
  if (!app) return;
  if (!confirm("移除「" + app.name + "」？将释放缓存空间，个人数据保留。")) return;
  if (!confirm("再次确认：移除后需要重新添加才能使用。")) return;
  const r = await api({ action: "remove", id });
  if (r) await load();
}

// ---------- 添加对话框 ----------
function openAdd(prefillName) {
  $("#m-name").value = prefillName || "";
  $("#m-exe").value = "";
  $("#m-args").value = "";
  $("#modal").hidden = false;
  $("#m-exe").focus();
}

function closeAdd() { $("#modal").hidden = true; }

async function submitAdd() {
  const name = $("#m-name").value.trim();
  const exe = $("#m-exe").value.trim();
  const args = $("#m-args").value.trim();
  if (!exe) { toast("请填写程序路径", true); return; }
  const r = await api({ action: "add", name, exe, args });
  if (r) { closeAdd(); toast("已添加"); await load(); }
}

// ---------- 事件 ----------
document.querySelectorAll("#nav button").forEach((b) => {
  b.addEventListener("click", () => {
    currentTab = b.dataset.tab;
    document.querySelectorAll("#nav button").forEach((x) => x.classList.toggle("active", x === b));
    document.querySelectorAll(".tab").forEach((s) => s.classList.toggle("active", s.id === "tab-" + currentTab));
  });
});

$("#search").addEventListener("input", (e) => { searchText = e.target.value; renderApps(); });
$("#btn-add").addEventListener("click", () => openAdd(""));
$("#m-cancel").addEventListener("click", closeAdd);
$("#m-ok").addEventListener("click", submitAdd);
$("#modal").addEventListener("click", (e) => { if (e.target.id === "modal") closeAdd(); });
$("#btn-save-cache").addEventListener("click", async () => {
  const r = await api({ action: "settings", cacheDir: $("#cache-dir").value.trim() });
  if (r) { toast("已保存"); await load(); }
});
$("#btn-import").addEventListener("click", async () => {
  const path = $("#import-path").value.trim();
  if (!path) { toast("请填写备份包路径", true); return; }
  const r = await api({ action: "import", path });
  if (r) { toast("已导入：" + r.app.name); await load(); }
});

$("#btn-driver-install").addEventListener("click", async () => {
  const r = await api({ action: "driver_install" });
  if (r) toast(r.message);
});
$("#btn-driver-uninstall").addEventListener("click", async () => {
  if (!confirm("卸载驱动会停止系统级虚拟化（A 阶段功能不受影响）。继续？")) return;
  const r = await api({ action: "driver_uninstall" });
  if (r) toast(r.message);
});
$("#btn-driver-refresh").addEventListener("click", async () => {
  await load();
  toast("已刷新");
});

load();
