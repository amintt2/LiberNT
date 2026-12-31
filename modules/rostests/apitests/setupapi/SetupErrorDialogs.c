/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the file error dialogs, the reboot check and the user directory identifiers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <setupapi.h>

static WCHAR LastTitle[64];
static UINT DialogCount;
static WORD DialogAnswer = IDCANCEL;

static LRESULT CALLBACK
CbtHook(INT Code, WPARAM wParam, LPARAM lParam)
{
    WCHAR Class[16];

    if (Code == HCBT_ACTIVATE && GetClassNameW((HWND)wParam, Class, ARRAYSIZE(Class)) && !wcscmp(Class, L"#32770"))
    {
        GetWindowTextW((HWND)wParam, LastTitle, ARRAYSIZE(LastTitle));
        DialogCount++;
        PostMessageW((HWND)wParam, WM_COMMAND, DialogAnswer, 0);
    }
    return CallNextHookEx(NULL, Code, wParam, lParam);
}

static VOID
CheckDialog(UINT Result, const WCHAR *Title, const char *Name)
{
    ok(DialogCount == 1, "%s: %u dialogs\n", Name, DialogCount);
    ok(Result == DPROMPT_CANCEL, "%s: result %u\n", Name, Result);
    ok(!wcscmp(LastTitle, Title), "%s: title '%ls'\n", Name, LastTitle);
    DialogCount = 0;
    LastTitle[0] = UNICODE_NULL;
}

static VOID
TestDialogs(VOID)
{
    const DWORD Style = IDF_NOBEEP | IDF_NOFOREGROUND;
    DWORD Size = 0;
    HHOOK Hook;

    Hook = SetWindowsHookExW(WH_CBT, CbtHook, NULL, GetCurrentThreadId());
    ok(Hook != NULL, "Error %lu\n", GetLastError());
    if (!Hook)
        return;

    CheckDialog(SetupDeleteErrorW(NULL, L"Title 1", L"C:\\file", ERROR_ACCESS_DENIED, Style), L"Title 1", "SetupDeleteErrorW");
    CheckDialog(SetupDeleteErrorA(NULL, "Title 2", "C:\\file", ERROR_ACCESS_DENIED, Style), L"Title 2", "SetupDeleteErrorA");
    CheckDialog(SetupRenameErrorW(NULL, L"Title 3", L"C:\\a", L"C:\\b", ERROR_ACCESS_DENIED, Style), L"Title 3", "SetupRenameErrorW");
    CheckDialog(SetupRenameErrorA(NULL, "Title 4", "C:\\a", "C:\\b", ERROR_ACCESS_DENIED, Style), L"Title 4", "SetupRenameErrorA");
    CheckDialog(SetupBackupErrorW(NULL, L"Title 5", L"C:\\a", NULL, ERROR_ACCESS_DENIED, Style), L"Title 5", "SetupBackupErrorW");
    CheckDialog(SetupBackupErrorA(NULL, "Title 6", "C:\\a", NULL, ERROR_ACCESS_DENIED, Style), L"Title 6", "SetupBackupErrorA");
    CheckDialog(SetupCopyErrorW(NULL, L"Title 7", L"Disk", L"C:\\", L"file", L"C:\\b", ERROR_ACCESS_DENIED, Style, NULL, 0, &Size),
                L"Title 7", "SetupCopyErrorW");
    CheckDialog(SetupCopyErrorA(NULL, "Title 8", "Disk", "C:\\", "file", "C:\\b", ERROR_ACCESS_DENIED, Style, NULL, 0, &Size),
                L"Title 8", "SetupCopyErrorA");
    UnhookWindowsHookEx(Hook);
}

