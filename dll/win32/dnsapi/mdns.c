/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Multicast DNS queries and DNS-SD services (RFC 6762, RFC 6763)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#define NDEBUG
#include <debug.h>

#include "mdns.h"
#include "resolver_net.h"

#define MDNS_PORT 5353
#define MDNS_GROUP4 0xe00000fb
#define MDNS_HOP_LIMIT 255
#define MDNS_MAX_LINKS 32
#define MDNS_MAX_INTERVAL 3600000
#define MDNS_PROBES 3
#define MDNS_PROBE_INTERVAL 250
#define MDNS_ANNOUNCEMENTS 2
#define MDNS_ANNOUNCE_INTERVAL 1000
#define MDNS_RESOLVE_TIMEOUT 10000
#define MDNS_LEGACY_TTL 10
#define MDNS_MAX_KNOWN 1024
#define MDNS_MAX_TTL 86400
#define MDNS_MAX_BURST 64
#define MDNS_MAX_CONFLICTS 15
#define MDNS_CONFLICT_DELAY 5000

typedef enum _MDNS_KIND
{
    MdnsBrowse,
    MdnsResolve,
    MdnsQuery,
    MdnsService
} MDNS_KIND;

typedef struct _MDNS_LINK
{
    SOCKET Socket;
    ADDRESS_FAMILY Family;
    ULONG Index;
    SOCKADDR_INET Address;
} MDNS_LINK, *PMDNS_LINK;

typedef struct _MDNS_OPERATION
{
    LIST_ENTRY Link;
    ULONG_PTR Id;
    LONG References;
    MDNS_KIND Kind;
    ULONG Version;
    ULONG Interface;
    PWSTR Name;
    WORD Type;
    PVOID Context;
    union
    {
        PDNS_SERVICE_BROWSE_CALLBACK Browse;
        DNS_QUERY_COMPLETION_ROUTINE *BrowseV2;
        PDNS_SERVICE_RESOLVE_COMPLETE Resolve;
        PMDNS_QUERY_CALLBACK Query;
        PDNS_SERVICE_REGISTER_COMPLETE Register;
    } Callback;
    PMDNS_QUERY_HANDLE Handle;
    BOOL Cancelled;
    HANDLE Stopped;
    ULONGLONG NextSend;
    ULONGLONG Deadline;
    ULONG Interval;
    ULONG Step;
    ULONG Conflicts;
    PDNS_RECORDW Known;
    PDNS_SERVICE_INSTANCE Instance;
    BOOL Registered;
    BOOL Deregister;
    PDNS_SERVICE_REGISTER_COMPLETE DeregisterCallback;
    PVOID DeregisterContext;
} MDNS_OPERATION, *PMDNS_OPERATION;

extern IMAGE_DOS_HEADER __ImageBase;

static RTL_SRWLOCK MdnsLock = RTL_SRWLOCK_INIT;
static LIST_ENTRY MdnsOperations = {&MdnsOperations, &MdnsOperations};
static ULONG_PTR MdnsNextId;
static HANDLE MdnsWake;
static DWORD MdnsThreadId;

static MDNS_LINK MdnsLinks[MDNS_MAX_LINKS];
static ULONG MdnsLinkCount;
static DNS_LINK_PREFIXES MdnsPrefixes;

static
VOID
MdnsRelease(PMDNS_OPERATION Operation)
{
    if (InterlockedDecrement(&Operation->References))
        return;
    DnsIntFreeRecordList((PDNS_RECORD)Operation->Known);
    DnsServiceFreeInstance(Operation->Instance);
    if (Operation->Stopped)
        CloseHandle(Operation->Stopped);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Operation->Name);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Operation);
}

static
VOID
MdnsRemove(PMDNS_OPERATION Operation)
{
    RtlAcquireSRWLockExclusive(&MdnsLock);
    RemoveEntryList(&Operation->Link);
    InitializeListHead(&Operation->Link);
    RtlReleaseSRWLockExclusive(&MdnsLock);
}

static
VOID
MdnsCloseLinks(VOID)
{
    while (MdnsLinkCount)
        closesocket(MdnsLinks[--MdnsLinkCount].Socket);
}

static
VOID
MdnsOpenLink(ADDRESS_FAMILY Family, ULONG Index, const SOCKADDR *Address, INT AddressLength, WSAEVENT Event)
{
    PMDNS_LINK Link = &MdnsLinks[MdnsLinkCount];
    DWORD Hops = MDNS_HOP_LIMIT, On = TRUE;
    SOCKADDR_INET Local;
    BOOL Joined;
    SOCKET Socket;

    if (MdnsLinkCount >= ARRAYSIZE(MdnsLinks))
        return;
    Socket = socket(Family, SOCK_DGRAM, IPPROTO_UDP);
    if (Socket == INVALID_SOCKET)
        return;
    RtlZeroMemory(&Local, sizeof(Local));
    Local.si_family = Family;
    Local.Ipv4.sin_port = htons(MDNS_PORT);
    setsockopt(Socket, SOL_SOCKET, SO_REUSEADDR, (const char *)&On, sizeof(On));
    if (Family == AF_INET)
    {
        struct ip_mreq Request;

        Request.imr_multiaddr.s_addr = htonl(MDNS_GROUP4);
        Request.imr_interface = ((const SOCKADDR_IN *)Address)->sin_addr;
        Joined = !bind(Socket, (SOCKADDR *)&Local, sizeof(Local.Ipv4)) &&
                 !setsockopt(Socket, IPPROTO_IP, IP_ADD_MEMBERSHIP, (const char *)&Request, sizeof(Request)) &&
                 !setsockopt(Socket, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&Request.imr_interface,
                             sizeof(Request.imr_interface));
        setsockopt(Socket, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&Hops, sizeof(Hops));
    }
    else
    {
        static const IN6_ADDR Group = {{{ 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xfb }}};
        struct ipv6_mreq Request;

        Request.ipv6mr_multiaddr = Group;
        Request.ipv6mr_interface = Index;
        setsockopt(Socket, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&On, sizeof(On));
        Joined = !bind(Socket, (SOCKADDR *)&Local, sizeof(Local.Ipv6)) &&
                 !setsockopt(Socket, IPPROTO_IPV6, IPV6_ADD_MEMBERSHIP, (const char *)&Request, sizeof(Request)) &&
                 !setsockopt(Socket, IPPROTO_IPV6, IPV6_MULTICAST_IF, (const char *)&Index, sizeof(Index));
        setsockopt(Socket, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, (const char *)&Hops, sizeof(Hops));
    }
    if (!Joined || WSAEventSelect(Socket, Event, FD_READ))
    {
        closesocket(Socket);
        return;
    }
    Link->Socket = Socket;
    Link->Family = Family;
    Link->Index = Index;
    RtlZeroMemory(&Link->Address, sizeof(Link->Address));
    RtlCopyMemory(&Link->Address, Address, min((SIZE_T)AddressLength, sizeof(Link->Address)));
    MdnsLinkCount++;
}

