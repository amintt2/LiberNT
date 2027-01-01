/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/convert.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"
#include "vdiskres.h"

#define NDEBUG
#include <debug.h>

NTSTATUS
CreateDisk(
    _In_ PDISKENTRY DiskEntry,
    _In_ PCREATE_DISK DiskInfo)
{
    HANDLE FileHandle;
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;

    DPRINT("CreateDisk(%lu %p)\n", DiskEntry->DiskNumber, DiskInfo);

    Status = OpenVerifiedDisk(DiskEntry, GENERIC_READ | GENERIC_WRITE, 0, &FileHandle);
    if (!NT_SUCCESS(Status))
        return Status;

    Status = NtDeviceIoControlFile(FileHandle,
                                   NULL,
                                   NULL,
                                   NULL,
                                   &Iosb,
                                   IOCTL_DISK_CREATE_DISK,
                                   DiskInfo,
                                   sizeof(*DiskInfo),
                                   NULL,
                                   0);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("NtDeviceIoControlFile() failed (Status %lx)\n", Status);
        goto done;
    }

    /* Free the layout buffer */
    if (DiskEntry->LayoutBuffer)
        RtlFreeHeap(RtlGetProcessHeap(), 0, DiskEntry->LayoutBuffer);

    DiskEntry->LayoutBuffer = NULL;
    DiskEntry->ExtendedPartition = NULL;
    DiskEntry->Dirty = FALSE;
    DiskEntry->NewDisk = TRUE;
    DiskEntry->PartitionStyle = DiskInfo->PartitionStyle;

    /* The new table has to be there, and it is what the next change is checked against */
    if (!NT_SUCCESS(ReadLayoutBuffer(FileHandle, DiskEntry)) ||
        !NT_SUCCESS(IdentifyDisk(FileHandle, DiskEntry)) ||
        !DiskEntry->TableTrusted ||
        DiskEntry->Identity.Layout->PartitionStyle != DiskInfo->PartitionStyle)
        Status = STATUS_UNSUCCESSFUL;

done:
    NtClose(FileHandle);

    return Status;
}


EXIT_CODE
ConvertGPT(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    CREATE_DISK DiskInfo;
    NTSTATUS Status;

    DPRINT("ConvertGPT()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentDisk == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_DISK);
        return FOCUS_FAILURE;
    }

    if (CurrentDisk->PartitionStyle == PARTITION_STYLE_GPT)
    {
        ConResPuts(StdOut, IDS_CONVERT_GPT_ALREADY);
        return EXIT_SUCCESS;
    }

    if (GetPrimaryPartitionCount(CurrentDisk) != 0)
    {
        return RefuseChange(IDS_CONVERT_GPT_NOT_EMPTY);
    }

#if 0
    /* Fail if disk size is less than 128MB */
    if (CurrentDisk->SectorCount.QuadPart * CurrentDisk->BytesPerSector < 128ULL * 1024ULL * 1024ULL)
    {
        ConResPuts(StdOut, IDS_CONVERT_GPT_TOO_SMALL);
        return EXIT_SUCCESS;
    }
#endif

    if (IsChangeRefused(CurrentDisk, NULL, NULL, IDS_CONVERT_SYSTEM))
        return FOCUS_FAILURE;

    DiskInfo.PartitionStyle = PARTITION_STYLE_GPT;
    CreateGUID(&DiskInfo.Gpt.DiskId);
    DiskInfo.Gpt.MaxPartitionCount = 128;

    FocusDisk(CurrentDisk);
    Status = CreateDisk(CurrentDisk, &DiskInfo);
    if (!NT_SUCCESS(Status))
        return FailChange(Status, 0);

    CurrentDisk->StartSector.QuadPart = AlignDown(CurrentDisk->LayoutBuffer->Gpt.StartingUsableOffset.QuadPart / CurrentDisk->BytesPerSector,
                                                  CurrentDisk->SectorAlignment) + (ULONGLONG)CurrentDisk->SectorAlignment;
    CurrentDisk->EndSector.QuadPart = AlignDown((CurrentDisk->LayoutBuffer->Gpt.StartingUsableOffset.QuadPart +
                                                 CurrentDisk->LayoutBuffer->Gpt.UsableLength.QuadPart) / CurrentDisk->BytesPerSector,
                                                CurrentDisk->SectorAlignment) - 1;

    ScanForUnpartitionedGptDiskSpace(CurrentDisk);
    ConResPuts(StdOut, IDS_CONVERT_GPT_SUCCESS);

    return EXIT_SUCCESS;
}


EXIT_CODE
ConvertMBR(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    CREATE_DISK DiskInfo;
    NTSTATUS Status;

    DPRINT("ConvertMBR()\n");

    if (!IsFocusCertain())
        return FOCUS_FAILURE;

    if (CurrentDisk == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_NO_DISK);
        return FOCUS_FAILURE;
    }

    if ((CurrentDisk->PartitionStyle == PARTITION_STYLE_MBR) ||
        (CurrentDisk->PartitionStyle == PARTITION_STYLE_RAW))
    {
        ConResPuts(StdOut, IDS_CONVERT_MBR_ALREADY);
        return EXIT_SUCCESS;
    }

    if (GetPrimaryPartitionCount(CurrentDisk) != 0)
    {
        return RefuseChange(IDS_CONVERT_MBR_NOT_EMPTY);
    }

    if (IsChangeRefused(CurrentDisk, NULL, NULL, IDS_CONVERT_SYSTEM))
        return FOCUS_FAILURE;

    DiskInfo.PartitionStyle = PARTITION_STYLE_MBR;
    CreateSignature(&DiskInfo.Mbr.Signature);

    FocusDisk(CurrentDisk);
    Status = CreateDisk(CurrentDisk, &DiskInfo);
    if (!NT_SUCCESS(Status))
        return FailChange(Status, 0);

    CurrentDisk->StartSector.QuadPart = (ULONGLONG)CurrentDisk->SectorAlignment;
    CurrentDisk->EndSector.QuadPart = min(CurrentDisk->SectorCount.QuadPart, 0x100000000) - 1;

    ScanForUnpartitionedMbrDiskSpace(CurrentDisk);
    ConResPuts(StdOut, IDS_CONVERT_MBR_SUCCESS);

    return EXIT_SUCCESS;
}
