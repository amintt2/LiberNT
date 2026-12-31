/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Antimalware Scan Interface with and without a provider
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include "provider.h"

#define PROVIDER_CLASS L"{5b7f7a3e-7c5d-4a0b-9d0f-3a1c9a5e6d21}"
#define PROVIDERS_KEY L"SOFTWARE\\Microsoft\\AMSI\\Providers"
#define CLASS_KEY L"SOFTWARE\\Classes\\CLSID\\" PROVIDER_CLASS

static HRESULT (WINAPI *pAmsiInitialize)(LPCWSTR, HAMSICONTEXT *);
static void (WINAPI *pAmsiUninitialize)(HAMSICONTEXT);
static HRESULT (WINAPI *pAmsiOpenSession)(HAMSICONTEXT, HAMSISESSION *);
static void (WINAPI *pAmsiCloseSession)(HAMSICONTEXT, HAMSISESSION);
static HRESULT (WINAPI *pAmsiScanBuffer)(HAMSICONTEXT, PVOID, ULONG, LPCWSTR, HAMSISESSION, AMSI_RESULT *);
static HRESULT (WINAPI *pAmsiScanString)(HAMSICONTEXT, LPCWSTR, LPCWSTR, HAMSISESSION, AMSI_RESULT *);
static HRESULT (WINAPI *pAmsiNotifyOperation)(HAMSICONTEXT, PVOID, ULONG, LPCWSTR, AMSI_RESULT *);