static
VOID
MdnsOpenLinks(WSAEVENT Event)
{
    IP_ADAPTER_ADDRESSES *Adapters = NULL, *Adapter;
    ULONG Size = 16384, Error;

    MdnsCloseLinks();
    MdnsPrefixes.Count = 0;
    do
    {
        RtlFreeHeap(RtlGetProcessHeap(), 0, Adapters);
        Adapters = RtlAllocateHeap(RtlGetProcessHeap(), 0, Size);
        if (!Adapters)
            return;
        Error = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
                                     GAA_FLAG_SKIP_FRIENDLY_NAME, NULL, Adapters, &Size);
    } while (Error == ERROR_BUFFER_OVERFLOW);

    for (Adapter = Error ? NULL : Adapters; Adapter; Adapter = Adapter->Next)
    {
        IP_ADAPTER_UNICAST_ADDRESS *Unicast;
        BOOL Has4 = FALSE, Has6 = FALSE;

        if (Adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK || Adapter->OperStatus != IfOperStatusUp ||
            (Adapter->Flags & IP_ADAPTER_NO_MULTICAST))
            continue;
        for (Unicast = Adapter->FirstUnicastAddress; Unicast; Unicast = Unicast->Next)
        {
            const SOCKADDR *Address = Unicast->Address.lpSockaddr;

            DnsIntAddLinkPrefix(&MdnsPrefixes, Address->sa_family == AF_INET ? Adapter->IfIndex : Adapter->Ipv6IfIndex,
                                Address, Unicast->OnLinkPrefixLength);
            if (Address->sa_family == AF_INET && !Has4)
            {
                MdnsOpenLink(AF_INET, Adapter->IfIndex, Address, Unicast->Address.iSockaddrLength, Event);
                Has4 = TRUE;
            }
            else if (Address->sa_family == AF_INET6 && !Has6 &&
                     IN6_IS_ADDR_LINKLOCAL(&((const SOCKADDR_IN6 *)Address)->sin6_addr))
            {
                MdnsOpenLink(AF_INET6, Adapter->Ipv6IfIndex, Address, Unicast->Address.iSockaddrLength, Event);
                Has6 = TRUE;
            }
        }
    }
    RtlFreeHeap(RtlGetProcessHeap(), 0, Adapters);
}

static
VOID
MdnsSend(PMDNS_LINK Link, PMDNS_WRITER Writer)
{
    static const IN6_ADDR Group = {{{ 0xff, 0x02, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xfb }}};
    SOCKADDR_INET To;

    MdnsFinish(Writer);
    RtlZeroMemory(&To, sizeof(To));
    To.si_family = Link->Family;
    To.Ipv4.sin_port = htons(MDNS_PORT);
    if (Link->Family == AF_INET)
    {
        To.Ipv4.sin_addr.s_addr = htonl(MDNS_GROUP4);
    }
    else
    {
        To.Ipv6.sin6_addr = Group;
        To.Ipv6.sin6_scope_id = Link->Index;
    }
    sendto(Link->Socket, (const char *)Writer->Data, Writer->Length, 0, (SOCKADDR *)&To,
           Link->Family == AF_INET ? sizeof(To.Ipv4) : sizeof(To.Ipv6));
}

static
BOOL
MdnsUsesLink(PMDNS_OPERATION Operation, PMDNS_LINK Link)
{
    return !Operation->Interface || Operation->Interface == Link->Index;
}

static
DWORD
MdnsNowSeconds(VOID)
{
    return (DWORD)(GetTickCount64() / 1000);
}

static
ULONG
MdnsForget(PMDNS_OPERATION Operation, const DNS_RECORDW *Match)
{
    PDNS_RECORDW *Link = &Operation->Known, Record;
    DWORD Now = MdnsNowSeconds();
    ULONG Kept = 0;

    while ((Record = *Link) != NULL)
    {
        if ((LONG)(Now - Record->dwReserved) < (LONG)Record->dwTtl &&
            !(Match && MdnsSameName(Record->pName, Match->pName) && MdnsSameData(Record, Match)))
        {
            Link = &Record->pNext;
            Kept++;
            continue;
        }
        *Link = Record->pNext;
        Record->pNext = NULL;
        DnsIntFreeRecordList((PDNS_RECORD)Record);
    }
    return Kept;
}

static
VOID
MdnsRemember(PMDNS_OPERATION Operation, PDNS_RECORDW Records)
{
    PDNS_RECORDW Record, Copy;

    for (Record = Records; Record; Record = Record->pNext)
    {
        if (Operation->Kind != MdnsResolve &&
            (Record->wType != DNS_TYPE_PTR || !MdnsMatches(Record, Operation->Name, Operation->Type)))
            continue;
        if (MdnsForget(Operation, Record) >= MDNS_MAX_KNOWN || !Record->dwTtl)
            continue;
        Copy = (PDNS_RECORDW)DnsRecordCopyEx((PDNS_RECORD)Record, DnsCharSetUnicode, DnsCharSetUnicode);
        if (!Copy)
            continue;
        Copy->dwTtl = min(Copy->dwTtl, MDNS_MAX_TTL);
        Copy->dwReserved = MdnsNowSeconds();
        Copy->pNext = Operation->Known;
        Operation->Known = Copy;
    }
}

