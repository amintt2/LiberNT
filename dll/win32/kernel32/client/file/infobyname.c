/*
 * PROJECT:     LiberNT Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Information of a file without a handle, and the short name policy of a volume
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <k32.h>
#include <winioctl.h>
#include "../../include/fileops.h"

#define NDEBUG
#include <debug.h>

BOOL
WINAPI
GetFileInformationByName(
    _In_ PCWSTR FileName,
    _In_ FILE_INFO_BY_NAME_CLASS FileInformationClass,
    _Out_writes_bytes_(FileInfoBufferSize) PVOID FileInfoBuffer,
    _In_ ULONG FileInfoBufferSize)
{
    static const FILE_INFORMATION_CLASS Classes[MaximumFileInfoByNameClass] =
    {
        [FileStatByNameInfo] = FileStatInformation,
        [FileStatLxByNameInfo] = FileStatLxInformation,
        [FileCaseSensitiveByNameInfo] = FileCaseSensitiveInformation,
        [FileStatBasicByNameInfo] = FileStatBasicInformation,
    };
    OBJECT_ATTRIBUTES Attributes;
    UNICODE_STRING Name;
    IO_STATUS_BLOCK Io;
    NTSTATUS Status;

    if ((ULONG)FileInformationClass >= ARRAYSIZE(Classes))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (!BasepGetNtPath(FileName, &Name, NULL))
        return FALSE;
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtQueryInformationByName(&Attributes, &Io, FileInfoBuffer, FileInfoBufferSize,
                                      Classes[FileInformationClass]);
    RtlFreeUnicodeString(&Name);
    if (NT_SUCCESS(Status))
        return TRUE;
    BaseSetLastNTError(Status);
    return FALSE;
}

BOOL
WINAPI
AreShortNamesEnabled(
    _In_ HANDLE Handle,
    _Out_ BOOL *Enabled)
{
    FILE_FS_PERSISTENT_VOLUME_INFORMATION State = { 0 };
    IO_STATUS_BLOCK Io;
    NTSTATUS Status;
    HANDLE Event;

    /* The handle may be an overlapped one */
    Status = NtCreateEvent(&Event, EVENT_ALL_ACCESS, NULL, NotificationEvent, FALSE);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    State.FlagMask = PERSISTENT_VOLUME_STATE_SHORT_NAME_CREATION_DISABLED;
    State.Version = 1;
    Status = NtFsControlFile(Handle, Event, NULL, NULL, &Io, FSCTL_QUERY_PERSISTENT_VOLUME_STATE,
                             &State, sizeof(State), &State, sizeof(State));
    if (Status == STATUS_PENDING)
    {
        NtWaitForSingleObject(Event, FALSE, NULL);
        Status = Io.Status;
    }
    NtClose(Event);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return FALSE;
    }

    *Enabled = !(State.VolumeFlags & PERSISTENT_VOLUME_STATE_SHORT_NAME_CREATION_DISABLED);
    return TRUE;
}
