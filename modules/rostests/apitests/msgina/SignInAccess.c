/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests names, roles, keyboard order and spoken errors on the sign-in and password screens
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <winwlx.h>
#include "signinpage.h"

#define WM_READY          (WM_APP + 100)
#define ID_USER_NAME      2201
#define ID_PASSWORD       2202
#define ID_OLD_PASSWORD   2203
#define ID_NEW_PASSWORD   2204
#define ID_CONFIRM        2205
#define ID_STATUS         2207
#define ID_SUBMIT         2301
#define ID_POWER          2302
#define ID_CANCEL         2303
#define ID_USERS          2400
#define ID_OPTIONS        2500
#define IDS_CHANGE        41022
#define IDS_MISMATCH      41028
#define MAX_CONTROLS      32
#define DEADLINE_TIMER    0x4C4E
#define DEADLINE          20000

static DLGPROC ScreenProc;
static HMODULE Module;
static ULONG Dialogs, Checked, Alerts;
static HWND AlertWindow;
static int Stage;
static BOOL Posted;

static BOOL
HasClass(HWND Window, PCWSTR Expected)
{
    WCHAR Class[32] = L"";

    GetClassNameW(Window, Class, ARRAYSIZE(Class));
    return !_wcsicmp(Class, Expected);
}

static VOID CALLBACK
OnAlert(HWINEVENTHOOK Hook, DWORD Event, HWND Window, LONG Object, LONG Child, DWORD Thread, DWORD Time)
{
    Alerts++;
    AlertWindow = Window;
}

/* Every control that the keyboard reaches has a name, a place on the screen and leaves the mouse to the screen */
static VOID
CheckControls(HWND Dialog)
{
    HWND Child, Label;
    WCHAR Text[256];
    RECT Rect, Screen;
    POINT Center;
    ULONG Count = 0;

    GetWindowRect(Dialog, &Screen);
    for (Child = GetWindow(Dialog, GW_CHILD); Child; Child = GetWindow(Child, GW_HWNDNEXT))
    {
        if (!IsWindowVisible(Child) || HasClass(Child, L"Static"))
            continue;
        Count++;
        Text[0] = UNICODE_NULL;
        if (HasClass(Child, L"Edit"))
        {
            Label = GetWindow(Child, GW_HWNDPREV);
            ok(Label && HasClass(Label, L"Static") && IsWindowVisible(Label), "Field %d has no label\n",
               GetDlgCtrlID(Child));
            GetWindowTextW(Label, Text, ARRAYSIZE(Text));
        }
        else
        {
            ok(HasClass(Child, L"Button"), "Control %d has a class without a role\n", GetDlgCtrlID(Child));
            GetWindowTextW(Child, Text, ARRAYSIZE(Text));
        }
        ok(Text[0], "Control %d has no name\n", GetDlgCtrlID(Child));

        GetWindowRect(Child, &Rect);
        ok(Rect.right > Rect.left && Rect.bottom > Rect.top && Rect.left >= Screen.left && Rect.top >= Screen.top &&
           Rect.right <= Screen.right && Rect.bottom <= Screen.bottom, "Control %d is at %s\n", GetDlgCtrlID(Child),
           wine_dbgstr_rect(&Rect));
        if (HasClass(Child, L"Button"))
        {
            Center.x = (Rect.left + Rect.right) / 2;
            Center.y = (Rect.top + Rect.bottom) / 2;
            ok(WindowFromPoint(Center) != Child, "Control %d takes the mouse\n", GetDlgCtrlID(Child));
        }
    }
    ok(Count > 0, "There is no control\n");
}

/* Returns whether Tab comes to the control and back to where it started */
static BOOL
TabReaches(HWND Dialog, HWND Wanted)
{
    HWND First = GetFocus(), Focus = First;
    BOOL Reached = FALSE;
    MSG Message = { 0 };
    ULONG i;

    for (i = 0; i < MAX_CONTROLS; i++)
    {
        Message.hwnd = Focus;
        Message.message = WM_KEYDOWN;
        Message.wParam = VK_TAB;
        ok(IsDialogMessageW(Dialog, &Message), "Tab was not used\n");
        Focus = GetFocus();
        ok(Focus && IsWindowVisible(Focus), "Tab went to a hidden control\n");
        if (Focus == Wanted)
            Reached = TRUE;
        if (Focus == First)
            break;
    }
    ok(Focus == First, "Tab does not come back to the start\n");
    return Reached;
}

static VOID
CheckPower(HWND Dialog)
{
    HWND Power = GetDlgItem(Dialog, ID_POWER);

    ok(Power != NULL, "There is no power button\n");
    if (Power && !IsWindowVisible(Power))
        skip("The power button is turned off here\n");
    else if (Power)
        ok(TabReaches(Dialog, Power), "Tab does not reach the power button\n");
}

