/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Asynchronous and raw queries, their cancellation and the servers of an application
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#define NDEBUG
#include <debug.h>

#include "resolver_net.h"
#include "resolver_override.h"

typedef struct _ASYNC_QUERY
{
    LIST_ENTRY Link;
    ULONG64 Id;
    LONG References;
    volatile LONG Cancelled;
    BOOL Pending;
    PWSTR Name;
    WORD Type;
    ULONG64 Options;
    BOOL Overridden;
    RESOLVER_OVERRIDE Override;
    PDNS_QUERY_COMPLETION_ROUTINE Callback;
    PDNS_QUERY_RESULT Results;
    DNS_QUERY_RAW_COMPLETION_ROUTINE RawCallback;
    RESOLVER_RAW Raw;
    PVOID Context;
} ASYNC_QUERY, *PASYNC_QUERY;

extern IMAGE_DOS_HEADER __ImageBase;

static RTL_SRWLOCK AsyncLock = RTL_SRWLOCK_INIT;
static LIST_ENTRY AsyncQueries = {&AsyncQueries, &AsyncQueries};
static ULONG64 AsyncNextId;

static RTL_SRWLOCK SettingsLock = RTL_SRWLOCK_INIT;
static DNS_CUSTOM_SERVER *SettingsServers;
static DWORD SettingsServerCount;
static ULONG64 SettingsFlags;

static
VOID
AsyncRelease(PASYNC_QUERY Query)
{
    if (InterlockedDecrement(&Query->References))
        return;
    RtlFreeHeap(RtlGetProcessHeap(), 0, Query->Name);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Query->Raw.Query);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Query->Raw.Response);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Query);
}

static
BOOL
AsyncClaim(PASYNC_QUERY Query)
{
    BOOL Claimed;

    RtlAcquireSRWLockExclusive(&AsyncLock);
    Claimed = Query->Pending;
    if (Claimed)
    {
        RemoveEntryList(&Query->Link);
        Query->Pending = FALSE;
    }
    RtlReleaseSRWLockExclusive(&AsyncLock);
    return Claimed;
}

static
BOOL
AsyncSubmit(PTP_SIMPLE_CALLBACK Routine, PASYNC_QUERY Query)
{
    TP_CALLBACK_ENVIRON Environment;

    RtlZeroMemory(&Environment, sizeof(Environment));
    Environment.Version = 1;
    Environment.RaceDll = &__ImageBase;
    Environment.u.s.LongFunction = TRUE;
    return TrySubmitThreadpoolCallback(Routine, Query, &Environment);
}

static
PDNS_RECORD
AsyncDropFlatRecords(PDNS_RECORD Records)
{
    PDNS_RECORD *Link = &Records, Record;

    while ((Record = *Link) != NULL)
    {
        if (!ResolverIsFlatType(Record->wType))
        {
            Link = (PDNS_RECORD *)&Record->pNext;
            continue;
        }
        *Link = (PDNS_RECORD)Record->pNext;
        Record->pNext = NULL;
        DnsIntFreeRecordList(Record);
    }
    return Records;
}

static
DNS_STATUS
AsyncResolve(PCWSTR Name, WORD Type, ULONG64 Options, const RESOLVER_OVERRIDE *Override, PDNS_RECORD *Records)
{
    DNS_STATUS Status;

    *Records = NULL;
    if (Override)
        Status = DnsIntResolveWith(Name, Type, (DWORD)Options, Override, (PDNS_RECORDW *)Records);
    else
        Status = DnsQuery_W(Name, Type, (DWORD)Options, NULL, Records, NULL);
    if (Status == ERROR_SUCCESS && (Options & DNS_QUERY_PARSE_ALL_RECORDS))
    {
        *Records = AsyncDropFlatRecords(*Records);
        if (!*Records)
            Status = DNS_INFO_NO_RECORDS;
    }
    return Status;
}

static
VOID
AsyncDeliver(PASYNC_QUERY Query, DNS_STATUS Status, PDNS_RECORD Records)
{
    Query->Results->QueryStatus = Status;
    Query->Results->QueryOptions = Query->Options;
    Query->Results->pQueryRecords = Records;
    Query->Callback(Query->Context, Query->Results);
}

