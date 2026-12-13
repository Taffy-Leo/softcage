#include "SoftBox.h"

#pragma warning(disable: 4996)   // ExAllocatePoolWithTag: keep Win10 19041 compatibility

//
// SoftBox minifilter - P1a
//
// Current stage:
//   - control device + IOCTLs (register app / set active / read log)
//   - identify managed processes by image base name
//   - detect write/create intent and compute the virtual path
//     (C:\SoftBox\Apps\<appId>\Files\<original path>)
//   - log the computed path (actual redirection lands in the next step)
//

PFLT_FILTER g_Filter = NULL;
PDEVICE_OBJECT g_ControlDevice = NULL;

WCHAR g_SysVolNt[256];
ULONG g_SysVolChars = 0;

SOFTBOX_APP g_Apps[SOFTBOX_MAX_APPS];
KSPIN_LOCK g_AppLock;

WCHAR g_Log[SOFTBOX_MAX_LOG][512];
ULONG g_LogCount = 0;
KSPIN_LOCK g_LogLock;

static int SbStrCmpI(_In_ const WCHAR* a, _In_ const WCHAR* b);

#define SOFTBOX_MAX_VIRT 4096

typedef struct _VIRT_ENTRY {
    BOOLEAN InUse;
    WCHAR   Path[260];
} VIRT_ENTRY;

static VIRT_ENTRY g_Virt[SOFTBOX_MAX_VIRT];
static ULONG g_VirtNext = 0;
static KSPIN_LOCK g_VirtLock;

