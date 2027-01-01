/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for DNS-SD services and multicast DNS queries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windns.h>
#include <apitest.h>

#define SERVICE_TYPE L"_libernt-test._tcp.local"
#define SERVICE_PORT 4711
#define WAIT_TIME 20000

static DNS_STATUS (WINAPI *pDnsServiceBrowse)(PDNS_SERVICE_BROWSE_REQUEST, PDNS_SERVICE_CANCEL);
static DNS_STATUS (WINAPI *pDnsServiceBrowseCancel)(PDNS_SERVICE_CANCEL);
static DNS_STATUS (WINAPI *pDnsServiceResolve)(PDNS_SERVICE_RESOLVE_REQUEST, PDNS_SERVICE_CANCEL);
static DNS_STATUS (WINAPI *pDnsServiceResolveCancel)(PDNS_SERVICE_CANCEL);
static DWORD (WINAPI *pDnsServiceRegister)(PDNS_SERVICE_REGISTER_REQUEST, PDNS_SERVICE_CANCEL);
static DWORD (WINAPI *pDnsServiceRegisterCancel)(PDNS_SERVICE_CANCEL);
static DWORD (WINAPI *pDnsServiceDeRegister)(PDNS_SERVICE_REGISTER_REQUEST, PDNS_SERVICE_CANCEL);
static DNS_STATUS (WINAPI *pDnsStartMulticastQuery)(PMDNS_QUERY_REQUEST, PMDNS_QUERY_HANDLE);
static DNS_STATUS (WINAPI *pDnsStopMulticastQuery)(PMDNS_QUERY_HANDLE);
static PDNS_SERVICE_INSTANCE (WINAPI *pDnsServiceConstructInstance)(PCWSTR, PCWSTR, PIP4_ADDRESS, PIP6_ADDRESS, WORD, WORD,
                                                                    WORD, DWORD, PCWSTR *, PCWSTR *);
static VOID (WINAPI *pDnsServiceFreeInstance)(PDNS_SERVICE_INSTANCE);

static WCHAR ServiceName[100];

typedef struct
{
    HANDLE Found;
    HANDLE Gone;
    HANDLE Cancelled;
} SEARCH;

typedef struct
{
    HANDLE Done;
    DWORD Status;
    LONG Calls;
    PDNS_SERVICE_INSTANCE Instance;
} CALL;

static void Inspect(SEARCH *search, DNS_STATUS status, PDNS_RECORD records)
{
    PDNS_RECORDW record;

    if (status == ERROR_CANCELLED)
        SetEvent(search->Cancelled);
    for (record = (PDNS_RECORDW)records; record; record = record->pNext)
    {
        if (record->wType == DNS_TYPE_PTR && !_wcsicmp(record->pName, SERVICE_TYPE) &&
            !_wcsicmp(record->Data.PTR.pNameHost, ServiceName))
            SetEvent(record->dwTtl ? search->Found : search->Gone);
    }
}

static VOID WINAPI Browsed(DWORD status, PVOID context, PDNS_RECORD records)
{
    Inspect(context, status, records);
    DnsRecordListFree(records, DnsFreeRecordList);
}

static VOID WINAPI Answered(PVOID context, PMDNS_QUERY_HANDLE handle, PDNS_QUERY_RESULT results)
{
    Inspect(context, results->QueryStatus, results->pQueryRecords);
    DnsRecordListFree(results->pQueryRecords, DnsFreeRecordList);
}

static VOID WINAPI Completed(DWORD status, PVOID context, PDNS_SERVICE_INSTANCE instance)
{
    CALL *call = context;

    call->Status = status;
    call->Instance = instance;
    InterlockedIncrement(&call->Calls);
    SetEvent(call->Done);
}

static BOOL HasMulticastInterface(void)
{
    IP_ADAPTER_ADDRESSES *adapters = NULL, *adapter;
    ULONG size = 0;
    BOOL found = FALSE;

    if (GetAdaptersAddresses(AF_INET, 0, NULL, NULL, &size) != ERROR_BUFFER_OVERFLOW)
        return FALSE;
    size += 4096;
    adapters = malloc(size);
    if (adapters && !GetAdaptersAddresses(AF_INET, 0, NULL, adapters, &size))
    {
        for (adapter = adapters; adapter; adapter = adapter->Next)
        {
            if (adapter->IfType != IF_TYPE_SOFTWARE_LOOPBACK && adapter->OperStatus == IfOperStatusUp &&
                !(adapter->Flags & IP_ADAPTER_NO_MULTICAST) && adapter->FirstUnicastAddress)
                found = TRUE;
        }
    }
    free(adapters);
    return found;
}

