/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that the lock screen takes the password itself, from the first key on
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <winwlx.h>
#include "signinpage.h"

#define WM_RUN_NOTICE    (WM_APP + 100)
#define WM_OPEN_SIGN_IN  (WM_APP + 101)
#define WM_LOGONUI_DONE  (WM_APP + 0x40)
#define ID_USER_NAME     2201
#define ID_PASSWORD      2202
#define USER_NAME        L"nobody-signinpage"
#define PASSWORD         L"not the password"
#define WINLOGON_KEY     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon"

static DLGPROC ScreenProc;
static HWND Screen;
static PVOID Context;
static ULONG Dialogs, Notifications, SignIns, NoticeRuns;
static int (WINAPI *LoggedOutSas)(PVOID, DWORD, PLUID, PSID, PDWORD, PHANDLE, PWLX_MPR_NOTIFY_INFO, PVOID *);

static VOID
Type(HWND Window, PCWSTR Text)
{
    while (*Text)
        SendMessageW(Window, WM_CHAR, *Text++, 1);
}

static VOID
CheckText(HWND Edit, PCWSTR Expected)
{
    WCHAR Text[64] = L"";

    GetWindowTextW(Edit, Text, ARRAYSIZE(Text));
    ok(!wcscmp(Text, Expected), "Got %s, expected %s\n", wine_dbgstr_w(Text), wine_dbgstr_w(Expected));
}

static DWORD
ReadNumber(PCWSTR KeyName, PCWSTR ValueName, DWORD Default)
{
    WCHAR Text[16];
    DWORD Value, Size = sizeof(Value);

    if (RegGetValueW(HKEY_LOCAL_MACHINE, KeyName, ValueName, RRF_RT_REG_DWORD, NULL, &Value, &Size) == ERROR_SUCCESS)
        return Value;
    Size = sizeof(Text);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, KeyName, ValueName, RRF_RT_REG_SZ, NULL, Text, &Size) == ERROR_SUCCESS)
        return wcstoul(Text, NULL, 10);
    return Default;
}

static BOOL
HasText(PCWSTR ValueName)
{
    WCHAR Text[1024];
    DWORD Size = sizeof(Text);
    LONG Error = RegGetValueW(HKEY_LOCAL_MACHINE, WINLOGON_KEY, ValueName, RRF_RT_REG_SZ, NULL, Text, &Size);

    return Error == ERROR_MORE_DATA || (Error == ERROR_SUCCESS && Text[0]);
}

/* The setting that leaves the page out, or NULL on a system that has to show it */
PCSTR
WhyNoSignInPage(VOID)
{
    if (GetSystemMetrics(SM_REMOTESESSION))
        return "a remote session";
    if (ReadNumber(WINLOGON_KEY, L"AutoAdminLogon", 0))
        return "automatic sign-in";
    if (!ReadNumber(WINLOGON_KEY, L"DisableCAD", 1))
        return "Ctrl+Alt+Del first";
    if (ReadNumber(L"SOFTWARE\\Policies\\Microsoft\\Windows\\Personalization", L"NoLockScreen", 0))
        return "the policy NoLockScreen";
    if (HasText(L"LegalNoticeCaption") && HasText(L"LegalNoticeText"))
        return "a legal notice";
    return NULL;
}

static VOID
RunNotice(HWND Dialog)
{
    HWND User = GetDlgItem(Dialog, ID_USER_NAME), Password = GetDlgItem(Dialog, ID_PASSWORD);
    ULONG i;

    ok(User != NULL, "The page has no field for the user name\n");
    ok(Password != NULL, "The page has no field for the password\n");
    if (!User || !Password)
    {
        EndDialog(Dialog, 0);
        return;
    }
    ok(GetFocus() == Dialog || IsWindowVisible(GetFocus()), "The focus is on a hidden window\n");

    /* The entry for another user is the last one */
    for (i = 0; i < 8 && !IsWindowVisible(User); i++)
        SendMessageW(GetFocus(), WM_KEYDOWN, VK_DOWN, 0);
    ok(IsWindowVisible(User), "The keyboard does not reach the other user\n");
    ok(GetFocus() == User, "The focus is on %p, not on the user name\n", GetFocus());

    /* Keys that reach the page before the field are kept */
    Type(Dialog, L"n");
    CheckText(User, L"n");
    SendMessageW(Dialog, WM_COMMAND, IDOK, 0);
    ok(GetFocus() == Password, "The focus is on %p, not on the password\n", GetFocus());
    Type(Dialog, L"p");
    CheckText(Password, L"p");
    CheckText(User, L"n");

    SendMessageW(Dialog, WM_COMMAND, IDCANCEL, 0);
    CheckText(User, L"");
    CheckText(Password, L"");
    ok(Notifications == 0, "Escape left the page\n");

    Type(User, USER_NAME);
    Type(Password, PASSWORD);
    SetFocus(Password);
    SendMessageW(Dialog, WM_COMMAND, IDOK, 0);
    ok(Notifications == 1, "Winlogon was called %lu times\n", Notifications);
    CheckText(Password, L"");
    ok(!IsWindowVisible(Password), "The password field is still there\n");
    SendMessageW(Dialog, WM_COMMAND, IDOK, 0);
    ok(Notifications == 1, "A second Enter called Winlogon again\n");
    if (Notifications == 0)
        EndDialog(Dialog, 0);
}

