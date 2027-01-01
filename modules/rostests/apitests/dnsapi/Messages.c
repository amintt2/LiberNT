/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for DNS message helpers, service instances and the names DnsQueryConfig returns
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <winsock2.h>
#include <windns.h>
#include <apitest.h>

static PDNS_SERVICE_INSTANCE (WINAPI *pConstruct)(PCWSTR, PCWSTR, PDWORD, PIP6_ADDRESS, WORD, WORD, WORD, DWORD, PCWSTR *, PCWSTR *);
static PDNS_SERVICE_INSTANCE (WINAPI *pCopy)(PDNS_SERVICE_INSTANCE);
static VOID (WINAPI *pFreeInstance)(PDNS_SERVICE_INSTANCE);
static DNS_STATUS (WINAPI *pIsFlat)(PDNS_RECORD, ULONG64, BOOL *);

static void test_WriteQuestion(void)
{
    static const UCHAR body[] = { 3, 'w', 'w', 'w', 2, 'a', 'b', 0, 0, 28, 0, 1 };
    union { DNS_MESSAGE_BUFFER Buffer; UCHAR Bytes[1472]; } message;
    WCHAR name[] = L"www.ab", label[70];
    DWORD size = 4, i;

    memset(&message, 0xCC, sizeof(message));
    ok(!DnsWriteQuestionToBuffer_W(&message.Buffer, &size, name, DNS_TYPE_AAAA, 0x1234, TRUE), "a 4 byte buffer was accepted\n");
    /* Windows asks for 1472 bytes, not for the length of this question, and refuses a buffer of 300 bytes */
    ok(size == 1472, "size %lu\n", size);
    size = 300;
    ok(!DnsWriteQuestionToBuffer_W(&message.Buffer, &size, name, DNS_TYPE_AAAA, 0x1234, TRUE), "a 300 byte buffer was accepted\n");
    ok(message.Buffer.MessageHead.Xid == 0xCCCC, "Xid %x\n", message.Buffer.MessageHead.Xid);
    size = sizeof(message);
    ok(DnsWriteQuestionToBuffer_W(&message.Buffer, &size, name, DNS_TYPE_AAAA, 0x1234, TRUE) == TRUE, "failed\n");
    ok(message.Buffer.MessageHead.Xid == 0x1234, "Xid %x\n", message.Buffer.MessageHead.Xid);
    ok(message.Buffer.MessageHead.QuestionCount == 1, "QuestionCount %x\n", message.Buffer.MessageHead.QuestionCount);
    ok(message.Buffer.MessageHead.RecursionDesired == 1, "RecursionDesired is clear\n");
    ok(!memcmp(message.Buffer.MessageBody, body, sizeof(body)), "wrong question\n");

    for (i = 0; i < 64; i++)
        label[i] = L'x';
    label[64] = UNICODE_NULL;
    size = sizeof(message);
    ok(!DnsWriteQuestionToBuffer_W(&message.Buffer, &size, label, DNS_TYPE_A, 1, TRUE), "a label of 64 characters was accepted\n");
}

static void test_ExtractRecords(void)
{
    static const UCHAR reply[] =
    {
        0x34, 0x12, 0x81, 0x80, 1, 0, 2, 0, 0, 0, 0, 0,
        1, 'a', 2, 'b', 'c', 0, 0, 1, 0, 1,
        0xC0, 12, 0, 5, 0, 1, 0, 0, 1, 2, 0, 4, 1, 'w', 0xC0, 14,
        0xC0, 34, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 10, 0, 0, 7
    };
    union { DNS_MESSAGE_BUFFER Buffer; UCHAR Bytes[sizeof(reply)]; } message;
    PDNS_RECORDW wide = NULL;
    PDNS_RECORDA narrow = NULL;
    DNS_STATUS status;
    BOOL flat = 0xdead;

    memcpy(&message, reply, sizeof(reply));
    status = DnsExtractRecordsFromMessage_W(&message.Buffer, sizeof(DNS_HEADER) - 1, (PDNS_RECORD *)&wide);
    ok(status == ERROR_INVALID_PARAMETER, "status %ld\n", status);
    status = DnsExtractRecordsFromMessage_W(&message.Buffer, sizeof(reply) - 1, (PDNS_RECORD *)&wide);
    ok(status == DNS_ERROR_BAD_PACKET, "status %ld\n", status);

    status = DnsExtractRecordsFromMessage_W(&message.Buffer, sizeof(reply), (PDNS_RECORD *)&wide);
    ok(status == ERROR_SUCCESS, "status %ld\n", status);
    if (status == ERROR_SUCCESS)
    {
        ok(wide->wType == DNS_TYPE_CNAME && !wcscmp(wide->pName, L"a.bc"), "type %u name %S\n", wide->wType, wide->pName);
        ok(!wcscmp(wide->Data.CNAME.pNameHost, L"w.bc"), "target %S\n", wide->Data.CNAME.pNameHost);
        ok(wide->dwTtl == 258, "TTL %lu\n", wide->dwTtl);
        ok(wide->Flags.S.Section == DnsSectionAnswer, "section %u\n", wide->Flags.S.Section);
        ok(wide->pNext && wide->pNext->wType == DNS_TYPE_A && wide->pNext->Data.A.IpAddress == 0x0700000A, "wrong address record\n");
        if (pIsFlat)
        {
            status = pIsFlat((PDNS_RECORD)wide, 0, &flat);
            ok(status == ERROR_SUCCESS && flat == FALSE, "status %ld flat %d\n", status, flat);
        }
        DnsRecordListFree((PDNS_RECORD)wide, DnsFreeRecordList);
    }
    ok(pIsFlat != NULL, "DnsIsFlatRecord is not exported\n");

    status = DnsExtractRecordsFromMessage_UTF8(&message.Buffer, sizeof(reply), (PDNS_RECORD *)&narrow);
    ok(status == ERROR_SUCCESS, "status %ld\n", status);
    if (status == ERROR_SUCCESS)
    {
        ok(!strcmp(narrow->pName, "a.bc") && !strcmp(narrow->Data.CNAME.pNameHost, "w.bc"), "name %s\n", narrow->pName);
        DnsRecordListFree((PDNS_RECORD)narrow, DnsFreeRecordList);
    }

    /* The records are read even if the message is not marked as a response */
    message.Buffer.MessageHead.IsResponse = 0;
    wide = NULL;
    status = DnsExtractRecordsFromMessage_W(&message.Buffer, sizeof(reply), (PDNS_RECORD *)&wide);
    ok(status == ERROR_SUCCESS && wide, "status %ld records %p\n", status, wide);
    if (status == ERROR_SUCCESS && wide)
        DnsRecordListFree((PDNS_RECORD)wide, DnsFreeRecordList);
}

