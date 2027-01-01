/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for shutdown reasons, window feedback, tooltip dismissal, CreateDesktopEx and DDE security
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

/* The expected values come from the public documentation of each function */

#include "precomp.h"
#include <dde.h>
#include <strsafe.h>

#define TOOLTIPDISMISS_MESSAGE 0x0345
#define REGISTER_TOOLTIP 1
#define UNREGISTER_TOOLTIP 2
#define INCLUDE_ANCESTORS 1
#define FEEDBACK_TAP 7

static BOOL (WINAPI *pShutdownBlockReasonCreate)(HWND, LPCWSTR);
static BOOL (WINAPI *pShutdownBlockReasonDestroy)(HWND);
static BOOL (WINAPI *pShutdownBlockReasonQuery)(HWND, LPWSTR, DWORD *);
static BOOL (WINAPI *pGetWindowFeedbackSetting)(HWND, LONG, DWORD, UINT32 *, VOID *);
static BOOL (WINAPI *pSetWindowFeedbackSetting)(HWND, LONG, DWORD, UINT32, const VOID *);
static BOOL (WINAPI *pRegisterForTooltipDismissNotification)(HWND, LONG);
static BOOL (WINAPI *pSetAdditionalForegroundBoostProcesses)(HWND, DWORD, HANDLE *);
static HDESK (WINAPI *pCreateDesktopExW)(LPCWSTR, LPCWSTR, DEVMODEW *, DWORD, ACCESS_MASK, LPSECURITY_ATTRIBUTES,
                                         ULONG, PVOID);
static BOOL (WINAPI *pIsWow64Message)(VOID);

static BOOL Impersonated;
static DWORD ImpersonationError;
static LONG ImpersonationLevel = -1;

static
HWND
CreateTestWindow(
    _In_opt_ HWND Parent)
{
    HWND Window = CreateWindowExW(0, L"static", L"options", Parent ? WS_CHILD : WS_OVERLAPPEDWINDOW, 0, 0, 100, 100,
                                  Parent, NULL, NULL, NULL);

    ok(Window != NULL, "CreateWindowEx failed: %lu\n", GetLastError());
    return Window;
}

static
DWORD
WINAPI
ForeignThread(
    _In_ PVOID Parameter)
{
    WCHAR Buffer[64];
    DWORD Count = RTL_NUMBER_OF(Buffer);

    SetLastError(0xdeadbeef);
    ok_int(pShutdownBlockReasonCreate(Parameter, L"Other"), FALSE);
    ok_err(ERROR_ACCESS_DENIED);
    SetLastError(0xdeadbeef);
    ok_int(pShutdownBlockReasonQuery(Parameter, Buffer, &Count), FALSE);
    ok_err(ERROR_ACCESS_DENIED);
    SetLastError(0xdeadbeef);
    ok_int(pShutdownBlockReasonDestroy(Parameter), FALSE);
    ok_err(ERROR_ACCESS_DENIED);
    return 0;
}

static
VOID
TestShutdownReason(
    _In_ HWND Window)
{
    static const WCHAR Reason[] = L"A CD burn is in progress.";
    WCHAR Buffer[64];
    HANDLE Thread;
    DWORD Count;

    if (!pShutdownBlockReasonQuery || !pShutdownBlockReasonCreate || !pShutdownBlockReasonDestroy)
    {
        skip("ShutdownBlockReasonQuery is missing\n");
        return;
    }

    ok_int(pShutdownBlockReasonDestroy(Window), TRUE);
    ok_int(pShutdownBlockReasonCreate(Window, L"First"), TRUE);
    ok_int(pShutdownBlockReasonCreate(Window, Reason), TRUE);

    /* The example of the documentation: ask for the size, then for as many characters */
    Count = 0;
    ok_int(pShutdownBlockReasonQuery(Window, NULL, &Count), TRUE);
    ok(Count >= RTL_NUMBER_OF(Reason) - 1 && Count <= RTL_NUMBER_OF(Reason), "Got %lu\n", Count);
    Count = RTL_NUMBER_OF(Buffer);
    Buffer[0] = UNICODE_NULL;
    ok_int(pShutdownBlockReasonQuery(Window, Buffer, &Count), TRUE);
    ok_wstr(Buffer, Reason);
    ok_int(Count, RTL_NUMBER_OF(Reason));

    Thread = CreateThread(NULL, 0, ForeignThread, Window, 0, NULL);
    WaitForSingleObject(Thread, 10000);
    CloseHandle(Thread);

    ok_int(pShutdownBlockReasonDestroy(Window), TRUE);
    Count = RTL_NUMBER_OF(Buffer);
    ok_int(pShutdownBlockReasonQuery(Window, Buffer, &Count), FALSE);

    SetLastError(0xdeadbeef);
    ok_int(pShutdownBlockReasonCreate((HWND)(ULONG_PTR)0xdead, Reason), FALSE);
    ok_err(ERROR_INVALID_WINDOW_HANDLE);
}

