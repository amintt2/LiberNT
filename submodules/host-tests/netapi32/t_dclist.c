/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Domain controllers are listed in the documented order
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "dll/win32/netapi32/dclist.c"
#include <hostcheck.h>

typedef struct _ANSWER
{
    PCWSTR Name;
    WORD Type;
    WORD Priority;
    WORD Weight;
    PCWSTR Target;
    DWORD Address;
} ANSWER;

static const ANSWER *Zone;
static ULONG ZoneSize, Random, LiveRecords, LiveBlocks, Queries;
static DWORD LastOptions;
static WCHAR LastQuery[300];

PVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size)
{
    LiveBlocks++;
    return calloc(1, Size);
}

BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, PVOID Memory)
{
    LiveBlocks -= Memory != NULL;
    free(Memory);
    return TRUE;
}

HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
HLOCAL WINAPI LocalAlloc(UINT Flags, SIZE_T Size) { LiveBlocks++; return malloc(Size); }
HLOCAL WINAPI LocalFree(HLOCAL Memory) { LiveBlocks -= Memory != NULL; free(Memory); return NULL; }
NET_API_STATUS WINAPI NetApiBufferFree(LPVOID Memory) { LiveBlocks -= Memory != NULL; free(Memory); return 0; }
DWORD WINAPI GetTickCount(VOID) { return 1; }
DWORD WINAPI GetCurrentThreadId(VOID) { return 2; }
ULONG NTAPI RtlRandom(PULONG Seed) { return Random; }

NET_API_STATUS WINAPI NetApiBufferAllocate(DWORD Size, LPVOID *Buffer)
{
    LiveBlocks++;
    *Buffer = malloc(Size);
    return NERR_Success;
}

PWSTR NetpAllocWStrFromAnsiStr(PSTR Text)
{
    PWSTR Copy = malloc((strlen(Text) + 1) * sizeof(WCHAR));
    SIZE_T Index;

    LiveBlocks++;
    for (Index = 0; Index <= strlen(Text); Index++)
        Copy[Index] = Text[Index];
    return Copy;
}

PSTR NetpAllocAnsiStrFromWStr(PWSTR Text)
{
    PSTR Copy = malloc(wcslen(Text) + 1);
    SIZE_T Index;

    LiveBlocks++;
    for (Index = 0; Index <= wcslen(Text); Index++)
        Copy[Index] = (CHAR)Text[Index];
    return Copy;
}

BOOL WINAPI DnsNameCompare_W(LPCWSTR First, LPCWSTR Second) { return _wcsicmp(First, Second) == 0; }

VOID WINAPI DnsRecordListFree(PDNS_RECORD Records, DNS_FREE_TYPE Type)
{
    PDNS_RECORD Next;

    for (; Records != NULL; Records = Next)
    {
        Next = Records->pNext;
        LiveRecords--;
        free(Records);
    }
}

DNS_STATUS WINAPI DnsQuery_W(PCWSTR Name, WORD Type, DWORD Options, PVOID Extra, PDNS_RECORD *Records, PVOID *Reserved)
{
    PDNS_RECORDW First = NULL, *Link = &First;
    ULONG Index;

    Queries++;
    LastOptions = Options;
    wcscpy(LastQuery, Name);
    for (Index = 0; Index < ZoneSize; Index++)
    {
        PDNS_RECORDW Record;

        if (_wcsicmp(Zone[Index].Name, Name) != 0 || Zone[Index].Type != Type)
            continue;
        Record = calloc(1, sizeof(*Record));
        LiveRecords++;
        Record->pName = (PWSTR)Zone[Index].Name;
        Record->wType = Type;
        if (Type == DNS_TYPE_SRV)
        {
            Record->Data.SRV.pNameTarget = (PWSTR)Zone[Index].Target;
            Record->Data.SRV.wPriority = Zone[Index].Priority;
            Record->Data.SRV.wWeight = Zone[Index].Weight;
            Record->Data.SRV.wPort = 389;
        }
        else if (Type == DNS_TYPE_A)
        {
            Record->Data.A.IpAddress = Zone[Index].Address;
        }
        else
        {
            Record->Data.AAAA.Ip6Address.IP6Dword[3] = Zone[Index].Address << 24;
        }
        *Link = Record;
        Link = &Record->pNext;
    }
    *Records = (PDNS_RECORD)First;
    return First != NULL ? ERROR_SUCCESS : DNS_ERROR_RCODE_NAME_ERROR;
}

