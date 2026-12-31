/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the functions that change the Winsock protocol and name space catalogs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#include <winreg.h>
#include <ws2spi.h>

static GUID TestNameSpace = {0x6d1a0a6e, 0x2b0f, 0x4c0e, {0x9a, 0x11, 0x5e, 0x21, 0x7c, 0x3d, 0x80, 0x01}};
static GUID TestProtocol = {0x6d1a0a6e, 0x2b0f, 0x4c0e, {0x9a, 0x11, 0x5e, 0x21, 0x7c, 0x3d, 0x80, 0x02}};

static INT (WSAAPI *pEnumNameSpaces)(LPDWORD, LPWSANAMESPACE_INFOEXW);
static INT (WSPAPI *pInstallNameSpaceEx)(LPWSTR, LPWSTR, DWORD, DWORD, LPGUID, LPBLOB);
static INT (WSPAPI *pWriteNameSpaceOrder)(LPGUID, DWORD);
static INT (WSPAPI *pWriteProviderOrder)(LPDWORD, DWORD);
static INT (WSPAPI *pSetProviderInfo)(LPGUID, WSC_PROVIDER_INFO_TYPE, PBYTE, size_t, DWORD, LPINT);
static INT (WSPAPI *pGetProviderInfo)(LPGUID, WSC_PROVIDER_INFO_TYPE, PBYTE, size_t *, DWORD, LPINT);
static INT (WSPAPI *pSetApplicationCategory)(LPCWSTR, DWORD, LPCWSTR, DWORD, DWORD, DWORD *, LPINT);
static INT (WSPAPI *pGetApplicationCategory)(LPCWSTR, DWORD, LPCWSTR, DWORD, DWORD *, LPINT);