static
VOID
MdnsAsk(PMDNS_OPERATION Operation)
{
    MDNS_WRITER Writer;
    PDNS_RECORDW Record;
    DWORD Now = MdnsNowSeconds();
    ULONG i;

    MdnsForget(Operation, NULL);
    for (i = 0; i < MdnsLinkCount; i++)
    {
        if (!MdnsUsesLink(Operation, &MdnsLinks[i]))
            continue;
        MdnsBegin(&Writer, 0, FALSE);
        if (Operation->Kind == MdnsResolve)
        {
            PCWSTR Host = NULL;

            for (Record = Operation->Known; Record && !Host; Record = Record->pNext)
            {
                if (MdnsMatches(Record, Operation->Name, DNS_TYPE_SRV))
                    Host = Record->Data.SRV.pNameTarget;
            }
            MdnsAddQuestion(&Writer, Operation->Name, DNS_TYPE_SRV);
            MdnsAddQuestion(&Writer, Operation->Name, DNS_TYPE_TEXT);
            if (Host)
            {
                MdnsAddQuestion(&Writer, Host, DNS_TYPE_A);
                MdnsAddQuestion(&Writer, Host, DNS_TYPE_AAAA);
            }
        }
        else
        {
            MdnsAddQuestion(&Writer, Operation->Name, Operation->Type);
            for (Record = Operation->Known; Record; Record = Record->pNext)
            {
                DWORD Left = Record->dwTtl - (Now - Record->dwReserved);

                /* RFC 6762 7.1: only answers with more than half of their lifetime left. */
                if (Left > Record->dwTtl / 2 && !MdnsAddRecord(&Writer, DnsSectionAnswer, Record, Left, FALSE))
                    break;
            }
        }
        MdnsSend(&MdnsLinks[i], &Writer);
    }
}

static
BOOL
MdnsIsUnique(const DNS_RECORDW *Record)
{
    return Record->wType != DNS_TYPE_PTR;
}

static
PDNS_RECORDW
MdnsLinkRecords(PMDNS_OPERATION Operation, PMDNS_LINK Link)
{
    DNS_SERVICE_INSTANCE Instance = *Operation->Instance;
    IP4_ADDRESS Ip4;
    IP6_ADDRESS Ip6;
    ULONG i;

    if (!Instance.ip4Address && !Instance.ip6Address)
    {
        for (i = 0; i < MdnsLinkCount; i++)
        {
            if (MdnsLinks[i].Index != Link->Index)
                continue;
            if (MdnsLinks[i].Family == AF_INET)
            {
                Ip4 = MdnsLinks[i].Address.Ipv4.sin_addr.s_addr;
                Instance.ip4Address = &Ip4;
            }
            else
            {
                RtlCopyMemory(&Ip6, &MdnsLinks[i].Address.Ipv6.sin6_addr, sizeof(Ip6));
                Instance.ip6Address = &Ip6;
            }
        }
    }
    return MdnsServiceRecords(&Instance);
}

static
VOID
MdnsAnnounce(PMDNS_OPERATION Operation, BOOL Goodbye)
{
    MDNS_WRITER Writer;
    PDNS_RECORDW Records, Record;
    ULONG i;

    for (i = 0; i < MdnsLinkCount; i++)
    {
        if (!MdnsUsesLink(Operation, &MdnsLinks[i]))
            continue;
        Records = MdnsLinkRecords(Operation, &MdnsLinks[i]);
        MdnsBegin(&Writer, 0, TRUE);
        for (Record = Records; Record; Record = Record->pNext)
        {
            /* Other services can still use the host name and the service type. */
            if (Goodbye && (Record->wType == DNS_TYPE_A || Record->wType == DNS_TYPE_AAAA ||
                            (Record->wType == DNS_TYPE_PTR &&
                             !MdnsSameName(Record->Data.PTR.pNameHost, Operation->Instance->pszInstanceName))))
                continue;
            MdnsAddRecord(&Writer, DnsSectionAnswer, Record, Goodbye ? 0 : Record->dwTtl, MdnsIsUnique(Record));
        }
        if (Records)
            MdnsSend(&MdnsLinks[i], &Writer);
        DnsIntFreeRecordList((PDNS_RECORD)Records);
    }
}

static
VOID
MdnsProbe(PMDNS_OPERATION Operation)
{
    MDNS_WRITER Writer;
    PDNS_RECORDW Records, Record;
    ULONG i;

    for (i = 0; i < MdnsLinkCount; i++)
    {
        if (!MdnsUsesLink(Operation, &MdnsLinks[i]))
            continue;
        Records = MdnsLinkRecords(Operation, &MdnsLinks[i]);
        MdnsBegin(&Writer, 0, FALSE);
        MdnsAddQuestion(&Writer, Operation->Instance->pszInstanceName, DNS_TYPE_ANY);
        for (Record = Records; Record; Record = Record->pNext)
        {
            if (Record->wType == DNS_TYPE_SRV || Record->wType == DNS_TYPE_TEXT)
                MdnsAddRecord(&Writer, DnsSectionAuthority, Record, Record->dwTtl, FALSE);
        }
        MdnsSend(&MdnsLinks[i], &Writer);
        DnsIntFreeRecordList((PDNS_RECORD)Records);
    }
}

static
VOID
MdnsDeliverRecords(PMDNS_OPERATION Operation, DNS_STATUS Status, PDNS_RECORDW Records)
{
    DNS_QUERY_RESULT Result;

    RtlZeroMemory(&Result, sizeof(Result));
    Result.Version = DNS_QUERY_RESULTS_VERSION1;
    Result.QueryStatus = Status;
    Result.pQueryRecords = (PDNS_RECORD)Records;
    if (Operation->Kind == MdnsQuery)
        Operation->Callback.Query(Operation->Context, Operation->Handle, &Result);
    else if (Operation->Version == DNS_QUERY_REQUEST_VERSION1)
        Operation->Callback.Browse(Status, Operation->Context, (PDNS_RECORD)Records);
    else
        Operation->Callback.BrowseV2(Operation->Context, &Result);
}

