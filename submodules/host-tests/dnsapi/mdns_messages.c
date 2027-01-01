/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test multicast DNS messages and DNS-SD records
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "dll/win32/dnsapi/precomp.h"
#undef RtlGetProcessHeap
#define RtlGetProcessHeap() NULL
static PWSTR wcstok_s(PWSTR text, PCWSTR delimiters, PWSTR *context);
static int HostPrintNumber(PWSTR out, SIZE_T size, PCWSTR format, ULONG number);
static ULONG HostReadNumber(PCWSTR text);
#define swprintf HostPrintNumber
#define wcstoul(text, end, base) HostReadNumber(text)
#include "dll/win32/dnsapi/resolver.c"
#include "dll/win32/dnsapi/service.c"
#include "dll/win32/dnsapi/query.c"
#include "dll/win32/dnsapi/record.c"
#include "dll/win32/dnsapi/mdnsmsg.c"
#include <hostcheck.h>
#include <stdio.h>
#include <string.h>

static int Outstanding;
static int FailAfter = -1;

static PWSTR wcstok_s(PWSTR text, PCWSTR delimiters, PWSTR *context)
{
    return NULL;
}

static int HostPrintNumber(PWSTR out, SIZE_T size, PCWSTR format, ULONG number)
{
    char text[24];
    int i, length = snprintf(text, sizeof(text), " (%lu)", (unsigned long)number);

    HOST_CHECK(format[0] == L' ' && format[1] == L'(' && length < (int)size);
    for (i = 0; i <= length; i++)
        out[i] = text[i];
    return length;
}

