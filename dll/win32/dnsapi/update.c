/*
 * PROJECT:     LiberNT DNS API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Changing records on a DNS server with dynamic updates (RFC 2136)
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

#include <winreg.h>
#include <winsock2.h>
#include <ws2tcpip.h>

#define NDEBUG
#include <debug.h>

#include "resolver_net.h"
#include "resolver_override.h"
#include "update.h"

#define UPDATE_PORT 53
#define UPDATE_UDP_SIZE 512
#define UPDATE_TRIES 3
#define UPDATE_FIRST_TIMEOUT 2000
#define UPDATE_TCP_TIMEOUT 10000
#define UPDATE_MAX_ADDRESSES 8

typedef struct _UPDATE_TARGET
{
    RESOLVER_OVERRIDE Override;
    WCHAR Zone[DNS_MAX_NAME_BUFFER_LENGTH];
    SOCKADDR_INET Addresses[UPDATE_MAX_ADDRESSES];
    ULONG AddressCount;
} UPDATE_TARGET, *PUPDATE_TARGET;

static
DNS_STATUS
UpdateLookup(PUPDATE_TARGET Target, PCWSTR Name, WORD Type, PDNS_RECORDW *Records)
{
    *Records = NULL;
    if (Target->Override.ServerCount)
        return DnsIntResolveWith(Name, Type, DNS_QUERY_BYPASS_CACHE, &Target->Override, Records);
    return DnsQuery_W(Name, Type, DNS_QUERY_BYPASS_CACHE, NULL, (PDNS_RECORD *)Records, NULL);
}

static
VOID
UpdateAddAddresses(PUPDATE_TARGET Target, PCWSTR Server, WORD Type)
{
    PDNS_RECORDW Records, Record;
    SOCKADDR_INET *Address;

    if (UpdateLookup(Target, Server, Type, &Records) != ERROR_SUCCESS)
        return;
    for (Record = Records; Record && Target->AddressCount < UPDATE_MAX_ADDRESSES; Record = Record->pNext)
    {
        if (Record->wType != Type)
            continue;
        Address = &Target->Addresses[Target->AddressCount++];
        RtlZeroMemory(Address, sizeof(*Address));
        Address->Ipv4.sin_port = htons(UPDATE_PORT);
        if (Type == DNS_TYPE_A)
        {
            Address->si_family = AF_INET;
            Address->Ipv4.sin_addr.s_addr = Record->Data.A.IpAddress;
        }
        else
        {
            Address->si_family = AF_INET6;
            RtlCopyMemory(&Address->Ipv6.sin6_addr, &Record->Data.AAAA.Ip6Address, sizeof(IN6_ADDR));
        }
    }
    DnsIntFreeRecordList((PDNS_RECORD)Records);
}

static
BOOL
UpdateAllowsTopLevel(const UPDATE_TARGET *Target)
{
    DWORD Value = 0, Size = sizeof(Value);

    if (Target->Override.ServerCount)
        return TRUE;
    return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\DNSClient",
                        L"UpdateTopLevelDomainZones", RRF_RT_REG_DWORD, NULL, &Value, &Size) == ERROR_SUCCESS && Value;
}

static
DNS_STATUS
UpdateFindZone(PUPDATE_TARGET Target, PCWSTR Name)
{
    DNS_STATUS Status = DNS_ERROR_RCODE_NAME_ERROR;
    PDNS_RECORDW Records, Record;
    BOOL Found = FALSE, TopLevel = UpdateAllowsTopLevel(Target);

    for (; Name && *Name && !Found; Name = wcschr(Name, L'.'), Name = Name ? Name + 1 : NULL)
    {
        PCWSTR Dot = wcschr(Name, L'.');

        /* The servers of top-level domains take no updates, unless a policy says that it is a local zone. */
        if (!TopLevel && (!Dot || !Dot[1]))
            break;
        Status = UpdateLookup(Target, Name, DNS_TYPE_SOA, &Records);
        for (Record = Status == ERROR_SUCCESS ? Records : NULL; Record && !Found; Record = Record->pNext)
        {
            /* An alias can lead to the start of another zone. */
            if (Record->wType != DNS_TYPE_SOA || !DnsNameCompare_W(Record->pName, Name))
                continue;
            Found = TRUE;
            lstrcpynW(Target->Zone, Name, ARRAYSIZE(Target->Zone));
            if (!Target->Override.ServerCount)
            {
                UpdateAddAddresses(Target, Record->Data.SOA.pNamePrimaryServer, DNS_TYPE_A);
                UpdateAddAddresses(Target, Record->Data.SOA.pNamePrimaryServer, DNS_TYPE_AAAA);
            }
        }
        DnsIntFreeRecordList((PDNS_RECORD)Records);
        if (Status != ERROR_SUCCESS && Status != DNS_ERROR_RCODE_NAME_ERROR && Status != DNS_INFO_NO_RECORDS)
            return Status;
    }
    if (!Found)
        return Status == ERROR_SUCCESS ? DNS_INFO_NO_RECORDS : Status;
    return Target->AddressCount ? ERROR_SUCCESS : DNS_ERROR_NO_DNS_SERVERS;
}

