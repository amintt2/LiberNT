/*
 * PROJECT:     ReactOS Local Spooler
 * LICENSE:     GPL-2.0+ (https://spdx.org/licenses/GPL-2.0+)
 * PURPOSE:     Functions related to Printer Configuration Data
 * COPYRIGHT:   Copyright 2017 Colin Finck (colin@reactos.org)
 */

#include "precomp.h"

DWORD WINAPI
LocalGetPrinterData(HANDLE hPrinter, PWSTR pValueName, PDWORD pType, PBYTE pData, DWORD nSize, PDWORD pcbNeeded)
{
    TRACE("LocalGetPrinterData(%p, %S, %p, %p, %lu, %p)\n", hPrinter, pValueName, pType, pData, nSize, pcbNeeded);

    // The ReactOS Printing Stack forwards all GetPrinterData calls to GetPrinterDataEx as soon as possible.
    // This function may only be called if localspl.dll is used together with Windows Printing Stack components.
    WARN("This function should never be called!\n");
    return LocalGetPrinterDataEx(hPrinter, L"PrinterDriverData", pValueName, pType, pData, nSize, pcbNeeded);
}

static DWORD
_MakePrinterSubKey(PLOCAL_PRINTER_HANDLE pPrinterHandle, PCWSTR pKeyName, PWSTR* ppwszSubKey)
{
    const WCHAR wszBackslash[] = L"\\";

    size_t cbSubKey;
    PWSTR p;

    // Sanity check
    if (!pKeyName || !*pKeyName)
        return ERROR_INVALID_PARAMETER;

    // Allocate a buffer for the subkey "PrinterName\KeyName".
    cbSubKey = (wcslen(pPrinterHandle->pPrinter->pwszPrinterName) + 1 + wcslen(pKeyName) + 1) * sizeof(WCHAR);
    *ppwszSubKey = DllAllocSplMem(cbSubKey);
    if (!*ppwszSubKey)
        return ERROR_NOT_ENOUGH_MEMORY;

    // Concatenate the subkey.
    p = *ppwszSubKey;
    StringCbCopyExW(p, cbSubKey, pPrinterHandle->pPrinter->pwszPrinterName, &p, &cbSubKey, 0);
    StringCbCopyExW(p, cbSubKey, wszBackslash, &p, &cbSubKey, 0);
    StringCbCopyExW(p, cbSubKey, pKeyName, &p, &cbSubKey, 0);

    return ERROR_SUCCESS;
}

static DWORD
_LocalGetPrinterHandleData(PLOCAL_PRINTER_HANDLE pPrinterHandle, PCWSTR pKeyName, PCWSTR pValueName, PDWORD pType, PBYTE pData, DWORD nSize, PDWORD pcbNeeded)
{
    DWORD dwErrorCode;
    HKEY hKey = NULL;
    PWSTR pwszSubKey = NULL;

    dwErrorCode = _MakePrinterSubKey(pPrinterHandle, pKeyName, &pwszSubKey);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    // Open the subkey.
    dwErrorCode = (DWORD)RegOpenKeyExW(hPrintersKey, pwszSubKey, 0, KEY_READ, &hKey);
    if (dwErrorCode != ERROR_SUCCESS)
    {
        ERR("RegOpenKeyExW failed for \"%S\" with error %lu!\n", pwszSubKey, dwErrorCode);
        goto Cleanup;
    }

    // Query the desired value.
    *pcbNeeded = nSize;
    dwErrorCode = (DWORD)RegQueryValueExW(hKey, pValueName, NULL, pType, pData, pcbNeeded);

Cleanup:
    if (hKey)
        RegCloseKey(hKey);

    if (pwszSubKey)
        DllFreeSplMem(pwszSubKey);

    return dwErrorCode;
}

