/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for authentication buffers and the Windows credential prompt
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <ntsecapi.h>
#include <wincred.h>
#include <sspi.h>
#include <objbase.h>
#include <strsafe.h>

DWORD WINAPI CredUIReadSSOCredA(PCSTR Realm, PSTR *UserName);

#define TITLE L"LiberNT credential test"

typedef struct _TYPED
{
    PCWSTR User;
    PCWSTR Password;
    UINT Button;
    BOOL Found;
} TYPED;

static VOID TestPacking(DWORD Flags)
{
    WCHAR User[64] = L"", Domain[64] = L"", Password[512] = L"";
    DWORD Size = 0, Users = 64, Domains = 64, Passwords = 512;
    KERB_INTERACTIVE_LOGON *Logon;
    BYTE Buffer[2048];

    SetLastError(0xDEAD);
    ok(!CredPackAuthenticationBufferW(Flags, L"DOM\\bob", L"pass", NULL, &Size), "a missing buffer was accepted\n");
    ok_err(ERROR_INSUFFICIENT_BUFFER);
    ok(Size > 0 && Size <= sizeof(Buffer), "size %lu\n", Size);
    ok(CredPackAuthenticationBufferW(Flags, L"DOM\\bob", L"pass", Buffer, &Size), "error %lu\n", GetLastError());

    if (!Flags)
    {
        Logon = (KERB_INTERACTIVE_LOGON *)Buffer;
        ok_int(Logon->MessageType, KerbInteractiveLogon);
        ok_int(Logon->LogonDomainName.Length, 6);
        ok_int(Logon->UserName.Length, 6);
        ok_int(Logon->Password.Length, 8);
        ok((ULONG_PTR)Logon->UserName.Buffer < Size, "the user name is not an offset: %p\n", Logon->UserName.Buffer);
        ok(!memcmp(Buffer + (ULONG_PTR)Logon->UserName.Buffer, L"bob", 6), "wrong user name\n");
    }

    ok(CredUnPackAuthenticationBufferW(Flags & CRED_PACK_PROTECTED_CREDENTIALS, Buffer, Size, User, &Users, Domain,
                                       &Domains, Password, &Passwords),
       "flags %lx, error %lu\n", Flags, GetLastError());
    ok_wstr(User, L"bob");
    ok_wstr(Domain, L"DOM");
    ok_wstr(Password, L"pass");

    if (Flags & CRED_PACK_PROTECTED_CREDENTIALS)
    {
        Users = Domains = 64;
        Passwords = 512;
        ok(CredUnPackAuthenticationBufferW(0, Buffer, Size, User, &Users, Domain, &Domains, Password, &Passwords),
           "error %lu\n", GetLastError());
        ok(wcscmp(Password, L"pass") != 0, "the password is not protected\n");
    }
}

static VOID TestGeneric(VOID)
{
    WCHAR User[64] = L"", Domain[64] = L"", Password[64] = L"";
    DWORD Size = 0, Users = 64, Domains = 64, Passwords = 64;
    BYTE Buffer[2048];
    BOOL Result;

    SetLastError(0xDEAD);
    Result = CredPackAuthenticationBufferW(CRED_PACK_GENERIC_CREDENTIALS, L"DOM\\bob", L"pass", NULL, &Size);
    ok(!Result, "a missing buffer was accepted\n");
    if (is_reactos())
    {
        ok_err(ERROR_NOT_SUPPORTED);
        return;
    }
    ok_err(ERROR_INSUFFICIENT_BUFFER);
    ok(Size > 0 && Size <= sizeof(Buffer), "size %lu\n", Size);
    Size = sizeof(Buffer);
    Result = CredPackAuthenticationBufferW(CRED_PACK_GENERIC_CREDENTIALS, L"DOM\\bob", L"pass", Buffer, &Size);
    ok(Result, "error %lu\n", GetLastError());
    trace("generic buffer: %lu bytes, starts with %08lx\n", Size, *(PULONG)Buffer);
    Result = CredUnPackAuthenticationBufferW(0, Buffer, Size, User, &Users, Domain, &Domains, Password, &Passwords);
    ok(Result, "error %lu\n", GetLastError());
    ok_wstr(User, L"DOM\\bob");
    ok_wstr(Password, L"pass");
}

