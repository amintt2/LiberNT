/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that no diskpart command can change a disk, partition or volume that is not the selected one
 * COPYRIGHT:   Copyright 2027 LiberNT
 *
 * The commands, the lists and the code that resizes a volume are the real ones. The disks and the volumes below them
 * are not.
 */

#define WIN32_NO_STATUS
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <windef.h>
#include <winbase.h>
#include <initguid.h>
#include "base/system/diskpart/diskpart.h"
#include "base/system/diskpart/vdiskres.h"
#include <fslib/volresize.h>
#include <hostcheck.h>

#define MB (1024 * 1024LL)
#define DISKS 4
#define PARTS 8
#define VOLUMES 16
#define HANDLES 16
#define FIRST_HANDLE 0x100
#define OTHER_HANDLE 0x300
#define NONE (-1)

static PEB Peb;
static TEB Teb = { .NtTib.Self = &Teb.NtTib, .ProcessEnvironmentBlock = &Peb };
VOID HostUseProcessorBlock(PVOID Block);

/* THE MACHINE ****************************************************************/

typedef struct _FAKE_DISK
{
    PARTITION_STYLE Style;
    ULONG Device;       /* The number in the name of its device object, which is never used twice */
    CHAR Serial;
    ULONG Signature;
    GUID DiskId;
    PARTITION_INFORMATION_EX Parts[PARTS];
    ULONG Writes, Wipes, Dismounts;
} FAKE_DISK;

typedef struct _FAKE_VOLUME
{
    BOOL Present;
    ULONG Id;
    ULONG Device;       /* The number in \Device\HarddiskVolume, which another volume can get later */
    ULONG Instance;
    ULONG Extents;
    DISK_EXTENT Extent[2];
    WCHAR Letter;
    ULONG Formats, Resizes, Letters;
} FAKE_VOLUME;

typedef enum { FREE_HANDLE, DISK_HANDLE, PARTITION_HANDLE, VOLUME_HANDLE, ROOT_HANDLE } HANDLE_KIND;

typedef struct _FAKE_HANDLE
{
    HANDLE_KIND Kind;
    ULONG Number, Partition;
    ULONG Instance;     /* The device that was opened, and not its number */
} FAKE_HANDLE;

static FAKE_DISK Disks[DISKS];
static FAKE_VOLUME Volumes[VOLUMES];
static FAKE_HANDLE Handles[HANDLES];
static ULONG DiskCount, NextVolumeId, NextInstance, WritesLeft;
static int SystemVolume, OtherSystemVolume;
static int BootVolume;          /* NONE: the system runs from a RAM disk */
static BOOL RootFails, RegistryFails;
static BOOL LateLoader;         /* The firmware's disk came after the I/O manager linked the names of the loader */
static BOOL OldRegistry;        /* No SystemPartition value */
static PCWSTR BootFile;         /* Each partition has this file */
static NTSTATUS NoFile;         /* The answer for a file that is not there */
static ULONG NoPartitionLink;   /* Bit N: the partitions of disk N are in its table, but have no device name yet */
static ULONG ListStops;         /* The volume list ends with an error after this many volumes */
static BOOL NoDosDevice;
static ULONG NoExtents;         /* Bit N: volume N does not say where it is */
static ULONG NoLayout;          /* Bit N: every read of the partition table of disk N fails */
static ULONG HiddenLayout;      /* Bit N: disk N shows an empty table, but its first sector has one */
static BOOL RepairedByWrite;    /* The first write clears both of these */
static ULONG NoDescriptor;      /* Bit N: disk N does not say what it is */
static NTSTATUS DescriptorError;
static void (*AfterShrink)(void);   /* Happens once, when the file system is smaller and the partition is not */
static BOOL WriteFails, WriteStops, FormatFails, NoNewVolumes, NoNewDevices;
static DWORD LastError;
static LONGLONG LastDismount;   /* Where the partition starts, in MB */
static UINT Messages[64];
static ULONG MessageCount;

/* What another program or person does to the machine, just before one of the requests of a command */
typedef BOOL (*EVENT_ROUTINE)(void);
static EVENT_ROUTINE Event;
static ULONG EventStep;
static BOOL EventOnlyAtOpen;

/* TRUE: this request fails */
static BOOL Step(BOOL IsOpen)
{
    if (!EventStep || (EventOnlyAtOpen && !IsOpen) || --EventStep)
        return FALSE;
    return Event();
}

static BOOL IsVolumePartition(const FAKE_DISK *Disk, const PARTITION_INFORMATION_EX *Part)
{
    if (!Part->PartitionLength.QuadPart)
        return FALSE;
    if (Disk->Style == PARTITION_STYLE_MBR)
        return Part->Mbr.PartitionType && Part->Mbr.PartitionType != 0x42 && !IsContainerPartition(Part->Mbr.PartitionType);
    return !IsEqualGUID(&Part->Gpt.PartitionType, &PARTITION_MSFT_RESERVED_GUID);
}

static ULONG FreeVolumeDevice(void)
{
    ULONG Device = 0, Index;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Device == Device)
        {
            Device++;
            Index = (ULONG)-1;
        }
    }
    return Device;
}

/* What the mount manager does when a disk layout changes. A new volume gets the first free place in the list. */
static void UpdateVolumes(ULONG Number)
{
    FAKE_DISK *Disk = &Disks[Number];
    ULONG Part, Index;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (!Volumes[Index].Present || Volumes[Index].Extents != 1 || Volumes[Index].Extent[0].DiskNumber != Number)
            continue;
        for (Part = 0; Part < PARTS; Part++)
        {
            if (IsVolumePartition(Disk, &Disk->Parts[Part]) &&
                Disk->Parts[Part].StartingOffset.QuadPart == Volumes[Index].Extent[0].StartingOffset.QuadPart &&
                Disk->Parts[Part].PartitionLength.QuadPart == Volumes[Index].Extent[0].ExtentLength.QuadPart)
                break;
        }
        if (Part == PARTS)
            Volumes[Index].Present = FALSE;
    }
    for (Part = 0; Part < PARTS && !NoNewVolumes; Part++)
    {
        int Free = NONE;

        if (!IsVolumePartition(Disk, &Disk->Parts[Part]))
            continue;
        for (Index = 0; Index < VOLUMES; Index++)
        {
            if (!Volumes[Index].Present)
                Free = Free == NONE ? (int)Index : Free;
            else if (Volumes[Index].Extents == 1 && Volumes[Index].Extent[0].DiskNumber == Number &&
                     Volumes[Index].Extent[0].StartingOffset.QuadPart == Disk->Parts[Part].StartingOffset.QuadPart)
                break;
        }
        if (Index < VOLUMES)
            continue;
        HOST_CHECK(Free != NONE);
        memset(&Volumes[Free], 0, sizeof(Volumes[Free]));
        Volumes[Free].Id = NextVolumeId++;
        Volumes[Free].Device = FreeVolumeDevice();
        Volumes[Free].Present = TRUE;
        Volumes[Free].Instance = NextInstance++;
        Volumes[Free].Extents = 1;
        Volumes[Free].Extent[0].DiskNumber = Number;
        Volumes[Free].Extent[0].StartingOffset = Disk->Parts[Part].StartingOffset;
        Volumes[Free].Extent[0].ExtentLength = Disk->Parts[Part].PartitionLength;
    }
}

static void AddPart(ULONG Disk, ULONG Index, LONGLONG Start, LONGLONG Length, UCHAR Type)
{
    PARTITION_INFORMATION_EX *Part = &Disks[Disk].Parts[Index];

    Part->PartitionStyle = Disks[Disk].Style;
    Part->StartingOffset.QuadPart = Start * MB;
    Part->PartitionLength.QuadPart = Length * MB;
    Part->PartitionNumber = Index + 1;
    if (Disks[Disk].Style == PARTITION_STYLE_MBR)
        Part->Mbr.PartitionType = Type;
    else
    {
        Part->Gpt.PartitionType = PARTITION_BASIC_DATA_GUID;
        Part->Gpt.PartitionId.Data1 = 0xA000 + Disk * 16 + Index;
        StringCchPrintfW(Part->Gpt.Name, ARRAYSIZE(Part->Gpt.Name), L"Name %lu", Index);
    }
}

static int VolumeAt(ULONG Disk, LONGLONG Start)
{
    int Index;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Extents == 1 && Volumes[Index].Extent[0].DiskNumber == Disk &&
            Volumes[Index].Extent[0].StartingOffset.QuadPart == Start * MB)
            return Index;
    }
    return NONE;
}

PVOID NTAPI RtlAllocateHeap(PVOID Heap, ULONG Flags, SIZE_T Size) { return calloc(1, Size); }
PVOID NTAPI RtlReAllocateHeap(PVOID Heap, ULONG Flags, PVOID Block, SIZE_T Size)
{
    PVOID New = calloc(1, Size);

    /* The old size is not known here; a layout buffer only grows */
    memcpy(New, Block, min(Size, malloc_usable_size(Block)));
    free(Block);
    return New;
}
/* A freed entry reads as garbage, so that a command which still uses it is found */
LOGICAL NTAPI RtlFreeHeap(PVOID Heap, ULONG Flags, PVOID Block)
{
    if (Block)
        memset(Block, 0xDD, malloc_usable_size(Block));
    free(Block);
    return TRUE;
}

DWORD WINAPI GetLastError(VOID) { return LastError; }
VOID WINAPI Sleep(DWORD Milliseconds) { }
BOOL WINAPI GetFirmwareType(PFIRMWARE_TYPE Type) { *Type = FirmwareTypeBios; return TRUE; }
BOOLEAN NTAPI SystemFunction036(PVOID Buffer, ULONG Length) { memset(Buffer, 0x5A, Length); return TRUE; }
NTSTATUS NTAPI NtQuerySystemTime(PLARGE_INTEGER Time) { Time->QuadPart = 1; return STATUS_SUCCESS; }
VOID NTAPI RtlTimeToTimeFields(PLARGE_INTEGER Time, PTIME_FIELDS Fields) { memset(Fields, 1, sizeof(*Fields)); }
HMODULE WINAPI GetModuleHandleW(PCWSTR Name) { return NULL; }
INT WINAPI LoadStringW(HINSTANCE Instance, UINT Id, PWSTR Buffer, INT Count) { Buffer[0] = 0; return 0; }
INT WINAPI MultiByteToWideChar(UINT Page, DWORD Flags, PCCH Text, INT Length, PWSTR Out, INT Size) { return 0; }

static void Said(UINT Id)
{
    if (MessageCount < ARRAYSIZE(Messages))
        Messages[MessageCount++] = Id;
}

INT __cdecl ConResPuts(PCON_STREAM Stream, UINT Id) { Said(Id); return 0; }
INT __cdecl ConResPrintf(PCON_STREAM Stream, UINT Id, ...) { Said(Id); return 0; }
INT __cdecl ConPrintf(PCON_STREAM Stream, PCWSTR Text, ...) { return 0; }
INT __cdecl ConPuts(PCON_STREAM Stream, PCWSTR Text) { return 0; }

static BOOL WasSaid(UINT Id)
{
    ULONG Index;

    for (Index = 0; Index < MessageCount && Messages[Index] != Id; Index++)
        ;
    return Index < MessageCount;
}

NTSTATUS NTAPI
RtlQueryRegistryValues(ULONG Relative, PCWSTR Path, PRTL_QUERY_REGISTRY_TABLE Table, PVOID Context, PVOID Environment)
{
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NTAPI
NtQuerySystemInformation(SYSTEM_INFORMATION_CLASS Class, PVOID Buffer, ULONG Size, PULONG Returned)
{
    HOST_CHECK(Class == SystemDeviceInformation);
    memset(Buffer, 0, Size);
    ((PSYSTEM_DEVICE_INFORMATION)Buffer)->NumberOfDisks = DiskCount;
    return STATUS_SUCCESS;
}

/* The number after a prefix, and the rest of the name */
static BOOL ReadNumber(PCWSTR *Text, PCWSTR Prefix, ULONG *Number)
{
    size_t Length = wcslen(Prefix);

    if (wcsncmp(*Text, Prefix, Length) || (*Text)[Length] < L'0' || (*Text)[Length] > L'9')
        return FALSE;
    *Number = wcstoul(*Text + Length, (PWSTR *)Text, 10);
    return TRUE;
}

static FAKE_VOLUME *VolumeWithDevice(ULONG Device)
{
    ULONG Index;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Device == Device)
            return &Volumes[Index];
    }
    return NULL;
}

static PARTITION_INFORMATION_EX *PartWithNumber(ULONG Disk, ULONG Number)
{
    ULONG Index;

    for (Index = 0; Index < PARTS; Index++)
    {
        if (Disks[Disk].Parts[Index].PartitionLength.QuadPart && Disks[Disk].Parts[Index].PartitionNumber == Number)
            return &Disks[Disk].Parts[Index];
    }
    return NULL;
}

static HANDLE NewHandle(HANDLE_KIND Kind, ULONG Number, ULONG Partition, ULONG Instance)
{
    ULONG Index;

    for (Index = 0; Index < HANDLES - 1 && Handles[Index].Kind != FREE_HANDLE; Index++)
        ;
    HOST_CHECK(Handles[Index].Kind == FREE_HANDLE);
    Handles[Index].Kind = Kind;
    Handles[Index].Number = Number;
    Handles[Index].Partition = Partition;
    Handles[Index].Instance = Instance;
    return UlongToHandle(FIRST_HANDLE + Index * 4);
}

static FAKE_HANDLE *OpenHandle(HANDLE Handle)
{
    ULONG Index = (HandleToUlong(Handle) - FIRST_HANDLE) / 4;
    static FAKE_HANDLE Bad;

    HOST_CHECK_MSG(Index < HANDLES && Handles[Index].Kind != FREE_HANDLE, "request on handle %x", HandleToUlong(Handle));
    return Index < HANDLES ? &Handles[Index] : &Bad;
}

static ULONG OpenHandles(void)
{
    ULONG Index, Count = 0;

    for (Index = 0; Index < HANDLES; Index++)
        Count += Handles[Index].Kind != FREE_HANDLE;
    return Count;
}

