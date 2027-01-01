/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test media type registration, class lookup and multibyte URIs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <winreg.h>
#include <winuser.h>
#include <urlmon.h>
#include "override.h"

static HRESULT (WINAPI *pFindMediaType)(LPCSTR, CLIPFORMAT *);
static HRESULT (WINAPI *pRegisterMediaTypeClass)(LPBC, UINT, const LPCSTR *, CLSID *, DWORD);
static HRESULT (WINAPI *pFindMediaTypeClass)(LPBC, LPCSTR, CLSID *, DWORD);
static HRESULT (WINAPI *pGetClassURL)(LPCWSTR, CLSID *);
static HRESULT (WINAPI *pCreateUriFromMultiByteString)(LPCSTR, DWORD, DWORD, DWORD, DWORD_PTR, IUri **);

static const CLSID ClassA = {0x1c0d5a10, 0x5f2e, 0x4b7a, {0x91, 0x01, 0x22, 0x33, 0x44, 0x55, 0x66, 0x71}};
static const CLSID ClassB = {0x1c0d5a11, 0x5f2e, 0x4b7a, {0x91, 0x01, 0x22, 0x33, 0x44, 0x55, 0x66, 0x72}};
static const CLSID ClassC = {0x1c0d5a12, 0x5f2e, 0x4b7a, {0x91, 0x01, 0x22, 0x33, 0x44, 0x55, 0x66, 0x73}};

#define MIME_KEY L"MIME\\Database\\Content Type\\application/x-lnt-media"

static void SetClassValue(PCWSTR Key, PCWSTR Name, PCWSTR Value)
{
    LSTATUS Status = RegSetKeyValueW(HKEY_CLASSES_ROOT, Key, Name, REG_SZ, Value, (wcslen(Value) + 1) * sizeof(WCHAR));
    ok(Status == ERROR_SUCCESS, "%ls: %ld\n", Key, Status);
}

static void TestFormats(void)
{
    LPCSTR Names[] = { "application/x-lnt-one", "application/x-lnt-two" };
    LPCSTR WithNull[] = { "application/x-lnt-one", NULL };
    CLIPFORMAT Formats[2] = { 0, 0 }, Format = 0;
    char Name[64];
    HRESULT hr;

    hr = RegisterMediaTypes(0, Names, Formats);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);
    hr = RegisterMediaTypes(2, WithNull, Formats);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);

    hr = RegisterMediaTypes(2, Names, Formats);
    ok(hr == S_OK, "hr %08lx\n", hr);
    ok(Formats[0] >= 0xC000 && Formats[1] >= 0xC000, "formats %x %x\n", Formats[0], Formats[1]);
    ok(Formats[0] != Formats[1], "both formats are %x\n", Formats[0]);
    ok(GetClipboardFormatNameA(Formats[1], Name, sizeof(Name)) && !strcmp(Name, Names[1]), "wrong name\n");

    hr = pFindMediaType(Names[1], &Format);
    ok(hr == S_OK, "hr %08lx\n", hr);
    ok(Format == Formats[1], "format %x, expected %x\n", Format, Formats[1]);
}

