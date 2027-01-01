/*
 * PROJECT:     LiberNT Spooler Router
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Attributes of a print job as seen by the printer driver
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <winddiui.h>

typedef BOOL (WINAPI *PDRVQUERYJOBATTRIBUTES)(HANDLE, PDEVMODEW, DWORD, LPBYTE);
typedef BOOL (WINAPI *POPENPRINTERW)(PWSTR, PHANDLE, PPRINTER_DEFAULTSW);
typedef BOOL (WINAPI *PCLOSEPRINTER)(HANDLE);
typedef BOOL (WINAPI *PGETPRINTERDRIVERW)(HANDLE, PWSTR, DWORD, PBYTE, DWORD, PDWORD);

static const DWORD cbAttributeInfo[] = {
    0,
    sizeof(ATTRIBUTE_INFO_1),
    sizeof(ATTRIBUTE_INFO_2),
    sizeof(ATTRIBUTE_INFO_3),
    sizeof(ATTRIBUTE_INFO_4)
};

static DWORD
_QueryDriver(PWSTR pPrinterName, PDEVMODEW pDevmode, DWORD dwLevel, PATTRIBUTE_INFO_4 pInfo)
{
    DWORD cbNeeded = 0;
    HANDLE hPrinter = NULL;
    HMODULE hDriver = NULL;
    HMODULE hWinspool;
    PCLOSEPRINTER pfnClosePrinter;
    PDRIVER_INFO_2W pDriverInfo = NULL;
    PDRVQUERYJOBATTRIBUTES pfnQuery;
    PGETPRINTERDRIVERW pfnGetPrinterDriver;
    POPENPRINTERW pfnOpenPrinter;

    // The driver passes the handle on to winspool.drv, so it has to come from there.
    hWinspool = LoadLibraryExW(L"winspool.drv", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hWinspool)
        return 0;

    pfnOpenPrinter = (POPENPRINTERW)GetProcAddress(hWinspool, "OpenPrinterW");
    pfnClosePrinter = (PCLOSEPRINTER)GetProcAddress(hWinspool, "ClosePrinter");
    pfnGetPrinterDriver = (PGETPRINTERDRIVERW)GetProcAddress(hWinspool, "GetPrinterDriverW");
    if (!pfnOpenPrinter || !pfnClosePrinter || !pfnGetPrinterDriver || !pfnOpenPrinter(pPrinterName, &hPrinter, NULL))
    {
        FreeLibrary(hWinspool);
        return 0;
    }

    pfnGetPrinterDriver(hPrinter, NULL, 2, NULL, 0, &cbNeeded);
    if (cbNeeded)
        pDriverInfo = DllAllocSplMem(cbNeeded);

    if (pDriverInfo && pfnGetPrinterDriver(hPrinter, NULL, 2, (PBYTE)pDriverInfo, cbNeeded, &cbNeeded) && pDriverInfo->pConfigFile)
        hDriver = LoadLibraryExW(pDriverInfo->pConfigFile, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

    pfnQuery = hDriver ? (PDRVQUERYJOBATTRIBUTES)GetProcAddress(hDriver, "DrvQueryJobAttributes") : NULL;
    if (pfnQuery)
    {
        for (; dwLevel; dwLevel--)
        {
            ZeroMemory(pInfo, sizeof(*pInfo));
            if (pfnQuery(hPrinter, pDevmode, dwLevel, (PBYTE)pInfo))
                break;
        }
    }
    else
    {
        dwLevel = 0;
    }

    if (hDriver)
        FreeLibrary(hDriver);
    if (pDriverInfo)
        DllFreeSplMem(pDriverInfo);
    pfnClosePrinter(hPrinter);
    FreeLibrary(hWinspool);

    return dwLevel;
}

BOOL WINAPI
GetJobAttributesEx(LPWSTR pPrinterName, LPDEVMODEW pDevmode, DWORD dwLevel, LPBYTE pAttributeInfo, DWORD nSize, DWORD dwFlags)
{
    ATTRIBUTE_INFO_4 DriverInfo;
    ATTRIBUTE_INFO_4 Info = { 0 };
    DWORD dwDriverLevel;

    TRACE("GetJobAttributesEx(%S, %p, %lu, %p, %lu, %lx)\n", pPrinterName, pDevmode, dwLevel, pAttributeInfo, nSize, dwFlags);

    if (!pPrinterName || !pDevmode || !pAttributeInfo || (dwFlags & ~FILL_WITH_DEFAULTS))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (dwLevel < 1 || dwLevel >= _countof(cbAttributeInfo))
    {
        SetLastError(ERROR_INVALID_LEVEL);
        return FALSE;
    }

    if (nSize < cbAttributeInfo[dwLevel])
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }

    if (dwFlags & FILL_WITH_DEFAULTS)
    {
        Info.dwJobNumberOfPagesPerSide = 1;
        Info.dwDrvNumberOfPagesPerSide = 1;
        Info.dwJobNumberOfCopies = pDevmode->dmCopies;
        Info.dwDrvNumberOfCopies = pDevmode->dmCopies;
        Info.dmPrintQuality = pDevmode->dmPrintQuality;
        Info.dmYResolution = pDevmode->dmYResolution;
        Info.dwNupDirection = RIGHT_THEN_DOWN;
        Info.dwBookletFlags = BOOKLET_EDGE_LEFT;
        Info.dwScalingPercentX = 100;
        Info.dwScalingPercentY = 100;
    }

    dwDriverLevel = _QueryDriver(pPrinterName, pDevmode, dwLevel, &DriverInfo);
    if (!dwDriverLevel && !(dwFlags & FILL_WITH_DEFAULTS))
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }

    CopyMemory(&Info, &DriverInfo, cbAttributeInfo[dwDriverLevel]);
    CopyMemory(pAttributeInfo, &Info, cbAttributeInfo[dwLevel]);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}

BOOL WINAPI
GetJobAttributes(LPWSTR pPrinterName, LPDEVMODEW pDevmode, PATTRIBUTE_INFO_3 pAttributeInfo)
{
    return GetJobAttributesEx(pPrinterName, pDevmode, 3, (PBYTE)pAttributeInfo, sizeof(*pAttributeInfo), FILL_WITH_DEFAULTS);
}