static
INT
UpdateAddressLength(const SOCKADDR_INET *Address)
{
    return Address->si_family == AF_INET ? sizeof(Address->Ipv4) : sizeof(Address->Ipv6);
}

static
DNS_STATUS
UpdateSendUdp(const SOCKADDR_INET *Address, const UPDATE_WRITER *Writer)
{
    SOCKET Socket = socket(Address->si_family, SOCK_DGRAM, IPPROTO_UDP);
    DNS_STATUS Status = ERROR_TIMEOUT;
    UCHAR Reply[UPDATE_UDP_SIZE];
    ULONGLONG Deadline, Now;
    ULONG Try;

    if (Socket == INVALID_SOCKET)
        return WSAGetLastError();
    DnsIntBindRandomPort(Socket, Address->si_family);
    if (connect(Socket, (const SOCKADDR *)Address, UpdateAddressLength(Address)))
    {
        Status = WSAGetLastError();
        closesocket(Socket);
        return Status;
    }
    for (Try = 0; Try < UPDATE_TRIES; Try++)
    {
        if (send(Socket, (const char *)Writer->Data, Writer->Length, 0) != Writer->Length)
            break;
        Deadline = GetTickCount64() + ((ULONGLONG)UPDATE_FIRST_TIMEOUT << Try);
        while ((Now = GetTickCount64()) < Deadline)
        {
            struct timeval Time = { (LONG)((Deadline - Now) / 1000), (LONG)((Deadline - Now) % 1000) * 1000 };
            fd_set Readable;
            INT Length;

            FD_ZERO(&Readable);
            FD_SET(Socket, &Readable);
            if (select(0, &Readable, NULL, NULL, &Time) <= 0)
                break;
            Length = recv(Socket, (char *)Reply, sizeof(Reply), 0);
            if (Length == SOCKET_ERROR)
            {
                if (WSAGetLastError() != WSAEMSGSIZE)
                    goto Exit;
                Length = sizeof(Reply);
            }
            if (UpdateReadReply(Reply, Length, Writer, &Status))
                goto Exit;
        }
    }

Exit:
    closesocket(Socket);
    return Status;
}

static
BOOL
UpdateReceiveExact(SOCKET Socket, PUCHAR Buffer, INT Length)
{
    INT Got;

    while (Length > 0)
    {
        Got = recv(Socket, (char *)Buffer, Length, 0);
        if (Got <= 0)
            return FALSE;
        Buffer += Got;
        Length -= Got;
    }
    return TRUE;
}

static
DNS_STATUS
UpdateSendTcp(const SOCKADDR_INET *Address, const UPDATE_WRITER *Writer)
{
    SOCKET Socket = socket(Address->si_family, SOCK_STREAM, IPPROTO_TCP);
    UCHAR Prefix[2] = { (UCHAR)(Writer->Length >> 8), (UCHAR)Writer->Length };
    DWORD Timeout = UPDATE_TCP_TIMEOUT;
    DNS_STATUS Status = ERROR_TIMEOUT;
    UCHAR Reply[UPDATE_UDP_SIZE];
    INT Length;

    if (Socket == INVALID_SOCKET)
        return WSAGetLastError();
    setsockopt(Socket, SOL_SOCKET, SO_RCVTIMEO, (const char *)&Timeout, sizeof(Timeout));
    setsockopt(Socket, SOL_SOCKET, SO_SNDTIMEO, (const char *)&Timeout, sizeof(Timeout));
    if (!connect(Socket, (const SOCKADDR *)Address, UpdateAddressLength(Address)) &&
        send(Socket, (const char *)Prefix, sizeof(Prefix), 0) == sizeof(Prefix) &&
        send(Socket, (const char *)Writer->Data, Writer->Length, 0) == Writer->Length &&
        UpdateReceiveExact(Socket, Prefix, sizeof(Prefix)))
    {
        /* The status and the zone are at the start, so the rest of a long reply is not needed. */
        Length = min((Prefix[0] << 8) | Prefix[1], (INT)sizeof(Reply));
        if (UpdateReceiveExact(Socket, Reply, Length) && !UpdateReadReply(Reply, Length, Writer, &Status))
            Status = DNS_ERROR_BAD_PACKET;
    }
    closesocket(Socket);
    return Status;
}

