/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/shrink.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"
#include "vdiskres.h"

#include <fslib/volresize.h>

#define NDEBUG
#include <debug.h>

VOID
PrintResizeSize(
    _In_ UINT MessageId,
    _In_ ULONGLONG ullBytes)
{
    WCHAR szUnitBuffer[8];
    INT nUnitId;

    if (ullBytes >= SIZE_10TB)
    {
        ullBytes /= SIZE_1TB;
        nUnitId = IDS_UNIT_TB;
    }
    else if (ullBytes >= SIZE_10GB)
    {
        ullBytes /= SIZE_1GB;
        nUnitId = IDS_UNIT_GB;
    }
    else if (ullBytes >= SIZE_10MB)
    {
        ullBytes /= SIZE_1MB;
        nUnitId = IDS_UNIT_MB;
    }
    else if (ullBytes >= SIZE_10KB)
    {
        ullBytes /= SIZE_1KB;
        nUnitId = IDS_UNIT_KB;
    }
    else
    {
        nUnitId = IDS_UNIT_B;
    }

    LoadStringW(GetModuleHandle(NULL), nUnitId, szUnitBuffer, ARRAYSIZE(szUnitBuffer));
    ConResPrintf(StdOut, MessageId, ullBytes, szUnitBuffer);
}

VOID
RefreshResizedVolume(VOID)
{
    WCHAR VolumeName[MAX_PATH];

    wcscpy(VolumeName, CurrentVolume->VolumeName);

    DestroyVolumeList();
    DestroyPartitionList();
    CreatePartitionList();
    CreateVolumeList();

    FocusVolumeName(VolumeName);
}

EXIT_CODE
shrink_main(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    UNICODE_STRING VolumePath;
    VOLRESIZE_INFO Info;
    ULONGLONG ullDesired = 0, ullMinimum = 0, ullReclaim;
    BOOL bDesired = FALSE, bMinimum = FALSE, bQueryMax = FALSE;
    PWSTR pszSuffix = NULL;
    HANDLE DiskHandle;
    NTSTATUS Status;
    INT i;

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentVolume == NULL)
    {
        ConResPuts(StdOut, IDS_SHRINK_NO_VOLUME);
        return FOCUS_FAILURE;
    }

    for (i = 1; i < argc; i++)
    {
        if (HasPrefix(argv[i], L"desired=", &pszSuffix))
        {
            if (!IsDecString(pszSuffix))
            {
                return RefuseChange(IDS_ERROR_INVALID_ARGS);
            }
            ullDesired = _wcstoui64(pszSuffix, NULL, 10);
            bDesired = TRUE;
        }
        else if (HasPrefix(argv[i], L"minimum=", &pszSuffix))
        {
            if (!IsDecString(pszSuffix))
            {
                return RefuseChange(IDS_ERROR_INVALID_ARGS);
            }
            ullMinimum = _wcstoui64(pszSuffix, NULL, 10);
            bMinimum = TRUE;
        }
        else if (_wcsicmp(argv[i], L"querymax") == 0)
        {
            bQueryMax = TRUE;
        }
        else if (_wcsicmp(argv[i], L"nowait") != 0 &&
                 _wcsicmp(argv[i], L"noerr") != 0)
        {
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
        }
    }

    /* Without a place on a disk, nothing tells this volume from another one */
    if (CurrentVolume->pExtents == NULL || CurrentVolume->pExtents->NumberOfDiskExtents == 0)
        return RefuseChange(IDS_TARGET_CHANGED);

    Status = VerifyVolume(CurrentVolume);
    if (!NT_SUCCESS(Status))
        return FailVolumeChange(Status, 0);

    RtlInitUnicodeString(&VolumePath, CurrentVolume->DeviceName);
    Status = VolResizeQuery(&VolumePath, &Info);
    if (Status == STATUS_NOT_SUPPORTED)
    {
        return RefuseChange(IDS_SHRINK_FS_NOT_SUPPORTED);
    }
    if (!NT_SUCCESS(Status))
    {
        return RefuseChange(IDS_RESIZE_INVALID_PARAMETER);
    }

    if (bQueryMax)
    {
        PrintResizeSize(IDS_SHRINK_QUERYMAX, Info.MaxReclaimableBytes);
        return EXIT_SUCCESS;
    }

    if ((bDesired && ullDesired > Info.PartitionBytes / SIZE_1MB) ||
        (bMinimum && ullMinimum > Info.PartitionBytes / SIZE_1MB))
    {
        return RefuseChange(IDS_RESIZE_INVALID_PARAMETER);
    }

    if (bDesired)
        ullReclaim = ullDesired * SIZE_1MB;
    else if (bMinimum)
        ullReclaim = ullMinimum * SIZE_1MB;
    else
        ullReclaim = Info.MaxReclaimableBytes;

    if ((bDesired || bMinimum) && ullReclaim == 0)
    {
        return RefuseChange(IDS_SHRINK_TOO_SMALL);
    }

    if (ullReclaim > Info.MaxReclaimableBytes)
    {
        if (bDesired && bMinimum && ullMinimum * SIZE_1MB <= Info.MaxReclaimableBytes)
        {
            ullReclaim = Info.MaxReclaimableBytes;
        }
        else
        {
            return RefuseChange(IDS_SHRINK_TOO_BIG);
        }
    }

    if (ullReclaim == 0)
    {
        return RefuseChange(IDS_SHRINK_TOO_SMALL);
    }

    ullReclaim -= ullReclaim % Info.BytesPerSector;
    Status = OpenDiskOfVolume(CurrentVolume, &DiskHandle);
    if (!NT_SUCCESS(Status))
        return FailVolumeChange(Status, 0);

    Status = VolResizeShrinkOnDisk(&VolumePath, DiskHandle, ullReclaim, NULL, NULL);
    NtClose(DiskHandle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("VolResizeShrink failed 0x%08lx\n", Status);
        return FailVolumeChange(STATUS_UNSUCCESSFUL, IDS_SHRINK_TOO_BIG);
    }

    PrintResizeSize(IDS_SHRINK_SUCCESS, ullReclaim);
    RefreshResizedVolume();
    return EXIT_SUCCESS;
}
