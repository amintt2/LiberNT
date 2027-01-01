/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the configuration records of the HTTP Server API
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windef.h>
#include <winbase.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <http.h>

#include <wine/test.h>
#include <disposable.h>

static WCHAR test_url[64], test_host[64];

static ULONG change_url(BOOL set, const WCHAR *url, const WCHAR *sddl)
{
    HTTP_SERVICE_CONFIG_URLACL_SET record;

    record.KeyDesc.pUrlPrefix = (WCHAR *)url;
    record.ParamDesc.pStringSecurityDescriptor = (WCHAR *)sddl;
    if (set)
        return HttpSetServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &record, sizeof(record), NULL);
    return HttpDeleteServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &record, sizeof(record), NULL);
}

static void test_url_acl(void)
{
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_SERVICE_CONFIG_URLACL_SET *record = (HTTP_SERVICE_CONFIG_URLACL_SET *)buffer;
    HTTP_SERVICE_CONFIG_URLACL_QUERY query;
    ULONG ret, length, needed;
    BOOL found = FALSE;

    memset(&query, 0, sizeof(query));
    query.QueryDesc = HttpServiceConfigQueryExact;
    query.KeyDesc.pUrlPrefix = test_url;
    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &query, sizeof(query),
                                        buffer, sizeof(buffer), &length, NULL);
    ok(ret == ERROR_FILE_NOT_FOUND, "got %lu\n", ret);
    if (ret != ERROR_FILE_NOT_FOUND)
        return;

    ret = change_url(TRUE, L"http://+:59873/no-slash", L"D:(A;;GX;;;WD)");
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = change_url(TRUE, L"ftp://+:59873/", L"D:(A;;GX;;;WD)");
    ok(ret == ERROR_INVALID_PARAMETER, "got %lu\n", ret);
    ret = change_url(TRUE, test_url, L"not a descriptor");
    ok(ret != NO_ERROR, "an invalid descriptor was stored\n");

    ret = change_url(TRUE, test_url, L"D:(A;;GX;;;WD)");
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("no administrator rights\n");
        return;
    }
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = change_url(TRUE, test_url, L"D:(A;;GA;;;WD)");
    ok(ret == ERROR_ALREADY_EXISTS, "got %lu\n", ret);

    needed = 0;
    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &query, sizeof(query),
                                        NULL, 0, &needed, NULL);
    ok(ret == ERROR_INSUFFICIENT_BUFFER, "got %lu\n", ret);
    ok(needed > sizeof(*record), "got length %lu\n", needed);
    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &query, sizeof(query),
                                        buffer, needed, &length, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (!ret)
    {
        ok(!wcscmp(record->KeyDesc.pUrlPrefix, test_url), "got %ls\n", record->KeyDesc.pUrlPrefix);
        ok(!wcscmp(record->ParamDesc.pStringSecurityDescriptor, L"D:(A;;GX;;;WD)"), "got %ls\n",
           record->ParamDesc.pStringSecurityDescriptor);
    }

    query.QueryDesc = HttpServiceConfigQueryNext;
    for (query.dwToken = 0; query.dwToken < 10000; query.dwToken++)
    {
        ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &query, sizeof(query),
                                            buffer, sizeof(buffer), &length, NULL);
        if (ret)
            break;
        found |= !wcscmp(record->KeyDesc.pUrlPrefix, test_url);
    }
    ok(ret == ERROR_NO_MORE_ITEMS, "got %lu\n", ret);
    ok(found, "the reservation was not listed\n");

    ret = change_url(FALSE, test_url, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ret = change_url(FALSE, test_url, NULL);
    ok(ret != NO_ERROR, "the reservation was deleted twice\n");
    query.QueryDesc = HttpServiceConfigQueryExact;
    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigUrlAclInfo, &query, sizeof(query),
                                        buffer, sizeof(buffer), &length, NULL);
    ok(ret != NO_ERROR, "a deleted reservation was found\n");
}