static VOID
OpenSignIn(HWND Notice)
{
    WLX_MPR_NOTIFY_INFO Notify = { 0 };
    PVOID Profile = NULL;
    HANDLE Token = NULL;
    DWORD Options = 0;
    LUID LogonId = { 0 };
    int Action;

    Action = LoggedOutSas(Context, WLX_SAS_TYPE_CTRL_ALT_DEL, &LogonId, NULL, &Options, &Token, &Notify, &Profile);
    ok(Action == WLX_SAS_ACTION_NONE, "Got action %d\n", Action);
    EndDialog(Notice, 0);
}

static INT_PTR CALLBACK
DialogProc(HWND Dialog, UINT Message, WPARAM wParam, LPARAM lParam)
{
    INT_PTR Result;

    if (Message == WM_INITDIALOG)
    {
        Screen = Dialog;
        if (++Dialogs == 1)
            PostMessageW(Dialog, WM_RUN_NOTICE, 0, 0);
    }
    else if (Message == WM_RUN_NOTICE)
    {
        NoticeRuns++;
        RunNotice(Dialog);
        return TRUE;
    }
    else if (Message == WM_OPEN_SIGN_IN)
    {
        OpenSignIn(Dialog);
        return TRUE;
    }

    Result = ScreenProc(Dialog, Message, wParam, lParam);
    if (Message == WM_LOGONUI_DONE)
    {
        SignIns++;
        CheckText(GetDlgItem(Dialog, ID_USER_NAME), USER_NAME);
        CheckText(GetDlgItem(Dialog, ID_PASSWORD), L"");
        ok(IsWindowVisible(GetDlgItem(Dialog, ID_PASSWORD)), "There is no field for another try\n");
        ok(GetFocus() == GetDlgItem(Dialog, ID_PASSWORD), "The focus is on %p\n", GetFocus());
        EndDialog(Dialog, WLX_SAS_ACTION_NONE);
    }
    return Result;
}

static int WINAPI
ScreenDialogBoxParam(HANDLE Wlx, HANDLE Instance, LPWSTR Template, HWND Owner, DLGPROC Proc, LPARAM Parameter)
{
    ScreenProc = Proc;
    return (int)DialogBoxParamW(Instance, Template, Owner, DialogProc, Parameter);
}

static VOID WINAPI
ScreenUseCtrlAltDel(HANDLE Wlx)
{
}

static VOID WINAPI
ScreenSasNotify(HANDLE Wlx, DWORD Type)
{
    ok(Type == WLX_SAS_TYPE_CTRL_ALT_DEL, "Got type %lu\n", Type);
    if (++Notifications == 1 && Screen)
        PostMessageW(Screen, WM_OPEN_SIGN_IN, 0, 0);
}

START_TEST(SignInPage)
{
    WLX_DISPATCH_VERSION_1_4 Dispatch = { 0 };
    BOOL (WINAPI *Initialize)(LPWSTR, HANDLE, PVOID, PVOID, PVOID *);
    VOID (WINAPI *DisplayNotice)(PVOID);
    HMODULE Module = LoadLibraryW(L"msgina.dll");
    WCHAR Station[] = L"WinSta0";
    PCSTR Reason = WhyNoSignInPage();

    Initialize = Module ? (void *)GetProcAddress(Module, "WlxInitialize") : NULL;
    DisplayNotice = Module ? (void *)GetProcAddress(Module, "WlxDisplaySASNotice") : NULL;
    LoggedOutSas = Module ? (void *)GetProcAddress(Module, "WlxLoggedOutSAS") : NULL;
    if (!Initialize || !DisplayNotice || !LoggedOutSas)
    {
        skip("This system has no msgina.dll\n");
        return;
    }
    if (Reason)
    {
        skip("No sign-in page here: %s\n", Reason);
        return;
    }
    Dispatch.WlxUseCtrlAltDel = ScreenUseCtrlAltDel;
    Dispatch.WlxSasNotify = ScreenSasNotify;
    Dispatch.WlxDialogBoxParam = ScreenDialogBoxParam;
    ok(Initialize(Station, NULL, NULL, &Dispatch, &Context), "WlxInitialize failed\n");
    if (!Context)
        return;

    DisplayNotice(Context);
    ok(NoticeRuns == 1, "The page came up %lu times\n", NoticeRuns);
    ok(Notifications == 1, "Winlogon was called %lu times\n", Notifications);
    ok(SignIns == 1 && Dialogs == 2, "%lu sign-ins in %lu dialogs\n", SignIns, Dialogs);
}
