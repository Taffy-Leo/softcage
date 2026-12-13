// SoftCage 软笼 - Win32 原生版（零运行时依赖，静态链接 /MT）
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <time.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "advapi32.lib")

#define APP_TITLE L"SoftCage 软笼"
#define MAX_APPS 256
#define MAX_PATHL 1024

typedef struct {
    WCHAR id[40];
    WCHAR name[128];
    WCHAR exe[MAX_PATHL];
    WCHAR args[512];
    int hidden;
    int favorite;
    long long added;
    long long lastRun;
    long long size;
} AppItem;

static AppItem g_apps[MAX_APPS];
static int g_appCount = 0;
static WCHAR g_baseDir[MAX_PATHL];
static WCHAR g_dataDir[MAX_PATHL];
static WCHAR g_appsDir[MAX_PATHL];
static WCHAR g_backupsDir[MAX_PATHL];
static WCHAR g_cacheDir[MAX_PATHL];
static int g_tab = 0;

static HWND g_hwnd, g_nav[4], g_pages[4];
static HWND g_libList, g_btnAddLib, g_btnCapture;
static HWND g_appList, g_btnRun, g_btnHide, g_btnFav, g_btnExport, g_btnReset, g_btnRemove;
static HWND g_panelBox;
static HWND g_cacheEdit, g_cacheBrowse, g_cacheSave, g_driverLabel;
static HWND g_drvInstall, g_drvUninstall, g_drvRefresh, g_btnImport, g_btnQuit;
static HICON g_icon;
static NOTIFYICONDATAW g_nid;
static HFONT g_font, g_fontBold, g_fontBig;
static HBRUSH g_bgBrush;
static HMENU g_trayMenu;

enum {
    ID_NAV0 = 100, ID_NAV1, ID_NAV2, ID_NAV3,
    ID_ADD = 200, ID_RUN, ID_HIDE, ID_FAV, ID_EXPORT, ID_RESET, ID_REMOVE,
    ID_CAPTURE,
    ID_CACHE_BROWSE, ID_CACHE_SAVE, ID_DRV_INSTALL, ID_DRV_UNINSTALL, ID_DRV_REFRESH,
    ID_IMPORT, ID_QUIT,
    ID_TRAY_SHOW = 300, ID_TRAY_QUIT,
    WM_TRAY = WM_APP + 1
};

static const WCHAR* TPL_NAME[] = { L"Notepad++", L"7-Zip", L"VLC", L"Everything", L"SumatraPDF", L"Audacity" };
static const WCHAR* TPL_DESC[] = {
    L"轻量文本/代码编辑器，便携版可直接运行", L"开源压缩解压工具", L"万能播放器，便携版",
    L"本地文件秒搜", L"轻量 PDF/电子书阅读器", L"开源音频编辑"
};
static const WCHAR* TPL_URL[] = {
    L"https://notepad-plus-plus.org", L"https://www.7-zip.org", L"https://www.videolan.org",
    L"https://www.voidtools.com", L"https://www.sumatrapdfreader.org", L"https://www.audacityteam.org"
};

// ---------------- utils ----------------

static void PathJoin(WCHAR* out, const WCHAR* a, const WCHAR* b) {
    wcscpy_s(out, MAX_PATHL, a);
    if (wcslen(out) > 0 && out[wcslen(out) - 1] != L'\\') wcscat_s(out, MAX_PATHL, L"\\");
    wcscat_s(out, MAX_PATHL, b);
}

static void EnsureDir(const WCHAR* path) { CreateDirectoryW(path, NULL); }

static void GetExeDir(WCHAR* out) {
    GetModuleFileNameW(NULL, out, MAX_PATHL);
    WCHAR* p = wcsrchr(out, L'\\');
    if (p) *p = 0;
}

static void SafeName(WCHAR* s) {
    for (WCHAR* p = s; *p; p++) if (wcschr(L"\\/:*?\"<>|", *p)) *p = L'_';
}

// ---------------- data ----------------

static void SaveLibrary(void) {
    WCHAR file[MAX_PATHL];
    PathJoin(file, g_dataDir, L"library.txt");
    FILE* f = _wfopen(file, L"wb");
    if (!f) return;
    for (int i = 0; i < g_appCount; i++) {
        AppItem* a = &g_apps[i];
        fwprintf(f, L"%ls\t%ls\t%ls\t%ls\t%d\t%d\t%lld\t%lld\t%lld\n",
                 a->id, a->name, a->exe, a->args, a->hidden, a->favorite, a->added, a->lastRun, a->size);
    }
    fclose(f);
}

static void SaveSettings(void) {
    WCHAR file[MAX_PATHL];
    PathJoin(file, g_dataDir, L"settings.txt");
    FILE* f = _wfopen(file, L"wb");
    if (!f) return;
    fwprintf(f, L"%ls\n", g_cacheDir);
    fclose(f);
}

