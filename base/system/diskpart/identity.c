/*
 * PROJECT:     LiberNT DiskPart
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Make sure that a disk or a volume is still the selected one before it is changed
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "diskpart.h"
#include "vdiskres.h"

#define NDEBUG
#include <debug.h>

/*
 * Disk numbers, partition numbers, drive letters and \Device\HarddiskVolumeN names can all pass from one
 * disk to another. Each disk keeps what it was when it was listed: the name of its device object (the
 * class driver never uses a DR number twice), its descriptor with the serial number, its size and its
 * partition table with the signature or the GUID. OpenVerifiedDisk compares all of it on the handle that
 * is then used for the change. Anything different, or unreadable, refuses the change.
 */

static
NTSTATUS
DiskControl(
    _In_ HANDLE Handle,
    _In_ ULONG Code,
    _In_ PVOID Input,
    _In_ ULONG InputSize,
    _Out_ PVOID Output,
    _In_ ULONG OutputSize,
    _Out_opt_ PULONG Returned)
{
    IO_STATUS_BLOCK Iosb = {{0}};
    NTSTATUS Status;

    Status = NtDeviceIoControlFile(Handle, NULL, NULL, NULL, &Iosb, Code, Input, InputSize, Output, OutputSize);
    if (Returned)
        *Returned = NT_SUCCESS(Status) ? (ULONG)Iosb.Information : 0;
    return Status;
}


/* Read the partition table of an open disk. The caller frees it. */
NTSTATUS
ReadDriveLayout(
    _In_ HANDLE DiskHandle,
    _Out_ PDRIVE_LAYOUT_INFORMATION_EX *Layout)
{
    PDRIVE_LAYOUT_INFORMATION_EX Buffer;
    ULONG Count, Size;
    NTSTATUS Status = STATUS_BUFFER_TOO_SMALL;

    *Layout = NULL;
    for (Count = 4; Count <= 4096 && Status == STATUS_BUFFER_TOO_SMALL; Count *= 2)
    {
        Size = FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry) + Count * sizeof(PARTITION_INFORMATION_EX);
        Buffer = RtlAllocateHeap(RtlGetProcessHeap(), HEAP_ZERO_MEMORY, Size);
        if (!Buffer)
            return STATUS_NO_MEMORY;

        Status = DiskControl(DiskHandle, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, NULL, 0, Buffer, Size, NULL);
        if (NT_SUCCESS(Status) && Buffer->PartitionCount <= Count)
        {
            *Layout = Buffer;
            return STATUS_SUCCESS;
        }
        if (NT_SUCCESS(Status))
            Status = STATUS_INVALID_PARAMETER;
        RtlFreeHeap(RtlGetProcessHeap(), 0, Buffer);
    }
    return Status;
}


static
ULONG
CountUsedEntries(
    _In_ PDRIVE_LAYOUT_INFORMATION_EX Layout)
{
    ULONG i, Used = 0;

    for (i = 0; i < Layout->PartitionCount; i++)
    {
        if (Layout->PartitionEntry[i].PartitionLength.QuadPart)
            Used++;
    }
    return Used;
}


static
PPARTITION_INFORMATION_EX
FindLayoutEntry(
    _In_ PDRIVE_LAYOUT_INFORMATION_EX Layout,
    _In_ LONGLONG Offset,
    _In_ LONGLONG Length)
{
    ULONG i;

    for (i = 0; Length && i < Layout->PartitionCount; i++)
    {
        if (Layout->PartitionEntry[i].StartingOffset.QuadPart == Offset &&
            Layout->PartitionEntry[i].PartitionLength.QuadPart == Length)
            return &Layout->PartitionEntry[i];
    }
    return NULL;
}


