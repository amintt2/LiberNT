/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Provider errors, parents, performance, provider options and dialogs of mpr.dll
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <winuser.h>
#include <winnetwk.h>
#include <npapi.h>

#define PROVIDER_NAME L"Test Connection Network"

BOOL ConnectionProvider;

static struct
{
    ULONG Calls3, Calls4;
    PVOID Auth, Options;
    DWORD AuthSize, OptionsSize, Flags;
} Added;

static DWORD (WINAPI *pWNetGetLastErrorA)(LPDWORD, LPSTR, DWORD, LPSTR, DWORD);
static DWORD (WINAPI *pWNetGetLastErrorW)(LPDWORD, LPWSTR, DWORD, LPWSTR, DWORD);
static VOID (WINAPI *pWNetSetLastErrorA)(DWORD, LPSTR, LPSTR);
static VOID (WINAPI *pWNetSetLastErrorW)(DWORD, LPWSTR, LPWSTR);
static DWORD (WINAPI *pWNetGetResourceParentA)(LPNETRESOURCEA, LPVOID, LPDWORD);
static DWORD (WINAPI *pWNetGetResourceParentW)(LPNETRESOURCEW, LPVOID, LPDWORD);
static DWORD (WINAPI *pMultinetGetConnectionPerformanceW)(LPNETRESOURCEW, LPNETCONNECTINFOSTRUCT);
static DWORD (WINAPI *pWNetAddConnection4W)(HWND, LPNETRESOURCEW, PVOID, DWORD, DWORD, PBYTE, DWORD);
static DWORD (WINAPI *pWNetUseConnection4W)(HWND, LPNETRESOURCEW, PVOID, DWORD, DWORD, PBYTE, DWORD, LPWSTR, LPDWORD, LPDWORD);
static DWORD (WINAPI *pWNetConnectionDialog)(HWND, DWORD);
static DWORD (WINAPI *pWNetConnectionDialog1W)(LPCONNECTDLGSTRUCTW);
static DWORD (WINAPI *pWNetDisconnectDialog)(HWND, DWORD);
static DWORD (WINAPI *pWNetDisconnectDialog1W)(LPDISCDLGSTRUCTW);

DWORD WINAPI NPAddConnection3(HWND Owner, LPNETRESOURCEW Resource, LPWSTR Password, LPWSTR User, DWORD Flags)
{
    Added.Calls3++;
    Added.Flags = Flags;
    return WN_SUCCESS;
}

DWORD WINAPI NPAddConnection4(HWND Owner, LPNETRESOURCEW Resource, PVOID Auth, DWORD AuthSize, DWORD Flags, PBYTE Options,
                              DWORD OptionsSize)
{
    Added.Calls4++;
    Added.Auth = Auth;
    Added.AuthSize = AuthSize;
    Added.Options = Options;
    Added.OptionsSize = OptionsSize;
    Added.Flags = Flags;
    return WN_SUCCESS;
}

DWORD WINAPI NPGetConnectionPerformance(LPCWSTR Name, LPNETCONNECTINFOSTRUCT Info)
{
    if (wcscmp(Name, L"\\\\server\\share"))
        return WN_NOT_CONNECTED;
    Info->dwFlags = WNCON_NOTROUTED;
    Info->dwSpeed = 10000000;
    Info->dwDelay = 3;
    Info->dwOptDataSize = 0;
    return WN_SUCCESS;
}

DWORD WINAPI NPGetResourceParent(LPNETRESOURCEW Resource, LPVOID Buffer, LPDWORD Size)
{
    static const WCHAR Parent[] = L"\\\\server";
    NETRESOURCEW *Result = Buffer;
    DWORD Needed = sizeof(*Result) + sizeof(Parent) + sizeof(PROVIDER_NAME) + 2000;

    if (wcscmp(Resource->lpRemoteName, L"\\\\server\\share"))
        return WN_BAD_NETNAME;
    if (*Size < Needed)
    {
        *Size = Needed;
        return WN_MORE_DATA;
    }
    ZeroMemory(Result, sizeof(*Result));
    Result->dwType = RESOURCETYPE_ANY;
    Result->dwDisplayType = RESOURCEDISPLAYTYPE_SERVER;
    Result->dwUsage = RESOURCEUSAGE_CONTAINER;
    Result->lpRemoteName = wcscpy((LPWSTR)(Result + 1), Parent);
    Result->lpProvider = wcscpy(Result->lpRemoteName + ARRAYSIZE(Parent), PROVIDER_NAME);
    return WN_SUCCESS;
}

