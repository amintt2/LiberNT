/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test InternetGetCookieEx2, InternetSetCookieEx2 and the per-site cookie decisions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <wininet.h>

typedef DWORD (WINAPI *PGETCOOKIEEX2)(PCWSTR, PCWSTR, DWORD, INTERNET_COOKIE2 **, PDWORD);
typedef DWORD (WINAPI *PSETCOOKIEEX2)(PCWSTR, const INTERNET_COOKIE2 *, PCWSTR, DWORD, PDWORD);
typedef void (WINAPI *PFREECOOKIES)(INTERNET_COOKIE2 *, DWORD);
typedef BOOL (WINAPI *PISLEGALA)(const char *, const char *);

static PGETCOOKIEEX2 GetEx2;
static PSETCOOKIEEX2 SetEx2;
static PFREECOOKIES FreeAll;

static const WCHAR Url[] = L"http://www.libernt-cookies.test/dir/page";
static const WCHAR SecureUrl[] = L"https://www.libernt-cookies.test/dir/page";
static const WCHAR SubUrl[] = L"http://sub.www.libernt-cookies.test/dir/page";

static DWORD
Set(const WCHAR *Target, const WCHAR *Name, const WCHAR *Value, const WCHAR *Domain, DWORD CookieFlags,
    DWORD Flags, DWORD *State)
{
    INTERNET_COOKIE2 Cookie = { 0 };

    Cookie.pwszName = (WCHAR *)Name;
    Cookie.pwszValue = (WCHAR *)Value;
    Cookie.pwszDomain = (WCHAR *)Domain;
    Cookie.pwszPath = (WCHAR *)L"/";
    Cookie.dwFlags = CookieFlags;
    *State = 0xdead;
    return SetEx2(Target, &Cookie, NULL, Flags, State);
}

static BOOL
Has(const WCHAR *Target, const WCHAR *Name, DWORD Flags)
{
    INTERNET_COOKIE2 *Cookies = NULL;
    DWORD Count = 0, Error;

    Error = GetEx2(Target, Name, Flags, &Cookies, &Count);
    if (Error || !Count)
        return FALSE;
    ok(Count == 1, "%ls: %lu cookies\n", Name, Count);
    ok_wstr(Cookies[0].pwszName, Name);
    FreeAll(Cookies, Count);
    return TRUE;
}

static void
Remove(const WCHAR *Name, const WCHAR *Domain)
{
    INTERNET_COOKIE2 Cookie = { 0 };
    DWORD State;

    Cookie.pwszName = (WCHAR *)Name;
    Cookie.pwszValue = (WCHAR *)L"x";
    Cookie.pwszDomain = (WCHAR *)Domain;
    Cookie.pwszPath = (WCHAR *)L"/";
    Cookie.ftExpires.dwHighDateTime = 0x01A00000;
    Cookie.fExpiresSet = TRUE;
    ok_dec(SetEx2(Url, &Cookie, NULL, INTERNET_COOKIE_NON_SCRIPT, &State), ERROR_SUCCESS);
    ok(!Has(SecureUrl, Name, INTERNET_COOKIE_NON_SCRIPT), "%ls is still there\n", Name);
}

static void
TestFields(void)
{
    INTERNET_COOKIE2 Cookie = { 0 }, *Cookies;
    DWORD State, Count;
    FILETIME Expiry;

    ok_dec(Set(Url, L"plain", L"one=two", NULL, 0, 0, &State), ERROR_SUCCESS);
    ok_dec(State, COOKIE_STATE_ACCEPT);

    Cookies = NULL;
    Count = 0;
    ok_dec(GetEx2(Url, L"plain", 0, &Cookies, &Count), ERROR_SUCCESS);
    ok_dec(Count, 1);
    if (Cookies && Count == 1)
    {
        ok_wstr(Cookies->pwszName, L"plain");
        ok_wstr(Cookies->pwszValue, L"one=two");
        ok_wstr(Cookies->pwszDomain, L"www.libernt-cookies.test");
        ok_wstr(Cookies->pwszPath, L"/");
        ok(Cookies->dwFlags & INTERNET_COOKIE_IS_SESSION, "flags %lx\n", Cookies->dwFlags);
        ok(!Cookies->fExpiresSet, "A session cookie has an expiry time\n");
        FreeAll(Cookies, Count);
    }

    GetSystemTimeAsFileTime(&Expiry);
    Expiry.dwHighDateTime += 0x1000;
    Cookie.pwszName = (WCHAR *)L"lasting";
    Cookie.pwszValue = (WCHAR *)L"yes";
    Cookie.pwszDomain = (WCHAR *)L".libernt-cookies.test";
    Cookie.pwszPath = (WCHAR *)L"/";
    Cookie.ftExpires = Expiry;
    Cookie.fExpiresSet = TRUE;
    ok_dec(SetEx2(Url, &Cookie, NULL, 0, &State), ERROR_SUCCESS);
    ok_dec(State, COOKIE_STATE_ACCEPT);

    Cookies = NULL;
    Count = 0;
    ok_dec(GetEx2(Url, L"lasting", 0, &Cookies, &Count), ERROR_SUCCESS);
    ok_dec(Count, 1);
    if (Cookies && Count == 1)
    {
        ok(!(Cookies->dwFlags & INTERNET_COOKIE_IS_SESSION), "flags %lx\n", Cookies->dwFlags);
        ok(Cookies->fExpiresSet, "No expiry time\n");
        ok(!CompareFileTime(&Cookies->ftExpires, &Expiry), "Another expiry time\n");
        FreeAll(Cookies, Count);
    }

    Cookies = NULL;
    Count = 0;
    ok_dec(GetEx2(Url, NULL, 0, &Cookies, &Count), ERROR_SUCCESS);
    ok_dec(Count, 2);
    if (Cookies)
        FreeAll(Cookies, Count);

    Remove(L"plain", NULL);
    Remove(L"lasting", L"libernt-cookies.test");
}