NTSTATUS NTAPI
NtOpenFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes, PIO_STATUS_BLOCK Iosb, ULONG Share, ULONG Options)
{
    PCWSTR Name = Attributes->ObjectName->Buffer;
    ULONG Number, Part, Index;
    FAKE_VOLUME *Volume;

    if (Step(TRUE))
        return STATUS_SHARING_VIOLATION;
    if (!wcscmp(Name, L"\\SystemRoot"))
    {
        if (RootFails)
            return STATUS_ACCESS_DENIED;
        *Handle = NewHandle(ROOT_HANDLE, 0, 0, 0);
        return STATUS_SUCCESS;
    }
    if (!wcsncmp(Name, L"\\ArcName\\", 9))
    {
        if (LateLoader || SystemVolume == NONE || wcscmp(Name + 9, L"multi(0)disk(0)rdisk(0)partition(1)"))
            return STATUS_OBJECT_NAME_NOT_FOUND;
        *Handle = NewHandle(VOLUME_HANDLE, Volumes[SystemVolume].Device, 0, Volumes[SystemVolume].Instance);
        return STATUS_SUCCESS;
    }
    if (ReadNumber(&Name, L"\\Device\\CdRom", &Number))
    {
        if (*Name || Number || !Volumes[6].Present)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        *Handle = NewHandle(VOLUME_HANDLE, Volumes[6].Device, 0, Volumes[6].Instance);
        return STATUS_SUCCESS;
    }
    if (ReadNumber(&Name, L"\\Device\\HarddiskVolume", &Number))
    {
        Volume = VolumeWithDevice(Number);
        if (*Name || !Volume)
            return STATUS_UNRECOGNIZED_VOLUME;
        *Handle = NewHandle(VOLUME_HANDLE, Number, 0, Volume->Instance);
        return STATUS_SUCCESS;
    }
    if (!ReadNumber(&Name, L"\\Device\\Harddisk", &Number) || !ReadNumber(&Name, L"\\Partition", &Part) || Number >= DiskCount ||
        (Part && !PartWithNumber(Number, Part)))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (Part && NoPartitionLink & 1 << Number)
        return *Name ? STATUS_OBJECT_PATH_NOT_FOUND : STATUS_OBJECT_NAME_NOT_FOUND;
    if (*Name && (!BootFile || wcscmp(Name + 1, BootFile)))
        return NoFile;

    /* Without sharing, nobody else has the disk open */
    for (Index = 0; Index < HANDLES && !Part && !Share; Index++)
        HOST_CHECK(Handles[Index].Kind != DISK_HANDLE || Handles[Index].Number != Number);
    *Handle = NewHandle(Part ? PARTITION_HANDLE : DISK_HANDLE, Number, Part, Disks[Number].Device);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtClose(HANDLE Handle)
{
    OpenHandle(Handle)->Kind = FREE_HANDLE;
    return STATUS_SUCCESS;
}

/* The disk of a handle, or NULL when it is gone: another disk with its number does not get the request */
static FAKE_DISK *DiskOf(HANDLE Handle, HANDLE_KIND Kind)
{
    FAKE_HANDLE *Open = OpenHandle(Handle);

    HOST_CHECK_MSG(Open->Kind == Kind, "disk request on a handle of kind %u", Open->Kind);
    return Open->Number < DiskCount && Disks[Open->Number].Device == Open->Instance ? &Disks[Open->Number] : NULL;
}

NTSTATUS NTAPI
NtQueryObject(HANDLE Handle, OBJECT_INFORMATION_CLASS Class, PVOID Buffer, ULONG Size, PULONG Returned)
{
    POBJECT_NAME_INFORMATION Name = Buffer;
    PWSTR Text = (PWSTR)(Name + 1);
    FAKE_HANDLE *Open = OpenHandle(Handle);

    HOST_CHECK(Class == ObjectNameInformation && Open->Kind != PARTITION_HANDLE);
    if (Step(FALSE))
        return STATUS_UNSUCCESSFUL;
    if (Open->Kind != DISK_HANDLE)
    {
        if (Open->Kind == VOLUME_HANDLE)
            StringCbPrintfW(Text, Size - sizeof(*Name), L"\\Device\\HarddiskVolume%lu", Open->Number);
        else if (BootVolume == NONE)
            StringCbPrintfW(Text, Size - sizeof(*Name), L"\\Device\\Ramdisk{1}\\Windows");
        else
            StringCbPrintfW(Text, Size - sizeof(*Name), L"\\Device\\HarddiskVolume%lu\\Windows", Volumes[BootVolume].Device);
        RtlInitUnicodeString(&Name->Name, Text);
        return STATUS_SUCCESS;
    }
    StringCbPrintfW(Text, Size - sizeof(*Name), L"\\Device\\Harddisk%lu\\DR%lu", Open->Number, Open->Instance);
    RtlInitUnicodeString(&Name->Name, Text);
    return STATUS_SUCCESS;
}

/* The volume of a handle, or NULL when it is gone */
static FAKE_VOLUME *VolumeOf(HANDLE Handle)
{
    FAKE_HANDLE *Open = OpenHandle(Handle);
    FAKE_VOLUME *Volume = VolumeWithDevice(Open->Number);

    return Volume && Volume->Instance == Open->Instance ? Volume : NULL;
}

static PARTITION_INFORMATION_EX *PartOf(const FAKE_VOLUME *Volume)
{
    ULONG Index;

    for (Index = 0; Index < PARTS && Volume->Extents == 1; Index++)
    {
        PARTITION_INFORMATION_EX *Part = &Disks[Volume->Extent[0].DiskNumber].Parts[Index];

        if (Part->PartitionLength.QuadPart && Part->StartingOffset.QuadPart == Volume->Extent[0].StartingOffset.QuadPart)
            return Part;
    }
    return NULL;
}

NTSTATUS NTAPI RtlAdjustPrivilege(ULONG Privilege, BOOLEAN Enable, BOOLEAN Thread, PBOOLEAN Was)
{
    *Was = FALSE;
    return STATUS_SUCCESS;
}

/* The volumes have an ext file system for the code that resizes them: it moves its data by itself */
NTSTATUS NTAPI
NtFsControlFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, ULONG Code, PVOID In,
                ULONG InSize, PVOID Out, ULONG OutSize)
{
    FAKE_DISK *Disk;
    FAKE_VOLUME *Volume;
    PSHRINK_VOLUME_INFORMATION Shrink = In;

    if (OpenHandle(Handle)->Kind == VOLUME_HANDLE)
    {
        if (Step(FALSE) || !(Volume = VolumeOf(Handle)))
            return STATUS_NO_SUCH_DEVICE;
        if (Code == FSCTL_EXTEND_VOLUME)
            Volume->Resizes++;
        else if (Code != FSCTL_SHRINK_VOLUME)
            return STATUS_INVALID_DEVICE_REQUEST;
        else if (Shrink->ShrinkRequestType == ShrinkCommit)
        {
            Volume->Resizes++;
            if (AfterShrink)
                AfterShrink();
            AfterShrink = NULL;
        }
        return STATUS_SUCCESS;
    }

    Disk = DiskOf(Handle, PARTITION_HANDLE);
    if (!Disk)
        return STATUS_NO_SUCH_DEVICE;
    if (Code == FSCTL_DISMOUNT_VOLUME)
    {
        Disk->Dismounts++;
        LastDismount = PartWithNumber((ULONG)(Disk - Disks), OpenHandle(Handle)->Partition)->StartingOffset.QuadPart / MB;
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtQueryVolumeInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Size, FS_INFORMATION_CLASS Class)
{
    PFILE_FS_FULL_SIZE_INFORMATION Full = Buffer;
    PFILE_FS_ATTRIBUTE_INFORMATION Attribute = Buffer;
    FAKE_VOLUME *Volume;

    if (OpenHandle(Handle)->Kind != VOLUME_HANDLE)
        return STATUS_UNRECOGNIZED_VOLUME;
    if (Step(FALSE) || !(Volume = VolumeOf(Handle)))
        return STATUS_NO_SUCH_DEVICE;
    memset(Buffer, 0, Size);
    if (Class == FileFsFullSizeInformation)
    {
        Full->BytesPerSector = 512;
        Full->SectorsPerAllocationUnit = 8;
        Full->TotalAllocationUnits.QuadPart = Volume->Extent[0].ExtentLength.QuadPart / 4096;
        return STATUS_SUCCESS;
    }
    HOST_CHECK(Class == FileFsAttributeInformation);
    Attribute->FileSystemNameLength = 4 * sizeof(WCHAR);
    memcpy(Attribute->FileSystemName, L"ext4", 4 * sizeof(WCHAR));
    return STATUS_SUCCESS;
}

static NTSTATUS VolumeControl(FAKE_VOLUME *Volume, ULONG Code, PVOID Out)
{
    PARTITION_INFORMATION_EX *Part = PartOf(Volume);

    if (!Part)
        return STATUS_INVALID_DEVICE_REQUEST;
    switch (Code)
    {
        case IOCTL_DISK_GET_LENGTH_INFO:
            ((PGET_LENGTH_INFORMATION)Out)->Length = Part->PartitionLength;
            return STATUS_SUCCESS;
        case IOCTL_DISK_GET_PARTITION_INFO_EX:
            *(PPARTITION_INFORMATION_EX)Out = *Part;
            return STATUS_SUCCESS;
        case IOCTL_STORAGE_GET_DEVICE_NUMBER:
            ((PSTORAGE_DEVICE_NUMBER)Out)->DeviceType = FILE_DEVICE_DISK;
            ((PSTORAGE_DEVICE_NUMBER)Out)->DeviceNumber = Volume->Extent[0].DiskNumber;
            ((PSTORAGE_DEVICE_NUMBER)Out)->PartitionNumber = Part->PartitionNumber;
            return STATUS_SUCCESS;
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
            ((PDISK_GEOMETRY)Out)->BytesPerSector = 512;
            return STATUS_SUCCESS;
    }
    HOST_CHECK_MSG(FALSE, "volume request %x", Code);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* Sets the size of a partition and of its volume. The other volumes move in the list, as after a new enumeration. */
static NTSTATUS GrowPartition(ULONG Number, const DISK_GROW_PARTITION *Grow)
{
    PARTITION_INFORMATION_EX *Part = PartWithNumber(Number, Grow->PartitionNumber);
    FAKE_VOLUME First;
    ULONG Index;

    if (!Part)
        return STATUS_NO_SUCH_DEVICE;
    Disks[Number].Writes++;
    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Extents == 1 && Volumes[Index].Extent[0].DiskNumber == Number &&
            Volumes[Index].Extent[0].StartingOffset.QuadPart == Part->StartingOffset.QuadPart)
            Volumes[Index].Extent[0].ExtentLength.QuadPart += Grow->BytesToGrow.QuadPart;
    }
    Part->PartitionLength.QuadPart += Grow->BytesToGrow.QuadPart;
    First = Volumes[0];
    memmove(&Volumes[0], &Volumes[1], (VOLUMES - 1) * sizeof(Volumes[0]));
    Volumes[VOLUMES - 1] = First;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtReadFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Length,
           PLARGE_INTEGER Offset, PULONG Key)
{
    FAKE_DISK *Disk;
    PUCHAR Sector = Buffer;

    if (Step(FALSE) || !(Disk = DiskOf(Handle, DISK_HANDLE)))
        return STATUS_NO_SUCH_DEVICE;
    memset(Buffer, 0, Length);
    if (Disk->Style == PARTITION_STYLE_RAW)
        return STATUS_SUCCESS;
    Sector[0x1BE + 4] = Disk->Style == PARTITION_STYLE_GPT ? 0xEE : 7;
    Sector[510] = 0x55;
    Sector[511] = 0xAA;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtWriteFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Length,
            PLARGE_INTEGER Offset, PULONG Key)
{
    FAKE_DISK *Disk;

    if (Step(FALSE) || !(Disk = DiskOf(Handle, DISK_HANDLE)))
        return STATUS_NO_SUCH_DEVICE;
    if (WriteFails || !WritesLeft)
        return STATUS_IO_DEVICE_ERROR;
    WritesLeft--;
    Disk->Wipes++;
    if (RepairedByWrite)
        NoLayout = HiddenLayout = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtDeviceIoControlFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, ULONG Code,
                      PVOID In, ULONG InSize, PVOID Out, ULONG OutSize)
{
    FAKE_DISK *Disk;
    ULONG Number, Index, Other, Used = 0;
    PARTITION_INFORMATION_EX *Entry, *Part, Old[PARTS];
    PDRIVE_LAYOUT_INFORMATION_EX Layout;
    PSTORAGE_DEVICE_DESCRIPTOR Descriptor;
    PDISK_GEOMETRY Geometry;
    PCREATE_DISK Create;
    FAKE_VOLUME *Volume;

    if (OpenHandle(Handle)->Kind == VOLUME_HANDLE)
        return Step(FALSE) || !(Volume = VolumeOf(Handle)) ? STATUS_NO_SUCH_DEVICE : VolumeControl(Volume, Code, Out);
    if (Step(FALSE) || !(Disk = DiskOf(Handle, Code == IOCTL_DISK_GET_PARTITION_INFO_EX ? PARTITION_HANDLE : DISK_HANDLE)))
        return STATUS_NO_SUCH_DEVICE;
    Number = (ULONG)(Disk - Disks);
    if (WriteFails && (Code == IOCTL_DISK_SET_DRIVE_LAYOUT_EX || Code == IOCTL_DISK_CREATE_DISK ||
                       Code == IOCTL_DISK_DELETE_DRIVE_LAYOUT))
        return STATUS_IO_DEVICE_ERROR;
    switch (Code)
    {
        case IOCTL_DISK_GET_DRIVE_GEOMETRY:
            Geometry = Out;
            Geometry->MediaType = FixedMedia;
            Geometry->Cylinders.QuadPart = 200 * MB / 512 / 63 / 255;
            Geometry->TracksPerCylinder = 255;
            Geometry->SectorsPerTrack = 63;
            Geometry->BytesPerSector = 512;
            return STATUS_SUCCESS;

        case IOCTL_SCSI_GET_ADDRESS:
            memset(Out, 0, OutSize);
            return STATUS_SUCCESS;

        case IOCTL_STORAGE_QUERY_PROPERTY:
            if (NoDescriptor & 1 << Number)
                return DescriptorError;
            Descriptor = Out;
            HOST_CHECK(OutSize >= sizeof(*Descriptor) + 8);
            memset(Out, 0, OutSize);
            Descriptor->Version = sizeof(*Descriptor);
            Descriptor->Size = sizeof(*Descriptor) + 8;
            Descriptor->BusType = BusTypeSata;
            Descriptor->SerialNumberOffset = sizeof(*Descriptor);
            ((PCHAR)Out)[sizeof(*Descriptor)] = Disk->Serial;
            Iosb->Information = Descriptor->Size;
            return STATUS_SUCCESS;

        case IOCTL_DISK_GET_PARTITION_INFO_EX:
            Part = PartWithNumber(Number, OpenHandle(Handle)->Partition);
            if (!Part)
                return STATUS_NO_SUCH_DEVICE;
            *(PPARTITION_INFORMATION_EX)Out = *Part;
            return STATUS_SUCCESS;

        case IOCTL_DISK_GET_LENGTH_INFO:
            ((PGET_LENGTH_INFORMATION)Out)->Length.QuadPart = 200 * MB;
            return STATUS_SUCCESS;

        case IOCTL_STORAGE_GET_DEVICE_NUMBER:
            memset(Out, 0, OutSize);
            ((PSTORAGE_DEVICE_NUMBER)Out)->DeviceNumber = Number;
            return STATUS_SUCCESS;

        case IOCTL_DISK_GROW_PARTITION:
            return GrowPartition(Number, In);

        case IOCTL_DISK_GET_DRIVE_LAYOUT_EX:
            if (NoLayout & 1 << Number)
                return STATUS_DISK_CORRUPT_ERROR;
            if (HiddenLayout & 1 << Number)
            {
                memset(Out, 0, OutSize);
                ((PDRIVE_LAYOUT_INFORMATION_EX)Out)->PartitionStyle = PARTITION_STYLE_RAW;
                Iosb->Information = FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry);
                return STATUS_SUCCESS;
            }
            for (Index = 0; Index < PARTS; Index++)
            {
                /* The entries of a GPT come without the empty ones between them */
                if (Disk->Parts[Index].PartitionLength.QuadPart)
                    Used = Disk->Style == PARTITION_STYLE_GPT ? Used + 1 : Index + 1;
            }
            if (Disk->Style == PARTITION_STYLE_MBR)
                Used = (Used + 3) / 4 * 4;
            if (OutSize < FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry[Used]))
                return STATUS_BUFFER_TOO_SMALL;
            Layout = Out;
            memset(Layout, 0, OutSize);
            Layout->PartitionStyle = Disk->Style;
            Layout->PartitionCount = Used;
            Iosb->Information = FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry[Used]);
            if (Disk->Style == PARTITION_STYLE_GPT)
            {
                Layout->Gpt.StartingUsableOffset.QuadPart = 34 * 512;
                Layout->Gpt.UsableLength.QuadPart = 200 * MB - 67 * 512;
                Layout->Gpt.MaxPartitionCount = 128;
                Layout->Gpt.DiskId = Disk->DiskId;
                for (Index = Used = 0; Index < PARTS; Index++)
                {
                    if (Disk->Parts[Index].PartitionLength.QuadPart)
                        Layout->PartitionEntry[Used++] = Disk->Parts[Index];
                }
                return STATUS_SUCCESS;
            }
            Layout->Mbr.Signature = Disk->Signature;
            memcpy(Layout->PartitionEntry, Disk->Parts, Used * sizeof(Disk->Parts[0]));
            return STATUS_SUCCESS;

        case IOCTL_DISK_SET_DRIVE_LAYOUT_EX:
            Layout = In;
            HOST_CHECK(Layout->PartitionCount <= PARTS);
            HOST_CHECK(Layout->PartitionStyle == Disk->Style);
            Disk->Writes++;
            memcpy(Old, Disk->Parts, sizeof(Old));
            memset(Disk->Parts, 0, sizeof(Disk->Parts));

            /* As partmgr does it: a partition that stays keeps its number, and a new one gets the lowest free number */
            for (Index = 0; Index < Layout->PartitionCount; Index++)
            {
                Entry = &Layout->PartitionEntry[Index];
                Entry->PartitionNumber = 0;
                for (Other = 0; Other < PARTS && Entry->PartitionLength.QuadPart; Other++)
                {
                    if (Old[Other].StartingOffset.QuadPart == Entry->StartingOffset.QuadPart &&
                        Old[Other].PartitionLength.QuadPart == Entry->PartitionLength.QuadPart &&
                        (Disk->Style == PARTITION_STYLE_MBR ||
                         IsEqualGUID(&Old[Other].Gpt.PartitionId, &Entry->Gpt.PartitionId)))
                        Entry->PartitionNumber = Old[Other].PartitionNumber;
                }
            }
            for (Index = 0; Index < Layout->PartitionCount; Index++)
            {
                Entry = &Layout->PartitionEntry[Index];
                if (Entry->PartitionNumber || NoNewDevices ||
                    (Disk->Style == PARTITION_STYLE_MBR &&
                     (!Entry->Mbr.PartitionType || IsContainerPartition(Entry->Mbr.PartitionType))))
                    continue;
                for (Used = 1, Other = 0; Other < Layout->PartitionCount; Other++)
                {
                    if (Layout->PartitionEntry[Other].PartitionNumber == Used)
                    {
                        Used++;
                        Other = (ULONG)-1;
                    }
                }
                Entry->PartitionNumber = Used;
            }

            /* As fstub does it: the number says the place in a GPT, and without one the index does */
            for (Index = 0; Index < Layout->PartitionCount; Index++)
            {
                Entry = &Layout->PartitionEntry[Index];
                Used = Disk->Style == PARTITION_STYLE_GPT && Entry->PartitionNumber ? Entry->PartitionNumber - 1 : Index;
                HOST_CHECK(Used < PARTS);
                Disk->Parts[Used] = *Entry;
                if (WriteStops)
                    break;
            }
            if (Disk->Style == PARTITION_STYLE_GPT)
                Disk->DiskId = Layout->Gpt.DiskId;
            else
                Disk->Signature = Layout->Mbr.Signature;
            UpdateVolumes(Number);
            return WriteStops ? STATUS_IO_DEVICE_ERROR : STATUS_SUCCESS;

        case IOCTL_DISK_CREATE_DISK:
            Create = In;
            Disk->Style = Create->PartitionStyle;
            if (Disk->Style == PARTITION_STYLE_GPT)
                Disk->DiskId = Create->Gpt.DiskId;
            else
                Disk->Signature = Create->Mbr.Signature;
            /* Fall through */
        case IOCTL_DISK_DELETE_DRIVE_LAYOUT:
            if (Code == IOCTL_DISK_DELETE_DRIVE_LAYOUT)
                Disk->Style = PARTITION_STYLE_RAW;
            Disk->Writes++;
            memset(Disk->Parts, 0, sizeof(Disk->Parts));
            UpdateVolumes(Number);
            return STATUS_SUCCESS;

        case IOCTL_DISK_UPDATE_PROPERTIES:
            return STATUS_SUCCESS;
    }
    HOST_CHECK_MSG(FALSE, "disk request %x", Code);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* NONE: this volume is not there any more */
