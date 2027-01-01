/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test DNS message writing, record extraction and service instances
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "dll/win32/dnsapi/precomp.h"
#undef RtlGetProcessHeap
#define RtlGetProcessHeap() NULL
static PWSTR wcstok_s(PWSTR text, PCWSTR delimiters, PWSTR *context);
#include "dll/win32/dnsapi/resolver.c"
#include "dll/win32/dnsapi/message.c"
#include "dll/win32/dnsapi/service.c"
#include "dll/win32/dnsapi/query.c"
#include <hostcheck.h>
#include <string.h>

static int Outstanding;
static int FailAfter = -1;

static PWSTR wcstok_s(PWSTR text, PCWSTR delimiters, PWSTR *context)
{
    return NULL;
}

void *NTAPI RtlAllocateHeap(void *heap, DWORD flags, SIZE_T size)
{
    if (FailAfter >= 0 && FailAfter-- == 0)
        return NULL;
    Outstanding++;
    return calloc(1, size ? size : 1);
}

LOGICAL NTAPI RtlFreeHeap(void *heap, DWORD flags, void *p)
{
    if (p)
        Outstanding--;
    free(p);
    return TRUE;
}

HANDLE WINAPI GetProcessHeap(void)
{
    return NULL;
}

LPVOID WINAPI HeapAlloc(HANDLE heap, DWORD flags, SIZE_T size)
{
    return RtlAllocateHeap(heap, flags, size);
}

int WINAPI lstrlenW(LPCWSTR text)
{
    return (int)wcslen(text);
}

LPWSTR WINAPI lstrcpyW(LPWSTR target, LPCWSTR source)
{
    return wcscpy(target, source);
}

INT WINAPI WideCharToMultiByte(UINT page, DWORD flags, LPCWSTR text, INT count, LPSTR out, INT size, LPCSTR def, LPBOOL used)
{
    INT i, length = count < 0 ? (INT)wcslen(text) + 1 : count;

    if (!size)
        return length;
    if (length > size)
        return 0;
    for (i = 0; i < length; i++)
        out[i] = (CHAR)text[i];
    return length;
}

INT WINAPI MultiByteToWideChar(UINT page, DWORD flags, LPCSTR text, INT count, LPWSTR out, INT size)
{
    INT i, length = count < 0 ? (INT)strlen(text) + 1 : count;

    if (!size)
        return length;
    if (length > size)
        return 0;
    for (i = 0; i < length; i++)
        out[i] = (UCHAR)text[i];
    return length;
}

#define HEAD(Answers, Authority) 0x34, 0x12, 0x81, 0x80, 1, 0, Answers, 0, Authority, 0, 0, 0
#define QUESTION 1, 'a', 2, 'b', 'c', 0, 0, 1, 0, 1
#define RECORD(Type, Length) 0xC0, 12, 0, Type, 0, 1, 0, 0, 1, 2, 0, Length

static DNS_STATUS Extract(const UCHAR *bytes, WORD length, PDNS_RECORDW *records)
{
    static union { DNS_MESSAGE_BUFFER Buffer; UCHAR Bytes[512]; } message;

    memset(&message, 0xCC, sizeof(message));
    memcpy(message.Bytes, bytes, length);
    return DnsExtractRecordsFromMessage_W(&message.Buffer, length, (PDNS_RECORD *)records);
}

