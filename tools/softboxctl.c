// softboxctl - SoftBox driver control tool (test/management)
// Usage:
//   softboxctl register <appId> <imageName> [active]
//   softboxctl active <appId> <0|1>
//   softboxctl list
//   softboxctl log
//   softboxctl clear
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <wchar.h>

#define SOFTBOX_DEVICE_TYPE 0x9F01
#define CTL_REGISTER   CTL_CODE(SOFTBOX_DEVICE_TYPE, 0x801, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define CTL_SET_ACTIVE CTL_CODE(SOFTBOX_DEVICE_TYPE, 0x802, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)
#define CTL_QUERY      CTL_CODE(SOFTBOX_DEVICE_TYPE, 0x803, METHOD_BUFFERED, FILE_READ_DATA)
#define CTL_LOG        CTL_CODE(SOFTBOX_DEVICE_TYPE, 0x804, METHOD_BUFFERED, FILE_READ_DATA)
#define CTL_CLEAR_LOG  CTL_CODE(SOFTBOX_DEVICE_TYPE, 0x805, METHOD_BUFFERED, FILE_READ_DATA | FILE_WRITE_DATA)

typedef struct { WCHAR AppId[64]; WCHAR ImageName[128]; BOOLEAN Active; } REG_IN;
typedef struct { WCHAR AppId[64]; BOOLEAN Active; } ACT_IN;

static void WideToUtf8(const WCHAR* src, char* dst, int dstLen) {
    WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, dstLen, NULL, NULL);
}

static HANDLE OpenDevice(void) {
    HANDLE h = CreateFileW(L"\\\\.\\SoftBox", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) printf("driver not loaded (err=%lu)\n", GetLastError());
    return h;
}

static void ScanDir(const WCHAR* dir, unsigned long long* count, unsigned long long* size)
{
    WCHAR pattern[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE h;

    swprintf(pattern, MAX_PATH * 2, L"%ls\\*", dir);
    h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        WCHAR sub[MAX_PATH * 2];
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) {
            continue;
        }
        swprintf(sub, MAX_PATH * 2, L"%ls\\%ls", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            ScanDir(sub, count, size);
        } else {
            (*count)++;
            *size += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static int CaptureApp(const WCHAR* appId, const WCHAR* installer, const WCHAR* targetDir)
{
    WCHAR cmd[2048];
    WCHAR manifest[MAX_PATH * 2];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 0;
    unsigned long long count = 0, size = 0;
    FILE* f;

    CreateDirectoryW(targetDir, NULL);
    swprintf(cmd, 2048, L"\"%ls\" \"%ls\"", installer, targetDir);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        wprintf(L"start installer failed (err=%lu)\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, 600000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    wprintf(L"installer exit=%lu\n", code);

    ScanDir(targetDir, &count, &size);
    swprintf(manifest, MAX_PATH * 2, L"%ls\\manifest.txt", targetDir);
    f = _wfopen(manifest, L"wb");
    if (f) {
        fwprintf(f, L"format=softbox-app\nappId=%ls\ninstaller=%ls\nfiles=%llu\nsize=%llu\n",
                 appId, installer, count, size);
        fclose(f);
    }
    wprintf(L"captured: files=%llu size=%llu\n", count, size);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    char buf[8192];
    if (argc < 2) {
        printf("usage: softboxctl register|active|list|log|clear|capture ...\n");
        return 1;
    }
    if (wcscmp(argv[1], L"capture") == 0 && argc >= 5) {
        return CaptureApp(argv[2], argv[3], argv[4]);
    }
    HANDLE h = OpenDevice();
    if (h == INVALID_HANDLE_VALUE) return 1;
    DWORD bytes = 0;
    BOOL ok = FALSE;

    if (wcscmp(argv[1], L"register") == 0 && argc >= 4) {
        REG_IN in;
        memset(&in, 0, sizeof(in));
        wcsncpy_s(in.AppId, 64, argv[2], 63);
        wcsncpy_s(in.ImageName, 128, argv[3], 127);
        in.Active = (argc >= 5) ? (_wtoi(argv[4]) != 0) : TRUE;
        ok = DeviceIoControl(h, CTL_REGISTER, &in, sizeof(in), NULL, 0, &bytes, NULL);
        if (ok) {
            WideToUtf8(argv[2], buf, sizeof(buf));
            printf("registered %s -> ", buf);
            WideToUtf8(argv[3], buf, sizeof(buf));
            printf("%s (active=%d)\n", buf, in.Active);
        } else {
            printf("register failed (err=%lu)\n", GetLastError());
        }
    } else if (wcscmp(argv[1], L"active") == 0 && argc >= 4) {
        ACT_IN in;
        memset(&in, 0, sizeof(in));
        wcsncpy_s(in.AppId, 64, argv[2], 63);
        in.Active = _wtoi(argv[3]) != 0;
        ok = DeviceIoControl(h, CTL_SET_ACTIVE, &in, sizeof(in), NULL, 0, &bytes, NULL);
        WideToUtf8(argv[2], buf, sizeof(buf));
        if (ok) printf("%s active=%d\n", buf, in.Active);
        else printf("set failed (err=%lu)\n", GetLastError());
    } else if (wcscmp(argv[1], L"list") == 0) {
        WCHAR out[2048] = { 0 };
        ok = DeviceIoControl(h, CTL_QUERY, NULL, 0, out, sizeof(out), &bytes, NULL);
        if (ok) {
            WideToUtf8(out, buf, sizeof(buf));
            printf("%s\n", buf);
        } else {
            printf("query failed (err=%lu)\n", GetLastError());
        }
    } else if (wcscmp(argv[1], L"log") == 0) {
        WCHAR out[8192] = { 0 };
        ok = DeviceIoControl(h, CTL_LOG, NULL, 0, out, sizeof(out), &bytes, NULL);
        if (ok) {
            WideToUtf8(out, buf, sizeof(buf));
            printf("%s\n", buf);
        } else {
            printf("read failed (err=%lu)\n", GetLastError());
        }
    } else if (wcscmp(argv[1], L"clear") == 0) {
        ok = DeviceIoControl(h, CTL_CLEAR_LOG, NULL, 0, NULL, 0, &bytes, NULL);
        printf(ok ? "log cleared\n" : "clear failed (err=%lu)\n", GetLastError());
    } else {
        printf("unknown command\n");
    }
    CloseHandle(h);
    return 0;
}