static
VOID
CALLBACK
AsyncWorker(PTP_CALLBACK_INSTANCE Instance, PVOID Context)
{
    PASYNC_QUERY Query = Context;
    PDNS_RECORD Records;
    DNS_STATUS Status;

    UNREFERENCED_PARAMETER(Instance);

    Status = AsyncResolve(Query->Name, Query->Type, Query->Options, Query->Overridden ? &Query->Override : NULL, &Records);
    if (AsyncClaim(Query))
    {
        AsyncDeliver(Query, Status, Records);
        AsyncRelease(Query);
    }
    else
    {
        DnsIntFreeRecordList(Records);
    }
    AsyncRelease(Query);
}

static
VOID
AsyncDeliverRaw(PASYNC_QUERY Query, DNS_STATUS Status)
{
    DNS_QUERY_RAW_RESULT *Result = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Result));
    PDNS_MESSAGE_BUFFER Message;

    if (Result)
    {
        Result->version = DNS_QUERY_RAW_RESULTS_VERSION1;
        Result->queryStatus = Status;
        Result->queryOptions = Query->Options;
        Result->queryRawOptions = Query->Raw.Options;
        Result->protocol = DNS_PROTOCOL_UNSPECIFIED;
        if (Status != ERROR_CANCELLED && Query->Raw.Response)
        {
            Result->queryRawResponse = Query->Raw.Response;
            Result->queryRawResponseSize = Query->Raw.ResponseLength;
            Query->Raw.Response = NULL;
            Result->protocol = Query->Raw.Tcp ? DNS_PROTOCOL_TCP : DNS_PROTOCOL_UDP;
            RtlCopyMemory(Result->maxSa, &Query->Raw.Server, sizeof(Query->Raw.Server));
            Message = RtlAllocateHeap(RtlGetProcessHeap(), 0, Result->queryRawResponseSize);
            if (Message)
            {
                RtlCopyMemory(Message, Result->queryRawResponse, Result->queryRawResponseSize);
                DNS_BYTE_FLIP_HEADER_COUNTS(&Message->MessageHead);
                DnsExtractRecordsFromMessage_W(Message, (WORD)Result->queryRawResponseSize, &Result->queryRecords);
                RtlFreeHeap(RtlGetProcessHeap(), 0, Message);
            }
        }
    }
    Query->RawCallback(Query->Context, Result);
}

static
VOID
CALLBACK
AsyncRawWorker(PTP_CALLBACK_INSTANCE Instance, PVOID Context)
{
    PASYNC_QUERY Query = Context;
    PDNS_RECORDW Records = NULL;
    DNS_STATUS Status;

    UNREFERENCED_PARAMETER(Instance);

    Status = DnsIntResolveWith(Query->Name, Query->Type, (DWORD)Query->Options, &Query->Override, &Records);
    DnsIntFreeRecordList((PDNS_RECORD)Records);
    if (AsyncClaim(Query))
    {
        AsyncDeliverRaw(Query, Status);
        AsyncRelease(Query);
    }
    AsyncRelease(Query);
}

static
VOID
CALLBACK
AsyncCancelWorker(PTP_CALLBACK_INSTANCE Instance, PVOID Context)
{
    PASYNC_QUERY Query = Context;

    UNREFERENCED_PARAMETER(Instance);

    if (Query->RawCallback)
        AsyncDeliverRaw(Query, ERROR_CANCELLED);
    else
        AsyncDeliver(Query, ERROR_CANCELLED, NULL);
    AsyncRelease(Query);
}

static
DNS_STATUS
AsyncStart(PASYNC_QUERY Query, PTP_SIMPLE_CALLBACK Worker, PVOID CancelHandle)
{
    Query->References = 2;
    Query->Pending = TRUE;
    Query->Override.Cancelled = &Query->Cancelled;
    RtlAcquireSRWLockExclusive(&AsyncLock);
    Query->Id = ++AsyncNextId;
    InsertTailList(&AsyncQueries, &Query->Link);
    RtlReleaseSRWLockExclusive(&AsyncLock);
    if (CancelHandle)
    {
        RtlZeroMemory(CancelHandle, sizeof(DNS_QUERY_CANCEL));
        RtlCopyMemory(CancelHandle, &Query->Id, sizeof(Query->Id));
    }
    if (AsyncSubmit(Worker, Query))
        return DNS_REQUEST_PENDING;

    if (AsyncClaim(Query))
        AsyncRelease(Query);
    AsyncRelease(Query);
    return ERROR_OUTOFMEMORY;
}

