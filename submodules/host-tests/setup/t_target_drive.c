/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Setup goes on only when the drive letter leads to the volume it installs to
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <string.h>
#include <wchar.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <ndk/rtlfuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/iofuncs.h>
#include <strsafe.h>
#include <hostcheck.h>

typedef struct _TARGET_SETTINGS
{
    WCHAR SystemVolume[MAX_PATH];
    WCHAR SystemDrive[3];
    WCHAR SystemRoot[MAX_PATH];
} TARGET_SETTINGS, *PTARGET_SETTINGS;

#define DPRINT1(...) ((void)0)

static const WCHAR *DriveDevice, *VolumeDevice;
static NTSTATUS OpenDrive, OpenVolume, Query;
static int Open;

NTSTATUS NTAPI
NtOpenFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes, PIO_STATUS_BLOCK Io, ULONG Share, ULONG Options)
{
    BOOL Drive = !memcmp(Attributes->ObjectName->Buffer, L"\\??\\C:\\", 7 * sizeof(WCHAR));
    NTSTATUS Status = Drive ? OpenDrive : OpenVolume;

    HOST_CHECK(!(Access & ~(FILE_READ_ATTRIBUTES | SYNCHRONIZE)));
    if (!Drive)
        HOST_CHECK(Attributes->ObjectName->Length == 24 * sizeof(WCHAR) &&
                   !memcmp(Attributes->ObjectName->Buffer, L"\\Device\\HarddiskVolume2\\", 24 * sizeof(WCHAR)));
    if (NT_SUCCESS(Status))
    {
        *Handle = Drive ? (HANDLE)1 : (HANDLE)2;
        Open++;
    }
    return Status;
}

ULONG NTAPI RtlNtStatusToDosError(NTSTATUS Status) { return Status ? ERROR_GEN_FAILURE : ERROR_SUCCESS; }

NTSTATUS NTAPI NtClose(HANDLE Handle) { Open--; return STATUS_SUCCESS; }

NTSTATUS NTAPI
NtQueryObject(HANDLE Handle, OBJECT_INFORMATION_CLASS Class, PVOID Buffer, ULONG Length, PULONG Needed)
{
    POBJECT_NAME_INFORMATION Name = Buffer;
    const WCHAR *Device = Handle == (HANDLE)1 ? DriveDevice : VolumeDevice;
    USHORT Size = 0;

    while (Device[Size]) Size++;
    Size *= sizeof(WCHAR);
    HOST_CHECK(Class == ObjectNameInformation && Length >= sizeof(*Name) + Size);
    memcpy(Name + 1, Device, Size);
    Name->Name.Buffer = (PWSTR)(Name + 1);
    Name->Name.Length = Name->Name.MaximumLength = Size;
    return Query;
}

#include "target_drive.h"

static TARGET_SETTINGS Settings;

static DWORD
Check(const WCHAR *Drive, const WCHAR *Volume)
{
    DWORD Error;

    DriveDevice = Drive;
    VolumeDevice = Volume;
    Error = CheckTargetDrive(&Settings);
    HOST_CHECK(Open == 0);
    return Error;
}

int main(void)
{
    StringCchCopyW(Settings.SystemVolume, MAX_PATH, L"\\Device\\HarddiskVolume2");
    StringCchCopyW(Settings.SystemDrive, 3, L"C:");
    StringCchCopyW(Settings.SystemRoot, MAX_PATH, L"C:\\Windows");

    HOST_CHECK(Check(L"\\Device\\HarddiskVolume2\\", L"\\Device\\HarddiskVolume2\\") == ERROR_SUCCESS);
    HOST_CHECK(Check(L"\\Device\\HarddiskVolume1\\", L"\\Device\\HarddiskVolume2\\") == ERROR_INVALID_DRIVE);
    HOST_CHECK(Check(L"\\Device\\HarddiskVolume20\\", L"\\Device\\HarddiskVolume2\\") == ERROR_INVALID_DRIVE);
    HOST_CHECK(Check(L"", L"") == ERROR_INVALID_DRIVE);

    OpenDrive = STATUS_OBJECT_NAME_NOT_FOUND;
    HOST_CHECK(Check(L"\\D\\", L"\\D\\") != ERROR_SUCCESS);
    OpenDrive = STATUS_SUCCESS;
    OpenVolume = STATUS_SHARING_VIOLATION;
    HOST_CHECK(Check(L"\\D\\", L"\\D\\") != ERROR_SUCCESS);
    OpenVolume = STATUS_SUCCESS;
    Query = STATUS_BUFFER_OVERFLOW;
    HOST_CHECK(Check(L"\\D\\", L"\\D\\") != ERROR_SUCCESS);
    Query = STATUS_SUCCESS;

    StringCchCopyW(Settings.SystemRoot, MAX_PATH, L"D:\\Windows");
    HOST_CHECK(Check(L"\\D\\", L"\\D\\") == ERROR_INVALID_DRIVE);
    return HOST_CHECK_DONE();
}