static
VOID
MdnsEnd(PMDNS_OPERATION Operation)
{
    MdnsRemove(Operation);
    if (Operation->Stopped)
        SetEvent(Operation->Stopped);
    MdnsRelease(Operation);
}

static
VOID
MdnsEndResolve(PMDNS_OPERATION Operation, DWORD Status, PDNS_SERVICE_INSTANCE Instance)
{
    MdnsRemove(Operation);
    Operation->Callback.Resolve(Status, Operation->Context, Instance);
    MdnsRelease(Operation);
}

static
VOID
MdnsCancelOperation(PMDNS_OPERATION Operation)
{
    switch (Operation->Kind)
    {
    case MdnsBrowse:
        MdnsRemove(Operation);
        MdnsDeliverRecords(Operation, ERROR_CANCELLED, NULL);
        MdnsRelease(Operation);
        break;

    case MdnsResolve:
        MdnsEndResolve(Operation, ERROR_CANCELLED, NULL);
        break;

    case MdnsQuery:
        MdnsEnd(Operation);
        break;

    case MdnsService:
        if (Operation->Step >= MDNS_PROBES)
            MdnsAnnounce(Operation, TRUE);
        MdnsRemove(Operation);
        if (Operation->Deregister)
            Operation->DeregisterCallback(ERROR_SUCCESS, Operation->DeregisterContext,
                                          DnsServiceCopyInstance(Operation->Instance));
        else
            Operation->Callback.Register(ERROR_CANCELLED, Operation->Context, NULL);
        MdnsRelease(Operation);
        break;
    }
}

static
VOID
MdnsServiceStep(PMDNS_OPERATION Operation, ULONGLONG Now)
{
    BOOL Complete = FALSE;

    if (Operation->Step < MDNS_PROBES)
    {
        MdnsProbe(Operation);
        Operation->NextSend = Now + MDNS_PROBE_INTERVAL;
    }
    else
    {
        MdnsAnnounce(Operation, FALSE);
        Operation->NextSend = Operation->Step + 1 < MDNS_PROBES + MDNS_ANNOUNCEMENTS ? Now + MDNS_ANNOUNCE_INTERVAL : MAXULONGLONG;
        if (!Operation->Registered)
        {
            RtlAcquireSRWLockExclusive(&MdnsLock);
            Complete = !Operation->Cancelled;
            Operation->Registered = Complete;
            RtlReleaseSRWLockExclusive(&MdnsLock);
        }
    }
    Operation->Step++;
    if (Complete)
        Operation->Callback.Register(ERROR_SUCCESS, Operation->Context, DnsServiceCopyInstance(Operation->Instance));
}

static
BOOL
MdnsIsCancelled(PMDNS_OPERATION Operation)
{
    BOOL Cancelled;

    RtlAcquireSRWLockShared(&MdnsLock);
    Cancelled = Operation->Cancelled;
    RtlReleaseSRWLockShared(&MdnsLock);
    return Cancelled;
}

static
ULONGLONG
MdnsStep(PMDNS_OPERATION Operation, ULONGLONG Now)
{
    if (MdnsIsCancelled(Operation))
    {
        MdnsCancelOperation(Operation);
        return MAXULONGLONG;
    }
    if (Operation->Kind == MdnsResolve && Now >= Operation->Deadline)
    {
        PDNS_SERVICE_INSTANCE Instance = MdnsInstanceFromRecords(Operation->Name, Operation->Known);

        MdnsEndResolve(Operation, Instance ? ERROR_SUCCESS : ERROR_TIMEOUT, Instance);
        return MAXULONGLONG;
    }
    if (Now >= Operation->NextSend)
    {
        if (Operation->Kind == MdnsService)
        {
            MdnsServiceStep(Operation, Now);
        }
        else
        {
            MdnsAsk(Operation);
            Operation->NextSend = Now + Operation->Interval;
            Operation->Interval = min(Operation->Interval * 2, MDNS_MAX_INTERVAL);
        }
    }
    return Operation->Kind == MdnsResolve ? min(Operation->NextSend, Operation->Deadline) : Operation->NextSend;
}

static
PMDNS_OPERATION
MdnsNextOperation(PMDNS_OPERATION Previous)
{
    PMDNS_OPERATION Next = NULL;
    PLIST_ENTRY Entry;

    /* Only this thread removes operations, and it always takes the next one first. */
    RtlAcquireSRWLockShared(&MdnsLock);
    Entry = Previous ? Previous->Link.Flink : MdnsOperations.Flink;
    if (Entry != &MdnsOperations)
        Next = CONTAINING_RECORD(Entry, MDNS_OPERATION, Link);
    RtlReleaseSRWLockShared(&MdnsLock);
    return Next;
}

