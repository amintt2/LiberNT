/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test DNS dynamic update messages
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "dll/win32/dnsapi/precomp.h"
#undef RtlGetProcessHeap
#define RtlGetProcessHeap() NULL
static PWSTR wcstok_s(PWSTR text, PCWSTR delimiters, PWSTR *context);
#include "dll/win32/dnsapi/resolver.c"
#include "dll/win32/dnsapi/service.c"
#include "dll/win32/dnsapi/query.c"
#include "dll/win32/dnsapi/record.c"
#include "dll/win32/dnsapi/updatemsg.c"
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

static UCHAR Buffer[UPDATE_MAX_MESSAGE];

static void TestLayout(void)
{
    static const UCHAR expected[] = {
        0x12, 0x34, 0x28, 0, 0, 1, 0, 0, 0, 3, 0, 0,
        1, 'z', 2, 'e', 'x', 0, 0, 6, 0, 1,
        1, 'a', 1, 'z', 2, 'e', 'x', 0, 0, 1, 0, 255, 0, 0, 0, 0, 0, 0,
        1, 'a', 1, 'z', 2, 'e', 'x', 0, 0, 1, 0, 254, 0, 0, 0, 0, 0, 4, 10, 0, 0, 7,
        1, 'a', 1, 'z', 2, 'e', 'x', 0, 0, 1, 0, 1, 0, 1, 0x51, 0x80, 0, 4, 10, 0, 0, 7 };
    DNS_RECORDW record = { 0 };
    UPDATE_WRITER writer;

    record.pName = L"a.z.ex";
    record.wType = DNS_TYPE_A;
    record.dwTtl = 86400;
    ((PUCHAR)&record.Data.A.IpAddress)[0] = 10;
    ((PUCHAR)&record.Data.A.IpAddress)[3] = 7;
    HOST_CHECK(UpdateBegin(&writer, Buffer, 0x1234, L"z.ex."));
    HOST_CHECK(UpdateDeleteSet(&writer, record.pName, record.wType));
    HOST_CHECK(UpdateDeleteRecord(&writer, &record));
    HOST_CHECK(UpdateAddRecord(&writer, &record));
    UpdateFinish(&writer);
    HOST_CHECK(writer.Length == sizeof(expected) && !memcmp(Buffer, expected, sizeof(expected)));
}

static BOOL RoundTrip(DNS_RECORDW *record, PDNS_RECORDW *parsed)
{
    UPDATE_WRITER writer;
    INT start, data;

    *parsed = NULL;
    record->pName = L"n";
    if (!UpdateBegin(&writer, Buffer, 1, L"z"))
        return FALSE;
    start = writer.Length;
    if (!UpdateAddRecord(&writer, record))
        return writer.Length != start || writer.Count;
    data = start + 3 + 10;
    HOST_CHECK(((Buffer[data - 2] << 8) | Buffer[data - 1]) == writer.Length - data);
    *parsed = ResolverParseRecord(Buffer, writer.Length, L"n", record->wType, 1, data, (WORD)(writer.Length - data));
    return TRUE;
}

