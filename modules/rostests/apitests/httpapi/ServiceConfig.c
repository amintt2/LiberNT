/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the configuration records of the HTTP Server API
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdio.h>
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

/* Opens a port and connects to both loopback addresses */
static void check_listener(USHORT port, int first, int second)
{
    WCHAR url[64];
    HANDLE queue;
    ULONG ret;
    int error;

    ret = HttpCreateHttpHandle(&queue, 0);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (ret)
        return;
    swprintf(url, ARRAYSIZE(url), L"http://+:%u/libernt-listen/", port);
    ret = HttpAddUrl(queue, url, NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    if (!ret)
    {
        error = connect_to(0x7f000009, port);
        ok(error == first, "127.0.0.9: got %d\n", error);
        error = connect_to(INADDR_LOOPBACK, port);
        ok(error == second, "127.0.0.1: got %d\n", error);
        ret = HttpRemoveUrl(queue, url);
        ok(ret == NO_ERROR, "got %lu\n", ret);
    }
    CloseHandle(queue);
}

/* Call only while 127.0.0.9 is the whole list */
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
        check_listener(59874, 0, WSAECONNREFUSED);
        WSACleanup();
    }
    HttpTerminate(HTTP_INITIALIZE_SERVER, NULL);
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
    if (empty)
        test_limited_listener();
    else
        skip("other addresses are listed\n");
    ret = HttpDeleteServiceConfiguration(NULL, HttpServiceConfigIPListenList, &param, sizeof(param), NULL);
    ok(ret == NO_ERROR, "got %lu\n", ret);
    ok(!is_listed(address.sin_addr.s_addr), "the address is still listed\n");
}

START_TEST(ServiceConfig)
{
    HTTPAPI_VERSION version = HTTPAPI_VERSION_1;
    ULONG ret;

    ret = HttpInitialize(version, HTTP_INITIALIZE_CONFIG, NULL);
    ok(ret == NO_ERROR, "HttpInitialize returned %lu\n", ret);
    if (ret)
        return;
    swprintf(test_url, ARRAYSIZE(test_url), L"http://+:59873/libernt-%lx-%lx/", GetCurrentProcessId(), GetTickCount());
    swprintf(test_host, ARRAYSIZE(test_host), L"libernt-%lx-%lx.test", GetCurrentProcessId(), GetTickCount());
    test_url_acl();
    test_sni();
    test_missing_certificate();
    test_listen_list();
    HttpTerminate(HTTP_INITIALIZE_CONFIG, NULL);
}