static BOOLEAN VirtLookup(_In_ const WCHAR* path)
{
    KIRQL old;
    BOOLEAN found = FALSE;
    ULONG i;

    KeAcquireSpinLock(&g_VirtLock, &old);
    for (i = 0; i < SOFTBOX_MAX_VIRT; i++) {
        if (g_Virt[i].InUse && SbStrCmpI(g_Virt[i].Path, path) == 0) {
            found = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&g_VirtLock, old);
    return found;
}

static void VirtInsert(_In_ const WCHAR* path)
{
    KIRQL old;
    ULONG i;
    ULONG idx;

    KeAcquireSpinLock(&g_VirtLock, &old);
    for (i = 0; i < SOFTBOX_MAX_VIRT; i++) {
        if (g_Virt[i].InUse && SbStrCmpI(g_Virt[i].Path, path) == 0) {
            KeReleaseSpinLock(&g_VirtLock, old);
            return;
        }
    }
    idx = g_VirtNext % SOFTBOX_MAX_VIRT;
    g_VirtNext++;
    g_Virt[idx].InUse = TRUE;
    RtlStringCchCopyNW(g_Virt[idx].Path, 260, path, 259);
    KeReleaseSpinLock(&g_VirtLock, old);
}

static void ScanVirtDirRecurse(_In_ const WCHAR* rel, _In_ ULONG depth)
{
    WCHAR full[1024];
    UNICODE_STRING un;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    UCHAR buf[4096];
    PFILE_DIRECTORY_INFORMATION fi;
    BOOLEAN first = TRUE;

    if (depth > 8) {
        return;
    }
    if (g_SysVolChars == 0) {
        return;
    }
    RtlStringCchCopyW(full, 1024, g_SysVolNt);
    RtlStringCchCatW(full, 1024, rel);
    RtlInitUnicodeString(&un, full);
    InitializeObjectAttributes(&oa, &un, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &iosb,
            NULL, FILE_ATTRIBUTE_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE,
            FILE_OPEN, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
        return;
    }
    for (;;) {
        if (!NT_SUCCESS(ZwQueryDirectoryFile(h, NULL, NULL, NULL, &iosb, buf, sizeof(buf),
                FileDirectoryInformation, FALSE, NULL, first))) {
            break;
        }
        fi = (PFILE_DIRECTORY_INFORMATION)buf;
        for (;;) {
            USHORT n = (USHORT)(fi->FileNameLength / sizeof(WCHAR));
            if (n > 0 && n < 200 && fi->FileName[0] != L'.') {
                WCHAR child[1024];
                RtlStringCchCopyW(child, 1024, rel);
                RtlStringCchCatW(child, 1024, L"\\");
                RtlStringCchCatNW(child, 1024, fi->FileName, n);
                if ((fi->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    ScanVirtDirRecurse(child, depth + 1);
                } else {
                    VirtInsert(child);
                }
            }
            if (fi->NextEntryOffset == 0) {
                break;
            }
            fi = (PFILE_DIRECTORY_INFORMATION)((PUCHAR)fi + fi->NextEntryOffset);
        }
        first = FALSE;
    }
    ZwClose(h);
}

static ULONG SbStrLen(_In_ const WCHAR* s)
{
    ULONG n = 0;
    while (s[n] != 0) {
        n++;
    }
    return n;
}

static int SbStrCmpI(_In_ const WCHAR* a, _In_ const WCHAR* b)
{
    while (*a != 0 && *b != 0) {
        WCHAR ca = RtlUpcaseUnicodeChar(*a);
        WCHAR cb = RtlUpcaseUnicodeChar(*b);
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
        a++;
        b++;
    }
    if (*a == *b) {
        return 0;
    }
    return (*a < *b) ? -1 : 1;
}

static const WCHAR* SbStrRChr(_In_ const WCHAR* s, _In_ WCHAR c)
{
    const WCHAR* last = NULL;
    while (*s != 0) {
        if (*s == c) {
            last = s;
        }
        s++;
    }
    return last;
}

static const WCHAR* SbStrStrI(_In_ const WCHAR* s, _In_ const WCHAR* sub)
{
    while (*s != 0) {
        const WCHAR* a = s;
        const WCHAR* b = sub;
        while (*a != 0 && *b != 0 && RtlUpcaseUnicodeChar(*a) == RtlUpcaseUnicodeChar(*b)) {
            a++;
            b++;
        }
        if (*b == 0) {
            return s;
        }
        s++;
    }
    return NULL;
}

static PSOFTBOX_APP MatchApp(_In_ const WCHAR* baseName);
static PSOFTBOX_APP MatchParentApp(void);
extern HANDLE PsGetProcessInheritedFromUniqueProcessId(_In_ PEPROCESS Process);
extern PUCHAR PsGetProcessImageFileName(_In_ PEPROCESS Process);
static VOID AddLog(_In_ const WCHAR* appId, _In_ const WCHAR* text);
static BOOLEAN SbStartsWithI(_In_ const WCHAR* s, _In_ const WCHAR* prefix);

static LARGE_INTEGER g_RegCookie = { 0 };
static UNICODE_STRING g_RegAltitude = RTL_CONSTANT_STRING(L"385100");

static VIRT_ENTRY g_RegVirt[SOFTBOX_MAX_VIRT];
static ULONG g_RegVirtNext = 0;
static KSPIN_LOCK g_RegVirtLock;

static BOOLEAN RegVirtLookup(_In_ const WCHAR* path)
{
    KIRQL old;
    BOOLEAN found = FALSE;
    ULONG i;

    KeAcquireSpinLock(&g_RegVirtLock, &old);
    for (i = 0; i < SOFTBOX_MAX_VIRT; i++) {
        if (g_RegVirt[i].InUse && SbStrCmpI(g_RegVirt[i].Path, path) == 0) {
            found = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&g_RegVirtLock, old);
    return found;
}

static void RegVirtInsert(_In_ const WCHAR* path)
{
    KIRQL old;
    ULONG i;
    ULONG idx;

    KeAcquireSpinLock(&g_RegVirtLock, &old);
    for (i = 0; i < SOFTBOX_MAX_VIRT; i++) {
        if (g_RegVirt[i].InUse && SbStrCmpI(g_RegVirt[i].Path, path) == 0) {
            KeReleaseSpinLock(&g_RegVirtLock, old);
            return;
        }
    }
    idx = g_RegVirtNext % SOFTBOX_MAX_VIRT;
    g_RegVirtNext++;
    g_RegVirt[idx].InUse = TRUE;
    RtlStringCchCopyNW(g_RegVirt[idx].Path, 260, path, 259);
    KeReleaseSpinLock(&g_RegVirtLock, old);
}

static void EnsureRegKey(_In_ HANDLE root, _In_ const WCHAR* rel)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    HANDLE h = NULL;
    ULONG disp = 0;

    RtlInitUnicodeString(&name, rel);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, root, NULL);
    if (NT_SUCCESS(ZwCreateKey(&h, KEY_CREATE_SUB_KEY | KEY_READ, &oa, 0, NULL, 0, &disp))) {
        if (h != NULL) {
            ZwClose(h);
        }
    }
}

static void CreateRegChain(_In_ HANDLE root, _In_ const WCHAR* relPath)
{
    WCHAR buf[768];
    WCHAR* p;

    RtlStringCchCopyW(buf, 768, relPath);
    for (p = buf; *p != 0; p++) {
        if (*p == L'\\' && p > buf) {
            WCHAR saved = *p;
            *p = 0;
            EnsureRegKey(root, buf);
            *p = saved;
        }
    }
    EnsureRegKey(root, buf);
}

static NTSTATUS SbRegCallback(_In_ PVOID CallbackContext, _In_ PVOID Argument1, _In_ PVOID Argument2)
{
    ULONG code = (ULONG)(ULONG_PTR)Argument1;
    PUNICODE_STRING image = NULL;
    WCHAR baseName[128];
    const WCHAR* base;
    PSOFTBOX_APP app;
    WCHAR path[512];

    UNREFERENCED_PARAMETER(CallbackContext);

    if (code != RegNtPreCreateKeyEx && code != RegNtPreOpenKeyEx) {
        return STATUS_SUCCESS;
    }

    if (!NT_SUCCESS(SeLocateProcessImageName(PsGetCurrentProcess(), &image)) || image == NULL) {
        return STATUS_SUCCESS;
    }
    if (image->Buffer == NULL) {
        ExFreePool(image);
        return STATUS_SUCCESS;
    }
    base = SbStrRChr(image->Buffer, L'\\');
    base = base ? (base + 1) : image->Buffer;
    RtlStringCchCopyNW(baseName, 128, base, 127);
    ExFreePool(image);

    app = MatchApp(baseName);
    if (app == NULL) {
        app = MatchParentApp();
    }
    if (app == NULL || !app->Active) {
        return STATUS_SUCCESS;
    }

    if (code == RegNtPreOpenKeyEx) {
        REG_OPEN_KEY_INFORMATION* oinfo = (REG_OPEN_KEY_INFORMATION*)Argument2;
        if (oinfo != NULL && oinfo->CompleteName != NULL && oinfo->CompleteName->Buffer != NULL &&
            SbStartsWithI(oinfo->CompleteName->Buffer, L"Software\\")) {
            WCHAR shadowPath[768];
            RtlStringCchCopyW(shadowPath, 768, L"Software\\SoftBox\\Apps\\");
            RtlStringCchCatW(shadowPath, 768, app->AppId);
            RtlStringCchCatW(shadowPath, 768, L"\\Reg\\");
            RtlStringCchCatW(shadowPath, 768, oinfo->CompleteName->Buffer + 9);
            if (RegVirtLookup(shadowPath)) {
                HANDLE rootHandle = NULL;
                if (NT_SUCCESS(ObOpenObjectByPointer(oinfo->RootObject, OBJ_KERNEL_HANDLE, NULL,
                                                     KEY_READ, NULL, KernelMode, &rootHandle))) {
                    OBJECT_ATTRIBUTES oa;
                    UNICODE_STRING name;
                    HANDLE h = NULL;
                    RtlInitUnicodeString(&name, shadowPath);
                    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                               rootHandle, NULL);
                    if (NT_SUCCESS(ZwOpenKey(&h, oinfo->DesiredAccess, &oa))) {
                        PVOID keyObj = NULL;
                        if (NT_SUCCESS(ObReferenceObjectByHandle(h, 0, NULL, KernelMode, &keyObj, NULL))) {
                            if (oinfo->ResultObject != NULL) {
                                *oinfo->ResultObject = keyObj;
                            }
                            ZwClose(h);
                            ZwClose(rootHandle);
                            return STATUS_CALLBACK_BYPASS;
                        }
                    }
                    if (h != NULL) {
                        ZwClose(h);
                    }
                    ZwClose(rootHandle);
                }
            }
        }
        return STATUS_SUCCESS;
    }

    {
        REG_CREATE_KEY_INFORMATION* info = (REG_CREATE_KEY_INFORMATION*)Argument2;
        if (info == NULL || info->CompleteName == NULL || info->CompleteName->Buffer == NULL) {
            return STATUS_SUCCESS;
        }

        RtlStringCchCopyW(path, 512, L"REG:");
        {
            ULONG n = info->CompleteName->Length / sizeof(WCHAR);
            ULONG i;
            if (n > 480) {
                n = 480;
            }
            for (i = 0; i < n; i++) {
                path[4 + i] = info->CompleteName->Buffer[i];
            }
            path[4 + n] = 0;
        }

        if (SbStartsWithI(info->CompleteName->Buffer, L"Software\\SoftBox\\Apps\\")) {
            return STATUS_SUCCESS; // already in the shadow tree (internal creates)
        }

        {
            BOOLEAN writeOpen = (info->DesiredAccess & (KEY_SET_VALUE | KEY_CREATE_SUB_KEY | KEY_CREATE_LINK | DELETE)) != 0;
            if (writeOpen && SbStartsWithI(info->CompleteName->Buffer, L"Software\\")) {
                WCHAR newPath[768];
                WCHAR chain[768];
                UNICODE_STRING shadowName;
                ULONG disposition = 0;
                NTSTATUS s;
                HANDLE rootHandle = NULL;

                RtlStringCchCopyW(chain, 768, L"Software\\SoftBox\\Apps\\");
                RtlStringCchCatW(chain, 768, app->AppId);
                RtlStringCchCatW(chain, 768, L"\\Reg");

                RtlStringCchCopyW(newPath, 768, L"Software\\SoftBox\\Apps\\");
                RtlStringCchCatW(newPath, 768, app->AppId);
                RtlStringCchCatW(newPath, 768, L"\\Reg\\");
                RtlStringCchCatW(newPath, 768, info->CompleteName->Buffer + 9);
                RtlInitUnicodeString(&shadowName, newPath);

                s = ObOpenObjectByPointer(info->RootObject, OBJ_KERNEL_HANDLE, NULL,
                                          KEY_CREATE_SUB_KEY | KEY_READ, NULL, KernelMode, &rootHandle);
                if (NT_SUCCESS(s) && rootHandle != NULL) {
                    OBJECT_ATTRIBUTES oa;
                    HANDLE h = NULL;

                    CreateRegChain(rootHandle, chain);
                    InitializeObjectAttributes(&oa, &shadowName, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                               rootHandle, NULL);
                    s = ZwCreateKey(&h, info->DesiredAccess, &oa, 0, info->Class,
                                    info->CreateOptions, &disposition);
                    if (NT_SUCCESS(s) && h != NULL) {
                        PVOID keyObj = NULL;
                        s = ObReferenceObjectByHandle(h, 0, NULL, KernelMode, &keyObj, NULL);
                        if (NT_SUCCESS(s) && keyObj != NULL) {
                            if (info->ResultObject != NULL) {
                                *info->ResultObject = keyObj;
                            }
                            if (info->Disposition != NULL) {
                                *info->Disposition = disposition;
                            }
                            ZwClose(h);
                            ZwClose(rootHandle);
                            RtlStringCchCatW(path, 512, L" -> shadow(BYPASS)");
                            AddLog(app->AppId, path);
                            RegVirtInsert(newPath);
                            return STATUS_CALLBACK_BYPASS;
                        }
                        ZwClose(h);
                    }
                    ZwClose(rootHandle);
                }
            }
        }

        AddLog(app->AppId, path);
        return STATUS_SUCCESS;
    }
}

