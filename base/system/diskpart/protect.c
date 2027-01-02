/*
 * PROJECT:     LiberNT DiskPart
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Keep the disks that this system was started from and runs on
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "diskpart.h"
#include "vdiskres.h"

#define NDEBUG
#include <debug.h>

/*
 * The volume list is no proof: a volume can have no drive letter, two of them, or be missing from the list.
 * So the two devices are asked for directly, again before each change, and each of them has to say on which
 * disks it is. While the device of the running system does not answer, every change is refused.
 * The disk with the boot loader can come late or be gone. Then only a disk that was read, and has nothing on it
 * that firmware could start, is surely another one. While the loader is known, an active partition or an EFI
 * partition alone is not protected: it can belong to another installation.
 */

#define MBR_TYPE_EFI_SYSTEM 0xEF

typedef struct _PROTECTED_DEVICE
{
    BOOL Known;
    BOOL AskDisk;                   /* When not known, what is on a disk tells if it can be this one */
    WCHAR DeviceName[MAX_PATH];
    PVOLUME_DISK_EXTENTS Extents;   /* NULL for a RAM disk or an optical disc */
} PROTECTED_DEVICE, *PPROTECTED_DEVICE;

typedef enum _PROTECTION
{
    ProtectionNone,
    ProtectionPossible,
    ProtectionUnknown,
    ProtectionSet
} PROTECTION;

enum
{
    BootDevice,     /* The one with the running system */
    SystemDevice,   /* The one with the boot loader */
    ProtectedDevices
};


BOOL
IsOpticalDevice(
    _In_ PCWSTR DeviceName)
{
    return !_wcsnicmp(DeviceName, L"\\Device\\CdRom", 13) && iswdigit(DeviceName[13]);
}


static
NTSTATUS
OpenDevice(
    _In_ PCWSTR Path,
    _Out_ PHANDLE Handle)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    UNICODE_STRING Name;
    IO_STATUS_BLOCK Iosb;

    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&ObjectAttributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtOpenFile(Handle, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &ObjectAttributes, &Iosb,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_SYNCHRONOUS_IO_NONALERT);
}


/* Which device is behind this path, and on which disks is it? Known stays FALSE when one answer is missing. */
static
VOID
ResolveDevice(
    _In_ PCWSTR Path,
    _Out_ PPROTECTED_DEVICE Device)
{
    union
    {
        OBJECT_NAME_INFORMATION Name;
        BYTE Bytes[sizeof(OBJECT_NAME_INFORMATION) + MAX_PATH * sizeof(WCHAR)];
    } Object;
    HANDLE Handle;
    VOLENTRY Live;
    NTSTATUS Status;
    ULONG i, Separators = 0;

    Status = OpenDevice(Path, &Handle);
    if (!NT_SUCCESS(Status))
    {
        DPRINT1("Cannot open %S (Status %lx)\n", Path, Status);
        return;
    }
    ZeroMemory(&Object, sizeof(Object));
    Status = NtQueryObject(Handle, ObjectNameInformation, &Object, sizeof(Object), NULL);
    NtClose(Handle);
    if (!NT_SUCCESS(Status) || !Object.Name.Name.Length)
        return;

    /* \Device\Name, without the directory on it */
    for (i = 0; i < Object.Name.Name.Length / sizeof(WCHAR) && i < ARRAYSIZE(Device->DeviceName) - 1; i++)
    {
        if (Object.Name.Name.Buffer[i] == L'\\' && ++Separators == 3)
            break;
        Device->DeviceName[i] = Object.Name.Name.Buffer[i];
    }
    Device->DeviceName[i] = UNICODE_NULL;

    /* These are on no disk. A RAM disk answers the extents with a disk number of its own. */
    if (IsOpticalDevice(Device->DeviceName) || !_wcsnicmp(Device->DeviceName, L"\\Device\\Ramdisk", 15))
    {
        Device->Known = TRUE;
        return;
    }

    if (!NT_SUCCESS(OpenDevice(Device->DeviceName, &Handle)))
        return;
    ZeroMemory(&Live, sizeof(Live));
    GetVolumeExtents(Handle, &Live);
    NtClose(Handle);
    Device->Extents = Live.pExtents;
    Device->Known = (Live.pExtents && Live.pExtents->NumberOfDiskExtents);
}