static
DNS_STATUS
AsyncCancel(const VOID *CancelHandle, BOOL Raw)
{
    PLIST_ENTRY Entry;
    PASYNC_QUERY Query = NULL;
    ULONG64 Id;

    if (!CancelHandle)
        return ERROR_INVALID_PARAMETER;
    RtlCopyMemory(&Id, CancelHandle, sizeof(Id));

    RtlAcquireSRWLockExclusive(&AsyncLock);
    for (Entry = AsyncQueries.Flink; Entry != &AsyncQueries; Entry = Entry->Flink)
    {
        PASYNC_QUERY Candidate = CONTAINING_RECORD(Entry, ASYNC_QUERY, Link);

        if (Candidate->Id == Id && (Candidate->RawCallback != NULL) == Raw)
        {
            Query = Candidate;
            RemoveEntryList(&Query->Link);
            Query->Pending = FALSE;
            InterlockedExchange(&Query->Cancelled, TRUE);
            break;
        }
    }
    RtlReleaseSRWLockExclusive(&AsyncLock);

    if (!Query)
        return ERROR_INVALID_PARAMETER;
    if (!AsyncSubmit(AsyncCancelWorker, Query))
        AsyncCancelWorker(NULL, Query);
    return ERROR_SUCCESS;
}

static
BOOL
OverrideAddServer(PRESOLVER_OVERRIDE Override, const VOID *Address)
{
    PSOCKADDR_INET Slot = &Override->Servers[Override->ServerCount];

    if (Override->ServerCount >= ARRAYSIZE(Override->Servers))
        return FALSE;
    RtlCopyMemory(Slot, Address, sizeof(*Slot));
    if (Slot->si_family == AF_INET)
    {
        if (!Slot->Ipv4.sin_port)
            Slot->Ipv4.sin_port = htons(53);
    }
    else if (Slot->si_family == AF_INET6)
    {
        if (!Slot->Ipv6.sin6_port)
            Slot->Ipv6.sin6_port = htons(53);
    }
    else
    {
        return FALSE;
    }
    Override->ServerCount++;
    return TRUE;
}

static
DNS_STATUS
OverrideAddCustomServers(PRESOLVER_OVERRIDE Override, DWORD Count, const DNS_CUSTOM_SERVER *Servers)
{
    DWORD i;

    if (Count && !Servers)
        return ERROR_INVALID_PARAMETER;
    for (i = 0; i < Count; i++)
    {
        /* TODO: DNS over HTTPS and DNS over TLS are missing; such a server is only asked over UDP when the caller allows it */
        if (Servers[i].dwServerType != DNS_CUSTOM_SERVER_TYPE_UDP && !(Servers[i].ullFlags & DNS_CUSTOM_SERVER_UDP_FALLBACK))
            continue;
        if (!OverrideAddServer(Override, Servers[i].MaxSa))
            return ERROR_INVALID_PARAMETER;
    }
    return Count && !Override->ServerCount ? ERROR_NOT_SUPPORTED : ERROR_SUCCESS;
}

static
DNS_STATUS
OverrideFromRequest(const DNS_QUERY_REQUEST3 *Request, PRESOLVER_OVERRIDE Override, PBOOL Overridden)
{
    DNS_STATUS Status = ERROR_SUCCESS;
    DWORD i;

    RtlZeroMemory(Override, sizeof(*Override));
    Override->InterfaceIndex = Request->InterfaceIndex;
    if (Request->Version == DNS_QUERY_REQUEST_VERSION3 && Request->cCustomServers)
    {
        if (Request->pDnsServerList)
            return ERROR_INVALID_PARAMETER;
        Status = OverrideAddCustomServers(Override, Request->cCustomServers, Request->pCustomServers);
    }
    else if (Request->pDnsServerList)
    {
        for (i = 0; i < Request->pDnsServerList->AddrCount; i++)
        {
            if (!OverrideAddServer(Override, Request->pDnsServerList->AddrArray[i].MaxSa))
                return ERROR_INVALID_PARAMETER;
        }
    }
    *Overridden = Override->ServerCount || Override->InterfaceIndex;
    return Status;
}