static DWORD
_LocalGetPrintServerHandleData(PCWSTR pValueName, PDWORD pType, PBYTE pData, DWORD nSize, PDWORD pcbNeeded)
{
    DWORD dwErrorCode;

    if (_wcsicmp(pValueName, SPLREG_DEFAULT_SPOOL_DIRECTORY) == 0 ||
        _wcsicmp(pValueName, SPLREG_PORT_THREAD_PRIORITY) == 0 ||
        _wcsicmp(pValueName, SPLREG_SCHEDULER_THREAD_PRIORITY) == 0 ||
        _wcsicmp(pValueName, SPLREG_BEEP_ENABLED) == 0 ||
        _wcsicmp(pValueName, SPLREG_ALLOW_USER_MANAGEFORMS) == 0)
    {
        *pcbNeeded = nSize;
        return (DWORD)RegQueryValueExW(hPrintersKey, pValueName, NULL, pType, pData, pcbNeeded);
    }
    else if (_wcsicmp(pValueName, SPLREG_PORT_THREAD_PRIORITY_DEFAULT) == 0 ||
        _wcsicmp(pValueName, SPLREG_SCHEDULER_THREAD_PRIORITY_DEFAULT) == 0)
    {
        // Store a DWORD value as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Apparently, these values don't serve a purpose anymore.
        *((PDWORD)pData) = 0;
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_NET_POPUP) == 0 ||
        _wcsicmp(pValueName, SPLREG_RETRY_POPUP) == 0 ||
        _wcsicmp(pValueName, SPLREG_NET_POPUP_TO_COMPUTER) == 0 ||
        _wcsicmp(pValueName, SPLREG_EVENT_LOG) == 0 ||
        _wcsicmp(pValueName, SPLREG_RESTART_JOB_ON_POOL_ERROR) == 0 ||
        _wcsicmp(pValueName, SPLREG_RESTART_JOB_ON_POOL_ENABLED) == 0)
    {
        HKEY hKey;

        dwErrorCode = (DWORD)RegOpenKeyExW(hPrintKey, L"Providers", 0, KEY_READ, &hKey);
        if (dwErrorCode != ERROR_SUCCESS)
        {
            ERR("RegOpenKeyExW failed for \"Providers\" with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        *pcbNeeded = nSize;
        dwErrorCode = (DWORD)RegQueryValueExW(hKey, pValueName, NULL, pType, pData, pcbNeeded);
        RegCloseKey(hKey);
        return dwErrorCode;
    }
    else if (_wcsicmp(pValueName, SPLREG_MAJOR_VERSION) == 0)
    {
        // Store a DWORD value as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Apparently, these values don't serve a purpose anymore.
        *((PDWORD)pData) = dwSpoolerMajorVersion;
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_MINOR_VERSION) == 0)
    {
        // Store a DWORD value as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Apparently, these values don't serve a purpose anymore.
        *((PDWORD)pData) = dwSpoolerMinorVersion;
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_ARCHITECTURE) == 0)
    {
        // Store a string as REG_NONE with the length of the environment name string.
        *pType = REG_NONE;
        *pcbNeeded = cbCurrentEnvironment;
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Copy the environment name as the output value for SPLREG_ARCHITECTURE.
        CopyMemory(pData, wszCurrentEnvironment, cbCurrentEnvironment);
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_OS_VERSION) == 0)
    {
        POSVERSIONINFOW pInfo = (POSVERSIONINFOW)pData;

        // Store the OSVERSIONINFOW structure as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(OSVERSIONINFOW);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Return OS version information.
        pInfo->dwOSVersionInfoSize = sizeof(OSVERSIONINFOW);
        GetVersionExW(pInfo);
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_OS_VERSIONEX) == 0)
    {
        POSVERSIONINFOEXW pInfo = (POSVERSIONINFOEXW)pData;

        // Store the OSVERSIONINFOEXW structure as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(OSVERSIONINFOEXW);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Return extended OS version information.
        pInfo->dwOSVersionInfoSize = sizeof(OSVERSIONINFOEXW);
        GetVersionExW((POSVERSIONINFOW)pInfo);
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_DS_PRESENT) == 0)
    {
        PDSROLE_PRIMARY_DOMAIN_INFO_BASIC pInfo;

        // We want to store a REG_DWORD value.
        *pType = REG_DWORD;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Get information about the domain membership of this computer.
        dwErrorCode = DsRoleGetPrimaryDomainInformation(NULL, DsRolePrimaryDomainInfoBasic, (PBYTE*)&pInfo);
        if (dwErrorCode != ERROR_SUCCESS)
        {
            ERR("DsRoleGetPrimaryDomainInformation failed with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        // Return whether this computer is a workstation or server inside a domain.
        *((PDWORD)pData) = (pInfo->MachineRole == DsRole_RoleMemberWorkstation || pInfo->MachineRole == DsRole_RoleMemberServer);
        DsRoleFreeMemory(pInfo);
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_DS_PRESENT_FOR_USER) == 0)
    {
        DWORD cch;
        PWSTR p;
        WCHAR wszComputerName[MAX_COMPUTERNAME_LENGTH + 1];
        WCHAR wszUserSam[UNLEN + 1];

        // We want to store a REG_DWORD value.
        *pType = REG_DWORD;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Get the local Computer Name.
        cch = MAX_COMPUTERNAME_LENGTH + 1;
        if (!GetComputerNameW(wszComputerName, &cch))
        {
            dwErrorCode = GetLastError();
            ERR("GetComputerNameW failed with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        // Get the User Name in the SAM format.
        // This could either be:
        //     COMPUTERNAME\User
        //     DOMAINNAME\User
        cch = UNLEN + 1;
        if (!GetUserNameExW(NameSamCompatible, wszUserSam, &cch))
        {
            dwErrorCode = GetLastError();
            ERR("GetUserNameExW failed with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        // Terminate the SAM-formatted User Name at the backslash.
        p = wcschr(wszUserSam, L'\\');
        *p = 0;

        // Compare it with the Computer Name.
        // If they differ, this User is part of a domain.
        *((PDWORD)pData) = (wcscmp(wszUserSam, wszComputerName) != 0);
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_REMOTE_FAX) == 0)
    {
        // Store a DWORD value as REG_NONE.
        *pType = REG_NONE;
        *pcbNeeded = sizeof(DWORD);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // TODO: We don't support any fax service yet, but let's return the same value as Windows Server 2003 here.
        *((PDWORD)pData) = 1;
        return ERROR_SUCCESS;
    }
    else if (_wcsicmp(pValueName, SPLREG_DNS_MACHINE_NAME) == 0)
    {
        DWORD cchDnsName = 0;

        // Get the length of the fully-qualified computer DNS name.
        GetComputerNameExW(ComputerNameDnsFullyQualified, NULL, &cchDnsName);
        dwErrorCode = GetLastError();
        if (dwErrorCode != ERROR_MORE_DATA)
        {
            ERR("GetComputerNameExW failed with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        // Check if our supplied buffer is large enough.
        *pType = REG_SZ;
        *pcbNeeded = cchDnsName * sizeof(WCHAR);
        if (nSize < *pcbNeeded)
            return ERROR_MORE_DATA;

        // Get the actual DNS name.
        if (!GetComputerNameExW(ComputerNameDnsFullyQualified, (PWSTR)pData, &cchDnsName))
        {
            dwErrorCode = GetLastError();
            ERR("GetComputerNameExW failed with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        // Lowercase the output just like Windows does.
        _wcslwr((PWSTR)pData);
        return ERROR_SUCCESS;
    }
    else
    {
        // For all other, unknown settings, we just return ERROR_INVALID_PARAMETER.
        // That also includes SPLREG_WEBSHAREMGMT, which is supported in Windows Server 2003 according to the documentation,
        // but is actually not!
        return ERROR_INVALID_PARAMETER;
    }
}

DWORD WINAPI
LocalGetPrinterDataEx(HANDLE hPrinter, PCWSTR pKeyName, PCWSTR pValueName, PDWORD pType, PBYTE pData, DWORD nSize, PDWORD pcbNeeded)
{
    BYTE Temp;
    DWORD dwErrorCode;
    DWORD dwTemp;
    PLOCAL_HANDLE pHandle = (PLOCAL_HANDLE)hPrinter;

    TRACE("LocalGetPrinterDataEx(%p, %S, %S, %p, %p, %lu, %p)\n", hPrinter, pKeyName, pValueName, pType, pData, nSize, pcbNeeded);

    // Even if GetPrinterDataExW in winspool ensures that the RPC function is never called without a valid pointer for pType,
    // it's officially optional. Windows' fpGetPrinterDataEx also works with NULL for pType!
    // Ensure here that it is always set to simplify the code later.
    if (!pType)
        pType = &dwTemp;

    // pData is later fed to RegQueryValueExW in many cases. When calling it with zero buffer size, RegQueryValueExW returns a
    // different error code based on whether pData is NULL or something else.
    // Ensure here that ERROR_MORE_DATA is always returned.
    if (!pData)
        pData = &Temp;

    if (!pHandle)
    {
        dwErrorCode = ERROR_INVALID_HANDLE;
    }
    else if (!pcbNeeded)
    {
        dwErrorCode = ERROR_INVALID_PARAMETER;
    }
    else if (pHandle->HandleType == HandleType_Printer)
    {
        dwErrorCode = _LocalGetPrinterHandleData(pHandle->pSpecificHandle, pKeyName, pValueName, pType, pData, nSize, pcbNeeded);
    }
    else if (pHandle->HandleType == HandleType_PrintServer)
    {
        dwErrorCode = _LocalGetPrintServerHandleData(pValueName, pType, pData, nSize, pcbNeeded);
    }
    else
    {
        dwErrorCode = ERROR_INVALID_HANDLE;
    }

    SetLastError(dwErrorCode);
    return dwErrorCode;
}

DWORD WINAPI
LocalSetPrinterData(HANDLE hPrinter, PWSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    TRACE("LocalSetPrinterData(%p, %S, %lu, %p, %lu)\n", hPrinter, pValueName, Type, pData, cbData);

    // The ReactOS Printing Stack forwards all SetPrinterData calls to SetPrinterDataEx as soon as possible.
    // This function may only be called if localspl.dll is used together with Windows Printing Stack components.
    WARN("This function should never be called!\n");
    return LocalSetPrinterDataEx(hPrinter, L"PrinterDriverData", pValueName, Type, pData, cbData);
}

static DWORD
_LocalSetPrinterHandleData(PLOCAL_PRINTER_HANDLE pPrinterHandle, PCWSTR pKeyName, PCWSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    DWORD dwErrorCode;
    HKEY hKey = NULL;
    PWSTR pwszSubKey = NULL;

    if (pKeyName && wcscmp(pKeyName, L"\\") == 0 && pValueName && _wcsicmp(pValueName, L"Name") == 0)
        return ERROR_ACCESS_DENIED;

    dwErrorCode = _MakePrinterSubKey(pPrinterHandle, pKeyName, &pwszSubKey);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    // Open the subkey.
    dwErrorCode = (DWORD)RegOpenKeyExW(hPrintersKey, pwszSubKey, 0, KEY_SET_VALUE, &hKey);
    if (dwErrorCode == ERROR_FILE_NOT_FOUND)
        dwErrorCode = (DWORD)RegCreateKeyExW(hPrintersKey, pwszSubKey, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &hKey, NULL);
    if (dwErrorCode != ERROR_SUCCESS)
    {
        ERR("RegOpenKeyExW failed for \"%S\" with error %lu!\n", pwszSubKey, dwErrorCode);
        goto Cleanup;
    }

    // Set the value.
    dwErrorCode = (DWORD)RegSetValueExW(hKey, pValueName, 0, Type, pData, cbData);

Cleanup:
    if (hKey)
        RegCloseKey(hKey);

    if (pwszSubKey)
        DllFreeSplMem(pwszSubKey);

    return dwErrorCode;
}

static DWORD
_LocalSetPrintServerHandleData(PCWSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    DWORD dwErrorCode;

    if (_wcsicmp(pValueName, SPLREG_DEFAULT_SPOOL_DIRECTORY) == 0 ||
        _wcsicmp(pValueName, SPLREG_PORT_THREAD_PRIORITY) == 0 ||
        _wcsicmp(pValueName, SPLREG_SCHEDULER_THREAD_PRIORITY) == 0 ||
        _wcsicmp(pValueName, SPLREG_BEEP_ENABLED) == 0 ||
        _wcsicmp(pValueName, SPLREG_ALLOW_USER_MANAGEFORMS) == 0)
    {
        return (DWORD)RegSetValueExW(hPrintersKey, pValueName, 0, Type, pData, cbData);
    }
    else if (_wcsicmp(pValueName, SPLREG_NET_POPUP) == 0 ||
        _wcsicmp(pValueName, SPLREG_RETRY_POPUP) == 0 ||
        _wcsicmp(pValueName, SPLREG_NET_POPUP_TO_COMPUTER) == 0 ||
        _wcsicmp(pValueName, SPLREG_EVENT_LOG) == 0 ||
        _wcsicmp(pValueName, SPLREG_RESTART_JOB_ON_POOL_ERROR) == 0 ||
        _wcsicmp(pValueName, SPLREG_RESTART_JOB_ON_POOL_ENABLED) == 0 ||
        _wcsicmp(pValueName, L"NoRemotePrinterDrivers") == 0)
    {
        HKEY hKey;

        dwErrorCode = (DWORD)RegOpenKeyExW(hPrintKey, L"Providers", 0, KEY_SET_VALUE, &hKey);
        if (dwErrorCode != ERROR_SUCCESS)
        {
            ERR("RegOpenKeyExW failed for \"Providers\" with error %lu!\n", dwErrorCode);
            return dwErrorCode;
        }

        dwErrorCode = (DWORD)RegSetValueExW(hKey, pValueName, 0, Type, pData, cbData);
        RegCloseKey(hKey);
        return dwErrorCode;
    }
    else if (_wcsicmp(pValueName, SPLREG_WEBSHAREMGMT) == 0)
    {
        WARN("Attempting to set WebShareMgmt, which is based on IIS and therefore not supported. Returning fake success!\n");
        return ERROR_SUCCESS;
    }
    else
    {
        // For all other, unknown settings, we just return ERROR_INVALID_PARAMETER.
        return ERROR_INVALID_PARAMETER;
    }
}

DWORD WINAPI
LocalSetPrinterDataEx(HANDLE hPrinter, PCWSTR pKeyName, PCWSTR pValueName, DWORD Type, PBYTE pData, DWORD cbData)
{
    DWORD dwErrorCode;
    PLOCAL_HANDLE pHandle = (PLOCAL_HANDLE)hPrinter;

    TRACE("LocalSetPrinterDataEx(%p, %S, %S, %lu, %p, %lu)\n", hPrinter, pKeyName, pValueName, Type, pData, cbData);

    if (!pHandle)
    {
        dwErrorCode = ERROR_INVALID_HANDLE;
    }
    else if (pHandle->HandleType == HandleType_Printer)
    {
        dwErrorCode = _LocalSetPrinterHandleData(pHandle->pSpecificHandle, pKeyName, pValueName, Type, pData, cbData);
        if (dwErrorCode == ERROR_SUCCESS)
            NotifyChange(PRINTER_CHANGE_SET_PRINTER_DRIVER, ((PLOCAL_PRINTER_HANDLE)pHandle->pSpecificHandle)->pPrinter, 0, NULL, 0);
    }
    else if (pHandle->HandleType == HandleType_PrintServer)
    {
        dwErrorCode = _LocalSetPrintServerHandleData(pValueName, Type, pData, cbData);
    }
    else
    {
        dwErrorCode = ERROR_INVALID_HANDLE;
    }

    SetLastError(dwErrorCode);
    return dwErrorCode;
}

static DWORD
_OpenPrinterDataKey(HANDLE hPrinter, PCWSTR pKeyName, REGSAM samDesired, PHKEY phKey)
{
    DWORD dwErrorCode;
    PLOCAL_HANDLE pHandle = (PLOCAL_HANDLE)hPrinter;
    PLOCAL_PRINTER_HANDLE pPrinterHandle;
    PWSTR pwszSubKey;

    if (!pHandle || pHandle->HandleType != HandleType_Printer)
        return ERROR_INVALID_HANDLE;

    if (!pKeyName)
        return ERROR_INVALID_PARAMETER;

    pPrinterHandle = pHandle->pSpecificHandle;
    if (!*pKeyName)
        return (DWORD)RegOpenKeyExW(hPrintersKey, pPrinterHandle->pPrinter->pwszPrinterName, 0, samDesired, phKey);

    dwErrorCode = _MakePrinterSubKey(pPrinterHandle, pKeyName, &pwszSubKey);
    if (dwErrorCode != ERROR_SUCCESS)
        return dwErrorCode;

    dwErrorCode = (DWORD)RegOpenKeyExW(hPrintersKey, pwszSubKey, 0, samDesired, phKey);
    DllFreeSplMem(pwszSubKey);
    return dwErrorCode;
}

/* The values directly below the printer key are the settings of the printer itself */
static BOOL
_IsMainPrinterKey(PCWSTR pKeyName)
{
    return pKeyName[wcsspn(pKeyName, L"\\")] == UNICODE_NULL;
}

static void
_NotifyPrinterDataChange(HANDLE hPrinter)
{
    PLOCAL_PRINTER_HANDLE pPrinterHandle = ((PLOCAL_HANDLE)hPrinter)->pSpecificHandle;

    NotifyChange(PRINTER_CHANGE_SET_PRINTER_DRIVER, pPrinterHandle->pPrinter, 0, NULL, 0);
}

DWORD WINAPI
LocalDeletePrinterData(HANDLE hPrinter, PWSTR pValueName)
{
    return LocalDeletePrinterDataEx(hPrinter, L"PrinterDriverData", pValueName);
}

DWORD WINAPI
LocalDeletePrinterDataEx(HANDLE hPrinter, PCWSTR pKeyName, PCWSTR pValueName)
{
    DWORD dwErrorCode;
    HKEY hKey;

    TRACE("LocalDeletePrinterDataEx(%p, %S, %S)\n", hPrinter, pKeyName, pValueName);

    if (!pKeyName || !*pKeyName || !pValueName)
        dwErrorCode = ERROR_INVALID_PARAMETER;
    else if (_IsMainPrinterKey(pKeyName))
        dwErrorCode = ERROR_ACCESS_DENIED;
    else
        dwErrorCode = _OpenPrinterDataKey(hPrinter, pKeyName, KEY_SET_VALUE, &hKey);

    if (dwErrorCode == ERROR_SUCCESS)
    {
        dwErrorCode = (DWORD)RegDeleteValueW(hKey, pValueName);
        RegCloseKey(hKey);
        if (dwErrorCode == ERROR_SUCCESS)
            _NotifyPrinterDataChange(hPrinter);
    }

    SetLastError(dwErrorCode);
    return dwErrorCode;
}

DWORD WINAPI
LocalDeletePrinterKey(HANDLE hPrinter, PCWSTR pKeyName)
{
    DWORD cchName;
    DWORD dwErrorCode;
    HKEY hKey;
    WCHAR wszName[256];

    TRACE("LocalDeletePrinterKey(%p, %S)\n", hPrinter, pKeyName);

    if (!pKeyName || (*pKeyName && _IsMainPrinterKey(pKeyName)))
    {
        dwErrorCode = ERROR_INVALID_PARAMETER;
        goto Cleanup;
    }

    dwErrorCode = _OpenPrinterDataKey(hPrinter, L"", KEY_READ | KEY_WRITE | DELETE, &hKey);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    if (*pKeyName)
    {
        dwErrorCode = (DWORD)RegDeleteTreeW(hKey, pKeyName + wcsspn(pKeyName, L"\\"));
    }
    else
    {
        for (;;)
        {
            cchName = _countof(wszName);
            dwErrorCode = (DWORD)RegEnumKeyExW(hKey, 0, wszName, &cchName, NULL, NULL, NULL, NULL);
            if (dwErrorCode == ERROR_SUCCESS)
                dwErrorCode = (DWORD)RegDeleteTreeW(hKey, wszName);
            if (dwErrorCode != ERROR_SUCCESS)
                break;
        }

        if (dwErrorCode == ERROR_NO_MORE_ITEMS)
            dwErrorCode = ERROR_SUCCESS;
    }

    RegCloseKey(hKey);
    if (dwErrorCode == ERROR_SUCCESS)
        _NotifyPrinterDataChange(hPrinter);

Cleanup:
    SetLastError(dwErrorCode);
    return dwErrorCode;
}

DWORD WINAPI
LocalEnumPrinterData(HANDLE hPrinter, DWORD dwIndex, PWSTR pValueName, DWORD cbValueName, PDWORD pcbValueName, PDWORD pType, PBYTE pData, DWORD cbData, PDWORD pcbData)
{
    DWORD cbMaxData;
    DWORD cchMaxName;
    DWORD cchName;
    DWORD dwErrorCode;
    HKEY hKey = NULL;
    PWSTR pwszName;

    TRACE("LocalEnumPrinterData(%p, %lu, %p, %lu, %p, %p, %p, %lu, %p)\n", hPrinter, dwIndex, pValueName, cbValueName, pcbValueName, pType, pData, cbData, pcbData);

    if (!pcbValueName || !pcbData || (cbValueName && !pValueName) || (cbData && !pData))
    {
        dwErrorCode = ERROR_INVALID_PARAMETER;
        goto Cleanup;
    }

    *pcbValueName = 0;
    *pcbData = 0;
    if (pType)
        *pType = REG_NONE;

    dwErrorCode = _OpenPrinterDataKey(hPrinter, L"PrinterDriverData", KEY_READ, &hKey);
    if (dwErrorCode == ERROR_FILE_NOT_FOUND)
        dwErrorCode = (cbValueName || cbData) ? ERROR_NO_MORE_ITEMS : ERROR_SUCCESS;
    if (dwErrorCode != ERROR_SUCCESS || !hKey)
        goto Cleanup;

    dwErrorCode = (DWORD)RegQueryInfoKeyW(hKey, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &cchMaxName, &cbMaxData, NULL, NULL);
    if (dwErrorCode != ERROR_SUCCESS)
        goto CloseKey;

    if (!cbValueName && !cbData)
    {
        *pcbValueName = (cchMaxName + 1) * sizeof(WCHAR);
        *pcbData = cbMaxData;
        goto CloseKey;
    }

    pwszName = DllAllocSplMem((cchMaxName + 1) * sizeof(WCHAR));
    if (!pwszName)
    {
        dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto CloseKey;
    }

    cchName = cchMaxName + 1;
    *pcbData = cbData;
    dwErrorCode = (DWORD)RegEnumValueW(hKey, dwIndex, pwszName, &cchName, NULL, pType, cbData ? pData : NULL, pcbData);
    if (dwErrorCode == ERROR_SUCCESS || (dwErrorCode == ERROR_MORE_DATA && cchName <= cchMaxName))
    {
        *pcbValueName = (cchName + 1) * sizeof(WCHAR);
        if (*pcbValueName > cbValueName)
            dwErrorCode = ERROR_MORE_DATA;
        else
            CopyMemory(pValueName, pwszName, *pcbValueName);
    }
    else
    {
        *pcbData = 0;
    }

    DllFreeSplMem(pwszName);

CloseKey:
    RegCloseKey(hKey);

Cleanup:
    SetLastError(dwErrorCode);
    return dwErrorCode;
}

DWORD WINAPI
LocalEnumPrinterDataEx(HANDLE hPrinter, PCWSTR pKeyName, PBYTE pEnumValues, DWORD cbEnumValues, PDWORD pcbEnumValues, PDWORD pnEnumValues)
{
    DWORD cbMaxData;
    DWORD cbName;
    DWORD cbValue;
    DWORD cchMaxName;
    DWORD cchName;
    DWORD cValues;
    DWORD dwErrorCode;
    DWORD dwType;
    DWORD i;
    HKEY hKey = NULL;
    PBYTE pValue = NULL;
    PPRINTER_ENUM_VALUESW pInfo = (PPRINTER_ENUM_VALUESW)pEnumValues;
    PWSTR pwszName = NULL;
    ULONGLONG cbNeeded;

    TRACE("LocalEnumPrinterDataEx(%p, %S, %p, %lu, %p, %p)\n", hPrinter, pKeyName, pEnumValues, cbEnumValues, pcbEnumValues, pnEnumValues);

    if (!pKeyName || !*pKeyName || !pcbEnumValues || !pnEnumValues || (cbEnumValues && !pEnumValues))
    {
        dwErrorCode = ERROR_INVALID_PARAMETER;
        goto Cleanup;
    }

    *pcbEnumValues = 0;
    *pnEnumValues = 0;

    dwErrorCode = _OpenPrinterDataKey(hPrinter, pKeyName, KEY_READ, &hKey);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    dwErrorCode = (DWORD)RegQueryInfoKeyW(hKey, NULL, NULL, NULL, NULL, NULL, NULL, &cValues, &cchMaxName, &cbMaxData, NULL, NULL);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    pwszName = DllAllocSplMem((cchMaxName + 1) * sizeof(WCHAR));
    pValue = DllAllocSplMem(cbMaxData + 1);
    if (!pwszName || !pValue)
    {
        dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    // Lay out the structures first, followed by the name and data of each value.
    cbNeeded = (ULONGLONG)cValues * sizeof(PRINTER_ENUM_VALUESW);
    for (i = 0; i < cValues; i++)
    {
        cchName = cchMaxName + 1;
        cbValue = cbMaxData;
        dwErrorCode = (DWORD)RegEnumValueW(hKey, i, pwszName, &cchName, NULL, &dwType, pValue, &cbValue);
        if (dwErrorCode == ERROR_NO_MORE_ITEMS)
            break;
        if (dwErrorCode != ERROR_SUCCESS)
            goto Cleanup;

        cbName = (cchName + 1) * sizeof(WCHAR);
        if (cbNeeded + cbName <= cbEnumValues)
        {
            pInfo[i].pValueName = (PWSTR)(pEnumValues + cbNeeded);
            pInfo[i].cbValueName = cbName;
            pInfo[i].dwType = dwType;
            CopyMemory(pInfo[i].pValueName, pwszName, cbName);
        }

        cbNeeded = (cbNeeded + cbName + 7) & ~7ULL;
        if (cbNeeded + cbValue <= cbEnumValues)
        {
            pInfo[i].pData = cbValue ? pEnumValues + cbNeeded : NULL;
            pInfo[i].cbData = cbValue;
            CopyMemory(pEnumValues + cbNeeded, pValue, cbValue);
        }

        cbNeeded = (cbNeeded + cbValue + 7) & ~7ULL;
    }

    if (cbNeeded > MAXDWORD)
    {
        dwErrorCode = ERROR_NOT_ENOUGH_MEMORY;
        goto Cleanup;
    }

    *pcbEnumValues = (DWORD)cbNeeded;
    dwErrorCode = (cbNeeded <= cbEnumValues) ? ERROR_SUCCESS : ERROR_MORE_DATA;
    if (dwErrorCode == ERROR_SUCCESS)
        *pnEnumValues = i;

Cleanup:
    if (hKey)
        RegCloseKey(hKey);
    if (pwszName)
        DllFreeSplMem(pwszName);
    if (pValue)
        DllFreeSplMem(pValue);

    SetLastError(dwErrorCode);
    return dwErrorCode;
}

DWORD WINAPI
LocalEnumPrinterKey(HANDLE hPrinter, PCWSTR pKeyName, PWSTR pSubkey, DWORD cbSubkey, PDWORD pcbSubkey)
{
    DWORD cchBuffer = cbSubkey / sizeof(WCHAR);
    DWORD cchName;
    DWORD cchNeeded = 0;
    DWORD dwErrorCode;
    DWORD i;
    HKEY hKey;
    WCHAR wszName[256];

    TRACE("LocalEnumPrinterKey(%p, %S, %p, %lu, %p)\n", hPrinter, pKeyName, pSubkey, cbSubkey, pcbSubkey);

    if (!pKeyName || !pcbSubkey || (cbSubkey && !pSubkey))
    {
        dwErrorCode = ERROR_INVALID_PARAMETER;
        goto Cleanup;
    }

    *pcbSubkey = 0;

    dwErrorCode = _OpenPrinterDataKey(hPrinter, pKeyName, KEY_READ, &hKey);
    if (dwErrorCode != ERROR_SUCCESS)
        goto Cleanup;

    for (i = 0;; i++)
    {
        cchName = _countof(wszName);
        dwErrorCode = (DWORD)RegEnumKeyExW(hKey, i, wszName, &cchName, NULL, NULL, NULL, NULL);
        if (dwErrorCode != ERROR_SUCCESS)
            break;

        cchName++;
        if (cchNeeded + cchName <= cchBuffer)
            CopyMemory(&pSubkey[cchNeeded], wszName, cchName * sizeof(WCHAR));
        cchNeeded += cchName;
    }

    RegCloseKey(hKey);
    if (dwErrorCode != ERROR_NO_MORE_ITEMS)
        goto Cleanup;

    // An empty list consists of the two terminating null characters only.
    if (!cchNeeded)
    {
        if (cchBuffer)
            pSubkey[0] = UNICODE_NULL;
        cchNeeded++;
    }

    if (cchNeeded < cchBuffer)
        pSubkey[cchNeeded] = UNICODE_NULL;
    cchNeeded++;

    *pcbSubkey = cchNeeded * sizeof(WCHAR);
    dwErrorCode = (cchNeeded <= cchBuffer) ? ERROR_SUCCESS : ERROR_MORE_DATA;

Cleanup:
    SetLastError(dwErrorCode);
    return dwErrorCode;
}
