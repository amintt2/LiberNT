/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     timeGetTime follows the interrupt time, not the coarse tick count
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <mmsystem.h>

typedef DWORD (WINAPI *PFN_TIME_GET_TIME)(void);
typedef UINT (WINAPI *PFN_TIME_PERIOD)(UINT);
typedef VOID (WINAPI *PFN_QUERY_INTERRUPT_TIME)(PULONGLONG);

START_TEST(TimeGetTimeSource)
{
    HMODULE Kernel32 = GetModuleHandleW(L"kernel32.dll");
    PFN_TIME_GET_TIME pTime = (PFN_TIME_GET_TIME)GetProcAddress(Kernel32, "timeGetTime");
    PFN_QUERY_INTERRUPT_TIME pInterrupt = (PFN_QUERY_INTERRUPT_TIME)GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "QueryInterruptTime");
    PFN_TIME_PERIOD pBegin = (PFN_TIME_PERIOD)GetProcAddress(Kernel32, "timeBeginPeriod");
    PFN_TIME_PERIOD pEnd = (PFN_TIME_PERIOD)GetProcAddress(Kernel32, "timeEndPeriod");
    ULONGLONG Before, After;
    ULONG Round, Outside = 0;
    DWORD Time;

    if (!pInterrupt)
        pInterrupt = (PFN_QUERY_INTERRUPT_TIME)GetProcAddress(Kernel32, "QueryInterruptTime");
    ok(pTime && pInterrupt && pBegin && pEnd, "The clock calls are not exported\n");
    if (!pTime || !pInterrupt || !pBegin || !pEnd)
        return;
    ok_eq_uint(pBegin(1), TIMERR_NOERROR);

    /* The interrupt time never goes back, so each reading has to lie between its neighbours */
    pInterrupt(&After);
    for (Round = 0; Round < 100; Round++)
    {
        ULONGLONG Start = After;

        do
        {
            pInterrupt(&Before);
            Time = pTime();
            pInterrupt(&After);
            if (Time - (DWORD)(Before / 10000) > (DWORD)(After / 10000) - (DWORD)(Before / 10000))
                Outside++;
        } while (After == Start);
    }
    ok_eq_uint(pEnd(1), TIMERR_NOERROR);
    ok(Outside == 0, "%lu readings are not on the interrupt time\n", Outside);
}