DNS_STATUS
WINAPI
DnsQueryEx(PDNS_QUERY_REQUEST pQueryRequest, PDNS_QUERY_RESULT pQueryResults, PDNS_QUERY_CANCEL pCancelHandle)
{
    const DNS_QUERY_REQUEST3 *Request = (const DNS_QUERY_REQUEST3 *)pQueryRequest;
    PASYNC_QUERY Query;
    PDNS_RECORD Records = NULL;
    PCWSTR Name;
    DNS_STATUS Status;

    if (!Request || !pQueryResults || pQueryResults->Version != DNS_QUERY_RESULTS_VERSION1 ||
        Request->Version < DNS_QUERY_REQUEST_VERSION1 || Request->Version > DNS_QUERY_REQUEST_VERSION3)
        return ERROR_INVALID_PARAMETER;

    Query = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Query));
    if (!Query)
        return ERROR_OUTOFMEMORY;
    Query->References = 1;
    Query->Type = Request->QueryType;
    Query->Options = Request->QueryOptions;
    Query->Results = pQueryResults;
    Query->Callback = Request->pQueryCompletionCallback;
    Query->Context = Request->pQueryContext;
    Name = Request->QueryName ? Request->QueryName : L"";

    Status = OverrideFromRequest(Request, &Query->Override, &Query->Overridden);
    if (Status == ERROR_SUCCESS)
        Status = DnsIntQueryImmediate(Name, Query->Type, &Records);
    if (Status == ERROR_FILE_NOT_FOUND)
    {
        if (!Query->Callback)
        {
            Status = AsyncResolve(Name, Query->Type, Query->Options, Query->Overridden ? &Query->Override : NULL, &Records);
        }
        else
        {
            Query->Name = dns_strdup_w(Name);
            if (Query->Name)
            {
                pQueryResults->QueryStatus = DNS_REQUEST_PENDING;
                pQueryResults->QueryOptions = Query->Options;
                pQueryResults->pQueryRecords = NULL;
                Status = AsyncStart(Query, AsyncWorker, pCancelHandle);
                if (Status != DNS_REQUEST_PENDING)
                    pQueryResults->QueryStatus = Status;
                return Status;
            }
            Status = ERROR_OUTOFMEMORY;
        }
    }
    pQueryResults->QueryStatus = Status;
    pQueryResults->QueryOptions = Query->Options;
    pQueryResults->pQueryRecords = Records;
    AsyncRelease(Query);
    return Status;
}

DNS_STATUS
WINAPI
DnsCancelQuery(PDNS_QUERY_CANCEL pCancelHandle)
{
    return AsyncCancel(pCancelHandle, FALSE);
}

static
DNS_STATUS
RawTakeQuery(PASYNC_QUERY Query, const DNS_QUERY_RAW_REQUEST *Request)
{
    WCHAR Name[DNS_MAX_NAME_BUFFER_LENGTH];
    DWORD Size = 0;
    PUCHAR Packet;
    INT Offset;
    WORD Id;

    if (Request->dnsQueryRaw)
    {
        if (Request->dnsQueryRawSize < sizeof(DNS_HEADER) || Request->dnsQueryRawSize > MAXWORD)
            return ERROR_INVALID_PARAMETER;
        Packet = Request->dnsQueryRaw;
        Offset = ResolverReadName(Packet, Request->dnsQueryRawSize, sizeof(DNS_HEADER), Name, ARRAYSIZE(Name));
        if (Packet[4] || Packet[5] != 1 || Offset < 0 || Offset + sizeof(DNS_WIRE_QUESTION) > Request->dnsQueryRawSize)
            return ERROR_INVALID_PARAMETER;
        Query->Type = (WORD)((Packet[Offset] << 8) | Packet[Offset + 1]);
        Query->Name = dns_strdup_w(Name);
        Query->Raw.Query = RtlAllocateHeap(RtlGetProcessHeap(), 0, Request->dnsQueryRawSize);
        if (!Query->Name || !Query->Raw.Query)
            return ERROR_OUTOFMEMORY;
        RtlCopyMemory(Query->Raw.Query, Packet, Request->dnsQueryRawSize);
        Query->Raw.QueryLength = Request->dnsQueryRawSize;
        return ERROR_SUCCESS;
    }

    if (!Request->dnsQueryName)
        return ERROR_INVALID_PARAMETER;
    DnsWriteQuestionToBuffer_W(NULL, &Size, Request->dnsQueryName, Request->dnsQueryType, 0, TRUE);
    if (!Size)
        return ERROR_INVALID_NAME;
    Query->Type = Request->dnsQueryType;
    Query->Name = dns_strdup_w(Request->dnsQueryName);
    Query->Raw.Query = RtlAllocateHeap(RtlGetProcessHeap(), 0, Size);
    if (!Query->Name || !Query->Raw.Query)
        return ERROR_OUTOFMEMORY;
    if (!DnsIntRandomId(&Id))
        return ERROR_INTERNAL_ERROR;
    if (!DnsWriteQuestionToBuffer_W((PDNS_MESSAGE_BUFFER)Query->Raw.Query, &Size, Request->dnsQueryName, Query->Type, Id,
                                    !(Request->queryOptions & DNS_QUERY_NO_RECURSION)))
        return ERROR_INVALID_NAME;
    DNS_BYTE_FLIP_HEADER_COUNTS((PDNS_HEADER)Query->Raw.Query);
    Query->Raw.QueryLength = Size;
    return ERROR_SUCCESS;
}