/* The empty entries and the rewrite flags depend on who read the table, so they don't count */
static
BOOL
IsSameLayout(
    _In_opt_ PDRIVE_LAYOUT_INFORMATION_EX First,
    _In_opt_ PDRIVE_LAYOUT_INFORMATION_EX Second)
{
    PPARTITION_INFORMATION_EX One, Two;
    ULONG i;

    if (!First || !Second)
        return First == Second;
    if (First->PartitionStyle != Second->PartitionStyle || CountUsedEntries(First) != CountUsedEntries(Second))
        return FALSE;
    if (First->PartitionStyle == PARTITION_STYLE_MBR && First->Mbr.Signature != Second->Mbr.Signature)
        return FALSE;
    if (First->PartitionStyle == PARTITION_STYLE_GPT && !IsEqualGUID(&First->Gpt.DiskId, &Second->Gpt.DiskId))
        return FALSE;

    for (i = 0; i < First->PartitionCount; i++)
    {
        One = &First->PartitionEntry[i];
        if (!One->PartitionLength.QuadPart)
            continue;
        Two = FindLayoutEntry(Second, One->StartingOffset.QuadPart, One->PartitionLength.QuadPart);
        if (!Two || One->PartitionNumber != Two->PartitionNumber)
            return FALSE;
        if (First->PartitionStyle == PARTITION_STYLE_MBR &&
            (One->Mbr.PartitionType != Two->Mbr.PartitionType || One->Mbr.BootIndicator != Two->Mbr.BootIndicator))
            return FALSE;
        if (First->PartitionStyle == PARTITION_STYLE_GPT &&
            (!IsEqualGUID(&One->Gpt.PartitionType, &Two->Gpt.PartitionType) ||
             !IsEqualGUID(&One->Gpt.PartitionId, &Two->Gpt.PartitionId) ||
             One->Gpt.Attributes != Two->Gpt.Attributes ||
             memcmp(One->Gpt.Name, Two->Gpt.Name, sizeof(One->Gpt.Name))))
            return FALSE;
    }
    return TRUE;
}


VOID
FreeDiskIdentity(
    _Inout_ PDISK_IDENTITY Identity)
{
    if (Identity->Layout)
        RtlFreeHeap(RtlGetProcessHeap(), 0, Identity->Layout);
    ZeroMemory(Identity, sizeof(*Identity));
}


static
BOOL
ReadDiskIdentity(
    _In_ HANDLE DiskHandle,
    _Out_ PDISK_IDENTITY Identity)
{
    union
    {
        OBJECT_NAME_INFORMATION Name;
        BYTE Bytes[sizeof(OBJECT_NAME_INFORMATION) + sizeof(Identity->DeviceName)];
    } Object;
    STORAGE_PROPERTY_QUERY Query;
    GET_LENGTH_INFORMATION Length;
    DISK_GEOMETRY Geometry;

    ZeroMemory(Identity, sizeof(*Identity));
    ZeroMemory(&Object, sizeof(Object));
    if (!NT_SUCCESS(NtQueryObject(DiskHandle, ObjectNameInformation, &Object, sizeof(Object), NULL)) ||
        !Object.Name.Name.Length || Object.Name.Name.Length >= sizeof(Identity->DeviceName))
        return FALSE;
    CopyMemory(Identity->DeviceName, Object.Name.Name.Buffer, Object.Name.Name.Length);

    if (!NT_SUCCESS(DiskControl(DiskHandle, IOCTL_DISK_GET_DRIVE_GEOMETRY, NULL, 0, &Geometry, sizeof(Geometry), NULL)) ||
        !NT_SUCCESS(DiskControl(DiskHandle, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &Length, sizeof(Length), NULL)))
        return FALSE;
    Identity->BytesPerSector = Geometry.BytesPerSector;
    Identity->Length = Length.Length.QuadPart;

    /* Not every driver has a descriptor or a serial number. What was missing has to stay missing. */
    ZeroMemory(&Query, sizeof(Query));
    Query.PropertyId = StorageDeviceProperty;
    Query.QueryType = PropertyStandardQuery;
    DiskControl(DiskHandle, IOCTL_STORAGE_QUERY_PROPERTY, &Query, sizeof(Query),
                Identity->Descriptor, sizeof(Identity->Descriptor), &Identity->DescriptorSize);

    /* A damaged table can be unreadable, and that disk can still be cleaned */
    ReadDriveLayout(DiskHandle, &Identity->Layout);
    return TRUE;
}