static DWORD WINAPI OtherThread(LPVOID Parameter)
{
    WCHAR Text[16], Name[16];
    DWORD Code = 77;

    ok_long(pWNetGetLastErrorW(&Code, Text, ARRAYSIZE(Text), Name, ARRAYSIZE(Name)), NO_ERROR);
    ok_long(Code, 0);
    pWNetSetLastErrorW(5, L"other", L"thread");
    return 0;
}

static void Test_LastError(void)
{
    WCHAR Text[16], Name[16];
    CHAR TextA[16], NameA[16];
    HANDLE Thread;
    DWORD Code;

    ok_long(pWNetGetLastErrorW(NULL, Text, ARRAYSIZE(Text), Name, ARRAYSIZE(Name)), ERROR_INVALID_ADDRESS);
    ok_long(pWNetGetLastErrorW(&Code, NULL, ARRAYSIZE(Text), Name, ARRAYSIZE(Name)), ERROR_INVALID_ADDRESS);

    pWNetSetLastErrorW(1234, L"text", L"provider");
    Code = 0;
    ok_long(pWNetGetLastErrorW(&Code, Text, ARRAYSIZE(Text), Name, ARRAYSIZE(Name)), NO_ERROR);
    ok_long(Code, 1234);
    ok_wstr(Text, L"text");
    ok_wstr(Name, L"provider");

    ok_long(pWNetGetLastErrorW(&Code, Text, 3, Name, 5), NO_ERROR);
    ok_wstr(Text, L"te");
    ok_wstr(Name, L"prov");

    Thread = CreateThread(NULL, 0, OtherThread, NULL, 0, NULL);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    ok_long(pWNetGetLastErrorA(&Code, TextA, ARRAYSIZE(TextA), NameA, ARRAYSIZE(NameA)), NO_ERROR);
    ok_long(Code, 1234);
    ok_str(TextA, "text");
    ok_str(NameA, "provider");

    pWNetSetLastErrorA(7, "ansi", "name");
    ok_long(pWNetGetLastErrorW(&Code, Text, ARRAYSIZE(Text), Name, ARRAYSIZE(Name)), NO_ERROR);
    ok_long(Code, 7);
    ok_wstr(Text, L"ansi");
    ok_wstr(Name, L"name");
}

static void Test_Parent(void)
{
    NETRESOURCEW Resource = { 0 };
    NETRESOURCEA ResourceA = { 0 };
    BYTE Buffer[4096];
    NETRESOURCEW *Parent = (NETRESOURCEW *)Buffer;
    NETRESOURCEA *ParentA = (NETRESOURCEA *)Buffer;
    DWORD Size, Needed;

    Resource.lpRemoteName = L"\\\\server\\share";
    Resource.lpProvider = L"No such network";
    Size = sizeof(Buffer);
    ok_long(pWNetGetResourceParentW(&Resource, Buffer, &Size), ERROR_BAD_PROVIDER);

    Resource.lpProvider = PROVIDER_NAME;
    Size = 8;
    ok_long(pWNetGetResourceParentW(&Resource, Buffer, &Size), ERROR_MORE_DATA);
    ok(Size > sizeof(NETRESOURCEW), "Size is %lu\n", Size);

    Size = sizeof(Buffer);
    ok_long(pWNetGetResourceParentW(&Resource, Buffer, &Size), NO_ERROR);
    ok_wstr(Parent->lpRemoteName, L"\\\\server");
    ok_wstr(Parent->lpProvider, PROVIDER_NAME);
    ok_long(Parent->dwDisplayType, RESOURCEDISPLAYTYPE_SERVER);

    Resource.lpRemoteName = L"\\\\nowhere\\share";
    Size = sizeof(Buffer);
    ok_long(pWNetGetResourceParentW(&Resource, Buffer, &Size), ERROR_BAD_NET_NAME);

    ResourceA.lpRemoteName = "\\\\server\\share";
    Needed = 0;
    ok_long(pWNetGetResourceParentA(&ResourceA, NULL, &Needed), ERROR_MORE_DATA);
    ok(Needed > sizeof(NETRESOURCEA) && Needed < sizeof(Buffer), "Size is %lu\n", Needed);
    ok_long(pWNetGetResourceParentA(&ResourceA, Buffer, &Needed), NO_ERROR);
    ok_str(ParentA->lpRemoteName, "\\\\server");
    ok_str(ParentA->lpProvider, "Test Connection Network");
    ok_ptr(ParentA->lpLocalName, NULL);
}

