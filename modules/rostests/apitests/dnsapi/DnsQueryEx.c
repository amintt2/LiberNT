/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for DnsQueryEx, DnsQueryRaw, their cancellation and the servers of an application
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windns.h>
#include <apitest.h>

static DNS_STATUS (WINAPI *pDnsQueryEx)(PDNS_QUERY_REQUEST, PDNS_QUERY_RESULT, PDNS_QUERY_CANCEL);
static DNS_STATUS (WINAPI *pDnsCancelQuery)(PDNS_QUERY_CANCEL);
static DNS_STATUS (WINAPI *pDnsQueryRaw)(DNS_QUERY_RAW_REQUEST *, DNS_QUERY_RAW_CANCEL *);
static VOID (WINAPI *pDnsQueryRawResultFree)(DNS_QUERY_RAW_RESULT *);
static DWORD (__cdecl *pDnsGetApplicationSettings)(DWORD *, DNS_CUSTOM_SERVER **, DNS_APPLICATION_SETTINGS *);
static DWORD (__cdecl *pDnsSetApplicationSettings)(DWORD, const DNS_CUSTOM_SERVER *, const DNS_APPLICATION_SETTINGS *);
static VOID (__cdecl *pDnsFreeCustomServers)(DWORD *, DNS_CUSTOM_SERVER **);

static SOCKET ServerSocket;
static SOCKADDR_IN ServerAddress;
static HANDLE SilentAsked;
static LONG Asked;

typedef struct
{
    HANDLE Done;
    LONG Calls;
    PDNS_QUERY_RESULT Results;
    DNS_QUERY_RAW_RESULT *Raw;
} CALL;

static DWORD WINAPI ServerThread(LPVOID context)
{
    UCHAR packet[600];
    SOCKADDR_IN from;
    int length, fromLength;

    for (;;)
    {
        static const UCHAR answer[] = { 0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 10, 0, 0, 7 };

        fromLength = sizeof(from);
        length = recvfrom(ServerSocket, (char *)packet, sizeof(packet) - sizeof(answer), 0, (SOCKADDR *)&from, &fromLength);
        if (length <= 0)
            return 0;
        InterlockedIncrement(&Asked);
        if (length > 19 && packet[12] == 6 && !memcmp(packet + 13, "silent", 6))
        {
            SetEvent(SilentAsked);
            continue;
        }
        packet[2] |= 0x80;
        packet[3] = 0x80;
        if (packet[12] == 2 && !memcmp(packet + 13, "nx", 2))
        {
            packet[3] |= 3;
        }
        else
        {
            packet[7] = 1;
            memcpy(packet + length, answer, sizeof(answer));
            length += sizeof(answer);
        }
        sendto(ServerSocket, (char *)packet, length, 0, (SOCKADDR *)&from, fromLength);
    }
}

static VOID WINAPI Completed(PVOID context, PDNS_QUERY_RESULT results)
{
    CALL *call = context;

    call->Results = results;
    InterlockedIncrement(&call->Calls);
    SetEvent(call->Done);
}

static VOID WINAPI RawCompleted(VOID *context, DNS_QUERY_RAW_RESULT *results)
{
    CALL *call = context;

    call->Raw = results;
    InterlockedIncrement(&call->Calls);
    SetEvent(call->Done);
}

static void Prepare(DNS_QUERY_REQUEST *request, DNS_QUERY_RESULT *results, DNS_ADDR_ARRAY *servers, PCWSTR name)
{
    memset(request, 0, sizeof(*request));
    memset(results, 0, sizeof(*results));
    memset(servers, 0, sizeof(*servers));
    servers->MaxCount = servers->AddrCount = 1;
    servers->Family = AF_INET;
    memcpy(servers->AddrArray[0].MaxSa, &ServerAddress, sizeof(ServerAddress));
    request->Version = DNS_QUERY_REQUEST_VERSION1;
    request->QueryName = name;
    request->QueryType = DNS_TYPE_A;
    request->QueryOptions = DNS_QUERY_BYPASS_CACHE;
    request->pDnsServerList = servers;
    results->Version = DNS_QUERY_RESULTS_VERSION1;
}