static
DWORD
ReadString(
    _In_ PCWSTR KeyName,
    _In_ PCWSTR ValueName,
    _Out_writes_(MAX_PATH) PWSTR String)
{
    DWORD Error, Type = REG_NONE, Length = (MAX_PATH - 1) * sizeof(WCHAR);
    HKEY Key;

    ZeroMemory(String, MAX_PATH * sizeof(WCHAR));
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, KeyName, 0, KEY_READ, &Key) != ERROR_SUCCESS)
        return ERROR_INVALID_DATA;
    Error = RegQueryValueExW(Key, ValueName, NULL, &Type, (PBYTE)String, &Length);
    RegCloseKey(Key);
    return Error == ERROR_SUCCESS && (Type != REG_SZ || !*String) ? ERROR_INVALID_DATA : Error;
}


static
VOID
ResolveProtectedDevices(
    _Out_writes_(ProtectedDevices) PPROTECTED_DEVICE Devices)
{
    PPROTECTED_DEVICE System = &Devices[SystemDevice];
    PROTECTED_DEVICE Stored;
    WCHAR ArcName[MAX_PATH], Path[MAX_PATH + 16];
    DWORD Error;

    ZeroMemory(Devices, ProtectedDevices * sizeof(*Devices));
    ResolveDevice(L"\\SystemRoot", &Devices[BootDevice]);

    /*
     * The loader says at each start which partition it came from. The I/O manager links that name to the partition
     * after it compared the signature or the GUID of the disk, but not for a disk that comes later.
     */
    if (ReadString(L"SYSTEM\\CurrentControlSet\\Control", L"FirmwareBootDevice", ArcName) == ERROR_SUCCESS)
    {
        StringCchPrintfW(Path, ARRAYSIZE(Path), L"\\ArcName\\%s", ArcName);
        ResolveDevice(Path, System);
    }

    /* It stores the device too. Without the link that value is from an earlier start, and volume numbers change. */
    Error = ReadString(L"SYSTEM\\Setup", L"SystemPartition", Path);
    if (Error == ERROR_SUCCESS && System->Known)
    {
        ZeroMemory(&Stored, sizeof(Stored));
        ResolveDevice(Path, &Stored);
        System->Known = !_wcsicmp(Stored.DeviceName, System->DeviceName);
        if (Stored.Extents)
            RtlFreeHeap(RtlGetProcessHeap(), 0, Stored.Extents);
    }

    /* A system in a RAM disk or on a disc, started from no known partition, needs none of the disks */
    else if (Error == ERROR_FILE_NOT_FOUND && Devices[BootDevice].Known && !Devices[BootDevice].Extents)
        System->Known = TRUE;
}