static VOID AddLog(_In_ const WCHAR* appId, _In_ const WCHAR* text)
{
    KIRQL old;
    ULONG idx;

    KeAcquireSpinLock(&g_LogLock, &old);
    idx = g_LogCount % SOFTBOX_MAX_LOG;
    RtlStringCchCopyW(g_Log[idx], 512, L"[");
    RtlStringCchCatW(g_Log[idx], 512, appId);
    RtlStringCchCatW(g_Log[idx], 512, L"] ");
    RtlStringCchCatW(g_Log[idx], 512, text);
    g_LogCount++;
    KeReleaseSpinLock(&g_LogLock, old);
}

static NTSTATUS GetSystemVolumeName(VOID)
{
    UNICODE_STRING sym;
    UNICODE_STRING target;
    OBJECT_ATTRIBUTES oa;
    HANDLE h;
    WCHAR buf[256];
    NTSTATUS status;
    size_t chars;

    RtlInitUnicodeString(&sym, L"\\??\\C:");
    InitializeObjectAttributes(&oa, &sym, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenSymbolicLinkObject(&h, GENERIC_READ, &oa);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    target.Buffer = buf;
    target.Length = 0;
    target.MaximumLength = sizeof(buf) - sizeof(WCHAR);
    status = ZwQuerySymbolicLinkObject(h, &target, NULL);
    ZwClose(h);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    buf[target.Length / sizeof(WCHAR)] = 0;
    RtlStringCchCopyW(g_SysVolNt, 256, buf);
    if (NT_SUCCESS(RtlStringCchLengthW(g_SysVolNt, 256, &chars))) {
        g_SysVolChars = (ULONG)chars;
    }
    return STATUS_SUCCESS;
}

static PSOFTBOX_APP MatchApp(_In_ const WCHAR* baseName)
{
    KIRQL old;
    PSOFTBOX_APP found = NULL;

    KeAcquireSpinLock(&g_AppLock, &old);
    for (ULONG i = 0; i < SOFTBOX_MAX_APPS; i++) {
        if (!g_Apps[i].InUse) {
            continue;
        }
        if (SbStrCmpI(g_Apps[i].ImageName, baseName) == 0) {
            found = &g_Apps[i];
            break;
        }
    }
    KeReleaseSpinLock(&g_AppLock, old);
    return found;
}

static PSOFTBOX_APP MatchParentApp(void)
{
    PEPROCESS cur = PsGetCurrentProcess();
    HANDLE pid = PsGetProcessInheritedFromUniqueProcessId(cur);
    PEPROCESS parent = NULL;
    PUCHAR name;
    WCHAR wname[32];
    int i;
    PSOFTBOX_APP app = NULL;

    if (pid == NULL) {
        return NULL;
    }
    if (!NT_SUCCESS(PsLookupProcessByProcessId(pid, &parent))) {
        return NULL;
    }
    name = PsGetProcessImageFileName(parent);
    if (name != NULL && name[0] != 0) {
        for (i = 0; i < 31 && name[i] != 0; i++) {
            wname[i] = (WCHAR)(UCHAR)name[i];
        }
        wname[i] = 0;
        app = MatchApp(wname);
    }
    ObDereferenceObject(parent);
    return app;
}

static BOOLEAN IsWriteIntent(_In_ PFLT_CALLBACK_DATA Data)
{
    ULONG access;
    ULONG disp;

    if (Data->Iopb->Parameters.Create.SecurityContext == NULL) {
        return FALSE;
    }
    access = Data->Iopb->Parameters.Create.SecurityContext->DesiredAccess;
    disp = (Data->Iopb->Parameters.Create.Options >> 24) & 0xFF;

    if (access & (FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA |
                  FILE_WRITE_ATTRIBUTES | DELETE | WRITE_DAC | GENERIC_WRITE | GENERIC_ALL)) {
        return TRUE;
    }
    return disp != FILE_OPEN && disp != FILE_OPEN_BY_FILE_ID;
}

static const WCHAR* SbStrStr(_In_ const WCHAR* s, _In_ const WCHAR* sub)
{
    while (*s != 0) {
        const WCHAR* a = s;
        const WCHAR* b = sub;
        while (*a != 0 && *b != 0 && *a == *b) {
            a++;
            b++;
        }
        if (*b == 0) {
            return s;
        }
        s++;
    }
    return NULL;
}

static BOOLEAN SbStartsWithI(_In_ const WCHAR* s, _In_ const WCHAR* prefix)
{
    while (*prefix != 0) {
        if (*s == 0) {
            return FALSE;
        }
        if (RtlUpcaseUnicodeChar(*s) != RtlUpcaseUnicodeChar(*prefix)) {
            return FALSE;
        }
        s++;
        prefix++;
    }
    return TRUE;
}

static void CreateOneDir(_In_ PCFLT_RELATED_OBJECTS FltObjects, _In_ const WCHAR* path)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    PFILE_OBJECT fo = NULL;
    NTSTATUS status;

    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = FltCreateFileEx2(g_Filter, FltObjects->Instance, &h, &fo,
        FILE_ADD_FILE | FILE_LIST_DIRECTORY | SYNCHRONIZE,
        &oa, &iosb, NULL, FILE_ATTRIBUTE_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT,
        NULL, 0, 0, NULL);
    if (NT_SUCCESS(status)) {
        if (h != NULL) {
            FltClose(h);
        }
        if (fo != NULL) {
            ObDereferenceObject(fo);
        }
    }
}