static void test_sni(void)
{
    static BYTE hash[20] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20 };
    static const GUID app = { 0x12345678, 0x1234, 0x5678, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_SERVICE_CONFIG_SSL_SNI_SET set, *record = (HTTP_SERVICE_CONFIG_SSL_SNI_SET *)buffer;
    HTTP_SERVICE_CONFIG_SSL_SNI_QUERY query;
    SOCKADDR_IN *address = (SOCKADDR_IN *)&set.KeyDesc.IpPort;
    ULONG ret, length;

    memset(&set, 0, sizeof(set));
    address->sin_family = AF_INET;
    address->sin_port = htons(59873);
    set.KeyDesc.Host = test_host;

    memset(&query, 0, sizeof(query));
    query.QueryDesc = HttpServiceConfigQueryExact;
    query.KeyDesc = set.KeyDesc;
    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &query, sizeof(query),
                                        buffer, sizeof(buffer), &length, NULL);
    ok(ret == ERROR_FILE_NOT_FOUND, "got %lu\n", ret);
    if (ret != ERROR_FILE_NOT_FOUND)
        return;

    set.ParamDesc.SslHashLength = sizeof(hash);
    set.ParamDesc.pSslHash = hash;
    set.ParamDesc.AppId = app;
    set.ParamDesc.pSslCertStoreName = (WCHAR *)L"MY";
    set.ParamDesc.DefaultFlags = HTTP_SERVICE_CONFIG_SSL_FLAG_NEGOTIATE_CLIENT_CERT;

    ret = HttpUpdateServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("no administrator rights\n");
        return;
    }
    ok(ret == ERROR_FILE_NOT_FOUND, "got %lu\n", ret);
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set) - 1, NULL);
    ok(ret == ERROR_INSUFFICIENT_BUFFER, "got %lu\n", ret);
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("no administrator rights\n");
        return;
    }
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    ok(ret == ERROR_ALREADY_EXISTS, "got %lu\n", ret);

    hash[0] = 0xaa;
    set.ParamDesc.DefaultRevocationFreshnessTime = 60;
    ret = HttpUpdateServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);

    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &query, sizeof(query),
                                        buffer, sizeof(buffer), &length, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (!ret)
    {
        address = (SOCKADDR_IN *)&record->KeyDesc.IpPort;
        ok(address->sin_family == AF_INET && address->sin_port == htons(59873), "got a wrong address\n");
        ok(!wcscmp(record->KeyDesc.Host, test_host), "got %ls\n", record->KeyDesc.Host);
        ok(record->ParamDesc.SslHashLength == sizeof(hash) && !memcmp(record->ParamDesc.pSslHash, hash, sizeof(hash)),
           "got a wrong hash of %lu bytes\n", record->ParamDesc.SslHashLength);
        ok(IsEqualGUID(&record->ParamDesc.AppId, &app), "got a wrong application\n");
        ok(record->ParamDesc.DefaultRevocationFreshnessTime == 60, "got %lu\n",
           record->ParamDesc.DefaultRevocationFreshnessTime);
        ok(record->ParamDesc.DefaultFlags == HTTP_SERVICE_CONFIG_SSL_FLAG_NEGOTIATE_CLIENT_CERT, "got flags %#lx\n",
           record->ParamDesc.DefaultFlags);
    }
    ret = HttpDeleteServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
}

#define RECORD_WRITERS 2
#define RECORD_ROUNDS 300

/* Every value of the record tells which writer it comes from */
static void fill_record(HTTP_SERVICE_CONFIG_SSL_SNI_SET *set, WCHAR *host, BYTE *hash, ULONG writer)
{
    SOCKADDR_IN *address = (SOCKADDR_IN *)&set->KeyDesc.IpPort;

    memset(set, 0, sizeof(*set));
    memset(hash, writer + 1, 20);
    address->sin_family = AF_INET;
    address->sin_port = htons(59873);
    set->KeyDesc.Host = host;
    set->ParamDesc.SslHashLength = 20;
    set->ParamDesc.pSslHash = hash;
    set->ParamDesc.AppId.Data1 = writer + 1;
    set->ParamDesc.pSslCertStoreName = (WCHAR *)(writer ? L"Root" : L"MY");
    set->ParamDesc.DefaultRevocationFreshnessTime = writer + 1;
    set->ParamDesc.DefaultRevocationUrlRetrievalTimeout = writer + 1;
    set->ParamDesc.DefaultFlags = writer ? HTTP_SERVICE_CONFIG_SSL_FLAG_NEGOTIATE_CLIENT_CERT : 0;
}

