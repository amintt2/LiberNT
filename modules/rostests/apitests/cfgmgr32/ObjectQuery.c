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
    LONG Added;
    LONG Wrong;
    const WCHAR *Ids[2];
} QUERY_RESULT;

static void WINAPI QueryCallback(HDEVQUERY Query, void *Context, const DEV_QUERY_RESULT_ACTION_DATA *Data)
{
    QUERY_RESULT *Result = Context;
    const WCHAR *Id;

    if (Data->Action == DevQueryResultStateChange)
    {
        if (Data->Data.State != DevQueryStateInitialized)
            SetEvent(Result->Completed);
        return;
    }
    if (Data->Action != DevQueryResultAdd)
        return;

    Id = Data->Data.DeviceObject.pszObjectId;
    InterlockedIncrement(&Result->Added);
    if (_wcsicmp(Id, Result->Ids[0]) && (!Result->Ids[1] || _wcsicmp(Id, Result->Ids[1])))
        InterlockedIncrement(&Result->Wrong);
}

static void Check(const WCHAR *Ids, BOOL Single, QUERY_RESULT *Result, LONG Expected)
{
    HDEVQUERY Query = NULL;
    HRESULT hr;

    Result->Added = Result->Wrong = 0;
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
    ok(Result->Added == Expected, "%ld objects instead of %ld\n", Result->Added, Expected);
    ok(Result->Wrong == 0, "%ld unexpected objects\n", Result->Wrong);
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
    Result.Ids[0] = Missing;
    Check(Missing, TRUE, &Result, 0);

    hr = DevGetObjects(DevObjectTypeDeviceInterface, 0, 0, NULL, 0, NULL, &Count, &Objects);
    ok(hr == S_OK, "Error %lx\n", hr);
    if (hr != S_OK || Count < 3)
    {
        skip("Only %lu device interfaces\n", Count);
        CloseHandle(Result.Completed);
        return;
    }

    Result.Ids[0] = Objects[1].pszObjectId;
    Check(Objects[1].pszObjectId, TRUE, &Result, 1);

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
        Check(Ids, FALSE, &Result, 2);
        HeapFree(GetProcessHeap(), 0, Ids);
    }

    DevFreeObjects(Count, Objects);
    CloseHandle(Result.Completed);
}