static void TestParameters(PDNS_SERVICE_INSTANCE instance)
{
    DNS_SERVICE_BROWSE_REQUEST browse = { DNS_QUERY_REQUEST_VERSION1, 0, SERVICE_TYPE };
    DNS_SERVICE_RESOLVE_REQUEST resolve = { DNS_QUERY_REQUEST_VERSION1, 0, ServiceName, Completed };
    DNS_SERVICE_REGISTER_REQUEST service = { DNS_QUERY_REQUEST_VERSION1, 0, instance };
    MDNS_QUERY_REQUEST query = { DNS_QUERY_REQUEST_VERSION1 };
    DNS_SERVICE_CANCEL cancel = { NULL };
    MDNS_QUERY_HANDLE handle;

    ok_long(pDnsServiceBrowse(NULL, &cancel), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceBrowse(&browse, &cancel), ERROR_INVALID_PARAMETER);
    browse.pBrowseCallback = Browsed;
    browse.Version = 0;
    ok_long(pDnsServiceBrowse(&browse, &cancel), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceResolve(NULL, &cancel), ERROR_INVALID_PARAMETER);
    resolve.QueryName = NULL;
    ok_long(pDnsServiceResolve(&resolve, &cancel), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceRegister(NULL, NULL), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceRegister(&service, NULL), ERROR_INVALID_PARAMETER);
    ok_long(pDnsStartMulticastQuery(NULL, &handle), ERROR_INVALID_PARAMETER);
    ok_long(pDnsStartMulticastQuery(&query, &handle), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceBrowseCancel(NULL), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceResolveCancel(NULL), ERROR_INVALID_PARAMETER);
    ok_long(pDnsServiceRegisterCancel(NULL), ERROR_INVALID_PARAMETER);
}

static void TestResolve(void)
{
    DNS_SERVICE_RESOLVE_REQUEST request = { DNS_QUERY_REQUEST_VERSION1, 0, ServiceName, Completed };
    DNS_SERVICE_CANCEL cancel = { NULL };
    CALL call = { CreateEventW(NULL, FALSE, FALSE, NULL) };
    DWORD i;
    BOOL path = FALSE;

    request.pQueryContext = &call;
    ok_long(pDnsServiceResolve(&request, &cancel), DNS_REQUEST_PENDING);
    ok_long(WaitForSingleObject(call.Done, WAIT_TIME), WAIT_OBJECT_0);
    ok_long(call.Calls, 1);
    ok_long(call.Status, ERROR_SUCCESS);
    ok(call.Instance != NULL, "No instance\n");
    if (call.Instance)
    {
        ok(!_wcsicmp(call.Instance->pszInstanceName, ServiceName), "Got %S\n", call.Instance->pszInstanceName);
        ok_int(call.Instance->wPort, SERVICE_PORT);
        ok(call.Instance->pszHostName && *call.Instance->pszHostName, "No host name\n");
        ok(call.Instance->ip4Address || call.Instance->ip6Address, "No address\n");
        ok_long(call.Instance->dwPropertyCount, 1);
        for (i = 0; i < call.Instance->dwPropertyCount; i++)
            path |= !wcscmp(call.Instance->keys[i], L"path") && call.Instance->values[i] &&
                    !wcscmp(call.Instance->values[i], L"/a=b");
        ok(path, "Property not found\n");
        pDnsServiceFreeInstance(call.Instance);
    }
    CloseHandle(call.Done);
}

static void TestCancelledResolve(void)
{
    static WCHAR missing[] = L"missing." SERVICE_TYPE;
    DNS_SERVICE_RESOLVE_REQUEST request = { DNS_QUERY_REQUEST_VERSION1, 0, missing, Completed };
    DNS_SERVICE_CANCEL cancel = { NULL };
    CALL call = { CreateEventW(NULL, FALSE, FALSE, NULL) };

    request.pQueryContext = &call;
    ok_long(pDnsServiceResolve(&request, &cancel), DNS_REQUEST_PENDING);
    ok_long(pDnsServiceResolveCancel(&cancel), ERROR_SUCCESS);
    ok_long(WaitForSingleObject(call.Done, WAIT_TIME), WAIT_OBJECT_0);
    ok_long(call.Calls, 1);
    ok_long(call.Status, ERROR_CANCELLED);
    ok(!call.Instance, "Got an instance\n");
    CloseHandle(call.Done);
}

static void OpenSearch(SEARCH *search)
{
    search->Found = CreateEventW(NULL, TRUE, FALSE, NULL);
    search->Gone = CreateEventW(NULL, TRUE, FALSE, NULL);
    search->Cancelled = CreateEventW(NULL, TRUE, FALSE, NULL);
}

static void CloseSearch(SEARCH *search)
{
    CloseHandle(search->Found);
    CloseHandle(search->Gone);
    CloseHandle(search->Cancelled);
}

