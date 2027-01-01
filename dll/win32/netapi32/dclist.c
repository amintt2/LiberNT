/*
 * PROJECT:     LiberNT NetAPI DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     List the domain controllers that DNS knows
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "netapi32.h"

#include <winsock2.h>
#include <ws2ipdef.h>
#include <windns.h>
#include <dsgetdc.h>

#define DC_NAME_LENGTH (DNS_MAX_NAME_LENGTH + 1)
#define DC_ONLY_FLAGS (DS_PDC_REQUIRED | DS_KDC_REQUIRED | DS_TIMESERV_REQUIRED | DS_GOOD_TIMESERV_PREFERRED | \
                       DS_DIRECTORY_SERVICE_REQUIRED | DS_DIRECTORY_SERVICE_PREFERRED)
#define DC_LIST_FLAGS (DS_FORCE_REDISCOVERY | DS_GC_SERVER_REQUIRED | DS_KDC_REQUIRED | DS_ONLY_LDAP_NEEDED | \
                       DS_PDC_REQUIRED)

typedef struct _DC_LIST
{
    ULONG OptionFlags;
    DWORD QueryOptions;
    ULONG Group;
    BOOL Loaded;
    BOOL Returned;
    PDNS_RECORDW Records;
    PDNS_RECORDW *Servers;
    ULONG ServerCount;
    ULONG NextServer;
    WCHAR SiteQuery[DC_NAME_LENGTH];
    WCHAR DomainQuery[DC_NAME_LENGTH];
    WCHAR GuidQuery[DC_NAME_LENGTH];
} DC_LIST, *PDC_LIST;

static BOOL
FormatName(PWSTR Buffer, PCWSTR Format, PCWSTR First, PCWSTR Second)
{
    int Length = _snwprintf(Buffer, DC_NAME_LENGTH, Format, First, Second);

    if (Length >= 0 && Length < DC_NAME_LENGTH)
        return TRUE;
    *Buffer = UNICODE_NULL;
    return FALSE;
}

static BOOL
BuildQueries(PDC_LIST List, PCWSTR Domain, PCWSTR Site, const GUID *DomainGuid, PCWSTR Forest, ULONG DcFlags)
{
    PCWSTR Service = (DcFlags & DS_KDC_REQUIRED) ? L"_kerberos" : L"_ldap";
    PCWSTR Role = (DcFlags & DS_GC_SERVER_REQUIRED) ? L"gc._msdcs." : L"dc._msdcs.";
    WCHAR Format[80], Guid[40];

    if (DcFlags & DS_PDC_REQUIRED)
    {
        if (!FormatName(List->DomainQuery, L"_ldap._tcp.pdc._msdcs.%ls", Domain, NULL))
            return FALSE;
        Site = NULL;
    }
    else
    {
        if (DcFlags & DS_ONLY_LDAP_NEEDED)
        {
            Role = L"";
            if (DcFlags & DS_GC_SERVER_REQUIRED)
                Service = L"_gc";
        }
        _snwprintf(Format, _countof(Format), L"%ls._tcp.%ls%%ls", Service, Role);
        if (!FormatName(List->DomainQuery, Format, Domain, NULL))
            return FALSE;
        _snwprintf(Format, _countof(Format), L"%ls._tcp.%%ls._sites.%ls%%ls", Service, Role);
        if (Site != NULL && !FormatName(List->SiteQuery, Format, Site, Domain))
            return FALSE;
    }

    /* Only the general record of a domain also has a name made from its identifier */
    if (DomainGuid != NULL && Forest != NULL && !(DcFlags & ~DS_FORCE_REDISCOVERY))
    {
        _snwprintf(Guid, _countof(Guid), L"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                   DomainGuid->Data1, DomainGuid->Data2, DomainGuid->Data3, DomainGuid->Data4[0], DomainGuid->Data4[1],
                   DomainGuid->Data4[2], DomainGuid->Data4[3], DomainGuid->Data4[4], DomainGuid->Data4[5],
                   DomainGuid->Data4[6], DomainGuid->Data4[7]);
        return FormatName(List->GuidQuery, L"_ldap._tcp.%ls.domains._msdcs.%ls", Guid, Forest);
    }
    return TRUE;
}