static VOID
CheckNotice(HWND Dialog)
{
    HWND Submit = GetDlgItem(Dialog, ID_SUBMIT), User, Before = NULL;
    ULONG i, Chosen = 0;
    int Next;

    ok(Submit && IsWindowVisible(Submit), "There is no sign-in button\n");
    ok(GetDlgItem(Dialog, ID_STATUS) != NULL, "There is no place for errors\n");
    CheckControls(Dialog);
    CheckPower(Dialog);
    ok(TabReaches(Dialog, Submit), "Tab does not reach the sign-in button\n");

    for (i = 0; (User = GetDlgItem(Dialog, ID_USERS + i)) != NULL; i++)
    {
        ok((GetWindowLongW(User, GWL_STYLE) & BS_TYPEMASK) == BS_RADIOBUTTON, "User %lu is no radio button\n", i);
        if (SendMessageW(User, BM_GETCHECK, 0, 0) == BST_CHECKED)
        {
            Chosen++;
            Before = User;
        }
    }
    if (i < 2)
        return;
    ok(Chosen == 1, "%lu users are chosen\n", Chosen);
    if (!Before)
        return;
    SetFocus(Before);
    Next = ID_USERS + (GetDlgCtrlID(Before) - ID_USERS + 1) % i;
    SendMessageW(Before, WM_KEYDOWN, VK_DOWN, 0);
    ok(GetFocus() == GetDlgItem(Dialog, Next), "Down went to control %d, expected %d\n",
       GetDlgCtrlID(GetFocus()), Next);
    ok(SendDlgItemMessageW(Dialog, Next, BM_GETCHECK, 0, 0) == BST_CHECKED, "Down did not choose the user\n");
    ok(SendMessageW(Before, BM_GETCHECK, 0, 0) == BST_UNCHECKED, "The user before is still chosen\n");
    CheckControls(Dialog);
}

static VOID
CheckMismatch(HWND Dialog)
{
    WCHAR Text[256] = L"", Expected[256] = L"";
    HWINEVENTHOOK Hook;
    MSG Message;

    CheckControls(Dialog);
    LoadStringW(Module, IDS_MISMATCH, Expected, ARRAYSIZE(Expected));
    SetDlgItemTextW(Dialog, ID_OLD_PASSWORD, L"old");
    SetDlgItemTextW(Dialog, ID_NEW_PASSWORD, L"one");
    SetDlgItemTextW(Dialog, ID_CONFIRM, L"two");
    Hook = SetWinEventHook(EVENT_SYSTEM_ALERT, EVENT_SYSTEM_ALERT, NULL, OnAlert, GetCurrentProcessId(),
                           GetCurrentThreadId(), WINEVENT_OUTOFCONTEXT);
    ok(Hook != NULL, "SetWinEventHook failed\n");
    SendMessageW(Dialog, WM_COMMAND, MAKEWPARAM(ID_SUBMIT, BN_CLICKED), (LPARAM)GetDlgItem(Dialog, ID_SUBMIT));
    PeekMessageW(&Message, NULL, 0, 0, PM_NOREMOVE);
    UnhookWinEvent(Hook);

    GetDlgItemTextW(Dialog, ID_STATUS, Text, ARRAYSIZE(Text));
    ok(Expected[0] && !wcscmp(Text, Expected), "The error is %s, expected %s\n", wine_dbgstr_w(Text),
       wine_dbgstr_w(Expected));
    ok(Alerts == 1, "%lu alerts\n", Alerts);
    ok(AlertWindow == GetDlgItem(Dialog, ID_STATUS), "The alert is about %p\n", AlertWindow);
    ok(GetFocus() == GetDlgItem(Dialog, ID_NEW_PASSWORD), "The focus is on %p\n", GetFocus());

    SendDlgItemMessageW(Dialog, ID_NEW_PASSWORD, WM_CHAR, 'x', 1);
    GetDlgItemTextW(Dialog, ID_STATUS, Text, ARRAYSIZE(Text));
    ok(wcscmp(Text, Expected), "The error stays while the next password is typed\n");
}

static HWND
FindOption(HWND Dialog, UINT Id)
{
    WCHAR Text[128], Expected[128] = L"";
    HWND Option;
    ULONG i;

    LoadStringW(Module, Id, Expected, ARRAYSIZE(Expected));
    for (i = 0; (Option = GetDlgItem(Dialog, ID_OPTIONS + i)) != NULL; i++)
    {
        GetWindowTextW(Option, Text, ARRAYSIZE(Text));
        if (Expected[0] && !wcscmp(Text, Expected))
            return Option;
    }
    return NULL;
}

static VOID
CheckSecurity(HWND Dialog)
{
    HWND Option = GetDlgItem(Dialog, ID_OPTIONS);

    if (Stage == 0)
    {
        Stage = 1;
        CheckControls(Dialog);
        /* Policies can leave nothing but Cancel */
        ok(GetFocus() == (Option ? Option : GetDlgItem(Dialog, ID_CANCEL)), "The focus is on %p\n", GetFocus());
        ok(TabReaches(Dialog, GetDlgItem(Dialog, ID_CANCEL)), "Tab does not reach Cancel\n");
        CheckPower(Dialog);
        Option = FindOption(Dialog, IDS_CHANGE);
        if (Option)
        {
            Posted = FALSE;
            SendMessageW(Dialog, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(Option), BN_CLICKED), (LPARAM)Option);
            return;
        }
        skip("Nobody can change the password here\n");
    }
    else
    {
        Stage = 2;
        CheckMismatch(Dialog);
    }
    Checked++;
    KillTimer(Dialog, DEADLINE_TIMER);
    EndDialog(Dialog, WLX_SAS_ACTION_NONE);
}

