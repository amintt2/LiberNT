/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the functions that change the Winsock protocol and name space catalogs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ws2_32.h"

#include <winreg.h>
#include <ws2spi.h>
#include <rpc.h>
#include <disposable.h>

/* New for every run, so that no entry of someone else is changed */
static GUID TestNameSpace, TestProtocol;

static INT (WSAAPI *pEnumNameSpaces)(LPDWORD, LPWSANAMESPACE_INFOEXW);
static INT (WSPAPI *pInstallNameSpaceEx)(LPWSTR, LPWSTR, DWORD, DWORD, LPGUID, LPBLOB);
static INT (WSPAPI *pWriteNameSpaceOrder)(LPGUID, DWORD);
static INT (WSPAPI *pWriteProviderOrder)(LPDWORD, DWORD);
static INT (WSPAPI *pSetProviderInfo)(LPGUID, WSC_PROVIDER_INFO_TYPE, PBYTE, size_t, DWORD, LPINT);
static INT (WSPAPI *pGetProviderInfo)(LPGUID, WSC_PROVIDER_INFO_TYPE, PBYTE, size_t *, DWORD, LPINT);
static INT (WSPAPI *pSetApplicationCategory)(LPCWSTR, DWORD, LPCWSTR, DWORD, DWORD, DWORD *, LPINT);
static INT (WSPAPI *pGetApplicationCategory)(LPCWSTR, DWORD, LPCWSTR, DWORD, DWORD *, LPINT);

static
BOOL
CreateIdentifier(GUID *Guid)
{
    RPC_STATUS Status = UuidCreate(Guid);

    return Status == RPC_S_OK || Status == RPC_S_UUID_LOCAL_ONLY;
}

static
LPWSANAMESPACE_INFOEXW
GetNameSpaces(INT *Count)
{
    LPWSANAMESPACE_INFOEXW Info;
    DWORD Length = 0;

    ok_dec(pEnumNameSpaces(&Length, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEFAULT);
    *Count = 0;
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    if (Info)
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
    *Count = 0;
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    if (Info)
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
        HeapFree(GetProcessHeap(), 0, Before);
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
        HeapFree(GetProcessHeap(), 0, Before);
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
    if (Count != CountBefore + 1)
    {
        ok_dec(WSCDeinstallProvider(&TestProtocol, &Error), 0);
        HeapFree(GetProcessHeap(), 0, Info);
        HeapFree(GetProcessHeap(), 0, Before);
        return;
    }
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
    if (Count > 0)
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
    static const WCHAR Extra[] = L"-k test";
    WCHAR Path[128], Expanded[MAX_PATH], Name[64], Found[MAX_PATH];
    DWORD Categories = 0, Previous = 0xdeadbeef, Length, PathLength, i;
    BOOL Removed = FALSE;
    GUID Guid;
    INT Error = 0;
    HKEY Key;

    /* No program has this name, so the entry of this path belongs to the test */
    if (!CreateIdentifier(&Guid))
        return;
    swprintf(Path, ARRAYSIZE(Path), L"%%SystemRoot%%\\libernt_provider_test_%08lx%04x%04x.exe", Guid.Data1, Guid.Data2, Guid.Data3);
    PathLength = (DWORD)wcslen(Path);
    Error = 0;
    if (pGetApplicationCategory(Path, PathLength, Extra, ARRAYSIZE(Extra) - 1, &Categories, &Error) != SOCKET_ERROR ||
        Error != WSASERVICE_NOT_FOUND)
    {
        ok(FALSE, "An unknown program has a category or cannot be looked up, error %d\n", Error);
        return;
    }
    if (pSetApplicationCategory(Path, PathLength, Extra, ARRAYSIZE(Extra) - 1, LSP_SYSTEM, &Previous, &Error) != 0)
    {
        skip("The category cannot be set, error %d\n", Error);
        return;
    }
    ok_hex(Previous, 0);
    ok_dec(pSetApplicationCategory(Path, PathLength, Extra, ARRAYSIZE(Extra) - 1, LSP_REDIRECTOR, &Previous, &Error), 0);
    ok_hex(Previous, LSP_SYSTEM);
    ok_dec(pGetApplicationCategory(Path, PathLength, Extra, ARRAYSIZE(Extra) - 1, &Categories, &Error), 0);
    ok_hex(Categories, LSP_SYSTEM | LSP_REDIRECTOR);
    ok_dec(pGetApplicationCategory(Path, PathLength, NULL, 0, &Categories, &Error), SOCKET_ERROR);
    ok_dec(Error, WSASERVICE_NOT_FOUND);

    ExpandEnvironmentStringsW(Path, Expanded, ARRAYSIZE(Expanded));
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WinSock2\\Parameters\\AppId_Catalog",
                      0, KEY_ALL_ACCESS, &Key) != ERROR_SUCCESS)
    {
        ok(FALSE, "The entry %ls of the test cannot be removed\n", Path);
        return;
    }
    for (i = 0; Length = ARRAYSIZE(Name), RegEnumKeyExW(Key, i, Name, &Length, NULL, NULL, NULL, NULL) == ERROR_SUCCESS; i++)
    {
        Length = sizeof(Found);
        if (RegGetValueW(Key, Name, L"AppFullPath", RRF_RT_REG_SZ, NULL, Found, &Length) == ERROR_SUCCESS &&
            !_wcsicmp(Found, Expanded))
        {
            Removed = RegDeleteKeyW(Key, Name) == ERROR_SUCCESS;
            break;
        }
    }
    ok(Removed, "The entry %ls of the test was not removed\n", Path);
    RegCloseKey(Key);
}