DWORD
WINAPI
DsGetDcOpenW(
    _In_ LPCWSTR DnsName,
    _In_ ULONG OptionFlags,
    _In_opt_ LPCWSTR SiteName,
    _In_opt_ GUID *DomainGuid,
    _In_opt_ LPCWSTR DnsForestName,
    _In_ ULONG DcFlags,
    _Out_ PHANDLE RetGetDcContext)
{
    PDC_LIST List;

    if (RetGetDcContext == NULL)
        return ERROR_INVALID_PARAMETER;
    *RetGetDcContext = NULL;
    if (SiteName != NULL && *SiteName == UNICODE_NULL)
        SiteName = NULL;
    if (DnsName == NULL || *DnsName == UNICODE_NULL || (SiteName == NULL && (OptionFlags & DS_ONLY_DO_SITE_NAME)))
        return ERROR_INVALID_PARAMETER;
    /* A search for LDAP servers that need not be controllers ignores what only controllers have */
    if (DcFlags & DS_ONLY_LDAP_NEEDED)
        DcFlags &= ~DC_ONLY_FLAGS;
    if ((OptionFlags & ~(DS_ONLY_DO_SITE_NAME | DS_NOTIFY_AFTER_SITE_RECORDS)) || (DcFlags & ~DC_LIST_FLAGS) ||
        ((DcFlags & DS_PDC_REQUIRED) && (DcFlags & (DS_GC_SERVER_REQUIRED | DS_KDC_REQUIRED))) ||
        ((DcFlags & DS_KDC_REQUIRED) && (DcFlags & DS_GC_SERVER_REQUIRED)))
        return ERROR_INVALID_FLAGS;

    List = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*List));
    if (List == NULL)
        return ERROR_NOT_ENOUGH_MEMORY;
    List->OptionFlags = OptionFlags;
    List->QueryOptions = (DcFlags & DS_FORCE_REDISCOVERY) ? DNS_QUERY_BYPASS_CACHE : DNS_QUERY_STANDARD;
    if (!BuildQueries(List, DnsName, SiteName, DomainGuid, DnsForestName, DcFlags))
    {
        HeapFree(GetProcessHeap(), 0, List);
        return ERROR_INVALID_DOMAINNAME;
    }
    *RetGetDcContext = List;
    return ERROR_SUCCESS;
}

static VOID
DropRecords(PDC_LIST List)
{
    HeapFree(GetProcessHeap(), 0, List->Servers);
    if (List->Records != NULL)
        DnsRecordListFree((PDNS_RECORD)List->Records, DnsFreeRecordList);
    List->Servers = NULL;
    List->Records = NULL;
    List->ServerCount = List->NextServer = 0;
    List->Loaded = FALSE;
}

/* RFC 2782: the lowest priority first, inside of it at random by weight */
static VOID
SortServers(PDNS_RECORDW *Servers, ULONG Count)
{
    ULONG Seed = GetTickCount() ^ GetCurrentThreadId();
    ULONG Index, Other, Last, Total, Pick;
    PDNS_RECORDW Swap;

    for (Index = 0; Index < Count; Index++)
    {
        for (Other = Index + 1; Other < Count; Other++)
        {
            if (Servers[Other]->Data.SRV.wPriority < Servers[Index]->Data.SRV.wPriority)
            {
                Swap = Servers[Index];
                Servers[Index] = Servers[Other];
                Servers[Other] = Swap;
            }
        }
    }
    for (Index = 0; Index < Count; Index++)
    {
        Total = 0;
        for (Last = Index; Last < Count &&
                           Servers[Last]->Data.SRV.wPriority == Servers[Index]->Data.SRV.wPriority; Last++)
            Total += Servers[Last]->Data.SRV.wWeight;
        Pick = Total != 0 ? RtlRandom(&Seed) % (Total + 1) : 0;
        for (Other = Index; Other + 1 < Last && Pick > Servers[Other]->Data.SRV.wWeight; Other++)
            Pick -= Servers[Other]->Data.SRV.wWeight;
        Swap = Servers[Other];
        Servers[Other] = Servers[Index];
        Servers[Index] = Swap;
    }
}

static BOOL
IsServerRecord(PDNS_RECORDW Record)
{
    PCWSTR Name;

    if (Record->wType != DNS_TYPE_SRV)
        return FALSE;
    /* A single point says that the domain does not have the service */
    Name = Record->Data.SRV.pNameTarget;
    return Name != NULL && *Name != UNICODE_NULL && wcscmp(Name, L".") != 0;
}