static void TestClasses(void)
{
    LPCSTR Names[] = { "application/x-lnt-one", "application/x-lnt-media" };
    CLSID Classes[] = { ClassA, ClassB }, Class;
    IBindCtx *First, *Second;
    WCHAR KeyName[64], ClassName[40];
    DWORD Size = sizeof(ClassName);
    BOOL Known = FALSE;
    CLSID Registered;
    LSTATUS Status;
    HRESULT hr;

    hr = CreateBindCtx(0, &First);
    ok(hr == S_OK, "hr %08lx\n", hr);
    hr = CreateBindCtx(0, &Second);
    ok(hr == S_OK, "hr %08lx\n", hr);

    hr = pRegisterMediaTypeClass(NULL, 2, Names, Classes, 0);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);
    hr = pRegisterMediaTypeClass(First, 0, Names, Classes, 0);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);
    hr = pRegisterMediaTypeClass(First, 2, Names, Classes, 0);
    ok(hr == S_OK, "hr %08lx\n", hr);

    hr = pFindMediaTypeClass(First, Names[0], &Class, 0);
    ok(hr == S_OK && IsEqualGUID(&Class, &ClassA), "hr %08lx\n", hr);
    hr = pFindMediaTypeClass(First, Names[1], &Class, 0);
    ok(hr == S_OK && IsEqualGUID(&Class, &ClassB), "hr %08lx\n", hr);
    hr = pFindMediaTypeClass(Second, Names[0], &Class, 0);
    ok(FAILED(hr), "found in another bind context\n");
    hr = pFindMediaTypeClass(First, NULL, &Class, 0);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);

    hr = pRegisterMediaTypeClass(First, 1, Names, (CLSID *)&ClassC, 0);
    ok(hr == S_OK, "hr %08lx\n", hr);
    hr = pFindMediaTypeClass(First, Names[0], &Class, 0);
    ok(hr == S_OK && IsEqualGUID(&Class, &ClassC), "not replaced, hr %08lx\n", hr);

    /* COM looks for a ProgID in the key of the machine, so it has to be one that is there */
    Status = RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\htmlfile\\CLSID", NULL, RRF_RT_REG_SZ, NULL,
                          ClassName, &Size);
    ok(Status == ERROR_SUCCESS || Status == ERROR_FILE_NOT_FOUND, "htmlfile: %ld\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        hr = IIDFromString(ClassName, &Registered);
        ok(hr == S_OK, "htmlfile has the class %ls: hr %08lx\n", ClassName, hr);
        Known = hr == S_OK;
    }

    if (!ReplaceRoot(HKEY_CLASSES_ROOT, KeyName))
        goto Cleanup;
    SetClassValue(MIME_KEY, L"CLSID", L"{1C0D5A10-5F2E-4B7A-9101-223344556671}");
    SetClassValue(L".lntmt", NULL, L"htmlfile");
    if (Known)
        SetClassValue(L"htmlfile\\CLSID", NULL, ClassName);

    hr = GetClassFileOrMime(NULL, NULL, NULL, 0, L"application/x-lnt-media", 0, &Class);
    ok(hr == S_OK && IsEqualGUID(&Class, &ClassA), "registry class, hr %08lx\n", hr);
    hr = GetClassFileOrMime(First, NULL, NULL, 0, L"application/x-lnt-media", 0, &Class);
    ok(hr == S_OK && IsEqualGUID(&Class, &ClassB), "bind context class, hr %08lx\n", hr);
    if (Known)
    {
        hr = GetClassFileOrMime(NULL, L"C:\\none\\file.lntmt", NULL, 0, NULL, 0, &Class);
        ok(hr == S_OK && IsEqualGUID(&Class, &Registered), "extension class, hr %08lx\n", hr);
    }
    else
    {
        skip("The ProgID htmlfile has no usable class on this machine: %ld\n", Status);
    }
    hr = GetClassFileOrMime(NULL, L"C:\\none\\file.lntnone", NULL, 0, NULL, 0, &Class);
    ok(FAILED(hr), "hr %08lx\n", hr);
    hr = GetClassFileOrMime(NULL, NULL, NULL, 0, NULL, 0, &Class);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);

    RestoreRoot(HKEY_CLASSES_ROOT, KeyName);

    hr = pGetClassURL(L"http://www.example.com/", &Class);
    ok(hr == E_NOTIMPL, "hr %08lx\n", hr);

Cleanup:
    IBindCtx_Release(First);
    IBindCtx_Release(Second);
}

static void TestValidUrl(void)
{
    ok(IsValidURL(NULL, NULL, 0) == E_INVALIDARG, "NULL accepted\n");
    ok(IsValidURL(NULL, L"http://www.example.com/", 1) == E_INVALIDARG, "reserved accepted\n");
    ok(IsValidURL(NULL, L"http://www.example.com/a?b", 0) == S_OK, "http refused\n");
    ok(IsValidURL(NULL, L"file:///C:/a.txt", 0) == S_OK, "file refused\n");
    ok(IsValidURL(NULL, L"not a url", 0) == S_FALSE, "text accepted\n");
    ok(IsValidURL(NULL, L"", 0) == S_FALSE, "empty accepted\n");
}