static void SetZone(const ANSWER *Answers, ULONG Count)
{
    Zone = Answers;
    ZoneSize = Count;
}

static DWORD NextName(HANDLE List, PWSTR Name)
{
    PWSTR Host;
    DWORD Error = DsGetDcNextW(List, NULL, NULL, &Host);

    *Name = 0;
    HOST_CHECK((Error == ERROR_SUCCESS) == (Host != NULL));
    if (Host != NULL)
        wcscpy(Name, Host);
    NetApiBufferFree(Host);
    return Error;
}

static void ExpectNames(HANDLE List, PCWSTR Names)
{
    WCHAR Name[64];

    for (; *Names; Names++)
    {
        DWORD Error = NextName(List, Name);

        if (*Names == L'!')
            HOST_CHECK(Error == ERROR_FILEMARK_DETECTED);
        else if (*Names == L'.')
            HOST_CHECK(Error == ERROR_NO_MORE_ITEMS);
        else
            HOST_CHECK(Error == ERROR_SUCCESS && Name[0] == *Names);
    }
}

static void TestOrder(void)
{
    static const ANSWER Answers[] =
    {
        {L"_ldap._tcp.dc._msdcs.corp.example", DNS_TYPE_SRV, 20, 0, L"c.corp.example"},
        {L"_ldap._tcp.dc._msdcs.corp.example", DNS_TYPE_SRV, 10, 5, L"a.corp.example"},
        {L"_ldap._tcp.dc._msdcs.corp.example", DNS_TYPE_SRV, 10, 100, L"b.corp.example"},
        {L"_ldap._tcp.Paris._sites.dc._msdcs.corp.example", DNS_TYPE_SRV, 0, 0, L"s.corp.example"},
    };
    WCHAR Site[] = L"Paris", Domain[] = L"corp.example";
    HANDLE List;

    SetZone(Answers, _countof(Answers));
    Random = 6;
    HOST_CHECK(DsGetDcOpenW(Domain, 0, NULL, NULL, NULL, 0, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"bac..");
    DsGetDcCloseW(List);
    Random = 5;
    HOST_CHECK(DsGetDcOpenW(Domain, 0, Site, NULL, NULL, DS_FORCE_REDISCOVERY, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"sabc.");
    HOST_CHECK(LastOptions == DNS_QUERY_BYPASS_CACHE);
    DsGetDcCloseW(List);
    HOST_CHECK(DsGetDcOpenW(Domain, DS_NOTIFY_AFTER_SITE_RECORDS, Site, NULL, NULL, 0, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"s!abc.");
    HOST_CHECK(LastOptions == DNS_QUERY_STANDARD);
    DsGetDcCloseW(List);
    HOST_CHECK(DsGetDcOpenW(Domain, DS_ONLY_DO_SITE_NAME, Site, NULL, NULL, 0, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"s..");
    DsGetDcCloseW(List);
    HOST_CHECK(DsGetDcOpenW(Domain, DS_NOTIFY_AFTER_SITE_RECORDS, L"Rome", NULL, NULL, 0, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"!ab");
    DsGetDcCloseW(List);
    HOST_CHECK(LiveBlocks == 0 && LiveRecords == 0);
}

/* Flags about controllers are ignored in a search for any LDAP server */
#define LDAP_ONLY(Ignored) \
    {DS_ONLY_LDAP_NEEDED | (Ignored), L"_ldap._tcp.d.example", L"_ldap._tcp.S._sites.d.example"}

static void TestNames(void)
{
    static const struct
    {
        ULONG Flags;
        PCWSTR Domain;
        PCWSTR Site;
    } Names[] =
    {
        {0, L"_ldap._tcp.dc._msdcs.d.example", L"_ldap._tcp.S._sites.dc._msdcs.d.example"},
        {DS_KDC_REQUIRED, L"_kerberos._tcp.dc._msdcs.d.example", L"_kerberos._tcp.S._sites.dc._msdcs.d.example"},
        {DS_GC_SERVER_REQUIRED, L"_ldap._tcp.gc._msdcs.d.example", L"_ldap._tcp.S._sites.gc._msdcs.d.example"},
        {DS_ONLY_LDAP_NEEDED, L"_ldap._tcp.d.example", L"_ldap._tcp.S._sites.d.example"},
        {DS_ONLY_LDAP_NEEDED | DS_GC_SERVER_REQUIRED, L"_gc._tcp.d.example", L"_gc._tcp.S._sites.d.example"},
        {DS_PDC_REQUIRED, L"_ldap._tcp.pdc._msdcs.d.example", NULL},
        LDAP_ONLY(DS_PDC_REQUIRED),
        LDAP_ONLY(DS_KDC_REQUIRED),
        LDAP_ONLY(DS_TIMESERV_REQUIRED),
        LDAP_ONLY(DS_GOOD_TIMESERV_PREFERRED),
        LDAP_ONLY(DS_DIRECTORY_SERVICE_REQUIRED),
        LDAP_ONLY(DS_DIRECTORY_SERVICE_PREFERRED),
        LDAP_ONLY(DS_PDC_REQUIRED | DS_KDC_REQUIRED),
        {DS_ONLY_LDAP_NEEDED | DS_GC_SERVER_REQUIRED | DS_PDC_REQUIRED | DS_KDC_REQUIRED, L"_gc._tcp.d.example",
         L"_gc._tcp.S._sites.d.example"},
    };
    static const ANSWER Renamed[] =
    {
        {L"_ldap._tcp.01234567-89ab-cdef-0102-030405060708.domains._msdcs.f.example",
         DNS_TYPE_SRV, 0, 0, L"g.f.example"},
        {L"_ldap._tcp.dc._msdcs.none.example", DNS_TYPE_SRV, 0, 0, L"."},
    };
    static const ULONG BadFlags[] =
    {
        DS_PDC_REQUIRED | DS_GC_SERVER_REQUIRED, DS_PDC_REQUIRED | DS_KDC_REQUIRED,
        DS_KDC_REQUIRED | DS_GC_SERVER_REQUIRED, DS_RETURN_FLAT_NAME, DS_ONLY_LDAP_NEEDED | DS_RETURN_FLAT_NAME
    };
    GUID Guid = {0x01234567, 0x89ab, 0xcdef, {1, 2, 3, 4, 5, 6, 7, 8}};
    WCHAR Long[300], Name[64];
    HANDLE List;
    ULONG Index;

    SetZone(NULL, 0);
    for (Index = 0; Index < _countof(Names); Index++)
    {
        HOST_CHECK(DsGetDcOpenW(L"d.example", 0, NULL, NULL, NULL, Names[Index].Flags, &List) == ERROR_SUCCESS);
        HOST_CHECK(NextName(List, Name) == DNS_ERROR_RCODE_NAME_ERROR && wcscmp(LastQuery, Names[Index].Domain) == 0);
        DsGetDcCloseW(List);
        if (Names[Index].Site == NULL)
            continue;
        HOST_CHECK(DsGetDcOpenW(L"d.example", DS_ONLY_DO_SITE_NAME, L"S", NULL, NULL, Names[Index].Flags, &List) == 0);
        HOST_CHECK(NextName(List, Name) == DNS_ERROR_RCODE_NAME_ERROR && wcscmp(LastQuery, Names[Index].Site) == 0);
        DsGetDcCloseW(List);
    }

    SetZone(Renamed, _countof(Renamed));
    HOST_CHECK(DsGetDcOpenW(L"old.example", 0, NULL, &Guid, L"f.example", 0, &List) == ERROR_SUCCESS);
    ExpectNames(List, L"g.");
    DsGetDcCloseW(List);
    HOST_CHECK(DsGetDcOpenW(L"none.example", 0, NULL, NULL, NULL, 0, &List) == ERROR_SUCCESS);
    HOST_CHECK(NextName(List, Name) == DNS_INFO_NO_RECORDS);
    DsGetDcCloseW(List);

    for (Index = 0; Index < _countof(BadFlags); Index++)
        HOST_CHECK(DsGetDcOpenW(L"d", 0, NULL, NULL, NULL, BadFlags[Index], &List) == ERROR_INVALID_FLAGS && !List);
    HOST_CHECK(DsGetDcOpenW(L"d", 4, NULL, NULL, NULL, 0, &List) == ERROR_INVALID_FLAGS);
    HOST_CHECK(DsGetDcOpenW(NULL, 0, NULL, NULL, NULL, 0, &List) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(DsGetDcOpenW(L"d", DS_ONLY_DO_SITE_NAME, L"", NULL, NULL, 0, &List) == ERROR_INVALID_PARAMETER);
    for (Index = 0; Index < 299; Index++)
        Long[Index] = L'x';
    Long[Index] = 0;
    HOST_CHECK(DsGetDcOpenW(Long, 0, NULL, NULL, NULL, 0, &List) == ERROR_INVALID_DOMAINNAME && !List);
    HOST_CHECK(DsGetDcOpenW(L"d", 0, Long, NULL, NULL, 0, &List) == ERROR_INVALID_DOMAINNAME && !List);
    HOST_CHECK(DsGetDcNextW(NULL, NULL, NULL, NULL) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(LiveBlocks == 0 && LiveRecords == 0);
}

static void TestAddresses(void)
{
    static const ANSWER Answers[] =
    {
        {L"_ldap._tcp.dc._msdcs.d.example", DNS_TYPE_SRV, 1, 0, L"a.d.example"},
        {L"_ldap._tcp.dc._msdcs.d.example", DNS_TYPE_SRV, 2, 0, L"b.d.example"},
        {L"a.d.example", DNS_TYPE_A, 0, 0, NULL, 0x0100000a},
        {L"a.d.example", DNS_TYPE_A, 0, 0, NULL, 0x0200000a},
        {L"a.d.example", DNS_TYPE_AAAA, 0, 0, NULL, 9},
    };
    LPSOCKET_ADDRESS Addresses;
    HANDLE List;
    ULONG Count;
    PSTR Host;

    SetZone(Answers, _countof(Answers));
    HOST_CHECK(DsGetDcOpenA("d.example", 0, NULL, NULL, NULL, 0, &List) == ERROR_SUCCESS);
    HOST_CHECK(DsGetDcNextA(List, &Count, &Addresses, &Host) == ERROR_SUCCESS && Count == 3);
    HOST_CHECK(strcmp(Host, "a.d.example") == 0);
    if (Count == 3)
    {
        SOCKADDR_IN *Second = (SOCKADDR_IN *)Addresses[1].lpSockaddr;
        SOCKADDR_IN6 *Third = (SOCKADDR_IN6 *)Addresses[2].lpSockaddr;

        HOST_CHECK(Addresses[1].iSockaddrLength == sizeof(*Second) && Second->sin_family == AF_INET);
        HOST_CHECK(Second->sin_addr.s_addr == 0x0200000a && Second->sin_port == 0x8501);
        HOST_CHECK(Addresses[2].iSockaddrLength == sizeof(*Third) && Third->sin6_family == AF_INET6);
        HOST_CHECK(Third->sin6_addr.u.Byte[15] == 9 && Third->sin6_port == 0x8501);
    }
    LocalFree(Addresses);
    NetApiBufferFree(Host);
    HOST_CHECK(DsGetDcNextA(List, &Count, &Addresses, &Host) == ERROR_SUCCESS && Count == 0 && Addresses == NULL);
    NetApiBufferFree(Host);
    HOST_CHECK(DsGetDcNextA(List, &Count, &Addresses, &Host) == ERROR_NO_MORE_ITEMS && Host == NULL && Count == 0);
    DsGetDcCloseW(List);
    HOST_CHECK(LiveBlocks == 0 && LiveRecords == 0);
}

static void TestSubnets(void)
{
    static PCSTR const Good[] = {"10.0.0.0/8", "192.168.1.0/24", "192.168.1.128/25", "1.2.3.4/32",
                                 "128.0.0.0/1", "0.0.0.0/8"};
    static PCSTR const Bad[] =
    {
        "", "10.0.0.0", "10.0.0.0/", "10.0.0/8", "10.0.0.0.0/8", "10.0.0.1/8", "10.0.0.0/33", "10.0.0.0/0",
        "256.0.0.0/8", "10.0.0.0/8 ", " 10.0.0.0/8", "10.0.0.0/08", "010.0.0.0/8", "10..0.0/8", "10.0.0.0/-8",
        "10.0.0.0/8/8", "192.168.1.64/25", "4294967306.0.0.0/8", "10.0.0.0/4294967304", "a.b.c.d/8",
        "10.0.0.0/800000000000000000000000000"
    };
    ULONG Index;

    for (Index = 0; Index < _countof(Good); Index++)
        HOST_CHECK(DsValidateSubnetNameA(Good[Index]) == NO_ERROR);
    for (Index = 0; Index < _countof(Bad); Index++)
        HOST_CHECK(DsValidateSubnetNameA(Bad[Index]) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(DsValidateSubnetNameA(NULL) == ERROR_INVALID_PARAMETER);
}

int main(void)
{
    TestOrder();
    TestNames();
    TestAddresses();
    TestSubnets();
    return HOST_CHECK_DONE();
}
