/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The counts and lengths of a query for the options of a DHCP lease
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <hostcrt.h>
#include <rosdhcp.h>

/* The service copies every option into the block it allocated last */
static VOID CheckedCopy(PVOID To, const VOID *From, SIZE_T Size);
#undef CopyMemory
#define CopyMemory CheckedCopy
#include "base/services/dhcpcsvc/dhcp/api.c"
#include <hostkernel32.h>

static struct client_lease lease;
static DHCP_ADAPTER adapter;
static int locked, locks, allocations;
static PUCHAR last;
static SIZE_T last_size;

/* What a query returns, in this order */
typedef struct { ULONG OptionId; BOOL IsVendor; ULONG Length; UCHAR Data[3]; } EXPECTED;
static const EXPECTED type_option = { 53, FALSE, 1, { 5 } };
static const EXPECTED vendor_options[] =
{
    { 1, TRUE, 2, { 7, 8 } },
    { 2, TRUE, 3, { 4, 5, 6 } },
    { 53, FALSE, 1, { 5 } },
};

static VOID
CheckedCopy(PVOID To, const VOID *From, SIZE_T Size)
{
    SIZE_T Offset = (ULONG_PTR)To - (ULONG_PTR)last;
    BOOL Inside = Offset <= last_size && Size <= last_size - Offset;

    HOST_CHECK(Inside);
    if (Inside)
        memcpy(To, From, Size);
}

VOID WINAPI EnterCriticalSection(LPCRITICAL_SECTION Section) { HOST_CHECK(!locked); locked = 1; locks++; }
VOID WINAPI LeaveCriticalSection(LPCRITICAL_SECTION Section) { HOST_CHECK(locked); locked = 0; }

PDHCP_ADAPTER AdapterFindName(const WCHAR *Name)
{
    HOST_CHECK(locked);
    return wcscmp(Name, L"net") ? NULL : &adapter;
}

void * __RPC_USER MIDL_user_allocate(SIZE_T Size)
{
    if (Size > 0x1000000)
        return NULL;
    allocations++;
    last_size = Size;
    last = malloc(Size);
    /* No option has this byte */
    memset(last, 0xCC, Size);
    return last;
}

void __RPC_USER MIDL_user_free(void *Pointer) { allocations--; free(Pointer); }

static DHCPCAPI_PARAMS list[513];

/* With repeat every result is the same option */
static void check_result(const DHCPCAPI_RESULT_ARRAY *result, const EXPECTED *expected, BOOL repeat)
{
    ULONG i, offset = 0;

    for (i = 0; i < result->ResultsCount; i++)
    {
        const DHCPCAPI_RESULTS *entry = &result->Results[i];
        const EXPECTED *option = &expected[repeat ? 0 : i];

        HOST_CHECK_MSG(entry->OptionId == option->OptionId && entry->IsVendor == option->IsVendor, "result %u", i);
        HOST_CHECK_MSG(entry->DataSize == option->Length && entry->DataOffset == offset, "result %u: %u bytes at %u", i,
                       (unsigned)entry->DataSize, (unsigned)entry->DataOffset);
        if (option->Length > result->DataSize - offset)
        {
            HOST_CHECK_MSG(FALSE, "result %u is not inside the data", i);
            return;
        }
        HOST_CHECK_MSG(!memcmp(result->Data + offset, option->Data, option->Length), "result %u: wrong data", i);
        offset += option->Length;
    }
    HOST_CHECK(offset == result->DataSize);
}

static DWORD query(LPWSTR name, DHCPCAPI_PARAMS_ARRAY *send, ULONG count, DHCPCAPI_PARAMS *params, const EXPECTED *expected,
                   ULONG *results, ULONG *size)
{
    DHCPCAPI_PARAMS_ARRAY array = { count, params };
    LPDHCPCAPI_RESULT_ARRAY result = NULL;
    DWORD error = Server_RequestParams(NULL, name, NULL, send, &array, &result);

    *results = *size = 0;
    if (result)
    {
        *results = result->ResultsCount;
        *size = result->DataSize;
        HOST_CHECK(!*results || expected);
        if (expected)
            check_result(result, expected, expected == &type_option);
        if (result->Results)
            MIDL_user_free(result->Results);
        if (result->Data)
            MIDL_user_free(result->Data);
        MIDL_user_free(result);
    }
    HOST_CHECK(!locked && allocations == 0);
    return error;
}