#ifdef _WIN64
typedef INT (WSPAPI *PENUM_PROTOCOLS)(LPINT, LPWSAPROTOCOL_INFOW, LPDWORD, LPINT);
typedef INT (WSAAPI *PENUM_NAME_SPACES)(LPDWORD, LPWSANAMESPACE_INFOW);

#define CATALOG_UNREADABLE (-1)

/* Returns the catalog identifier, 0 when the provider is missing or CATALOG_UNREADABLE */
static
LONG
FindProtocol(PENUM_PROTOCOLS Enum, LPGUID Provider)
{
    LPWSAPROTOCOL_INFOW Info;
    DWORD Length = 0;
    LONG Id = CATALOG_UNREADABLE;
    INT Count, Error = 0, i;

    ok_dec(Enum(NULL, NULL, &Length, &Error), SOCKET_ERROR);
    ok_dec(Error, WSAENOBUFS);
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    if (!Info)
        return CATALOG_UNREADABLE;
    Count = Enum(NULL, Info, &Length, &Error);
    ok(Count > 0, "Count %d, error %d\n", Count, Error);
    if (Count > 0)
        Id = 0;
    for (i = 0; i < Count; i++)
    {
        if (IsEqualGUID(&Info[i].ProviderId, Provider))
            Id = Info[i].dwCatalogEntryId;
    }
    HeapFree(GetProcessHeap(), 0, Info);
    return Id;
}

/* Returns 0 when the provider is missing, 1 when it is disabled, 2 when it is enabled or CATALOG_UNREADABLE */
static
INT
FindNameSpace(PENUM_NAME_SPACES Enum, LPGUID Provider)
{
    LPWSANAMESPACE_INFOW Info;
    DWORD Length = 0;
    INT Count, Found = CATALOG_UNREADABLE, i;

    ok_dec(Enum(&Length, NULL), SOCKET_ERROR);
    ok_dec(WSAGetLastError(), WSAEFAULT);
    Info = HeapAlloc(GetProcessHeap(), 0, Length);
    if (!Info)
        return CATALOG_UNREADABLE;
    Count = Enum(&Length, Info);
    ok(Count > 0, "Count %d, error %d\n", Count, WSAGetLastError());
    if (Count > 0)
        Found = 0;
    for (i = 0; i < Count; i++)
    {
        if (IsEqualGUID(&Info[i].NSProviderId, Provider))
        {
            ok_wstr(Info[i].lpszIdentifier, L"LiberNT 32");
            Found = Info[i].fActive ? 2 : 1;
        }
    }
    HeapFree(GetProcessHeap(), 0, Info);
    return Found;
}

