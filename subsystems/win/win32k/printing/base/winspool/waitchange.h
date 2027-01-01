/*
 * PROJECT:     LiberNT Spooler API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The wait of WaitForPrinterChange, apart from the spooler so that a test can simulate the time
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* Windows waits for up to 600 seconds, see [MS-RPRN] 3.1.4.10.1 and its product behavior note */
#define WAIT_FOR_CHANGE_TIMEOUT (600 * 1000)

typedef struct _CHANGE_WAIT_ROUTINES
{
    DWORD (WINAPI *pfnGetTickCount)(VOID);
    DWORD (WINAPI *pfnWait)(HANDLE, DWORD);
    BOOL (WINAPI *pfnGetChange)(HANDLE, PDWORD, LPVOID, LPVOID*);
}
CHANGE_WAIT_ROUTINES;

/* There is one deadline for the whole call. A wake-up without a change does not start a new wait, and after the
 * deadline there is no further wait: a handle that stays signaled without a change could keep it up for ever. */
static __inline DWORD
WaitForChangeOrTimeout(const CHANGE_WAIT_ROUTINES* pRoutines, HANDLE hChange, PDWORD pdwChange)
{
    DWORD dwElapsed;
    DWORD dwErrorCode;
    DWORD dwStart = pRoutines->pfnGetTickCount();
    DWORD dwWait;

    for (;;)
    {
        *pdwChange = 0;

        dwElapsed = pRoutines->pfnGetTickCount() - dwStart;
        if (dwElapsed >= WAIT_FOR_CHANGE_TIMEOUT)
            break;

        dwWait = pRoutines->pfnWait(hChange, WAIT_FOR_CHANGE_TIMEOUT - dwElapsed);
        if (dwWait == WAIT_TIMEOUT)
            break;

        if (dwWait != WAIT_OBJECT_0 || !pRoutines->pfnGetChange(hChange, pdwChange, NULL, NULL))
        {
            dwErrorCode = GetLastError();
            *pdwChange = 0;
            return dwErrorCode == ERROR_SUCCESS ? ERROR_GEN_FAILURE : dwErrorCode;
        }

        if (*pdwChange)
            return ERROR_SUCCESS;
    }

    *pdwChange = PRINTER_CHANGE_TIMEOUT;
    return ERROR_SUCCESS;
}