static
VOID
MdnsTakeResponse(PMDNS_OPERATION Operation, PMDNS_LINK Link, PMDNS_MESSAGE Message)
{
    PDNS_RECORDW Records, Record;
    PDNS_SERVICE_INSTANCE Instance;
    BOOL Service = FALSE, Text = FALSE, Address = FALSE, NewHost = FALSE;
    PCWSTR Host = NULL;

    if (Operation->Kind == MdnsService)
    {
        for (Record = Message->Records; Record; Record = Record->pNext)
        {
            if (Record->dwTtl && MdnsMatches(Record, Operation->Instance->pszInstanceName, DNS_TYPE_SRV) &&
                (Record->Data.SRV.wPort != Operation->Instance->wPort ||
                 !MdnsSameName(Record->Data.SRV.pNameTarget, Operation->Instance->pszHostName)))
            {
                BOOL Renamed = TRUE;

                RtlAcquireSRWLockExclusive(&MdnsLock);
                if (Operation->Step < MDNS_PROBES)
                    Renamed = MdnsNextName(&Operation->Instance->pszInstanceName);
                RtlReleaseSRWLockExclusive(&MdnsLock);
                if (!Renamed)
                    return;
                Operation->Step = 0;
                /* RFC 6762 8.1: after fifteen conflicts, wait five seconds before the next probe. */
                Operation->NextSend = ++Operation->Conflicts > MDNS_MAX_CONFLICTS ? GetTickCount64() + MDNS_CONFLICT_DELAY : 0;
                return;
            }
        }
        return;
    }

    if (Operation->Kind != MdnsResolve)
    {
        Records = MdnsSelect(Message->Records, Operation->Name, Operation->Type);
        if (!Records)
            return;
        MdnsRemember(Operation, Records);
        MdnsDeliverRecords(Operation, ERROR_SUCCESS, Records);
        return;
    }

    for (Record = Operation->Known; Record && !Host; Record = Record->pNext)
    {
        if (MdnsMatches(Record, Operation->Name, DNS_TYPE_SRV))
            Host = Record->Data.SRV.pNameTarget;
    }
    NewHost = !Host;
    Records = MdnsSelect(Message->Records, Operation->Name, DNS_TYPE_ANY);
    if (Host)
    {
        PDNS_RECORDW Addresses = MdnsSelect(Message->Records, Host, DNS_TYPE_ANY);

        MdnsRemember(Operation, Addresses);
        DnsIntFreeRecordList((PDNS_RECORD)Addresses);
    }
    MdnsRemember(Operation, Records);
    DnsIntFreeRecordList((PDNS_RECORD)Records);

    for (Record = Operation->Known; Record; Record = Record->pNext)
    {
        Service |= Record->wType == DNS_TYPE_SRV;
        Text |= Record->wType == DNS_TYPE_TEXT;
        Address |= Record->wType == DNS_TYPE_A || Record->wType == DNS_TYPE_AAAA;
    }
    if (Service && Text && Address)
    {
        Instance = MdnsInstanceFromRecords(Operation->Name, Operation->Known);
        if (Instance)
            Instance->dwInterfaceIndex = Link->Index;
        MdnsEndResolve(Operation, Instance ? ERROR_SUCCESS : ERROR_OUTOFMEMORY, Instance);
    }
    else if (Service && NewHost)
    {
        Operation->NextSend = 0;
    }
}

static
BOOL
MdnsAlreadyKnown(PMDNS_MESSAGE Message, const DNS_RECORDW *Answer)
{
    PDNS_RECORDW Record;

    for (Record = Message->Records; Record; Record = Record->pNext)
    {
        if (Record->Flags.S.Section == DnsSectionAnswer && Record->dwTtl >= Answer->dwTtl / 2 &&
            MdnsSameName(Record->pName, Answer->pName) && MdnsSameData(Record, Answer))
            return TRUE;
    }
    return FALSE;
}

static
VOID
MdnsTakeQuery(PMDNS_OPERATION Operation, PMDNS_LINK Link, PMDNS_MESSAGE Message, const SOCKADDR_INET *From, INT FromLength)
{
    PDNS_RECORDW Records, Record;
    MDNS_WRITER Writer;
    BOOL Legacy = From->Ipv4.sin_port != htons(MDNS_PORT);
    ULONG i, Pass;

    if (Operation->Kind != MdnsService || Operation->Step <= MDNS_PROBES)
        return;
    Records = MdnsLinkRecords(Operation, Link);
    MdnsBegin(&Writer, Legacy ? Message->Id : 0, TRUE);
    if (Legacy && Message->QuestionCount)
        MdnsAddQuestion(&Writer, Message->Questions[0].Name, Message->Questions[0].Type);
    for (Pass = DnsSectionAnswer; Pass <= DnsSectionAdditional; Pass += DnsSectionAdditional - DnsSectionAnswer)
    {
        if (Pass == DnsSectionAdditional && !Writer.Counts[DnsSectionAnswer])
            break;
        for (Record = Records; Record; Record = Record->pNext)
        {
            BOOL Asked = FALSE;

            for (i = 0; i < Message->QuestionCount && !Asked; i++)
                Asked = MdnsMatches(Record, Message->Questions[i].Name, Message->Questions[i].Type);
            if (Asked != (Pass == DnsSectionAnswer) || (Asked && MdnsAlreadyKnown(Message, Record)) ||
                (!Asked && Record->wType == DNS_TYPE_PTR))
                continue;
            MdnsAddRecord(&Writer, Pass, Record, Legacy ? min(Record->dwTtl, MDNS_LEGACY_TTL) : Record->dwTtl,
                          !Legacy && MdnsIsUnique(Record));
        }
    }
    if (Writer.Counts[DnsSectionAnswer])
    {
        if (Legacy)
        {
            MdnsFinish(&Writer);
            sendto(Link->Socket, (const char *)Writer.Data, Writer.Length, 0, (const SOCKADDR *)From, FromLength);
        }
        else
        {
            MdnsSend(Link, &Writer);
        }
    }
    DnsIntFreeRecordList((PDNS_RECORD)Records);
}

static
BOOL
MdnsReceive(PMDNS_LINK Link, PUCHAR Packet, PMDNS_MESSAGE Message)
{
    PMDNS_OPERATION Operation, Next;
    SOCKADDR_INET From;
    INT Length, FromLength;
    ULONG Count;

    for (Count = 0; Count < MDNS_MAX_BURST; Count++)
    {
        FromLength = sizeof(From);
        Length = recvfrom(Link->Socket, (char *)Packet, MDNS_MAX_PACKET, 0, (SOCKADDR *)&From, &FromLength);
        if (Length == SOCKET_ERROR)
        {
            if (WSAGetLastError() == WSAECONNRESET || WSAGetLastError() == WSAEMSGSIZE)
                continue;
            return FALSE;
        }
        /* RFC 6762 11: neither questions nor answers from outside of the link. */
        if (!DnsIntIsOnLink(&MdnsPrefixes, Link->Index, &From))
            continue;
        if (!MdnsParse(Packet, Length, Message))
            continue;
        /* RFC 6762 6: a response from another port is not multicast DNS. */
        if (!Message->Response || From.Ipv4.sin_port == htons(MDNS_PORT))
        {
            for (Operation = MdnsNextOperation(NULL); Operation; Operation = Next)
            {
                Next = MdnsNextOperation(Operation);
                if (!MdnsUsesLink(Operation, Link) || MdnsIsCancelled(Operation))
                    continue;
                if (Message->Response)
                    MdnsTakeResponse(Operation, Link, Message);
                else
                    MdnsTakeQuery(Operation, Link, Message, &From, FromLength);
            }
        }
        DnsIntFreeRecordList((PDNS_RECORD)Message->Records);
        Message->Records = NULL;
    }
    return TRUE;
}

