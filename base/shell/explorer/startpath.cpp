/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tell which paths the thread of the taskbar can open without waiting for a server
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <winioctl.h>

enum
{
    START_PATH_LENGTH = 1024,
    START_PATH_LINKS = 32
};

enum START_STEP
{
    StartStepNone,
    StartStepFollowed,
    StartStepUnknown
};

/* REPARSE_DATA_BUFFER of the WDK, whose header does not go with windows.h. The flags are those of a symbolic link, and the
   names of a junction start there */
struct START_REPARSE
{
    ULONG Tag;
    USHORT DataLength;
    USHORT Reserved;
    USHORT SubstituteOffset;
    USHORT SubstituteLength;
    USHORT PrintOffset;
    USHORT PrintLength;
    ULONG Flags;
};

#define START_REPARSE_RELATIVE 1

/* Where the link leads. pszLink is a link and cchRoot the length of its volume with the backslash */
static START_STEP
StartReadReparsePoint(PCWSTR pszLink, SIZE_T cchRoot, PWSTR pszTarget)
{
    union
    {
        START_REPARSE Header;
        BYTE Bytes[MAXIMUM_REPARSE_DATA_BUFFER_SIZE];
    } Data;
    WCHAR szName[START_PATH_LENGTH];
    SIZE_T cbNames, cch = 0;
    DWORD cb = 0;
    BOOL bRead, bLink;
    HANDLE hLink = CreateFileW(pszLink, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);

    if (hLink == INVALID_HANDLE_VALUE)
        return StartStepUnknown;
    bRead = DeviceIoControl(hLink, FSCTL_GET_REPARSE_POINT, NULL, 0, &Data, sizeof(Data), &cb, NULL);
    CloseHandle(hLink);
    if (!bRead || cb < FIELD_OFFSET(START_REPARSE, SubstituteOffset))
        return StartStepUnknown;
    bLink = Data.Header.Tag == IO_REPARSE_TAG_SYMLINK;
    if (!bLink && Data.Header.Tag != IO_REPARSE_TAG_MOUNT_POINT)
        return IsReparseTagNameSurrogate(Data.Header.Tag) ? StartStepUnknown : StartStepNone;
    cbNames = bLink ? sizeof(START_REPARSE) : FIELD_OFFSET(START_REPARSE, Flags);
    if (cb < cbNames || cbNames + Data.Header.SubstituteOffset + Data.Header.SubstituteLength > cb ||
        Data.Header.SubstituteLength >= sizeof(szName))
    {
        return StartStepUnknown;
    }
    CopyMemory(szName, Data.Bytes + cbNames + Data.Header.SubstituteOffset, Data.Header.SubstituteLength);
    szName[Data.Header.SubstituteLength / sizeof(WCHAR)] = UNICODE_NULL;
    if (bLink && (Data.Header.Flags & START_REPARSE_RELATIVE))
        cch = szName[0] == L'\\' ? cchRoot - 1 : (SIZE_T)(PathFindFileNameW(pszLink) - pszLink);
    if (FAILED(StringCchCopyNW(pszTarget, START_PATH_LENGTH, pszLink, cch)) ||
        FAILED(StringCchCatW(pszTarget, START_PATH_LENGTH, szName)))
    {
        return StartStepUnknown;
    }
    return StartStepFollowed;
}