static
DNS_STATUS
UpdateSend(PUPDATE_TARGET Target, const UPDATE_WRITER *Writer)
{
    DNS_STATUS Status = ERROR_TIMEOUT;
    ULONG i;

    for (i = 0; i < Target->AddressCount; i++)
    {
        if (Writer->Length > UPDATE_UDP_SIZE)
            Status = UpdateSendTcp(&Target->Addresses[i], Writer);
        else
            Status = UpdateSendUdp(&Target->Addresses[i], Writer);
        /* An answer decides; only a silent server is a reason to ask the next one. */
        if (Status == ERROR_SUCCESS ||
            (Status > DNS_ERROR_RESPONSE_CODES_BASE && Status < DNS_ERROR_RESPONSE_CODES_BASE + 16))
            break;
    }
    return Status;
}

static
BOOL
UpdateSameNames(PCWSTR Name, const DNS_RECORDW *Records, WORD Type)
{
    for (; Records; Records = Records->pNext)
    {
        if (!Records->pName || !DnsNameCompare_W(Records->pName, Name) || (Type && Records->wType != Type))
            return FALSE;
    }
    return TRUE;
}

static
DNS_STATUS
UpdateRecords(PDNS_RECORDW Add, PDNS_RECORDW Delete, PCWSTR DeleteName, WORD DeleteType, DWORD Options, PIP4_ARRAY Servers)
{
    PCWSTR Name = DeleteName ? DeleteName : Delete ? Delete->pName : Add ? Add->pName : NULL;
    DNS_STATUS Status = ERROR_SUCCESS;
    PUPDATE_TARGET Target = NULL;
    PDNS_RECORDW Record;
    UPDATE_WRITER Writer;
    PUCHAR Buffer = NULL;
    BOOL Fits = TRUE;
    WSADATA Data;
    WORD Id;
    DWORD i;

    if (!Name || !*Name || !UpdateSameNames(Name, Add, DeleteType) || !UpdateSameNames(Name, Delete, 0))
        return ERROR_INVALID_PARAMETER;
    /* TODO: secure updates (RFC 3645) */
    if (Options & DNS_UPDATE_SECURITY_ONLY)
        return ERROR_NOT_SUPPORTED;
    if (WSAStartup(MAKEWORD(2, 2), &Data))
        return DNS_ERROR_NO_TCPIP;

    Target = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Target));
    Buffer = RtlAllocateHeap(RtlGetProcessHeap(), 0, UPDATE_MAX_MESSAGE);
    if (!Target || !Buffer)
    {
        Status = ERROR_OUTOFMEMORY;
        goto Exit;
    }
    for (i = 0; Servers && i < Servers->AddrCount && i < UPDATE_MAX_ADDRESSES; i++)
    {
        Target->Addresses[i].Ipv4.sin_family = AF_INET;
        Target->Addresses[i].Ipv4.sin_port = htons(UPDATE_PORT);
        Target->Addresses[i].Ipv4.sin_addr.s_addr = Servers->AddrArray[i];
        Target->Override.Servers[i] = Target->Addresses[i];
        Target->Override.ServerCount = Target->AddressCount = i + 1;
    }

    Status = UpdateFindZone(Target, Name);
    if (Status != ERROR_SUCCESS)
        goto Exit;

    if (!DnsIntRandomId(&Id))
    {
        Status = ERROR_INTERNAL_ERROR;
        goto Exit;
    }
    Fits = UpdateBegin(&Writer, Buffer, Id, Target->Zone);
    if (Fits && DeleteName)
        Fits = UpdateDeleteSet(&Writer, DeleteName, DeleteType);
    for (Record = Delete; Record && Fits; Record = Record->pNext)
        Fits = UpdateDeleteRecord(&Writer, Record);
    for (Record = Add; Record && Fits; Record = Record->pNext)
        Fits = UpdateAddRecord(&Writer, Record);
    if (!Fits)
    {
        Status = DNS_ERROR_INVALID_DATA;
        goto Exit;
    }
    UpdateFinish(&Writer);
    Status = UpdateSend(Target, &Writer);

Exit:
    if (Buffer)
        RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);
    if (Target)
        RtlFreeHeap(RtlGetProcessHeap(), 0, Target);
    WSACleanup();
    return Status;
}