static
VOID
MdnsRestart(VOID)
{
    PMDNS_OPERATION Operation;

    for (Operation = MdnsNextOperation(NULL); Operation; Operation = MdnsNextOperation(Operation))
    {
        Operation->NextSend = 0;
        Operation->Interval = 1000;
        if (Operation->Kind == MdnsService && Operation->Step > MDNS_PROBES)
            Operation->Step = MDNS_PROBES;
    }
}

static
BOOL
MdnsTryLeave(VOID)
{
    BOOL Empty;

    RtlAcquireSRWLockExclusive(&MdnsLock);
    Empty = IsListEmpty(&MdnsOperations);
    if (Empty)
        MdnsThreadId = 0;
    RtlReleaseSRWLockExclusive(&MdnsLock);
    return Empty;
}

static
DWORD
WINAPI
MdnsThread(PVOID Parameter)
{
    PMDNS_MESSAGE Message = RtlAllocateHeap(RtlGetProcessHeap(), 0, sizeof(*Message));
    PUCHAR Packet = RtlAllocateHeap(RtlGetProcessHeap(), 0, MDNS_MAX_PACKET);
    HANDLE Events[3] = { Parameter, CreateEventW(NULL, FALSE, FALSE, NULL), WSACreateEvent() }, Change;
    BOOL Ready, Watching = FALSE;
    DWORD Wait = WAIT_OBJECT_0 + 1;
    OVERLAPPED Overlapped;
    WSADATA Data;
    ULONG i;

    Ready = Message && Packet && Events[1] && Events[2] != WSA_INVALID_EVENT && !WSAStartup(MAKEWORD(2, 2), &Data);
    do
    {
        PMDNS_OPERATION Operation, Next;
        ULONGLONG Now, Due = MAXULONGLONG;

        if (Ready && Wait == WAIT_OBJECT_0 + 1)
        {
            RtlZeroMemory(&Overlapped, sizeof(Overlapped));
            Overlapped.hEvent = Events[1];
            Watching = NotifyAddrChange(&Change, &Overlapped) == ERROR_IO_PENDING;
            MdnsOpenLinks(Events[2]);
            MdnsRestart();
        }
        if (Ready && Wait == WAIT_OBJECT_0 + 2)
        {
            WSAResetEvent(Events[2]);
            for (i = 0; i < MdnsLinkCount; i++)
            {
                if (MdnsReceive(&MdnsLinks[i], Packet, Message))
                    WSASetEvent(Events[2]);
            }
        }
        Now = GetTickCount64();
        for (Operation = MdnsNextOperation(NULL); Operation; Operation = Next)
        {
            ULONGLONG Time;

            Next = MdnsNextOperation(Operation);
            Time = MdnsStep(Operation, Now);
            Due = min(Due, Time);
        }
        Wait = WAIT_OBJECT_0;
        if (IsListEmpty(&MdnsOperations))
            continue;
        Now = GetTickCount64();
        Wait = WaitForMultipleObjects(Ready ? ARRAYSIZE(Events) : 1, Events, FALSE,
                                      Due == MAXULONGLONG ? INFINITE : Due <= Now ? 0 : (DWORD)min(Due - Now, MAXLONG));
    } while (!MdnsTryLeave());

    if (Watching)
        CancelIPChangeNotify(&Overlapped);
    MdnsCloseLinks();
    if (Events[2] != WSA_INVALID_EVENT)
        WSACloseEvent(Events[2]);
    if (Events[1])
        CloseHandle(Events[1]);
    CloseHandle(Events[0]);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Message);
    RtlFreeHeap(RtlGetProcessHeap(), 0, Packet);
    if (Ready)
        WSACleanup();
    FreeLibraryAndExitThread((HMODULE)&__ImageBase, 0);
}

static
VOID
MdnsWakeThread(VOID)
{
    RtlAcquireSRWLockShared(&MdnsLock);
    if (MdnsThreadId)
        SetEvent(MdnsWake);
    RtlReleaseSRWLockShared(&MdnsLock);
}

static
DWORD
MdnsStartThread(VOID)
{
    HMODULE Module;
    HANDLE Thread;

    MdnsWake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!MdnsWake)
        return GetLastError();
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (PCWSTR)&__ImageBase, &Module))
    {
        DWORD Error = GetLastError();

        CloseHandle(MdnsWake);
        return Error;
    }
    Thread = CreateThread(NULL, 0, MdnsThread, MdnsWake, 0, &MdnsThreadId);
    if (!Thread)
    {
        DWORD Error = GetLastError();

        MdnsThreadId = 0;
        FreeLibrary(Module);
        CloseHandle(MdnsWake);
        return Error;
    }
    CloseHandle(Thread);
    return ERROR_SUCCESS;
}

static
BOOL
MdnsIsLocalName(PCWSTR Name)
{
    SIZE_T Length = wcslen(Name);

    if (Length && Name[Length - 1] == L'.')
        Length--;
    return Length > 6 && Length < DNS_MAX_NAME_LENGTH && !_wcsnicmp(Name + Length - 6, L".local", 6);
}

