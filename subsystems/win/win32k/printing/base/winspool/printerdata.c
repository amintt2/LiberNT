/*
 * PROJECT:     ReactOS Spooler API
 * LICENSE:     GPL-2.0+ (https://spdx.org/licenses/GPL-2.0+)
 * PURPOSE:     Functions related to Printer Configuration Data
 * COPYRIGHT:   Copyright 2015-2017 Colin Finck (colin@reactos.org)
 */

#include "precomp.h"
#include <marshalling/printerdata.h>

static PWSTR
_DuplicateToUnicode(PCSTR pszString)
{
    DWORD cch = strlen(pszString) + 1;
    PWSTR pwszString = HeapAlloc(hProcessHeap, 0, cch * sizeof(WCHAR));

    if (pwszString)
        MultiByteToWideChar(CP_ACP, 0, pszString, -1, pwszString, cch);

    return pwszString;
}

static BOOL
_IsStringData(DWORD dwType)
{
    return dwType == REG_SZ || dwType == REG_EXPAND_SZ || dwType == REG_MULTI_SZ;
}

static DWORD
_PrinterDataSizeA(DWORD dwType, const BYTE* pData, DWORD cbData)
{
    if (!_IsStringData(dwType))
        return cbData;

    if (cbData < sizeof(WCHAR))
        return 0;

    return WideCharToMultiByte(CP_ACP, 0, (PCWSTR)pData, cbData / sizeof(WCHAR), NULL, 0, NULL, NULL);
}

static void
_CopyPrinterDataA(DWORD dwType, const BYTE* pDataW, DWORD cbDataW, PBYTE pDataA, DWORD cbDataA)
{
    if (!cbDataA)
        return;

    if (_IsStringData(dwType))
        WideCharToMultiByte(CP_ACP, 0, (PCWSTR)pDataW, cbDataW / sizeof(WCHAR), (PSTR)pDataA, cbDataA, NULL, NULL);
    else
        CopyMemory(pDataA, pDataW, cbDataA);
}

LONG WINAPI
AdvancedSetupDialog(HWND hWnd, INT Unknown, PDEVMODEA pDevModeInput, PDEVMODEA pDevModeOutput)
{
   HANDLE hPrinter;
   LONG Ret = -1;

    TRACE("AdvancedSetupDialog(%p, %d, %p, %p)\n", hWnd, Unknown, pDevModeOutput, pDevModeInput);

    if ( OpenPrinterA( (LPSTR)pDevModeInput->dmDeviceName, &hPrinter, NULL ) )
    {
        Ret = AdvancedDocumentPropertiesA( hWnd, hPrinter, (PSTR)pDevModeInput->dmDeviceName, pDevModeOutput, pDevModeInput );
        ClosePrinter(hPrinter);
    }
    return Ret;
}

LONG WINAPI
AdvancedDocumentPropertiesA(HWND hWnd, HANDLE hPrinter, PSTR pDeviceName, PDEVMODEA pDevModeOutput, PDEVMODEA pDevModeInput)
{
    TRACE("AdvancedDocumentPropertiesA(%p, %p, %s, %p, %p)\n", hWnd, hPrinter, pDeviceName, pDevModeOutput, pDevModeInput);
    return DocumentPropertiesA(hWnd, hPrinter, pDeviceName, pDevModeOutput, pDevModeInput, DM_IN_BUFFER | DM_IN_PROMPT | DM_OUT_BUFFER) == IDOK;
}

LONG WINAPI
AdvancedDocumentPropertiesW(HWND hWnd, HANDLE hPrinter, PWSTR pDeviceName, PDEVMODEW pDevModeOutput, PDEVMODEW pDevModeInput)
{
    TRACE("AdvancedDocumentPropertiesW(%p, %p, %S, %p, %p)\n", hWnd, hPrinter, pDeviceName, pDevModeOutput, pDevModeInput);
    return DocumentPropertiesW(hWnd, hPrinter, pDeviceName, pDevModeOutput, pDevModeInput, DM_IN_BUFFER | DM_IN_PROMPT | DM_OUT_BUFFER) == IDOK;
}