static
DNS_STATUS
UpdateModify(PDNS_RECORD Add, PDNS_RECORD Delete, DWORD Options, PIP4_ARRAY Servers, DNS_CHARSET CharSet)
{
    PDNS_RECORD WideAdd = NULL, WideDelete = NULL;
    DNS_STATUS Status = ERROR_OUTOFMEMORY;

    if (!Add && !Delete)
        return ERROR_INVALID_PARAMETER;
    if (Add)
        WideAdd = DnsRecordSetCopyEx(Add, CharSet, DnsCharSetUnicode);
    if (Delete)
        WideDelete = DnsRecordSetCopyEx(Delete, CharSet, DnsCharSetUnicode);
    if ((WideAdd || !Add) && (WideDelete || !Delete))
        Status = UpdateRecords((PDNS_RECORDW)WideAdd, (PDNS_RECORDW)WideDelete, NULL, 0, Options, Servers);
    DnsIntFreeRecordList(WideAdd);
    DnsIntFreeRecordList(WideDelete);
    return Status;
}

static
DNS_STATUS
UpdateReplace(PDNS_RECORD Set, DWORD Options, PIP4_ARRAY Servers, DNS_CHARSET CharSet)
{
    DNS_STATUS Status = ERROR_OUTOFMEMORY;
    PDNS_RECORD Wide = NULL;
    PWSTR Name;

    if (!Set || !Set->pName)
        return ERROR_INVALID_PARAMETER;
    if (CharSet == DnsCharSetUnicode)
        Name = dns_strdup_w((PCWSTR)Set->pName);
    else if (CharSet == DnsCharSetUtf8)
        Name = dns_strdup_uw((PCSTR)Set->pName);
    else
        Name = dns_strdup_aw((PCSTR)Set->pName);
    /* A record without data only deletes the set. */
    if (Set->wDataLength)
        Wide = DnsRecordSetCopyEx(Set, CharSet, DnsCharSetUnicode);
    if (Name && (Wide || !Set->wDataLength))
        Status = UpdateRecords((PDNS_RECORDW)Wide, NULL, Name, Set->wType, Options, Servers);
    DnsIntFreeRecordList(Wide);
    if (Name)
        HeapFree(GetProcessHeap(), 0, Name);
    return Status;
}

DNS_STATUS
WINAPI
DnsModifyRecordsInSet_A(PDNS_RECORD pAddRecords, PDNS_RECORD pDeleteRecords, DWORD Options, HANDLE hCredentials,
                        PIP4_ARRAY pExtraList, PVOID pReserved)
{
    return UpdateModify(pAddRecords, pDeleteRecords, Options, pExtraList, DnsCharSetAnsi);
}

DNS_STATUS
WINAPI
DnsModifyRecordsInSet_UTF8(PDNS_RECORD pAddRecords, PDNS_RECORD pDeleteRecords, DWORD Options, HANDLE hCredentials,
                           PIP4_ARRAY pExtraList, PVOID pReserved)
{
    return UpdateModify(pAddRecords, pDeleteRecords, Options, pExtraList, DnsCharSetUtf8);
}

DNS_STATUS
WINAPI
DnsModifyRecordsInSet_W(PDNS_RECORD pAddRecords, PDNS_RECORD pDeleteRecords, DWORD Options, HANDLE hCredentials,
                        PIP4_ARRAY pExtraList, PVOID pReserved)
{
    return UpdateModify(pAddRecords, pDeleteRecords, Options, pExtraList, DnsCharSetUnicode);
}

DNS_STATUS
WINAPI
DnsReplaceRecordSetA(PDNS_RECORD pReplaceSet, DWORD Options, HANDLE hContext, PIP4_ARRAY pExtraInfo, PVOID pReserved)
{
    return UpdateReplace(pReplaceSet, Options, pExtraInfo, DnsCharSetAnsi);
}

DNS_STATUS
WINAPI
DnsReplaceRecordSetUTF8(PDNS_RECORD pReplaceSet, DWORD Options, HANDLE hContext, PIP4_ARRAY pExtraInfo, PVOID pReserved)
{
    return UpdateReplace(pReplaceSet, Options, pExtraInfo, DnsCharSetUtf8);
}

DNS_STATUS
WINAPI
DnsReplaceRecordSetW(PDNS_RECORD pReplaceSet, DWORD Options, HANDLE hContext, PIP4_ARRAY pExtraInfo, PVOID pReserved)
{
    return UpdateReplace(pReplaceSet, Options, pExtraInfo, DnsCharSetUnicode);
}