static
PMDNS_OPERATION
MdnsCreate(MDNS_KIND Kind, ULONG Interface, PCWSTR Name, WORD Type, PVOID Context)
{
    PMDNS_OPERATION Operation = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Operation));

    if (!Operation)
        return NULL;
    Operation->References = 1;
    Operation->Kind = Kind;
    Operation->Version = DNS_QUERY_REQUEST_VERSION1;
    Operation->Interface = Interface;
    Operation->Type = Type;
    Operation->Context = Context;
    Operation->Interval = 1000;
    Operation->Deadline = GetTickCount64() + MDNS_RESOLVE_TIMEOUT;
    Operation->Name = dns_strdup_w(Name);
    if (!Operation->Name)
    {
        MdnsRelease(Operation);
        return NULL;
    }
    return Operation;
}

static
DWORD
MdnsSubmit(PMDNS_OPERATION Operation, PVOID *Id)
{
    DWORD Error = ERROR_SUCCESS;

    RtlAcquireSRWLockExclusive(&MdnsLock);
    if (!MdnsThreadId)
        Error = MdnsStartThread();
    if (!Error)
    {
        Operation->Id = ++MdnsNextId;
        InsertTailList(&MdnsOperations, &Operation->Link);
        if (Id)
            *Id = (PVOID)Operation->Id;
        SetEvent(MdnsWake);
    }
    RtlReleaseSRWLockExclusive(&MdnsLock);
    if (Error)
        MdnsRelease(Operation);
    return Error;
}

static
DWORD
MdnsCancel(PDNS_SERVICE_CANCEL Cancel, MDNS_KIND Kind)
{
    DWORD Error = ERROR_INVALID_PARAMETER;
    PLIST_ENTRY Entry;

    if (!Cancel || !Cancel->reserved)
        return ERROR_INVALID_PARAMETER;
    RtlAcquireSRWLockExclusive(&MdnsLock);
    for (Entry = MdnsOperations.Flink; Entry != &MdnsOperations; Entry = Entry->Flink)
    {
        PMDNS_OPERATION Operation = CONTAINING_RECORD(Entry, MDNS_OPERATION, Link);

        if (Operation->Id != (ULONG_PTR)Cancel->reserved || Operation->Kind != Kind)
            continue;
        if (Operation->Cancelled)
        {
            Error = ERROR_CANCELLED;
        }
        else if (!Operation->Registered)
        {
            Operation->Cancelled = TRUE;
            Error = ERROR_SUCCESS;
        }
        break;
    }
    if (Entry == &MdnsOperations && (ULONG_PTR)Cancel->reserved <= MdnsNextId)
        Error = ERROR_CANCELLED;
    RtlReleaseSRWLockExclusive(&MdnsLock);
    MdnsWakeThread();
    return Error;
}

DNS_STATUS
WINAPI
DnsServiceBrowse(PDNS_SERVICE_BROWSE_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel)
{
    PMDNS_OPERATION Operation;
    DWORD Error;

    if (!pRequest || !pCancel || !pRequest->QueryName || !pRequest->pBrowseCallback ||
        (pRequest->Version != DNS_QUERY_REQUEST_VERSION1 && pRequest->Version != DNS_QUERY_REQUEST_VERSION2))
        return ERROR_INVALID_PARAMETER;
    /* TODO: browse other domains with unicast DNS */
    if (!MdnsIsLocalName(pRequest->QueryName))
        return ERROR_NOT_SUPPORTED;
    Operation = MdnsCreate(MdnsBrowse, pRequest->InterfaceIndex, pRequest->QueryName, DNS_TYPE_PTR, pRequest->pQueryContext);
    if (!Operation)
        return ERROR_OUTOFMEMORY;
    Operation->Version = pRequest->Version;
    if (pRequest->Version == DNS_QUERY_REQUEST_VERSION1)
        Operation->Callback.Browse = pRequest->pBrowseCallback;
    else
        Operation->Callback.BrowseV2 = pRequest->pBrowseCallbackV2;
    Error = MdnsSubmit(Operation, &pCancel->reserved);
    return Error ? Error : DNS_REQUEST_PENDING;
}

DNS_STATUS
WINAPI
DnsServiceBrowseCancel(PDNS_SERVICE_CANCEL pCancelHandle)
{
    return MdnsCancel(pCancelHandle, MdnsBrowse);
}

DNS_STATUS
WINAPI
DnsServiceResolve(PDNS_SERVICE_RESOLVE_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel)
{
    PMDNS_OPERATION Operation;
    DWORD Error;

    if (!pRequest || !pCancel || !pRequest->QueryName || !pRequest->pResolveCompletionCallback ||
        pRequest->Version != DNS_QUERY_REQUEST_VERSION1)
        return ERROR_INVALID_PARAMETER;
    /* TODO: resolve other domains with unicast DNS */
    if (!MdnsIsLocalName(pRequest->QueryName))
        return ERROR_NOT_SUPPORTED;
    Operation = MdnsCreate(MdnsResolve, pRequest->InterfaceIndex, pRequest->QueryName, DNS_TYPE_SRV, pRequest->pQueryContext);
    if (!Operation)
        return ERROR_OUTOFMEMORY;
    Operation->Callback.Resolve = pRequest->pResolveCompletionCallback;
    Error = MdnsSubmit(Operation, &pCancel->reserved);
    return Error ? Error : DNS_REQUEST_PENDING;
}

DNS_STATUS
WINAPI
DnsServiceResolveCancel(PDNS_SERVICE_CANCEL pCancelHandle)
{
    return MdnsCancel(pCancelHandle, MdnsResolve);
}

static
BOOL
MdnsFillHostName(PDNS_SERVICE_INSTANCE Instance)
{
    WCHAR Name[DNS_MAX_NAME_BUFFER_LENGTH + 8];
    DWORD Size = DNS_MAX_NAME_BUFFER_LENGTH;

    if (Instance->pszHostName)
        return TRUE;
    if (!GetComputerNameExW(ComputerNameDnsHostname, Name, &Size))
        return FALSE;
    wcscat(Name, L".local");
    Instance->pszHostName = dns_strdup_w(Name);
    return Instance->pszHostName != NULL;
}

