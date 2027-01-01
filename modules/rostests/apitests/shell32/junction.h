/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Junctions and files for the tests of file operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <winioctl.h>
#include <ndk/umtypes.h>
#include <ndk/iotypes.h>

static BOOL
MakeJunction(PCWSTR Link, PCWSTR Target)
{
    union
    {
        REPARSE_DATA_BUFFER Data;
        UCHAR Bytes[FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) + (MAX_PATH + 8) * sizeof(WCHAR)];
    } Reparse = {};
    const DWORD Header = FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer);
    WCHAR Name[MAX_PATH + 4];
    DWORD Returned;
    USHORT Length;
    HANDLE Handle;
    BOOL Set;

    if (FAILED(StringCchPrintfW(Name, _countof(Name), L"\\??\\%s", Target)) || !CreateDirectoryW(Link, NULL))
        return FALSE;
    Handle = CreateFileW(Link, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
        return FALSE;
    Length = (USHORT)(lstrlenW(Name) * sizeof(WCHAR));
    Reparse.Data.ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    Reparse.Data.MountPointReparseBuffer.SubstituteNameLength = Length;
    Reparse.Data.MountPointReparseBuffer.PrintNameOffset = Length + sizeof(WCHAR);
    CopyMemory(Reparse.Data.MountPointReparseBuffer.PathBuffer, Name, Length);
    Reparse.Data.ReparseDataLength = (USHORT)(FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) - Header +
                                              Length + 2 * sizeof(WCHAR));
    Set = DeviceIoControl(Handle, FSCTL_SET_REPARSE_POINT, &Reparse, Header + Reparse.Data.ReparseDataLength, NULL, 0,
                          &Returned, NULL);
    CloseHandle(Handle);
    return Set;
}

static BOOL
MakeFile(PCWSTR Path)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    CloseHandle(File);
    return TRUE;
}

static BOOL
IsThere(PCWSTR Path)
{
    return GetFileAttributesW(Path) != INVALID_FILE_ATTRIBUTES;
}