static int FindVolume(PCWSTR Name)
{
    PCWSTR Brace = wcschr(Name, L'{');
    int Index;

    for (Index = 0; Brace && Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Id == wcstoul(Brace + 1, NULL, 10))
            return Index;
    }
    return NONE;
}

static int VolumeNamed(PCWSTR Name)
{
    int Index = FindVolume(Name);

    HOST_CHECK_MSG(Index != NONE, "unknown volume");
    return Index == NONE ? 0 : Index;
}

static ULONG FindPosition;

BOOL WINAPI FindNextVolumeW(HANDLE Handle, PWSTR Name, DWORD Size)
{
    while (FindPosition < VOLUMES)
    {
        if (ListStops && FindPosition == ListStops)
        {
            LastError = ERROR_IO_DEVICE;
            return FALSE;
        }
        if (Volumes[FindPosition++].Present)
        {
            StringCchPrintfW(Name, Size, L"\\\\?\\Volume{%lu-0000}\\", Volumes[FindPosition - 1].Id);
            return TRUE;
        }
    }
    LastError = ERROR_NO_MORE_FILES;
    return FALSE;
}

HANDLE WINAPI FindFirstVolumeW(PWSTR Name, DWORD Size)
{
    FindPosition = 0;
    return FindNextVolumeW(NULL, Name, Size) ? UlongToHandle(OTHER_HANDLE) : INVALID_HANDLE_VALUE;
}

BOOL WINAPI FindVolumeClose(HANDLE Handle) { return TRUE; }

static FAKE_VOLUME *VolumeWithLetter(WCHAR Letter)
{
    ULONG Index;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Letter == Letter)
            return &Volumes[Index];
    }
    return NULL;
}

DWORD WINAPI QueryDosDeviceW(PCWSTR Name, PWSTR Target, DWORD Size)
{
    FAKE_VOLUME *Volume;
    int Index;

    if (Step(FALSE))
        return 0;
    if (Name[1] == L':' && !Name[2])
    {
        Volume = VolumeWithLetter(Name[0]);
    }
    else
    {
        HOST_CHECK(!wcsncmp(Name, L"Volume{", 7) && Name[wcslen(Name) - 1] == L'}');
        Index = FindVolume(Name);
        Volume = Index == NONE ? NULL : &Volumes[Index];
    }
    if (!Volume || NoDosDevice)
        return 0;
    StringCchPrintfW(Target, Size, Volume->Extents ? L"\\Device\\HarddiskVolume%lu" : L"\\Device\\CdRom0", Volume->Device);
    return 1;
}

static FAKE_VOLUME *DeviceVolume(PCWSTR Name)
{
    FAKE_VOLUME *Volume = NULL;
    ULONG Number;

    if (ReadNumber(&Name, L"\\Device\\HarddiskVolume", &Number))
        Volume = VolumeWithDevice(Number);
    else if (!wcscmp(Name, L"\\Device\\CdRom0"))
        Volume = &Volumes[6];
    HOST_CHECK(Volume);
    return Volume ? Volume : &Volumes[0];
}

/* The mount manager takes a letter away from whoever has it */
BOOL DeleteDriveLetter(WCHAR Letter)
{
    FAKE_VOLUME *Volume = VolumeWithLetter(Letter);

    if (!Volume)
        return FALSE;
    Volume->Letter = 0;
    Volume->Letters++;
    return TRUE;
}

BOOL AssignDriveLetter(PWSTR DeviceName, WCHAR Letter)
{
    FAKE_VOLUME *Volume = DeviceVolume(DeviceName);

    if (VolumeWithLetter(Letter))
        return FALSE;
    Volume->Letter = Letter;
    Volume->Letters++;
    return TRUE;
}

BOOL AssignNextDriveLetter(PWSTR DeviceName, PWCHAR Letter)
{
    *Letter = L'R';
    return AssignDriveLetter(DeviceName, L'R');
}

BOOL WINAPI
DeviceIoControl(HANDLE Handle, DWORD Code, LPVOID In, DWORD InSize, LPVOID Out, DWORD OutSize, LPDWORD Returned,
                LPOVERLAPPED Overlapped)
{
    FAKE_HANDLE *Open = OpenHandle(Handle);
    FAKE_VOLUME *Volume;
    PVOLUME_DISK_EXTENTS Extents = Out;

    HOST_CHECK(Code == IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS && Open->Kind == VOLUME_HANDLE);
    LastError = ERROR_INVALID_FUNCTION;
    if (Step(FALSE))
        return FALSE;
    Volume = VolumeWithDevice(Open->Number);
    if (!Volume || Volume->Instance != Open->Instance || !Volume->Extents || NoExtents & 1 << (Volume - Volumes))
        return FALSE;
    Extents->NumberOfDiskExtents = Volume->Extents;
    LastError = ERROR_MORE_DATA;
    if (OutSize < FIELD_OFFSET(VOLUME_DISK_EXTENTS, Extents[Volume->Extents]))
        return FALSE;
    memcpy(Extents->Extents, Volume->Extent, Volume->Extents * sizeof(DISK_EXTENT));
    return TRUE;
}

BOOL WINAPI
GetVolumeInformationW(LPCWSTR Root, LPWSTR Name, DWORD NameSize, LPDWORD Serial, LPDWORD Component, LPDWORD Flags, LPWSTR System,
                      DWORD SystemSize)
{
    Name[0] = UNICODE_NULL;
    wcscpy(System, L"NTFS");
    return TRUE;
}

BOOL WINAPI GetVolumePathNamesForVolumeNameW(LPCWSTR Name, LPWSTR Paths, DWORD Size, PDWORD Length)
{
    int Index = FindVolume(Name);

    memset(Paths, 0, 5 * sizeof(WCHAR));
    if (Index != NONE && Volumes[Index].Letter)
    {
        Paths[0] = Volumes[Index].Letter;
        Paths[1] = L':';
        Paths[2] = L'\\';
    }
    return TRUE;
}

LONG WINAPI RegOpenKeyExW(HKEY Key, LPCWSTR Name, DWORD Options, REGSAM Access, PHKEY Result)
{
    *Result = (HKEY)1;
    return ERROR_SUCCESS;
}

LONG WINAPI RegCloseKey(HKEY Key) { return ERROR_SUCCESS; }