static void test_ServiceInstance(void)
{
    PCWSTR keys[1] = { L"path" }, values[1] = { L"/" };
    DWORD ip4 = 0x0100007F;
    PDNS_SERVICE_INSTANCE first, copy;

    ok(pConstruct && pCopy && pFreeInstance, "the service instance functions are not exported\n");
    if (!pConstruct || !pCopy || !pFreeInstance)
        return;
    first = pConstruct(L"x._http._tcp.local", L"h.local", &ip4, NULL, 80, 1, 2, 1, keys, values);
    ok(first != NULL, "no instance\n");
    if (!first)
        return;
    copy = pCopy(first);
    pFreeInstance(first);
    ok(copy != NULL, "no copy\n");
    if (!copy)
        return;
    ok(!wcscmp(copy->pszInstanceName, L"x._http._tcp.local") && !wcscmp(copy->pszHostName, L"h.local"), "wrong names\n");
    ok(copy->ip4Address && *copy->ip4Address == ip4 && !copy->ip6Address, "wrong addresses\n");
    ok(copy->wPort == 80 && copy->wPriority == 1 && copy->wWeight == 2 && !copy->dwInterfaceIndex, "wrong numbers\n");
    ok(copy->dwPropertyCount == 1 && !wcscmp(copy->keys[0], L"path") && !wcscmp(copy->values[0], L"/"), "wrong properties\n");
    pFreeInstance(copy);
}

static void test_ConfigNames(void)
{
    WCHAR host[256], expected[256];
    CHAR narrow[256];
    PWSTR allocated = NULL;
    DWORD size = sizeof(host), count = ARRAYSIZE(expected);
    DNS_STATUS status;

    ok(GetComputerNameExW(ComputerNameDnsHostname, expected, &count), "error %lu\n", GetLastError());
    status = DnsQueryConfig(DnsConfigHostName_W, 0, NULL, NULL, host, &size);
    ok(status == ERROR_SUCCESS, "status %ld\n", status);
    if (status != ERROR_SUCCESS)
        return;
    ok(!wcscmp(host, expected), "host %S, expected %S\n", host, expected);
    ok(size == (wcslen(host) + 1) * sizeof(WCHAR), "size %lu\n", size);
    size = sizeof(WCHAR);
    status = DnsQueryConfig(DnsConfigHostName_W, 0, NULL, NULL, host, &size);
    ok(status == ERROR_MORE_DATA, "status %ld\n", status);
    ok(size == (wcslen(expected) + 1) * sizeof(WCHAR), "size %lu\n", size);
    size = sizeof(narrow);
    status = DnsQueryConfig(DnsConfigHostName_UTF8, 0, NULL, NULL, narrow, &size);
    ok(status == ERROR_SUCCESS && strlen(narrow) == wcslen(expected), "status %ld name %s\n", status, narrow);
    /* The length is that of the buffer for the pointer, see QueryConfig.c */
    size = 0;
    status = DnsQueryConfig(DnsConfigHostName_W, DNS_CONFIG_FLAG_ALLOC, NULL, NULL, &allocated, &size);
    ok(status == ERROR_MORE_DATA && !allocated, "status %ld pointer %p\n", status, allocated);
    ok(size == sizeof(allocated), "size %lu\n", size);
    status = DnsQueryConfig(DnsConfigHostName_W, DNS_CONFIG_FLAG_ALLOC, NULL, NULL, &allocated, &size);
    ok(status == ERROR_SUCCESS && allocated && !wcscmp(allocated, expected), "status %ld\n", status);
    if (status == ERROR_SUCCESS)
        LocalFree(allocated);
}

START_TEST(Messages)
{
    HMODULE module = GetModuleHandleW(L"dnsapi.dll");

    pConstruct = (void *)GetProcAddress(module, "DnsServiceConstructInstance");
    pCopy = (void *)GetProcAddress(module, "DnsServiceCopyInstance");
    pFreeInstance = (void *)GetProcAddress(module, "DnsServiceFreeInstance");
    pIsFlat = (void *)GetProcAddress(module, "DnsIsFlatRecord");
    test_WriteQuestion();
    test_ExtractRecords();
    test_ServiceInstance();
    test_ConfigNames();
}