static BOOL
IsReady(HWND Dialog)
{
    HWND Control = GetDlgItem(Dialog, Stage == 0 ? ID_OPTIONS : ID_NEW_PASSWORD);

    if (Stage == 0 && !Control)
        Control = GetDlgItem(Dialog, ID_CANCEL);
    return Stage < 2 && Control && IsWindowVisible(Control);
}

static INT_PTR CALLBACK
NoticeProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    if (Message == WM_INITDIALOG)
    {
        Dialogs++;
        PostMessageW(Dialog, WM_READY, 0, 0);
    }
    else if (Message == WM_READY)
    {
        CheckNotice(Dialog);
        Checked++;
        EndDialog(Dialog, 0);
        return TRUE;
    }
    return ScreenProc(Dialog, Message, wParam, lParam);
}

static INT_PTR CALLBACK
SecurityProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    INT_PTR Result;

    if (Message == WM_READY)
    {
        CheckSecurity(Dialog);
        return TRUE;
    }
    if (Message == WM_TIMER && wParam == DEADLINE_TIMER)
    {
        ok(FALSE, "The controls of stage %d did not appear\n", Stage);
        KillTimer(Dialog, DEADLINE_TIMER);
        EndDialog(Dialog, WLX_SAS_ACTION_NONE);
        return TRUE;
    }
    Result = ScreenProc(Dialog, Message, wParam, lParam);
    if (Message == WM_INITDIALOG && !SetTimer(Dialog, DEADLINE_TIMER, DEADLINE, NULL))
    {
        ok(FALSE, "SetTimer failed with %lu\n", GetLastError());
        EndDialog(Dialog, WLX_SAS_ACTION_NONE);
        return Result;
    }
    /* The controls come when the page has slid in */
    if (!Posted && IsReady(Dialog))
        Posted = PostMessageW(Dialog, WM_READY, 0, 0);
    return Result;
}

static int WINAPI
NoticeDialogBoxParam(HANDLE Wlx, HANDLE Instance, LPWSTR Template, HWND Owner, DLGPROC Proc, LPARAM Parameter)
{
    ScreenProc = Proc;
    return (int)DialogBoxParamW(Instance, Template, Owner, NoticeProc, Parameter);
}

static int WINAPI
SecurityDialogBoxParam(HANDLE Wlx, HANDLE Instance, LPWSTR Template, HWND Owner, DLGPROC Proc, LPARAM Parameter)
{
    ScreenProc = Proc;
    return (int)DialogBoxParamW(Instance, Template, Owner, SecurityProc, Parameter);
}

static VOID WINAPI
ScreenUseCtrlAltDel(HANDLE Wlx)
{
}

static VOID WINAPI
ScreenSasNotify(HANDLE Wlx, DWORD Type)
{
}

START_TEST(SignInAccess)
{
    WLX_DISPATCH_VERSION_1_4 Dispatch = { 0 };
    BOOL (WINAPI *Initialize)(LPWSTR, HANDLE, PVOID, PVOID, PVOID *);
    VOID (WINAPI *DisplayNotice)(PVOID);
    int (WINAPI *LoggedOnSas)(PVOID, DWORD, PVOID);
    WCHAR Station[] = L"WinSta0";
    PCSTR Reason = WhyNoSignInPage();
    PVOID Context = NULL;

    Module = LoadLibraryW(L"msgina.dll");
    Initialize = Module ? (void *)GetProcAddress(Module, "WlxInitialize") : NULL;
    DisplayNotice = Module ? (void *)GetProcAddress(Module, "WlxDisplaySASNotice") : NULL;
    LoggedOnSas = Module ? (void *)GetProcAddress(Module, "WlxLoggedOnSAS") : NULL;
    if (!Initialize || !DisplayNotice || !LoggedOnSas)
    {
        skip("This system has no msgina.dll\n");
        return;
    }
    Dispatch.WlxUseCtrlAltDel = ScreenUseCtrlAltDel;
    Dispatch.WlxSasNotify = ScreenSasNotify;
    Dispatch.WlxDialogBoxParam = NoticeDialogBoxParam;
    ok(Initialize(Station, NULL, NULL, &Dispatch, &Context), "WlxInitialize failed\n");
    if (!Context)
        return;

    if (Reason)
    {
        skip("No sign-in page here: %s\n", Reason);
    }
    else
    {
        DisplayNotice(Context);
        ok(Dialogs == 1 && Checked == 1, "%lu pages, %lu checked\n", Dialogs, Checked);
    }

    Checked = 0;
    Dispatch.WlxDialogBoxParam = SecurityDialogBoxParam;
    LoggedOnSas(Context, WLX_SAS_TYPE_CTRL_ALT_DEL, NULL);
    ok(Checked == 1, "The security screen came to stage %d\n", Stage);
}