LONG WINAPI RegQueryValueExW(HKEY Key, LPCWSTR Name, LPDWORD Reserved, LPDWORD Type, LPBYTE Data, LPDWORD Size)
{
    if (!wcscmp(Name, L"FirmwareBootDevice"))
    {
        if (RegistryFails)
            return ERROR_ACCESS_DENIED;
        *Type = REG_SZ;
        wcscpy((PWSTR)Data, SystemVolume == NONE ? L"ramdisk(0)" : L"multi(0)disk(0)rdisk(0)partition(1)");
        return ERROR_SUCCESS;
    }
    if (wcscmp(Name, L"SystemPartition"))
    {
        wcscpy((PWSTR)Data, L"ufs.dll");
        return ERROR_SUCCESS;
    }
    if (RegistryFails || Step(FALSE))
        return ERROR_ACCESS_DENIED;
    if (SystemVolume == NONE || OldRegistry)
        return ERROR_FILE_NOT_FOUND;
    *Type = REG_SZ;
    /* A short name is the start of the name of every volume */
    if (OtherSystemVolume != NONE)
        wcscpy((PWSTR)Data, L"\\Device\\HarddiskVolume");
    else
        StringCchPrintfW((PWSTR)Data, 64, L"\\Device\\HarddiskVolume%lu", Volumes[SystemVolume].Device);
    return ERROR_SUCCESS;
}

BOOLEAN NTAPI
RtlDosPathNameToNtPathName_U(PCWSTR Dos, PUNICODE_STRING Nt, PCWSTR *Part, PRTL_RELATIVE_NAME_U Relative)
{
    return RtlCreateUnicodeString(Nt, Dos);
}

static BOOLEAN NTAPI
FakeFormat(PUNICODE_STRING Root, PFMIFSCALLBACK Callback, BOOLEAN Quick, BOOLEAN Compatible, MEDIA_TYPE Media,
           PUNICODE_STRING Label, ULONG ClusterSize)
{
    Volumes[VolumeNamed(Root->Buffer)].Formats++;
    return !FormatFails;
}

HMODULE WINAPI LoadLibraryW(LPCWSTR Name) { return (HMODULE)1; }
BOOL WINAPI FreeLibrary(HMODULE Module) { return TRUE; }
FARPROC WINAPI GetProcAddress(HMODULE Module, LPCSTR Name) { return (FARPROC)FakeFormat; }

/* Commands that change nothing on a disk. The ones for virtual disks have their own test. */
static ULONG VdisksForgotten;
#define OTHER_COMMAND(Name) EXIT_CODE Name(INT argc, PWSTR *argv) { return EXIT_SUCCESS; }
OTHER_COMMAND(automount_main)
OTHER_COMMAND(filesystems_main)
OTHER_COMMAND(help_main)
OTHER_COMMAND(DetailDisk)
OTHER_COMMAND(DetailPartition)
OTHER_COMMAND(DetailVolume)
OTHER_COMMAND(DetailVdisk)
OTHER_COMMAND(DumpDisk)
OTHER_COMMAND(DumpPartition)
OTHER_COMMAND(ListDisk)
OTHER_COMMAND(ListPartition)
OTHER_COMMAND(ListVolume)
OTHER_COMMAND(AttachVdisk)
OTHER_COMMAND(CreateVdisk)
OTHER_COMMAND(DetachVdisk)
OTHER_COMMAND(SelectVdisk)
EXIT_CODE HelpCommand(PCOMMAND Command) { return EXIT_SUCCESS; }
VOID HelpCommandList(VOID) { }
VOID ForgetVdisk(VOID) { VdisksForgotten++; }

/* THE CHECKS *****************************************************************/

static BOOL InList(PLIST_ENTRY Head, PLIST_ENTRY Wanted)
{
    PLIST_ENTRY Entry;

    for (Entry = Head->Flink; Entry != Head; Entry = Entry->Flink)
    {
        if (Entry == Wanted)
            return TRUE;
    }
    return FALSE;
}

/* The rule after every command: the volume is on the partition, the partition is on the disk, or they are empty */
static void CheckRule(PCWSTR *Words)
{
    char Text[64] = "";
    ULONG Word, Index, Length = 0;
    BOOL Good = TRUE;

    if (CurrentDisk)
        Good &= InList(&DiskListHead, &CurrentDisk->ListEntry);
    if (CurrentVolume)
        Good &= InList(&VolumeListHead, &CurrentVolume->ListEntry);
    if (Good && CurrentPartition)
    {
        Good = CurrentDisk && (InList(&CurrentDisk->PrimaryPartListHead, &CurrentPartition->ListEntry) ||
                               InList(&CurrentDisk->LogicalPartListHead, &CurrentPartition->ListEntry));
    }
    if (Good && CurrentVolume && CurrentDisk)
    {
        Good = CurrentPartition && CurrentVolume->pExtents && CurrentVolume->pExtents->NumberOfDiskExtents == 1 &&
               CurrentVolume->pExtents->Extents[0].DiskNumber == CurrentDisk->DiskNumber &&
               CurrentVolume->pExtents->Extents[0].StartingOffset.QuadPart == CurrentPartition->StartSector.QuadPart * 512;
    }
    for (Word = 0; Words[Word]; Word++)
    {
        for (Index = 0; Words[Word][Index] && Length < sizeof(Text) - 2; Index++)
            Text[Length++] = (char)Words[Word][Index];
        if (Length < sizeof(Text) - 2)
            Text[Length++] = ' ';
    }
    HOST_CHECK_MSG(Good, "the selection does not fit together after: %s", Text);
}

static EXIT_CODE Run(EXIT_CODE (*Command)(INT, PWSTR *), ...)
{
    PCWSTR Words[8] = { NULL };
    EXIT_CODE Result;
    va_list List;
    INT Count = 0;

    va_start(List, Command);
    while ((Words[Count] = va_arg(List, PCWSTR)) != NULL)
        Count++;
    va_end(List);
    MessageCount = 0;
    Result = Command(Count, (PWSTR *)Words);
    CheckRule(Words);
    HOST_CHECK_MSG(!OpenHandles(), "a handle stays open");
    return Result;
}

#define SELECT(What, Which) Run(Select##What, L"select", L"what", Which, NULL)
#define FORMAT() Run(format_main, L"format", L"fs=ntfs", L"quick", NULL)
#define CLEAN() Run(clean_main, L"clean", NULL)
#define DELETE_PARTITION() Run(DeletePartition, L"delete", L"partition", NULL)
#define RESCAN() Run(rescan_main, L"rescan", NULL)

/* The selected disk, the start of the selected partition in MB and the selected volume */
static BOOL Selected(int Disk, int Start, int Volume)
{
    if ((CurrentDisk ? (int)CurrentDisk->DiskNumber : NONE) != Disk)
        return FALSE;
    if ((CurrentPartition ? (int)(CurrentPartition->StartSector.QuadPart / 2048) : NONE) != Start)
        return FALSE;
    if (!CurrentVolume)
        return Volume == NONE;
    return Volume != NONE && FindVolume(CurrentVolume->VolumeName) == Volume;
}

static ULONG Changes(void)
{
    ULONG Index, Count = 0;

    for (Index = 0; Index < DISKS; Index++)
        Count += Disks[Index].Writes + Disks[Index].Wipes;
    for (Index = 0; Index < VOLUMES; Index++)
        Count += Volumes[Index].Formats + Volumes[Index].Resizes + Volumes[Index].Letters;
    return Count;
}

/*
 * Disk 0: MBR, volumes 0 (1 MB) and 1 (51 MB); disk 1: MBR, volumes 2 (1 MB) and 3 (51 MB);
 * disk 2: GPT, volume 4 (1 MB); disk 3: MBR, two partitions (1 MB, 51 MB) that are volume 5 together.
 * Volume 6 is an optical disc. Everything from 91 MB on is free.
 */
static void Reset(void)
{
    ULONG Index;

    if (DiskListHead.Flink)
    {
        DestroyVolumeList();
        DestroyPartitionList();
    }
    memset(Disks, 0, sizeof(Disks));
    memset(Volumes, 0, sizeof(Volumes));
    memset(Handles, 0, sizeof(Handles));
    DiskCount = DISKS;
    EventStep = VdisksForgotten = 0;
    WritesLeft = (ULONG)-1;
    NextInstance = 1;
    NextVolumeId = 100;
    SystemVolume = OtherSystemVolume = BootVolume = NONE;
    RootFails = RegistryFails = LateLoader = OldRegistry = NoDosDevice = FALSE;
    BootFile = NULL;
    NoFile = STATUS_OBJECT_NAME_NOT_FOUND;
    ListStops = NoPartitionLink = 0;
    NoExtents = NoLayout = HiddenLayout = NoDescriptor = 0;
    RepairedByWrite = FALSE;
    DescriptorError = STATUS_IO_DEVICE_ERROR;
    AfterShrink = NULL;
    WriteFails = WriteStops = FormatFails = NoNewVolumes = NoNewDevices = FALSE;
    for (Index = 0; Index < DISKS; Index++)
    {
        Disks[Index].Style = Index == 2 ? PARTITION_STYLE_GPT : PARTITION_STYLE_MBR;
        Disks[Index].Device = NextInstance++;
        Disks[Index].Serial = 'A' + Index;
        Disks[Index].Signature = Disks[Index].DiskId.Data1 = 0x1000 * (Index + 1);
        AddPart(Index, 0, 1, 50, Index == 3 ? 0x42 : 7);
        if (Index != 2)
            AddPart(Index, 1, 51, 40, Index == 3 ? 0x42 : 7);
        UpdateVolumes(Index);
    }
    Volumes[5].Present = Volumes[6].Present = TRUE;
    Volumes[5].Id = 200;
    Volumes[5].Device = 5;
    Volumes[6].Device = 6;
    Volumes[5].Instance = NextInstance++;
    Volumes[6].Instance = NextInstance++;
    Volumes[6].Id = 201;
    Volumes[5].Extents = 2;
    for (Index = 0; Index < 2; Index++)
    {
        Volumes[5].Extent[Index].DiskNumber = 3;
        Volumes[5].Extent[Index].StartingOffset = Disks[3].Parts[Index].StartingOffset;
        Volumes[5].Extent[Index].ExtentLength = Disks[3].Parts[Index].PartitionLength;
    }
    Volumes[0].Letter = L'C';
    Volumes[6].Letter = L'D';
    HOST_CHECK(VolumeAt(0, 1) == 0 && VolumeAt(0, 51) == 1 && VolumeAt(1, 1) == 2 && VolumeAt(1, 51) == 3 && VolumeAt(2, 1) == 4);
    CreatePartitionList();
    CreateVolumeList();
    HOST_CHECK(Selected(NONE, NONE, NONE));
}

/* Volume 1 on disk 0 is selected before each step, as the target that must not be hit afterwards */
static void Victim(void)
{
    Reset();
    SELECT(Volume, L"1");
    HOST_CHECK(Selected(0, 51, 1));
}

/* Disk 1 with an extended partition from 91 MB on. Diskpart sees the free space in it only after a rescan. */
static void AddExtended(void)
{
    SELECT(Disk, L"1");
    Run(CreateExtendedPartition, L"create", L"partition", L"extended", NULL);
    HOST_CHECK(Selected(1, 91, NONE));
    RESCAN();
    HOST_CHECK(Selected(NONE, NONE, NONE));
    SELECT(Disk, L"1");
}

/* Format and clean change nothing with this selection */
static void NothingToHit(const char *What)
{
    ULONG Before = Changes();

    FORMAT();
    HOST_CHECK_MSG(WasSaid(IDS_SELECT_NO_VOLUME), "%s: format did not say that no volume is selected", What);
    if (!CurrentDisk)
        CLEAN();
    HOST_CHECK_MSG(Changes() == Before, "%s: something was changed", What);
}

static void TestSelect(void)
{
    static const PCWSTR Bad[] = { L"9", L"x", L"1x", L"", L"99999999999999999999", L"-1" };
    ULONG Index;

    /* The reported risk: another disk, then format */
    Victim();
    SELECT(Disk, L"1");
    HOST_CHECK(Selected(1, NONE, NONE));
    NothingToHit("select disk");

    /* Also when it is the same disk */
    Victim();
    SELECT(Disk, L"0");
    HOST_CHECK(Selected(0, NONE, NONE));
    NothingToHit("select the same disk");

    for (Index = 0; Index < ARRAYSIZE(Bad); Index++)
    {
        Victim();
        SELECT(Disk, Bad[Index]);
        HOST_CHECK_MSG(Selected(NONE, NONE, NONE), "bad disk %u", Index);
        NothingToHit("bad disk");
        Victim();
        SELECT(Partition, Bad[Index]);
        HOST_CHECK_MSG(Selected(0, NONE, NONE), "bad partition %u", Index);
        NothingToHit("bad partition");
        Victim();
        SELECT(Volume, Bad[Index]);
        HOST_CHECK_MSG(Selected(NONE, NONE, NONE), "bad volume %u", Index);
        NothingToHit("bad volume");
    }
    Victim();
    SELECT(Volume, L"Q");
    HOST_CHECK(Selected(NONE, NONE, NONE));
    Victim();
    Run(SelectDisk, L"select", L"disk", L"1", L"2", NULL);
    HOST_CHECK(Selected(NONE, NONE, NONE));
    Victim();
    Run(SelectVolume, L"select", L"volume", L"1", L"2", NULL);
    HOST_CHECK(Selected(NONE, NONE, NONE));
    Victim();
    Run(SelectPartition, L"select", L"partition", L"1", L"2", NULL);
    HOST_CHECK(Selected(0, NONE, NONE));

    /* Without a number they only say what is selected */
    Victim();
    SELECT(Disk, NULL);
    SELECT(Partition, NULL);
    SELECT(Volume, NULL);
    HOST_CHECK(Selected(0, 51, 1));

    /* An error that an earlier command left is not an error of this number */
    Victim();
    errno = ERANGE;
    SELECT(Disk, L"1");
    HOST_CHECK(Selected(1, NONE, NONE));
    errno = ERANGE;
    SELECT(Volume, L"3");
    HOST_CHECK(Selected(1, 51, 3));

    SELECT(Disk, L"next");
    HOST_CHECK(Selected(2, NONE, NONE));
    SELECT(Disk, L"next");
    SELECT(Disk, L"next");
    HOST_CHECK(Selected(NONE, NONE, NONE) && WasSaid(IDS_SELECT_DISK_ENUM_FINISHED));
    SELECT(Volume, L"6");
    SELECT(Disk, L"next");
    HOST_CHECK(Selected(NONE, NONE, NONE) && WasSaid(IDS_SELECT_DISK_ENUM_NO_START));

    SELECT(Disk, L"1");
    SELECT(Partition, L"2");
    HOST_CHECK(Selected(1, 51, 3));
    FORMAT();
    HOST_CHECK(Volumes[3].Formats == 1 && Changes() == 1 && Selected(1, 51, 3));
    SELECT(Disk, L"2");
    SELECT(Partition, L"1");
    HOST_CHECK(Selected(2, 1, 4));

    /* A volume that is not exactly one partition has no partition and no disk */
    SELECT(Volume, L"D:");
    HOST_CHECK(Selected(NONE, NONE, 6));
    SELECT(Volume, L"5");
    HOST_CHECK(Selected(NONE, NONE, 5));
    CLEAN();
    DELETE_PARTITION();
    HOST_CHECK(Changes() == 1);
    SELECT(Disk, L"3");
    SELECT(Partition, L"1");
    HOST_CHECK(Selected(3, 1, NONE));
    NothingToHit("partition of a spanned volume");
}