static void Test_Performance(void)
{
    NETCONNECTINFOSTRUCT Info = { 0 };
    NETRESOURCEW Resource = { 0 };

    ok_long(pMultinetGetConnectionPerformanceW(NULL, &Info), ERROR_INVALID_ADDRESS);
    ok_long(pMultinetGetConnectionPerformanceW(&Resource, NULL), ERROR_INVALID_ADDRESS);
    Resource.lpRemoteName = L"\\\\server\\share";
    ok_long(pMultinetGetConnectionPerformanceW(&Resource, &Info), ERROR_INVALID_PARAMETER);

    Info.cbStructure = sizeof(Info);
    ok_long(pMultinetGetConnectionPerformanceW(&Resource, &Info), NO_ERROR);
    ok_long(Info.dwSpeed, 10000000);
    ok_long(Info.dwDelay, 3);
    ok_long(Info.dwFlags, WNCON_NOTROUTED);

    Resource.lpRemoteName = NULL;
    ok_long(pMultinetGetConnectionPerformanceW(&Resource, &Info), ERROR_BAD_NET_NAME);
    Resource.lpRemoteName = L"\\\\nowhere\\share";
    ok_long(pMultinetGetConnectionPerformanceW(&Resource, &Info), ERROR_NOT_CONNECTED);
}

static void Test_Options(void)
{
    BYTE Auth[5] = { 1 }, Options[9] = { 2 };
    NETRESOURCEW Resource = { 0 };
    WCHAR Name[64];
    DWORD Size, Result;

    Resource.dwType = RESOURCETYPE_DISK;
    Resource.lpRemoteName = L"\\\\server\\share";
    Resource.lpProvider = PROVIDER_NAME;

    ok_long(pWNetAddConnection4W(NULL, &Resource, NULL, 0, 0, NULL, 0), NO_ERROR);
    ok_long(Added.Calls3, 1);
    ok_long(Added.Calls4, 0);

    ok_long(pWNetAddConnection4W(NULL, &Resource, Auth, sizeof(Auth), 0, Options, sizeof(Options)), NO_ERROR);
    ok_long(Added.Calls3, 1);
    ok_long(Added.Calls4, 1);
    ok_ptr(Added.Auth, Auth);
    ok_long(Added.AuthSize, sizeof(Auth));
    ok_ptr(Added.Options, Options);
    ok_long(Added.OptionsSize, sizeof(Options));

    Size = 4;
    ok_long(pWNetUseConnection4W(NULL, &Resource, NULL, 0, 0, Options, sizeof(Options), Name, &Size, &Result), ERROR_MORE_DATA);
    ok_long(Size, ARRAYSIZE(L"\\\\server\\share"));
    ok_long(Added.Calls4, 1);
    Result = 77;
    ok_long(pWNetUseConnection4W(NULL, &Resource, NULL, 0, 0, Options, sizeof(Options), Name, &Size, &Result), NO_ERROR);
    ok_wstr(Name, L"\\\\server\\share");
    ok_long(Result, 0);
    ok_long(Added.Calls4, 2);
}

static int PathReadOnly;

static BOOL CALLBACK FindPath(HWND Window, LPARAM Parameter)
{
    WCHAR Class[16];

    if (!GetClassNameW(Window, Class, ARRAYSIZE(Class)) || _wcsicmp(Class, L"Edit"))
        return TRUE;
    PathReadOnly = !!(GetWindowLongPtrW(Window, GWL_STYLE) & ES_READONLY);
    return FALSE;
}

