/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for device queries that start from object identifiers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <cfgmgr32.h>
#include <devpropdef.h>
#include <devfiltertypes.h>
#include <devquery.h>

typedef struct
{
    HANDLE Completed;
    LONG Finished;
    LONG Failed;
    LONG Found[2];
    LONG Wrong;
    const WCHAR *Ids[2];
} QUERY_RESULT;

static void WINAPI QueryCallback(HDEVQUERY Query, void *Context, const DEV_QUERY_RESULT_ACTION_DATA *Data)
{
    QUERY_RESULT *Result = Context;
    const WCHAR *Id;

    if (Data->Action == DevQueryResultStateChange)
    {
        if (Data->Data.State == DevQueryStateEnumCompleted)
            InterlockedIncrement(&Result->Finished);
        else if (Data->Data.State == DevQueryStateAborted)
            InterlockedIncrement(&Result->Failed);
        else
            return;
        SetEvent(Result->Completed);
        return;
    }
    if (Data->Action != DevQueryResultAdd)
        return;

    Id = Data->Data.DeviceObject.pszObjectId;
    if (Result->Ids[0] && !_wcsicmp(Id, Result->Ids[0]))
        InterlockedIncrement(&Result->Found[0]);
    else if (Result->Ids[1] && !_wcsicmp(Id, Result->Ids[1]))
        InterlockedIncrement(&Result->Found[1]);
    else
        InterlockedIncrement(&Result->Wrong);
}

/* The query has to report every object of Result->Ids exactly once and nothing else */
static void Check(const WCHAR *Ids, BOOL Single, QUERY_RESULT *Result)
{
    ULONG i;
    HDEVQUERY Query = NULL;
    HRESULT hr;

    Result->Finished = Result->Failed = Result->Found[0] = Result->Found[1] = Result->Wrong = 0;
    ResetEvent(Result->Completed);
    if (Single)
        hr = DevCreateObjectQueryFromId(DevObjectTypeDeviceInterface, Ids, 0, 0, NULL, 0, NULL, QueryCallback, Result, &Query);
    else
        hr = DevCreateObjectQueryFromIds(DevObjectTypeDeviceInterface, Ids, 0, 0, NULL, 0, NULL, QueryCallback, Result, &Query);
    ok(hr == S_OK, "Error %lx\n", hr);
    if (hr != S_OK)
        return;

    ok(WaitForSingleObject(Result->Completed, 10000) == WAIT_OBJECT_0, "The query did not finish\n");
    DevCloseObjectQuery(Query);
    ok(Result->Finished == 1, "The enumeration was completed %ld times\n", Result->Finished);
    ok(Result->Failed == 0, "The query was aborted\n");
    for (i = 0; i < _countof(Result->Ids); i++)
    {
        if (Result->Ids[i])
            ok(Result->Found[i] == 1, "%S was reported %ld times\n", Result->Ids[i], Result->Found[i]);
    }
    ok(Result->Wrong == 0, "%ld unexpected objects\n", Result->Wrong);
}

/* The root device always exists: it is either found or the query is refused, never an empty success */
static void TestDeviceType(QUERY_RESULT *Result)
{
    static const WCHAR Root[] = L"HTREE\\ROOT\\0";
    HDEVQUERY Query = (HDEVQUERY)(ULONG_PTR)0xdeadbeef;
    HRESULT hr;

    Result->Ids[0] = Root;
    Result->Finished = Result->Failed = Result->Found[0] = Result->Found[1] = Result->Wrong = 0;
    ResetEvent(Result->Completed);
    hr = DevCreateObjectQueryFromId(DevObjectTypeDevice, Root, 0, 0, NULL, 0, NULL, QueryCallback, Result, &Query);
    if (hr == S_OK)
    {
        ok(WaitForSingleObject(Result->Completed, 10000) == WAIT_OBJECT_0, "The query did not finish\n");
        DevCloseObjectQuery(Query);
        ok(Result->Finished == 1 && Result->Found[0] == 1 && Result->Wrong == 0, "Completed %ld times, found %ld, wrong %ld\n",
           Result->Finished, Result->Found[0], Result->Wrong);
    }
    else
    {
        ok(hr == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED), "Error %lx\n", hr);
        ok(Query == NULL, "Query %p\n", Query);
    }
    Result->Ids[0] = NULL;
}

START_TEST(ObjectQuery)
{
    static const WCHAR Missing[] = L"\\\\?\\ROOT#LIBERNT_MISSING#0000#{deadbeef-29ef-4538-a5fd-b69573a362c0}";
    const DEV_OBJECT *Objects = NULL;
    QUERY_RESULT Result = { NULL };
    HDEVQUERY Query;
    ULONG Count = 0;
    WCHAR *Ids, *Next;
    HRESULT hr;

    hr = DevCreateObjectQueryFromId(DevObjectTypeDeviceInterface, NULL, 0, 0, NULL, 0, NULL, QueryCallback, &Result, &Query);
    ok(hr == E_INVALIDARG, "Error %lx\n", hr);
    hr = DevCreateObjectQueryFromIds(DevObjectTypeDeviceInterface, NULL, 0, 0, NULL, 0, NULL, QueryCallback, &Result, &Query);
    ok(hr == E_INVALIDARG, "Error %lx\n", hr);
    hr = DevCreateObjectQueryFromId(DevObjectTypeDeviceInterface, Missing, 0, 0, NULL, 0, NULL, NULL, NULL, &Query);
    ok(hr == E_INVALIDARG, "Error %lx\n", hr);

    Result.Completed = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(Result.Completed != NULL, "CreateEventW failed with error %lu\n", GetLastError());
    if (!Result.Completed)
        return;
    Check(Missing, TRUE, &Result);
    TestDeviceType(&Result);

    hr = DevGetObjects(DevObjectTypeDeviceInterface, 0, 0, NULL, 0, NULL, &Count, &Objects);
    ok(hr == S_OK, "Error %lx\n", hr);
    if (hr != S_OK || Count < 3)
    {
        skip("Only %lu device interfaces\n", Count);
        CloseHandle(Result.Completed);
        return;
    }

    Result.Ids[0] = Objects[1].pszObjectId;
    Check(Objects[1].pszObjectId, TRUE, &Result);

    /* Two objects, one of them twice, and one that does not exist */
    Ids = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                    (2 * wcslen(Objects[0].pszObjectId) + wcslen(Objects[2].pszObjectId) + _countof(Missing) + 5) * sizeof(WCHAR));
    if (Ids)
    {
        Next = Ids;
        wcscpy(Next, Objects[0].pszObjectId); Next += wcslen(Next) + 1;
        wcscpy(Next, Missing); Next += wcslen(Next) + 1;
        wcscpy(Next, Objects[2].pszObjectId); Next += wcslen(Next) + 1;
        wcscpy(Next, Objects[0].pszObjectId);
        Result.Ids[0] = Objects[0].pszObjectId;
        Result.Ids[1] = Objects[2].pszObjectId;
        Check(Ids, FALSE, &Result);
        HeapFree(GetProcessHeap(), 0, Ids);
    }

    DevFreeObjects(Count, Objects);
    CloseHandle(Result.Completed);
}