static void TestData(void)
{
    union
    {
        DNS_RECORDW record;
        UCHAR room[sizeof(DNS_RECORDW) + 4 * sizeof(PWSTR)];
    } text = { { 0 } };
    static WCHAR big[260];
    DNS_RECORDW record = { 0 };
    PDNS_RECORDW parsed;
    int i;

    record.wType = DNS_TYPE_MX;
    record.Data.MX.wPreference = 258;
    record.Data.MX.pNameExchange = L"mail.z";
    HOST_CHECK(RoundTrip(&record, &parsed) && parsed && parsed->Data.MX.wPreference == 258 && !wcscmp(parsed->Data.MX.pNameExchange, L"mail.z"));
    DnsIntFreeRecordList((PDNS_RECORD)parsed);

    record.wType = DNS_TYPE_SRV;
    record.Data.SRV.pNameTarget = L"host.z";
    record.Data.SRV.wPriority = 1;
    record.Data.SRV.wWeight = 2;
    record.Data.SRV.wPort = 5060;
    HOST_CHECK(RoundTrip(&record, &parsed) && parsed && parsed->Data.SRV.wPort == 5060 && parsed->Data.SRV.wWeight == 2 && !wcscmp(parsed->Data.SRV.pNameTarget, L"host.z"));
    DnsIntFreeRecordList((PDNS_RECORD)parsed);

    record.wType = DNS_TYPE_SOA;
    record.Data.SOA.pNamePrimaryServer = L"ns.z";
    record.Data.SOA.pNameAdministrator = L"admin.z";
    record.Data.SOA.dwSerialNo = 0x01020304;
    record.Data.SOA.dwDefaultTtl = 5;
    HOST_CHECK(RoundTrip(&record, &parsed) && parsed && parsed->Data.SOA.dwSerialNo == 0x01020304 && parsed->Data.SOA.dwDefaultTtl == 5 && !wcscmp(parsed->Data.SOA.pNameAdministrator, L"admin.z"));
    DnsIntFreeRecordList((PDNS_RECORD)parsed);

    text.record.wType = DNS_TYPE_TEXT;
    text.record.Data.TXT.dwStringCount = 3;
    text.record.Data.TXT.pStringArray[0] = L"one";
    text.record.Data.TXT.pStringArray[1] = L"";
    text.record.Data.TXT.pStringArray[2] = L"three";
    HOST_CHECK(RoundTrip(&text.record, &parsed) && parsed && parsed->Data.TXT.dwStringCount == 3 && !*parsed->Data.TXT.pStringArray[1] && !wcscmp(parsed->Data.TXT.pStringArray[2], L"three"));
    DnsIntFreeRecordList((PDNS_RECORD)parsed);

    for (i = 0; i < 255; i++)
        big[i] = L'x';
    text.record.Data.TXT.pStringArray[1] = big;
    HOST_CHECK(RoundTrip(&text.record, &parsed) && parsed && wcslen(parsed->Data.TXT.pStringArray[1]) == 255);
    DnsIntFreeRecordList((PDNS_RECORD)parsed);
    big[255] = L'x';
    HOST_CHECK(!RoundTrip(&text.record, &parsed));
    text.record.Data.TXT.dwStringCount = 0;
    HOST_CHECK(!RoundTrip(&text.record, &parsed));

    record.wType = DNS_TYPE_NULL;
    HOST_CHECK(!RoundTrip(&record, &parsed));
    record.wType = DNS_TYPE_CNAME;
    record.Data.PTR.pNameHost = L"a..b";
    HOST_CHECK(!RoundTrip(&record, &parsed));
    record.Data.PTR.pNameHost = NULL;
    HOST_CHECK(!RoundTrip(&record, &parsed));
    HOST_CHECK(!Outstanding);
}

static void TestLimits(void)
{
    static WCHAR name[300];
    UPDATE_WRITER writer;
    int i, last = 0;

    for (i = 0; i < 254; i++)
        name[i] = i % 64 == 63 ? L'.' : L'x';
    HOST_CHECK(!UpdateBegin(&writer, Buffer, 1, name));
    name[253] = 0;
    HOST_CHECK(UpdateBegin(&writer, Buffer, 1, name));
    for (i = 0; UpdateDeleteSet(&writer, name, DNS_TYPE_A); i++)
        last = writer.Length;
    HOST_CHECK(i == (UPDATE_MAX_MESSAGE - 12 - 259) / 265 && writer.Length == last && writer.Count == i);
}

static void TestReply(void)
{
    static const UCHAR zone[] = { 1, 'Z', 2, 'e', 'x', 0, 0, 6, 0, 1 };
    UCHAR reply[12 + sizeof(zone)] = { 0x12, 0x34, 0xA8, 5 };
    UPDATE_WRITER request;
    DNS_STATUS status = 1;

    HOST_CHECK(UpdateBegin(&request, Buffer, 0x1234, L"z.ex"));
    HOST_CHECK(UpdateReadReply(reply, 12, &request, &status) && status == DNS_ERROR_RCODE_REFUSED);
    reply[3] = 0;
    HOST_CHECK(UpdateReadReply(reply, 12, &request, &status) && status == ERROR_SUCCESS);
    HOST_CHECK(!UpdateReadReply(reply, 11, &request, &status) && !UpdateReadReply(reply, -1, &request, &status));

    memcpy(reply + 12, zone, sizeof(zone));
    reply[5] = 1;
    HOST_CHECK(UpdateReadReply(reply, sizeof(reply), &request, &status) && status == ERROR_SUCCESS);
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply) - 1, &request, &status) && !UpdateReadReply(reply, 12, &request, &status));
    reply[13] = 'y';
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
    reply[13] = 'z';
    reply[sizeof(reply) - 1] = 3;
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
    reply[sizeof(reply) - 1] = 1;
    reply[5] = 2;
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
    reply[5] = 1;
    reply[1] = 0x35;
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
    reply[1] = 0x34;
    reply[2] = 0x28;
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
    reply[2] = 0x80;
    HOST_CHECK(!UpdateReadReply(reply, sizeof(reply), &request, &status));
}

int main(void)
{
    TestLayout();
    TestData();
    TestLimits();
    TestReply();
    return HOST_CHECK_DONE();
}