DNS_STATUS
WINAPI
DnsQueryRaw(DNS_QUERY_RAW_REQUEST *queryRequest, DNS_QUERY_RAW_CANCEL *cancelHandle)
{
    PASYNC_QUERY Query;
    DNS_STATUS Status;

    if (!queryRequest || !cancelHandle || queryRequest->version != DNS_QUERY_RAW_REQUEST_VERSION1 ||
        queryRequest->resultsVersion != DNS_QUERY_RAW_RESULTS_VERSION1 || !queryRequest->queryCompletionCallback)
        return ERROR_INVALID_PARAMETER;
    if (queryRequest->protocol != DNS_PROTOCOL_UNSPECIFIED && queryRequest->protocol != DNS_PROTOCOL_UDP &&
        queryRequest->protocol != DNS_PROTOCOL_TCP)
        return ERROR_NOT_SUPPORTED;

    Query = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Query));
    if (!Query)
        return ERROR_OUTOFMEMORY;
    Query->References = 1;
    Query->Options = queryRequest->queryOptions;
    Query->RawCallback = queryRequest->queryCompletionCallback;
    Query->Context = queryRequest->queryContext;
    Query->Raw.Options = queryRequest->queryRawOptions;
    if (queryRequest->protocol == DNS_PROTOCOL_TCP)
        Query->Options |= DNS_QUERY_USE_TCP_ONLY;
    Query->Override.InterfaceIndex = queryRequest->interfaceIndex;
    Query->Override.Raw = &Query->Raw;
    Status = OverrideAddCustomServers(&Query->Override, queryRequest->customServersSize, queryRequest->customServers);
    if (Status == ERROR_SUCCESS)
        Status = RawTakeQuery(Query, queryRequest);
    if (Status != ERROR_SUCCESS)
    {
        AsyncRelease(Query);
        return Status;
    }
    return AsyncStart(Query, AsyncRawWorker, cancelHandle);
}

DNS_STATUS
WINAPI
DnsCancelQueryRaw(DNS_QUERY_RAW_CANCEL *cancelHandle)
{
    return AsyncCancel(cancelHandle, TRUE);
}

static
VOID
SettingsFreeServers(DWORD Count, DNS_CUSTOM_SERVER *Servers)
{
    DWORD i;

    for (i = 0; Servers && i < Count; i++)
    {
        if (Servers[i].dwServerType != DNS_CUSTOM_SERVER_TYPE_UDP)
            RtlFreeHeap(RtlGetProcessHeap(), 0, Servers[i].pwszTemplate);
    }
    RtlFreeHeap(RtlGetProcessHeap(), 0, Servers);
}

static
DNS_STATUS
SettingsCopyServers(DWORD Count, const DNS_CUSTOM_SERVER *Source, DNS_CUSTOM_SERVER **Copy)
{
    DNS_CUSTOM_SERVER *Servers;
    DWORD i;

    *Copy = NULL;
    if (!Count)
        return ERROR_SUCCESS;
    if (Count > MAXDWORD / sizeof(*Servers))
        return ERROR_INVALID_PARAMETER;
    Servers = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Count * sizeof(*Servers));
    if (!Servers)
        return ERROR_OUTOFMEMORY;
    for (i = 0; i < Count; i++)
    {
        Servers[i] = Source[i];
        if (Source[i].dwServerType == DNS_CUSTOM_SERVER_TYPE_UDP)
            continue;
        Servers[i].pwszTemplate = dns_strdup_w(Source[i].pwszTemplate);
        if (Source[i].pwszTemplate && !Servers[i].pwszTemplate)
        {
            SettingsFreeServers(i, Servers);
            return ERROR_OUTOFMEMORY;
        }
    }
    *Copy = Servers;
    return ERROR_SUCCESS;
}

