/*
 * PROJECT:         ReactOS DiskPart
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            base/system/diskpart/select.c
 * PURPOSE:         Manages all the partitions of the OS in an interactive way.
 * PROGRAMMERS:     Lee Schroeder
 */

#include "diskpart.h"

#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

static
BOOL
ParseNumber(
    _In_ PWSTR Text,
    _Out_ PULONG Value)
{
    if (!IsDecString(Text))
        return FALSE;

    /* An earlier command can have left an error here */
    errno = 0;
    *Value = wcstoul(Text, NULL, 10);
    return errno != ERANGE;
}


/* The disk with the system partition, only if exactly one disk has one */
static
PDISKENTRY
GetSystemDisk(VOID)
{
    PLIST_ENTRY Entry, PartListEntry, ListHeads[2];
    PDISKENTRY DiskEntry, SystemDisk = NULL;
    INT i;

    for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
    {
        DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
        ListHeads[0] = &DiskEntry->PrimaryPartListHead;
        ListHeads[1] = &DiskEntry->LogicalPartListHead;
        for (i = 0; i < ARRAYSIZE(ListHeads); i++)
        {
            for (PartListEntry = ListHeads[i]->Flink; PartListEntry != ListHeads[i]; PartListEntry = PartListEntry->Flink)
            {
                if (!CONTAINING_RECORD(PartListEntry, PARTENTRY, ListEntry)->IsSystem)
                    continue;
                if (SystemDisk && SystemDisk != DiskEntry)
                    return NULL;
                SystemDisk = DiskEntry;
            }
        }
    }
    return SystemDisk;
}


EXIT_CODE
SelectDisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    PLIST_ENTRY Entry;
    PDISKENTRY DiskEntry;
    ULONG ulValue;

    DPRINT("Select Disk()\n");

    if (argc > 3)
    {
        FocusDisk(NULL);
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    if (argc == 2)
    {
        if (CurrentDisk == NULL)
            ConResPuts(StdOut, IDS_SELECT_NO_DISK);
        else
            ConResPrintf(StdOut, IDS_SELECT_DISK, CurrentDisk->DiskNumber);
        return EXIT_SUCCESS;
    }

    if (!_wcsicmp(argv[2], L"system"))
    {
        FocusDisk(GetSystemDisk());
        if (CurrentDisk == NULL)
        {
            ConResPuts(StdErr, IDS_SELECT_DISK_INVALID);
            return FOCUS_FAILURE;
        }
        ConResPrintf(StdOut, IDS_SELECT_DISK, CurrentDisk->DiskNumber);
        return EXIT_SUCCESS;
    }
    else if (!_wcsicmp(argv[2], L"next"))
    {
        if (CurrentDisk == NULL)
        {
            FocusDisk(NULL);
            ConResPuts(StdErr, IDS_SELECT_DISK_ENUM_NO_START);
            return FOCUS_FAILURE;
        }

        Entry = CurrentDisk->ListEntry.Flink;
        if (Entry == &DiskListHead)
        {
            FocusDisk(NULL);
            ConResPuts(StdErr, IDS_SELECT_DISK_ENUM_FINISHED);
            return FOCUS_FAILURE;
        }

        FocusDisk(CONTAINING_RECORD(Entry, DISKENTRY, ListEntry));
        ConResPrintf(StdOut, IDS_SELECT_DISK, CurrentDisk->DiskNumber);
        return EXIT_SUCCESS;
    }

    /* A selection that fails selects nothing, so that the next command can't change the earlier disk */
    FocusDisk(NULL);
    if (!ParseNumber(argv[2], &ulValue))
    {
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
    {
        DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
        if (DiskEntry->DiskNumber == ulValue)
        {
            FocusDisk(DiskEntry);
            ConResPrintf(StdOut, IDS_SELECT_DISK, CurrentDisk->DiskNumber);
            return EXIT_SUCCESS;
        }
    }

    ConResPuts(StdErr, IDS_SELECT_DISK_INVALID);
    return FOCUS_FAILURE;
}


static
ULONG
GetPartitionListNumber(
    _In_ PPARTENTRY SelectedEntry)
{
    PLIST_ENTRY Entry;
    PPARTENTRY PartEntry;
    ULONG PartNumber = 1;

    for (Entry = CurrentDisk->PrimaryPartListHead.Flink; Entry != &CurrentDisk->PrimaryPartListHead; Entry = Entry->Flink)
    {
        PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);
        if (CurrentDisk->PartitionStyle == PARTITION_STYLE_GPT ?
            IsEqualGUID(&PartEntry->Gpt.PartitionType, &PARTITION_ENTRY_UNUSED_GUID) :
            PartEntry->Mbr.PartitionType == PARTITION_ENTRY_UNUSED)
            continue;
        if (PartEntry == SelectedEntry)
            return PartNumber;
        PartNumber++;
    }

    if (CurrentDisk->PartitionStyle == PARTITION_STYLE_MBR)
    {
        for (Entry = CurrentDisk->LogicalPartListHead.Flink; Entry != &CurrentDisk->LogicalPartListHead; Entry = Entry->Flink)
        {
            PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);
            if (PartEntry->Mbr.PartitionType == PARTITION_ENTRY_UNUSED)
                continue;
            if (PartEntry == SelectedEntry)
                return PartNumber;
            PartNumber++;
        }
    }

    return 0;
}


