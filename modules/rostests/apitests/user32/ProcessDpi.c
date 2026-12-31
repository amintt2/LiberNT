/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for GetSystemDpiForProcess
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>

typedef UINT (WINAPI *GET_PROCESS_DPI)(HANDLE);

static ULONG Context;

static ULONG NTAPI FixedContext(HANDLE Process)
{
    return Context;
}

/* The context of a system aware process has the DPI that it started with in the bits 8 to 16; the system may have
   another one by now */
static void TestEarlierDpi(GET_PROCESS_DPI pGetSystemDpiForProcess)
{
    HMODULE User32 = GetModuleHandleW(L"user32.dll");
    UINT System = GetDpiForSystem(), Earlier = System == 144 ? 192 : 144, Kept, Unaware, PerMonitor;
    ULONG_PTR Original;

    if (!RedirectIat(User32, "win32u.dll", "NtUserGetProcessDpiAwarenessContext", (ULONG_PTR)FixedContext, &Original))
        return;
    Context = 0x11 | Earlier << 8;
    Kept = pGetSystemDpiForProcess(GetCurrentProcess());
    Context = 0x6010;
    Unaware = pGetSystemDpiForProcess(GetCurrentProcess());
    Context = 0x22;
    PerMonitor = pGetSystemDpiForProcess(GetCurrentProcess());
    RestoreIat(User32, "win32u.dll", "NtUserGetProcessDpiAwarenessContext", Original);
    ok_int(Kept, Earlier);
    ok_int(Unaware, USER_DEFAULT_SCREEN_DPI);
    ok_int(PerMonitor, System);
}

START_TEST(ProcessDpi)
{
    GET_PROCESS_DPI pGetSystemDpiForProcess = (GET_PROCESS_DPI)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetSystemDpiForProcess");
    DPI_AWARENESS_CONTEXT Old;
    UINT System;

    ok(pGetSystemDpiForProcess != NULL, "GetSystemDpiForProcess is not exported\n");
    if (!pGetSystemDpiForProcess)
        return;

    /* The documentation gives 96 for an unaware process and the system DPI for any other one */
    if (GetAwarenessFromDpiAwarenessContext(GetDpiAwarenessContextForProcess(GetCurrentProcess())) == DPI_AWARENESS_UNAWARE)
        ok_int(pGetSystemDpiForProcess(GetCurrentProcess()), USER_DEFAULT_SCREEN_DPI);
    ok(SetProcessDPIAware(), "SetProcessDPIAware failed\n");
    System = GetDpiForSystem();
    ok_int(pGetSystemDpiForProcess(GetCurrentProcess()), System);
    ok_int(pGetSystemDpiForProcess(NULL), System);
    ok_int(pGetSystemDpiForProcess((HANDLE)0xdead), 0);
    TestEarlierDpi(pGetSystemDpiForProcess);

    if (System == USER_DEFAULT_SCREEN_DPI)
    {
        skip("At 96 DPI an unaware thread and an aware process have the same value\n");
        return;
    }
    /* NULL is like GetDpiForSystem, which follows the thread; a handle follows the process */
    Old = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_UNAWARE);
    ok(Old != NULL, "SetThreadDpiAwarenessContext failed\n");
    ok_int(GetDpiForSystem(), USER_DEFAULT_SCREEN_DPI);
    ok_int(pGetSystemDpiForProcess(NULL), USER_DEFAULT_SCREEN_DPI);
    ok_int(pGetSystemDpiForProcess(GetCurrentProcess()), System);
    SetThreadDpiAwarenessContext(Old);
}