static
BOOL
IsSameDevice(
    _In_ PDISK_IDENTITY First,
    _In_ PDISK_IDENTITY Second)
{
    return !_wcsicmp(First->DeviceName, Second->DeviceName) &&
           First->Length == Second->Length &&
           First->BytesPerSector == Second->BytesPerSector &&
           First->DescriptorSize == Second->DescriptorSize &&
           !memcmp(First->Descriptor, Second->Descriptor, First->DescriptorSize);
}


/* Remember what this disk is, when its table was just read on the same handle */
NTSTATUS
IdentifyDisk(
    _In_ HANDLE DiskHandle,
    _Inout_ PDISKENTRY DiskEntry)
{
    FreeDiskIdentity(&DiskEntry->Identity);
    DiskEntry->Identified = ReadDiskIdentity(DiskHandle, &DiskEntry->Identity);

    /* The table changed between the two reads */
    if (DiskEntry->Identified && DiskEntry->Identity.Layout &&
        !IsSameLayout(DiskEntry->Identity.Layout, DiskEntry->LayoutBuffer))
        DiskEntry->Identified = FALSE;
    return DiskEntry->Identified ? STATUS_SUCCESS : STATUS_TARGET_CHANGED;
}


/* The only way to open a disk to change it: the handle is for the disk that was listed, or there is none */
NTSTATUS
OpenVerifiedDisk(
    _In_ PDISKENTRY DiskEntry,
    _In_ ACCESS_MASK Access,
    _In_ ULONG ShareAccess,
    _Out_ PHANDLE DiskHandle)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Name;
    IO_STATUS_BLOCK Iosb;
    DISK_IDENTITY Identity;
    WCHAR Path[64];
    NTSTATUS Status;
    BOOL Same;

    *DiskHandle = NULL;
    if (!DiskEntry->Identified)
        return STATUS_TARGET_CHANGED;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"\\Device\\Harddisk%lu\\Partition0", DiskEntry->DiskNumber);
    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenFile(DiskHandle, Access | SYNCHRONIZE, &ObjectAttributes, &Iosb, ShareAccess,
                        FILE_SYNCHRONOUS_IO_NONALERT);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Cannot open %wZ (Status %lx)\n", &Name, Status);
        *DiskHandle = NULL;
        return STATUS_TARGET_CHANGED;
    }

    Same = ReadDiskIdentity(*DiskHandle, &Identity) &&
           IsSameDevice(&Identity, &DiskEntry->Identity) &&
           IsSameLayout(Identity.Layout, DiskEntry->Identity.Layout);
    FreeDiskIdentity(&Identity);
    if (Same)
        return STATUS_SUCCESS;

    DPRINT1("%wZ is not the disk that was listed\n", &Name);
    NtClose(*DiskHandle);
    *DiskHandle = NULL;
    return STATUS_TARGET_CHANGED;
}