static void TestService(PDNS_SERVICE_INSTANCE instance)
{
    DNS_SERVICE_REGISTER_REQUEST service = { DNS_QUERY_REQUEST_VERSION1, 0, instance, Completed };
    DNS_SERVICE_BROWSE_REQUEST browse = { DNS_QUERY_REQUEST_VERSION1, 0, SERVICE_TYPE };
    MDNS_QUERY_REQUEST query = { DNS_QUERY_REQUEST_VERSION1 };
    DNS_SERVICE_CANCEL browseCancel = { NULL }, registerCancel = { NULL };
    MDNS_QUERY_HANDLE handle;
    SEARCH browseSearch, querySearch;
    CALL call = { CreateEventW(NULL, FALSE, FALSE, NULL) };
    DNS_STATUS status;

    OpenSearch(&browseSearch);
    OpenSearch(&querySearch);

    service.pQueryContext = &call;
    ok_long(pDnsServiceRegister(&service, &registerCancel), DNS_REQUEST_PENDING);
    ok_long(WaitForSingleObject(call.Done, WAIT_TIME), WAIT_OBJECT_0);
    ok_long(call.Calls, 1);
    ok_long(call.Status, ERROR_SUCCESS);
    ok(call.Instance && !_wcsicmp(call.Instance->pszInstanceName, ServiceName), "Wrong instance\n");
    if (call.Instance)
        pDnsServiceFreeInstance(call.Instance);
    call.Instance = NULL;

    browse.pBrowseCallback = Browsed;
    browse.pQueryContext = &browseSearch;
    ok_long(pDnsServiceBrowse(&browse, &browseCancel), DNS_REQUEST_PENDING);
    ok_long(WaitForSingleObject(browseSearch.Found, WAIT_TIME), WAIT_OBJECT_0);

    query.Query = SERVICE_TYPE;
    query.QueryType = DNS_TYPE_PTR;
    query.QueryOptions = DNS_QUERY_STANDARD;
    query.pQueryCallback = Answered;
    query.pQueryContext = &querySearch;
    memset(&handle, 0, sizeof(handle));
    status = pDnsStartMulticastQuery(&query, &handle);
    ok_long(status, ERROR_SUCCESS);
    ok_long(WaitForSingleObject(querySearch.Found, WAIT_TIME), WAIT_OBJECT_0);

    TestResolve();
    TestCancelledResolve();

    if (!status)
        ok_long(pDnsStopMulticastQuery(&handle), ERROR_SUCCESS);

    ok_long(pDnsServiceDeRegister(&service, NULL), DNS_REQUEST_PENDING);
    ok_long(WaitForSingleObject(call.Done, WAIT_TIME), WAIT_OBJECT_0);
    ok_long(call.Calls, 2);
    ok_long(call.Status, ERROR_SUCCESS);
    if (call.Instance)
        pDnsServiceFreeInstance(call.Instance);
    ok_long(WaitForSingleObject(browseSearch.Gone, WAIT_TIME), WAIT_OBJECT_0);

    ok_long(pDnsServiceBrowseCancel(&browseCancel), ERROR_SUCCESS);
    ok_long(WaitForSingleObject(browseSearch.Cancelled, WAIT_TIME), WAIT_OBJECT_0);

    CloseSearch(&browseSearch);
    CloseSearch(&querySearch);
    CloseHandle(call.Done);
}

START_TEST(MulticastDns)
{
    PCWSTR keys[] = { L"path" }, values[] = { L"/a=b" };
    HMODULE dnsapi = LoadLibraryW(L"dnsapi.dll");
    PDNS_SERVICE_INSTANCE instance;
    WSADATA data;

#define GET(name) p##name = (PVOID)GetProcAddress(dnsapi, #name)
    GET(DnsServiceBrowse);
    GET(DnsServiceBrowseCancel);
    GET(DnsServiceResolve);
    GET(DnsServiceResolveCancel);
    GET(DnsServiceRegister);
    GET(DnsServiceRegisterCancel);
    GET(DnsServiceDeRegister);
    GET(DnsStartMulticastQuery);
    GET(DnsStopMulticastQuery);
    GET(DnsServiceConstructInstance);
    GET(DnsServiceFreeInstance);
#undef GET
    if (!pDnsServiceBrowse || !pDnsServiceBrowseCancel || !pDnsServiceResolve || !pDnsServiceResolveCancel ||
        !pDnsServiceRegister || !pDnsServiceRegisterCancel || !pDnsServiceDeRegister || !pDnsStartMulticastQuery ||
        !pDnsStopMulticastQuery || !pDnsServiceConstructInstance || !pDnsServiceFreeInstance)
    {
        ok(GetNTVersion() < _WIN32_WINNT_WIN10, "Multicast DNS functions are missing\n");
        skip("No multicast DNS\n");
        return;
    }

    ok_int(WSAStartup(MAKEWORD(2, 2), &data), 0);
    swprintf(ServiceName, ARRAYSIZE(ServiceName), L"Test %lu." SERVICE_TYPE, GetCurrentProcessId());
    instance = pDnsServiceConstructInstance(ServiceName, L"libernt-test.local", NULL, NULL, SERVICE_PORT, 0, 0, 1, keys, values);
    ok(instance != NULL, "No instance\n");
    if (instance)
    {
        TestParameters(instance);
        if (HasMulticastInterface())
            TestService(instance);
        else
            skip("No multicast interface is up\n");
        pDnsServiceFreeInstance(instance);
    }
    WSACleanup();
}
