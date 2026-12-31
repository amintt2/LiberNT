/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for GetSystemDpiForProcess
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"

typedef UINT (WINAPI *GET_PROCESS_DPI)(HANDLE);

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