/* After a new table was written, on the same handle: the table has to be the wanted one, and the system chose the numbers */
NTSTATUS
ConfirmDiskLayout(
    _In_ HANDLE DiskHandle,
    _Inout_ PDISKENTRY DiskEntry)
{
    PLIST_ENTRY Heads[2] = {&DiskEntry->PrimaryPartListHead, &DiskEntry->LogicalPartListHead};
    PPARTITION_INFORMATION_EX Found;
    DISK_IDENTITY Identity;
    PPARTENTRY PartEntry;
    PLIST_ENTRY Entry;
    BOOL Gpt = (DiskEntry->PartitionStyle == PARTITION_STYLE_GPT);
    ULONG i, Used = 0;

    if (!ReadDiskIdentity(DiskHandle, &Identity) || !Identity.Layout ||
        !IsSameDevice(&Identity, &DiskEntry->Identity) ||
        Identity.Layout->PartitionStyle != DiskEntry->PartitionStyle ||
        (Gpt ? !IsEqualGUID(&Identity.Layout->Gpt.DiskId, &DiskEntry->LayoutBuffer->Gpt.DiskId)
             : Identity.Layout->Mbr.Signature != DiskEntry->LayoutBuffer->Mbr.Signature))
        goto Fail;

    for (i = 0; i < ARRAYSIZE(Heads); i++)
    {
        for (Entry = Heads[i]->Flink; Entry != Heads[i]; Entry = Entry->Flink)
        {
            PartEntry = CONTAINING_RECORD(Entry, PARTENTRY, ListEntry);
            if (!PartEntry->IsPartitioned)
                continue;
            Used++;
            Found = FindLayoutEntry(Identity.Layout,
                                    PartEntry->StartSector.QuadPart * DiskEntry->BytesPerSector,
                                    PartEntry->SectorCount.QuadPart * DiskEntry->BytesPerSector);

            /* A GPT partition without a number has no device, and its entry can be in the wrong slot */
            if (!Found ||
                (!Gpt && (Found->Mbr.PartitionType != PartEntry->Mbr.PartitionType ||
                          !Found->Mbr.BootIndicator != !PartEntry->Mbr.BootIndicator)) ||
                (Gpt && (!Found->PartitionNumber ||
                         !IsEqualGUID(&Found->Gpt.PartitionId, &PartEntry->Gpt.PartitionId))))
                goto Fail;
            PartEntry->PartitionNumber = Found->PartitionNumber;
        }
    }

    /* An MBR table also has the links between the logical partitions */
    if (Gpt && Used != CountUsedEntries(Identity.Layout))
        goto Fail;

    FreeDiskIdentity(&DiskEntry->Identity);
    DiskEntry->Identity = Identity;
    DiskEntry->Identified = TRUE;
    return STATUS_SUCCESS;

Fail:
    FreeDiskIdentity(&Identity);
    DiskEntry->Identified = FALSE;
    return STATUS_UNSUCCESSFUL;
}


/* Is this link (a drive letter, or a volume name without \\?\ and the last \) for the volume's device? */
static
BOOL
IsLinkToVolume(
    _In_ PCWSTR Link,
    _In_ PVOLENTRY VolumeEntry)
{
    WCHAR Target[MAX_PATH];

    return *VolumeEntry->DeviceName &&
           QueryDosDeviceW(Link, Target, ARRAYSIZE(Target)) &&
           !_wcsicmp(Target, VolumeEntry->DeviceName);
}


/*
 * Is the volume still the one that was listed, on the same disks at the same place? The functions that
 * format, resize or mount take a name and not a handle, so ask this just before each of them.
 */