EXIT_CODE
SelectPartition(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    PLIST_ENTRY Entry;
    PPARTENTRY PartEntry;
    ULONG ulValue;
    ULONG PartNumber = 1;

    DPRINT("Select Partition()\n");

    if (argc != 2)
        FocusPartition(NULL);
    if (argc > 3)
    {
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    if (CurrentDisk == NULL)
    {
        ConResPuts(StdOut, IDS_SELECT_PARTITION_NO_DISK);
        return FOCUS_FAILURE;
    }

    if (argc == 2)
    {
        if (CurrentPartition == NULL)
            ConResPuts(StdOut, IDS_SELECT_NO_PARTITION);
        else
            ConResPrintf(StdOut, IDS_SELECT_PARTITION, GetPartitionListNumber(CurrentPartition));
        return EXIT_SUCCESS;
    }

    if (!ParseNumber(argv[2], &ulValue))
    {
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    if (CurrentDisk->PartitionStyle == PARTITION_STYLE_MBR)
    {
        Entry = CurrentDisk->PrimaryPartListHead.Flink;
        while (Entry != &CurrentDisk->PrimaryPartListHead)
        {
            PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);

            if (PartEntry->Mbr.PartitionType != PARTITION_ENTRY_UNUSED)
            {
                if (PartNumber == ulValue)
                {
                    FocusPartition(PartEntry);
                    ConResPrintf(StdOut, IDS_SELECT_PARTITION, PartNumber);
                    return EXIT_SUCCESS;
                }

                PartNumber++;
            }

            Entry = Entry->Flink;
        }

        Entry = CurrentDisk->LogicalPartListHead.Flink;
        while (Entry != &CurrentDisk->LogicalPartListHead)
        {
            PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);

            if (PartEntry->Mbr.PartitionType != PARTITION_ENTRY_UNUSED)
            {
                if (PartNumber == ulValue)
                {
                    FocusPartition(PartEntry);
                    ConResPrintf(StdOut, IDS_SELECT_PARTITION, PartNumber);
                    return EXIT_SUCCESS;
                }

                PartNumber++;
            }
            Entry = Entry->Flink;
        }
    }
    else if (CurrentDisk->PartitionStyle == PARTITION_STYLE_GPT)
    {
        Entry = CurrentDisk->PrimaryPartListHead.Flink;
        while (Entry != &CurrentDisk->PrimaryPartListHead)
        {
            PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);

            if (!IsEqualGUID(&PartEntry->Gpt.PartitionType, &PARTITION_ENTRY_UNUSED_GUID))
            {
                if (PartNumber == ulValue)
                {
                    FocusPartition(PartEntry);
                    ConResPrintf(StdOut, IDS_SELECT_PARTITION, PartNumber);
                    return EXIT_SUCCESS;
                }

                PartNumber++;
            }

            Entry = Entry->Flink;
        }
    }

    ConResPuts(StdErr, IDS_SELECT_PARTITION_INVALID);
    return FOCUS_FAILURE;
}


EXIT_CODE
SelectVolume(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    PLIST_ENTRY Entry;
    PVOLENTRY VolumeEntry;
    ULONG ulValue;

    DPRINT("SelectVolume()\n");

    if (argc != 2)
        FocusVolume(NULL);
    if (argc > 3)
    {
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    if (argc == 2)
    {
        if (CurrentVolume == NULL)
            ConResPuts(StdOut, IDS_SELECT_NO_VOLUME);
        else
            ConResPrintf(StdOut, IDS_SELECT_VOLUME, CurrentVolume->VolumeNumber);
        return EXIT_SUCCESS;
    }

    if (iswalpha(argv[2][0]) &&
        (argv[2][1] == UNICODE_NULL ||
         (argv[2][1] == L':' && argv[2][2] == UNICODE_NULL)))
    {
        for (Entry = VolumeListHead.Flink; Entry != &VolumeListHead; Entry = Entry->Flink)
        {
            VolumeEntry = CONTAINING_RECORD(Entry, VOLENTRY, ListEntry);

            if (towupper(VolumeEntry->DriveLetter) == towupper(argv[2][0]))
            {
                FocusVolume(VolumeEntry);
                ConResPrintf(StdOut, IDS_SELECT_VOLUME, CurrentVolume->VolumeNumber);
                return EXIT_SUCCESS;
            }
        }

        ConResPuts(StdErr, IDS_SELECT_VOLUME_INVALID);
        return FOCUS_FAILURE;
    }

    if (!ParseNumber(argv[2], &ulValue))
    {
        ConResPuts(StdErr, IDS_ERROR_INVALID_ARGS);
        return FOCUS_FAILURE;
    }

    Entry = VolumeListHead.Flink;
    while (Entry != &VolumeListHead)
    {
        VolumeEntry = CONTAINING_RECORD(Entry, VOLENTRY, ListEntry);

        if (VolumeEntry->VolumeNumber == ulValue)
        {
            FocusVolume(VolumeEntry);
            ConResPrintf(StdOut, IDS_SELECT_VOLUME, CurrentVolume->VolumeNumber);
            return EXIT_SUCCESS;
        }

        Entry = Entry->Flink;
    }

    ConResPuts(StdErr, IDS_SELECT_VOLUME_INVALID);
    return FOCUS_FAILURE;
}