static void CreateDirChain(_In_ PCFLT_RELATED_OBJECTS FltObjects, _In_ const WCHAR* fullPath)
{
    WCHAR buf[768];
    WCHAR* soft;
    WCHAR* last;
    WCHAR* p;

    if (!NT_SUCCESS(RtlStringCchCopyW(buf, 768, fullPath))) {
        return;
    }
    soft = (WCHAR*)SbStrStr(buf, L"\\SoftBox\\Apps\\");
    if (soft == NULL) {
        return;
    }
    last = (WCHAR*)SbStrRChr(buf, L'\\');
    if (last == NULL) {
        return;
    }
    *last = 0;
    for (p = soft + 1; *p != 0; p++) {
        if (*p == L'\\') {
            WCHAR saved = *p;
            *p = 0;
            CreateOneDir(FltObjects, buf);
            *p = saved;
        }
    }
    CreateOneDir(FltObjects, buf);
}

static FLT_PREOP_CALLBACK_STATUS RedirectCreate(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ const WCHAR* virtPath,
    _In_ BOOLEAN allowMiss
    )
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK iosb;
    HANDLE h = NULL;
    PFILE_OBJECT fo = NULL;
    NTSTATUS status;
    ULONG access;
    ULONG share;
    ULONG disp;
    ULONG opts;

    RtlInitUnicodeString(&name, virtPath);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    access = Data->Iopb->Parameters.Create.SecurityContext->DesiredAccess;
    share = Data->Iopb->Parameters.Create.ShareAccess;
    disp = (Data->Iopb->Parameters.Create.Options >> 24) & 0xFF;
    opts = Data->Iopb->Parameters.Create.Options & 0x00FFFFFF;

    status = FltCreateFileEx2(g_Filter, FltObjects->Instance, &h, &fo,
        access, &oa, &iosb, NULL, FILE_ATTRIBUTE_NORMAL, share, disp, opts,
        NULL, 0, 0, NULL);
    if (NT_SUCCESS(status)) {
        Data->IoStatus.Status = STATUS_SUCCESS;
        Data->IoStatus.Information = (ULONG_PTR)fo;
        if (h != NULL) {
            FltClose(h);
        }
        return FLT_PREOP_COMPLETE;
    }

    // Read merge: virtual layer miss means "fall through to the real path".
    if (allowMiss) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    DbgPrint("SoftBox: redirect failed 0x%08X %ls\n", status, virtPath);
    Data->IoStatus.Status = status;
    Data->IoStatus.Information = 0;
    return FLT_PREOP_COMPLETE;
}

