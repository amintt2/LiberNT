/*
 * PROJECT:     LiberNT API Tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for SHReleaseThreadRef
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define COBJMACROS
#include <apitest.h>
#include <objbase.h>
#include <shlwapi.h>

static LONG Before, After, Again;

static DWORD WINAPI ThreadProc(void *Context)
{
    LONG *Count = Context;

    Before = *Count;
    ok_hex(SHReleaseThreadRef(), S_OK);
    After = *Count;
    SHReleaseThreadRef();
    Again = *Count;
    return 0;
}

START_TEST(ThreadReference)
{
    LONG Count = 0;
    IUnknown *Reference;
    HANDLE Thread = NULL;
    HRESULT hr;

    hr = SHCreateThreadRef(&Count, &Reference);
    ok_hex(hr, S_OK);
    if (FAILED(hr))
        return;
    ok_long(Count, 1);
    ok_hex(SHSetThreadRef(Reference), S_OK);

    ok(SHCreateThreadWithHandle(ThreadProc, &Count, CTF_THREAD_REF, NULL, &Thread), "No thread, error %lu\n", GetLastError());
    if (Thread)
    {
        ok_long(WaitForSingleObject(Thread, INFINITE), WAIT_OBJECT_0);
        CloseHandle(Thread);
        ok_long(Before, 2);
        ok_long(After, 1);
        ok_long(Again, 1);
        ok_long(Count, 1);
    }
    SHSetThreadRef(NULL);
    IUnknown_Release(Reference);
    ok_long(Count, 0);
}