static DWORD
LoadServers(PDC_LIST List, PCWSTR Query)
{
    PDNS_RECORDW Record;
    DNS_STATUS Status;
    ULONG Count = 0;

    Status = DnsQuery_W(Query, DNS_TYPE_SRV, List->QueryOptions, NULL, (PDNS_RECORD *)&List->Records, NULL);
    if (Status != ERROR_SUCCESS)
    {
        List->Records = NULL;
        return Status;
    }
    for (Record = List->Records; Record != NULL; Record = Record->pNext)
        Count += IsServerRecord(Record);
    if (Count == 0)
    {
        DropRecords(List);
        return DNS_INFO_NO_RECORDS;
    }
    List->Servers = HeapAlloc(GetProcessHeap(), 0, Count * sizeof(*List->Servers));
    if (List->Servers == NULL)
    {
        DropRecords(List);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    for (Record = List->Records; Record != NULL; Record = Record->pNext)
    {
        if (IsServerRecord(Record))
            List->Servers[List->ServerCount++] = Record;
    }
    SortServers(List->Servers, List->ServerCount);
    List->Loaded = TRUE;
    return ERROR_SUCCESS;
}

static ULONG
CollectAddresses(PDNS_RECORDW Records, PCWSTR Host, WORD Port, PSOCKET_ADDRESS Addresses, SOCKADDR_IN6 *Space)
{
    PDNS_RECORDW Record;
    ULONG Count = 0;

    for (Record = Records; Record != NULL; Record = Record->pNext)
    {
        if ((Record->wType != DNS_TYPE_A && Record->wType != DNS_TYPE_AAAA) ||
            (Host != NULL && (Record->pName == NULL || !DnsNameCompare_W(Record->pName, Host))))
            continue;
        if (Addresses != NULL)
        {
            ZeroMemory(&Space[Count], sizeof(Space[Count]));
            Addresses[Count].lpSockaddr = (LPSOCKADDR)&Space[Count];
            if (Record->wType == DNS_TYPE_A)
            {
                SOCKADDR_IN *Address = (SOCKADDR_IN *)&Space[Count];

                Address->sin_family = AF_INET;
                Address->sin_port = RtlUshortByteSwap(Port);
                Address->sin_addr.s_addr = Record->Data.A.IpAddress;
                Addresses[Count].iSockaddrLength = sizeof(*Address);
            }
            else
            {
                Space[Count].sin6_family = AF_INET6;
                Space[Count].sin6_port = RtlUshortByteSwap(Port);
                CopyMemory(&Space[Count].sin6_addr, &Record->Data.AAAA.Ip6Address, sizeof(Space[Count].sin6_addr));
                Addresses[Count].iSockaddrLength = sizeof(Space[Count]);
            }
        }
        Count++;
    }
    return Count;
}

static DWORD
GetAddresses(PDC_LIST List, PDNS_RECORDW Server, PULONG Count, LPSOCKET_ADDRESS *Addresses)
{
    static const WORD Types[] = {DNS_TYPE_A, DNS_TYPE_AAAA};
    PDNS_RECORDW Answers[_countof(Types)] = {NULL};
    PCWSTR Host = Server->Data.SRV.pNameTarget;
    WORD Port = Server->Data.SRV.wPort;
    ULONG Index, Known, Total, Filled;
    DWORD Error = ERROR_SUCCESS;
    SOCKADDR_IN6 *Space;

    Total = Known = CollectAddresses(List->Records, Host, Port, NULL, NULL);
    for (Index = 0; Known == 0 && Index < _countof(Types); Index++)
    {
        if (DnsQuery_W(Host, Types[Index], List->QueryOptions, NULL, (PDNS_RECORD *)&Answers[Index], NULL))
            Answers[Index] = NULL;
        Total += CollectAddresses(Answers[Index], NULL, Port, NULL, NULL);
    }
    if (Total != 0)
    {
        *Addresses = LocalAlloc(LMEM_FIXED, Total * (sizeof(**Addresses) + sizeof(*Space)));
        if (*Addresses == NULL)
            Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    if (*Addresses != NULL)
    {
        Space = (SOCKADDR_IN6 *)(*Addresses + Total);
        Filled = Known != 0 ? CollectAddresses(List->Records, Host, Port, *Addresses, Space) : 0;
        for (Index = 0; Known == 0 && Index < _countof(Types); Index++)
            Filled += CollectAddresses(Answers[Index], NULL, Port, *Addresses + Filled, Space + Filled);
        *Count = Filled;
    }
    for (Index = 0; Index < _countof(Types); Index++)
    {
        if (Answers[Index] != NULL)
            DnsRecordListFree((PDNS_RECORD)Answers[Index], DnsFreeRecordList);
    }
    return Error;
}

DWORD
WINAPI
DsGetDcNextW(
    _In_ HANDLE GetDcContextHandle,
    _Out_opt_ PULONG SockAddressCount,
    _Outptr_opt_ LPSOCKET_ADDRESS *SockAddresses,
    _Outptr_opt_ LPWSTR *DnsHostName)
{
    PDC_LIST List = GetDcContextHandle;
    PDNS_RECORDW Server;
    DWORD Error;

    if (SockAddressCount != NULL)
        *SockAddressCount = 0;
    if (SockAddressCount != NULL && SockAddresses != NULL)
        *SockAddresses = NULL;
    if (DnsHostName != NULL)
        *DnsHostName = NULL;
    if (List == NULL || (SockAddressCount != NULL && SockAddresses == NULL))
        return ERROR_INVALID_PARAMETER;

    while (List->NextServer >= List->ServerCount)
    {
        if (List->Loaded)
        {
            DropRecords(List);
            List->Group++;
            if (List->Group == 1 && (List->OptionFlags & DS_NOTIFY_AFTER_SITE_RECORDS))
                return ERROR_FILEMARK_DETECTED;
        }
        if (List->Group == 0)
        {
            Error = List->SiteQuery[0] ? LoadServers(List, List->SiteQuery) : DNS_INFO_NO_RECORDS;
            if (Error == ERROR_SUCCESS)
                continue;
            if (Error == ERROR_NOT_ENOUGH_MEMORY || (List->OptionFlags & DS_ONLY_DO_SITE_NAME))
                return Error;
            List->Group++;
            if (List->SiteQuery[0] && (List->OptionFlags & DS_NOTIFY_AFTER_SITE_RECORDS))
                return ERROR_FILEMARK_DETECTED;
        }
        if (List->Group > 1 || (List->OptionFlags & DS_ONLY_DO_SITE_NAME))
            return ERROR_NO_MORE_ITEMS;
        Error = LoadServers(List, List->DomainQuery);
        if (Error != ERROR_SUCCESS && Error != ERROR_NOT_ENOUGH_MEMORY && List->GuidQuery[0])
            Error = LoadServers(List, List->GuidQuery);
        if (Error != ERROR_SUCCESS)
            return List->Returned && Error != ERROR_NOT_ENOUGH_MEMORY ? ERROR_NO_MORE_ITEMS : Error;
    }

    Server = List->Servers[List->NextServer];
    if (SockAddressCount != NULL)
    {
        Error = GetAddresses(List, Server, SockAddressCount, SockAddresses);
        if (Error != ERROR_SUCCESS)
            return Error;
    }
    if (DnsHostName != NULL)
    {
        SIZE_T Size = (wcslen(Server->Data.SRV.pNameTarget) + 1) * sizeof(WCHAR);

        if (NetApiBufferAllocate((DWORD)Size, (PVOID *)DnsHostName) == NERR_Success)
        {
            CopyMemory(*DnsHostName, Server->Data.SRV.pNameTarget, Size);
        }
        else
        {
            *DnsHostName = NULL;
            if (SockAddressCount != NULL)
            {
                LocalFree(*SockAddresses);
                *SockAddresses = NULL;
                *SockAddressCount = 0;
            }
            return ERROR_NOT_ENOUGH_MEMORY;
        }
    }
    List->NextServer++;
    List->Returned = TRUE;
    return ERROR_SUCCESS;
}

VOID
WINAPI
DsGetDcCloseW(
    _In_ HANDLE GetDcContextHandle)
{
    PDC_LIST List = GetDcContextHandle;

    if (List == NULL)
        return;
    DropRecords(List);
    HeapFree(GetProcessHeap(), 0, List);
}

DWORD
WINAPI
DsGetDcOpenA(
    _In_ LPCSTR DnsName,
    _In_ ULONG OptionFlags,
    _In_opt_ LPCSTR SiteName,
    _In_opt_ GUID *DomainGuid,
    _In_opt_ LPCSTR DnsForestName,
    _In_ ULONG DcFlags,
    _Out_ PHANDLE RetGetDcContext)
{
    PWSTR Domain = NULL, Site = NULL, Forest = NULL;
    DWORD Error = ERROR_NOT_ENOUGH_MEMORY;

    if (RetGetDcContext == NULL)
        return ERROR_INVALID_PARAMETER;
    *RetGetDcContext = NULL;
    if ((DnsName == NULL || (Domain = NetpAllocWStrFromAnsiStr((PSTR)DnsName)) != NULL) &&
        (SiteName == NULL || (Site = NetpAllocWStrFromAnsiStr((PSTR)SiteName)) != NULL) &&
        (DnsForestName == NULL || (Forest = NetpAllocWStrFromAnsiStr((PSTR)DnsForestName)) != NULL))
        Error = DsGetDcOpenW(Domain, OptionFlags, Site, DomainGuid, Forest, DcFlags, RetGetDcContext);
    if (Domain != NULL)
        NetApiBufferFree(Domain);
    if (Site != NULL)
        NetApiBufferFree(Site);
    if (Forest != NULL)
        NetApiBufferFree(Forest);
    return Error;
}

DWORD
WINAPI
DsGetDcNextA(
    _In_ HANDLE GetDcContextHandle,
    _Out_opt_ PULONG SockAddressCount,
    _Outptr_opt_ LPSOCKET_ADDRESS *SockAddresses,
    _Outptr_opt_ LPSTR *DnsHostName)
{
    PWSTR HostName = NULL;
    DWORD Error;

    if (DnsHostName != NULL)
        *DnsHostName = NULL;
    Error = DsGetDcNextW(GetDcContextHandle, SockAddressCount, SockAddresses, DnsHostName != NULL ? &HostName : NULL);
    if (Error != ERROR_SUCCESS || HostName == NULL)
        return Error;
    *DnsHostName = NetpAllocAnsiStrFromWStr(HostName);
    NetApiBufferFree(HostName);
    if (*DnsHostName != NULL)
        return ERROR_SUCCESS;
    if (SockAddressCount != NULL)
    {
        LocalFree(*SockAddresses);
        *SockAddresses = NULL;
        *SockAddressCount = 0;
    }
    return ERROR_NOT_ENOUGH_MEMORY;
}

DWORD
WINAPI
DsValidateSubnetNameW(
    _In_ LPCWSTR SubnetName)
{
    ULONG Address = 0, Number, Part, Limit;
    PCWSTR Start;

    if (SubnetName == NULL)
        return ERROR_INVALID_PARAMETER;
    for (Part = 0; Part < 5; Part++)
    {
        Limit = Part < 4 ? 255 : 32;
        Start = SubnetName;
        for (Number = 0; *SubnetName >= L'0' && *SubnetName <= L'9' && Number <= Limit; SubnetName++)
            Number = Number * 10 + *SubnetName - L'0';
        if (SubnetName == Start || Number > Limit || (*Start == L'0' && SubnetName != Start + 1) ||
            *SubnetName != (Part < 3 ? L'.' : Part == 3 ? L'/' : UNICODE_NULL))
            return ERROR_INVALID_PARAMETER;
        if (Part < 4)
        {
            Address = Address << 8 | Number;
            SubnetName++;
        }
    }
    if (Number == 0 || (Number < 32 && (Address & (MAXDWORD >> Number))))
        return ERROR_INVALID_PARAMETER;
    return NO_ERROR;
}

DWORD
WINAPI
DsValidateSubnetNameA(
    _In_ LPCSTR SubnetName)
{
    WCHAR Name[32];
    ULONG Index;

    if (SubnetName == NULL)
        return ERROR_INVALID_PARAMETER;
    for (Index = 0; Index < _countof(Name); Index++)
    {
        Name[Index] = (UCHAR)SubnetName[Index];
        if (Name[Index] == UNICODE_NULL)
            return DsValidateSubnetNameW(Name);
    }
    return ERROR_INVALID_PARAMETER;
}