VOID
DnsFreeCustomServers(DWORD *pcServers, DNS_CUSTOM_SERVER **ppServers)
{
    if (!pcServers || !ppServers)
        return;
    SettingsFreeServers(*pcServers, *ppServers);
    *pcServers = 0;
    *ppServers = NULL;
}

DWORD
DnsGetApplicationSettings(DWORD *pcServers, DNS_CUSTOM_SERVER **ppDefaultServers, DNS_APPLICATION_SETTINGS *pSettings)
{
    DNS_STATUS Status;

    if (!pcServers || !ppDefaultServers)
        return ERROR_INVALID_PARAMETER;
    *pcServers = 0;
    RtlAcquireSRWLockShared(&SettingsLock);
    Status = SettingsCopyServers(SettingsServerCount, SettingsServers, ppDefaultServers);
    if (Status == ERROR_SUCCESS)
    {
        *pcServers = SettingsServerCount;
        if (pSettings)
        {
            pSettings->Version = DNS_APP_SETTINGS_VERSION1;
            pSettings->Flags = SettingsFlags;
        }
    }
    RtlReleaseSRWLockShared(&SettingsLock);
    return Status;
}

DWORD
DnsSetApplicationSettings(DWORD cServers, const DNS_CUSTOM_SERVER *pServers, const DNS_APPLICATION_SETTINGS *pSettings)
{
    DNS_CUSTOM_SERVER *Servers, *Old;
    DWORD OldCount, i;
    DNS_STATUS Status;

    if ((cServers && !pServers) || cServers > DNS_MAX_SERVERS)
        return ERROR_INVALID_PARAMETER;
    if (pSettings && (pSettings->Version != DNS_APP_SETTINGS_VERSION1 || (pSettings->Flags & ~DNS_APP_SETTINGS_EXCLUSIVE_SERVERS)))
        return ERROR_INVALID_PARAMETER;
    for (i = 0; i < cServers; i++)
    {
        const SOCKADDR_INET *Address = (const SOCKADDR_INET *)pServers[i].MaxSa;

        if (pServers[i].dwServerType < DNS_CUSTOM_SERVER_TYPE_UDP || pServers[i].dwServerType > DNS_CUSTOM_SERVER_TYPE_DOT ||
            (Address->si_family != AF_INET && Address->si_family != AF_INET6))
            return ERROR_INVALID_PARAMETER;
    }
    Status = SettingsCopyServers(cServers, pServers, &Servers);
    if (Status != ERROR_SUCCESS)
        return Status;

    RtlAcquireSRWLockExclusive(&SettingsLock);
    Old = SettingsServers;
    OldCount = SettingsServerCount;
    SettingsServers = Servers;
    SettingsServerCount = cServers;
    SettingsFlags = pSettings ? pSettings->Flags : 0;
    RtlReleaseSRWLockExclusive(&SettingsLock);
    SettingsFreeServers(OldCount, Old);
    return ERROR_SUCCESS;
}

BOOL
DnsIntHasApplicationServers(VOID)
{
    return *(volatile DWORD *)&SettingsServerCount != 0;
}

DNS_STATUS
DnsIntResolveApplication(LPCWSTR Name, WORD Type, DWORD Options, PDNS_RECORDW *Result, PBOOL Exclusive)
{
    RESOLVER_OVERRIDE Override;
    DNS_STATUS Status;

    RtlZeroMemory(&Override, sizeof(Override));
    RtlAcquireSRWLockShared(&SettingsLock);
    *Exclusive = (SettingsFlags & DNS_APP_SETTINGS_EXCLUSIVE_SERVERS) != 0;
    Status = OverrideAddCustomServers(&Override, SettingsServerCount, SettingsServers);
    RtlReleaseSRWLockShared(&SettingsLock);
    if (Status != ERROR_SUCCESS)
        return Status;
    return DnsIntResolveWith(Name, Type, Options, &Override, Result);
}