DWORD WINAPI
DeletePrinterDataA(HANDLE hPrinter, PSTR pValueName)
{
    LPWSTR  valuenameW = NULL;
    INT     len;
    DWORD   res;

    TRACE("DeletePrinterDataA(%p, %s)\n", hPrinter, pValueName);

    if (pValueName)
    {
        len = MultiByteToWideChar(CP_ACP, 0, pValueName, -1, NULL, 0);
        valuenameW = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR));
        MultiByteToWideChar(CP_ACP, 0, pValueName, -1, valuenameW, len);
    }

    res = DeletePrinterDataW( hPrinter, valuenameW );

    if (valuenameW) HeapFree(GetProcessHeap(), 0, valuenameW);

    return res;

}

DWORD WINAPI
DeletePrinterDataExA(HANDLE hPrinter, PCSTR pKeyName, PCSTR pValueName)
{
    LPWSTR  keynameW = NULL;
    LPWSTR  valuenameW = NULL;
    INT     len;
    DWORD   res;

    TRACE("DeletePrinterDataExA(%p, %s, %s)\n", hPrinter, pKeyName, pValueName);

    if (pKeyName)
    {
        len = MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, NULL, 0);
        keynameW = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR));
        MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, keynameW, len);
    }

    if (pValueName)
    {
        len = MultiByteToWideChar(CP_ACP, 0, pValueName, -1, NULL, 0);
        valuenameW = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR));
        MultiByteToWideChar(CP_ACP, 0, pValueName, -1, valuenameW, len);
    }

    res = DeletePrinterDataExW( hPrinter, keynameW, valuenameW );

    if (keynameW) HeapFree(GetProcessHeap(), 0, keynameW);
    if (valuenameW) HeapFree(GetProcessHeap(), 0, valuenameW);

    return res;
}

DWORD WINAPI
DeletePrinterDataExW(HANDLE hPrinter, PCWSTR pKeyName, PCWSTR pValueName)
{
    DWORD dwErrorCode;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;

    TRACE("DeletePrinterDataExW(%p, %S, %S)\n", hPrinter, pKeyName, pValueName);

    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName || !*pKeyName || !pValueName)
        return ERROR_INVALID_PARAMETER;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcDeletePrinterDataEx(pHandle->hPrinter, pKeyName, pValueName);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    return dwErrorCode;
}

DWORD WINAPI
DeletePrinterDataW(HANDLE hPrinter, PWSTR pValueName)
{
    TRACE("DeletePrinterDataW(%p, %S)\n", hPrinter, pValueName);
    return DeletePrinterDataExW(hPrinter, L"PrinterDriverData", pValueName);
}

DWORD WINAPI
DeletePrinterKeyA(HANDLE hPrinter, PCSTR pKeyName)
{
    LPWSTR  keynameW = NULL;
    INT     len;
    DWORD   res;

    TRACE("DeletePrinterKeyA(%p, %s)\n", hPrinter, pKeyName);

    if (pKeyName)
    {
        len = MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, NULL, 0);
        keynameW = HeapAlloc(GetProcessHeap(), 0, len * sizeof(WCHAR));
        MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, keynameW, len);
    }

    res = DeletePrinterKeyW( hPrinter, keynameW );

    if (keynameW) HeapFree(GetProcessHeap(), 0, keynameW);

    return res;
}