static void TestSelectSystem(void)
{
    Victim();
    SELECT(Disk, L"system");
    HOST_CHECK(Selected(NONE, NONE, NONE) && WasSaid(IDS_SELECT_DISK_INVALID));
    NothingToHit("no system disk");

    Reset();
    SystemVolume = 2;
    RESCAN();
    SELECT(Volume, L"1");
    SELECT(Disk, L"system");
    HOST_CHECK(Selected(1, NONE, NONE));
    CLEAN();
    HOST_CHECK(!Changes() && WasSaid(IDS_CLEAN_SYSTEM));

    Reset();
    SystemVolume = 0;
    OtherSystemVolume = 2;
    LateLoader = TRUE;
    RESCAN();
    SELECT(Volume, L"1");
    SELECT(Disk, L"system");
    HOST_CHECK(Selected(NONE, NONE, NONE) && WasSaid(IDS_SELECT_DISK_INVALID));
}

typedef EXIT_CODE (*COMMAND_ROUTINE)(INT, PWSTR *);

static void TestCreate(void)
{
    static const struct { COMMAND_ROUTINE Routine; PCWSTR Kind; PCWSTR Disk; BOOL Volume; } Kinds[] =
    {
        { CreatePrimaryPartition, L"primary", L"1", TRUE }, { CreateExtendedPartition, L"extended", L"1", FALSE },
        { CreatePrimaryPartition, L"primary", L"2", TRUE }, { CreateEfiPartition, L"efi", L"2", TRUE },
        { CreateMsrPartition, L"msr", L"2", FALSE }, { CreateLogicalPartition, L"logical", L"1", TRUE }
    };
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Kinds); Index++)
    {
        int Disk = Kinds[Index].Disk[0] - L'0', Start = Disk == 2 ? 51 : 91, Case;

        /* 0: works, 1: the disk refuses, 2: larger than the free space, 3: bad option, 4: the volume never comes */
        for (Case = 0; Case < 5; Case++)
        {
            Victim();
            SELECT(Disk, Kinds[Index].Disk);
            if (Kinds[Index].Routine == CreateLogicalPartition)
                AddExtended();
            SELECT(Partition, L"1");
            HOST_CHECK(Selected(Disk, 1, VolumeAt(Disk, 1)));
            WriteFails = Case == 1;
            NoNewVolumes = Case == 4;
            Run(Kinds[Index].Routine, L"create", L"partition", Kinds[Index].Kind,
                Case == 2 ? L"size=5000" : Case == 3 ? L"wrong" : L"size=20", NULL);
            if (Case == 1 || Case == 2 || Case == 3)
            {
                HOST_CHECK_MSG(Selected(NONE, NONE, NONE), "create %u case %d", Index, Case);
                WriteFails = FALSE;
                NothingToHit("create that failed");
                continue;
            }
            HOST_CHECK_MSG(CurrentPartition && CurrentDisk->DiskNumber == Disk &&
                           CurrentPartition->StartSector.QuadPart / 2048 >= Start, "create %u case %d", Index, Case);
            HOST_CHECK_MSG(!CurrentVolume == !(Kinds[Index].Volume && Case == 0), "create %u case %d: volume", Index, Case);
            if (!CurrentVolume)
                NothingToHit("partition without volume");
            else
            {
                int New = VolumeNamed(CurrentVolume->VolumeName);

                FORMAT();
                HOST_CHECK(Volumes[New].Formats == 1 && !Volumes[0].Formats && !Volumes[1].Formats && !Volumes[2].Formats);
            }
        }

        /* With a volume alone there is no disk to create it on; the volume goes away too */
        Victim();
        SELECT(Volume, L"6");
        Run(Kinds[Index].Routine, L"create", L"partition", Kinds[Index].Kind, NULL);
        HOST_CHECK(Selected(NONE, NONE, NONE));
        NothingToHit("create without disk");
    }
}

static void TestDelete(void)
{
    int Case;

    /* The volumes get new numbers. Volume 3 takes the place of volume 2. */
    for (Case = 0; Case < 2; Case++)
    {
        Victim();
        SELECT(Volume, L"2");
        HOST_CHECK(Selected(1, 1, 2));
        WriteFails = Case;
        DELETE_PARTITION();
        HOST_CHECK(Selected(Case ? NONE : 1, NONE, NONE) && Disks[1].Writes == !Case);
        WriteFails = FALSE;
        NothingToHit("delete partition");
        DELETE_PARTITION();
        HOST_CHECK(Disks[1].Writes == !Case && WasSaid(Case ? IDS_SELECT_NO_DISK : IDS_SELECT_NO_PARTITION));
        HOST_CHECK(!Disks[0].Writes && !Disks[2].Writes);
    }

    Victim();
    SELECT(Volume, L"4");
    DELETE_PARTITION();
    HOST_CHECK(Selected(2, NONE, NONE) && Disks[2].Writes == 1);
    NothingToHit("delete GPT partition");

    /* An extended partition with a volume in it */
    Victim();
    AddExtended();
    Run(CreateLogicalPartition, L"create", L"partition", L"logical", L"size=20", NULL);
    HOST_CHECK(CurrentVolume != NULL);
    SELECT(Partition, L"3");
    DELETE_PARTITION();
    HOST_CHECK(Selected(1, NONE, NONE));
    NothingToHit("delete extended partition");
}

static void TestWholeDisk(void)
{
    int Case;

    for (Case = 0; Case < 2; Case++)
    {
        Victim();
        SELECT(Volume, L"2");
        WriteFails = Case;
        CLEAN();
        HOST_CHECK(Selected(Case ? NONE : 1, NONE, NONE) && !!Disks[1].Wipes == !Case && !Disks[0].Wipes);
        WriteFails = FALSE;
        NothingToHit("clean");

        /* Clean with a volume alone has no disk */
        Victim();
        SELECT(Volume, L"6");
        CLEAN();
        HOST_CHECK(!Changes() && WasSaid(IDS_SELECT_NO_DISK));
    }

    for (Case = 0; Case < 4; Case++)
    {
        Victim();
        SELECT(Disk, L"1");
        CLEAN();
        /* To MBR only from GPT */
        if (!(Case & 2))
            Run(ConvertGPT, L"convert", L"gpt", NULL);
        Disks[1].Wipes = Disks[1].Writes = 0;
        WriteFails = Case & 1;
        if (Case & 2)
            Run(ConvertGPT, L"convert", L"gpt", NULL);
        else
            Run(ConvertMBR, L"convert", L"mbr", NULL);
        HOST_CHECK(Selected(Case & 1 ? NONE : 1, NONE, NONE) && Disks[1].Writes == !(Case & 1) && Changes() == Disks[1].Writes);
        WriteFails = FALSE;
        NothingToHit("convert");
    }

    /* A disk with partitions is refused */
    Victim();
    Run(ConvertGPT, L"convert", L"gpt", NULL);
    HOST_CHECK(!Changes());
}

static void TestNewLists(void)
{
    /* Disk 1 went away: nothing is selected, and its old number is not either */
    Victim();
    DiskCount = 1;
    memset(&Volumes[2], 0, 4 * sizeof(Volumes[0]));
    RESCAN();
    HOST_CHECK(Selected(NONE, NONE, NONE));
    NothingToHit("rescan");

    /* Format reads the volumes again. Another volume came first in between, and the numbers moved. */
    Victim();
    memmove(&Volumes[1], &Volumes[0], 7 * sizeof(Volumes[0]));
    Volumes[0] = Volumes[7];
    Volumes[0].Id = 300;
    Volumes[0].Device = 20;
    FORMAT();
    HOST_CHECK(Volumes[2].Formats == 1 && Selected(0, 51, 2) && CurrentVolume->VolumeNumber == 2);
    FORMAT();
    HOST_CHECK(Volumes[2].Formats == 2 && Changes() == 2);
    FormatFails = TRUE;
    FORMAT();
    HOST_CHECK(Selected(NONE, NONE, NONE) && WasSaid(IDS_FORMAT_FAIL) && WasSaid(IDS_VOLUME_PARTIAL));

    /* The selected volume is gone from the new list */
    Victim();
    Volumes[1].Present = FALSE;
    RefreshVolumeList();
    HOST_CHECK(Selected(NONE, NONE, NONE));
    NothingToHit("volume gone");

    /* Shrink and extend move the list by one here */
    Victim();
    Run(shrink_main, L"shrink", L"desired=10", NULL);
    HOST_CHECK(Volumes[0].Resizes == 1 && Selected(0, 51, 0));
    HOST_CHECK(Disks[0].Parts[1].PartitionLength.QuadPart == 30 * MB);
    FORMAT();
    HOST_CHECK(Volumes[0].Formats == 1 && Changes() == 3);
    Run(extend_main, L"extend", L"size=10", NULL);
    HOST_CHECK(Selected(0, 51, VOLUMES - 1) && Volumes[VOLUMES - 1].Resizes == 2);
}

/* If a selection ever does not fit together, no command that changes something takes it */
static void TestUncertain(void)
{
    static const struct { COMMAND_ROUTINE Routine; PCWSTR Words[4]; } Commands[] =
    {
        { active_main, { L"active" } }, { inactive_main, { L"inactive" } }, { setid_main, { L"setid", L"id=07" } },
        { UniqueIdDisk, { L"uniqueid", L"disk", L"id=12345678" } }, { gpt_main, { L"gpt", L"attributes=0" } },
        { format_main, { L"format", L"quick" } }, { assign_main, { L"assign", L"letter=Q" } },
        { remove_main, { L"remove", L"all" } }, { extend_main, { L"extend" } }, { shrink_main, { L"shrink" } },
        { clean_main, { L"clean" } }, { ConvertGPT, { L"convert", L"gpt" } }, { ConvertMBR, { L"convert", L"mbr" } },
        { CreateEfiPartition, { L"create", L"partition", L"efi" } }, { CreateMsrPartition, { L"create", L"partition", L"msr" } },
        { CreateExtendedPartition, { L"create", L"partition", L"extended" } },
        { CreateLogicalPartition, { L"create", L"partition", L"logical" } },
        { CreatePrimaryPartition, { L"create", L"partition", L"primary" } },
        { DeletePartition, { L"delete", L"partition", L"override" } }
    };
    static DISKENTRY GoneDisk;
    static VOLENTRY GoneVolume;
    ULONG Index, State;

    for (Index = 0; Index < ARRAYSIZE(Commands); Index++)
    {
        for (State = 0; State < 6; State++)
        {
            PPARTENTRY OtherPartition;
            PVOLENTRY OtherVolume;
            EXIT_CODE Result;

            Reset();
            SELECT(Volume, L"3");
            OtherPartition = CurrentPartition;
            OtherVolume = CurrentVolume;
            SELECT(Volume, L"1");
            switch (State)
            {
                case 0: CurrentVolume = OtherVolume; break;
                case 1: CurrentPartition = OtherPartition; CurrentVolume = NULL; break;
                case 2: CurrentPartition = NULL; break;
                case 3: CurrentDisk = NULL; break;
                case 4: CurrentDisk = &GoneDisk; CurrentPartition = NULL; CurrentVolume = NULL; break;
                case 5: CurrentDisk = NULL; CurrentPartition = NULL; CurrentVolume = &GoneVolume; break;
            }
            Result = Run(Commands[Index].Routine, Commands[Index].Words[0], Commands[Index].Words[1], Commands[Index].Words[2],
                         NULL);
            HOST_CHECK_MSG(Result == FOCUS_FAILURE && WasSaid(IDS_FOCUS_UNCERTAIN) && MessageCount == 1,
                           "command %u took selection %u", Index, State);
            HOST_CHECK_MSG(!Changes() && Selected(NONE, NONE, NONE), "command %u, selection %u", Index, State);
        }
    }
}

/* The disk that the changing commands below work on, and how often something else happened to it */
static ULONG Target;
static BOOL Twin, Happened;

/* The disk is taken out, and another one gets its number. A twin is a copy with the same signature and serial number. */
static BOOL SwapDisk(void)
{
    ULONG Index;

    Happened = TRUE;
    Disks[Target].Device = NextInstance++;
    Disks[Target].Writes = Disks[Target].Wipes = Disks[Target].Dismounts = 0;
    if (!Twin)
    {
        Disks[Target].Serial = 'Z';
        Disks[Target].Signature = Disks[Target].DiskId.Data1 = 0x77777777;
    }
    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (!Volumes[Index].Present || Volumes[Index].Extents != 1 || Volumes[Index].Extent[0].DiskNumber != Target)
            continue;
        Volumes[Index].Instance = NextInstance++;
        Volumes[Index].Formats = Volumes[Index].Resizes = Volumes[Index].Letters = 0;
        if (!Twin)
            Volumes[Index].Id = NextVolumeId++;
    }
    return FALSE;
}

