/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the way from a printer client to the spooler and back
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <winuser.h>
#include <winreg.h>
#include <winspool.h>
#include <winsplp.h>

/* The level of the thread token, or the error of opening it + 100 */
static ULONG
ThreadLevel(VOID)
{
    SECURITY_IMPERSONATION_LEVEL Level = 50;
    HANDLE Token;
    DWORD Size;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
        return GetLastError() + 100;
    GetTokenInformation(Token, TokenImpersonationLevel, &Level, sizeof(Level), &Size);
    CloseHandle(Token);
    return Level;
}

static VOID
TestRoundTrip(BOOL Impersonate, SECURITY_IMPERSONATION_LEVEL Level)
{
    const ULONG Expected = Impersonate ? Level : ERROR_NO_TOKEN + 100;
    HANDLE Token;
    ULONG Found;
    BOOL Result;

    if (Impersonate)
        ok(ImpersonateSelf(Level), "ImpersonateSelf: %lu\n", GetLastError());
    Found = ThreadLevel();
    ok(Found == Expected, "before: %lu, expected %lu\n", Found, Expected);
    Token = RevertToPrinterSelf();
    ok(Token != NULL, "RevertToPrinterSelf: %lu\n", GetLastError());
    Found = ThreadLevel();
    ok(Found == ERROR_NO_TOKEN + 100, "the spooler itself: %lu\n", Found);
    if (Token)
    {
        Result = ImpersonatePrinterClient(Token);
        ok(Result, "ImpersonatePrinterClient: %lu\n", GetLastError());
        Found = ThreadLevel();
        ok(Found == Expected, "back: %lu, expected %lu\n", Found, Expected);
    }
    RevertToSelf();
}

START_TEST(PrinterSelf)
{
    HANDLE Token;
    BOOL Result;

    TestRoundTrip(FALSE, 0);
    TestRoundTrip(TRUE, SecurityImpersonation);
    TestRoundTrip(TRUE, SecurityIdentification);

    SetLastError(0xdeadbeef);
    Result = ImpersonatePrinterClient(NULL);
    ok(!Result && GetLastError() == ERROR_INVALID_HANDLE, "no token: %d, %lu\n", Result, GetLastError());

    /* Nobody can open this token, and the one of the process would be another user */
    ok(ImpersonateSelf(SecurityAnonymous), "ImpersonateSelf: %lu\n", GetLastError());
    Token = RevertToPrinterSelf();
    trace("MEASURED anonymous: %p, %lu\n", Token, GetLastError());
    if (is_reactos())
        ok(!Token, "anonymous: a token\n");
    if (Token)
        CloseHandle(Token);
    RevertToSelf();
}