static
VOID
TestFeedback(
    _In_ HWND Window)
{
    HWND Child = CreateTestWindow(Window);
    UINT32 Size = sizeof(BOOL);
    BOOL Value = 0x55, Setting = TRUE;

    if (!pGetWindowFeedbackSetting || !pSetWindowFeedbackSetting)
    {
        skip("GetWindowFeedbackSetting is missing\n");
        DestroyWindow(Child);
        return;
    }

    ok_int(pGetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, &Size, &Value), FALSE);
    ok_int(Value, 0x55);
    ok_int(pSetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, sizeof(Setting), &Setting), TRUE);
    ok_int(pGetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, &Size, &Value), TRUE);
    ok_int(Value, TRUE);

    Value = 0x55;
    ok_int(pGetWindowFeedbackSetting(Child, FEEDBACK_TAP, 0, &Size, &Value), FALSE);
    ok_int(Value, 0x55);
    ok_int(pGetWindowFeedbackSetting(Child, FEEDBACK_TAP, INCLUDE_ANCESTORS, &Size, &Value), TRUE);
    ok_int(Value, TRUE);

    Setting = FALSE;
    ok_int(pSetWindowFeedbackSetting(Child, FEEDBACK_TAP, 0, sizeof(Setting), &Setting), TRUE);
    ok_int(pGetWindowFeedbackSetting(Child, FEEDBACK_TAP, INCLUDE_ANCESTORS, &Size, &Value), TRUE);
    ok_int(Value, FALSE);

    ok_int(pSetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, 0, NULL), TRUE);
    ok_int(pGetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, &Size, &Value), FALSE);
    ok_int(pSetWindowFeedbackSetting(Window, FEEDBACK_TAP, 0, 1, &Setting), FALSE);
    ok_int(pSetWindowFeedbackSetting(Window, FEEDBACK_TAP, 1, sizeof(Setting), &Setting), FALSE);
    DestroyWindow(Child);
}

static
BOOL
WaitForMessage(
    _In_ HWND Window,
    _In_ UINT Message)
{
    DWORD Start = GetTickCount();
    MSG Msg;

    while (GetTickCount() - Start < 3000)
    {
        while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        {
            if (Msg.hwnd == Window && Msg.message == Message)
                return TRUE;
            DispatchMessageW(&Msg);
        }
        MsgWaitForMultipleObjects(0, NULL, FALSE, 50, QS_ALLINPUT);
    }
    return FALSE;
}

static
VOID
TestTooltipDismiss(
    _In_ HWND Window)
{
    if (!pRegisterForTooltipDismissNotification)
    {
        skip("RegisterForTooltipDismissNotification is missing\n");
        return;
    }

    ok_int(pRegisterForTooltipDismissNotification(Window, UNREGISTER_TOOLTIP), FALSE);
    ok_int(pRegisterForTooltipDismissNotification(Window, REGISTER_TOOLTIP), TRUE);
    ok_int(pRegisterForTooltipDismissNotification(Window, REGISTER_TOOLTIP), FALSE);
    ok_int(pRegisterForTooltipDismissNotification(Window, UNREGISTER_TOOLTIP), TRUE);
    ok_int(pRegisterForTooltipDismissNotification(GetDesktopWindow(), REGISTER_TOOLTIP), FALSE);

    ok_int(pRegisterForTooltipDismissNotification(Window, REGISTER_TOOLTIP), TRUE);
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
    ok(WaitForMessage(Window, TOOLTIPDISMISS_MESSAGE), "No WM_TOOLTIPDISMISS\n");
    ok_int(pRegisterForTooltipDismissNotification(Window, UNREGISTER_TOOLTIP), FALSE);
}