static FLT_PREOP_CALLBACK_STATUS
SoftBoxPreCreate(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
    )
{
    WCHAR baseName[128];
    PUNICODE_STRING image = NULL;
    PFLT_FILE_NAME_INFORMATION nameInfo = NULL;
    PSOFTBOX_APP app;
    NTSTATUS status;
    const WCHAR* base;
    const WCHAR* rel;
    WCHAR virt[768];
    WCHAR virtRel[768];

    UNREFERENCED_PARAMETER(CompletionContext);

    if (g_SysVolChars == 0) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    status = FltGetFileNameInformation(Data,
        FLT_FILE_NAME_NORMALIZED | FLT_FILE_NAME_QUERY_DEFAULT, &nameInfo);
    if (!NT_SUCCESS(status) || nameInfo == NULL) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    // Already inside the virtual root: never redirect again (prevents recursion).
    if (SbStrStr(nameInfo->Name.Buffer, L"\\SoftBox\\Apps\\") != NULL) {
        FltReleaseFileNameInformation(nameInfo);
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    // P1b: writes are redirected; reads merge virtual layer with real files.

    if (!NT_SUCCESS(SeLocateProcessImageName(PsGetCurrentProcess(), &image)) || image == NULL) {
        FltReleaseFileNameInformation(nameInfo);
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }
    if (image->Buffer == NULL) {
        ExFreePool(image);
        FltReleaseFileNameInformation(nameInfo);
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    base = SbStrRChr(image->Buffer, L'\\');
    base = base ? (base + 1) : image->Buffer;
    RtlStringCchCopyNW(baseName, 128, base, 127);
    ExFreePool(image);

    app = MatchApp(baseName);
    if (app == NULL) {
        app = MatchParentApp();
    }
    if (app == NULL || !app->Active) {
        FltReleaseFileNameInformation(nameInfo);
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    if ((ULONG)(nameInfo->Name.Length / sizeof(WCHAR)) > g_SysVolChars &&
        SbStartsWithI(nameInfo->Name.Buffer, g_SysVolNt)) {
        rel = nameInfo->Name.Buffer + g_SysVolChars;
        RtlStringCchCopyW(virtRel, 768, L"\\SoftBox\\Apps\\");
        RtlStringCchCatW(virtRel, 768, app->AppId);
        RtlStringCchCatW(virtRel, 768, L"\\Files");
        RtlStringCchCatW(virtRel, 768, rel);
        RtlStringCchCopyW(virt, 768, g_SysVolNt);
        RtlStringCchCatW(virt, 768, virtRel);
        FltReleaseFileNameInformation(nameInfo);

        // Directory open: if the virtual-layer directory exists, redirect the
        // directory handle to it (virtual-first), so directory enumeration sees
        // virtual entries without touching the query output buffer.
        if (((Data->Iopb->Parameters.Create.Options & 0x00FFFFFF) & FILE_DIRECTORY_FILE) != 0) {
            UNICODE_STRING vun;
            OBJECT_ATTRIBUTES voa;
            IO_STATUS_BLOCK viosb;
            HANDLE vh = NULL;

            RtlInitUnicodeString(&vun, virt);
            InitializeObjectAttributes(&voa, &vun, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
            if (NT_SUCCESS(ZwCreateFile(&vh, FILE_LIST_DIRECTORY | SYNCHRONIZE, &voa, &viosb,
                    NULL, FILE_ATTRIBUTE_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    FILE_OPEN, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0))) {
                UNICODE_STRING vnew;
                ZwClose(vh);
                RtlInitUnicodeString(&vnew, virtRel);
                if (NT_SUCCESS(IoReplaceFileObjectName(Data->Iopb->TargetFileObject,
                        vnew.Buffer, vnew.Length))) {
                    AddLog(app->AppId, L"DIR-REDIR");
                    return FLT_PREOP_SUCCESS_NO_CALLBACK;
                }
            }
        }

        if (IsWriteIntent(Data)) {
            UNICODE_STRING newName;
            CreateDirChain(FltObjects, virt);
            RtlInitUnicodeString(&newName, virtRel);
            status = IoReplaceFileObjectName(Data->Iopb->TargetFileObject,
                                             newName.Buffer, newName.Length);
            if (NT_SUCCESS(status)) {
                AddLog(app->AppId, virt);
                VirtInsert(virtRel);
            } else {
                AddLog(app->AppId, L"(rename failed)");
            }
            return FLT_PREOP_SUCCESS_NO_CALLBACK;
        }
        // Read merge: only files known present in the virtual layer are redirected;
        // the rest fall through to the real path (no synchronous I/O here).
        if (VirtLookup(virtRel)) {
            UNICODE_STRING newName;
            RtlInitUnicodeString(&newName, virtRel);
            IoReplaceFileObjectName(Data->Iopb->TargetFileObject,
                                    newName.Buffer, newName.Length);
        }
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    FltReleaseFileNameInformation(nameInfo);
    return FLT_PREOP_SUCCESS_NO_CALLBACK;
}

static FLT_PREOP_CALLBACK_STATUS
SoftBoxPreSetInformation(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Flt_CompletionContext_Outptr_ PVOID* CompletionContext
    )
{
    FILE_INFORMATION_CLASS cls;
    FILE_RENAME_INFORMATION* r;
    PUNICODE_STRING image = NULL;
    WCHAR baseName[128];
    const WCHAR* base;
    PSOFTBOX_APP app;
    WCHAR newName[768];
    WCHAR srcBuf[768];
    const WCHAR* src;
    ULONG n;
    ULONG newLen;
    ULONG need;
    UCHAR stackBuf[512];
    FILE_RENAME_INFORMATION* nr;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(CompletionContext);

    cls = Data->Iopb->Parameters.SetFileInformation.FileInformationClass;
    if (cls != FileRenameInformation && cls != FileRenameInformationEx) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }
    r = (FILE_RENAME_INFORMATION*)Data->Iopb->Parameters.SetFileInformation.InfoBuffer;
    if (r == NULL || r->RootDirectory != NULL) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }
    if (r->FileNameLength < sizeof(WCHAR) || r->FileNameLength > 700 * sizeof(WCHAR)) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    n = r->FileNameLength / sizeof(WCHAR);
    if (n > 767) {
        n = 767;
    }
    RtlCopyMemory(srcBuf, r->FileName, n * sizeof(WCHAR));
    srcBuf[n] = 0;
    if (SbStrStr(srcBuf, L"\\SoftBox\\Apps\\") != NULL) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK; // recursion guard
    }

    if (!NT_SUCCESS(SeLocateProcessImageName(PsGetCurrentProcess(), &image)) || image == NULL) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }
    if (image->Buffer == NULL) {
        ExFreePool(image);
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }
    base = SbStrRChr(image->Buffer, L'\\');
    base = base ? (base + 1) : image->Buffer;
    RtlStringCchCopyNW(baseName, 128, base, 127);
    ExFreePool(image);

    app = MatchApp(baseName);
    if (app == NULL) {
        app = MatchParentApp();
    }
    if (app == NULL || !app->Active) {
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    }

    {
        WCHAR rel[768];
        src = srcBuf;
        if (SbStartsWithI(src, L"\\??\\")) {
            src += 4;
        }
        if (src[0] >= L'A' && src[0] <= L'Z' && src[1] == L':') {
            RtlStringCchCopyW(rel, 768, src + 2);
        } else if (src[0] == L'\\') {
            RtlStringCchCopyW(rel, 768, src);
        } else {
            return FLT_PREOP_SUCCESS_NO_CALLBACK;
        }
        RtlStringCchCopyW(newName, 768, g_SysVolNt);
        RtlStringCchCatW(newName, 768, L"\\SoftBox\\Apps\\");
        RtlStringCchCatW(newName, 768, app->AppId);
        RtlStringCchCatW(newName, 768, L"\\Files");
        RtlStringCchCatW(newName, 768, rel);
    }

    newLen = (ULONG)(SbStrLen(newName) * sizeof(WCHAR));
    need = (ULONG)FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName) + newLen;
    if (need <= sizeof(stackBuf)) {
        nr = (FILE_RENAME_INFORMATION*)stackBuf;
    } else {
        nr = (FILE_RENAME_INFORMATION*)ExAllocatePoolWithTag(NonPagedPool, need, SOFTBOX_TAG);
        if (nr == NULL) {
            return FLT_PREOP_SUCCESS_NO_CALLBACK;
        }
    }
    nr->ReplaceIfExists = TRUE;
    nr->RootDirectory = NULL;
    nr->FileNameLength = newLen;
    RtlCopyMemory(nr->FileName, newName, newLen);

    status = FltSetInformationFile(FltObjects->Instance, Data->Iopb->TargetFileObject,
        nr, need, FileRenameInformation);
    if (nr != (FILE_RENAME_INFORMATION*)stackBuf) {
        ExFreePoolWithTag(nr, SOFTBOX_TAG);
    }

    Data->IoStatus.Status = status;
    Data->IoStatus.Information = 0;
    return FLT_PREOP_COMPLETE;
}