static void run_record_writer(ULONG writer, const char *name)
{
    HTTP_SERVICE_CONFIG_SSL_SNI_SET set;
    HANDLE start, ready;
    WCHAR host[64];
    BYTE hash[20];
    char text[96];
    ULONG i, ret;

    sprintf(text, "%s-start", name);
    start = OpenSemaphoreA(SYNCHRONIZE, FALSE, text);
    sprintf(text, "%s-ready", name);
    ready = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE, FALSE, text);
    ok(start && ready, "the semaphores cannot be opened, error %lu\n", GetLastError());
    if (!start || !ready)
        return;
    MultiByteToWideChar(CP_ACP, 0, name, -1, host, ARRAYSIZE(host));
    fill_record(&set, host, hash, writer);
    for (i = 0; i < RECORD_ROUNDS; i++)
    {
        /* Both start every round together */
        if (i % 10 == 0)
        {
            ReleaseSemaphore(ready, 1, NULL);
            if (WaitForSingleObject(start, 60000) != WAIT_OBJECT_0)
            {
                ok(FALSE, "round %lu did not start\n", i);
                return;
            }
        }
        ret = HttpUpdateServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
        ok(ret == NO_ERROR, "round %lu: got %lu\n", i, ret);
    }
    ReleaseSemaphore(ready, 1, NULL);
}

/* Two processes change one record again and again. Whoever is last, all values are from the same one. */
static void test_record_writers(void)
{
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_SERVICE_CONFIG_SSL_SNI_SET set, expected, *record = (HTTP_SERVICE_CONFIG_SSL_SNI_SET *)buffer;
    HTTP_SERVICE_CONFIG_SSL_SNI_QUERY query;
    PROCESS_INFORMATION process[RECORD_WRITERS];
    STARTUPINFOA startup = { sizeof(startup) };
    char name[48], text[96], command[MAX_PATH + 128], **argv;
    ULONG i, writer, started, length, ret;
    HANDLE start, ready;
    BOOL running = TRUE;
    WCHAR host[64];
    BYTE hash[20];

    sprintf(name, "libernt-record-%lx-%lx", GetCurrentProcessId(), GetTickCount());
    MultiByteToWideChar(CP_ACP, 0, name, -1, host, ARRAYSIZE(host));
    fill_record(&set, host, hash, 0);
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("no administrator rights\n");
        return;
    }
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;

    sprintf(text, "%s-start", name);
    start = CreateSemaphoreA(NULL, 0, RECORD_WRITERS, text);
    sprintf(text, "%s-ready", name);
    ready = CreateSemaphoreA(NULL, 0, RECORD_WRITERS, text);
    ok(start && ready, "got error %lu\n", GetLastError());
    winetest_get_mainargs(&argv);
    for (started = 0; started < RECORD_WRITERS; started++)
    {
        sprintf(command, "\"%s\" ServiceConfig record %lu %s", argv[0], started, name);
        if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process[started]))
        {
            ok(FALSE, "the writer was not started, error %lu\n", GetLastError());
            running = FALSE;
            break;
        }
    }

    memset(&query, 0, sizeof(query));
    query.QueryDesc = HttpServiceConfigQueryExact;
    query.KeyDesc = set.KeyDesc;
    for (i = 0; running && i <= RECORD_ROUNDS / 10; i++)
    {
        for (writer = 0; running && writer < RECORD_WRITERS; writer++)
            running = WaitForSingleObject(ready, 60000) == WAIT_OBJECT_0;
        ok(running, "round %lu: the writers are not ready\n", i);
        if (!running)
            break;
        /* Nobody writes now */
        ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &query, sizeof(query),
                                            buffer, sizeof(buffer), &length, NULL);
        ok(ret == NO_ERROR, "round %lu: got %lu\n", i, ret);
        if (!ret)
        {
            fill_record(&expected, host, hash, record->ParamDesc.AppId.Data1 - 1);
            ok(record->ParamDesc.SslHashLength == 20 && !memcmp(record->ParamDesc.pSslHash, hash, 20) &&
               record->ParamDesc.pSslCertStoreName &&
               !wcscmp(record->ParamDesc.pSslCertStoreName, expected.ParamDesc.pSslCertStoreName) &&
               record->ParamDesc.DefaultRevocationFreshnessTime == expected.ParamDesc.DefaultRevocationFreshnessTime &&
               record->ParamDesc.DefaultRevocationUrlRetrievalTimeout == expected.ParamDesc.DefaultRevocationUrlRetrievalTimeout &&
               record->ParamDesc.DefaultFlags == expected.ParamDesc.DefaultFlags,
               "round %lu: the record has values of both writers\n", i);
        }
        ReleaseSemaphore(start, RECORD_WRITERS, NULL);
    }

    for (writer = 0; writer < started; writer++)
    {
        if (!running)
            TerminateProcess(process[writer].hProcess, 1);
        wait_child_process(process[writer].hProcess);
        CloseHandle(process[writer].hProcess);
        CloseHandle(process[writer].hThread);
    }
    CloseHandle(start);
    CloseHandle(ready);
    ret = HttpDeleteServiceConfiguration(NULL, HttpServiceConfigSslSniCertInfo, &set, sizeof(set), NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
}