static BOOL HasOtherProviders(void)
{
    DWORD Count = 0;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, PROVIDERS_KEY, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return FALSE;
    RegQueryInfoKeyW(Key, NULL, NULL, NULL, &Count, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    RegCloseKey(Key);
    return Count != 0;
}

static void Test_Parameters(void)
{
    HAMSICONTEXT Context = NULL, Bad;
    HAMSISESSION Session, Second;
    AMSI_RESULT Result;
    BYTE Zero[64] = { 0 };
    BYTE Data[4] = { 1, 2, 3, 4 };

    ok_hex(pAmsiInitialize(NULL, &Context), E_INVALIDARG);
    ok_hex(pAmsiInitialize(L"LiberNT", NULL), E_INVALIDARG);

    ok_hex(pAmsiInitialize(L"LiberNT", &Context), S_OK);
    ok(Context != NULL, "No context\n");
    if (!Context)
        return;

    Bad = (HAMSICONTEXT)Zero;
    ok_hex(pAmsiOpenSession(NULL, &Session), E_INVALIDARG);
    ok_hex(pAmsiOpenSession(Bad, &Session), E_INVALIDARG);
    ok_hex(pAmsiOpenSession(Context, NULL), E_INVALIDARG);
    ok_hex(pAmsiOpenSession(Context, &Session), S_OK);
    ok_hex(pAmsiOpenSession(Context, &Second), S_OK);
    ok(Session != NULL, "Session is 0\n");
    ok(Second != NULL, "Session is 0\n");
    ok(Session != Second, "Both sessions are %p\n", Session);

    ok_hex(pAmsiScanBuffer(NULL, Data, sizeof(Data), NULL, NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiScanBuffer(Bad, Data, sizeof(Data), NULL, NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiScanBuffer(Context, NULL, sizeof(Data), NULL, NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiScanBuffer(Context, Data, 0, NULL, NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiScanBuffer(Context, Data, sizeof(Data), NULL, NULL, NULL), E_INVALIDARG);
    ok_hex(pAmsiScanString(Context, NULL, NULL, NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiScanString(Context, L"a", NULL, NULL, NULL), E_INVALIDARG);
    ok_hex(pAmsiNotifyOperation(NULL, Data, sizeof(Data), NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiNotifyOperation(Context, NULL, sizeof(Data), NULL, &Result), E_INVALIDARG);
    ok_hex(pAmsiNotifyOperation(Context, Data, sizeof(Data), NULL, NULL), E_INVALIDARG);

    pAmsiCloseSession(Context, Session);
    pAmsiCloseSession(Context, Second);
    pAmsiUninitialize(NULL);
    pAmsiUninitialize(Context);
}

static void Test_NoProvider(void)
{
    HAMSICONTEXT Context;
    AMSI_RESULT Result = AMSI_RESULT_DETECTED;

    if (HasOtherProviders())
    {
        skip("This system has an antimalware provider\n");
        return;
    }

    ok_hex(pAmsiInitialize(L"LiberNT", &Context), S_OK);
    ok_hex(pAmsiScanString(Context, L"content", L"name", NULL, &Result), HRESULT_FROM_WIN32(ERROR_NOT_READY));
    ok(!AmsiResultIsMalware(Result), "Result is 0x%x\n", Result);
    pAmsiUninitialize(Context);
}

/* The keys are for the whole machine, so they are only made on a system that may be changed */
static BOOL IsDisposableSystem(void)
{
    WCHAR Value[2];

    return GetEnvironmentVariableW(L"LIBERNT_TEST_DISPOSABLE_VM", Value, RTL_NUMBER_OF(Value)) == 1 && Value[0] == L'1';
}

/* Fails when the key is already there. Volatile keys do not survive a restart after a crash of the test. */
static LONG CreateNewKey(HKEY Parent, PCWSTR Name, HKEY *Key)
{
    DWORD Disposition;
    LONG Error;

    Error = RegCreateKeyExW(Parent, Name, 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, Key, &Disposition);
    if (Error == ERROR_SUCCESS && Disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(*Key);
        Error = ERROR_ALREADY_EXISTS;
    }
    return Error;
}

static BOOL RegisterProvider(BOOL *OwnClass, BOOL *OwnProvider)
{
    WCHAR Path[MAX_PATH], *Name;
    HKEY Class, Server, Provider;
    LONG Error;

    GetModuleFileNameW(NULL, Path, RTL_NUMBER_OF(Path));
    Name = wcsrchr(Path, '\\');
    if (!Name || Name - Path + 24 > RTL_NUMBER_OF(Path))
        return FALSE;
    wcscpy(Name + 1, L"amsi_provider.dll");
    if (GetFileAttributesW(Path) == INVALID_FILE_ATTRIBUTES)
    {
        ok(FALSE, "%ls is missing\n", Path);
        return FALSE;
    }

    Error = CreateNewKey(HKEY_LOCAL_MACHINE, CLASS_KEY, &Class);
    *OwnClass = Error == ERROR_SUCCESS;
    if (Error == ERROR_SUCCESS)
    {
        Error = CreateNewKey(Class, L"InprocServer32", &Server);
        if (Error == ERROR_SUCCESS)
        {
            Error = RegSetValueExW(Server, NULL, 0, REG_SZ, (PBYTE)Path, (wcslen(Path) + 1) * sizeof(WCHAR));
            if (Error == ERROR_SUCCESS)
                Error = RegSetValueExW(Server, L"ThreadingModel", 0, REG_SZ, (PBYTE)L"Both", sizeof(L"Both"));
            RegCloseKey(Server);
        }
        RegCloseKey(Class);
    }
    if (Error == ERROR_SUCCESS)
    {
        Error = CreateNewKey(HKEY_LOCAL_MACHINE, PROVIDERS_KEY L"\\" PROVIDER_CLASS, &Provider);
        *OwnProvider = Error == ERROR_SUCCESS;
        if (Error == ERROR_SUCCESS)
        {
            Error = RegSetValueExW(Provider, NULL, 0, REG_SZ, (PBYTE)L"Test", sizeof(L"Test"));
            RegCloseKey(Provider);
        }
    }
    if (Error != ERROR_SUCCESS)
        skip("Cannot register a provider: %ld\n", Error);
    return Error == ERROR_SUCCESS;
}

static void Test_Provider(void)
{
    static WCHAR Text[] = L"abcdef";
    PFN_GET_PROVIDER_LOG GetLog;
    PROVIDER_LOG *Log;
    HAMSICONTEXT Context = NULL;
    HAMSISESSION Session;
    AMSI_RESULT Result;
    HMODULE Module;
    BOOL OwnClass = FALSE, OwnProvider = FALSE;

    if (!IsDisposableSystem())
    {
        skip("Set LIBERNT_TEST_DISPOSABLE_VM=1 on a disposable system to register a provider\n");
        return;
    }
    if (HasOtherProviders())
    {
        skip("Another provider would answer too\n");
        return;
    }
    if (!RegisterProvider(&OwnClass, &OwnProvider))
        goto Cleanup;

    ok_hex(pAmsiInitialize(L"LiberNT", &Context), S_OK);
    Module = GetModuleHandleW(L"amsi_provider.dll");
    ok(Module != NULL, "The provider is not loaded\n");
    if (!Module || !Context)
        goto Cleanup;
    GetLog = (PFN_GET_PROVIDER_LOG)GetProcAddress(Module, "GetProviderLog");
    Log = GetLog();
    ok_long(Log->References, 1);

    ok_hex(pAmsiOpenSession(Context, &Session), S_OK);
    Log->NextResult = AMSI_RESULT_DETECTED;
    Log->NextStatus = S_OK;
    Result = AMSI_RESULT_CLEAN;
    ok_hex(pAmsiScanString(Context, Text, L"script", Session, &Result), S_OK);
    ok_hex(Result, AMSI_RESULT_DETECTED);
    ok_long(Log->Scans, 1);
    ok_hex(Log->AppNameStatus, S_OK);
    ok_wstr(Log->AppName, L"LiberNT");
    ok_long(Log->AppNameSize, sizeof(L"LiberNT"));
    ok_hex(Log->ContentNameStatus, S_OK);
    ok_wstr(Log->ContentName, L"script");
    ok_long(Log->ContentNameSize, sizeof(L"script"));
    ok_hex(Log->ContentSizeStatus, S_OK);
    ok_long((ULONG)Log->ContentSize, 6 * sizeof(WCHAR));
    ok_hex(Log->AddressStatus, S_OK);
    ok_ptr(Log->Address, Text);
    ok_hex(Log->SessionStatus, S_OK);
    ok_ptr(Log->Session, Session);
    ok_hex(Log->ShortStatus, E_NOT_SUFFICIENT_BUFFER);
    ok_long(Log->ShortSize, sizeof(ULONGLONG));
    ok_hex(Log->ReadStatus, S_OK);
    ok_long(Log->ReadSize, sizeof(Log->Data));
    ok(!memcmp(Log->Data, Text + 1, sizeof(Log->Data)), "Wrong data\n");

    Log->NextResult = AMSI_RESULT_NOT_DETECTED;
    ok_hex(pAmsiScanBuffer(Context, Text, 4, NULL, NULL, &Result), S_OK);
    ok_hex(Result, AMSI_RESULT_NOT_DETECTED);
    ok_long((ULONG)Log->ContentSize, 4);
    ok_long(Log->ReadSize, 2);

    Log->NextStatus = E_ACCESSDENIED;
    ok_hex(pAmsiScanBuffer(Context, Text, 4, NULL, NULL, &Result), E_ACCESSDENIED);

    Log->NextStatus = S_OK;
    ok_hex(pAmsiNotifyOperation(Context, Text, 4, L"script", &Result), S_OK);
    ok_long(Log->Notifications, 1);
    ok_long(Log->NotifyLength, 4);

    pAmsiCloseSession(Context, Session);
    ok(Log->ClosedSession == (ULONG_PTR)Session, "Closed session %I64u\n", Log->ClosedSession);

Cleanup:
    if (Context)
        pAmsiUninitialize(Context);
    if (OwnProvider)
        ok_long(RegDeleteTreeW(HKEY_LOCAL_MACHINE, PROVIDERS_KEY L"\\" PROVIDER_CLASS), ERROR_SUCCESS);
    if (OwnClass)
        ok_long(RegDeleteTreeW(HKEY_LOCAL_MACHINE, CLASS_KEY), ERROR_SUCCESS);
}

static void Test_ClassObject(void)
{
    IAntimalware *Antimalware = NULL;
    HRESULT hr;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = CoCreateInstance(&CLSID_Antimalware, NULL, CLSCTX_INPROC_SERVER, &IID_IAntimalware, (void **)&Antimalware);
    ok_hex(hr, S_OK);
    if (Antimalware)
        IAntimalware_Release(Antimalware);
    CoUninitialize();
}

START_TEST(amsi)
{
    HMODULE Module = LoadLibraryW(L"amsi.dll");

    ok(Module != NULL, "amsi.dll does not load: %lu\n", GetLastError());
    if (!Module)
        return;

#define GET(Name) p##Name = (void *)GetProcAddress(Module, #Name); ok(p##Name != NULL, #Name " is missing\n"); if (!p##Name) return
    GET(AmsiInitialize);
    GET(AmsiUninitialize);
    GET(AmsiOpenSession);
    GET(AmsiCloseSession);
    GET(AmsiScanBuffer);
    GET(AmsiScanString);
    GET(AmsiNotifyOperation);
#undef GET

    Test_Parameters();
    Test_NoProvider();
    Test_Provider();
    Test_ClassObject();
}