static
LPWSANAMESPACE_INFOEXW
GetNameSpaces(INT *Count)
{
    LPWSANAMESPACE_INFOEXW Info;
    DWORD Length = 0;

    ok_dec(pEnumNameSpaces(&Length, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEFAULT);
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    *Count = pEnumNameSpaces(&Length, Info);
    ok(*Count > 0, "Count %d, error %d\n", *Count, WSAGetLastError());
    return Info;
}

static
LPWSAPROTOCOL_INFOW
GetProtocols(INT *Count)
{
    LPWSAPROTOCOL_INFOW Info;
    DWORD Length = 0;
    INT Error;

    WSCEnumProtocols(NULL, NULL, &Length, &Error);
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    *Count = WSCEnumProtocols(NULL, Info, &Length, &Error);
    ok(*Count > 0, "Count %d, error %d\n", *Count, Error);
    return Info;
}

static
VOID
TestNameSpaces(VOID)
{
    BYTE Data[] = {1, 2, 3, 4, 5};
    BLOB Blob = {sizeof(Data), Data};
    LPWSANAMESPACE_INFOEXW Before, Info;
    GUID Order[32];
    INT CountBefore, Count, i;

    Before = GetNameSpaces(&CountBefore);
    if (CountBefore <= 0 || CountBefore >= ARRAYSIZE(Order))
    {
        skip("Unexpected number of name spaces\n");
        return;
    }

    ok_dec(WSCUnInstallNameSpace(&TestNameSpace), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEINVAL);

    if (pInstallNameSpaceEx(L"LiberNT test", L"%SystemRoot%\\system32\\none.dll", NS_EMAIL, 7, &TestNameSpace, &Blob) != 0)
    {
        skip("The name space cannot be installed, error %d\n", WSAGetLastError());
        return;
    }
    ok_dec(pInstallNameSpaceEx(L"LiberNT test", L"none.dll", NS_EMAIL, 7, &TestNameSpace, &Blob), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSANO_RECOVERY);
    ok_dec(WSCEnableNSProvider(&TestNameSpace, FALSE), 0);

    Info = GetNameSpaces(&Count);
    ok_dec(Count, CountBefore + 1);
    if (Count == CountBefore + 1)
    {
        ok(IsEqualGUID(&Info[Count - 1].NSProviderId, &TestNameSpace), "Wrong provider\n");
        ok_dec(Info[Count - 1].dwNameSpace, NS_EMAIL);
        ok_dec(Info[Count - 1].dwVersion, 7);
        ok_dec(Info[Count - 1].fActive, FALSE);
        ok_wstr(Info[Count - 1].lpszIdentifier, L"LiberNT test");
        ok_dec(Info[Count - 1].ProviderSpecific.cbSize, sizeof(Data));
        ok(!memcmp(Info[Count - 1].ProviderSpecific.pBlobData, Data, sizeof(Data)), "Wrong data\n");
    }
    HeapFree(GetProcessHeap(), 0, Info);

    Order[0] = TestNameSpace;
    for (i = 0; i < CountBefore; i++)
        Order[i + 1] = Before[i].NSProviderId;
    ok_dec(pWriteNameSpaceOrder(Order, CountBefore), WSAEINVAL);
    ok_dec(pWriteNameSpaceOrder(Order, CountBefore + 1), 0);
    Info = GetNameSpaces(&Count);
    ok_dec(Count, CountBefore + 1);
    if (Count == CountBefore + 1)
    {
        for (i = 0; i < Count; i++)
            ok(IsEqualGUID(&Info[i].NSProviderId, &Order[i]), "Wrong provider at %d\n", i);
    }
    HeapFree(GetProcessHeap(), 0, Info);

    ok_dec(WSCUnInstallNameSpace(&TestNameSpace), 0);
    Info = GetNameSpaces(&Count);
    ok_dec(Count, CountBefore);
    for (i = 0; i < min(Count, CountBefore); i++)
        ok(IsEqualGUID(&Info[i].NSProviderId, &Before[i].NSProviderId), "Wrong provider at %d\n", i);
    HeapFree(GetProcessHeap(), 0, Info);
    HeapFree(GetProcessHeap(), 0, Before);
}

static
VOID
TestProtocols(VOID)
{
    LPWSAPROTOCOL_INFOW Before, Info;
    WSAPROTOCOL_INFOW Entry;
    DWORD Order[64], Categories = LSP_INSPECTOR, Value = 0;
    size_t Size = sizeof(Value);
    INT CountBefore, Count, Error = 0, i;

    Before = GetProtocols(&CountBefore);
    if (CountBefore <= 0 || CountBefore >= ARRAYSIZE(Order))
    {
        skip("Unexpected number of protocols\n");
        return;
    }

    ok_dec(WSCDeinstallProvider(&TestProtocol, &Error), SOCKET_ERROR);
    ok_dec(Error, WSAEINVAL);

    ZeroMemory(&Entry, sizeof(Entry));
    Entry.ProviderId = TestProtocol;
    Entry.ProtocolChain.ChainLen = LAYERED_PROTOCOL;
    Entry.dwProviderFlags = PFL_HIDDEN;
    Entry.iAddressFamily = 0x7FF0;
    wcscpy(Entry.szProtocol, L"LiberNT test");
    if (WSCInstallProvider(&TestProtocol, L"%SystemRoot%\\system32\\none.dll", &Entry, 1, &Error) != 0)
    {
        skip("The protocol cannot be installed, error %d\n", Error);
        return;
    }

    Info = GetProtocols(&Count);
    ok_dec(Count, CountBefore + 1);
    Entry = Info[Count - 1];
    ok_wstr(Entry.szProtocol, L"LiberNT test");
    HeapFree(GetProcessHeap(), 0, Info);

    wcscpy(Entry.szProtocol, L"LiberNT renamed");
    ok_dec(WSCUpdateProvider(&TestProtocol, L"%SystemRoot%\\system32\\none.dll", &Entry, 1, &Error), 0);

    ok_dec(pSetProviderInfo(&TestProtocol, ProviderInfoLspCategories, (PBYTE)&Categories, sizeof(Categories), 0, &Error), 0);
    ok_dec(pGetProviderInfo(&TestProtocol, ProviderInfoLspCategories, (PBYTE)&Value, &Size, 0, &Error), 0);
    ok_hex(Value, LSP_INSPECTOR);
    ok_dec(pGetProviderInfo(&TestProtocol, ProviderInfoAudit, (PBYTE)&Value, &Size, 0, &Error), SOCKET_ERROR);
    ok_dec(Error, ERROR_CALL_NOT_IMPLEMENTED);

    Order[0] = Entry.dwCatalogEntryId;
    for (i = 0; i < CountBefore; i++)
        Order[i + 1] = Before[i].dwCatalogEntryId;
    ok_dec(pWriteProviderOrder(Order, CountBefore), WSAEINVAL);
    ok_dec(pWriteProviderOrder(Order, CountBefore + 1), 0);
    Info = GetProtocols(&Count);
    ok_dec(Count, CountBefore + 1);
    for (i = 0; i < min(Count, CountBefore + 1); i++)
        ok_dec(Info[i].dwCatalogEntryId, Order[i]);
    ok_wstr(Info[0].szProtocol, L"LiberNT renamed");
    HeapFree(GetProcessHeap(), 0, Info);

    ok_dec(WSCDeinstallProvider(&TestProtocol, &Error), 0);
    Info = GetProtocols(&Count);
    ok_dec(Count, CountBefore);
    ok(Count == CountBefore && !memcmp(Info, Before, Count * sizeof(*Info)), "The catalog changed\n");
    HeapFree(GetProcessHeap(), 0, Info);

    ok_dec(pGetProviderInfo(&TestProtocol, ProviderInfoLspCategories, (PBYTE)&Value, &Size, 0, &Error), SOCKET_ERROR);
    ok_dec(Error, WSAEINVALIDPROVIDER);
    HeapFree(GetProcessHeap(), 0, Before);
}

static
VOID
TestApplications(VOID)
{
    static const WCHAR Path[] = L"%SystemRoot%\\libernt_provider_test.exe";
    static const WCHAR Extra[] = L"-k test";
    WCHAR Expanded[MAX_PATH], Name[64], Found[MAX_PATH];
    DWORD Categories = 0, Previous = 0xdeadbeef, Length, i;
    INT Error = 0;
    HKEY Key;

    ok_dec(pGetApplicationCategory(Path, ARRAYSIZE(Path) - 1, Extra, ARRAYSIZE(Extra) - 1, &Categories, &Error), SOCKET_ERROR);
    ok_dec(Error, WSASERVICE_NOT_FOUND);
    if (pSetApplicationCategory(Path, ARRAYSIZE(Path) - 1, Extra, ARRAYSIZE(Extra) - 1, LSP_SYSTEM, &Previous, &Error) != 0)
    {
        skip("The category cannot be set, error %d\n", Error);
        return;
    }
    ok_hex(Previous, 0);
    ok_dec(pSetApplicationCategory(Path, ARRAYSIZE(Path) - 1, Extra, ARRAYSIZE(Extra) - 1, LSP_REDIRECTOR, &Previous, &Error), 0);
    ok_hex(Previous, LSP_SYSTEM);
    ok_dec(pGetApplicationCategory(Path, ARRAYSIZE(Path) - 1, Extra, ARRAYSIZE(Extra) - 1, &Categories, &Error), 0);
    ok_hex(Categories, LSP_SYSTEM | LSP_REDIRECTOR);
    ok_dec(pGetApplicationCategory(Path, ARRAYSIZE(Path) - 1, NULL, 0, &Categories, &Error), SOCKET_ERROR);
    ok_dec(Error, WSASERVICE_NOT_FOUND);

    ExpandEnvironmentStringsW(Path, Expanded, ARRAYSIZE(Expanded));
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WinSock2\\Parameters\\AppId_Catalog",
                      0, KEY_ALL_ACCESS, &Key) != ERROR_SUCCESS)
    {
        return;
    }
    for (i = 0; Length = ARRAYSIZE(Name), RegEnumKeyExW(Key, i, Name, &Length, NULL, NULL, NULL, NULL) == ERROR_SUCCESS; i++)
    {
        Length = sizeof(Found);
        if (RegGetValueW(Key, Name, L"AppFullPath", RRF_RT_REG_SZ, NULL, Found, &Length) == ERROR_SUCCESS &&
            !_wcsicmp(Found, Expanded))
        {
            RegDeleteKeyW(Key, Name);
            break;
        }
    }
    RegCloseKey(Key);
}

