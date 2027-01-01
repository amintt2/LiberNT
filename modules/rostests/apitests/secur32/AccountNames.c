/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the names and passwords of accounts in secur32
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#define SECURITY_WIN32
#include <security.h>
#include <ntsecapi.h>
#include <lm.h>

typedef struct _USER_DATA
{
    UNICODE_STRING UserName;
    UNICODE_STRING LogonDomainName;
    UNICODE_STRING LogonServer;
    PSID Sid;
} USER_DATA;

SECURITY_STATUS SEC_ENTRY GetSecurityUserInfo(PLUID, ULONG, USER_DATA **);

static
VOID
TestTranslate(VOID)
{
    WCHAR Name[256];
    ULONG Size = ARRAYSIZE(Name);
    BOOLEAN Ret;

    SetLastError(0xdeadbeef);
    Ret = TranslateNameW(NULL, NameSamCompatible, NameDisplay, Name, &Size);
    ok(!Ret && GetLastError() != 0xdeadbeef, "returned %d, error %lu\n", Ret, GetLastError());
    SetLastError(0xdeadbeef);
    Ret = TranslateNameW(L"nowhere\\nobody", NameSamCompatible, NameDisplay, Name, &Size);
    ok(!Ret && GetLastError() != 0xdeadbeef && GetLastError() != ERROR_SUCCESS, "returned %d, error %lu\n", Ret,
       GetLastError());
    SetLastError(0xdeadbeef);
    Ret = TranslateNameA("nowhere\\nobody", NameSamCompatible, NameDisplay, (LPSTR)Name, &Size);
    ok(!Ret && GetLastError() != 0xdeadbeef && GetLastError() != ERROR_SUCCESS, "returned %d, error %lu\n", Ret,
       GetLastError());
}

static
VOID
TestUserInfo(VOID)
{
    BYTE Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    PTOKEN_USER User = (PTOKEN_USER)Buffer;
    WCHAR Name[256];
    USER_DATA *Data = NULL;
    LUID Wrong = { 0x12345678, 0x7654321 };
    SECURITY_STATUS Status;
    HANDLE Token;
    DWORD Size;

    Status = GetSecurityUserInfo(NULL, 0, &Data);
    ok(Status == 0 && Data, "GetSecurityUserInfo returned 0x%lx\n", Status);
    if (Status == 0 && Data)
    {
        Size = ARRAYSIZE(Name);
        ok(GetUserNameW(Name, &Size), "GetUserNameW failed with %lu\n", GetLastError());
        ok(Data->UserName.Length == wcslen(Name) * sizeof(WCHAR) &&
           !_wcsnicmp(Data->UserName.Buffer, Name, wcslen(Name)), "user %.*ls\n",
           (int)(Data->UserName.Length / sizeof(WCHAR)), Data->UserName.Buffer);
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token))
        {
            ok(GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Size), "no user, error %lu\n",
               GetLastError());
            ok(Data->Sid && EqualSid(Data->Sid, User->User.Sid), "another SID\n");
            CloseHandle(Token);
        }
        LsaFreeReturnBuffer(Data);
    }
    Data = NULL;
    Status = GetSecurityUserInfo(&Wrong, 0, &Data);
    ok(Status != 0 && !Data, "a session that does not exist returned 0x%lx\n", Status);
}

static
VOID
TestPassword(VOID)
{
    WCHAR User[] = L"LntPwdTest", Old[] = L"Old-Passw0rd!x", New[] = L"New-Passw0rd!y", Wrong[] = L"Wrong-Passw0rd!z";
    USER_INFO_1 Info = { User, Old, 0, USER_PRIV_USER, NULL, NULL, UF_SCRIPT, NULL };
    WCHAR Computer[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD Size = ARRAYSIZE(Computer);
    SecBufferDesc Output = { SECBUFFER_VERSION, 0, NULL };
    SECURITY_STATUS Status;
    NET_API_STATUS Net;
    HANDLE Token;

    Status = ChangeAccountPasswordW((LPWSTR)L"NoSuchPackage", NULL, User, Old, New, FALSE, 0, &Output);
    ok(Status == SEC_E_SECPKG_NOT_FOUND, "ChangeAccountPasswordW returned 0x%lx\n", Status);

    GetComputerNameW(Computer, &Size);
    Net = NetUserAdd(NULL, 1, (LPBYTE)&Info, NULL);
    if (Net != NERR_Success)
    {
        skip("Cannot add a user (%lu)\n", Net);
        return;
    }
    Status = ChangeAccountPasswordW((LPWSTR)L"Negotiate", Computer, User, Wrong, New, FALSE, 0, &Output);
    ok(Status != SEC_E_OK, "a wrong password is accepted\n");
    ok(!LogonUserW(User, Computer, New, LOGON32_LOGON_NETWORK, LOGON32_PROVIDER_DEFAULT, &Token),
       "the password has changed\n");
    Status = ChangeAccountPasswordW((LPWSTR)L"Negotiate", Computer, User, Old, New, FALSE, 0, &Output);
    ok(Status == SEC_E_OK, "ChangeAccountPasswordW returned 0x%lx\n", Status);
    if (LogonUserW(User, Computer, New, LOGON32_LOGON_NETWORK, LOGON32_PROVIDER_DEFAULT, &Token))
        CloseHandle(Token);
    else
        ok(FALSE, "no logon with the new password, error %lu\n", GetLastError());
    NetUserDel(NULL, User);
}

START_TEST(AccountNames)
{
    TestTranslate();
    TestUserInfo();
    TestPassword();
}