static LRESULT CALLBACK CancelDialog(int Code, WPARAM wParam, LPARAM lParam)
{
    WCHAR Class[16];

    if (Code == HCBT_ACTIVATE && GetClassNameW((HWND)wParam, Class, ARRAYSIZE(Class)) && !wcscmp(Class, L"#32770"))
    {
        EnumChildWindows((HWND)wParam, FindPath, 0);
        PostMessageW((HWND)wParam, WM_COMMAND, IDCANCEL, 0);
    }
    return CallNextHookEx(NULL, Code, wParam, lParam);
}

static LRESULT CALLBACK QuitDialog(int Code, WPARAM wParam, LPARAM lParam)
{
    WCHAR Class[16];

    if (Code == HCBT_ACTIVATE && GetClassNameW((HWND)wParam, Class, ARRAYSIZE(Class)) && !wcscmp(Class, L"#32770"))
        PostQuitMessage(0x1234);
    return CallNextHookEx(NULL, Code, wParam, lParam);
}

/* WM_QUIT ends a dialog with the ID of its default button, which must not count as success */
static DWORD WINAPI QuitThread(LPVOID Parameter)
{
    HHOOK Hook;
    MSG Message;
    DWORD Status;
    int i;

    Hook = SetWindowsHookExW(WH_CBT, QuitDialog, NULL, GetCurrentThreadId());
    ok(Hook != NULL, "No hook: %lu\n", GetLastError());
    if (!Hook)
        return 0;
    for (i = 0; i < 2; i++)
    {
        Status = i ? pWNetDisconnectDialog(NULL, RESOURCETYPE_DISK) : pWNetConnectionDialog(NULL, RESOURCETYPE_DISK);
        ok(Status != WN_SUCCESS && Status != 0xffffffff, "Dialog %d: status %lu\n", i, Status);
        ok(PeekMessageW(&Message, NULL, WM_QUIT, WM_QUIT, PM_REMOVE) && Message.message == WM_QUIT &&
           Message.wParam == 0x1234, "Dialog %d: the quit is gone\n", i);
    }
    UnhookWindowsHookEx(Hook);
    return 0;
}

static void Check_Path(LPWSTR Path, DWORD Flags, int ReadOnly)
{
    CONNECTDLGSTRUCTW Connect = { sizeof(Connect) };
    NETRESOURCEW Resource = { 0 };

    Resource.dwType = RESOURCETYPE_DISK;
    Resource.lpRemoteName = Path;
    Connect.lpConnRes = &Resource;
    Connect.dwFlags = Flags;
    PathReadOnly = -1;
    ok_long(pWNetConnectionDialog1W(&Connect), 0xffffffff);
    ok(PathReadOnly == ReadOnly, "Path %s, flags %lx: read-only is %d\n", wine_dbgstr_w(Path), Flags, PathReadOnly);
}

static void Test_Dialogs(void)
{
    CONNECTDLGSTRUCTW Connect = { sizeof(Connect) };
    DISCDLGSTRUCTW Disconnect = { sizeof(Disconnect) };
    NETRESOURCEW Resource = { 0 };
    HHOOK Hook;
    HANDLE Thread;

    Connect.lpConnRes = &Resource;
    ok_long(pWNetConnectionDialog1W(&Connect), ERROR_BAD_DEV_TYPE);
    Resource.dwType = RESOURCETYPE_DISK;
    Connect.dwFlags = CONNDLG_PERSIST | CONNDLG_NOT_PERSIST;
    ok_long(pWNetConnectionDialog1W(&Connect), ERROR_INVALID_PARAMETER);
    Connect.dwFlags = CONNDLG_RO_PATH;
    ok_long(pWNetConnectionDialog1W(&Connect), ERROR_INVALID_PARAMETER);
    Resource.lpRemoteName = L"\\\\server\\share";
    Connect.dwFlags = CONNDLG_RO_PATH | CONNDLG_USE_MRU;
    ok_long(pWNetConnectionDialog1W(&Connect), ERROR_INVALID_PARAMETER);
    ok_long(pWNetDisconnectDialog1W(&Disconnect), ERROR_INVALID_PARAMETER);

    Hook = SetWindowsHookExW(WH_CBT, CancelDialog, NULL, GetCurrentThreadId());
    ok(Hook != NULL, "No hook: %lu\n", GetLastError());
    if (!Hook)
        return;
    Check_Path(L"\\\\server\\share", CONNDLG_RO_PATH, 1);
    Check_Path(L"\\\\server\\share", 0, 0);
    Check_Path(NULL, 0, 1);
    Check_Path(L"", 0, 1);
    Check_Path(NULL, CONNDLG_USE_MRU, 0);
    PathReadOnly = -1;
    ok_long(pWNetConnectionDialog(NULL, RESOURCETYPE_DISK), 0xffffffff);
    ok(PathReadOnly == 0, "WNetConnectionDialog: read-only is %d\n", PathReadOnly);
    ok_long(pWNetDisconnectDialog(NULL, RESOURCETYPE_DISK), 0xffffffff);
    UnhookWindowsHookEx(Hook);

    Thread = CreateThread(NULL, 0, QuitThread, NULL, 0, NULL);
    ok(Thread != NULL, "No thread: %lu\n", GetLastError());
    if (!Thread)
        return;
    ok_long(WaitForSingleObject(Thread, 30000), WAIT_OBJECT_0);
    CloseHandle(Thread);
}