static
VOID
TestBothCatalogs(HMODULE Module)
{
    static WCHAR Dll[] = L"%SystemRoot%\\system32\\none.dll", Changed[] = L"%SystemRoot%\\system32\\changed.dll";
    static WCHAR Name[] = L"LiberNT 32";
    PENUM_PROTOCOLS EnumProtocols32 = (PVOID)GetProcAddress(Module, "WSCEnumProtocols32");
    PENUM_NAME_SPACES EnumNameSpaces32 = (PVOID)GetProcAddress(Module, "WSCEnumNameSpaceProviders32");
    INT (WSPAPI *Deinstall32)(LPGUID, LPINT) = (PVOID)GetProcAddress(Module, "WSCDeinstallProvider32");
    INT (WSPAPI *Update32)(LPGUID, const WCHAR *, const LPWSAPROTOCOL_INFOW, DWORD, LPINT) = (PVOID)GetProcAddress(Module, "WSCUpdateProvider32");
    INT (WSPAPI *GetPath32)(LPGUID, WCHAR *, LPINT, LPINT) = (PVOID)GetProcAddress(Module, "WSCGetProviderPath32");
    INT (WSPAPI *InstallBoth)(LPGUID, const WCHAR *, const LPWSAPROTOCOL_INFOW, DWORD, LPINT) = (PVOID)GetProcAddress(Module, "WSCInstallProvider64_32");
    INT (WSPAPI *InstallNameSpace32)(LPWSTR, LPWSTR, DWORD, DWORD, LPGUID) = (PVOID)GetProcAddress(Module, "WSCInstallNameSpace32");
    INT (WSPAPI *UnInstallNameSpace32)(LPGUID) = (PVOID)GetProcAddress(Module, "WSCUnInstallNameSpace32");
    INT (WSPAPI *EnableNameSpace32)(LPGUID, BOOL) = (PVOID)GetProcAddress(Module, "WSCEnableNSProvider32");
    WSAPROTOCOL_INFOW Entry;
    GUID Native, Both, Other;
    WCHAR Path[MAX_PATH];
    INT Error = 0, Length, Result;
    BOOL In32;
    LONG Id;

    ok(EnumProtocols32 && EnumNameSpaces32 && Deinstall32 && Update32 && GetPath32 && InstallBoth && InstallNameSpace32 &&
       UnInstallNameSpace32 && EnableNameSpace32, "A function for the 32-bit catalog is not exported\n");
    if (!EnumProtocols32 || !EnumNameSpaces32 || !Deinstall32 || !Update32 || !GetPath32 || !InstallBoth ||
        !InstallNameSpace32 || !UnInstallNameSpace32 || !EnableNameSpace32)
    {
        return;
    }
    if (!CreateIdentifier(&Native) || !CreateIdentifier(&Both) || !CreateIdentifier(&Other) ||
        FindProtocol(WSCEnumProtocols, &Native) || FindProtocol(EnumProtocols32, &Native) ||
        FindProtocol(WSCEnumProtocols, &Both) || FindProtocol(EnumProtocols32, &Both) ||
        FindNameSpace(WSAEnumNameSpaceProvidersW, &Other) || FindNameSpace(EnumNameSpaces32, &Other))
    {
        skip("The providers of the test are not known to be missing\n");
        return;
    }

    ZeroMemory(&Entry, sizeof(Entry));
    Entry.ProtocolChain.ChainLen = LAYERED_PROTOCOL;
    Entry.dwProviderFlags = PFL_HIDDEN;
    Entry.iAddressFamily = 0x7FF0;
    wcscpy(Entry.szProtocol, L"LiberNT test");

    Result = WSCInstallProvider(&Native, Dll, &Entry, 1, &Error);
    ok(Result == 0, "The 64-bit protocol was not installed, error %d\n", Error);
    if (Result == 0)
    {
        ok(FindProtocol(WSCEnumProtocols, &Native) > 0, "Not in the 64-bit catalog\n");
        ok_dec(FindProtocol(EnumProtocols32, &Native), 0);
        ok_dec(Deinstall32(&Native, &Error), SOCKET_ERROR);
        ok_dec(Error, WSAEINVAL);
        ok_dec(WSCDeinstallProvider(&Native, &Error), 0);
    }

    Result = InstallBoth(&Both, Dll, &Entry, 1, &Error);
    ok(Result == 0, "The protocol was not installed in both catalogs, error %d\n", Error);
    if (Result == 0)
    {
        Id = FindProtocol(WSCEnumProtocols, &Both);
        ok(Id > 0, "Not in the 64-bit catalog\n");
        ok_dec(FindProtocol(EnumProtocols32, &Both), Id);
        In32 = TRUE;

        /* A change of the 32-bit entry does not reach the other one */
        if (Id > 0)
        {
            Entry.dwCatalogEntryId = Id;
            ok_dec(Update32(&Both, Changed, &Entry, 1, &Error), 0);
            Length = ARRAYSIZE(Path);
            Path[0] = UNICODE_NULL;
            ok_dec(GetPath32(&Both, Path, &Length, &Error), 0);
            ok_wstr(Path, Changed);
            Length = ARRAYSIZE(Path);
            Path[0] = UNICODE_NULL;
            ok_dec(WSCGetProviderPath(&Both, Path, &Length, &Error), 0);
            ok_wstr(Path, Dll);
            In32 = Deinstall32(&Both, &Error) != 0;
            ok(!In32, "The 32-bit entry was not removed, error %d\n", Error);
            ok_dec(FindProtocol(EnumProtocols32, &Both), 0);
            ok_dec(FindProtocol(WSCEnumProtocols, &Both), Id);
        }
        if (In32)
            Deinstall32(&Both, &Error);
        ok_dec(WSCDeinstallProvider(&Both, &Error), 0);
    }
    else
    {
        /* One of the two entries can be left */
        Deinstall32(&Both, &Error);
        WSCDeinstallProvider(&Both, &Error);
    }

    Result = InstallNameSpace32(Name, Dll, NS_EMAIL, 7, &Other);
    ok(Result == 0, "The 32-bit name space was not installed, error %d\n", WSAGetLastError());
    if (Result == 0)
    {
        ok_dec(FindNameSpace(EnumNameSpaces32, &Other), 2);
        ok_dec(FindNameSpace(WSAEnumNameSpaceProvidersW, &Other), 0);
        ok_dec(WSCEnableNSProvider(&Other, FALSE), SOCKET_ERROR);
        ok_dec(EnableNameSpace32(&Other, FALSE), 0);
        ok_dec(FindNameSpace(EnumNameSpaces32, &Other), 1);
        ok_dec(WSCUnInstallNameSpace(&Other), SOCKET_ERROR);
        ok_dec(UnInstallNameSpace32(&Other), 0);
        ok_dec(FindNameSpace(EnumNameSpaces32, &Other), 0);
    }
}
#endif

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

    /* The catalogs are those of the machine, and every new process that opens a socket reads them */
    if (!IsDisposableMachine())
        return;
    if (!CreateIdentifier(&TestNameSpace) || !CreateIdentifier(&TestProtocol))
    {
        skip("No identifiers for the providers\n");
        return;
    }
    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");
    TestNameSpaces();
    TestProtocols();
    TestApplications();
#ifdef _WIN64
    TestBothCatalogs(Module);
#endif
    WSACleanup();
}