/* Replaces the first link on the way by what it leads to. No name is looked at before all that are above it */
static START_STEP
StartFollowLink(PWSTR pszPath, SIZE_T cchRoot)
{
    WCHAR szTarget[START_PATH_LENGTH];

    for (SIZE_T i = cchRoot; pszPath[i]; i++)
    {
        START_STEP Step = StartStepNone;
        DWORD Attributes, Error;
        WCHAR Next = pszPath[i + 1];

        if (Next && Next != L'\\')
            continue;
        pszPath[i + 1] = UNICODE_NULL;
        Attributes = GetFileAttributesW(pszPath);
        Error = Attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
        if (Error == ERROR_SUCCESS && (Attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            Step = StartReadReparsePoint(pszPath, cchRoot, szTarget);
        pszPath[i + 1] = Next;
        switch (Error)
        {
            case ERROR_SUCCESS:
                break;
            case ERROR_FILE_NOT_FOUND:
            case ERROR_PATH_NOT_FOUND:
            case ERROR_INVALID_NAME:
            case ERROR_BAD_PATHNAME:
            case ERROR_INVALID_DRIVE:
            case ERROR_NOT_READY:
                return StartStepNone;
            default:
                return StartStepUnknown;
        }
        if (Step == StartStepFollowed && (FAILED(StringCchCatW(szTarget, _countof(szTarget), pszPath + i + 1)) ||
                                          FAILED(StringCchCopyW(pszPath, START_PATH_LENGTH, szTarget))))
        {
            return StartStepUnknown;
        }
        if (Step != StartStepNone)
            return Step;
        if (!Next)
            break;
        i++;
    }
    return StartStepNone;
}

/* The one place that tells whether whoever opens the path could wait for a server. Everything Start does on the thread of the
   taskbar asks here first. A local path can lead to a server through its drive and through any link on the way. The object
   manager is asked about the drive, because GetDriveType opens its root. What cannot be told passes for the network */
BOOL StartMenu2_IsNetworkPath(IN PCWSTR pszPath)
{
    WCHAR szPath[START_PATH_LENGTH], szFull[START_PATH_LENGTH], szDevice[START_PATH_LENGTH], szDrive[3] = L"?:";
    BOOL bNative = FALSE;

    if (!pszPath || !*pszPath)
        return FALSE;
    if (FAILED(StringCchCopyW(szPath, _countof(szPath), pszPath)))
        return TRUE;
    for (UINT i = 0; i < START_PATH_LINKS; i++)
    {
        PWSTR pszRest = szPath;
        SIZE_T cchRoot;
        START_STEP Step;
        DWORD cch;

        for (PWSTR p = szPath; *p; p++)
        {
            if (*p == L'/')
                *p = L'\\';
        }
        if (!StrCmpNW(szPath, L"\\\\?\\", 4) || !StrCmpNW(szPath, L"\\\\.\\", 4) || !StrCmpNW(szPath, L"\\??\\", 4))
        {
            pszRest += 4;
            bNative = TRUE;
        }
        if (pszRest == szPath ? PathIsUNCW(szPath) : !StrCmpNIW(pszRest, L"UNC\\", 4))
            return TRUE;
        if (PathGetDriveNumberW(pszRest) >= 0)
        {
            cch = GetFullPathNameW(pszRest, _countof(szFull), szFull, NULL);
            if (!cch || cch >= _countof(szFull))
                return TRUE;
            szDrive[0] = szFull[0];
            if (!QueryDosDeviceW(szDrive, szDevice, _countof(szDevice)))
                return GetLastError() != ERROR_FILE_NOT_FOUND;
            if (StrStrIW(szDevice, L"Redirector") || StrStrIW(szDevice, L"\\Device\\Mup") || StrStrIW(szDevice, L"\\UNC\\") ||
                StrStrW(szDevice, L"\\;"))
            {
                return TRUE;
            }
            /* A drive can stand for a folder of another drive */
            if (!StrCmpNW(szDevice, L"\\??\\", 4))
            {
                PathRemoveBackslashW(szDevice);
                if (FAILED(StringCchCopyW(szPath, _countof(szPath), szDevice)) ||
                    FAILED(StringCchCatW(szPath, _countof(szPath), szFull + 2)))
                {
                    return TRUE;
                }
                continue;
            }
            cchRoot = 3;
        }
        else if (bNative && !StrCmpNIW(pszRest, L"Volume{", 7) && StrChrW(pszRest, L'\\'))
        {
            if (FAILED(StringCchPrintfW(szDevice, _countof(szDevice), L"\\\\?\\%s", pszRest)))
                return TRUE;
            cch = GetFullPathNameW(szDevice, _countof(szFull), szFull, NULL);
            if (!cch || cch >= _countof(szFull) || !StrChrW(szFull + 4, L'\\'))
                return TRUE;
            cchRoot = StrChrW(szFull + 4, L'\\') - szFull + 1;
        }
        else
        {
            /* The name of an item of the shell, or a device */
            return bNative || i;
        }
        Step = StartFollowLink(szFull, cchRoot);
        if (Step != StartStepFollowed)
            return Step == StartStepUnknown;
        StringCchCopyW(szPath, _countof(szPath), szFull);
    }
    return TRUE;
}
