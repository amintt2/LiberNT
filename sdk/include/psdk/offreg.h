/*
 * PROJECT:     LiberNT SDK
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Offline registry API
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <windef.h>
#include <winbase.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef PVOID ORHKEY, *PORHKEY;

VOID WINAPI ORGetVersion(PDWORD pdwMajorVersion, PDWORD pdwMinorVersion);
DWORD WINAPI ORStart(VOID);
DWORD WINAPI ORShutdown(VOID);
DWORD WINAPI ORCreateHive(PORHKEY phkResult);
DWORD WINAPI OROpenHive(PCWSTR lpHivePath, PORHKEY phkResult);
DWORD WINAPI OROpenHiveByHandle(HANDLE FileHandle, PORHKEY phkResult);
DWORD WINAPI ORMergeHives(PORHKEY HiveHandles, ULONG HiveCount, PORHKEY phkResult);
DWORD WINAPI ORSaveHive(ORHKEY Handle, PCWSTR lpHivePath, DWORD dwOsMajorVersion, DWORD dwOsMinorVersion);
DWORD WINAPI ORCloseHive(ORHKEY Handle);
DWORD WINAPI OROpenKey(ORHKEY Handle, PCWSTR lpSubKeyName, PORHKEY phkResult);
DWORD WINAPI ORCreateKey(ORHKEY Handle, PCWSTR lpSubKey, PWSTR lpClass, DWORD dwOptions,
                         PSECURITY_DESCRIPTOR pSecurityDescriptor, PORHKEY phkResult, PDWORD pdwDisposition);
DWORD WINAPI ORCloseKey(ORHKEY Handle);
DWORD WINAPI ORDeleteKey(ORHKEY Handle, PCWSTR lpSubKey);
DWORD WINAPI ORRenameKey(ORHKEY Handle, PCWSTR lpNewName);
DWORD WINAPI OREnumKey(ORHKEY Handle, DWORD dwIndex, PWSTR lpName, PDWORD lpcName, PWSTR lpClass, PDWORD lpcClass,
                       PFILETIME lpftLastWriteTime);
DWORD WINAPI ORQueryInfoKey(ORHKEY Handle, PWSTR lpClass, PDWORD lpcClass, PDWORD lpcSubKeys, PDWORD lpcMaxSubKeyLen,
                            PDWORD lpcMaxClassLen, PDWORD lpcValues, PDWORD lpcMaxValueNameLen, PDWORD lpcMaxValueLen,
                            PDWORD lpcbSecurityDescriptor, PFILETIME lpftLastWriteTime);
DWORD WINAPI ORGetKeySecurity(ORHKEY Handle, SECURITY_INFORMATION SecurityInformation,
                              PSECURITY_DESCRIPTOR pSecurityDescriptor, PDWORD lpcbSecurityDescriptor);
DWORD WINAPI ORSetKeySecurity(ORHKEY Handle, SECURITY_INFORMATION SecurityInformation,
                              PSECURITY_DESCRIPTOR pSecurityDescriptor);
DWORD WINAPI ORGetVirtualFlags(ORHKEY Handle, PDWORD pdwFlags);
DWORD WINAPI ORSetVirtualFlags(ORHKEY Handle, DWORD dwFlags);
DWORD WINAPI ORGetValue(ORHKEY Handle, PCWSTR lpSubKey, PCWSTR lpValue, PDWORD pdwType, PVOID pvData, PDWORD pcbData);
DWORD WINAPI ORSetValue(ORHKEY Handle, PCWSTR lpValueName, DWORD dwType, const BYTE *lpData, DWORD cbData);
DWORD WINAPI ORDeleteValue(ORHKEY Handle, PCWSTR lpValueName);
DWORD WINAPI OREnumValue(ORHKEY Handle, DWORD dwIndex, PWSTR lpValueName, PDWORD lpcValueName, PDWORD lpType,
                         PBYTE lpData, PDWORD lpcbData);

#ifdef __cplusplus
}
#endif