NTSTATUS
VerifyVolume(
    _In_ PVOLENTRY VolumeEntry)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Name;
    IO_STATUS_BLOCK Iosb;
    PLIST_ENTRY Entry;
    PDISKENTRY DiskEntry;
    HANDLE VolumeHandle, DiskHandle;
    VOLENTRY Live;
    WCHAR Link[MAX_PATH];
    size_t Length;
    ULONG i;
    NTSTATUS Status = STATUS_TARGET_CHANGED;

    Length = wcslen(VolumeEntry->VolumeName);
    if (Length < 6 || wcsncmp(VolumeEntry->VolumeName, L"\\\\?\\", 4) || VolumeEntry->VolumeName[Length - 1] != L'\\')
        return STATUS_TARGET_CHANGED;
    StringCchCopyNW(Link, ARRAYSIZE(Link), VolumeEntry->VolumeName + 4, Length - 5);
    if (!IsLinkToVolume(Link, VolumeEntry))
        return STATUS_TARGET_CHANGED;

    RtlInitUnicodeString(&Name, VolumeEntry->DeviceName);
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(NtOpenFile(&VolumeHandle, SYNCHRONIZE | FILE_READ_ATTRIBUTES, &ObjectAttributes, &Iosb,
                               FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SYNCHRONOUS_IO_NONALERT)))
        return STATUS_TARGET_CHANGED;

    /* An optical disc has no extents, before and now */
    ZeroMemory(&Live, sizeof(Live));
    GetVolumeExtents(VolumeHandle, &Live);
    if (!VolumeEntry->pExtents || !Live.pExtents)
    {
        if (VolumeEntry->pExtents == Live.pExtents)
            Status = STATUS_SUCCESS;
    }
    else if (Live.pExtents->NumberOfDiskExtents == VolumeEntry->pExtents->NumberOfDiskExtents)
    {
        for (i = 0; i < Live.pExtents->NumberOfDiskExtents; i++)
        {
            if (Live.pExtents->Extents[i].DiskNumber != VolumeEntry->pExtents->Extents[i].DiskNumber ||
                Live.pExtents->Extents[i].StartingOffset.QuadPart != VolumeEntry->pExtents->Extents[i].StartingOffset.QuadPart ||
                Live.pExtents->Extents[i].ExtentLength.QuadPart != VolumeEntry->pExtents->Extents[i].ExtentLength.QuadPart)
                break;
        }
        if (i == Live.pExtents->NumberOfDiskExtents)
            Status = STATUS_SUCCESS;
    }
    if (Live.pExtents)
        RtlFreeHeap(RtlGetProcessHeap(), 0, Live.pExtents);

    /* The disks come last: if they are still there, then the volume that was opened above is on them */
    for (i = 0; VolumeEntry->pExtents && i < VolumeEntry->pExtents->NumberOfDiskExtents && NT_SUCCESS(Status); i++)
    {
        for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
        {
            DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
            if (DiskEntry->DiskNumber == VolumeEntry->pExtents->Extents[i].DiskNumber)
                break;
        }
        if (Entry == &DiskListHead ||
            !NT_SUCCESS(OpenVerifiedDisk(DiskEntry, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &DiskHandle)))
        {
            Status = STATUS_TARGET_CHANGED;
            break;
        }
        NtClose(DiskHandle);
    }

    NtClose(VolumeHandle);
    return Status;
}


/* The same, for the letter that is about to be taken away from it */
NTSTATUS
VerifyDriveLetter(
    _In_ PVOLENTRY VolumeEntry,
    _In_ WCHAR DriveLetter)
{
    WCHAR Link[3] = {DriveLetter, L':', UNICODE_NULL};
    NTSTATUS Status = VerifyVolume(VolumeEntry);

    if (NT_SUCCESS(Status) && !IsLinkToVolume(Link, VolumeEntry))
        Status = STATUS_TARGET_CHANGED;
    return Status;
}


/* A change was refused before it began. What was selected before must not get the next command of the script. */
EXIT_CODE
RefuseChange(
    _In_ UINT MessageId)
{
    FocusDisk(NULL);
    ConResPuts(StdErr, MessageId);
    return FOCUS_FAILURE;
}


/*
 * A change failed. The lists can hold a table that is not on the disk, and a later command must not write it,
 * so read everything again and select nothing. The entries are freed here: return at once after this.
 */
static
EXIT_CODE
FailAndReload(
    _In_ UINT MessageId,
    _In_ UINT StateId)
{
    FocusDisk(NULL);
    DestroyVolumeList();
    DestroyPartitionList();
    CreatePartitionList();
    CreateVolumeList();

    if (MessageId)
        ConResPuts(StdErr, MessageId);
    ConResPuts(StdErr, StateId);
    return FOCUS_FAILURE;
}


/* For a partition table */
EXIT_CODE
FailChange(
    _In_ NTSTATUS Status,
    _In_ UINT MessageId)
{
    return FailAndReload(MessageId, Status == STATUS_TARGET_CHANGED ? IDS_TARGET_CHANGED : IDS_CHANGE_PARTIAL);
}


/* For a file system, a volume's size or a drive letter */
EXIT_CODE
FailVolumeChange(
    _In_ NTSTATUS Status,
    _In_ UINT MessageId)
{
    return FailAndReload(MessageId, Status == STATUS_TARGET_CHANGED ? IDS_TARGET_CHANGED : IDS_VOLUME_PARTIAL);
}