DWORD
WINAPI
DnsServiceRegister(PDNS_SERVICE_REGISTER_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel)
{
    PMDNS_OPERATION Operation;
    DWORD Error;

    if (!pRequest || pRequest->Version != DNS_QUERY_REQUEST_VERSION1 || !pRequest->pServiceInstance ||
        !pRequest->pRegisterCompletionCallback || !pRequest->pServiceInstance->pszInstanceName)
        return ERROR_INVALID_PARAMETER;
    /* TODO: register with a DNS server when unicastEnabled is set */
    if (pRequest->unicastEnabled || !MdnsIsLocalName(pRequest->pServiceInstance->pszInstanceName))
        return ERROR_NOT_SUPPORTED;
    if (!MdnsServiceType(pRequest->pServiceInstance->pszInstanceName))
        return ERROR_INVALID_PARAMETER;
    Operation = MdnsCreate(MdnsService, pRequest->InterfaceIndex, pRequest->pServiceInstance->pszInstanceName, DNS_TYPE_SRV,
                           pRequest->pQueryContext);
    if (!Operation)
        return ERROR_OUTOFMEMORY;
    Operation->Callback.Register = pRequest->pRegisterCompletionCallback;
    Operation->Instance = DnsServiceCopyInstance(pRequest->pServiceInstance);
    if (!Operation->Instance || !MdnsFillHostName(Operation->Instance))
    {
        MdnsRelease(Operation);
        return ERROR_OUTOFMEMORY;
    }
    Error = MdnsSubmit(Operation, pCancel ? &pCancel->reserved : NULL);
    return Error ? Error : DNS_REQUEST_PENDING;
}

DWORD
WINAPI
DnsServiceRegisterCancel(PDNS_SERVICE_CANCEL pCancelHandle)
{
    return MdnsCancel(pCancelHandle, MdnsService);
}

DWORD
WINAPI
DnsServiceDeRegister(PDNS_SERVICE_REGISTER_REQUEST pRequest, PDNS_SERVICE_CANCEL pCancel)
{
    DWORD Error = ERROR_INVALID_PARAMETER;
    PLIST_ENTRY Entry;

    if (!pRequest || pCancel || !pRequest->pServiceInstance || !pRequest->pServiceInstance->pszInstanceName ||
        !pRequest->pRegisterCompletionCallback)
        return ERROR_INVALID_PARAMETER;
    RtlAcquireSRWLockExclusive(&MdnsLock);
    for (Entry = MdnsOperations.Flink; Entry != &MdnsOperations; Entry = Entry->Flink)
    {
        PMDNS_OPERATION Operation = CONTAINING_RECORD(Entry, MDNS_OPERATION, Link);

        if (Operation->Kind != MdnsService || Operation->Cancelled || Operation->Interface != pRequest->InterfaceIndex ||
            (!MdnsSameName(Operation->Name, pRequest->pServiceInstance->pszInstanceName) &&
             !MdnsSameName(Operation->Instance->pszInstanceName, pRequest->pServiceInstance->pszInstanceName)))
            continue;
        Operation->Cancelled = TRUE;
        Operation->Deregister = TRUE;
        Operation->DeregisterCallback = pRequest->pRegisterCompletionCallback;
        Operation->DeregisterContext = pRequest->pQueryContext;
        Error = DNS_REQUEST_PENDING;
        break;
    }
    RtlReleaseSRWLockExclusive(&MdnsLock);
    MdnsWakeThread();
    return Error;
}

DNS_STATUS
WINAPI
DnsStartMulticastQuery(PMDNS_QUERY_REQUEST pQueryRequest, PMDNS_QUERY_HANDLE pHandle)
{
    PMDNS_OPERATION Operation;

    if (!pQueryRequest || !pHandle || pQueryRequest->Version != DNS_QUERY_REQUEST_VERSION1 || !pQueryRequest->Query ||
        !pQueryRequest->pQueryCallback || pQueryRequest->QueryOptions != DNS_QUERY_STANDARD ||
        !MdnsIsLocalName(pQueryRequest->Query))
        return ERROR_INVALID_PARAMETER;
    Operation = MdnsCreate(MdnsQuery, pQueryRequest->InterfaceIndex, pQueryRequest->Query, pQueryRequest->QueryType,
                           pQueryRequest->pQueryContext);
    if (!Operation)
        return ERROR_OUTOFMEMORY;
    Operation->Callback.Query = pQueryRequest->pQueryCallback;
    Operation->Handle = pHandle;
    RtlZeroMemory(pHandle, sizeof(*pHandle));
    wcscpy(pHandle->nameBuf, pQueryRequest->Query);
    pHandle->wType = pQueryRequest->QueryType;
    return MdnsSubmit(Operation, &pHandle->pSubscription);
}

DNS_STATUS
WINAPI
DnsStopMulticastQuery(PMDNS_QUERY_HANDLE pHandle)
{
    PMDNS_OPERATION Found = NULL;
    PLIST_ENTRY Entry;
    BOOL Wait = FALSE;

    if (!pHandle || !pHandle->pSubscription)
        return ERROR_INVALID_PARAMETER;
    RtlAcquireSRWLockExclusive(&MdnsLock);
    for (Entry = MdnsOperations.Flink; Entry != &MdnsOperations; Entry = Entry->Flink)
    {
        PMDNS_OPERATION Operation = CONTAINING_RECORD(Entry, MDNS_OPERATION, Link);

        if (Operation->Kind != MdnsQuery || Operation->Id != (ULONG_PTR)pHandle->pSubscription || Operation->Cancelled)
            continue;
        Found = Operation;
        InterlockedIncrement(&Found->References);
        Wait = MdnsThreadId != GetCurrentThreadId();
        if (Wait)
            Found->Stopped = CreateEventW(NULL, TRUE, FALSE, NULL);
        Found->Cancelled = TRUE;
        break;
    }
    RtlReleaseSRWLockExclusive(&MdnsLock);
    if (!Found)
        return ERROR_INVALID_PARAMETER;
    MdnsWakeThread();
    /* The caller can free the handle afterwards, so no callback may still use it. */
    if (Wait && Found->Stopped)
        WaitForSingleObject(Found->Stopped, INFINITE);
    MdnsRelease(Found);
    pHandle->pSubscription = NULL;
    return ERROR_SUCCESS;
}