static ULONG HostReadNumber(PCWSTR text)
{
    ULONG value = 0;

    while (*text >= L'0' && *text <= L'9')
        value = value * 10 + (*text++ - L'0');
    return value;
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


static PDNS_SERVICE_INSTANCE Create(PCWSTR name)
{
    PCWSTR keys[3] = { L"path", L"flag", L"empty" }, values[3] = { L"/a=b", NULL, L"" };
    IP4_ADDRESS ip4 = 0x0102000A;
    IP6_ADDRESS ip6 = { { 0xfe, 0x80, 3, 4 } };

    return DnsServiceConstructInstance(name, L"box.local", &ip4, &ip6, 8080, 1, 2, 3, keys, values);
}

static INT Announce(PDNS_SERVICE_INSTANCE instance, PMDNS_WRITER writer)
{
    PDNS_RECORDW records = MdnsServiceRecords(instance), r;
    INT count = 0;

    MdnsBegin(writer, 0, TRUE);
    for (r = records; r; r = r->pNext, count++)
        HOST_CHECK(MdnsAddRecord(writer, DnsSectionAnswer, r, r->dwTtl, r->wType != DNS_TYPE_PTR));
    MdnsFinish(writer);
    DnsIntFreeRecordList((PDNS_RECORD)records);
    return count;
}

static void TestNames(void)
{
    static const UCHAR dotted[] = { 5, 'A', '.', 'B', ' ', '1', 5, '_', 'h', 't', 't', 'p', 4, '_', 't', 'c', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0 };
    static const UCHAR sub[] = { 2, '_', 'p', 4, '_', 's', 'u', 'b', 2, '_', 'h', 4, '_', 't', 'c', 'p', 1, 'l', 0 };
    WCHAR label[100] = { 0 };
    MDNS_WRITER writer;
    PWSTR name;
    int i;

    HOST_CHECK(MdnsSameName(L"A.Local", L"a.local.") && !MdnsSameName(L"a.local", L"ab.local"));
    HOST_CHECK(!wcscmp(MdnsServiceType(L"A.B 1._http._tcp.local"), L"_http._tcp.local"));
    HOST_CHECK(!MdnsServiceType(L"_http._tcp.local") && !MdnsServiceType(L"host.local") && !MdnsServiceType(L"x._tcpx.local"));

    MdnsBegin(&writer, 7, FALSE);
    HOST_CHECK(MdnsAddQuestion(&writer, L"A.B 1._http._tcp.local", DNS_TYPE_SRV));
    MdnsFinish(&writer);
    HOST_CHECK(writer.Length == 12 + sizeof(dotted) + 4 && !memcmp(writer.Data + 12, dotted, sizeof(dotted)));
    HOST_CHECK(writer.Data[1] == 7 && !writer.Data[2] && writer.Data[5] == 1);
    MdnsBegin(&writer, 0, FALSE);
    HOST_CHECK(MdnsAddQuestion(&writer, L"_p._sub._h._tcp.l", DNS_TYPE_PTR) && !memcmp(writer.Data + 12, sub, sizeof(sub)));
    for (i = 0; i < 64; i++)
        label[i] = L'x';
    HOST_CHECK(!MdnsAddQuestion(&writer, label, DNS_TYPE_A));
    label[63] = 0;
    HOST_CHECK(MdnsAddQuestion(&writer, label, DNS_TYPE_A));
    HOST_CHECK(!MdnsAddQuestion(&writer, L"a..b", DNS_TYPE_A) && !MdnsAddQuestion(&writer, L"", DNS_TYPE_A));

    name = dns_strdup_w(L"Web._http._tcp.local");
    HOST_CHECK(MdnsNextName(&name) && !wcscmp(name, L"Web (2)._http._tcp.local"));
    HOST_CHECK(MdnsNextName(&name) && !wcscmp(name, L"Web (3)._http._tcp.local"));
    RtlFreeHeap(NULL, 0, name);
    name = dns_strdup_w(L"Web (9)._http._tcp.local");
    HOST_CHECK(MdnsNextName(&name) && !wcscmp(name, L"Web (10)._http._tcp.local"));
    RtlFreeHeap(NULL, 0, name);
    wcscat(label, L"._http._tcp.local");
    name = dns_strdup_w(label);
    HOST_CHECK(MdnsNextName(&name) && wcslen(name) == wcslen(label) && !wcsncmp(name + 58, L"x (2).", 6));
    RtlFreeHeap(NULL, 0, name);
    HOST_CHECK(!Outstanding);
}

static void TestRoundTrip(void)
{
    PDNS_SERVICE_INSTANCE instance = Create(L"A.B 1._http._tcp.local"), copy;
    PDNS_RECORDW picked, r;
    MDNS_MESSAGE message;
    MDNS_WRITER writer;
    int before, i, length;

    HOST_CHECK(Announce(instance, &writer) == 6);
    before = Outstanding;
    HOST_CHECK(MdnsParse(writer.Data, writer.Length, &message));
    HOST_CHECK(message.Response && !message.QuestionCount && message.Records);

    picked = MdnsSelect(message.Records, L"_http._tcp.local", DNS_TYPE_PTR);
    HOST_CHECK(picked && picked->wType == DNS_TYPE_PTR && !wcscmp(picked->Data.PTR.pNameHost, L"A.B 1._http._tcp.local"));
    for (i = 0, r = picked; r; r = r->pNext)
        i++;
    HOST_CHECK(i == 5);
    copy = MdnsInstanceFromRecords(L"a.b 1._http._tcp.local", picked);
    HOST_CHECK(copy && copy->wPort == 8080 && copy->wPriority == 1 && copy->wWeight == 2 && !wcscmp(copy->pszHostName, L"box.local"));
    HOST_CHECK(copy->ip4Address && *copy->ip4Address == 0x0102000A && copy->ip6Address && !memcmp(copy->ip6Address, instance->ip6Address, sizeof(IP6_ADDRESS)));
    HOST_CHECK(copy->dwPropertyCount == 3 && !wcscmp(copy->keys[0], L"path") && !wcscmp(copy->values[0], L"/a=b"));
    HOST_CHECK(!wcscmp(copy->keys[1], L"flag") && !copy->values[1] && copy->values[2] && !*copy->values[2]);
    for (r = message.Records; r; r = r->pNext)
        HOST_CHECK(r->wType != DNS_TYPE_TEXT || !wcscmp(r->Data.TXT.pStringArray[0], L"path=/a=b"));
    DnsServiceFreeInstance(copy);
    DnsIntFreeRecordList((PDNS_RECORD)picked);
    HOST_CHECK(!MdnsSelect(message.Records, L"_ipp._tcp.local", DNS_TYPE_PTR));
    HOST_CHECK(!MdnsInstanceFromRecords(L"other._http._tcp.local", message.Records));
    DnsIntFreeRecordList((PDNS_RECORD)message.Records);
    HOST_CHECK(Outstanding == before);

    for (length = 0; length < writer.Length; length++)
        HOST_CHECK(!MdnsParse(writer.Data, length, &message) && Outstanding == before);
    for (i = 0; i < 60; i++)
    {
        FailAfter = i;
        picked = MdnsServiceRecords(instance);
        FailAfter = -1;
        DnsIntFreeRecordList((PDNS_RECORD)picked);
        HOST_CHECK(Outstanding == before);
    }
    DnsServiceFreeInstance(instance);
    HOST_CHECK(!Outstanding);
}

static void TestForeign(void)
{
    static const UCHAR packet[] = { 0, 0, 0x84, 0, 0, 0, 0, 1, 0, 0, 0, 3,
        5, '_', 'h', 't', 't', 'p', 4, '_', 't', 'c', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 12, 0, 1, 0, 0, 0x11, 0x94, 0, 4,
        1, 'P', 0xC0, 12,
        0xC0, 40, 0, 33, 0x80, 1, 0, 0, 0, 120, 0, 10, 0, 0, 0, 0, 0, 80, 1, 'h', 0xC0, 23,
        0xC0, 40, 0, 16, 0x80, 1, 0, 0, 0x11, 0x94, 0, 0,
        0xC0, 40, 0, 47, 0x80, 1, 0, 0, 0, 120, 0, 2, 0, 0 };
    UCHAR copy[sizeof(packet)];
    PDNS_SERVICE_INSTANCE instance;
    MDNS_MESSAGE message;

    HOST_CHECK(MdnsParse(packet, sizeof(packet), &message));
    HOST_CHECK(message.Records && message.Records->pNext && !message.Records->pNext->pNext);
    HOST_CHECK(!wcscmp(message.Records->Data.PTR.pNameHost, L"P._http._tcp.local") && message.Records->dwTtl == 4500);
    HOST_CHECK(message.Records->pNext->Flags.S.Section == DnsSectionAdditional);
    instance = MdnsInstanceFromRecords(L"P._http._tcp.local", message.Records);
    HOST_CHECK(instance && instance->wPort == 80 && !wcscmp(instance->pszHostName, L"h.local") && !instance->ip4Address);
    DnsServiceFreeInstance(instance);
    DnsIntFreeRecordList((PDNS_RECORD)message.Records);

    memcpy(copy, packet, sizeof(copy));
    copy[3] = 3;
    HOST_CHECK(!MdnsParse(copy, sizeof(copy), &message));
    copy[3] = 0;
    copy[2] |= 0x28;
    HOST_CHECK(!MdnsParse(copy, sizeof(copy), &message));
    HOST_CHECK(!Outstanding);
}

static void TestManyRecords(void)
{
    static UCHAR packet[12 + 200 * 15 + 1] = { 0, 0, 0x84, 0, 0, 0, 0, 200 };
    static MDNS_MESSAGE message;
    PDNS_RECORDW record;
    int i, count = 0, before = Outstanding;

    for (i = 0; i < 200; i++)
    {
        static const UCHAR address[15] = { 0, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 10, 0, 0, 0 };

        memcpy(packet + 12 + i * 15, address, sizeof(address));
        packet[12 + i * 15 + 14] = (UCHAR)i;
    }
    HOST_CHECK(MdnsParse(packet, 12 + 200 * 15, &message));
    for (record = message.Records; record; record = record->pNext)
        HOST_CHECK(((PUCHAR)&record->Data.A.IpAddress)[3] == count++);
    HOST_CHECK(count == MDNS_MAX_RECORDS);
    DnsIntFreeRecordList((PDNS_RECORD)message.Records);
    HOST_CHECK(!MdnsParse(packet, 12 + 200 * 15 - 1, &message) && !message.Records);
    HOST_CHECK(Outstanding == before);
}

int main(void)
{
    TestManyRecords();
    TestNames();
    TestRoundTrip();
    TestForeign();
    return HOST_CHECK_DONE();
}