static void TestWriteQuestion(void)
{
    static const UCHAR body[] = { 3, 'w', 'w', 'w', 2, 'a', 'b', 0, 0, 28, 0, 1 };
    union { DNS_MESSAGE_BUFFER Buffer; UCHAR Bytes[1472]; } message;
    char label[70];
    DWORD size = 5;

    memset(&message, 0xCC, sizeof(message));
    HOST_CHECK(!DnsWriteQuestionToBuffer_W(&message.Buffer, &size, L"www.ab", DNS_TYPE_AAAA, 0x1234, TRUE));
    /* Windows asks for 1472 bytes, not for the length of this question, and refuses a buffer of 300 bytes */
    HOST_CHECK(size == 1472);
    size = 300;
    HOST_CHECK(!DnsWriteQuestionToBuffer_W(&message.Buffer, &size, L"www.ab", DNS_TYPE_AAAA, 0x1234, TRUE));
    HOST_CHECK(size == 1472);
    HOST_CHECK(message.Bytes[0] == 0xCC && message.Bytes[12] == 0xCC);
    size = sizeof(message);
    HOST_CHECK(DnsWriteQuestionToBuffer_W(&message.Buffer, &size, L"www.ab.", DNS_TYPE_AAAA, 0x1234, TRUE));
    HOST_CHECK(size == 12 + sizeof(body));
    HOST_CHECK(message.Buffer.MessageHead.Xid == 0x1234 && message.Buffer.MessageHead.QuestionCount == 1);
    HOST_CHECK(message.Buffer.MessageHead.RecursionDesired && !message.Buffer.MessageHead.IsResponse);
    HOST_CHECK(!message.Buffer.MessageHead.AnswerCount && !message.Buffer.MessageHead.AdditionalCount);
    HOST_CHECK(!memcmp(message.Buffer.MessageBody, body, sizeof(body)));
    HOST_CHECK(message.Bytes[size] == 0xCC);

    size = sizeof(message);
    HOST_CHECK(DnsWriteQuestionToBuffer_UTF8(&message.Buffer, &size, ".", DNS_TYPE_NS, 1, FALSE));
    HOST_CHECK(size == 17 && !message.Buffer.MessageHead.RecursionDesired);
    memset(label, 'x', sizeof(label));
    label[64] = 0;
    size = sizeof(message);
    HOST_CHECK(!DnsWriteQuestionToBuffer_UTF8(&message.Buffer, &size, label, DNS_TYPE_A, 1, TRUE));
    label[63] = 0;
    size = sizeof(message);
    HOST_CHECK(DnsWriteQuestionToBuffer_UTF8(&message.Buffer, &size, label, DNS_TYPE_A, 1, TRUE));
    size = sizeof(message);
    HOST_CHECK(!DnsWriteQuestionToBuffer_UTF8(&message.Buffer, &size, "a..b", DNS_TYPE_A, 1, TRUE));
}

static void TestExtract(void)
{
    static const UCHAR good[] = { HEAD(5, 1), QUESTION,
        RECORD(1, 4), 10, 0, 0, 7,
        RECORD(15, 6), 0, 5, 1, 'm', 0xC0, 14,
        RECORD(13, 5), 1, 'P', 2, 'O', 'S',
        RECORD(43, 6), 1, 2, 8, 2, 0xAA, 0xBB,
        RECORD(99, 3), 9, 8, 7,
        RECORD(2, 1), 0 };
    static const UCHAR rrsig[] = { HEAD(1, 0), QUESTION, RECORD(46, 21), 0, 1, 8, 2, 0, 0, 0, 9, 0, 0, 0, 5, 0, 0, 0, 4, 1, 1, 0, 0x55, 0x66 };
    static const UCHAR loop[] = { HEAD(1, 0), 0xC0, 12, 0, 1, 0, 1 };
    static const UCHAR question[] = { 0x34, 0x12, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, QUESTION };
    static const UCHAR nxdomain[] = { 0x34, 0x12, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, QUESTION };
    UCHAR copy[sizeof(nxdomain)];
    PDNS_RECORDW records = NULL, r;
    BOOL flat;
    WORD length;
    int before = Outstanding, i;

    HOST_CHECK(Extract(good, sizeof(good), &records) == ERROR_SUCCESS);
    r = records;
    HOST_CHECK(r && r->wType == DNS_TYPE_A && !wcscmp(r->pName, L"a.bc") && r->dwTtl == 258);
    HOST_CHECK(r->Flags.S.Section == DnsSectionAnswer && r->Flags.S.CharSet == DnsCharSetUnicode);
    HOST_CHECK(!memcmp(&r->Data.A.IpAddress, "\x0a\0\0\x07", 4));
    HOST_CHECK(DnsIsFlatRecord((PDNS_RECORD)r, 0, &flat) == ERROR_SUCCESS && !flat);
    r = r->pNext;
    HOST_CHECK(r && r->wType == DNS_TYPE_MX && r->Data.MX.wPreference == 5 && !wcscmp(r->Data.MX.pNameExchange, L"m.bc"));
    r = r->pNext;
    HOST_CHECK(r && r->wType == DNS_TYPE_HINFO && r->Data.HINFO.dwStringCount == 2 && !wcscmp(r->Data.HINFO.pStringArray[1], L"OS"));
    r = r->pNext;
    HOST_CHECK(r && r->wType == DNS_TYPE_DS && ((DNS_DS_DATA *)&r->Data)->wKeyTag == 258 &&
               ((DNS_DS_DATA *)&r->Data)->wDigestLength == 2 && ((DNS_DS_DATA *)&r->Data)->Digest[1] == 0xBB);
    r = r->pNext;
    HOST_CHECK(r && r->wType == 99 && r->Data.Null.dwByteCount == 3 && r->Data.Null.Data[2] == 7);
    HOST_CHECK(DnsIsFlatRecord((PDNS_RECORD)r, 0, &flat) == ERROR_SUCCESS && flat);
    r = r->pNext;
    HOST_CHECK(r && r->wType == DNS_TYPE_NS && !wcscmp(r->Data.NS.pNameHost, L".") && r->Flags.S.Section == DnsSectionAuthority);
    HOST_CHECK(!r->pNext);
    DnsIntFreeRecordList((PDNS_RECORD)records);
    HOST_CHECK(Outstanding == before);

    HOST_CHECK(Extract(rrsig, sizeof(rrsig), &records) == ERROR_SUCCESS);
    HOST_CHECK(records->Data.SIG.wKeyTag == 257 && records->Data.SIG.dwTimeSigned == 4 && !wcscmp(records->Data.SIG.pNameSigner, L"."));
    HOST_CHECK(records->Data.SIG.Signature[1] == 0x66 && records->wDataLength == FIELD_OFFSET(DNS_SIG_DATAW, Signature[2]));
    DnsIntFreeRecordList((PDNS_RECORD)records);
    HOST_CHECK(Outstanding == before);

    records = (PDNS_RECORDW)&flat;
    for (length = 0; length < sizeof(good); length++)
    {
        DNS_STATUS expected = length < 12 ? ERROR_INVALID_PARAMETER : DNS_ERROR_BAD_PACKET;

        HOST_CHECK(Extract(good, length, &records) == expected);
    }
    HOST_CHECK(Extract(loop, sizeof(loop), &records) == DNS_ERROR_BAD_PACKET);
    HOST_CHECK(Extract(question, sizeof(question), &records) == DNS_ERROR_BAD_PACKET);
    HOST_CHECK(Extract(nxdomain, sizeof(nxdomain), &records) == DNS_ERROR_BAD_PACKET);
    memcpy(copy, nxdomain, sizeof(copy));
    copy[2] |= 0x80;
    copy[3] = 3;
    HOST_CHECK(Extract(copy, sizeof(copy), &records) == DNS_ERROR_RCODE_NAME_ERROR);
    HOST_CHECK(records == (PDNS_RECORDW)&flat && Outstanding == before);

    for (i = 0; i < 17; i++)
    {
        FailAfter = i;
        if (Extract(good, sizeof(good), &records) == ERROR_SUCCESS)
            DnsIntFreeRecordList((PDNS_RECORD)records);
        FailAfter = -1;
        HOST_CHECK(Outstanding == before);
    }
}