static
VOID
TestForegroundBoost(
    _In_ HWND Window)
{
    HANDLE Handles[33];
    ULONG Index;

    if (!pSetAdditionalForegroundBoostProcesses)
    {
        skip("SetAdditionalForegroundBoostProcesses is missing\n");
        return;
    }

    for (Index = 0; Index < RTL_NUMBER_OF(Handles); Index++)
        Handles[Index] = GetCurrentProcess();
    ok_int(pSetAdditionalForegroundBoostProcesses(Window, 1, Handles), TRUE);
    ok_int(pSetAdditionalForegroundBoostProcesses(Window, 32, Handles), TRUE);
    ok_int(pSetAdditionalForegroundBoostProcesses(Window, 0, NULL), TRUE);
    SetLastError(0xdeadbeef);
    ok_int(pSetAdditionalForegroundBoostProcesses(Window, 33, Handles), FALSE);
    ok_err(ERROR_INVALID_PARAMETER);

    Handles[0] = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentProcessId());
    SetLastError(0xdeadbeef);
    ok_int(pSetAdditionalForegroundBoostProcesses(Window, 1, Handles), FALSE);
    ok_err(ERROR_ACCESS_DENIED);
    CloseHandle(Handles[0]);
}

static
VOID
TestCreateDesktopEx(VOID)
{
    static const WCHAR Name[] = L"LiberNT_CreateDesktopEx";
    WCHAR Buffer[64];
    DWORD Length;
    ULONG Heap = 0;
    HDESK Desktop;

    if (!pCreateDesktopExW)
    {
        skip("CreateDesktopExW is missing\n");
        return;
    }

    Desktop = pCreateDesktopExW(Name, NULL, NULL, 0, GENERIC_ALL, NULL, 1024, NULL);
    ok(Desktop != NULL, "CreateDesktopExW failed: %lu\n", GetLastError());
    if (Desktop)
    {
        ok_int(GetUserObjectInformationW(Desktop, UOI_NAME, Buffer, sizeof(Buffer), &Length), TRUE);
        ok_wstr(Buffer, Name);
        ok_int(GetUserObjectInformationW(Desktop, UOI_HEAPSIZE, &Heap, sizeof(Heap), &Length), TRUE);
        ok_int(Heap, 1024);
        ok_int(CloseDesktop(Desktop), TRUE);
    }
    ok_ptr(pCreateDesktopExW(Name, L"display", NULL, 0, GENERIC_ALL, NULL, 1024, NULL), NULL);
    ok_ptr(pCreateDesktopExW(Name, NULL, NULL, 0, GENERIC_ALL, NULL, 1024, Buffer), NULL);
}