static const FLT_OPERATION_REGISTRATION g_Callbacks[] = {
    { IRP_MJ_CREATE, 0, SoftBoxPreCreate, NULL },
    { IRP_MJ_SET_INFORMATION, 0, SoftBoxPreSetInformation, NULL },
    { IRP_MJ_OPERATION_END }
};

static const FLT_REGISTRATION g_Registration = {
    sizeof(FLT_REGISTRATION),
    FLT_REGISTRATION_VERSION,
    0,
    NULL,
    g_Callbacks,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL, NULL, NULL, NULL, NULL, NULL
};

// ---------------- control device ----------------

static NTSTATUS ControlCreateClose(_In_ PDEVICE_OBJECT DeviceObject, _Inout_ PIRP Irp)
{
    UNREFERENCED_PARAMETER(DeviceObject);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS ControlDeviceControl(_In_ PDEVICE_OBJECT DeviceObject, _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(Irp);
    ULONG code = stack->Parameters.DeviceIoControl.IoControlCode;
    PVOID inBuf = Irp->AssociatedIrp.SystemBuffer;
    ULONG inLen = stack->Parameters.DeviceIoControl.InputBufferLength;
    ULONG outLen = stack->Parameters.DeviceIoControl.OutputBufferLength;
    ULONG info = 0;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    KIRQL old;

    UNREFERENCED_PARAMETER(DeviceObject);

    switch (code) {
    case SOFTBOX_IOCTL_REGISTER:
        if (inLen >= sizeof(SOFTBOX_REGISTER_INPUT)) {
            PSOFTBOX_REGISTER_INPUT in = (PSOFTBOX_REGISTER_INPUT)inBuf;
            int slot = -1;
            KeAcquireSpinLock(&g_AppLock, &old);
            for (int i = 0; i < SOFTBOX_MAX_APPS; i++) {
                if (g_Apps[i].InUse && SbStrCmpI(g_Apps[i].AppId, in->AppId) == 0) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0) {
                for (int i = 0; i < SOFTBOX_MAX_APPS; i++) {
                    if (!g_Apps[i].InUse) {
                        slot = i;
                        break;
                    }
                }
            }
            if (slot >= 0) {
                PSOFTBOX_APP a = &g_Apps[slot];
                RtlZeroMemory(a, sizeof(*a));
                a->InUse = TRUE;
                a->Active = in->Active;
                RtlStringCchCopyNW(a->AppId, 64, in->AppId, 63);
                RtlStringCchCopyNW(a->ImageName, 128, in->ImageName, 127);
                status = STATUS_SUCCESS;
            } else {
                status = STATUS_INSUFFICIENT_RESOURCES;
            }
            KeReleaseSpinLock(&g_AppLock, old);
            if (NT_SUCCESS(status)) {
                WCHAR vrel[512];
                RtlStringCchCopyW(vrel, 512, L"\\SoftBox\\Apps\\");
                RtlStringCchCatW(vrel, 512, in->AppId);
                RtlStringCchCatW(vrel, 512, L"\\Files");
                ScanVirtDirRecurse(vrel, 0);
                AddLog(in->AppId, L"SCAN-DONE");
            }
        }
        break;

    case SOFTBOX_IOCTL_SET_ACTIVE:
        if (inLen >= sizeof(SOFTBOX_ACTIVE_INPUT)) {
            PSOFTBOX_ACTIVE_INPUT in = (PSOFTBOX_ACTIVE_INPUT)inBuf;
            KeAcquireSpinLock(&g_AppLock, &old);
            status = STATUS_NOT_FOUND;
            for (ULONG i = 0; i < SOFTBOX_MAX_APPS; i++) {
                if (g_Apps[i].InUse && SbStrCmpI(g_Apps[i].AppId, in->AppId) == 0) {
                    g_Apps[i].Active = in->Active;
                    status = STATUS_SUCCESS;
                    break;
                }
            }
            KeReleaseSpinLock(&g_AppLock, old);
        }
        break;

    case SOFTBOX_IOCTL_QUERY: {
        WCHAR out[256];
        ULONG used = 0;
        out[0] = 0;
        KeAcquireSpinLock(&g_AppLock, &old);
        for (ULONG i = 0; i < SOFTBOX_MAX_APPS && used < 240; i++) {
            if (!g_Apps[i].InUse) {
                continue;
            }
            WCHAR line[200];
            RtlStringCchCopyW(line, 200, g_Apps[i].AppId);
            RtlStringCchCatW(line, 200, L"|");
            RtlStringCchCatW(line, 200, g_Apps[i].ImageName);
            RtlStringCchCatW(line, 200, g_Apps[i].Active ? L"|1;" : L"|0;");
            RtlStringCchCatW(out, 256, line);
            used = (ULONG)SbStrLen(out);
        }
        KeReleaseSpinLock(&g_AppLock, old);
        if (outLen >= (ULONG)((SbStrLen(out) + 1) * sizeof(WCHAR))) {
            RtlStringCchCopyW((WCHAR*)Irp->AssociatedIrp.SystemBuffer, outLen / sizeof(WCHAR), out);
            info = (ULONG)((SbStrLen(out) + 1) * sizeof(WCHAR));
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;
    }

    case SOFTBOX_IOCTL_LOG: {
        WCHAR out[4096];
        ULONG used = 0;
        out[0] = 0;
        KeAcquireSpinLock(&g_LogLock, &old);
        ULONG start = (g_LogCount > SOFTBOX_MAX_LOG) ? (g_LogCount - SOFTBOX_MAX_LOG) : 0;
        for (ULONG i = start; i < g_LogCount && used < 3800; i++) {
            WCHAR line[600];
            RtlStringCchCopyW(line, 600, g_Log[i % SOFTBOX_MAX_LOG]);
            RtlStringCchCatW(line, 600, L"\r\n");
            RtlStringCchCatW(out, 4096, line);
            used = (ULONG)SbStrLen(out);
        }
        KeReleaseSpinLock(&g_LogLock, old);
        if (outLen >= (ULONG)((SbStrLen(out) + 1) * sizeof(WCHAR))) {
            RtlStringCchCopyW((WCHAR*)Irp->AssociatedIrp.SystemBuffer, outLen / sizeof(WCHAR), out);
            info = (ULONG)((SbStrLen(out) + 1) * sizeof(WCHAR));
            status = STATUS_SUCCESS;
        } else {
            status = STATUS_BUFFER_TOO_SMALL;
        }
        break;
    }

    case SOFTBOX_IOCTL_CLEAR_LOG:
        KeAcquireSpinLock(&g_LogLock, &old);
        g_LogCount = 0;
        KeReleaseSpinLock(&g_LogLock, old);
        status = STATUS_SUCCESS;
        break;

    default:
        break;
    }

    Irp->IoStatus.Status = status;
    Irp->IoStatus.Information = info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return status;
}

static VOID DriverUnload(_In_ PDRIVER_OBJECT DriverObject)
{
    UNICODE_STRING symName;

    UNREFERENCED_PARAMETER(DriverObject);

    if (g_RegCookie.QuadPart != 0) {
        CmUnRegisterCallback(g_RegCookie);
        g_RegCookie.QuadPart = 0;
    }

    if (g_Filter != NULL) {
        FltUnregisterFilter(g_Filter);
        g_Filter = NULL;
    }
    RtlInitUnicodeString(&symName, L"\\DosDevices\\SoftBox");
    IoDeleteSymbolicLink(&symName);
    if (g_ControlDevice != NULL) {
        IoDeleteDevice(g_ControlDevice);
        g_ControlDevice = NULL;
    }
}

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT DriverObject,
    _In_ PUNICODE_STRING RegistryPath
    )
{
    UNICODE_STRING devName;
    UNICODE_STRING symName;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(RegistryPath);

    KeInitializeSpinLock(&g_AppLock);
    KeInitializeSpinLock(&g_LogLock);
    KeInitializeSpinLock(&g_VirtLock);
    KeInitializeSpinLock(&g_RegVirtLock);
    RtlZeroMemory(g_Apps, sizeof(g_Apps));
    RtlZeroMemory(g_Log, sizeof(g_Log));
    RtlZeroMemory(g_Virt, sizeof(g_Virt));
    RtlZeroMemory(g_RegVirt, sizeof(g_RegVirt));
    g_VirtNext = 0;
    g_RegVirtNext = 0;
    g_LogCount = 0;
    g_SysVolNt[0] = 0;
    g_SysVolChars = 0;

    GetSystemVolumeName();

    RtlInitUnicodeString(&devName, L"\\Device\\SoftBox");
    status = IoCreateDevice(DriverObject, 0, &devName, FILE_DEVICE_UNKNOWN,
                            FILE_DEVICE_SECURE_OPEN, FALSE, &g_ControlDevice);
    if (!NT_SUCCESS(status)) {
        return status;
    }
    g_ControlDevice->Flags |= DO_BUFFERED_IO;

    RtlInitUnicodeString(&symName, L"\\DosDevices\\SoftBox");
    status = IoCreateSymbolicLink(&symName, &devName);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(g_ControlDevice);
        g_ControlDevice = NULL;
        return status;
    }

    DriverObject->MajorFunction[IRP_MJ_CREATE] = ControlCreateClose;
    DriverObject->MajorFunction[IRP_MJ_CLOSE] = ControlCreateClose;
    DriverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = ControlDeviceControl;
    DriverObject->DriverUnload = DriverUnload;

    status = FltRegisterFilter(DriverObject, &g_Registration, &g_Filter);
    if (!NT_SUCCESS(status)) {
        IoDeleteSymbolicLink(&symName);
        IoDeleteDevice(g_ControlDevice);
        g_ControlDevice = NULL;
        return status;
    }

    status = CmRegisterCallbackEx(SbRegCallback, &g_RegAltitude, DriverObject, NULL, &g_RegCookie, NULL);
    if (!NT_SUCCESS(status)) {
        DbgPrint("SoftBox: CmRegisterCallbackEx failed 0x%08X\n", status);
    }

    status = FltStartFiltering(g_Filter);
    if (!NT_SUCCESS(status)) {
        FltUnregisterFilter(g_Filter);
        g_Filter = NULL;
        IoDeleteSymbolicLink(&symName);
        IoDeleteDevice(g_ControlDevice);
        g_ControlDevice = NULL;
        return status;
    }

    DbgPrint("SoftBox: started, system volume = %ls\n", g_SysVolNt);
    return STATUS_SUCCESS;
}