static void TestInstance(void)
{
    PCWSTR keys[2] = { L"path", L"flag" }, values[2] = { L"/", NULL };
    IP4_ADDRESS ip4 = 0x0100007F;
    IP6_ADDRESS ip6 = { { 1, 2, 3, 4 } };
    PDNS_SERVICE_INSTANCE first, copy;
    int before = Outstanding, i;

    HOST_CHECK(!DnsServiceConstructInstance(NULL, L"h.local", NULL, NULL, 1, 2, 3, 0, NULL, NULL));
    first = DnsServiceConstructInstance(L"x._http._tcp.local", L"h.local", &ip4, &ip6, 80, 2, 3, 2, keys, values);
    HOST_CHECK(first && first->wPort == 80 && first->wPriority == 2 && first->wWeight == 3 && !first->dwInterfaceIndex);
    first->dwInterfaceIndex = 9;
    copy = DnsServiceCopyInstance(first);
    HOST_CHECK(copy && copy->keys != first->keys && copy->ip4Address != first->ip4Address && copy->dwInterfaceIndex == 9);
    DnsServiceFreeInstance(first);
    HOST_CHECK(!wcscmp(copy->pszInstanceName, L"x._http._tcp.local") && !wcscmp(copy->pszHostName, L"h.local"));
    HOST_CHECK(*copy->ip4Address == ip4 && !memcmp(copy->ip6Address, &ip6, sizeof(ip6)));
    HOST_CHECK(copy->dwPropertyCount == 2 && !wcscmp(copy->keys[0], L"path") && !wcscmp(copy->values[0], L"/") && !copy->values[1]);
    DnsServiceFreeInstance(copy);
    HOST_CHECK(Outstanding == before);
    for (i = 0; i < 10; i++)
    {
        FailAfter = i;
        HOST_CHECK(!DnsServiceConstructInstance(L"x._http._tcp.local", L"h.local", &ip4, &ip6, 80, 2, 3, 2, keys, values));
        FailAfter = -1;
        HOST_CHECK(Outstanding == before);
    }
    DnsServiceFreeInstance(NULL);
}