static void LoadData(void) {
    WCHAR file[MAX_PATHL];
    PathJoin(file, g_dataDir, L"library.txt");
    FILE* f = _wfopen(file, L"rb");
    if (f) {
        WCHAR line[4096];
        while (fgetws(line, 4096, f) && g_appCount < MAX_APPS) {
            WCHAR* fields[9];
            int n = 0;
            WCHAR* start = line;
            WCHAR* p = line;
            for (;; p++) {
                if (*p == L'\t' || *p == L'\n' || *p == L'\r' || *p == 0) {
                    WCHAR ch = *p;
                    *p = 0;
                    if (n < 9) fields[n++] = start;
                    if (ch == L'\n' || ch == L'\r' || ch == 0) break;
                    start = p + 1;
                }
            }
            if (n >= 7) {
                AppItem* a = &g_apps[g_appCount];
                memset(a, 0, sizeof(AppItem));
                wcsncpy_s(a->id, 40, fields[0], 39);
                wcsncpy_s(a->name, 128, fields[1], 127);
                wcsncpy_s(a->exe, MAX_PATHL, fields[2], MAX_PATHL - 1);
                wcsncpy_s(a->args, 512, fields[3] ? fields[3] : L"", 511);
                a->hidden = _wtoi(fields[4]);
                a->favorite = _wtoi(fields[5]);
                a->added = _wtoi64(fields[6]);
                if (n > 7) a->lastRun = _wtoi64(fields[7]);
                if (n > 8) a->size = _wtoi64(fields[8]);
                g_appCount++;
            }
        }
        fclose(f);
    }
    PathJoin(file, g_dataDir, L"settings.txt");
    f = _wfopen(file, L"rb");
    if (f) {
        fgetws(g_cacheDir, MAX_PATHL, f);
        WCHAR* nl = wcschr(g_cacheDir, L'\n'); if (nl) *nl = 0;
        nl = wcschr(g_cacheDir, L'\r'); if (nl) *nl = 0;
        fclose(f);
    }
    if (!g_cacheDir[0]) wcscpy_s(g_cacheDir, MAX_PATHL, g_appsDir);
}

static void NewID(WCHAR* out) {
    GUID g;
    CoCreateGuid(&g);
    unsigned char* b = (unsigned char*)&g;
    swprintf(out, 40, L"app-%02x%02x%02x%02x", b[0], b[1], b[2], b[3]);
}

// ---------------- fonts / controls ----------------