/* The loader was not found. FALSE: this disk was read just now, and no firmware could start from it. */
static
BOOL
CanHoldLoader(
    _In_ ULONG DiskNumber)
{
    static const PCWSTR Files[] = {L"bootmgr", L"EFI"};
    PPARTITION_INFORMATION_EX Partition;
    PDRIVE_LAYOUT_INFORMATION_EX Layout;
    PDISKENTRY DiskEntry = NULL;
    PLIST_ENTRY Entry;
    WCHAR Path[80];
    HANDLE Handle;
    NTSTATUS Status;
    BOOL Result = FALSE;
    ULONG i, File;

    for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
    {
        DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
        if (DiskEntry->DiskNumber == DiskNumber)
            break;
    }
    if (Entry == &DiskListHead ||
        !NT_SUCCESS(OpenVerifiedDisk(DiskEntry, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Handle)))
        return TRUE;
    NtClose(Handle);

    Layout = DiskEntry->Identity.Layout;
    for (i = 0; i < Layout->PartitionCount && !Result; i++)
    {
        Partition = &Layout->PartitionEntry[i];
        if (!Partition->PartitionLength.QuadPart)
            continue;
        if (Layout->PartitionStyle == PARTITION_STYLE_MBR)
        {
            if (Partition->Mbr.BootIndicator || Partition->Mbr.PartitionType == MBR_TYPE_EFI_SYSTEM)
                return TRUE;
            if (IsContainerPartition(Partition->Mbr.PartitionType))
                continue;
        }
        else if (IsEqualGUID(&Partition->Gpt.PartitionType, &PARTITION_SYSTEM_GUID))
        {
            return TRUE;
        }

        /* Firmware also starts from other FAT partitions. Any answer but "not there" is no proof,
         * and a path that is not found means that the partition itself has no device yet. */
        for (File = 0; File < ARRAYSIZE(Files) && !Result; File++)
        {
            StringCchPrintfW(Path, ARRAYSIZE(Path), L"\\Device\\Harddisk%lu\\Partition%lu\\%s",
                             DiskNumber, Partition->PartitionNumber, Files[File]);
            Status = OpenDevice(Path, &Handle);
            if (NT_SUCCESS(Status))
                NtClose(Handle);
            Result = !Partition->PartitionNumber || Status != STATUS_OBJECT_NAME_NOT_FOUND;
        }
    }
    return Result;
}


static
VOID
FreeProtectedDevices(
    _Inout_updates_(ProtectedDevices) PPROTECTED_DEVICE Devices)
{
    ULONG i;

    for (i = 0; i < ProtectedDevices; i++)
    {
        if (Devices[i].Extents)
            RtlFreeHeap(RtlGetProcessHeap(), 0, Devices[i].Extents);
    }
}


/* Is a part of the device between Start and End on this disk? */
static
PROTECTION
CheckRange(
    _In_ PPROTECTED_DEVICE Device,
    _In_ ULONG DiskNumber,
    _In_ ULONGLONG Start,
    _In_ ULONGLONG End)
{
    PDISK_EXTENT Extent;
    ULONG i;

    for (i = 0; Device->Extents && i < Device->Extents->NumberOfDiskExtents; i++)
    {
        Extent = &Device->Extents->Extents[i];
        if (Extent->DiskNumber == DiskNumber &&
            (ULONGLONG)Extent->StartingOffset.QuadPart < End &&
            (ULONGLONG)Extent->StartingOffset.QuadPart + Extent->ExtentLength.QuadPart > Start)
            return ProtectionSet;
    }
    if (Device->Known)
        return ProtectionNone;
    if (!Device->AskDisk)
        return ProtectionUnknown;
    return CanHoldLoader(DiskNumber) ? ProtectionPossible : ProtectionNone;
}


static
PROTECTION
CheckPartition(
    _In_ PPROTECTED_DEVICE Device,
    _In_ PPARTENTRY PartEntry)
{
    ULONGLONG Start = PartEntry->StartSector.QuadPart * PartEntry->DiskEntry->BytesPerSector;

    /* The range of an extended partition has its logical partitions in it */
    return CheckRange(Device, PartEntry->DiskEntry->DiskNumber, Start,
                      Start + PartEntry->SectorCount.QuadPart * PartEntry->DiskEntry->BytesPerSector);
}


static
PROTECTION
CheckVolume(
    _In_ PPROTECTED_DEVICE Device,
    _In_ PVOLENTRY VolumeEntry)
{
    PROTECTION Result = ProtectionNone, Next;
    PDISK_EXTENT Extent;
    ULONG i;

    if (*Device->DeviceName && !_wcsicmp(Device->DeviceName, VolumeEntry->DeviceName))
        return ProtectionSet;
    if (!Device->Known && !Device->AskDisk)
        return ProtectionUnknown;
    if (!VolumeEntry->pExtents || !VolumeEntry->pExtents->NumberOfDiskExtents)
        return IsOpticalDevice(VolumeEntry->DeviceName) ? ProtectionNone : ProtectionUnknown;

    for (i = 0; i < VolumeEntry->pExtents->NumberOfDiskExtents; i++)
    {
        Extent = &VolumeEntry->pExtents->Extents[i];
        Next = CheckRange(Device, Extent->DiskNumber, Extent->StartingOffset.QuadPart,
                          Extent->StartingOffset.QuadPart + Extent->ExtentLength.QuadPart);
        Result = max(Result, Next);
    }
    return Result;
}