static void test_Synchronous(void)
{
    DNS_QUERY_REQUEST request;
    DNS_QUERY_RESULT results;
    DNS_ADDR_ARRAY servers;
    CALL call = { 0 };
    DNS_STATUS status;

    Prepare(&request, &results, &servers, L"host.test.example");
    ok(pDnsQueryEx(NULL, &results, NULL) == ERROR_INVALID_PARAMETER, "a NULL request was accepted\n");
    ok(pDnsQueryEx(&request, NULL, NULL) == ERROR_INVALID_PARAMETER, "NULL results were accepted\n");
    results.Version = 0;
    ok(pDnsQueryEx(&request, &results, NULL) == ERROR_INVALID_PARAMETER, "results of version 0 were accepted\n");
    results.Version = DNS_QUERY_RESULTS_VERSION1;
    request.Version = 0;
    ok(pDnsQueryEx(&request, &results, NULL) == ERROR_INVALID_PARAMETER, "a request of version 0 was accepted\n");
    request.Version = DNS_QUERY_REQUEST_VERSION1;

    status = pDnsQueryEx(&request, &results, NULL);
    ok(status == ERROR_SUCCESS && results.QueryStatus == ERROR_SUCCESS, "status %ld, %ld\n", status, results.QueryStatus);
    ok(results.pQueryRecords != NULL, "no records\n");
    if (results.pQueryRecords)
    {
        ok(results.pQueryRecords->Data.A.IpAddress == 0x0700000A, "address %#lx\n", results.pQueryRecords->Data.A.IpAddress);
        DnsRecordListFree(results.pQueryRecords, DnsFreeRecordList);
    }

    Prepare(&request, &results, &servers, L"nx.test.example");
    status = pDnsQueryEx(&request, &results, NULL);
    ok(status == DNS_ERROR_RCODE_NAME_ERROR && !results.pQueryRecords, "status %ld records %p\n", status, results.pQueryRecords);

    call.Done = CreateEventW(NULL, TRUE, FALSE, NULL);
    Prepare(&request, &results, &servers, L"127.0.0.1");
    request.pQueryCompletionCallback = Completed;
    request.pQueryContext = &call;
    status = pDnsQueryEx(&request, &results, NULL);
    ok(status == ERROR_SUCCESS && results.pQueryRecords, "status %ld records %p\n", status, results.pQueryRecords);
    ok(!call.Calls, "an address was answered through the callback\n");
    DnsRecordListFree(results.pQueryRecords, DnsFreeRecordList);
    Prepare(&request, &results, &servers, NULL);
    request.pQueryCompletionCallback = Completed;
    request.pQueryContext = &call;
    status = pDnsQueryEx(&request, &results, NULL);
    ok(status == ERROR_SUCCESS && results.pQueryRecords, "status %ld records %p\n", status, results.pQueryRecords);
    ok(!call.Calls, "the local name was answered through the callback\n");
    DnsRecordListFree(results.pQueryRecords, DnsFreeRecordList);
    CloseHandle(call.Done);
}