static HFONT MakeFont(int size, int bold) {
    return CreateFontW(-size, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

static HWND MakeButton(HWND parent, const WCHAR* text, int id, int x, int y, int w, int h, HFONT font) {
    HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                             x, y, w, h, parent, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(b, WM_SETFONT, (WPARAM)(font ? font : g_font), TRUE);
    return b;
}

static HWND MakeLabel(HWND parent, const WCHAR* text, int x, int y, int w, int h, HFONT font) {
    HWND l = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
                             x, y, w, h, parent, NULL, NULL, NULL);
    SendMessageW(l, WM_SETFONT, (WPARAM)(font ? font : g_font), TRUE);
    return l;
}

static void AddCol(HWND hList, int idx, const WCHAR* text, int width) {
    LVCOLUMNW c;
    memset(&c, 0, sizeof(c));
    c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    c.pszText = (LPWSTR)text;
    c.cx = width;
    c.iSubItem = idx;
    SendMessageW(hList, LVM_INSERTCOLUMNW, idx, (LPARAM)&c);
}

static void SetItemText(HWND hList, int row, int col, const WCHAR* text) {
    LVITEMW it;
    memset(&it, 0, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iSubItem = col;
    it.pszText = (LPWSTR)text;
    SendMessageW(hList, LVM_SETITEMTEXTW, row, (LPARAM)&it);
}

// ---------------- actions ----------------

static int SelectedIndex(void) {
    if (!g_appList) return -1;
    return (int)SendMessageW(g_appList, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

static void RefreshApps(void);

static void AddAppFromDialog(const WCHAR* prefillName) {
    WCHAR file[MAX_PATHL];
    file[0] = 0;
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATHL;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"选择程序";
    if (!GetOpenFileNameW(&ofn)) return;
    if (g_appCount >= MAX_APPS) return;
    AppItem* a = &g_apps[g_appCount];
    memset(a, 0, sizeof(AppItem));
    NewID(a->id);
    if (prefillName && prefillName[0]) {
        wcsncpy_s(a->name, 128, prefillName, 127);
    } else {
        WCHAR* base = wcsrchr(file, L'\\');
        wcsncpy_s(a->name, 128, base ? base + 1 : file, 127);
        WCHAR* dot = wcsrchr(a->name, L'.');
        if (dot) *dot = 0;
    }
    wcsncpy_s(a->exe, MAX_PATHL, file, MAX_PATHL - 1);
    a->added = (long long)time(NULL);
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(a->exe, GetFileExInfoStandard, &fad))
        a->size = ((long long)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    g_appCount++;
    SaveLibrary();
    RefreshApps();
    SendMessageW(g_hwnd, WM_COMMAND, MAKEWPARAM(ID_NAV1, BN_CLICKED), 0);
}

static void RunSoftboxctl(const WCHAR* args, DWORD waitMs) {
    WCHAR exeDir[MAX_PATHL];
    WCHAR ctl[MAX_PATHL];
    WCHAR cmd[2048];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;

    GetExeDir(exeDir);
    PathJoin(ctl, exeDir, L"softboxctl.exe");
    swprintf(cmd, 2048, L"\"%ls\" %ls", ctl, args);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, waitMs);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

static void RegisterAppWithDriver(AppItem* a) {
    WCHAR img[128];
    WCHAR args[1024];
    const WCHAR* base;

    if (a == NULL || a->exe[0] == 0) {
        return;
    }
    base = wcsrchr(a->exe, L'\\');
    wcsncpy_s(img, 128, base ? base + 1 : a->exe, 127);
    swprintf(args, 1024, L"register \"%ls\" \"%ls\" 1", a->id, img);
    RunSoftboxctl(args, 5000);
}

static void SetDriverActive(AppItem* a, BOOL active) {
    WCHAR args[1024];

    if (a == NULL) {
        return;
    }
    swprintf(args, 1024, L"active \"%ls\" %d", a->id, active ? 1 : 0);
    RunSoftboxctl(args, 5000);
}

static void RunSelected(void) {
    int i = SelectedIndex();
    if (i < 0) { MessageBoxW(g_hwnd, L"先在列表里选中一个应用。", APP_TITLE, MB_OK); return; }
    AppItem* a = &g_apps[i];
    if (!a->exe[0] || GetFileAttributesW(a->exe) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_hwnd, L"程序文件不存在。", APP_TITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    RegisterAppWithDriver(a);
    WCHAR cmdline[MAX_PATHL + 600];
    if (a->args[0]) swprintf(cmdline, MAX_PATHL + 600, L"\"%ls\" %ls", a->exe, a->args);
    else swprintf(cmdline, MAX_PATHL + 600, L"\"%ls\"", a->exe);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        a->lastRun = (long long)time(NULL);
        SaveLibrary();
    } else {
        MessageBoxW(g_hwnd, L"启动失败。", APP_TITLE, MB_OK | MB_ICONERROR);
    }
}

static void CaptureDialog(void)
{
    WCHAR installer[MAX_PATHL];
    WCHAR target[MAX_PATHL];
    WCHAR id[40];
    WCHAR exeDir[MAX_PATHL];
    WCHAR ctl[MAX_PATHL];
    WCHAR cmd[2048];
    OPENFILENAMEW ofn;
    BROWSEINFOW bi;
    LPITEMIDLIST pidl;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;

    installer[0] = 0;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"安装程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = installer;
    ofn.nMaxFile = MAX_PATHL;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    ofn.lpstrTitle = L"选择安装程序";
    if (!GetOpenFileNameW(&ofn)) return;

    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g_hwnd;
    bi.lpszTitle = L"选择捕获目标目录（安装器会安装到这里）";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    if (!SHGetPathFromIDListW(pidl, target)) {
        CoTaskMemFree(pidl);
        return;
    }
    CoTaskMemFree(pidl);

    GetExeDir(exeDir);
    PathJoin(ctl, exeDir, L"softboxctl.exe");
    swprintf(id, 40, L"cap-%08X", (unsigned)GetTickCount());
    swprintf(cmd, 2048, L"\"%ls\" capture \"%ls\" \"%ls\" \"%ls\"", ctl, id, installer, target);

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        MessageBoxW(g_hwnd, L"启动捕获失败（确认 softboxctl.exe 在同目录）。", APP_TITLE, MB_OK | MB_ICONERROR);
        return;
    }
    WaitForSingleObject(pi.hProcess, 600000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    if (code == 0) {
        MessageBoxW(g_hwnd, L"捕获完成：目标目录已生成 manifest.txt。\n可在「我的应用」添加该目录下的 exe。",
                    APP_TITLE, MB_OK | MB_ICONINFORMATION);
        SendMessageW(g_hwnd, WM_COMMAND, MAKEWPARAM(ID_NAV0, BN_CLICKED), 0);
    } else {
        MessageBoxW(g_hwnd, L"捕获失败，请查看目标目录。", APP_TITLE, MB_OK | MB_ICONWARNING);
    }
}

static void ToggleHidden(void) {
    int i = SelectedIndex();
    if (i < 0) return;
    g_apps[i].hidden = !g_apps[i].hidden;
    SetDriverActive(&g_apps[i], g_apps[i].hidden ? FALSE : TRUE);
    SaveLibrary();
    RefreshApps();
}

static void ToggleFav(void) {
    int i = SelectedIndex();
    if (i < 0) return;
    g_apps[i].favorite = !g_apps[i].favorite;
    SaveLibrary();
    RefreshApps();
}

static void RemoveSelected(void) {
    int i = SelectedIndex();
    if (i < 0) return;
    if (MessageBoxW(g_hwnd, L"移除该应用？将释放缓存空间，个人数据保留。", APP_TITLE, MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
    if (MessageBoxW(g_hwnd, L"再次确认：移除后需要重新添加才能使用。", APP_TITLE, MB_OKCANCEL | MB_ICONWARNING) != IDOK) return;
    WCHAR dir[MAX_PATHL + 2];
    PathJoin(dir, g_appsDir, g_apps[i].id);
    wcscat_s(dir, MAX_PATHL + 1, L"\0");
    SHFILEOPSTRUCTW op;
    memset(&op, 0, sizeof(op));
    op.wFunc = FO_DELETE;
    op.pFrom = dir;
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    SHFileOperationW(&op);
    for (int k = i; k < g_appCount - 1; k++) g_apps[k] = g_apps[k + 1];
    g_appCount--;
    SaveLibrary();
    RefreshApps();
}

static void CopyDirRecursive(const WCHAR* src, const WCHAR* dst) {
    EnsureDir(dst);
    WCHAR pat[MAX_PATHL];
    PathJoin(pat, src, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        WCHAR s[MAX_PATHL], d[MAX_PATHL];
        PathJoin(s, src, fd.cFileName);
        PathJoin(d, dst, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) CopyDirRecursive(s, d);
        else CopyFileW(s, d, FALSE);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void ExportSelected(void) {
    int i = SelectedIndex();
    if (i < 0) { MessageBoxW(g_hwnd, L"先选中一个应用。", APP_TITLE, MB_OK); return; }
    AppItem* a = &g_apps[i];
    SYSTEMTIME st;
    GetLocalTime(&st);
    WCHAR name[200];
    swprintf(name, 200, L"%ls-%04d%02d%02d-%02d%02d%02d", a->name, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    SafeName(name);
    WCHAR out[MAX_PATHL];
    PathJoin(out, g_backupsDir, name);
    EnsureDir(out);
    WCHAR src[MAX_PATHL];
    PathJoin(src, g_appsDir, a->id);
    CopyDirRecursive(src, out);
    WCHAR manifest[MAX_PATHL];
    PathJoin(manifest, out, L"manifest.txt");
    FILE* f = _wfopen(manifest, L"wb");
    if (f) {
        fwprintf(f, L"format=softbox-app\nname=%ls\nexe=%ls\nargs=%ls\nhidden=%d\nfavorite=%d\n", a->name, a->exe, a->args, a->hidden, a->favorite);
        fclose(f);
    }
    MessageBoxW(g_hwnd, out, L"已导出到", MB_OK | MB_ICONINFORMATION);
}

static void ResetSelected(void) {
    int i = SelectedIndex();
    if (i < 0) return;
    AppItem* a = &g_apps[i];
    WCHAR backup[MAX_PATHL];
    PathJoin(backup, g_appsDir, a->id);
    PathJoin(backup, backup, L".softbox-backup");
    if (GetFileAttributesW(backup) == INVALID_FILE_ATTRIBUTES)
        MessageBoxW(g_hwnd, L"该应用没有可用备份（导出备份后可用于换机恢复）。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
    else
        MessageBoxW(g_hwnd, L"该应用已有备份（重置将在 P2 阶段接入）。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
}

static void ImportBackup(void) {
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g_hwnd;
    bi.lpszTitle = L"选择包含 manifest.txt 的备份文件夹";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    WCHAR dir[MAX_PATHL];
    SHGetPathFromIDListW(pidl, dir);
    CoTaskMemFree(pidl);
    WCHAR manifest[MAX_PATHL];
    PathJoin(manifest, dir, L"manifest.txt");
    if (GetFileAttributesW(manifest) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_hwnd, L"不是 SoftBox 备份文件夹（缺 manifest.txt）。", APP_TITLE, MB_OK | MB_ICONWARNING);
        return;
    }
    if (g_appCount >= MAX_APPS) return;
    AppItem* a = &g_apps[g_appCount];
    memset(a, 0, sizeof(AppItem));
    NewID(a->id);
    wcsncpy_s(a->name, 128, L"导入应用", 127);
    a->added = (long long)time(NULL);
    WCHAR dest[MAX_PATHL];
    PathJoin(dest, g_appsDir, a->id);
    CopyDirRecursive(dir, dest);
    g_appCount++;
    SaveLibrary();
    RefreshApps();
    MessageBoxW(g_hwnd, L"已导入（可在我的应用中编辑路径）。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
}

// ---------------- driver ----------------

static int RunProcessWait(const WCHAR* cmdline) {
    WCHAR buf[4096];
    wcscpy_s(buf, 4096, cmdline);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessW(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

static int ProbeDriverState(void) {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return -1;
    SC_HANDLE svc = OpenServiceW(scm, L"SoftBox", SERVICE_QUERY_STATUS);
    int state = 0;
    if (svc) {
        SERVICE_STATUS st;
        if (QueryServiceStatus(svc, &st)) state = (st.dwCurrentState == SERVICE_RUNNING) ? 2 : 1;
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return state;
}

static void DoInstallDriver(void) {
    WCHAR exeDir[MAX_PATHL], src[MAX_PATHL], dst[MAX_PATHL];
    GetExeDir(exeDir);
    PathJoin(src, exeDir, L"driver\\SoftBox.sys");
    GetSystemDirectoryW(dst, MAX_PATHL);
    PathJoin(dst, dst, L"SoftBox.sys");
    if (!CopyFileW(src, dst, FALSE)) {
        MessageBoxW(NULL, L"复制驱动失败（需要管理员权限）。", APP_TITLE, MB_OK | MB_ICONERROR);
        return;
    }
    RunProcessWait(L"sc.exe create SoftBox type= filesys binPath= \"C:\\Windows\\System32\\drivers\\SoftBox.sys\" start= demand");
    RunProcessWait(L"reg.exe add \"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SoftBox\\Instances\\SoftBox Instance\" /v Altitude /t REG_SZ /d 385000 /f");
    RunProcessWait(L"reg.exe add \"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SoftBox\\Instances\\SoftBox Instance\" /v Flags /t REG_DWORD /d 0 /f");
    RunProcessWait(L"reg.exe add \"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SoftBox\\Instances\" /v DefaultInstance /t REG_SZ /d \"SoftBox Instance\" /f");
    RunProcessWait(L"sc.exe start SoftBox");
    MessageBoxW(NULL, L"驱动安装完成（若未开测试模式，加载可能失败）。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
}

static void DoUninstallDriver(void) {
    RunProcessWait(L"sc.exe stop SoftBox");
    RunProcessWait(L"sc.exe delete SoftBox");
    RunProcessWait(L"reg.exe delete \"HKLM\\SYSTEM\\CurrentControlSet\\Services\\SoftBox\" /f");
    WCHAR dst[MAX_PATHL];
    GetSystemDirectoryW(dst, MAX_PATHL);
    PathJoin(dst, dst, L"SoftBox.sys");
    DeleteFileW(dst);
    MessageBoxW(NULL, L"驱动已卸载。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
}

// ---------------- refresh ----------------

static void RefreshLibList(void) {
    if (!g_libList) return;
    SendMessageW(g_libList, LVM_DELETEALLITEMS, 0, 0);
    for (int i = 0; i < 6; i++) {
        LVITEMW it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = (LPWSTR)TPL_NAME[i];
        SendMessageW(g_libList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        SetItemText(g_libList, i, 1, TPL_DESC[i]);
        SetItemText(g_libList, i, 2, TPL_URL[i]);
    }
}

static void RefreshApps(void) {
    if (!g_appList) return;
    SendMessageW(g_appList, LVM_DELETEALLITEMS, 0, 0);
    for (int i = 0; i < g_appCount; i++) {
        AppItem* a = &g_apps[i];
        LVITEMW it;
        memset(&it, 0, sizeof(it));
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = a->name;
        SendMessageW(g_appList, LVM_INSERTITEMW, 0, (LPARAM)&it);
        SetItemText(g_appList, i, 1, a->exe);
        WCHAR st[64];
        swprintf(st, 64, L"%ls%ls", a->hidden ? L"已隐藏" : L"正常", a->favorite ? L" · 收藏" : L"");
        SetItemText(g_appList, i, 2, st);
    }
}

static void RefreshPanel(void) {
    if (!g_panelBox) return;
    int shown = 0;
    for (int i = 0; i < g_appCount; i++) {
        HWND b = GetDlgItem(g_panelBox, 1000 + i);
        if (b) { DestroyWindow(b); }
    }
    for (int i = 0; i < g_appCount; i++) {
        AppItem* a = &g_apps[i];
        if (a->hidden || !(a->favorite || a->lastRun)) continue;
        HWND b = MakeButton(g_panelBox, a->name, 1000 + i, 10 + shown * 130, 10, 120, 70, g_font);
        shown++;
    }
}

static void RefreshDriver(void) {
    if (!g_driverLabel) return;
    int s = ProbeDriverState();
    const WCHAR* text = (s == 2) ? L"驱动状态：运行中（系统级虚拟化可用）"
                       : (s == 1) ? L"驱动状态：已安装（未运行）"
                       : L"驱动状态：未安装（A 阶段功能不受影响）";
    SetWindowTextW(g_driverLabel, text);
}

// ---------------- pages ----------------

static void ShowTab(int tab) {
    g_tab = tab;
    for (int i = 0; i < 4; i++) {
        ShowWindow(g_pages[i], (i == tab) ? SW_SHOW : SW_HIDE);
    }
    if (tab == 0) RefreshLibList();
    if (tab == 1) RefreshApps();
    if (tab == 2) RefreshPanel();
    if (tab == 3) { RefreshDriver(); SetWindowTextW(g_cacheEdit, g_cacheDir); }
}

static void Layout(HWND hwnd) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int navH = 44;
    for (int i = 0; i < 4; i++) MoveWindow(g_nav[i], 16 + i * 100, 6, 96, 32, TRUE);
    for (int i = 0; i < 4; i++) MoveWindow(g_pages[i], 0, navH, rc.right, rc.bottom - navH, TRUE);
    int pw = rc.right, ph = rc.bottom - navH;
    if (g_libList) MoveWindow(g_libList, 12, 12, pw - 24, ph - 70, TRUE);
    if (g_btnAddLib) MoveWindow(g_btnAddLib, 12, ph - 48, 160, 34, TRUE);
    if (g_btnCapture) MoveWindow(g_btnCapture, 184, ph - 48, 120, 34, TRUE);
    if (g_appList) MoveWindow(g_appList, 12, 12, pw - 24, ph - 110, TRUE);
    {
        int bx = 12;
        HWND btns[] = { g_btnRun, g_btnHide, g_btnFav, g_btnExport, g_btnReset, g_btnRemove };
        for (int i = 0; i < 6; i++) {
            if (btns[i]) {
                MoveWindow(btns[i], bx, ph - 88, 96, 32, TRUE);
                bx += 104;
            }
        }
    }
    if (g_cacheEdit) MoveWindow(g_cacheEdit, 130, 20, 520, 28, TRUE);
    if (g_cacheBrowse) MoveWindow(g_cacheBrowse, 660, 18, 80, 30, TRUE);
    if (g_cacheSave) MoveWindow(g_cacheSave, 748, 18, 80, 30, TRUE);
    if (g_driverLabel) MoveWindow(g_driverLabel, 130, 70, 700, 24, TRUE);
    if (g_drvInstall) MoveWindow(g_drvInstall, 130, 100, 96, 32, TRUE);
    if (g_drvUninstall) MoveWindow(g_drvUninstall, 234, 100, 96, 32, TRUE);
    if (g_drvRefresh) MoveWindow(g_drvRefresh, 338, 100, 96, 32, TRUE);
    if (g_btnImport) MoveWindow(g_btnImport, 130, 160, 180, 32, TRUE);
    if (g_btnQuit) MoveWindow(g_btnQuit, 130, 210, 120, 32, TRUE);
}

// ---------------- create controls ----------------

static void CreateControls(HWND hwnd) {
    static const WCHAR* navText[] = { L"软件库", L"我的应用", L"快捷面板", L"设置" };
    for (int i = 0; i < 4; i++)
        g_nav[i] = MakeButton(hwnd, navText[i], ID_NAV0 + i, 16 + i * 100, 6, 96, 32, g_font);
    for (int i = 0; i < 4; i++)
        g_pages[i] = CreateWindowExW(0, L"STATIC", NULL, WS_CHILD | WS_VISIBLE,
                                     0, 0, 100, 100, hwnd, NULL, NULL, NULL);

    // page 0: library
    g_libList = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL,
                                12, 12, 800, 400, g_pages[0], (HMENU)500, NULL, NULL);
    SetWindowLongW(g_libList, GWL_EXSTYLE, LVS_EX_FULLROWSELECT);
    ListView_SetExtendedListViewStyle(g_libList, LVS_EX_FULLROWSELECT);
    SendMessageW(g_libList, WM_SETFONT, (WPARAM)g_font, TRUE);
    AddCol(g_libList, 0, L"名称", 160);
    AddCol(g_libList, 1, L"说明", 380);
    AddCol(g_libList, 2, L"官网", 240);
    g_btnAddLib = MakeButton(g_pages[0], L"＋ 添加本机程序", ID_ADD, 12, 400, 160, 34, g_font);
    g_btnCapture = MakeButton(g_pages[0], L"捕获安装…", ID_CAPTURE, 184, 400, 120, 34, g_font);

    // page 1: apps
    g_appList = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL,
                                12, 12, 800, 400, g_pages[1], (HMENU)501, NULL, NULL);
    ListView_SetExtendedListViewStyle(g_appList, LVS_EX_FULLROWSELECT);
    SendMessageW(g_appList, WM_SETFONT, (WPARAM)g_font, TRUE);
    AddCol(g_appList, 0, L"名称", 200);
    AddCol(g_appList, 1, L"路径", 460);
    AddCol(g_appList, 2, L"状态", 140);
    g_btnRun = MakeButton(g_pages[1], L"启动", ID_RUN, 12, 420, 96, 32, g_font);
    g_btnHide = MakeButton(g_pages[1], L"隐藏/显示", ID_HIDE, 116, 420, 96, 32, g_font);
    g_btnFav = MakeButton(g_pages[1], L"收藏/取消", ID_FAV, 220, 420, 96, 32, g_font);
    g_btnExport = MakeButton(g_pages[1], L"导出备份", ID_EXPORT, 324, 420, 96, 32, g_font);
    g_btnReset = MakeButton(g_pages[1], L"重置", ID_RESET, 428, 420, 96, 32, g_font);
    g_btnRemove = MakeButton(g_pages[1], L"移除", ID_REMOVE, 532, 420, 96, 32, g_font);

    // page 2: panel
    g_panelBox = g_pages[2];

    // page 3: settings
    g_cacheEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  130, 20, 520, 28, g_pages[3], (HMENU)600, NULL, NULL);
    SendMessageW(g_cacheEdit, WM_SETFONT, (WPARAM)g_font, TRUE);
    g_cacheBrowse = MakeButton(g_pages[3], L"浏览…", ID_CACHE_BROWSE, 660, 18, 80, 30, g_font);
    g_cacheSave = MakeButton(g_pages[3], L"保存", ID_CACHE_SAVE, 748, 18, 80, 30, g_font);
    g_driverLabel = MakeLabel(g_pages[3], L"驱动状态：检测中…", 130, 70, 700, 24, g_font);
    g_drvInstall = MakeButton(g_pages[3], L"安装驱动", ID_DRV_INSTALL, 130, 100, 96, 32, g_font);
    g_drvUninstall = MakeButton(g_pages[3], L"卸载驱动", ID_DRV_UNINSTALL, 234, 100, 96, 32, g_font);
    g_drvRefresh = MakeButton(g_pages[3], L"刷新状态", ID_DRV_REFRESH, 338, 100, 96, 32, g_font);
    g_btnImport = MakeButton(g_pages[3], L"导入备份文件夹…", ID_IMPORT, 130, 160, 180, 32, g_font);
    g_btnQuit = MakeButton(g_pages[3], L"退出 SoftBox", ID_QUIT, 130, 210, 120, 32, g_font);
    MakeLabel(g_pages[3], L"缓存目录", 16, 24, 110, 24, g_font);
    MakeLabel(g_pages[3], L"内核驱动（系统级激活/隐藏，B 阶段接入）", 16, 70, 640, 24, g_fontBold);
}

// ---------------- tray ----------------

static void AddTray(HWND hwnd) {
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_icon;
    wcscpy_s(g_nid.szTip, 128, APP_TITLE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void ShowTrayMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(g_trayMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, NULL);
}

// ---------------- wndproc ----------------

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        CreateControls(hwnd);
        AddTray(hwnd);
        Layout(hwnd);
        ShowTab(0);
        return 0;

    case WM_SIZE:
        Layout(hwnd);
        return 0;

    case WM_COMMAND: {
        int id = LOWORD(wp);
        switch (id) {
        case ID_NAV0: ShowTab(0); break;
        case ID_NAV1: ShowTab(1); break;
        case ID_NAV2: ShowTab(2); break;
        case ID_NAV3: ShowTab(3); break;
        case ID_ADD: AddAppFromDialog(NULL); break;
        case ID_CAPTURE: CaptureDialog(); break;
        case ID_RUN: RunSelected(); break;
        case ID_HIDE: ToggleHidden(); break;
        case ID_FAV: ToggleFav(); break;
        case ID_EXPORT: ExportSelected(); break;
        case ID_RESET: ResetSelected(); break;
        case ID_REMOVE: RemoveSelected(); break;
        case ID_CACHE_BROWSE: {
            BROWSEINFOW bi;
            memset(&bi, 0, sizeof(bi));
            bi.hwndOwner = hwnd;
            bi.lpszTitle = L"选择缓存目录";
            bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
            if (pidl) {
                WCHAR dir[MAX_PATHL];
                SHGetPathFromIDListW(pidl, dir);
                SetWindowTextW(g_cacheEdit, dir);
                CoTaskMemFree(pidl);
            }
            break;
        }
        case ID_CACHE_SAVE: {
            WCHAR buf[MAX_PATHL];
            GetWindowTextW(g_cacheEdit, buf, MAX_PATHL);
            if (buf[0]) {
                wcscpy_s(g_cacheDir, MAX_PATHL, buf);
                EnsureDir(g_cacheDir);
                SaveSettings();
                MessageBoxW(hwnd, L"缓存目录已保存。", APP_TITLE, MB_OK | MB_ICONINFORMATION);
            }
            break;
        }
        case ID_DRV_INSTALL: {
            WCHAR exe[MAX_PATHL];
            GetModuleFileNameW(NULL, exe, MAX_PATHL);
            SHELLEXECUTEINFOW sei;
            memset(&sei, 0, sizeof(sei));
            sei.cbSize = sizeof(sei);
            sei.lpVerb = L"runas";
            sei.lpFile = exe;
            sei.lpParameters = L"--install-driver";
            sei.nShow = SW_SHOWNORMAL;
            if (!ShellExecuteExW(&sei)) MessageBoxW(hwnd, L"提权失败（用户取消或 UAC 拒绝）。", APP_TITLE, MB_OK | MB_ICONWARNING);
            RefreshDriver();
            break;
        }
        case ID_DRV_UNINSTALL: {
            if (MessageBoxW(hwnd, L"卸载驱动会停止系统级虚拟化（A 阶段功能不受影响）。继续？", APP_TITLE, MB_OKCANCEL | MB_ICONWARNING) != IDOK) break;
            WCHAR exe[MAX_PATHL];
            GetModuleFileNameW(NULL, exe, MAX_PATHL);
            SHELLEXECUTEINFOW sei;
            memset(&sei, 0, sizeof(sei));
            sei.cbSize = sizeof(sei);
            sei.lpVerb = L"runas";
            sei.lpFile = exe;
            sei.lpParameters = L"--uninstall-driver";
            sei.nShow = SW_SHOWNORMAL;
            ShellExecuteExW(&sei);
            RefreshDriver();
            break;
        }
        case ID_DRV_REFRESH: RefreshDriver(); break;
        case ID_IMPORT: ImportBackup(); break;
        case ID_QUIT: DestroyWindow(hwnd); break;
        case ID_TRAY_SHOW: ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); break;
        case ID_TRAY_QUIT: DestroyWindow(hwnd); break;
        default:
            if (id >= 1000) {
                int idx = id - 1000;
                if (idx >= 0 && idx < g_appCount) {
                    int i = idx;
                    WCHAR cmdline[MAX_PATHL + 600];
                    swprintf(cmdline, MAX_PATHL + 600, L"\"%ls\"", g_apps[i].exe);
                    STARTUPINFOW si;
                    memset(&si, 0, sizeof(si));
                    si.cb = sizeof(si);
                    PROCESS_INFORMATION pi;
                    memset(&pi, 0, sizeof(pi));
                    if (CreateProcessW(NULL, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
                        CloseHandle(pi.hProcess);
                        CloseHandle(pi.hThread);
                    }
                }
            }
            break;
        }
        return 0;
    }

    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)lp;
        if (nh->idFrom == 501 && nh->code == NM_DBLCLK) { RunSelected(); }
        return 0;
    }

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = (HDC)wp;
        SetBkColor(hdc, RGB(244, 246, 251));
        return (LRESULT)g_bgBrush;
    }

    case WM_TRAY:
        if (lp == WM_LBUTTONDBLCLK) { ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); }
        else if (lp == WM_RBUTTONUP) ShowTrayMenu(hwnd);
        return 0;

    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) {
            ShowWindow(hwnd, SW_HIDE);
            g_nid.uFlags = NIF_INFO;
            wcscpy_s(g_nid.szInfoTitle, 64, L"SoftBox");
            wcscpy_s(g_nid.szInfo, 256, L"仍在后台运行，双击托盘图标打开。");
            g_nid.dwInfoFlags = NIIF_INFO;
            Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            return 0;
        }
        break;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------- main ----------------

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, LPWSTR lpCmdLine, int nCmdShow) {
    (void)hPrev;
    if (wcsstr(lpCmdLine, L"--install-driver")) { DoInstallDriver(); return 0; }
    if (wcsstr(lpCmdLine, L"--uninstall-driver")) { DoUninstallDriver(); return 0; }

    SetProcessDPIAware();
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    GetExeDir(g_baseDir);
    PathJoin(g_dataDir, g_baseDir, L"data");
    PathJoin(g_appsDir, g_dataDir, L"apps");
    PathJoin(g_backupsDir, g_dataDir, L"backups");
    EnsureDir(g_dataDir);
    EnsureDir(g_appsDir);
    EnsureDir(g_backupsDir);

    LoadData();
    g_font = MakeFont(14, 0);
    g_fontBold = MakeFont(15, 1);
    g_fontBig = MakeFont(22, 1);
    g_bgBrush = CreateSolidBrush(RGB(244, 246, 251));
    g_icon = LoadIcon(NULL, IDI_APPLICATION);

    g_trayMenu = CreatePopupMenu();
    AppendMenuW(g_trayMenu, MF_STRING, ID_TRAY_SHOW, L"打开控制台");
    AppendMenuW(g_trayMenu, MF_STRING, ID_TRAY_QUIT, L"退出");

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"SoftBoxMain";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = g_bgBrush;
    wc.hIcon = g_icon;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, L"SoftBoxMain", APP_TITLE,
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1080, 700, NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