/*
 * Ask this before a change that destroys or hides what is on a disk, a partition or a volume. TRUE: the change
 * was refused, the reason was said and nothing is selected now.
 */
BOOL
IsChangeRefused(
    _In_opt_ PDISKENTRY DiskEntry,
    _In_opt_ PPARTENTRY PartEntry,
    _In_opt_ PVOLENTRY VolumeEntry,
    _In_ UINT MessageId)
{
    PROTECTED_DEVICE Devices[ProtectedDevices];
    PROTECTION Result = ProtectionNone;
    ULONG i;

    ResolveProtectedDevices(Devices);
    Devices[SystemDevice].AskDisk = TRUE;
    for (i = 0; i < ProtectedDevices; i++)
    {
        if (DiskEntry)
            Result = max(Result, CheckRange(&Devices[i], DiskEntry->DiskNumber, 0, MAXULONGLONG));
        if (PartEntry)
            Result = max(Result, CheckPartition(&Devices[i], PartEntry));
        if (VolumeEntry)
            Result = max(Result, CheckVolume(&Devices[i], VolumeEntry));
    }
    FreeProtectedDevices(Devices);

    if (Result == ProtectionNone)
        return FALSE;
    RefuseChange(Result == ProtectionSet ? MessageId :
                 Result == ProtectionUnknown ? IDS_PROTECTION_UNKNOWN : IDS_LOADER_UNKNOWN);
    return TRUE;
}


/* For LIST, DETAIL and SELECT DISK SYSTEM, after both lists were read. No change relies on these flags. */
VOID
MarkProtectedEntries(VOID)
{
    PROTECTED_DEVICE Devices[ProtectedDevices];
    PLIST_ENTRY Entry, PartHead, PartListEntry;
    PDISKENTRY DiskEntry;
    PPARTENTRY PartEntry;
    PVOLENTRY VolumeEntry;
    ULONG i;

    ResolveProtectedDevices(Devices);

    for (Entry = VolumeListHead.Flink; Entry != &VolumeListHead; Entry = Entry->Flink)
    {
        VolumeEntry = CONTAINING_RECORD(Entry, VOLENTRY, ListEntry);
        VolumeEntry->IsBoot = (CheckVolume(&Devices[BootDevice], VolumeEntry) == ProtectionSet);
        VolumeEntry->IsSystem = (CheckVolume(&Devices[SystemDevice], VolumeEntry) == ProtectionSet);
    }

    for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
    {
        DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
        DiskEntry->IsBoot = (CheckRange(&Devices[BootDevice], DiskEntry->DiskNumber, 0, MAXULONGLONG) == ProtectionSet);

        for (i = 0; i < 2; i++)
        {
            PartHead = i ? &DiskEntry->LogicalPartListHead : &DiskEntry->PrimaryPartListHead;
            for (PartListEntry = PartHead->Flink; PartListEntry != PartHead; PartListEntry = PartListEntry->Flink)
            {
                PartEntry = CONTAINING_RECORD(PartListEntry, PARTENTRY, ListEntry);
                if (!PartEntry->IsPartitioned || PartEntry == DiskEntry->ExtendedPartition)
                    continue;
                PartEntry->IsBoot = (CheckPartition(&Devices[BootDevice], PartEntry) == ProtectionSet);
                PartEntry->IsSystem = (CheckPartition(&Devices[SystemDevice], PartEntry) == ProtectionSet);
            }
        }
    }
    FreeProtectedDevices(Devices);
}
