/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for small documented shell functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"

typedef HRESULT (WINAPI *FN_IsProcessInIsolatedContainer)(BOOL *);
typedef HRESULT (WINAPI *FN_IsProcessInWDAGContainer)(PVOID, BOOL *);

static UINT ScrollCount;
static WPARAM ScrollCode;

static void
Test_Containers(void)
{
    HMODULE Shell = GetModuleHandleW(L"shell32.dll");
    FN_IsProcessInIsolatedContainer pIsolated =
        (FN_IsProcessInIsolatedContainer)GetProcAddress(Shell, "IsProcessInIsolatedContainer");
    FN_IsProcessInWDAGContainer pGuard = (FN_IsProcessInWDAGContainer)GetProcAddress(Shell, "IsProcessInWDAGContainer");
    BOOL Inside;

    if (!pIsolated || !pGuard)
    {
        skip("The container functions are missing\n");
        return;
    }
    Inside = 2;
    ok_hex(pIsolated(&Inside), S_OK);
    ok_int(Inside, FALSE);
    Inside = 2;
    ok_hex(pGuard(NULL, &Inside), S_OK);
    ok_int(Inside, FALSE);
}

static void
Test_Network(void)
{
    WCHAR Local[MAX_PATH], NotUnc[] = L"C:\\Windows";
    DWORD Status = 0;

    GetWindowsDirectoryW(Local, _countof(Local));
    ok_hex(SHIsFileAvailableOffline(Local, &Status), E_INVALIDARG);
    ok_int(SHValidateUNC(NULL, NotUnc, VALIDATEUNC_NOUI), FALSE);
}

static void
Test_CreateProcess(void)
{
    WCHAR Command[MAX_PATH];
    PROCESS_INFORMATION Process = {};
    SHCREATEPROCESSINFOW Info = {};
    DWORD Code = 0;
    BOOL Result;

    GetSystemDirectoryW(Command, _countof(Command));
    PathAppendW(Command, L"cmd.exe");
    Info.cbSize = sizeof(Info);
    Info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    Info.pszFile = Command;
    Info.pszParameters = L"/c exit 7";
    Info.dwCreationFlags = CREATE_NO_WINDOW;
    Info.lpProcessInformation = &Process;
    Result = SHCreateProcessAsUserW(&Info);
    ok(Result, "SHCreateProcessAsUserW failed with %lu\n", GetLastError());
    if (Result)
    {
        ok(Process.hProcess != NULL, "No process handle\n");
        ok_long(WaitForSingleObject(Process.hProcess, 30000), WAIT_OBJECT_0);
        ok(GetExitCodeProcess(Process.hProcess, &Code), "GetExitCodeProcess failed with %lu\n", GetLastError());
        ok_long(Code, 7);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }

    GetTempPathW(_countof(Command), Command);
    PathAppendW(Command, L"ShellMiscFunctionsMissing.exe");
    ok_int(SHCreateProcessAsUserW(&Info), FALSE);
}

static LRESULT CALLBACK
ScrollProc(HWND Window, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_VSCROLL)
    {
        ScrollCount++;
        ScrollCode = LOWORD(wParam);
        return 0;
    }
    return DefWindowProcW(Window, Message, wParam, lParam);
}

static void
Test_AutoScroll(void)
{
    AUTO_SCROLL_DATA Data = {};
    WNDCLASSW Class = {};
    RECT Client;
    POINT Point;
    HWND Window;

    Class.lpfnWndProc = ScrollProc;
    Class.hInstance = GetModuleHandleW(NULL);
    Class.lpszClassName = L"ShellMiscFunctionsScroll";
    ok(RegisterClassW(&Class) != 0, "RegisterClassW failed with %lu\n", GetLastError());
    Window = CreateWindowW(Class.lpszClassName, NULL, WS_POPUP | WS_VSCROLL, 0, 0, 400, 400, NULL, NULL, Class.hInstance, NULL);
    ok(Window != NULL, "CreateWindowW failed with %lu\n", GetLastError());
    GetClientRect(Window, &Client);

    /* Nothing scrolls before the sample buffer is full */
    Point.x = Client.right / 2;
    Point.y = Client.bottom - 1;
    for (UINT i = 1; i < NUM_POINTS; i++)
        DAD_AutoScroll(Window, &Data, &Point);
    ok_int(ScrollCount, 0);
    ok_int(Data.bFull, FALSE);
    ok_int(DAD_AutoScroll(Window, &Data, &Point), TRUE);
    ok_int(Data.bFull, TRUE);
    ok_int(ScrollCount, 1);
    ok_int((int)ScrollCode, SB_LINEDOWN);

    ZeroMemory(&Data, sizeof(Data));
    ScrollCount = 0;
    Point.y = Client.bottom / 2;
    for (UINT i = 0; i < NUM_POINTS; i++)
        DAD_AutoScroll(Window, &Data, &Point);
    ok_int(ScrollCount, 0);

    DestroyWindow(Window);
    UnregisterClassW(Class.lpszClassName, Class.hInstance);
}

START_TEST(ShellMiscFunctions)
{
    Test_Containers();
    Test_Network();
    Test_CreateProcess();
    Test_AutoScroll();
}