DWORD WINAPI
DeletePrinterKeyW(HANDLE hPrinter, PCWSTR pKeyName)
{
    DWORD dwErrorCode;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;

    TRACE("DeletePrinterKeyW(%p, %S)\n", hPrinter, pKeyName);

    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName)
        return ERROR_INVALID_PARAMETER;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcDeletePrinterKey(pHandle->hPrinter, pKeyName);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterDataA(HANDLE hPrinter, DWORD dwIndex, PSTR pValueName, DWORD cbValueName, PDWORD pcbValueName, PDWORD pType, PBYTE pData, DWORD cbData, PDWORD pcbData)
{
    CPINFO CpInfo;
    DWORD cbDataA = 0;
    DWORD cbDataW;
    DWORD cbNameA;
    DWORD cbNameW;
    DWORD dwErrorCode;
    DWORD dwType;
    PBYTE pDataW = NULL;
    PWSTR pwszName = NULL;

    TRACE("EnumPrinterDataA(%p, %lu, %p, %lu, %p, %p, %p, %lu, %p)\n", hPrinter, dwIndex, pValueName, cbValueName, pcbValueName, pType, pData, cbData, pcbData);

    if (!hPrinter)
        return ERROR_INVALID_HANDLE;

    if (!pcbValueName || (cbValueName && !pValueName) || (!pcbData && pData) || (cbData && !pData))
        return ERROR_INVALID_PARAMETER;

    // Get the size of the largest name and data.
    dwErrorCode = EnumPrinterDataW(hPrinter, 0, NULL, 0, &cbNameW, NULL, NULL, 0, &cbDataW);
    if (dwErrorCode != ERROR_SUCCESS)
        return dwErrorCode;

    if (!cbValueName && !cbData)
    {
        if (!GetCPInfo(CP_ACP, &CpInfo))
            return GetLastError();

        *pcbValueName = cbNameW / sizeof(WCHAR) * CpInfo.MaxCharSize;
        if (pcbData)
            *pcbData = max(cbDataW, cbDataW / sizeof(WCHAR) * CpInfo.MaxCharSize);
        return ERROR_SUCCESS;
    }

    cbNameW = max(cbNameW, sizeof(WCHAR));
    cbDataW = max(cbDataW, sizeof(WCHAR));
    pwszName = HeapAlloc(hProcessHeap, 0, cbNameW);
    pDataW = HeapAlloc(hProcessHeap, 0, cbDataW);
    if (!pwszName || !pDataW)
    {
        dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    dwErrorCode = EnumPrinterDataW(hPrinter, dwIndex, pwszName, cbNameW, &cbNameW, &dwType, pDataW, cbDataW, &cbDataW);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    cbNameA = WideCharToMultiByte(CP_ACP, 0, pwszName, cbNameW / sizeof(WCHAR), NULL, 0, NULL, NULL);
    cbDataA = _PrinterDataSizeA(dwType, pDataW, cbDataW);
    *pcbValueName = cbNameA;
    if (pcbData)
        *pcbData = cbDataA;
    if (pType)
        *pType = dwType;

    if (cbNameA > cbValueName || (pData && cbDataA > cbData))
    {
        dwErrorCode = ERROR_MORE_DATA;
        goto Cleanup;
    }

    WideCharToMultiByte(CP_ACP, 0, pwszName, cbNameW / sizeof(WCHAR), pValueName, cbValueName, NULL, NULL);
    if (pData)
        _CopyPrinterDataA(dwType, pDataW, cbDataW, pData, cbDataA);

Cleanup:
    if (pwszName)
        HeapFree(hProcessHeap, 0, pwszName);
    if (pDataW)
        HeapFree(hProcessHeap, 0, pDataW);

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterDataExA(HANDLE hPrinter, PCSTR pKeyName, PBYTE pEnumValues, DWORD cbEnumValues, PDWORD pcbEnumValues, PDWORD pnEnumValues)
{
    DWORD cbNeededW = 0;
    DWORD cValues = 0;
    DWORD dwErrorCode;
    DWORD i;
    PPRINTER_ENUM_VALUESA pInfoA = (PPRINTER_ENUM_VALUESA)pEnumValues;
    PPRINTER_ENUM_VALUESW pInfoW = NULL;
    PWSTR pwszKeyName;
    ULONGLONG cbNeeded;

    TRACE("EnumPrinterDataExA(%p, %s, %p, %lu, %p, %p)\n", hPrinter, pKeyName, pEnumValues, cbEnumValues, pcbEnumValues, pnEnumValues);

    if (!pKeyName || !*pKeyName || !pcbEnumValues || !pnEnumValues || (cbEnumValues && !pEnumValues))
        return ERROR_INVALID_PARAMETER;

    pwszKeyName = _DuplicateToUnicode(pKeyName);
    if (!pwszKeyName)
        return ERROR_NOT_ENOUGH_MEMORY;

    *pnEnumValues = 0;
    dwErrorCode = EnumPrinterDataExW(hPrinter, pwszKeyName, NULL, 0, &cbNeededW, &cValues);
    while (dwErrorCode == ERROR_MORE_DATA)
    {
        if (pInfoW)
            HeapFree(hProcessHeap, 0, pInfoW);

        pInfoW = HeapAlloc(hProcessHeap, 0, cbNeededW);
        if (!pInfoW)
        {
            dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }

        dwErrorCode = EnumPrinterDataExW(hPrinter, pwszKeyName, (PBYTE)pInfoW, cbNeededW, &cbNeededW, &cValues);
    }

    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    cbNeeded = (ULONGLONG)cValues * sizeof(PRINTER_ENUM_VALUESA);
    for (i = 0; i < cValues; i++)
    {
        DWORD cchName = pInfoW[i].cbValueName / sizeof(WCHAR);
        DWORD cbNameA = WideCharToMultiByte(CP_ACP, 0, pInfoW[i].pValueName, cchName, NULL, 0, NULL, NULL);
        DWORD cbDataA = _PrinterDataSizeA(pInfoW[i].dwType, pInfoW[i].pData, pInfoW[i].cbData);

        if (cbNeeded + cbNameA <= cbEnumValues)
        {
            pInfoA[i].pValueName = (PSTR)(pEnumValues + cbNeeded);
            pInfoA[i].cbValueName = cbNameA;
            pInfoA[i].dwType = pInfoW[i].dwType;
            WideCharToMultiByte(CP_ACP, 0, pInfoW[i].pValueName, cchName, pInfoA[i].pValueName, cbNameA, NULL, NULL);
        }

        cbNeeded = (cbNeeded + cbNameA + 7) & ~7ULL;
        if (cbNeeded + cbDataA <= cbEnumValues)
        {
            pInfoA[i].pData = cbDataA ? pEnumValues + cbNeeded : NULL;
            pInfoA[i].cbData = cbDataA;
            _CopyPrinterDataA(pInfoW[i].dwType, pInfoW[i].pData, pInfoW[i].cbData, pInfoA[i].pData, cbDataA);
        }

        cbNeeded = (cbNeeded + cbDataA + 7) & ~7ULL;
    }

    if (cbNeeded > MAXDWORD)
    {
        dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    *pcbEnumValues = (DWORD)cbNeeded;
    if (cbNeeded > cbEnumValues)
        dwErrorCode = ERROR_MORE_DATA;
    else
        *pnEnumValues = cValues;

Cleanup:
    if (pInfoW)
        HeapFree(hProcessHeap, 0, pInfoW);
    HeapFree(hProcessHeap, 0, pwszKeyName);

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterDataExW(HANDLE hPrinter, PCWSTR pKeyName, PBYTE pEnumValues, DWORD cbEnumValues, PDWORD pcbEnumValues, PDWORD pnEnumValues)
{
    BYTE DummyData[sizeof(ULONGLONG)];
    DWORD dwErrorCode;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;

    TRACE("EnumPrinterDataExW(%p, %S, %p, %lu, %p, %p)\n", hPrinter, pKeyName, pEnumValues, cbEnumValues, pcbEnumValues, pnEnumValues);

    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName || !*pKeyName || !pcbEnumValues || !pnEnumValues || (cbEnumValues && !pEnumValues))
        return ERROR_INVALID_PARAMETER;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcEnumPrinterDataEx(pHandle->hPrinter, pKeyName, cbEnumValues ? pEnumValues : DummyData, cbEnumValues, pcbEnumValues, pnEnumValues);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    if (dwErrorCode == ERROR_SUCCESS && *pnEnumValues)
    {
        // Replace relative offset addresses in the output by absolute pointers.
        if (!MarshallUpStructuresArray(cbEnumValues, pEnumValues, *pnEnumValues, PrinterEnumValuesMarshalling.pInfo, PrinterEnumValuesMarshalling.cbStructureSize, TRUE))
            dwErrorCode = GetLastError();
    }

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterDataW(HANDLE hPrinter, DWORD dwIndex, PWSTR pValueName, DWORD cbValueName, PDWORD pcbValueName, PDWORD pType, PBYTE pData, DWORD cbData, PDWORD pcbData)
{
    BYTE DummyData;
    DWORD cbDummy;
    DWORD dwErrorCode;
    DWORD dwType;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;
    WCHAR wszDummyName[1];

    TRACE("EnumPrinterDataW(%p, %lu, %p, %lu, %p, %p, %p, %lu, %p)\n", hPrinter, dwIndex, pValueName, cbValueName, pcbValueName, pType, pData, cbData, pcbData);

    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pcbValueName || (cbValueName && !pValueName) || (!pcbData && pData) || (cbData && !pData))
        return ERROR_INVALID_PARAMETER;

    // The RPC interface expects valid pointers for everything the caller may leave out.
    if (!pcbData)
        pcbData = &cbDummy;

    if (!pType)
        pType = &dwType;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcEnumPrinterData(pHandle->hPrinter,
                                          dwIndex,
                                          cbValueName ? pValueName : wszDummyName,
                                          cbValueName,
                                          pcbValueName,
                                          pType,
                                          cbData ? pData : &DummyData,
                                          cbData,
                                          pcbData);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    if (dwErrorCode == ERROR_SUCCESS && cbValueName && pData && *pcbData > cbData)
        dwErrorCode = ERROR_MORE_DATA;

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterKeyA(HANDLE hPrinter, PCSTR pKeyName, PSTR pSubkey, DWORD cbSubkey, PDWORD pcbSubkey)
{
    DWORD cbNeeded = 0;
    DWORD cch;
    DWORD dwErrorCode;
    PWSTR pwszKeyName;
    PWSTR pwszSubkeys = NULL;

    TRACE("EnumPrinterKeyA(%p, %s, %p, %lu, %p)\n", hPrinter, pKeyName, pSubkey, cbSubkey, pcbSubkey);

    if (!pKeyName || !pcbSubkey || (cbSubkey && !pSubkey))
        return hPrinter ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE;

    pwszKeyName = _DuplicateToUnicode(pKeyName);
    if (!pwszKeyName)
        return ERROR_NOT_ENOUGH_MEMORY;

    dwErrorCode = EnumPrinterKeyW(hPrinter, pwszKeyName, NULL, 0, &cbNeeded);
    while (dwErrorCode == ERROR_MORE_DATA)
    {
        if (pwszSubkeys)
            HeapFree(hProcessHeap, 0, pwszSubkeys);

        pwszSubkeys = HeapAlloc(hProcessHeap, 0, cbNeeded);
        if (!pwszSubkeys)
        {
            dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
            break;
        }

        dwErrorCode = EnumPrinterKeyW(hPrinter, pwszKeyName, pwszSubkeys, cbNeeded, &cbNeeded);
    }

    if (dwErrorCode == ERROR_SUCCESS)
    {
        cch = cbNeeded / sizeof(WCHAR);
        *pcbSubkey = WideCharToMultiByte(CP_ACP, 0, pwszSubkeys, cch, NULL, 0, NULL, NULL);
        if (*pcbSubkey > cbSubkey)
            dwErrorCode = ERROR_MORE_DATA;
        else
            WideCharToMultiByte(CP_ACP, 0, pwszSubkeys, cch, pSubkey, cbSubkey, NULL, NULL);
    }

    if (pwszSubkeys)
        HeapFree(hProcessHeap, 0, pwszSubkeys);
    HeapFree(hProcessHeap, 0, pwszKeyName);

    return dwErrorCode;
}

DWORD WINAPI
EnumPrinterKeyW(HANDLE hPrinter, PCWSTR pKeyName, PWSTR pSubkey, DWORD cbSubkey, PDWORD pcbSubkey)
{
    DWORD dwErrorCode;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;
    WCHAR wszDummy[1];

    TRACE("EnumPrinterKeyW(%p, %S, %p, %lu, %p)\n", hPrinter, pKeyName, pSubkey, cbSubkey, pcbSubkey);

    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName || !pcbSubkey || (cbSubkey && !pSubkey))
        return ERROR_INVALID_PARAMETER;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcEnumPrinterKey(pHandle->hPrinter, pKeyName, cbSubkey ? pSubkey : wszDummy, cbSubkey, pcbSubkey);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    return dwErrorCode;
}

DWORD WINAPI
GetPrinterDataA(HANDLE hPrinter, LPSTR pValueName, LPDWORD pType, LPBYTE pData, DWORD nSize, LPDWORD pcbNeeded)
{
    TRACE("GetPrinterDataA(%p, %s, %p, %p, %lu, %p)\n", hPrinter, pValueName, pType, pData, nSize, pcbNeeded);
    return GetPrinterDataExA(hPrinter, "PrinterDriverData", pValueName, pType, pData, nSize, pcbNeeded);
}

DWORD WINAPI
GetPrinterDataExA(HANDLE hPrinter, LPCSTR pKeyName, LPCSTR pValueName, LPDWORD pType, LPBYTE pData, DWORD nSize, LPDWORD pcbNeeded)
{
    DWORD cbUnicodeData;
    DWORD cch;
    DWORD dwReturnValue;
    DWORD dwType;
    POSVERSIONINFOEXA pInfoA;
    POSVERSIONINFOEXW pInfoW;
    PVOID pUnicodeData = NULL;
    PWSTR pwszKeyName = NULL;
    PWSTR pwszValueName = NULL;

    TRACE("GetPrinterDataExA(%p, %s, %s, %p, %p, %lu, %p)\n", hPrinter, pKeyName, pValueName, pType, pData, nSize, pcbNeeded);

    if (pKeyName)
    {
        // Convert pKeyName to a Unicode string pwszKeyName
        cch = strlen(pKeyName);

        pwszKeyName = HeapAlloc(hProcessHeap, 0, (cch + 1) * sizeof(WCHAR));
        if (!pwszKeyName)
        {
            dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
            ERR("HeapAlloc failed!\n");
            goto Cleanup;
        }

        MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, pwszKeyName, cch + 1);
    }

    if (pValueName)
    {
        // Convert pValueName to a Unicode string pwszValueName
        cch = strlen(pValueName);

        pwszValueName = HeapAlloc(hProcessHeap, 0, (cch + 1) * sizeof(WCHAR));
        if (!pwszValueName)
        {
            dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
            ERR("HeapAlloc failed!\n");
            goto Cleanup;
        }

        MultiByteToWideChar(CP_ACP, 0, pValueName, -1, pwszValueName, cch + 1);
    }

    // We need the data type information, even if no pData was passed.
    if (!pType)
        pType = &dwType;

    // Call GetPrinterDataExW for the first time.
    // If we're lucky, the supplied buffer is already large enough and we don't need to do the expensive RPC call a second time.
    dwReturnValue = GetPrinterDataExW(hPrinter, pwszKeyName, pwszValueName, pType, pData, nSize, pcbNeeded);

    // If a critical error occurred, just return it. We cannot do anything else in this case.
    if (dwReturnValue != ERROR_SUCCESS && dwReturnValue != ERROR_MORE_DATA)
        goto Cleanup;

    // Save the needed buffer size for the Unicode data. We may alter *pcbNeeded for an ANSI buffer size.
    cbUnicodeData = *pcbNeeded;

    if (*pType == REG_SZ || *pType == REG_MULTI_SZ || *pType == REG_EXPAND_SZ)
    {
        // This is a string that needs to be converted from Unicode to ANSI.
        // Output the required buffer size for the ANSI string.
        *pcbNeeded /= sizeof(WCHAR);
    }
    else if (*pType == REG_NONE)
    {
        if (cbUnicodeData == sizeof(OSVERSIONINFOW) && _wcsicmp(pwszValueName, SPLREG_OS_VERSION) == 0)
        {
            // This is a Unicode OSVERSIONINFOW structure that needs to be converted to an ANSI OSVERSIONINFOA.
            *pcbNeeded = sizeof(OSVERSIONINFOA);
        }
        else if (cbUnicodeData == sizeof(OSVERSIONINFOEXW) && _wcsicmp(pwszValueName, SPLREG_OS_VERSIONEX) == 0)
        {
            // This is a Unicode OSVERSIONINFOEXW structure that needs to be converted to an ANSI OSVERSIONINFOEXA.
            *pcbNeeded = sizeof(OSVERSIONINFOEXA);
        }
        else
        {
            // Other REG_NONE value, nothing to do.
            goto Cleanup;
        }
    }

    // Check if the supplied buffer is large enough for the ANSI data.
    if (nSize < *pcbNeeded)
    {
        dwReturnValue = ERROR_MORE_DATA;
        goto Cleanup;
    }

    // Allocate a temporary buffer for the Unicode data.
    pUnicodeData = HeapAlloc(hProcessHeap, 0, cbUnicodeData);
    if (!pUnicodeData)
    {
        dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
        ERR("HeapAlloc failed!\n");
        goto Cleanup;
    }

    if (dwReturnValue == ERROR_SUCCESS)
    {
        // ERROR_SUCCESS: The buffer is large enough for the ANSI and the Unicode string,
        // so the Unicode string has been copied into pData. Copy it to pUnicodeData.
        CopyMemory(pUnicodeData, pData, cbUnicodeData);
    }
    else
    {
        // ERROR_MORE_DATA: The buffer is large enough for the ANSI string, but not for the Unicode string.
        // We have to call GetPrinterDataExW again with the temporary buffer.
        dwReturnValue = GetPrinterDataExW(hPrinter, pwszKeyName, pwszValueName, NULL, (PBYTE)pUnicodeData, cbUnicodeData, &cbUnicodeData);
        if (dwReturnValue != ERROR_SUCCESS)
            goto Cleanup;
    }

    if (*pType == REG_SZ || *pType == REG_MULTI_SZ || *pType == REG_EXPAND_SZ)
    {
        // Convert the Unicode string to ANSI.
        WideCharToMultiByte(CP_ACP, 0, (PWSTR)pUnicodeData, cbUnicodeData / sizeof(WCHAR), (PSTR)pData, *pcbNeeded, NULL, NULL);
    }
    else
    {
        // This is a REG_NONE with either OSVERSIONINFOW or OSVERSIONINFOEXW.
        // Copy the fields and convert the Unicode CSD Version string to ANSI.
        pInfoW = (POSVERSIONINFOEXW)pUnicodeData;
        pInfoA = (POSVERSIONINFOEXA)pData;
        pInfoA->dwMajorVersion = pInfoW->dwMajorVersion;
        pInfoA->dwMinorVersion = pInfoW->dwMinorVersion;
        pInfoA->dwBuildNumber = pInfoW->dwBuildNumber;
        pInfoA->dwPlatformId = pInfoW->dwPlatformId;
        WideCharToMultiByte(CP_ACP, 0, pInfoW->szCSDVersion, -1, pInfoA->szCSDVersion, sizeof(pInfoA->szCSDVersion), NULL, NULL);

        if (cbUnicodeData == sizeof(OSVERSIONINFOW))
        {
            pInfoA->dwOSVersionInfoSize = sizeof(OSVERSIONINFOA);
        }
        else
        {
            pInfoA->dwOSVersionInfoSize = sizeof(OSVERSIONINFOEXA);
            pInfoA->wServicePackMajor = pInfoW->wServicePackMajor;
            pInfoA->wServicePackMinor = pInfoW->wServicePackMinor;
            pInfoA->wSuiteMask = pInfoW->wSuiteMask;
            pInfoA->wProductType = pInfoW->wProductType;
            pInfoA->wReserved = pInfoW->wReserved;
        }
    }

Cleanup:
    if (pwszKeyName)
        HeapFree(hProcessHeap, 0, pwszKeyName);

    if (pwszValueName)
        HeapFree(hProcessHeap, 0, pwszValueName);

    if (pUnicodeData)
        HeapFree(hProcessHeap, 0, pUnicodeData);

    return dwReturnValue;
}

DWORD WINAPI
GetPrinterDataExW(HANDLE hPrinter, LPCWSTR pKeyName, LPCWSTR pValueName, LPDWORD pType, LPBYTE pData, DWORD nSize, LPDWORD pcbNeeded)
{
    const WCHAR wszEmptyString[] = L"";

    BYTE DummyData;
    DWORD dwErrorCode = 0;
    DWORD dwType = REG_NONE;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;

    TRACE("GetPrinterDataExW(%p, %S, %S, %p, %p, %lu, %p)\n", hPrinter, pKeyName, pValueName, pType, pData, nSize, pcbNeeded);

    // Sanity checks
    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    // Yes, instead of declaring these pointers unique in the IDL file (and perfectly accepting NULL pointers this way),
    // Windows does it differently for GetPrinterDataExW and points them to empty variables.
    if (!pKeyName)
        pKeyName = wszEmptyString;

    if (!pType)
        pType = &dwType;

    if (!pData && !nSize)
        pData = &DummyData;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcGetPrinterDataEx(pHandle->hPrinter, pKeyName, pValueName, pType, pData, nSize, pcbNeeded);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    return dwErrorCode;
}

DWORD WINAPI
GetPrinterDataW(HANDLE hPrinter, LPWSTR pValueName, LPDWORD pType, LPBYTE pData, DWORD nSize, LPDWORD pcbNeeded)
{
    TRACE("GetPrinterDataW(%p, %S, %p, %p, %lu, %p)\n", hPrinter, pValueName, pType, pData, nSize, pcbNeeded);
    return GetPrinterDataExW(hPrinter, L"PrinterDriverData", pValueName, pType, pData, nSize, pcbNeeded);
}

DWORD WINAPI
SetPrinterDataA(HANDLE hPrinter, PSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    TRACE("SetPrinterDataA(%p, %s, %lu, %p, %lu)\n", hPrinter, pValueName, Type, pData, cbData);
    return SetPrinterDataExA(hPrinter, "PrinterDriverData", pValueName, Type, pData, cbData);
}

DWORD WINAPI
SetPrinterDataExA(HANDLE hPrinter, LPCSTR pKeyName, LPCSTR pValueName, DWORD Type, LPBYTE pData, DWORD cbData)
{
    DWORD cch;
    DWORD dwReturnValue;
    PWSTR pwszKeyName = NULL;
    PWSTR pwszValueName = NULL;
    PWSTR pUnicodeData = NULL;

    TRACE("SetPrinterDataExA(%p, %s, %s, %lu, %p, %lu)\n", hPrinter, pKeyName, pValueName, Type, pData, cbData);

    if (pKeyName)
    {
        // Convert pKeyName to a Unicode string pwszKeyName
        cch = strlen(pKeyName);

        pwszKeyName = HeapAlloc(hProcessHeap, 0, (cch + 1) * sizeof(WCHAR));
        if (!pwszKeyName)
        {
            dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
            ERR("HeapAlloc failed!\n");
            goto Cleanup;
        }

        MultiByteToWideChar(CP_ACP, 0, pKeyName, -1, pwszKeyName, cch + 1);
    }

    if (pValueName)
    {
        // Convert pValueName to a Unicode string pwszValueName
        cch = strlen(pValueName);

        pwszValueName = HeapAlloc(hProcessHeap, 0, (cch + 1) * sizeof(WCHAR));
        if (!pwszValueName)
        {
            dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
            ERR("HeapAlloc failed!\n");
            goto Cleanup;
        }

        MultiByteToWideChar(CP_ACP, 0, pValueName, -1, pwszValueName, cch + 1);
    }

    if (Type == REG_SZ || Type == REG_MULTI_SZ || Type == REG_EXPAND_SZ)
    {
        // Convert pData to a Unicode string pUnicodeData.
        pUnicodeData = HeapAlloc(hProcessHeap, 0, cbData * sizeof(WCHAR));
        if (!pUnicodeData)
        {
            dwReturnValue = ERROR_NOT_ENOUGH_MEMORY;
            ERR("HeapAlloc failed!\n");
            goto Cleanup;
        }

        cch = cbData ? MultiByteToWideChar(CP_ACP, 0, (PCSTR)pData, cbData, pUnicodeData, cbData) : 0;

        pData = (PBYTE)pUnicodeData;
        cbData = cch * sizeof(WCHAR);
    }

    dwReturnValue = SetPrinterDataExW(hPrinter, pwszKeyName, pwszValueName, Type, pData, cbData);

Cleanup:
    if (pwszKeyName)
        HeapFree(hProcessHeap, 0, pwszKeyName);

    if (pwszValueName)
        HeapFree(hProcessHeap, 0, pwszValueName);

    if (pUnicodeData)
        HeapFree(hProcessHeap, 0, pUnicodeData);

    return dwReturnValue;
}

DWORD WINAPI
SetPrinterDataExW(HANDLE hPrinter, LPCWSTR pKeyName, LPCWSTR pValueName, DWORD Type, LPBYTE pData, DWORD cbData)
{
    const WCHAR wszEmptyString[] = L"";

    DWORD dwErrorCode = 0;
    PSPOOLER_HANDLE pHandle = (PSPOOLER_HANDLE)hPrinter;

    TRACE("SetPrinterDataExW(%p, %S, %S, %lu, %p, %lu)\n", hPrinter, pKeyName, pValueName, Type, pData, cbData);

    // Sanity checks
    if (!pHandle)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName)
        pKeyName = wszEmptyString;

    // Do the RPC call
    RpcTryExcept
    {
        dwErrorCode = _RpcSetPrinterDataEx(pHandle->hPrinter, pKeyName, pValueName, Type, pData, cbData);
    }
    RpcExcept(EXCEPTION_EXECUTE_HANDLER)
    {
        dwErrorCode = RpcExceptionCode();
    }
    RpcEndExcept;

    return dwErrorCode;
}

DWORD WINAPI
SetPrinterDataW(HANDLE hPrinter, PWSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    TRACE("SetPrinterDataW(%p, %S, %lu, %p, %lu)\n", hPrinter, pValueName, Type, pData, cbData);
    return SetPrinterDataExW(hPrinter, L"PrinterDriverData", pValueName, Type, pData, cbData);
}