static void
TestVisibility(void)
{
    DWORD State;

    ok_dec(Set(Url, L"secure", L"1", NULL, INTERNET_COOKIE_IS_SECURE, 0, &State), ERROR_SUCCESS);
    ok(!Has(Url, L"secure", 0), "A secure cookie is visible over http\n");
    ok(Has(SecureUrl, L"secure", 0), "A secure cookie is not visible over https\n");
    Remove(L"secure", NULL);

    ok_dec(InternetSetCookieExW(SecureUrl, L"attr", L"1; path=/; secure", 0, 0), COOKIE_STATE_ACCEPT);
    ok(!Has(Url, L"attr", 0), "The secure attribute was ignored\n");
    ok(Has(SecureUrl, L"attr", 0), "The secure attribute hides the cookie from https\n");
    Remove(L"attr", NULL);

    ok(Set(Url, L"hidden", L"1", NULL, INTERNET_COOKIE_HTTPONLY, 0, &State) != ERROR_SUCCESS,
       "A script can set an HTTP-only cookie\n");
    ok(!Has(Url, L"hidden", INTERNET_COOKIE_NON_SCRIPT), "The refused cookie was stored\n");
    ok_dec(Set(Url, L"hidden", L"1", NULL, INTERNET_COOKIE_HTTPONLY, INTERNET_COOKIE_NON_SCRIPT, &State),
           ERROR_SUCCESS);
    ok(!Has(Url, L"hidden", 0), "A script can read an HTTP-only cookie\n");
    ok(Has(Url, L"hidden", INTERNET_COOKIE_NON_SCRIPT), "The HTTP-only cookie is missing\n");
    Remove(L"hidden", NULL);

    ok_dec(Set(Url, L"strict", L"1", NULL, INTERNET_COOKIE_SAME_SITE_STRICT, 0, &State), ERROR_SUCCESS);
    ok(Has(Url, L"strict", 0), "The SameSite cookie is missing\n");
    ok(!Has(Url, L"strict", INTERNET_COOKIE_SAME_SITE_LEVEL_CROSS_SITE), "A SameSite cookie crosses sites\n");
    Remove(L"strict", NULL);

    ok_dec(Set(Url, L"host", L"1", NULL, 0, INTERNET_COOKIE_APPLY_HOST_ONLY, &State), ERROR_SUCCESS);
    ok(Has(Url, L"host", 0), "The host-only cookie is missing\n");
    ok(!Has(SubUrl, L"host", 0), "A host-only cookie is visible in a subdomain\n");
    Remove(L"host", NULL);

    ok_dec(Set(Url, L"wide", L"1", L"www.libernt-cookies.test", 0, INTERNET_COOKIE_APPLY_HOST_ONLY, &State),
           ERROR_SUCCESS);
    ok(Has(SubUrl, L"wide", 0), "A domain cookie is not visible in a subdomain\n");
    Remove(L"wide", NULL);
}

static void
TestErrors(void)
{
    INTERNET_COOKIE2 *Cookies = (INTERNET_COOKIE2 *)1;
    DWORD State, Count = 1;

    ok(GetEx2(NULL, NULL, 0, &Cookies, &Count) != ERROR_SUCCESS, "No URL is accepted\n");
    ok(Set(Url, L"other", L"1", L"another.test", 0, 0, &State) != ERROR_SUCCESS, "A foreign domain is accepted\n");
    ok(!Has(L"http://another.test/", L"other", 0), "The foreign cookie was stored\n");
    ok(Set(Url, L"line", L"1\r\nX: y", NULL, 0, 0, &State) != ERROR_SUCCESS, "A line break is accepted\n");
    ok(!Has(Url, L"line", 0), "The cookie with a line break was stored\n");
    FreeAll(NULL, 0);
}