static BOOL FailOnce(void)
{
    Happened = TRUE;
    return TRUE;
}

static ULONG TargetChanges(void)
{
    ULONG Index, Count = Disks[Target].Writes + Disks[Target].Wipes + Disks[Target].Dismounts;

    for (Index = 0; Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Extents == 1 && Volumes[Index].Extent[0].DiskNumber == Target)
            Count += Volumes[Index].Formats + Volumes[Index].Resizes + Volumes[Index].Letters;
    }
    return Count;
}

typedef struct _CHANGE
{
    COMMAND_ROUTINE Routine;
    ULONG Disk;
    enum { WHOLE, EMPTY, EXTENDED, VOLUME, LETTER } Kind;
    PCWSTR Words[5];
} CHANGE;

/* Every command that changes something, with a disk or a volume on which it works */
static const CHANGE AllChanges[] =
{
    { active_main, 1, VOLUME, { L"active" } },
    { inactive_main, 1, VOLUME, { L"inactive" } },
    { setid_main, 1, VOLUME, { L"setid", L"id=0B" } },
    { gpt_main, 2, VOLUME, { L"gpt", L"attributes=1" } },
    { UniqueIdDisk, 1, WHOLE, { L"uniqueid", L"disk", L"id=12345678" } },
    { UniqueIdDisk, 2, WHOLE, { L"uniqueid", L"disk", L"id=12345678-1234-1234-1234-123456789012" } },
    { format_main, 1, VOLUME, { L"format", L"fs=ntfs", L"quick" } },
    { assign_main, 1, VOLUME, { L"assign", L"letter=Q" } },
    { assign_main, 1, VOLUME, { L"assign" } },
    { assign_main, 1, LETTER, { L"assign", L"letter=Q" } },
    { remove_main, 1, LETTER, { L"remove" } },
    { extend_main, 1, VOLUME, { L"extend", L"size=10" } },
    { shrink_main, 1, VOLUME, { L"shrink", L"desired=10" } },
    { clean_main, 1, WHOLE, { L"clean" } },
    { clean_main, 2, WHOLE, { L"clean" } },
    { ConvertGPT, 1, EMPTY, { L"convert", L"gpt" } },
    { ConvertMBR, 2, EMPTY, { L"convert", L"mbr" } },
    { CreatePrimaryPartition, 1, WHOLE, { L"create", L"partition", L"primary", L"size=10" } },
    { CreatePrimaryPartition, 2, WHOLE, { L"create", L"partition", L"primary", L"size=10" } },
    { CreateExtendedPartition, 1, WHOLE, { L"create", L"partition", L"extended" } },
    { CreateLogicalPartition, 1, EXTENDED, { L"create", L"partition", L"logical", L"size=10" } },
    { CreateEfiPartition, 2, WHOLE, { L"create", L"partition", L"efi", L"size=10" } },
    { CreateMsrPartition, 2, WHOLE, { L"create", L"partition", L"msr", L"size=10" } },
    { DeletePartition, 1, VOLUME, { L"delete", L"partition", L"override" } },
    { DeletePartition, 2, VOLUME, { L"delete", L"partition", L"override" } }
};

/* Volume 3 (the second partition of disk 1) or volume 4 (disk 2) is selected, or the whole disk */
static void Prepare(const CHANGE *Change)
{
    Target = Change->Disk;
    Happened = FALSE;
    Reset();
    if (Change->Kind == LETTER)
        Volumes[3].Letter = L'E';
    Disks[1].Parts[1].Mbr.BootIndicator = Change->Routine == inactive_main;
    if (Change->Kind == EMPTY)
    {
        memset(Disks[Target].Parts, 0, sizeof(Disks[Target].Parts));
        UpdateVolumes(Target);
    }
    if (Change->Kind == EXTENDED)
        AddExtended();
    RESCAN();
    if (Change->Kind == VOLUME || Change->Kind == LETTER)
        SELECT(Volume, Target == 1 ? L"3" : L"4");
    else
        SELECT(Disk, Target == 1 ? L"1" : L"2");
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == Target);
    Disks[Target].Writes = 0;
}

static EXIT_CODE RunChange(const CHANGE *Change)
{
    return Run(Change->Routine, Change->Words[0], Change->Words[1], Change->Words[2], Change->Words[3], NULL);
}

/* Whatever request it is before which the disk is replaced, the new disk is never changed */
static void TestReplacedDisk(void)
{
    ULONG Index, Moment, Refused, Late;

    for (Index = 0; Index < ARRAYSIZE(AllChanges); Index++)
    {
        const CHANGE *Change = &AllChanges[Index];

        Prepare(Change);
        HOST_CHECK_MSG(RunChange(Change) == EXIT_SUCCESS && TargetChanges(), "change %u does not work", Index);

        for (Twin = FALSE; Twin <= TRUE; Twin++)
        {
            /* Between the selection and the command */
            Prepare(Change);
            SwapDisk();
            HOST_CHECK_MSG(RunChange(Change) == FOCUS_FAILURE, "change %u took another disk (twin %d)", Index, Twin);
            HOST_CHECK_MSG(WasSaid(IDS_TARGET_CHANGED) && !WasSaid(IDS_CHANGE_PARTIAL), "change %u did not say it", Index);
            HOST_CHECK_MSG(!TargetChanges() && Selected(NONE, NONE, NONE), "change %u, twin %d", Index, Twin);
            NothingToHit("replaced disk");

            /* During the command */
            for (Moment = 1, Refused = Late = 0; ; Moment++)
            {
                Prepare(Change);
                Event = SwapDisk;
                EventOnlyAtOpen = FALSE;
                EventStep = Moment;
                if (RunChange(Change) == FOCUS_FAILURE)
                {
                    Refused++;
                    HOST_CHECK_MSG(Selected(NONE, NONE, NONE), "change %u, request %u: still selected", Index, Moment);
                }
                EventStep = 0;
                if (!Happened)
                    break;

                /*
                 * The mount manager takes a letter by its name alone. So the new disk loses it if it comes, and gets the
                 * same letter and volume number, during the very last check. That is the only request where it can happen.
                 */
                if (Change->Kind == LETTER && TargetChanges() && !Late++)
                {
                    HOST_CHECK(!Disks[Target].Writes && !Disks[Target].Wipes && !Disks[Target].Dismounts);
                    continue;
                }
                HOST_CHECK_MSG(!TargetChanges(), "change %u, request %u, twin %d: the new disk was changed", Index, Moment, Twin);
            }
            HOST_CHECK_MSG(Refused, "change %u never noticed it", Index);
        }
    }
}

/* The same partitions with the same numbers, types and names. The flag that asks for a write does not count. */
static BOOL SameParts(const PARTITION_INFORMATION_EX *Old, const PARTITION_INFORMATION_EX *New, ULONG Count)
{
    for (; Count; Count--, Old++, New++)
    {
        if (!Old->PartitionLength.QuadPart && !New->PartitionLength.QuadPart)
            continue;
        if (Old->StartingOffset.QuadPart != New->StartingOffset.QuadPart || Old->PartitionNumber != New->PartitionNumber ||
            Old->PartitionLength.QuadPart != New->PartitionLength.QuadPart || memcmp(&Old->Gpt, &New->Gpt, sizeof(Old->Gpt)))
            return FALSE;
    }
    return TRUE;
}

/* One request fails: the command says so or has done its work, and no later command writes what was given up */
static void TestFailedRequest(void)
{
    PARTITION_INFORMATION_EX Before[PARTS];
    ULONG Index, Moment, Writes;
    EXIT_CODE Result;

    for (Index = 0; Index < ARRAYSIZE(AllChanges); Index++)
    {
        const CHANGE *Change = &AllChanges[Index];

        for (Moment = 1; ; Moment++)
        {
            Prepare(Change);
            Event = FailOnce;
            EventOnlyAtOpen = FALSE;
            EventStep = Moment;
            Result = RunChange(Change);
            EventStep = 0;
            if (!Happened)
                break;
            HOST_CHECK_MSG(Result == EXIT_SUCCESS || Selected(NONE, NONE, NONE), "change %u, request %u", Index, Moment);
            HOST_CHECK_MSG(Result != EXIT_SUCCESS || TargetChanges(), "change %u, request %u: nothing done", Index, Moment);
            if (Result == EXIT_SUCCESS || Change->Kind == EMPTY || Disks[Target].Style == PARTITION_STYLE_RAW)
                continue;
            HOST_CHECK_MSG(WasSaid(IDS_TARGET_CHANGED) || WasSaid(IDS_CHANGE_PARTIAL) || WasSaid(IDS_VOLUME_PARTIAL) ||
                           WasSaid(IDS_PROTECTION_UNKNOWN) ||
                           (Change->Routine == shrink_main && !Changes() &&
                            (WasSaid(IDS_RESIZE_INVALID_PARAMETER) || WasSaid(IDS_SHRINK_FS_NOT_SUPPORTED) ||
                             WasSaid(IDS_SHRINK_TOO_BIG))),
                           "change %u, request %u: not said", Index, Moment);

            /* Another change on the same disk leaves every partition as it is now */
            memcpy(Before, Disks[Target].Parts, sizeof(Before));
            Writes = Disks[Target].Writes;
            if (SELECT(Disk, Target == 1 ? L"1" : L"2") != EXIT_SUCCESS)
                continue;
            if (Target == 1)
                Run(UniqueIdDisk, L"uniqueid", L"disk", L"id=0BADCAFE", NULL);
            else
                Run(UniqueIdDisk, L"uniqueid", L"disk", L"id=0BADCAFE-1234-1234-1234-123456789012", NULL);
            HOST_CHECK_MSG(Disks[Target].Writes == Writes + 1, "change %u, request %u: no second change", Index, Moment);
            HOST_CHECK_MSG(SameParts(Before, Disks[Target].Parts, PARTS),
                           "change %u, request %u: a later command finished it", Index, Moment);
        }
        HOST_CHECK(Moment > 2);
    }
}

/* The same, without a rescan between the commands */
static void TestGivenUp(void)
{
    PARTITION_INFORMATION_EX Before[PARTS];

    /* The disk can't be opened to write, or does not take the table. Partition A must survive a change to B. */
    for (WriteFails = FALSE; ; WriteFails = TRUE)
    {
        BOOL Writing = WriteFails;

        Reset();
        AddPart(2, 1, 51, 20, 0);
        UpdateVolumes(2);
        RESCAN();
        memcpy(Before, Disks[2].Parts, sizeof(Before));
        SELECT(Disk, L"2");
        SELECT(Partition, L"1");
        Event = FailOnce;
        EventOnlyAtOpen = TRUE;
        EventStep = Writing ? 0 : 4;    /* The first three are for the protected devices and the volume that is dismounted */
        WriteFails = Writing;
        HOST_CHECK(DELETE_PARTITION() == FOCUS_FAILURE && Selected(NONE, NONE, NONE) && !Disks[2].Writes);
        WriteFails = FALSE;
        EventStep = 0;
        NothingToHit("delete that failed");
        SELECT(Disk, L"2");
        SELECT(Partition, L"2");
        HOST_CHECK(Selected(2, 51, VolumeAt(2, 51)));
        HOST_CHECK(Run(gpt_main, L"gpt", L"attributes=1", NULL) == EXIT_SUCCESS);
        HOST_CHECK(Disks[2].Writes == 1 && Disks[2].Parts[1].Gpt.Attributes == 1);
        HOST_CHECK(SameParts(Before, Disks[2].Parts, 1));
        if (Writing)
            break;
    }

    /* A clean that could not start does not make create set up a new, empty table */
    Victim();
    SELECT(Disk, L"1");
    WriteFails = TRUE;
    HOST_CHECK(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CHANGE_PARTIAL) && Selected(NONE, NONE, NONE));
    WriteFails = FALSE;
    SELECT(Disk, L"1");
    HOST_CHECK(Run(CreatePrimaryPartition, L"create", L"partition", L"primary", L"size=10", NULL) == EXIT_SUCCESS);
    HOST_CHECK(Disks[1].Writes == 1 && PartWithNumber(1, 1) && PartWithNumber(1, 2) && PartWithNumber(1, 3));

    /* The first part of the disk is erased and the last one is not */
    Victim();
    SELECT(Disk, L"1");
    WritesLeft = 1;
    HOST_CHECK(CLEAN() == FOCUS_FAILURE && Disks[1].Wipes == 1);
    HOST_CHECK(WasSaid(IDS_CHANGE_PARTIAL) && Selected(NONE, NONE, NONE));

    /* The disk takes a part of the table */
    Victim();
    SELECT(Disk, L"1");
    WriteStops = TRUE;
    HOST_CHECK(Run(CreatePrimaryPartition, L"create", L"partition", L"primary", L"size=10", NULL) == FOCUS_FAILURE);
    HOST_CHECK(WasSaid(IDS_CHANGE_PARTIAL) && Selected(NONE, NONE, NONE));

    /* The table is written, but the system makes no device for the new partition */
    Victim();
    SELECT(Disk, L"2");
    NoNewDevices = TRUE;
    HOST_CHECK(Run(CreatePrimaryPartition, L"create", L"partition", L"primary", L"size=10", NULL) == FOCUS_FAILURE);
    HOST_CHECK(Disks[2].Writes == 1 && WasSaid(IDS_CHANGE_PARTIAL) && Selected(NONE, NONE, NONE));

    /* Commands that refuse before they start: nothing stays selected for a format */
    Victim();
    Run(DeletePartition, L"delete", L"partition", L"wrong", NULL);
    HOST_CHECK(!Changes() && Selected(NONE, NONE, NONE));
    NothingToHit("delete that refused");
}