static void test_length(void)
{
    static const DWORD values[] = { 0, 1, 255, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff };
    unsigned i, j;

    for (i = 0; i < 7; i++)
    {
        for (j = 0; j < 7; j++)
        {
            DWORD total = values[i];
            ULONGLONG sum = (ULONGLONG)values[i] + values[j];
            BOOL fits = AddResultLength(&total, values[j]);

            HOST_CHECK(fits == (sum <= MAXDWORD));
            HOST_CHECK(total == (fits ? (DWORD)sum : values[i]));
        }
    }
}

static void test_counts(void)
{
    DHCPCAPI_PARAMS_ARRAY send = { 1, NULL };
    ULONG results, size;
    unsigned i;

    for (i = 0; i < 513; i++)
        list[i].OptionId = 53;

    locks = 0;
    HOST_CHECK(query(L"net", NULL, 1, NULL, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(query(L"net", NULL, 0xffffffff, NULL, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(query(L"net", NULL, 513, list, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(query(L"net", &send, 1, list, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    send.nParams = 513;
    send.Params = list;
    HOST_CHECK(query(L"net", &send, 1, list, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(locks == 0);

    send.nParams = 512;
    HOST_CHECK(query(L"net", &send, 512, list, &type_option, &results, &size) == ERROR_SUCCESS);
    HOST_CHECK(results == 512 && size == 512);
    HOST_CHECK(query(L"net", NULL, 0, NULL, NULL, &results, &size) == ERROR_SUCCESS && results == 0);
    HOST_CHECK(query(L"other", NULL, 0, NULL, NULL, &results, &size) == ERROR_FILE_NOT_FOUND);
    HOST_CHECK(locks == 3);
}

static void test_total(void)
{
    static UCHAR type[1] = { 5 };
    static UCHAR vendor[] = { 1, 2, 7, 8, DHO_PAD, 2, 3, 4, 5, 6, DHO_END };
    ULONG results, size;

    list[0].OptionId = 1;
    list[0].IsVendor = TRUE;
    list[1].OptionId = 2;
    list[1].IsVendor = TRUE;
    list[2].OptionId = 53;
    list[3].OptionId = 400;
    HOST_CHECK(query(L"net", NULL, 4, list, &type_option, &results, &size) == ERROR_SUCCESS);
    HOST_CHECK(results == 1 && size == 1);
    lease.options[DHO_VENDOR_ENCAPSULATED_OPTIONS].len = sizeof(vendor);
    lease.options[DHO_VENDOR_ENCAPSULATED_OPTIONS].data = vendor;
    HOST_CHECK(query(L"net", NULL, 4, list, vendor_options, &results, &size) == ERROR_SUCCESS);
    HOST_CHECK(results == 3 && size == 6);

    /* 2 * 0x7fffffff leaves room for one byte, and the vendor options are longer */
    lease.options[60].len = 0x7fffffff;
    lease.options[60].data = type;
    list[2].OptionId = list[3].OptionId = 60;
    HOST_CHECK(query(L"net", NULL, 4, list, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    list[0].OptionId = list[1].OptionId = 60;
    list[0].IsVendor = list[1].IsVendor = FALSE;
    list[2].OptionId = 2;
    list[2].IsVendor = TRUE;
    HOST_CHECK(query(L"net", NULL, 3, list, NULL, &results, &size) == ERROR_INVALID_PARAMETER);
    HOST_CHECK(query(L"net", NULL, 2, list, NULL, &results, &size) == ERROR_NOT_ENOUGH_MEMORY);
}

int main(void)
{
    static UCHAR type[1] = { 5 };

    adapter.DhclientState.state = S_BOUND;
    adapter.DhclientState.active = &lease;
    lease.options[53].len = 1;
    lease.options[53].data = type;
    test_length();
    test_counts();
    test_total();
    return HOST_CHECK_DONE();
}