static void test_missing_certificate(void)
{
    BYTE hash[20] = { 0xde, 0xad };
    HTTP_SERVICE_CONFIG_SSL_SET set;
    SOCKADDR_IN address;
    ULONG ret;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(59873);
    memset(&set, 0, sizeof(set));
    set.KeyDesc.pIpPort = (SOCKADDR *)&address;
    set.ParamDesc.SslHashLength = sizeof(hash);
    set.ParamDesc.pSslHash = hash;
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigSSLCertInfo, &set, sizeof(set), NULL);
    ok(ret == ERROR_NO_SUCH_LOGON_SESSION || ret == ERROR_ACCESS_DENIED, "got %lu\n", ret);
}

static BOOL is_listed(ULONG address)
{
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY *list = (HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY *)buffer;
    ULONG ret, length, i;

    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigIPListenList, NULL, 0, buffer, sizeof(buffer),
                                        &length, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    for (i = 0; !ret && i < list->AddrCount; i++)
    {
        if (list->AddrList[i].ss_family == AF_INET &&
            ((SOCKADDR_IN *)&list->AddrList[i])->sin_addr.s_addr == address)
            return TRUE;
    }
    return FALSE;
}

static ULONG count_listed(void)
{
    char DECLSPEC_ALIGN(8) buffer[4096];
    HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY *list = (HTTP_SERVICE_CONFIG_IP_LISTEN_QUERY *)buffer;
    ULONG ret, length;

    ret = HttpQueryServiceConfiguration(NULL, HttpServiceConfigIPListenList, NULL, 0, buffer, sizeof(buffer),
                                        &length, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    return ret ? ~0u : list->AddrCount;
}

static int connect_to(ULONG host, USHORT port)
{
    SOCKADDR_IN address;
    int error;
    SOCKET s;

    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return WSAGetLastError();
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(host);
    error = connect(s, (SOCKADDR *)&address, sizeof(address)) ? WSAGetLastError() : 0;
    closesocket(s);
    return error;
}

/* The last part of the loopback addresses 127.0.0.x that the tests connect to */
static const ULONG loopback[] = { 1, 9, 10 };

/* Opens a port and connects to each address. A bit of the mask stands for an address that has to answer. */
static void check_listener(USHORT port, ULONG mask, BOOL expected)
{
    WCHAR url[64];
    HANDLE queue;
    ULONG ret, i;
    int error;

    winetest_push_context("port %u mask %lx", port, mask);
    ret = HttpCreateHttpHandle(&queue, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
    {
        winetest_pop_context();
        return;
    }
    swprintf(url, ARRAYSIZE(url), L"http://+:%u/libernt-listen/", port);
    ret = HttpAddUrl(queue, url, NULL);
    if (expected)
        ok(ret == NO_ERROR, "got %lu\n", ret);
    else
        ok(ret != NO_ERROR, "the port was opened without an address\n");
    if (!ret)
    {
        for (i = 0; i < ARRAYSIZE(loopback); i++)
        {
            error = connect_to(0x7f000000 + loopback[i], port);
            ok(error == (mask & (1 << i) ? 0 : WSAECONNREFUSED), "127.0.0.%lu: got %d\n", loopback[i], error);
        }
        ret = HttpRemoveUrl(queue, url);
        ok(ret == NO_ERROR, "got %lu\n", ret);
    }
    CloseHandle(queue);
    winetest_pop_context();
}

static ULONG change_address(ULONG host, BOOL add)
{
    HTTP_SERVICE_CONFIG_IP_LISTEN_PARAM param;
    SOCKADDR_IN address;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(host);
    param.AddrLength = sizeof(address);
    param.pAddress = (SOCKADDR *)&address;
    if (add)
        return HttpSetServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
    return HttpDeleteServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
}

#define ABSENT_ADDRESS 0xc0000201 /* 192.0.2.1 is reserved for documentation, no machine has it */

/* Call only while 127.0.0.9 is the whole list, which is so again at the end */
static void test_limited_listener(void)
{
    HTTPAPI_VERSION version = HTTPAPI_VERSION_1;
    WSADATA data;
    ULONG ret;

    ret = HttpInitialize(version, HTTP_INITIALIZE_SERVER, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    ret = WSAStartup(MAKEWORD(2, 2), &data);
    ok(!ret, "got %lu\n", ret);
    if (!ret)
    {
        check_listener(59874, 2, TRUE);

        /* The same port follows the list when it is opened again */
        ok(change_address(0x7f00000a, TRUE) == NO_ERROR, "127.0.0.10 was not added\n");
        check_listener(59874, 2 | 4, TRUE);
        ok(change_address(0x7f000009, FALSE) == NO_ERROR, "127.0.0.9 was not deleted\n");
        check_listener(59874, 4, TRUE);

        /* An address that the machine does not have is left out, but it does not open the others */
        ok(change_address(ABSENT_ADDRESS, TRUE) == NO_ERROR, "192.0.2.1 was not added\n");
        check_listener(59874, 4, TRUE);
        ok(change_address(0x7f00000a, FALSE) == NO_ERROR, "127.0.0.10 was not deleted\n");
        check_listener(59874, 0, FALSE);

        ok(change_address(0x7f000009, TRUE) == NO_ERROR, "127.0.0.9 was not added\n");
        ok(change_address(ABSENT_ADDRESS, FALSE) == NO_ERROR, "192.0.2.1 was not deleted\n");
        check_listener(59874, 2, TRUE);
        WSACleanup();
    }
    HttpTerminate(HTTP_INITIALIZE_SERVER, NULL);
}

#define WRITERS 2
#define ROUNDS 20
#define OWN_ADDRESSES 4
#define SHARED_ADDRESS 0x7f0000c8

static ULONG own_address(ULONG writer, ULONG i)
{
    return 0x7f000000 + 100 + writer * OWN_ADDRESSES + i;
}

/* One of the processes that change the list at the same time. All of them wait for each other before every step. */
static void run_writer(ULONG writer, const char *name)
{
    HANDLE start[2], ready[2], shared;
    char text[96];
    ULONG round, step, i, ret;

    for (i = 0; i < 2; i++)
    {
        sprintf(text, "%s-start%lu", name, i);
        start[i] = OpenEventA(SYNCHRONIZE, FALSE, text);
        sprintf(text, "%s-ready%lu", name, i);
        ready[i] = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE, FALSE, text);
        ok(start[i] && ready[i], "the events cannot be opened, error %lu\n", GetLastError());
        if (!start[i] || !ready[i])
            return;
    }
    sprintf(text, "%s-shared", name);
    shared = OpenSemaphoreA(SEMAPHORE_MODIFY_STATE, FALSE, text);
    ok(shared != NULL, "got error %lu\n", GetLastError());

    for (round = 0; round < ROUNDS; round++)
    {
        for (step = 0; step < 2; step++)
        {
            ReleaseSemaphore(ready[step], 1, NULL);
            if (WaitForSingleObject(start[step], 60000) != WAIT_OBJECT_0)
            {
                ok(FALSE, "round %lu step %lu did not start\n", round, step);
                return;
            }
            for (i = 0; i < OWN_ADDRESSES; i++)
            {
                ret = change_address(own_address(writer, i), step == 0);
                ok(ret == NO_ERROR, "round %lu step %lu address %lu: got %lu\n", round, step, i, ret);
            }
            ret = change_address(SHARED_ADDRESS, step == 0);
            ok(ret == NO_ERROR || ret == (step == 0 ? ERROR_ALREADY_EXISTS : ERROR_FILE_NOT_FOUND),
               "round %lu step %lu: got %lu\n", round, step, ret);
            if (!ret)
                ReleaseSemaphore(shared, 1, NULL);
        }
    }
    ReleaseSemaphore(ready[0], 1, NULL);
}

static BOOL wait_for_writers(HANDLE ready)
{
    ULONG i;

    for (i = 0; i < WRITERS; i++)
    {
        if (WaitForSingleObject(ready, 60000) != WAIT_OBJECT_0)
            return FALSE;
    }
    return TRUE;
}

/*
 * No change of one process is lost while another one changes the list. Call only while 127.0.0.9 is the whole list: the
 * test deletes its own addresses at the end, and 127.0.0.9 stands for a setting that was there before.
 */
static void test_concurrent_writers(BOOL can_start)
{
    HANDLE start[2], ready[2], shared;
    PROCESS_INFORMATION process[WRITERS];
    STARTUPINFOA startup = { sizeof(startup) };
    char name[64], text[96], command[MAX_PATH + 128], **argv;
    ULONG round, step, writer, i, before, winners, started = 0;
    BOOL running;

    before = count_listed();
    ok(before == 1, "got %lu addresses\n", before);
    if (before != 1)
        return;
    sprintf(name, "libernt-http-%lx-%lx", GetCurrentProcessId(), GetTickCount());
    for (i = 0; i < 2; i++)
    {
        sprintf(text, "%s-start%lu", name, i);
        start[i] = CreateEventA(NULL, TRUE, FALSE, text);
        sprintf(text, "%s-ready%lu", name, i);
        ready[i] = CreateSemaphoreA(NULL, 0, WRITERS, text);
        ok(start[i] && ready[i], "got error %lu\n", GetLastError());
    }
    sprintf(text, "%s-shared", name);
    shared = CreateSemaphoreA(NULL, 0, WRITERS, text);
    ok(shared != NULL, "got error %lu\n", GetLastError());

    winetest_get_mainargs(&argv);
    for (writer = 0; writer < WRITERS; writer++)
    {
        /* A writer that cannot be started takes the way of an early failure */
        sprintf(command, "\"%s%s\" ServiceConfig writer %lu %s", argv[0], can_start ? "" : ".missing", writer, name);
        if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process[writer]))
        {
            ok(!can_start, "the writer was not started, error %lu\n", GetLastError());
            break;
        }
        started++;
    }

    running = started == WRITERS && wait_for_writers(ready[0]);
    ok(running == can_start, "the writers are %sready\n", running ? "" : "not ");
    for (round = 0; running && round < ROUNDS; round++)
    {
        for (step = 0; running && step < 2; step++)
        {
            /* The next step is ready when the writers have ended this one */
            ResetEvent(start[!step]);
            SetEvent(start[step]);
            running = wait_for_writers(ready[!step]);
            ok(running, "round %lu step %lu did not end\n", round, step);
            if (!running)
                break;
            for (winners = 0; WaitForSingleObject(shared, 0) == WAIT_OBJECT_0; winners++) ;
            ok(winners == 1, "round %lu step %lu: %lu writers changed the same address\n", round, step, winners);
            ok(is_listed(htonl(SHARED_ADDRESS)) == (step == 0), "round %lu step %lu: wrong shared address\n", round, step);
            for (writer = 0; writer < WRITERS; writer++)
            {
                for (i = 0; i < OWN_ADDRESSES; i++)
                    ok(is_listed(htonl(own_address(writer, i))) == (step == 0), "round %lu step %lu: change %lu of writer %lu is lost\n",
                       round, step, i, writer);
            }
            i = count_listed();
            ok(i == before + (step == 0 ? WRITERS * OWN_ADDRESSES + 1 : 0), "round %lu step %lu: %lu addresses\n", round, step, i);
        }
    }

    for (writer = 0; writer < started; writer++)
    {
        if (!running)
            TerminateProcess(process[writer].hProcess, 1);
        wait_child_process(process[writer].hProcess);
        CloseHandle(process[writer].hProcess);
        CloseHandle(process[writer].hThread);
    }
    for (writer = 0; writer < WRITERS; writer++)
    {
        for (i = 0; i < OWN_ADDRESSES; i++)
            change_address(own_address(writer, i), FALSE);
    }
    change_address(SHARED_ADDRESS, FALSE);
    ok(is_listed(htonl(0x7f000009)) && count_listed() == 1, "the address from before is gone or not alone\n");
    CloseHandle(shared);
    for (i = 0; i < 2; i++)
    {
        CloseHandle(start[i]);
        CloseHandle(ready[i]);
    }
}