static void test_Asynchronous(void)
{
    DNS_QUERY_REQUEST request;
    DNS_QUERY_RESULT results;
    DNS_QUERY_CANCEL cancel;
    DNS_ADDR_ARRAY servers;
    CALL call = { 0 };
    DNS_STATUS status;

    call.Done = CreateEventW(NULL, FALSE, FALSE, NULL);
    Prepare(&request, &results, &servers, L"host.test.example");
    request.pQueryCompletionCallback = Completed;
    request.pQueryContext = &call;
    status = pDnsQueryEx(&request, &results, &cancel);
    ok(status == DNS_REQUEST_PENDING, "status %ld\n", status);
    if (status == DNS_REQUEST_PENDING)
    {
        ok(WaitForSingleObject(call.Done, 30000) == WAIT_OBJECT_0, "no callback\n");
        ok(call.Calls == 1 && call.Results == &results, "calls %ld results %p\n", call.Calls, call.Results);
        ok(results.QueryStatus == ERROR_SUCCESS && results.pQueryRecords, "status %ld\n", results.QueryStatus);
        if (results.pQueryRecords)
        {
            ok(results.pQueryRecords->Data.A.IpAddress == 0x0700000A, "address %#lx\n", results.pQueryRecords->Data.A.IpAddress);
            DnsRecordListFree(results.pQueryRecords, DnsFreeRecordList);
        }
    }

    ok(pDnsCancelQuery != NULL, "DnsCancelQuery is not exported\n");
    if (pDnsCancelQuery)
    {
        Prepare(&request, &results, &servers, L"silent.test.example");
        request.pQueryCompletionCallback = Completed;
        request.pQueryContext = &call;
        call.Calls = 0;
        status = pDnsQueryEx(&request, &results, &cancel);
        ok(status == DNS_REQUEST_PENDING, "status %ld\n", status);
        ok(WaitForSingleObject(SilentAsked, 30000) == WAIT_OBJECT_0, "the server was not asked\n");
        status = pDnsCancelQuery(&cancel);
        ok(status == ERROR_SUCCESS, "status %ld\n", status);
        ok(WaitForSingleObject(call.Done, 30000) == WAIT_OBJECT_0, "no callback\n");
        ok(call.Calls == 1 && results.QueryStatus == ERROR_CANCELLED && !results.pQueryRecords, "calls %ld status %ld\n",
           call.Calls, results.QueryStatus);
    }
    CloseHandle(call.Done);
}

static void test_Raw(void)
{
    WCHAR name[] = L"host.test.example";
    DNS_QUERY_RAW_REQUEST request;
    DNS_QUERY_RAW_CANCEL cancel;
    DNS_CUSTOM_SERVER server;
    CALL call = { 0 };
    DNS_STATUS status;

    ok(pDnsQueryRaw && pDnsQueryRawResultFree, "DnsQueryRaw is not exported\n");
    if (!pDnsQueryRaw || !pDnsQueryRawResultFree)
        return;
    memset(&server, 0, sizeof(server));
    server.dwServerType = DNS_CUSTOM_SERVER_TYPE_UDP;
    memcpy(server.MaxSa, &ServerAddress, sizeof(ServerAddress));
    memset(&request, 0, sizeof(request));
    request.version = DNS_QUERY_RAW_REQUEST_VERSION1;
    request.resultsVersion = DNS_QUERY_RAW_RESULTS_VERSION1;
    request.dnsQueryName = name;
    request.dnsQueryType = DNS_TYPE_A;
    request.queryContext = &call;
    request.customServersSize = 1;
    request.customServers = &server;
    ok(pDnsQueryRaw(&request, &cancel) == ERROR_INVALID_PARAMETER, "a request without a callback was accepted\n");
    request.queryCompletionCallback = RawCompleted;
    call.Done = CreateEventW(NULL, FALSE, FALSE, NULL);
    status = pDnsQueryRaw(&request, &cancel);
    ok(status == DNS_REQUEST_PENDING, "status %ld\n", status);
    if (status == DNS_REQUEST_PENDING)
    {
        ok(WaitForSingleObject(call.Done, 30000) == WAIT_OBJECT_0, "no callback\n");
        ok(call.Raw != NULL, "no result\n");
        if (call.Raw)
        {
            ok(call.Raw->queryStatus == ERROR_SUCCESS, "status %ld\n", call.Raw->queryStatus);
            ok(call.Raw->queryRawResponseSize == 12 + 19 + 4 + 16, "size %lu\n", call.Raw->queryRawResponseSize);
            ok(call.Raw->queryRecords && call.Raw->queryRecords->Data.A.IpAddress == 0x0700000A, "wrong record\n");
            ok(call.Raw->protocol == DNS_PROTOCOL_UDP, "protocol %lu\n", call.Raw->protocol);
            pDnsQueryRawResultFree(call.Raw);
        }
    }
    CloseHandle(call.Done);
}