static
LRESULT
CALLBACK
DdeServerProc(
    _In_ HWND Window,
    _In_ UINT Message,
    _In_ WPARAM wParam,
    _In_ LPARAM lParam)
{
    HANDLE Token;
    DWORD Length;

    if (Message != WM_DDE_INITIATE)
        return DefWindowProcW(Window, Message, wParam, lParam);

    SendMessageW((HWND)wParam, WM_DDE_ACK, (WPARAM)Window, MAKELPARAM(GlobalAddAtomW(L"Options"), GlobalAddAtomW(L"Topic")));
    Impersonated = ImpersonateDdeClientWindow((HWND)wParam, Window);
    ImpersonationError = GetLastError();
    if (Impersonated && OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
    {
        GetTokenInformation(Token, TokenImpersonationLevel, &ImpersonationLevel, sizeof(ImpersonationLevel), &Length);
        CloseHandle(Token);
    }
    RevertToSelf();
    return 0;
}

static
VOID
DdeClient(
    _In_ HWND Server)
{
    HWND Window = CreateWindowExW(0, L"static", L"client", WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL);
    ATOM Service = GlobalAddAtomW(L"Options"), Topic = GlobalAddAtomW(L"Topic");

    SendMessageW(Server, WM_DDE_INITIATE, (WPARAM)Window, MAKELPARAM(Service, Topic));
    GlobalDeleteAtom(Service);
    GlobalDeleteAtom(Topic);
}

static
VOID
TestDdeSecurity(
    _In_ HWND Window)
{
    SECURITY_QUALITY_OF_SERVICE New = { sizeof(New), SecurityIdentification, SECURITY_DYNAMIC_TRACKING, FALSE };
    SECURITY_QUALITY_OF_SERVICE Previous;
    STARTUPINFOW Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    WCHAR Path[MAX_PATH], Command[MAX_PATH + 64];
    WNDCLASSW Class = { 0 };
    HWND Server;
    DWORD Wait;
    MSG Msg;

    memset(&Previous, 0x55, sizeof(Previous));
    ok_int(DdeSetQualityOfService(Window, &New, &Previous), TRUE);
    ok_int(Previous.Length, sizeof(Previous));
    ok_int(Previous.ImpersonationLevel, SecurityImpersonation);
    ok_int(Previous.ContextTrackingMode, SECURITY_STATIC_TRACKING);
    ok_int(Previous.EffectiveOnly, TRUE);
    ok_int(DdeSetQualityOfService(Window, &New, &Previous), TRUE);
    ok_int(Previous.ImpersonationLevel, SecurityIdentification);
    ok_int(Previous.ContextTrackingMode, SECURITY_DYNAMIC_TRACKING);
    ok_int(DdeSetQualityOfService((HWND)(ULONG_PTR)0xdead, &New, NULL), FALSE);
    ok_int(ImpersonateDdeClientWindow(GetShellWindow() ? GetShellWindow() : GetDesktopWindow(), Window), FALSE);

    Class.lpfnWndProc = DdeServerProc;
    Class.lpszClassName = L"LiberNT_DdeServer";
    RegisterClassW(&Class);
    Server = CreateWindowExW(0, Class.lpszClassName, L"server", WS_POPUP, 0, 0, 0, 0, NULL, NULL, NULL, NULL);
    GetModuleFileNameW(NULL, Path, RTL_NUMBER_OF(Path));
    StringCbPrintfW(Command, sizeof(Command), L"\"%s\" WindowOptions %lu", Path, HandleToUlong(Server));
    if (!CreateProcessW(Path, Command, NULL, NULL, FALSE, 0, NULL, NULL, &Startup, &Process))
    {
        ok(FALSE, "CreateProcess failed: %lu\n", GetLastError());
        return;
    }
    do
    {
        Wait = MsgWaitForMultipleObjects(1, &Process.hProcess, FALSE, 20000, QS_ALLINPUT);
        while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&Msg);
    } while (Wait == WAIT_OBJECT_0 + 1);
    ok_int(Wait, WAIT_OBJECT_0);
    ok(Impersonated, "ImpersonateDdeClientWindow failed: %lu\n", ImpersonationError);
    ok_int(ImpersonationLevel, SecurityImpersonation);
    CloseHandle(Process.hThread);
    CloseHandle(Process.hProcess);
    DestroyWindow(Server);
}

START_TEST(WindowOptions)
{
    HMODULE User32 = GetModuleHandleW(L"user32.dll");
    char **Arguments;
    int Count = winetest_get_mainargs(&Arguments);
    HWND Window;

    if (Count >= 3)
    {
        DdeClient(UlongToHandle(strtoul(Arguments[2], NULL, 10)));
        return;
    }

#define LOAD(Name) p##Name = (PVOID)GetProcAddress(User32, #Name)
    LOAD(ShutdownBlockReasonCreate);
    LOAD(ShutdownBlockReasonDestroy);
    LOAD(ShutdownBlockReasonQuery);
    LOAD(GetWindowFeedbackSetting);
    LOAD(SetWindowFeedbackSetting);
    LOAD(RegisterForTooltipDismissNotification);
    LOAD(SetAdditionalForegroundBoostProcesses);
    LOAD(CreateDesktopExW);
    LOAD(IsWow64Message);
#undef LOAD

    Window = CreateTestWindow(NULL);
    TestShutdownReason(Window);
    TestFeedback(Window);
    TestTooltipDismiss(Window);
    TestForegroundBoost(Window);
    TestCreateDesktopEx();
    TestDdeSecurity(Window);

    PostMessageW(Window, WM_APP, 0, 0);
    ok(WaitForMessage(Window, WM_APP), "WM_APP is lost\n");
    if (pIsWow64Message)
        ok_int(pIsWow64Message(), sizeof(PVOID) == 4 &&
               GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtWow64ReadVirtualMemory64") != NULL);
    DestroyWindow(Window);
}