static BOOL CALLBACK FindDialog(HWND Window, LPARAM Param)
{
    WCHAR Text[64];
    DWORD Process;

    GetWindowThreadProcessId(Window, &Process);
    if (Process != GetCurrentProcessId() || !GetWindowTextW(Window, Text, ARRAYSIZE(Text)) || wcscmp(Text, TITLE))
        return TRUE;
    *(HWND *)Param = Window;
    return FALSE;
}

static BOOL CALLBACK FindPassword(HWND Window, LPARAM Param)
{
    WCHAR Class[32];

    if (!GetClassNameW(Window, Class, ARRAYSIZE(Class)) || _wcsicmp(Class, L"Edit") ||
        !(GetWindowLongW(Window, GWL_STYLE) & ES_PASSWORD))
    {
        return TRUE;
    }
    *(HWND *)Param = Window;
    return FALSE;
}

static BOOL CALLBACK FindUser(HWND Window, LPARAM Param)
{
    WCHAR Class[32];

    if (!GetClassNameW(Window, Class, ARRAYSIZE(Class)) || _wcsicmp(Class, L"ComboBoxEx32"))
        return TRUE;
    *(HWND *)Param = Window;
    return FALSE;
}

static DWORD WINAPI TypeThread(LPVOID Param)
{
    HWND Dialog = NULL, User = NULL, Password = NULL;
    TYPED *Typed = Param;
    ULONG Tries;

    for (Tries = 0; Tries < 200 && !(Dialog && IsWindowVisible(Dialog)); Tries++)
    {
        Sleep(50);
        EnumWindows(FindDialog, (LPARAM)&Dialog);
    }
    if (!Dialog)
        return 0;
    Typed->Found = TRUE;
    EnumChildWindows(Dialog, FindUser, (LPARAM)&User);
    EnumChildWindows(Dialog, FindPassword, (LPARAM)&Password);
    if (Typed->User)
        SendMessageW(User, WM_SETTEXT, 0, (LPARAM)Typed->User);
    if (Typed->Password)
        SendMessageW(Password, WM_SETTEXT, 0, (LPARAM)Typed->Password);
    PostMessageW(Dialog, WM_COMMAND, MAKEWPARAM(Typed->Button, BN_CLICKED), (LPARAM)GetDlgItem(Dialog, Typed->Button));
    return 0;
}

static DWORD Prompt(TYPED *Typed, DWORD Flags, PVOID In, ULONG InSize, PVOID *Out, ULONG *OutSize, ULONG *Package,
                    BOOL *Save)
{
    CREDUI_INFOW Info = {sizeof(Info), NULL, L"A message", TITLE, NULL};
    HANDLE Thread = CreateThread(NULL, 0, TypeThread, Typed, 0, NULL);
    DWORD Error;

    Error = CredUIPromptForWindowsCredentialsW(&Info, ERROR_LOGON_FAILURE, Package, In, InSize, Out, OutSize, Save,
                                               Flags);
    WaitForSingleObject(Thread, 20000);
    CloseHandle(Thread);
    return Error;
}

static VOID TestPrompt(VOID)
{
    TYPED Typed = {L"DOM\\bob", L"secret", IDOK}, Kept = {NULL, L"other", IDOK}, Cancel = {NULL, NULL, IDCANCEL};
    WCHAR User[64], Domain[64], Password[64];
    DWORD Users = 64, Domains = 64, Passwords = 64;
    ULONG Package = 0, Size = 0, SecondSize = 0;
    PVOID Out = NULL, Second = NULL;
    BOOL Save = TRUE;

    ok_long(CredUIPromptForWindowsCredentialsW(NULL, 0, &Package, NULL, 0, &Out, &Size, NULL, CREDUIWIN_IN_CRED_ONLY),
            ERROR_INVALID_PARAMETER);

    if (!is_reactos())
    {
        skip("The dialog of Windows has other controls\n");
        return;
    }

    ok_long(Prompt(&Typed, CREDUIWIN_CHECKBOX, NULL, 0, &Out, &Size, &Package, &Save), ERROR_SUCCESS);
    ok(Typed.Found, "no dialog\n");
    ok_int(Save, TRUE);
    if (!Out)
        return;
    ok(CredUnPackAuthenticationBufferW(0, Out, Size, User, &Users, Domain, &Domains, Password, &Passwords),
       "error %lu\n", GetLastError());
    ok_wstr(User, L"bob");
    ok_wstr(Domain, L"DOM");
    ok_wstr(Password, L"secret");

    ok_long(Prompt(&Kept, CREDUIWIN_GENERIC, Out, Size, &Second, &SecondSize, &Package, NULL), ERROR_SUCCESS);
    Users = Domains = Passwords = 64;
    ok(CredUnPackAuthenticationBufferW(0, Second, SecondSize, User, &Users, Domain, &Domains, Password, &Passwords),
       "error %lu\n", GetLastError());
    ok_wstr(User, L"DOM\\bob");
    ok_wstr(Password, L"other");
    CoTaskMemFree(Second);
    CoTaskMemFree(Out);

    ok_long(Prompt(&Cancel, 0, NULL, 0, &Out, &Size, &Package, NULL), ERROR_CANCELLED);
    ok(!Out && !Size, "a cancelled prompt returned %p, %lu\n", Out, Size);
    Package = 0xFFFF;
    ok(CredUIPromptForWindowsCredentialsW(NULL, 0, &Package, NULL, 0, &Out, &Size, NULL, CREDUIWIN_AUTHPACKAGE_ONLY),
       "an unknown package was accepted\n");
}