START_TEST(ProviderCatalog)
{
    HMODULE Module = GetModuleHandleW(L"ws2_32.dll");
    WSADATA Data;

    pEnumNameSpaces = (PVOID)GetProcAddress(Module, "WSAEnumNameSpaceProvidersExW");
    pInstallNameSpaceEx = (PVOID)GetProcAddress(Module, "WSCInstallNameSpaceEx");
    pWriteNameSpaceOrder = (PVOID)GetProcAddress(Module, "WSCWriteNameSpaceOrder");
    pWriteProviderOrder = (PVOID)GetProcAddress(Module, "WSCWriteProviderOrder");
    pSetProviderInfo = (PVOID)GetProcAddress(Module, "WSCSetProviderInfo");
    pGetProviderInfo = (PVOID)GetProcAddress(Module, "WSCGetProviderInfo");
    pSetApplicationCategory = (PVOID)GetProcAddress(Module, "WSCSetApplicationCategory");
    pGetApplicationCategory = (PVOID)GetProcAddress(Module, "WSCGetApplicationCategory");
    if (!pEnumNameSpaces || !pInstallNameSpaceEx || !pWriteNameSpaceOrder || !pWriteProviderOrder ||
        !pSetProviderInfo || !pGetProviderInfo || !pSetApplicationCategory || !pGetApplicationCategory)
    {
        skip("The functions are not exported\n");
        return;
    }

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    TestNameSpaces();
    TestProtocols();
    TestApplications();
    WSACleanup();
}