static BOOL SetString(HKEY Root, LPCWSTR Key, LPCWSTR Name, LPCWSTR Value)
{
    HKEY Handle;
    LONG Error;

    if (RegCreateKeyExW(Root, Key, 0, NULL, REG_OPTION_VOLATILE, KEY_SET_VALUE, NULL, &Handle, NULL) != ERROR_SUCCESS)
        return FALSE;
    Error = RegSetValueExW(Handle, Name, 0, REG_SZ, (const BYTE *)Value, (wcslen(Value) + 1) * sizeof(WCHAR));
    RegCloseKey(Handle);
    return Error == ERROR_SUCCESS;
}

START_TEST(WNetConnection)
{
    static const WCHAR TestKey[] = L"Software\\LiberNT_mpr_connection";
    static const WCHAR Service[] = L"System\\CurrentControlSet\\Services\\MprTestC\\NetworkProvider";
    WCHAR Path[MAX_PATH];
    HMODULE Mpr;
    HKEY Root;

    LoadLibraryW(L"user32.dll");
    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    if (RegCreateKeyExW(HKEY_CURRENT_USER, TestKey, 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &Root, NULL) != ERROR_SUCCESS)
    {
        skip("No registry key for the provider\n");
        return;
    }
    ok(SetString(Root, L"System\\CurrentControlSet\\Control\\NetworkProvider\\Order", L"ProviderOrder", L"MprTestC") &&
       SetString(Root, Service, L"Name", PROVIDER_NAME) && SetString(Root, Service, L"ProviderPath", Path),
       "Could not register the provider\n");

    ConnectionProvider = TRUE;
    ok_long(RegOverridePredefKey(HKEY_LOCAL_MACHINE, Root), ERROR_SUCCESS);
    Mpr = LoadLibraryW(L"mpr.dll");
    ok(Mpr != NULL, "mpr.dll did not load: %lu\n", GetLastError());

#define GET(Name) p##Name = (void *)GetProcAddress(Mpr, #Name); ok(p##Name != NULL, #Name " is missing\n"); if (!p##Name) goto Cleanup
    GET(WNetGetLastErrorA);
    GET(WNetGetLastErrorW);
    GET(WNetSetLastErrorA);
    GET(WNetSetLastErrorW);
    GET(WNetGetResourceParentA);
    GET(WNetGetResourceParentW);
    GET(MultinetGetConnectionPerformanceW);
    GET(WNetAddConnection4W);
    GET(WNetUseConnection4W);
    GET(WNetConnectionDialog);
    GET(WNetConnectionDialog1W);
    GET(WNetDisconnectDialog);
    GET(WNetDisconnectDialog1W);
#undef GET
    RegOverridePredefKey(HKEY_LOCAL_MACHINE, NULL);

    Test_LastError();
    Test_Parent();
    Test_Performance();
    Test_Options();
    Test_Dialogs();

Cleanup:
    RegOverridePredefKey(HKEY_LOCAL_MACHINE, NULL);
    RegCloseKey(Root);
    RegDeleteTreeW(HKEY_CURRENT_USER, TestKey);
}