static void
CheckDecisions(void)
{
    static const WCHAR Host[] = L"www.libernt-cookies.test";
    ULONG Decision, Size, Index, Found = 0;
    WCHAR Name[256];
    char NameA[256];
    DWORD State;

    SetLastError(0xdead);
    ok(!InternetSetPerSiteCookieDecisionW(NULL, COOKIE_STATE_ACCEPT), "No host is accepted\n");
    ok(!InternetGetPerSiteCookieDecisionW(L"never-decided.test", &Decision), "A decision from nowhere\n");

    ok(InternetSetPerSiteCookieDecisionW(Host, COOKIE_STATE_REJECT), "error %lu\n", GetLastError());
    Decision = 0xdead;
    ok(InternetGetPerSiteCookieDecisionW(L"other.libernt-cookies.test", &Decision), "error %lu\n", GetLastError());
    ok_dec(Decision, COOKIE_STATE_REJECT);
    Decision = 0xdead;
    ok(InternetGetPerSiteCookieDecisionA("LIBERNT-cookies.test", &Decision), "error %lu\n", GetLastError());
    ok_dec(Decision, COOKIE_STATE_REJECT);

    for (Index = 0;; Index++)
    {
        Size = ARRAYSIZE(Name);
        Decision = 0xdead;
        if (!InternetEnumPerSiteCookieDecisionW(Name, &Size, &Decision, Index))
            break;
        if (wcsicmp(Name, L"libernt-cookies.test"))
            continue;
        Found++;
        ok_dec(Decision, COOKIE_STATE_REJECT);

        Size = 1;
        SetLastError(0xdead);
        ok(!InternetEnumPerSiteCookieDecisionW(Name, &Size, &Decision, Index), "A short buffer is accepted\n");
        Size = ARRAYSIZE(NameA);
        ok(InternetEnumPerSiteCookieDecisionA(NameA, &Size, &Decision, Index), "error %lu\n", GetLastError());
        ok_str(NameA, "libernt-cookies.test");
    }
    ok_dec(GetLastError(), ERROR_NO_MORE_ITEMS);
    ok_dec(Found, 1);

    Set(Url, L"blocked", L"1", NULL, 0, 0, &State);
    ok_dec(State, COOKIE_STATE_REJECT);

    ok(InternetSetPerSiteCookieDecisionA("libernt-cookies.test", COOKIE_STATE_ACCEPT), "error %lu\n", GetLastError());
    ok(!Has(Url, L"blocked", 0), "The blocked cookie was stored\n");
    ok_dec(Set(Url, L"allowed", L"1", NULL, 0, 0, &State), ERROR_SUCCESS);
    ok_dec(State, COOKIE_STATE_ACCEPT);
    ok(Has(Url, L"allowed", 0), "The allowed cookie is missing\n");
    Remove(L"allowed", NULL);

    ok(InternetClearAllPerSiteCookieDecisions(), "error %lu\n", GetLastError());
    ok(!InternetGetPerSiteCookieDecisionW(Host, &Decision), "The decision was not cleared\n");
    Size = ARRAYSIZE(Name);
    SetLastError(0xdead);
    ok(!InternetEnumPerSiteCookieDecisionW(Name, &Size, &Decision, 0), "A decision is left\n");
    ok_dec(GetLastError(), ERROR_NO_MORE_ITEMS);
}

/* The decisions of the user stay out of reach: HKEY_CURRENT_USER is an empty key during the test */
static void
TestDecisions(void)
{
    WCHAR Name[64];
    DWORD Disposition;
    LSTATUS Status;
    HKEY Key;

    _snwprintf(Name, ARRAYSIZE(Name), L"Software\\LiberNT_wininet_%lx_%lx", GetCurrentProcessId(), GetTickCount());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Name, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, &Disposition);
    ok_dec(Status, ERROR_SUCCESS);
    if (Status)
        return;
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        skip("The test key exists\n");
        RegCloseKey(Key);
        return;
    }
    Status = RegOverridePredefKey(HKEY_CURRENT_USER, Key);
    ok_dec(Status, ERROR_SUCCESS);
    if (!Status)
    {
        CheckDecisions();
        Status = RegOverridePredefKey(HKEY_CURRENT_USER, NULL);
        ok_dec(Status, ERROR_SUCCESS);
    }
    RegCloseKey(Key);
    if (!Status)
        ok_dec(RegDeleteTreeW(HKEY_CURRENT_USER, Name), ERROR_SUCCESS);
}

START_TEST(CookieStore)
{
    HMODULE Module = GetModuleHandleW(L"wininet.dll");
    PISLEGALA IsLegalA;

    if (!Module)
        Module = LoadLibraryW(L"wininet.dll");
    GetEx2 = (PGETCOOKIEEX2)GetProcAddress(Module, "InternetGetCookieEx2");
    SetEx2 = (PSETCOOKIEEX2)GetProcAddress(Module, "InternetSetCookieEx2");
    FreeAll = (PFREECOOKIES)GetProcAddress(Module, "InternetFreeCookies");
    IsLegalA = (PISLEGALA)GetProcAddress(Module, (const char *)116);
    ok(GetEx2 && SetEx2 && FreeAll, "The Ex2 cookie functions are not exported\n");
    if (!GetEx2 || !SetEx2 || !FreeAll)
        return;

    TestFields();
    TestVisibility();
    TestErrors();
    TestDecisions();

    ok(IsLegalA != NULL, "Ordinal 116 is not exported\n");
    if (IsLegalA)
    {
        ok(IsLegalA("example.com", "www.example.com"), "error %lu\n", GetLastError());
        ok(!IsLegalA("example.org", "www.example.com"), "A foreign domain is legal\n");
    }
}