static UCHAR Random;

BOOLEAN WINAPI RtlGenRandom(PVOID buffer, ULONG size)
{
    memset(buffer, Random, size);
    return Random != 0;
}

static void TestRandomId(void)
{
    WORD id = 0;

    HOST_CHECK(!DnsIntRandomId(&id));
    Random = 0x5A;
    HOST_CHECK(DnsIntRandomId(&id) && id == 0x5A5A);
}

static void TestOnLink(void)
{
    static DNS_LINK_PREFIXES links;
    SOCKADDR_INET address = { 0 }, from = { 0 };
    PUCHAR local = (PUCHAR)&address.Ipv4.sin_addr, sender = (PUCHAR)&from.Ipv4.sin_addr;
    int i;

    address.si_family = from.si_family = AF_INET;
    local[0] = sender[0] = 10;
    local[2] = 0x15;
    sender[2] = 0x1F;
    HOST_CHECK(!DnsIntIsOnLink(&links, 0, &from));
    DnsIntAddLinkPrefix(&links, 3, (SOCKADDR *)&address, 20);
    HOST_CHECK(DnsIntIsOnLink(&links, 0, &from) && DnsIntIsOnLink(&links, 3, &from) && !DnsIntIsOnLink(&links, 4, &from));
    sender[2] = 0x20;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from));
    links.Prefixes[0].Length = 0;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from) && DnsIntIsOnLink(&links, 3, &address));
    links.Prefixes[0].Length = 33;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from) && DnsIntIsOnLink(&links, 3, &address));
    links.Prefixes[0].Length = 32;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from) && DnsIntIsOnLink(&links, 3, &address));

    memset(&address, 0, sizeof(address));
    memset(&from, 0, sizeof(from));
    address.si_family = from.si_family = AF_INET6;
    local = (PUCHAR)&address.Ipv6.sin6_addr;
    sender = (PUCHAR)&from.Ipv6.sin6_addr;
    local[0] = sender[0] = 0x20;
    local[7] = sender[7] = 1;
    sender[15] = 9;
    HOST_CHECK(!DnsIntIsOnLink(&links, 0, &from));
    DnsIntAddLinkPrefix(&links, 3, (SOCKADDR *)&address, 64);
    HOST_CHECK(DnsIntIsOnLink(&links, 3, &from) && !DnsIntIsOnLink(&links, 4, &from));
    sender[7] = 2;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from));
    sender[0] = 0xFE;
    sender[1] = 0xBF;
    from.Ipv6.sin6_scope_id = 3;
    HOST_CHECK(DnsIntIsOnLink(&links, 0, &from) && DnsIntIsOnLink(&links, 3, &from) && !DnsIntIsOnLink(&links, 4, &from));
    sender[1] = 0xC0;
    HOST_CHECK(!DnsIntIsOnLink(&links, 3, &from));

    for (i = 0; i < DNS_MAX_LINK_PREFIXES + 2; i++)
        DnsIntAddLinkPrefix(&links, 3, (SOCKADDR *)&address, 64);
    HOST_CHECK(links.Count == DNS_MAX_LINK_PREFIXES);
}

static void TestFindServer(void)
{
    static RESOLVER_CONFIG config;
    SOCKADDR_INET from;

    config.ServerCount = 3;
    config.Servers[0].Address.si_family = config.Servers[1].Address.si_family = config.Servers[2].Address.si_family = AF_INET;
    config.Servers[0].Address.Ipv4.sin_port = config.Servers[1].Address.Ipv4.sin_port = config.Servers[2].Address.Ipv4.sin_port = 53;
    config.Servers[2].Address.Ipv4.sin_addr.s_addr = 7;
    from = config.Servers[1].Address;
    HOST_CHECK(ResolverFindServer(&config, &from) == -1);
    config.Servers[1].Sent = TRUE;
    HOST_CHECK(ResolverFindServer(&config, &from) == 1);
    config.Servers[0].Sent = TRUE;
    HOST_CHECK(ResolverFindServer(&config, &from) == 0);
    config.Servers[0].Answered = TRUE;
    HOST_CHECK(ResolverFindServer(&config, &from) == 1);
    config.Servers[1].Failed = TRUE;
    HOST_CHECK(ResolverFindServer(&config, &from) == 0);
    from.Ipv4.sin_port = 54;
    HOST_CHECK(ResolverFindServer(&config, &from) == -1);
    HOST_CHECK(ResolverFindServer(&config, &config.Servers[2].Address) == -1);
}