static void test_listen_list(void)
{
    HTTP_SERVICE_CONFIG_IP_LISTEN_PARAM param;
    SOCKADDR_IN address;
    BOOL empty;
    ULONG ret;

    /* While the address is listed, the HTTP servers of the machine cannot open a port on another one */
    if (!IsDisposableMachine())
        return;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(0x7f000009);
    param.AddrLength = sizeof(address);
    param.pAddress = (SOCKADDR *)&address;

    if (is_listed(address.sin_addr.s_addr))
    {
        skip("the address is already listed\n");
        return;
    }
    empty = count_listed() == 0;
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
    if (ret == ERROR_ACCESS_DENIED)
    {
        skip("no administrator rights\n");
        return;
    }
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
    {
        ok(!is_listed(address.sin_addr.s_addr), "a refused address is listed\n");
        return;
    }
    ok(is_listed(address.sin_addr.s_addr), "the address is not listed\n");
    ret = HttpSetServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
    ok(ret == ERROR_ALREADY_EXISTS, "got %lu\n", ret);
    /* These tests add and delete other addresses, which must not belong to anybody */
    if (empty)
    {
        test_concurrent_writers(FALSE);
        test_concurrent_writers(TRUE);
        test_limited_listener();
    }
    else
        skip("other addresses are listed\n");
    ret = HttpDeleteServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(!is_listed(address.sin_addr.s_addr), "the address is still listed\n");
}

START_TEST(ServiceConfig)
{
    HTTPAPI_VERSION version = HTTPAPI_VERSION_1;
    char **argv;
    ULONG ret;
    int argc;

    argc = winetest_get_mainargs(&argv);
    ret = HttpInitialize(version, HTTP_INITIALIZE_CONFIG, NULL);
    ok(ret == NO_ERROR, "HttpInitialize returned %lu\n", ret);
    if (ret)
        return;
    if (argc >= 5 && !strcmp(argv[2], "writer"))
    {
        run_writer(strtoul(argv[3], NULL, 10), argv[4]);
        HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
        return;
    }
    if (argc >= 5 && !strcmp(argv[2], "record"))
    {
        run_record_writer(strtoul(argv[3], NULL, 10), argv[4]);
        HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
        return;
    }
    swprintf(test_url, ARRAYSIZE(test_url), L"http://+:59873/libernt-%lx-%lx/", GetCurrentProcessId(), GetTickCount());
    swprintf(test_host, ARRAYSIZE(test_host), L"libernt-%lx-%lx.test", GetCurrentProcessId(), GetTickCount());
    test_url_acl();
    test_sni();
    test_record_writers();
    test_missing_certificate();
    test_listen_list();
    HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
}