static void CheckUri(LPCSTR Input, DWORD Encoding, UINT CodePage, PCWSTR Host, PCWSTR Path, PCWSTR Query)
{
    BSTR Value;
    IUri *Uri;
    HRESULT hr;

    hr = pCreateUriFromMultiByteString(Input, Encoding, CodePage, Uri_CREATE_NO_ENCODE_FORBIDDEN_CHARACTERS, 0, &Uri);
    ok(hr == S_OK, "%s: hr %08lx\n", Input, hr);
    if (hr != S_OK)
        return;

    hr = IUri_GetHost(Uri, &Value);
    ok(hr == S_OK && !wcscmp(Value, Host), "%s: host %s\n", Input, wine_dbgstr_w(Value));
    SysFreeString(Value);
    hr = IUri_GetPath(Uri, &Value);
    ok(hr == S_OK && !wcscmp(Value, Path), "%s: path %s\n", Input, wine_dbgstr_w(Value));
    SysFreeString(Value);
    hr = IUri_GetQuery(Uri, &Value);
    ok(!wcscmp(Value, Query), "%s: query %s\n", Input, wine_dbgstr_w(Value));
    SysFreeString(Value);
    IUri_Release(Uri);
}

static void TestMultiByte(void)
{
    IUri *Uri;
    HRESULT hr;

    CheckUri("http://www.example.com/dir/a?b=c", Uri_ENCODING_RFC, 0, L"www.example.com", L"/dir/a", L"?b=c");
    CheckUri("http://www.example.com/\xe9?\xe8", Uri_ENCODING_USER_INFO_AND_PATH_IS_CP | Uri_ENCODING_QUERY_AND_FRAGMENT_IS_CP,
             1252, L"www.example.com", L"/\x00e9", L"?\x00e8");
    CheckUri("http://www.example.com/\xe9", Uri_ENCODING_USER_INFO_AND_PATH_IS_CP, 1251, L"www.example.com", L"/\x0439", L"");
    CheckUri("http://%77ww.example.com:81/a", Uri_ENCODING_HOST_IS_PERCENT_ENCODED_UTF8, 0, L"www.example.com", L"/a", L"");

    Uri = (IUri *)1;
    hr = pCreateUriFromMultiByteString("http://www.example.com/", Uri_ENCODING_HOST_IS_PERCENT_ENCODED_UTF8 |
                                       Uri_ENCODING_HOST_IS_PERCENT_ENCODED_CP, 0, 0, 0, &Uri);
    ok(hr == E_INVALIDARG && !Uri, "hr %08lx\n", hr);
    hr = pCreateUriFromMultiByteString("http://www.example.com/", 0, 0, 0, 0, NULL);
    ok(hr == E_INVALIDARG, "hr %08lx\n", hr);
    hr = pCreateUriFromMultiByteString("http://good.example%2Fevil.example/", Uri_ENCODING_HOST_IS_PERCENT_ENCODED_UTF8, 0, 0, 0, &Uri);
    ok(FAILED(hr), "escaped slash accepted in the host\n");
}

START_TEST(MediaTypes)
{
    HMODULE Module = GetModuleHandleW(L"urlmon.dll");

    pFindMediaType = (void *)GetProcAddress(Module, "FindMediaType");
    pRegisterMediaTypeClass = (void *)GetProcAddress(Module, "RegisterMediaTypeClass");
    pFindMediaTypeClass = (void *)GetProcAddress(Module, "FindMediaTypeClass");
    pGetClassURL = (void *)GetProcAddress(Module, "GetClassURL");
    pCreateUriFromMultiByteString = (void *)GetProcAddress(Module, "CreateUriFromMultiByteString");

    TestValidUrl();

    ok(pFindMediaType && pRegisterMediaTypeClass && pFindMediaTypeClass && pGetClassURL, "exports missing\n");
    if (pFindMediaType && pRegisterMediaTypeClass && pFindMediaTypeClass && pGetClassURL)
    {
        TestFormats();
        TestClasses();
    }

    ok(pCreateUriFromMultiByteString != NULL, "CreateUriFromMultiByteString missing\n");
    if (pCreateUriFromMultiByteString)
        TestMultiByte();
}