static void test_ApplicationSettings(void)
{
    DNS_APPLICATION_SETTINGS settings = { DNS_APP_SETTINGS_VERSION1, DNS_APP_SETTINGS_EXCLUSIVE_SERVERS };
    DNS_CUSTOM_SERVER server, *copy = NULL;
    PDNS_RECORD records = NULL;
    DWORD count = 0, error;
    DNS_STATUS status;
    LONG before;

    ok(pDnsGetApplicationSettings && pDnsSetApplicationSettings && pDnsFreeCustomServers, "the settings functions are not exported\n");
    if (!pDnsGetApplicationSettings || !pDnsSetApplicationSettings || !pDnsFreeCustomServers)
        return;
    memset(&server, 0, sizeof(server));
    ok(pDnsSetApplicationSettings(1, &server, NULL) == ERROR_INVALID_PARAMETER, "a server without a type was accepted\n");
    server.dwServerType = DNS_CUSTOM_SERVER_TYPE_UDP;
    memcpy(server.MaxSa, &ServerAddress, sizeof(ServerAddress));
    error = pDnsSetApplicationSettings(1, &server, &settings);
    ok(error == ERROR_SUCCESS, "error %lu\n", error);
    memset(&settings, 0, sizeof(settings));
    error = pDnsGetApplicationSettings(&count, &copy, &settings);
    ok(error == ERROR_SUCCESS && count == 1 && copy, "error %lu count %lu\n", error, count);
    ok(settings.Flags == DNS_APP_SETTINGS_EXCLUSIVE_SERVERS, "flags %#I64x\n", settings.Flags);
    if (copy)
        ok(!memcmp(copy->MaxSa, server.MaxSa, sizeof(server.MaxSa)), "wrong address\n");
    pDnsFreeCustomServers(&count, &copy);
    ok(!count && !copy, "count %lu servers %p\n", count, copy);

    before = Asked;
    status = DnsQuery_W(L"app.test.example", DNS_TYPE_A, DNS_QUERY_BYPASS_CACHE, NULL, &records, NULL);
    ok(status == ERROR_SUCCESS && records && records->Data.A.IpAddress == 0x0700000A, "status %ld\n", status);
    ok(Asked == before + 1, "the server was asked %ld times\n", Asked - before);
    if (records)
        DnsRecordListFree(records, DnsFreeRecordList);
    error = pDnsSetApplicationSettings(0, NULL, NULL);
    ok(error == ERROR_SUCCESS, "error %lu\n", error);
    error = pDnsGetApplicationSettings(&count, &copy, NULL);
    ok(error == ERROR_SUCCESS && !count && !copy, "error %lu count %lu\n", error, count);
}

START_TEST(DnsQueryEx)
{
    HMODULE module = GetModuleHandleW(L"dnsapi.dll");
    int length = sizeof(ServerAddress);
    HANDLE thread;
    WSADATA data;

    pDnsQueryEx = (void *)GetProcAddress(module, "DnsQueryEx");
    pDnsCancelQuery = (void *)GetProcAddress(module, "DnsCancelQuery");
    pDnsQueryRaw = (void *)GetProcAddress(module, "DnsQueryRaw");
    pDnsQueryRawResultFree = (void *)GetProcAddress(module, "DnsQueryRawResultFree");
    pDnsGetApplicationSettings = (void *)GetProcAddress(module, "DnsGetApplicationSettings");
    pDnsSetApplicationSettings = (void *)GetProcAddress(module, "DnsSetApplicationSettings");
    pDnsFreeCustomServers = (void *)GetProcAddress(module, "DnsFreeCustomServers");
    ok(pDnsQueryEx != NULL, "DnsQueryEx is not exported\n");
    if (!pDnsQueryEx || WSAStartup(MAKEWORD(2, 2), &data))
        return;

    ServerSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ServerAddress.sin_family = AF_INET;
    ServerAddress.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ok(!bind(ServerSocket, (SOCKADDR *)&ServerAddress, sizeof(ServerAddress)), "bind failed %d\n", WSAGetLastError());
    ok(!getsockname(ServerSocket, (SOCKADDR *)&ServerAddress, &length), "getsockname failed %d\n", WSAGetLastError());
    SilentAsked = CreateEventW(NULL, FALSE, FALSE, NULL);
    thread = CreateThread(NULL, 0, ServerThread, NULL, 0, NULL);

    test_Synchronous();
    test_Asynchronous();
    test_Raw();
    test_ApplicationSettings();

    closesocket(ServerSocket);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CloseHandle(SilentAsked);
    WSACleanup();
}