static VOID TestSingleLogon(VOID)
{
    WCHAR Realm[64], Target[80];
    CHAR AnsiRealm[64];
    PCREDENTIALW Credential;
    PWSTR User = NULL;
    PSTR AnsiUser = NULL;
    DWORD Error;

    StringCchPrintfW(Realm, ARRAYSIZE(Realm), L"libernt-%08lx-%08lx.test.invalid", GetCurrentProcessId(),
                     GetTickCount());
    StringCchPrintfA(AnsiRealm, ARRAYSIZE(AnsiRealm), "%ls", Realm);
    StringCchPrintfW(Target, ARRAYSIZE(Target), L"SsoRealm:%ls", Realm);

    Error = CredUIReadSSOCredW(Realm, &User);
    ok_long(Error, ERROR_NOT_FOUND);
    ok(!User, "user %p\n", User);
    if (Error != ERROR_NOT_FOUND)
    {
        LocalFree(User);
        return;
    }
    if (CredReadW(Target, CRED_TYPE_GENERIC, 0, &Credential))
    {
        CredFree(Credential);
        ok(FALSE, "%ls exists\n", Target);
        return;
    }
    Error = CredUIStoreSSOCredW(Realm, L"bob", L"pass", FALSE);
    ok_long(Error, ERROR_SUCCESS);
    if (Error != ERROR_SUCCESS)
        return;
    ok_long(CredUIReadSSOCredW(Realm, &User), ERROR_SUCCESS);
    if (User)
        ok_wstr(User, L"bob");
    LocalFree(User);
    ok_long(CredUIReadSSOCredA(AnsiRealm, &AnsiUser), ERROR_SUCCESS);
    if (AnsiUser)
        ok_str(AnsiUser, "bob");
    LocalFree(AnsiUser);
    if (is_reactos())
        ok(CredDeleteW(Target, CRED_TYPE_GENERIC, 0), "error %lu\n", GetLastError());
    else
        CredDeleteW(Target, CRED_TYPE_GENERIC, 0);
}

static VOID TestPromptingNeeded(VOID)
{
    BOOLEAN (WINAPI *Needed)(ULONG) = (PVOID)GetProcAddress(GetModuleHandleW(L"credui.dll"), "SspiIsPromptingNeeded");

    ok(Needed != NULL, "SspiIsPromptingNeeded is missing\n");
    if (!Needed)
        return;
    ok(!Needed(ERROR_SUCCESS), "success needs no prompt\n");
    ok(!Needed(SEC_I_CONTINUE_NEEDED), "a handshake that continues needs no prompt\n");
    ok(!Needed(ERROR_FILE_NOT_FOUND), "a missing file needs no prompt\n");
    ok(Needed(SEC_E_NO_CREDENTIALS), "missing credentials need a prompt\n");
    ok(Needed(SEC_E_LOGON_DENIED), "a denied logon needs a prompt\n");
    ok(Needed(ERROR_LOGON_FAILURE), "a failed logon needs a prompt\n");
}

START_TEST(AuthBuffer)
{
    TestPacking(0);
    TestPacking(CRED_PACK_WOW_BUFFER);
    TestGeneric();
    TestPacking(CRED_PACK_PROTECTED_CREDENTIALS);
    TestPrompt();
    TestSingleLogon();
    TestPromptingNeeded();
}