static void ParseReply(const UCHAR *packet, INT length, WORD id, PCWSTR name, WORD type, PRESOLVER_REPLY reply)
{
    UCHAR query[300];
    INT size = ResolverBuildQuery(wcscmp(name, L".") ? name : L"", type, id, TRUE, query, sizeof(query));

    HOST_CHECK(size > 0);
    ResolverParseReply(packet, length, query, size, name, type, reply);
}

static void TestReply(void)
{
    static const UCHAR root[] = { HEAD(1, 0), 0, 0, 2, 0, 1, 0, 0, 2, 0, 1, 0, 0, 0, 9, 0, 4, 2, 'n', 's', 0 };
    static const UCHAR alias[] = { HEAD(2, 0), 0, 0, 1, 0, 1, 0, 0, 5, 0, 1, 0, 0, 0, 9, 0, 3, 1, 'a', 0,
        1, 'a', 0, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 10, 0, 0, 7 };
    static const UCHAR missing[] = { 0x34, 0x12, 0x81, 0x83, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1 };
    UCHAR packet[64];
    RESOLVER_REPLY reply;
    int before = Outstanding;

#define NETWORK(Bytes) (memcpy(packet, Bytes, sizeof(Bytes)), packet[4] = packet[6] = 0, packet[5] = 1, packet[7] = Bytes[6], (INT)sizeof(Bytes))
    ParseReply(packet, NETWORK(root), 0x3412, L"", DNS_TYPE_NS, &reply);
    HOST_CHECK(reply.Final && reply.Status == ERROR_SUCCESS && reply.Records && !wcscmp(reply.Records->Data.NS.pNameHost, L"ns"));
    DnsIntFreeRecordList((PDNS_RECORD)reply.Records);
    ParseReply(packet, NETWORK(root), 0x3412, L".", DNS_TYPE_NS, &reply);
    HOST_CHECK(reply.Final && reply.Status == ERROR_SUCCESS && reply.Records && !wcscmp(reply.Records->pName, L"."));
    DnsIntFreeRecordList((PDNS_RECORD)reply.Records);
    ParseReply(packet, NETWORK(alias), 0x3412, L"", DNS_TYPE_A, &reply);
    HOST_CHECK(reply.Final && reply.Records && reply.Records->wType == DNS_TYPE_CNAME && reply.Records->pNext);
    DnsIntFreeRecordList((PDNS_RECORD)reply.Records);
    ParseReply(packet, NETWORK(missing), 0x3412, L"", DNS_TYPE_NS, &reply);
    HOST_CHECK(reply.Final && reply.Status == DNS_ERROR_RCODE_NAME_ERROR && !reply.Records);

    ParseReply(packet, NETWORK(root), 0x3413, L"", DNS_TYPE_NS, &reply);
    HOST_CHECK(!reply.Final && reply.Status == ERROR_SUCCESS && !reply.Records);
    ParseReply(packet, NETWORK(root), 0x3412, L"", DNS_TYPE_A, &reply);
    HOST_CHECK(!reply.Final && reply.Status == ERROR_SUCCESS && !reply.Records);
    ParseReply(packet, NETWORK(root), 0x3412, L"ns", DNS_TYPE_NS, &reply);
    HOST_CHECK(!reply.Final && reply.Status == ERROR_SUCCESS && !reply.Records);
    NETWORK(root);
    packet[16] = 3;
    ParseReply(packet, sizeof(root), 0x3412, L"", DNS_TYPE_NS, &reply);
    HOST_CHECK(!reply.Final && reply.Status == ERROR_SUCCESS && !reply.Records);
    NETWORK(root);
    packet[2] |= 0x28;
    ParseReply(packet, sizeof(root), 0x3412, L"", DNS_TYPE_NS, &reply);
    HOST_CHECK(!reply.Final && reply.Status == ERROR_SUCCESS && !reply.Records);
    HOST_CHECK(Outstanding == before);
}

int main(void)
{
    TestRandomId();
    TestOnLink();
    TestFindServer();
    TestReply();
    TestWriteQuestion();
    TestExtract();
    TestInstance();
    return HOST_CHECK_DONE();
}