static VOID
TestReboot(VOID)
{
    WCHAR Temp[MAX_PATH], Source[MAX_PATH], Target[MAX_PATH];
    BOOL InUse = 0x55;
    HSPFILEQ Queue;
    INT Result;

    Queue = SetupOpenFileQueue();
    ok(Queue != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    Result = SetupPromptReboot(Queue, NULL, TRUE);
    ok(Result == 0, "Result %d, error %lu\n", Result, GetLastError());
    ok(SetupCloseFileQueue(Queue), "Error %lu\n", GetLastError());

    SetLastError(0xdeadbeef);
    Result = SetupPromptReboot(NULL, NULL, TRUE);
    ok(Result == -1, "Result %d\n", Result);
    ok(GetLastError() != 0xdeadbeef, "No error was set\n");

    ok(GetTempPathW(ARRAYSIZE(Temp), Temp) && GetTempFileNameW(Temp, L"lnt", 0, Source) &&
       GetTempFileNameW(Temp, L"lnt", 0, Target), "Error %lu\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(SetupInstallFileExW(NULL, NULL, Source, NULL, Target, SP_COPY_SOURCE_ABSOLUTE, NULL, NULL, &InUse), "Error %lu\n", GetLastError());
    ok(InUse == FALSE, "FileWasInUse is %d\n", InUse);
    DeleteFileW(Source);
    DeleteFileW(Target);
}

static UINT ExitCalls;
static BOOL ShutdownEnabledInCall;

static BOOL
IsShutdownEnabled(VOID)
{
    PRIVILEGE_SET Set = { 1, PRIVILEGE_SET_ALL_NECESSARY };
    BOOL Enabled = FALSE;
    HANDLE Token;

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        return FALSE;
    LookupPrivilegeValueW(NULL, L"SeShutdownPrivilege", &Set.Privilege[0].Luid);
    PrivilegeCheck(Token, &Set, &Enabled);
    CloseHandle(Token);
    return Enabled;
}

static BOOL WINAPI
FailingExitWindowsEx(UINT Flags, DWORD Reason)
{
    ExitCalls++;
    ShutdownEnabledInCall = IsShutdownEnabled();
    SetLastError(ERROR_SHUTDOWN_IN_PROGRESS);
    return FALSE;
}

/* The place where setupapi keeps the address of ExitWindowsEx, or NULL */
static PVOID *
FindExitImport(VOID)
{
    PBYTE Base = (PBYTE)GetModuleHandleW(L"setupapi.dll");
    PVOID Function = (PVOID)GetProcAddress(GetModuleHandleW(L"user32.dll"), "ExitWindowsEx");
    PIMAGE_NT_HEADERS Headers = (PIMAGE_NT_HEADERS)(Base + ((PIMAGE_DOS_HEADER)Base)->e_lfanew);
    PIMAGE_DATA_DIRECTORY Directory = &Headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    PIMAGE_IMPORT_DESCRIPTOR Import = (PIMAGE_IMPORT_DESCRIPTOR)(Base + Directory->VirtualAddress);
    PVOID *Address;

    if (!Directory->Size || !Function)
        return NULL;
    for (; Import->Name; Import++)
    {
        for (Address = (PVOID *)(Base + Import->FirstThunk); *Address; Address++)
        {
            if (*Address == Function)
                return Address;
        }
    }
    return NULL;
}

/* Nothing here can restart the machine: setupapi only gets to call FailingExitWindowsEx */
static VOID
TestFailedRestart(VOID)
{
    PVOID *Address = FindExitImport(), Original;
    BOOL Enabled = IsShutdownEnabled();
    DWORD Protection;
    HHOOK Hook;
    INT Result;

    if (!Address || !VirtualProtect(Address, sizeof(*Address), PAGE_READWRITE, &Protection))
    {
        skip("The import of ExitWindowsEx cannot be replaced\n");
        return;
    }
    Original = *Address;
    *Address = (PVOID)FailingExitWindowsEx;

    DialogCount = 0;
    DialogAnswer = IDYES;
    Hook = SetWindowsHookExW(WH_CBT, CbtHook, NULL, GetCurrentThreadId());
    ok(Hook != NULL, "Error %lu\n", GetLastError());
    if (Hook)
    {
        SetLastError(0xdeadbeef);
        Result = SetupPromptReboot(NULL, NULL, FALSE);
        ok(GetLastError() == ERROR_SHUTDOWN_IN_PROGRESS, "Error %lu\n", GetLastError());
        ok(Result == -1, "Result %d\n", Result);
        ok(DialogCount == 1, "%u dialogs\n", DialogCount);
        ok(ExitCalls == 1, "%u calls\n", ExitCalls);
        ok(ShutdownEnabledInCall, "The privilege was not enabled for the call\n");
        ok(IsShutdownEnabled() == Enabled, "The privilege was not put back\n");
        UnhookWindowsHookEx(Hook);
    }
    DialogAnswer = IDCANCEL;
    DialogCount = 0;

    *Address = Original;
    VirtualProtect(Address, sizeof(*Address), Protection, &Protection);
}

static VOID
TestPlatform(VOID)
{
    SP_ALTPLATFORM_INFO_V2 Platform = { sizeof(Platform) };
    HSPFILEQ Queue = SetupOpenFileQueue();

    Platform.Platform = VER_PLATFORM_WIN32_NT;
    Platform.MajorVersion = 10;
    Platform.ProcessorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    Platform.FirstValidatedMajorVersion = 10;
    SetLastError(0xdeadbeef);
    ok(SetupSetFileQueueAlternatePlatformW(Queue, (PSP_ALTPLATFORM_INFO)&Platform, NULL), "Error %lu\n", GetLastError());
    ok(SetupSetFileQueueAlternatePlatformA(Queue, NULL, NULL), "Error %lu\n", GetLastError());
    Platform.cbSize = 3;
    ok(!SetupSetFileQueueAlternatePlatformW(Queue, (PSP_ALTPLATFORM_INFO)&Platform, NULL), "Wrong size accepted\n");
    SetupCloseFileQueue(Queue);
}

static BOOL
GetDestination(HINF Inf, WCHAR *Path)
{
    return SetupGetTargetPathW(Inf, NULL, L"Files", Path, MAX_PATH, NULL);
}

static VOID
TestDirectoryIds(VOID)
{
    static const char Text[] = "[Version]\r\nSignature=\"$WINDOWS NT$\"\r\n[DestinationDirs]\r\nFiles=40001,sub\r\n[Files]\r\na\r\n";
    WCHAR Temp[MAX_PATH], Path[MAX_PATH], Out[MAX_PATH];
    DWORD Written;
    HANDLE File;
    HINF Inf;

    ok(GetTempPathW(ARRAYSIZE(Temp), Temp) && GetTempFileNameW(Temp, L"lnt", 0, Path), "Error %lu\n", GetLastError());
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    WriteFile(File, Text, sizeof(Text) - 1, &Written, NULL);
    CloseHandle(File);
    Inf = SetupOpenInfFileW(Path, NULL, INF_STYLE_WIN4, NULL);
    ok(Inf != INVALID_HANDLE_VALUE, "Error %lu\n", GetLastError());
    if (Inf != INVALID_HANDLE_VALUE)
    {
        SetLastError(0xdeadbeef);
        ok(SetupSetDirectoryIdExW(Inf, 40001, L"C:\\first", 0, 0, NULL), "Error %lu\n", GetLastError());
        ok(GetDestination(Inf, Out) && !_wcsicmp(Out, L"C:\\first\\sub"), "Got %ls\n", Out);
        ok(SetupSetDirectoryIdExA(Inf, 40001, "C:\\second", 0, 0, NULL), "Error %lu\n", GetLastError());
        ok(GetDestination(Inf, Out) && !_wcsicmp(Out, L"C:\\second\\sub"), "Got %ls\n", Out);
        ok(SetupSetDirectoryIdW(Inf, 40001, NULL), "Error %lu\n", GetLastError());
        ok(!GetDestination(Inf, Out) || _wcsicmp(Out, L"C:\\second\\sub"), "The identifier is still set\n");

        SetLastError(0xdeadbeef);
        ok(!SetupSetDirectoryIdExW(Inf, 40001, L"C:\\first", 0, 1, NULL), "Reserved value accepted\n");
        ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
        SetLastError(0xdeadbeef);
        ok(!SetupSetDirectoryIdExW(Inf, DIRID_SYSTEM, L"C:\\first", 0, 0, NULL), "System identifier accepted\n");
        ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
        SetupSetDirectoryIdW(Inf, 0, NULL);
        SetupCloseInfFile(Inf);
    }
    DeleteFileW(Path);
}

START_TEST(SetupErrorDialogs)
{
    TestDialogs();
    TestReboot();
    TestFailedRestart();
    TestPlatform();
    TestDirectoryIds();
}
