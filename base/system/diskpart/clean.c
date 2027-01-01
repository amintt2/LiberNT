/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/clean.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"
#include "vdiskres.h"

#define NDEBUG
#include <debug.h>


EXIT_CODE
clean_main(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    PLIST_ENTRY Entry;
    PPARTENTRY PartEntry;
    PVOLENTRY VolumeEntry;
    BOOL bAll = FALSE, Written = FALSE;
    PUCHAR SectorsBuffer = NULL;
    ULONG Size;
    INT i;
    IO_STATUS_BLOCK IoStatusBlock;
    HANDLE FileHandle = NULL;
    LARGE_INTEGER Offset, Count, MaxCount, DiskSize;
    NTSTATUS Status;

    DPRINT("Clean()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentDisk == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_DISK);
        return FOCUS_FAILURE;
    }

    /* Do not allow to clean the disk holding the system or boot volume */
    if (IsChangeRefused(CurrentDisk, NULL, NULL, IDS_CLEAN_SYSTEM))
        return FOCUS_FAILURE;

    for (i = 1; i < argc; i++)
    {
        if (_wcsicmp(argv[i], L"all") == 0)
            bAll = TRUE;
        else if (_wcsicmp(argv[i], L"noerr") != 0)
            return RefuseChange(IDS_ERROR_INVALID_ARGS);
    }

    /* Is it still this disk? Ask before anything is dismounted, and again on the handle that writes. */
    Status = OpenDiskToClean(CurrentDisk, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &FileHandle);
    if (!NT_SUCCESS(Status))
        return FailChange(Status, IDS_CLEAN_FAIL);
    NtClose(FileHandle);
    FileHandle = NULL;

    /* The partitions and the volumes go away */
    FocusDisk(CurrentDisk);

    /* Dismount and remove all logical partitions */
    while (!IsListEmpty(&CurrentDisk->LogicalPartListHead))
    {
        Entry = RemoveHeadList(&CurrentDisk->LogicalPartListHead);
        PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);

        /* Dismount the logical partition */
        if (PartEntry->IsPartitioned)
        {
            if (DismountVolume(PartEntry, TRUE) == STATUS_TARGET_CHANGED)
                Status = STATUS_TARGET_CHANGED;
            VolumeEntry = GetVolumeFromPartition(PartEntry);
            if (VolumeEntry)
                RemoveVolume(VolumeEntry);
        }

        /* Delete it */
        RtlFreeHeap(RtlGetProcessHeap(), 0, PartEntry);
    }

    /* Dismount and remove all primary partitions */
    while (!IsListEmpty(&CurrentDisk->PrimaryPartListHead))
    {
        Entry = RemoveHeadList(&CurrentDisk->PrimaryPartListHead);
        PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);

        /* Dismount the primary partition */
        if (PartEntry->IsPartitioned)
        {
            if (DismountVolume(PartEntry, TRUE) == STATUS_TARGET_CHANGED)
                Status = STATUS_TARGET_CHANGED;
            VolumeEntry = GetVolumeFromPartition(PartEntry);
            if (VolumeEntry)
                RemoveVolume(VolumeEntry);
        }

        /* Delete it */
        RtlFreeHeap(RtlGetProcessHeap(), 0, PartEntry);
    }


    /* Initialize the disk entry */
    CurrentDisk->ExtendedPartition = NULL;
    CurrentDisk->Dirty = FALSE;
    CurrentDisk->NewDisk = TRUE;
    CurrentDisk->PartitionStyle = PARTITION_STYLE_RAW;

    /* Wipe the layout buffer */
    RtlFreeHeap(RtlGetProcessHeap(), 0, CurrentDisk->LayoutBuffer);

    CurrentDisk->LayoutBuffer = NULL;

    /* A partition was not on this disk any more */
    if (!NT_SUCCESS(Status))
        return FailChange(Status, IDS_CLEAN_FAIL);

    /* Allocate a 1MB sectors buffer */
    SectorsBuffer = RtlAllocateHeap(RtlGetProcessHeap(),
                                    HEAP_ZERO_MEMORY,
                                    1024 * 1024);
    if (SectorsBuffer == NULL)
    {
        DPRINT1("Failed to allocate the sectors buffer!\n");
        return FailChange(STATUS_TARGET_CHANGED, IDS_CLEAN_FAIL);
    }

    /* Open the disk for writing */
    Status = OpenDiskToClean(CurrentDisk, GENERIC_READ | GENERIC_WRITE, 0, &FileHandle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Failed to open the disk! (Status 0x%08lx)\n", Status);
        goto done;
    }

    if (!CurrentDisk->TableTrusted)
        ConResPuts(StdOut, IDS_CLEAN_DAMAGED);

    /* Clean sectors, with the size that was compared on this handle */
    DiskSize.QuadPart = CurrentDisk->Identity.Length;
    Written = TRUE;
    if (bAll)
    {
        MaxCount.QuadPart = DiskSize.QuadPart / (1024 * 1024);
        for (Count.QuadPart = 0; Count.QuadPart < MaxCount.QuadPart; Count.QuadPart++)
        {
            Offset.QuadPart = Count.QuadPart * (1024 * 1024);
            Status = NtWriteFile(FileHandle,
                                 NULL,
                                 NULL,
                                 NULL,
                                 &IoStatusBlock,
                                 SectorsBuffer,
                                 1024 * 1024,
                                 &Offset,
                                 NULL);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("Failed to write MB! (Status 0x%08lx)\n", Status);
                goto done;
            }
        }

        Size = (ULONG)(DiskSize.QuadPart % (1024 * 1024));
        if (Size != 0)
        {
            Offset.QuadPart = MaxCount.QuadPart * (1024 * 1024);
            Status = NtWriteFile(FileHandle,
                                 NULL,
                                 NULL,
                                 NULL,
                                 &IoStatusBlock,
                                 SectorsBuffer,
                                 Size,
                                 &Offset,
                                 NULL);
            if (!NT_SUCCESS(Status))
            {
                DPRINT1("Failed to write the last part! (Status 0x%08lx)\n", Status);
                goto done;
            }
        }
    }
    else
    {
        /* Clean the first MB */
        Size = (ULONG)min(DiskSize.QuadPart, 1024 * 1024);
        Offset.QuadPart = 0;
        Status = NtWriteFile(FileHandle,
                             NULL,
                             NULL,
                             NULL,
                             &IoStatusBlock,
                             SectorsBuffer,
                             Size,
                             &Offset,
                             NULL);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("Failed to write the first MB! (Status 0x%08lx)\n", Status);
            goto done;
        }

        /* Clean the last MB */
        Offset.QuadPart = DiskSize.QuadPart - Size;
        Status = NtWriteFile(FileHandle,
                             NULL,
                             NULL,
                             NULL,
                             &IoStatusBlock,
                             SectorsBuffer,
                             Size,
                             &Offset,
                             NULL);
        if (!NT_SUCCESS(Status))
        {
            DPRINT1("Failed to write the last MB! (Status 0x%08lx)\n", Status);
            goto done;
        }
    }

    Status = NtDeviceIoControlFile(FileHandle,
                                   NULL,
                                   NULL,
                                   NULL,
                                   &IoStatusBlock,
                                   IOCTL_DISK_DELETE_DRIVE_LAYOUT,
                                   NULL,
                                   0,
                                   NULL,
                                   0);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Failed to delete the drive layout! (Status 0x%08lx)\n", Status);
        goto done;
    }

    /* Nothing may be left, and the empty disk is what the next change is checked against */
    Status = ReadLayoutBuffer(FileHandle, CurrentDisk);
    if (NT_SUCCESS(Status))
        Status = IdentifyDisk(FileHandle, CurrentDisk);
    if (NT_SUCCESS(Status) && !CurrentDisk->TableTrusted)
        Status = STATUS_UNSUCCESSFUL;

done:
    if (FileHandle != NULL)
        NtClose(FileHandle);

    RtlFreeHeap(RtlGetProcessHeap(), 0, SectorsBuffer);

    if (!NT_SUCCESS(Status))
        return FailChange(Written && Status == STATUS_TARGET_CHANGED ? STATUS_UNSUCCESSFUL : Status, IDS_CLEAN_FAIL);

    ConResPuts(StdOut, IDS_CLEAN_SUCCESS);
    return EXIT_SUCCESS;
}