/* Another program changes the table, or the signature, of the disk that stays */
static void TestChangedTable(void)
{
    ULONG Index, State;

    for (Index = 0; Index < ARRAYSIZE(AllChanges); Index++)
    {
        const CHANGE *Change = &AllChanges[Index];

        for (State = 0; State < 3; State++)
        {
            if (State == 2 && Change->Kind == EMPTY)
                continue;
            Prepare(Change);
            if (State == 0)
                Disks[Target].Signature = Disks[Target].DiskId.Data1 = 0x66666666;
            else if (State == 1)
                AddPart(Target, 7, 180, 5, 7);
            else
                Disks[Target].Parts[0].PartitionLength.QuadPart -= MB;
            HOST_CHECK_MSG(RunChange(Change) == FOCUS_FAILURE && !TargetChanges() && WasSaid(IDS_TARGET_CHANGED) &&
                           Selected(NONE, NONE, NONE), "change %u, state %u", Index, State);
        }
    }
}

/* Letter E moves from the selected volume 3 to volume 1 */
static BOOL MoveLetter(void)
{
    Happened = TRUE;
    Volumes[3].Letter = 0;
    Volumes[1].Letter = L'E';
    return FALSE;
}

static void TestMovedLetter(void)
{
    ULONG Index, Moment;

    for (Index = 0; Index < ARRAYSIZE(AllChanges); Index++)
    {
        if (AllChanges[Index].Kind != LETTER)
            continue;
        for (Moment = 0; ; Moment++)
        {
            Prepare(&AllChanges[Index]);
            Event = MoveLetter;
            EventOnlyAtOpen = FALSE;
            EventStep = Moment;
            if (!Moment)
                MoveLetter();
            RunChange(&AllChanges[Index]);
            EventStep = 0;
            if (!Happened)
                break;
            HOST_CHECK_MSG(Volumes[1].Letter == L'E' && !Volumes[1].Letters, "change %u, request %u took the letter", Index, Moment);
            HOST_CHECK(Moment || (WasSaid(IDS_TARGET_CHANGED) && Selected(NONE, NONE, NONE)));
        }
        HOST_CHECK(Moment > 1);
    }
}

/* Selects the partition of disk 2 that starts there */
static void SelectStart(int Start)
{
    WCHAR Number[2] = L"1";

    SELECT(Disk, L"2");
    for (; Number[0] <= L'8' && !Selected(2, Start, VolumeAt(2, Start)); Number[0]++)
        SELECT(Partition, Number);
    HOST_CHECK(Selected(2, Start, VolumeAt(2, Start)));
}

static BOOL IsPart(ULONG Slot, LONGLONG Start, PCWSTR Name)
{
    PARTITION_INFORMATION_EX *Part = &Disks[2].Parts[Slot];

    return Part->StartingOffset.QuadPart == Start * MB && Part->PartitionNumber == Slot + 1 && !wcscmp(Part->Gpt.Name, Name) &&
           Part->Gpt.PartitionId.Data1 == 0xA000 + 2 * 16 + Slot;
}

/* A, B and C have names. The ones that stay keep them, and their numbers and places in the table. */
static void TestGptSurvivors(void)
{
    int Rescan, Devices;

    for (Rescan = 0; Rescan < 2; Rescan++)
    {
        for (Devices = 0; Devices < 2; Devices++)
        {
            Reset();
            AddPart(2, 1, 51, 20, 0);
            AddPart(2, 2, 71, 20, 0);
            UpdateVolumes(2);
            RESCAN();
            NoNewDevices = Devices;

            SelectStart(1);
            HOST_CHECK(DELETE_PARTITION() == EXIT_SUCCESS && LastDismount == 1);
            HOST_CHECK(!Disks[2].Parts[0].PartitionLength.QuadPart && IsPart(1, 51, L"Name 1") && IsPart(2, 71, L"Name 2"));
            if (Rescan)
                RESCAN();

            SelectStart(71);
            HOST_CHECK(DELETE_PARTITION() == EXIT_SUCCESS && LastDismount == 71);
            HOST_CHECK(IsPart(1, 51, L"Name 1") && !Disks[2].Parts[2].PartitionLength.QuadPart);
            if (Rescan)
                RESCAN();

            SelectStart(51);
            HOST_CHECK(DELETE_PARTITION() == EXIT_SUCCESS && LastDismount == 51);
            HOST_CHECK(Disks[2].Writes == 3 && Disks[2].Dismounts == 3 && !PartWithNumber(2, 1) && !PartWithNumber(2, 2));
        }
    }

    /* A new partition takes the free number, and the others stay */
    Reset();
    AddPart(2, 1, 51, 20, 0);
    AddPart(2, 2, 71, 20, 0);
    UpdateVolumes(2);
    RESCAN();
    SelectStart(51);
    DELETE_PARTITION();
    HOST_CHECK(Run(CreatePrimaryPartition, L"create", L"partition", L"primary", L"size=10", NULL) == EXIT_SUCCESS);
    HOST_CHECK(IsPart(0, 1, L"Name 0") && IsPart(2, 71, L"Name 2"));
    HOST_CHECK(Disks[2].Parts[1].PartitionNumber == 2 && Disks[2].Parts[1].PartitionLength.QuadPart == 10 * MB);
    FORMAT();
    HOST_CHECK(Changes() == 3 && !Volumes[VolumeAt(2, 1)].Formats && !Volumes[VolumeAt(2, 71)].Formats);
}

static EXIT_CODE Script(PCWSTR Line)
{
    WCHAR Buffer[64];

    StringCchCopyW(Buffer, ARRAYSIZE(Buffer), Line);
    MessageCount = 0;
    return InterpretScript(Buffer);
}

/* A wrong word stops a script. With noerr it goes on with nothing selected. */
static void TestWrongWord(void)
{
    static const PCWSTR Lines[] =
    {
        L"select diks 2", L"selekt disk 2", L"select 2", L"create partitoin primary", L"attach vdisc", L"clean2", L"convert gtp"
    };
    WCHAR Line[64];
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Lines); Index++)
    {
        Victim();
        HOST_CHECK(Script(L"select disk 1") == EXIT_SUCCESS && Selected(1, NONE, NONE));
        HOST_CHECK_MSG(Script(Lines[Index]) == FOCUS_FAILURE && WasSaid(IDS_UNKNOWN_COMMAND), "line %u", Index);
        HOST_CHECK(Selected(NONE, NONE, NONE) && VdisksForgotten == 1);
        NothingToHit("wrong word");

        Victim();
        StringCchPrintfW(Line, ARRAYSIZE(Line), L"%ls noerr", Lines[Index]);
        HOST_CHECK(Script(Line) == EXIT_SUCCESS && Selected(NONE, NONE, NONE) && VdisksForgotten == 1);
        HOST_CHECK(Script(L"clean") == FOCUS_FAILURE && !Changes());
    }

    /* A command that fails with noerr does not leave its target either */
    Victim();
    HOST_CHECK(Script(L"select disk 9 noerr") != EXIT_EXIT && Selected(NONE, NONE, NONE));
    Victim();
    HOST_CHECK(Script(L"select") == EXIT_SUCCESS && Selected(0, 51, 1) && !VdisksForgotten);
}

/* Format and clean refuse the volume with the running system and the one that starts it, and their disks */
static void TestSystemVolumes(void)
{
    /* On a partition of an MBR and of a GPT disk, and over two partitions */
    static const struct { int Volume; PCWSTR VolumeText, Disk; } Cases[] = { { 3, L"3", L"1" }, { 4, L"4", L"2" }, { 5, L"5", L"3" } };
    ULONG Index, Kind;

    for (Index = 0; Index < ARRAYSIZE(Cases); Index++)
    {
        /* Bit 0: the volume of the running system, otherwise the one of the boot loader. Bit 1: it has no
         * letter. Bit 2: the volume list does not have it. */
        for (Kind = 0; Kind < 8; Kind++)
        {
            Reset();
            *(Kind & 1 ? &BootVolume : &SystemVolume) = Cases[Index].Volume;
            if (Kind & 1)
                SystemVolume = 0;
            if (!(Kind & 2))
                Volumes[Cases[Index].Volume].Letter = L'S';
            RESCAN();
            if (!(Kind & 4))
            {
                SELECT(Volume, Cases[Index].VolumeText);
                HOST_CHECK(CurrentVolume != NULL);
                HOST_CHECK_MSG(FORMAT() == FOCUS_FAILURE && WasSaid(IDS_FORMAT_SYSTEM) && !Changes(), "format %u %u", Index, Kind);
                HOST_CHECK(Selected(NONE, NONE, NONE));
                if (Index < 2)
                {
                    SELECT(Volume, Cases[Index].VolumeText);
                    HOST_CHECK_MSG(DELETE_PARTITION() == FOCUS_FAILURE && !Changes(), "delete %u %u", Index, Kind);
                    HOST_CHECK(Selected(NONE, NONE, NONE));
                }
            }
            else
            {
                DestroyVolumeList();
                InitializeListHead(&VolumeListHead);
            }
            SELECT(Disk, Cases[Index].Disk);
            HOST_CHECK_MSG(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CLEAN_SYSTEM) && !Changes(), "clean %u %u", Index, Kind);
            HOST_CHECK(Selected(NONE, NONE, NONE) && !Disks[1].Dismounts && !Disks[2].Dismounts && !Disks[3].Dismounts);
        }
    }

    /* A system or boot volume over two disks: neither of them is cleaned */
    for (Index = 0; Index < 4; Index++)
    {
        Reset();
        Volumes[5].Extent[1].DiskNumber = 2;
        SystemVolume = Index & 1 ? 0 : 5;
        BootVolume = Index & 1 ? 5 : 0;
        RESCAN();
        SELECT(Disk, Index & 2 ? L"3" : L"2");
        HOST_CHECK_MSG(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CLEAN_SYSTEM) && !Changes(), "clean over two disks %u", Index);
        HOST_CHECK(Selected(NONE, NONE, NONE) && !Disks[2].Dismounts && !Disks[3].Dismounts);
    }

    /* Volume number 20 is not volume number 2 */
    Reset();
    SystemVolume = 2;
    Volumes[3].Device = 20;
    RESCAN();
    SELECT(Volume, L"3");
    HOST_CHECK(FORMAT() == EXIT_SUCCESS && Volumes[3].Formats == 1);
}

/* When the running system does not say where it is, nothing that destroys data is done, on no disk */
static void TestUnknownProtection(void)
{
    static const CHANGE Destroying[] =
    {
        { clean_main, 1, WHOLE, { L"clean" } },
        { clean_main, 2, WHOLE, { L"clean" } },
        { ConvertGPT, 1, EMPTY, { L"convert", L"gpt" } },
        { ConvertMBR, 2, EMPTY, { L"convert", L"mbr" } },
        { format_main, 1, VOLUME, { L"format", L"fs=ntfs", L"quick" } },
        { DeletePartition, 1, VOLUME, { L"delete", L"partition", L"override" } },
        { assign_main, 1, LETTER, { L"assign", L"letter=Q" } },
        { remove_main, 1, LETTER, { L"remove" } }
    };
    ULONG Index, Case;

    for (Index = 0; Index < ARRAYSIZE(Destroying); Index++)
    {
        for (Case = 0; Case < 2; Case++)
        {
            Prepare(&Destroying[Index]);
            BootVolume = 0;
            SystemVolume = 0;
            if (Case)
                NoExtents = 1;
            else
                RootFails = TRUE;
            HOST_CHECK_MSG(RunChange(&Destroying[Index]) == FOCUS_FAILURE && WasSaid(IDS_PROTECTION_UNKNOWN),
                           "change %u, case %u was not refused", Index, Case);
            HOST_CHECK_MSG(!TargetChanges() && !Changes() && Selected(NONE, NONE, NONE), "change %u, case %u", Index, Case);
        }

        /* A RAM disk without a boot partition, as in setup, and a system on another disk leave it to the person */
        for (Case = 0; Case < 2; Case++)
        {
            Prepare(&Destroying[Index]);
            BootVolume = SystemVolume = Case ? 0 : NONE;
            HOST_CHECK_MSG(RunChange(&Destroying[Index]) == EXIT_SUCCESS && TargetChanges(), "change %u, allowed %u", Index, Case);
        }
    }
}

/*
 * The disk with the boot loader came late, and no name leads to it. A disk without anything to start from is still
 * another one; a disk that can be it, or that does not say what it has, is refused.
 */
