/*
 * PROJECT:     LiberNT DiskPart
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keep the selected disk, partition and volume consistent
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "diskpart.h"
#include "vdiskres.h"

/*
 * The selection is one of these:
 * - nothing;
 * - a disk, or a disk and one of its partitions. The volume is the one on that partition, or none;
 * - a volume alone, when it is not exactly one known partition (an optical disc, a spanned volume).
 */

static
BOOL
IsInList(
    _In_ PLIST_ENTRY ListHead,
    _In_ PLIST_ENTRY Wanted)
{
    PLIST_ENTRY Entry;

    for (Entry = ListHead->Flink; Entry != ListHead; Entry = Entry->Flink)
    {
        if (Entry == Wanted)
            return TRUE;
    }
    return FALSE;
}


/* The volume that is this partition and nothing else */
static
PVOLENTRY
GetOnlyVolume(
    _In_ PPARTENTRY PartEntry)
{
    PVOLENTRY VolumeEntry = GetVolumeFromPartition(PartEntry);

    return (VolumeEntry && VolumeEntry->pExtents && VolumeEntry->pExtents->NumberOfDiskExtents == 1) ? VolumeEntry : NULL;
}


/* Select a disk and drop the partition and the volume; NULL selects nothing */
VOID
FocusDisk(
    _In_opt_ PDISKENTRY DiskEntry)
{
    CurrentDisk = DiskEntry;
    CurrentPartition = NULL;
    CurrentVolume = NULL;
}


/* Select a partition with its disk and its volume; NULL drops the partition and the volume and keeps the disk */
VOID
FocusPartition(
    _In_opt_ PPARTENTRY PartEntry)
{
    if (PartEntry)
        CurrentDisk = PartEntry->DiskEntry;
    CurrentPartition = PartEntry;
    CurrentVolume = PartEntry ? GetOnlyVolume(PartEntry) : NULL;
}


/* Select a volume with its partition and its disk; NULL selects nothing */
VOID
FocusVolume(
    _In_opt_ PVOLENTRY VolumeEntry)
{
    PPARTENTRY PartEntry = VolumeEntry ? GetPartitionForVolume(VolumeEntry) : NULL;

    FocusDisk(NULL);
    if (PartEntry && GetOnlyVolume(PartEntry) == VolumeEntry)
        FocusPartition(PartEntry);
    else
        CurrentVolume = VolumeEntry;
}


/* Select the volume with this name in new lists. The numbers can change, so they don't identify a volume. */
VOID
FocusVolumeName(
    _In_ PCWSTR VolumeName)
{
    PLIST_ENTRY Entry;
    PVOLENTRY VolumeEntry;

    for (Entry = VolumeListHead.Flink; *VolumeName && Entry != &VolumeListHead; Entry = Entry->Flink)
    {
        VolumeEntry = CONTAINING_RECORD(Entry, VOLENTRY, ListEntry);
        if (!_wcsicmp(VolumeEntry->VolumeName, VolumeName))
        {
            FocusVolume(VolumeEntry);
            return;
        }
    }
    FocusDisk(NULL);
}


static
BOOL
IsFocusConsistent(VOID)
{
    if (CurrentDisk && !IsInList(&DiskListHead, &CurrentDisk->ListEntry))
        return FALSE;
    if (CurrentVolume && !IsInList(&VolumeListHead, &CurrentVolume->ListEntry))
        return FALSE;
    if (!CurrentPartition)
        return !CurrentDisk || !CurrentVolume;
    if (!CurrentDisk ||
        (!IsInList(&CurrentDisk->PrimaryPartListHead, &CurrentPartition->ListEntry) &&
         !IsInList(&CurrentDisk->LogicalPartListHead, &CurrentPartition->ListEntry)) ||
        CurrentPartition->DiskEntry != CurrentDisk)
        return FALSE;
    return !CurrentVolume || GetOnlyVolume(CurrentPartition) == CurrentVolume;
}


/* Every command that changes a disk asks this first. It refuses, and selects nothing, when the target is not certain. */
BOOL
IsFocusCertain(VOID)
{
    if (IsFocusConsistent())
        return TRUE;

    FocusDisk(NULL);
    ConResPuts(StdErr, IDS_FOCUS_UNCERTAIN);
    return FALSE;
}