static void TestUnknownLoader(void)
{
    static const CHANGE Destroying[] =
    {
        { clean_main, 1, WHOLE, { L"clean" } },
        { clean_main, 2, WHOLE, { L"clean" } },
        { format_main, 1, VOLUME, { L"format", L"fs=ntfs", L"quick" } },
        { DeletePartition, 2, VOLUME, { L"delete", L"partition", L"override" } },
        { assign_main, 1, LETTER, { L"assign", L"letter=Q" } },
        { remove_main, 1, LETTER, { L"remove" } },
        { ConvertGPT, 1, EMPTY, { L"convert", L"gpt" } }
    };
    ULONG Index, Case, Content;

    for (Index = 0; Index < ARRAYSIZE(Destroying); Index++)
    {
        for (Case = 0; Case < 6; Case++)
        {
            for (Content = 0; Content < 8; Content++)
            {
                BOOL Plausible = Content != 0;
                BOOL Gpt = Destroying[Index].Disk == 2;

                if (Destroying[Index].Kind == EMPTY && Content)
                    break;
                if (Gpt && Content == 2)
                    continue;
                Prepare(&Destroying[Index]);
                BootVolume = SystemVolume = 0;
                switch (Case)
                {
                    case 0: LateLoader = OldRegistry = TRUE; break;     /* The first start of a system on two disks */
                    case 1: LateLoader = TRUE; break;                   /* The value is from an earlier start */
                    case 2: RegistryFails = TRUE; break;
                    case 3: SystemVolume = NONE; break;
                    case 4: OtherSystemVolume = 1; break;
                    case 5: SystemVolume = 1; NoExtents = 2; break;
                }
                if (Content == 1 || Content == 2)
                {
                    /* Prepare selected from a list that was read before this */
                    if (Gpt)
                        Disks[2].Parts[0].Gpt.PartitionType = PARTITION_SYSTEM_GUID;
                    else if (Content == 1)
                        Disks[1].Parts[0].Mbr.BootIndicator = TRUE;
                    else
                        Disks[1].Parts[0].Mbr.PartitionType = 0xEF;
                    RESCAN();
                    if (Destroying[Index].Kind == WHOLE)
                        SELECT(Disk, Gpt ? L"2" : L"1");
                    else
                        SELECT(Volume, Gpt ? L"4" : L"3");
                    Disks[Target].Writes = 0;
                }
                if (Content == 3 || Content == 4)
                    BootFile = Content == 3 ? L"bootmgr" : L"EFI";
                if (Content == 5)
                    NoFile = STATUS_IO_DEVICE_ERROR;
                if (Content == 7)
                {
                    /* The loader is there, and nobody can see it */
                    BootFile = L"EFI";
                    NoPartitionLink = 1 << Target;
                }
                if (Content == 6)
                    NoLayout = 1 << Target;

                MessageCount = 0;
                if (Plausible)
                {
                    HOST_CHECK_MSG(RunChange(&Destroying[Index]) == FOCUS_FAILURE && WasSaid(IDS_LOADER_UNKNOWN) &&
                                   !TargetChanges() && !Changes() && Selected(NONE, NONE, NONE),
                                   "change %u, case %u, content %u was not refused", Index, Case, Content);
                }
                else
                {
                    HOST_CHECK_MSG(RunChange(&Destroying[Index]) == EXIT_SUCCESS && TargetChanges(),
                                   "change %u, case %u was refused", Index, Case);
                }
                HOST_CHECK(!OpenHandles());
            }
        }

        /* The name of the loader finds the disk without the value. Then the content of another disk says nothing. */
        Prepare(&Destroying[Index]);
        BootVolume = SystemVolume = 0;
        OldRegistry = TRUE;
        BootFile = L"EFI";
        HOST_CHECK_MSG(RunChange(&Destroying[Index]) == EXIT_SUCCESS && TargetChanges(), "change %u, known loader", Index);
    }

    /* And it protects its own disk, when the system is on another one */
    Reset();
    BootVolume = 2;
    SystemVolume = 0;
    OldRegistry = TRUE;
    RESCAN();
    SELECT(Disk, L"0");
    HOST_CHECK(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CLEAN_SYSTEM) && !Changes());
}

/* A list that misses a volume is not a finished scan */
static void TestPartialVolumeList(void)
{
    ULONG Case;

    for (Case = 0; Case < 4; Case++)
    {
        Reset();
        if (Case == 3)
            NoDosDevice = TRUE;
        else
            ListStops = Case;
        MessageCount = 0;
        if (Case)
            HOST_CHECK_MSG(RESCAN() == FOCUS_FAILURE && WasSaid(IDS_VOLUME_LIST_PARTIAL) && !WasSaid(IDS_RESCAN_END),
                           "partial list %u", Case);
        else
            HOST_CHECK(RESCAN() == EXIT_SUCCESS && !WasSaid(IDS_VOLUME_LIST_PARTIAL) && WasSaid(IDS_RESCAN_END));
    }
}

/* A mount point is not supported. That is no reason to take the drive letter instead. */
static void TestMountPoint(void)
{
    static const CHANGE Commands[] =
    {
        { assign_main, 1, LETTER, { L"assign", L"mount=C:\\data" } },
        { assign_main, 1, VOLUME, { L"assign", L"mount=C:\\data" } },
        { remove_main, 1, LETTER, { L"remove", L"mount=C:\\data" } }
    };
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Commands); Index++)
    {
        WCHAR Letter;

        Prepare(&Commands[Index]);
        Letter = Volumes[3].Letter;
        HOST_CHECK_MSG(RunChange(&Commands[Index]) != EXIT_SUCCESS && Selected(NONE, NONE, NONE), "mount point %u", Index);
        HOST_CHECK_MSG(Volumes[3].Letter == Letter && !Changes(), "mount point %u changed a letter", Index);
    }
}

/* The disk that setup installs on: an active or an EFI partition there is not the one that started setup */
static void TestSetupTarget(void)
{
    Reset();
    Disks[1].Parts[0].Mbr.BootIndicator = TRUE;
    Disks[2].Parts[0].Gpt.PartitionType = PARTITION_SYSTEM_GUID;
    RESCAN();
    SELECT(Volume, L"2");
    HOST_CHECK(FORMAT() == EXIT_SUCCESS && Volumes[2].Formats == 1);
    SELECT(Disk, L"1");
    HOST_CHECK(CLEAN() == EXIT_SUCCESS && Disks[1].Style == PARTITION_STYLE_RAW);
    SELECT(Disk, L"2");
    HOST_CHECK(CLEAN() == EXIT_SUCCESS && Disks[2].Style == PARTITION_STYLE_RAW);
}

/* A table that cannot be read, each time, or that the first sector contradicts: only clean goes on, and says what it checked */
static void TestUnknownTable(void)
{
    ULONG Index, Case;

    for (Index = 0; Index < ARRAYSIZE(AllChanges); Index++)
    {
        const CHANGE *Change = &AllChanges[Index];
        ULONG *Flag;

        for (Case = 0; Case < 4; Case++)
        {
            Flag = Case & 1 ? &HiddenLayout : &NoLayout;
            Prepare(Change);

            /* An empty disk has nothing in its first sector to contradict */
            if (Case & 1 && Change->Kind == EMPTY)
                continue;
            *Flag = 1 << Target;
            if (Case & 2)
            {
                RESCAN();
                if (Change->Kind == VOLUME || Change->Kind == LETTER)
                    SELECT(Volume, Target == 1 ? L"3" : L"4");
                else
                    SELECT(Disk, Target == 1 ? L"1" : L"2");
            }
            if (Change->Routine == clean_main && Case & 2)
            {
                HOST_CHECK_MSG(CurrentDisk && !CurrentDisk->TableTrusted, "the table %u of a disk is trusted", Case);
                continue;
            }
            HOST_CHECK_MSG(RunChange(Change) != EXIT_SUCCESS, "change %u, table %u was not refused", Index, Case);

            /* No partition is listed on such a disk, so some commands only ask for one */
            HOST_CHECK_MSG(!TargetChanges() && !CurrentPartition && (Selected(NONE, NONE, NONE) || Case & 2),
                           "change %u, table %u", Index, Case);
        }
    }

    for (Index = 1; Index <= 2; Index++)
    {
        for (Case = 0; Case < 2; Case++)
        {
            /* The write makes the table readable again */
            Reset();
            *(Case ? &HiddenLayout : &NoLayout) = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            HOST_CHECK(CurrentDisk != NULL);
            RepairedByWrite = TRUE;
            HOST_CHECK_MSG(CLEAN() == EXIT_SUCCESS && WasSaid(IDS_CLEAN_DAMAGED), "damaged disk %u, table %u", Index, Case);
            HOST_CHECK(Disks[Index].Style == PARTITION_STYLE_RAW && Disks[Index].Wipes);

            /* It does not: that is no success */
            Reset();
            *(Case ? &HiddenLayout : &NoLayout) = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            if (!Case)
            {
                HOST_CHECK(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CHANGE_PARTIAL) && Selected(NONE, NONE, NONE));
            }

            /* Another damaged disk came in its place */
            Reset();
            Target = Index;
            Twin = FALSE;
            *(Case ? &HiddenLayout : &NoLayout) = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            SwapDisk();
            HOST_CHECK(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_TARGET_CHANGED) && !TargetChanges());

            /* Nothing says which disk it is, or it has the running system */
            Reset();
            Target = Index;
            *(Case ? &HiddenLayout : &NoLayout) = NoDescriptor = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            HOST_CHECK(CLEAN() != EXIT_SUCCESS && !TargetChanges() && Selected(NONE, NONE, NONE));

            /* The driver has no descriptor at all: with a good table that is enough, with a damaged one it is not */
            Reset();
            Target = Index;
            NoDescriptor = 1 << Index;
            DescriptorError = STATUS_NOT_SUPPORTED;
            *(Case ? &HiddenLayout : &NoLayout) = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            HOST_CHECK(CLEAN() != EXIT_SUCCESS && !TargetChanges() && Selected(NONE, NONE, NONE));
            NoLayout = HiddenLayout = 0;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            HOST_CHECK(CLEAN() == EXIT_SUCCESS && TargetChanges());
            Reset();
            Target = Index;
            BootVolume = SystemVolume = Index == 1 ? 2 : 4;
            *(Case ? &HiddenLayout : &NoLayout) = 1 << Index;
            RESCAN();
            SELECT(Disk, Index == 1 ? L"1" : L"2");
            HOST_CHECK(CLEAN() == FOCUS_FAILURE && WasSaid(IDS_CLEAN_SYSTEM) && !TargetChanges());
        }
    }

    /* An empty disk has a table that says so: no warning */
    Reset();
    Disks[1].Style = PARTITION_STYLE_RAW;
    memset(Disks[1].Parts, 0, sizeof(Disks[1].Parts));
    UpdateVolumes(1);
    RESCAN();
    SELECT(Disk, L"1");
    HOST_CHECK(CLEAN() == EXIT_SUCCESS && !WasSaid(IDS_CLEAN_DAMAGED));
}

static void SwapAfterShrink(void)
{
    SwapDisk();
}

static void MoveAfterShrink(void)
{
    Happened = TRUE;
    Disks[1].Parts[1].PartitionLength.QuadPart -= 5 * MB;
}

static void HideAfterShrink(void)
{
    Happened = TRUE;
    NoLayout = 2;
}

/* The file system of a volume is smaller, and then its disk is another one: the partition table there is not written */
static void TestReplacedWhileShrinking(void)
{
    static const CHANGE Change = { shrink_main, 1, VOLUME, { L"shrink", L"desired=10" } };

    for (Twin = FALSE; Twin <= TRUE; Twin++)
    {
        Prepare(&Change);
        AfterShrink = SwapAfterShrink;
        HOST_CHECK(RunChange(&Change) == FOCUS_FAILURE && WasSaid(IDS_VOLUME_PARTIAL) && !WasSaid(IDS_TARGET_CHANGED));
        HOST_CHECK(Happened && !TargetChanges() && Selected(NONE, NONE, NONE));
        HOST_CHECK(Disks[1].Parts[1].PartitionLength.QuadPart == 40 * MB);
    }

    /* The same disk, but the partition is not the one that was measured */
    Prepare(&Change);
    AfterShrink = MoveAfterShrink;
    HOST_CHECK(RunChange(&Change) == FOCUS_FAILURE && WasSaid(IDS_VOLUME_PARTIAL) && !Disks[1].Writes);
    HOST_CHECK(Happened && Disks[1].Parts[1].PartitionLength.QuadPart == 35 * MB);

    /* The volume answers as before, but the disk does not show its table any more */
    Prepare(&Change);
    AfterShrink = HideAfterShrink;
    HOST_CHECK(RunChange(&Change) == FOCUS_FAILURE && WasSaid(IDS_VOLUME_PARTIAL) && !Disks[1].Writes);
    HOST_CHECK(Happened && Selected(NONE, NONE, NONE) && Disks[1].Parts[1].PartitionLength.QuadPart == 40 * MB);
}

/* The library checks the disk that it is given, and the one that it opens by itself */
static void TestResizeLibrary(void)
{
    UNICODE_STRING Path, DiskName;
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Iosb;
    HANDLE Disk;

    Reset();
    RtlInitUnicodeString(&Path, L"\\Device\\HarddiskVolume3");
    RtlInitUnicodeString(&DiskName, L"\\Device\\Harddisk0\\Partition0");
    InitializeObjectAttributes(&Attributes, &DiskName, 0, NULL, NULL);
    HOST_CHECK(NT_SUCCESS(NtOpenFile(&Disk, GENERIC_READ | GENERIC_WRITE, &Attributes, &Iosb, FILE_SHARE_READ, 0)));
    HOST_CHECK(VolResizeShrinkOnDisk(&Path, Disk, 10 * MB, NULL, NULL) == STATUS_WRONG_VOLUME && !Changes());
    HOST_CHECK(VolResizeExtendOnDisk(&Path, Disk, 10 * MB, TRUE) == STATUS_WRONG_VOLUME && !Changes());
    HOST_CHECK(VolResizeExtendOnDisk(&Path, Disk, 0, TRUE) == STATUS_WRONG_VOLUME && !Changes());
    NtClose(Disk);

    NoLayout = 2;
    HOST_CHECK(!NT_SUCCESS(VolResizeShrink(&Path, 10 * MB, NULL, NULL)) && !Changes());
    HOST_CHECK(!NT_SUCCESS(VolResizeExtend(&Path, 10 * MB, TRUE)) && !Changes());
    NoLayout = 0;
    Target = 1;
    Twin = TRUE;
    AfterShrink = SwapAfterShrink;
    HOST_CHECK(!NT_SUCCESS(VolResizeShrink(&Path, 10 * MB, NULL, NULL)) && !TargetChanges());

    Reset();
    HOST_CHECK(NT_SUCCESS(VolResizeShrink(&Path, 10 * MB, NULL, NULL)));
    HOST_CHECK(Disks[1].Writes == 1 && Disks[1].Parts[1].PartitionLength.QuadPart == 30 * MB);
    HOST_CHECK(NT_SUCCESS(VolResizeExtend(&Path, 10 * MB, TRUE)));
    HOST_CHECK(Disks[1].Writes == 2 && Disks[1].Parts[1].PartitionLength.QuadPart == 40 * MB && !OpenHandles());
}

int main(void)
{
    HostUseProcessorBlock(&Teb);
    TestSelect();
    TestSelectSystem();
    TestCreate();
    TestDelete();
    TestWholeDisk();
    TestNewLists();
    TestUncertain();
    TestReplacedDisk();
    TestFailedRequest();
    TestGivenUp();
    TestChangedTable();
    TestMovedLetter();
    TestGptSurvivors();
    TestWrongWord();
    TestSystemVolumes();
    TestUnknownProtection();
    TestUnknownLoader();
    TestPartialVolumeList();
    TestSetupTarget();
    TestMountPoint();
    TestUnknownTable();
    TestReplacedWhileShrinking();
    TestResizeLibrary();
    return HOST_CHECK_DONE();
}
