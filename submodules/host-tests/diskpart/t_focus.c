/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that no diskpart command can change a disk, partition or volume that is not the selected one
 * COPYRIGHT:   Copyright 2027 LiberNT
 *
 * The commands and the lists are the real ones. The disks and the volumes below them are not.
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
#define DISK_HANDLE 0x100
#define VOLUME_HANDLE 0x200
#define OTHER_HANDLE 0x300
#define NONE (-1)

static PEB Peb;
static TEB Teb = { .NtTib.Self = &Teb.NtTib, .ProcessEnvironmentBlock = &Peb };
VOID HostUseProcessorBlock(PVOID Block);

/* THE MACHINE ****************************************************************/

typedef struct _FAKE_DISK
{
    PARTITION_STYLE Style;
    PARTITION_INFORMATION_EX Parts[PARTS];
    ULONG Writes, Wipes;
} FAKE_DISK;

typedef struct _FAKE_VOLUME
{
    BOOL Present;
    ULONG Id;
    ULONG Extents;
    DISK_EXTENT Extent[2];
    WCHAR Letter;
    ULONG Formats, Resizes;
} FAKE_VOLUME;

static FAKE_DISK Disks[DISKS];
static FAKE_VOLUME Volumes[VOLUMES];
static ULONG DiskCount, NextVolumeId;
static int SystemVolume, OtherSystemVolume;
static BOOL WriteFails, FormatFails, NoNewVolumes;
static DWORD LastError;
static UINT Messages[64];
static ULONG MessageCount;

static BOOL IsVolumePartition(const FAKE_DISK *Disk, const PARTITION_INFORMATION_EX *Part)
{
    if (!Part->PartitionLength.QuadPart)
        return FALSE;
    if (Disk->Style == PARTITION_STYLE_MBR)
        return Part->Mbr.PartitionType && Part->Mbr.PartitionType != 0x42 && !IsContainerPartition(Part->Mbr.PartitionType);
    return !IsEqualGUID(&Part->Gpt.PartitionType, &PARTITION_MSFT_RESERVED_GUID);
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
                Disk->Parts[Part].StartingOffset.QuadPart == Volumes[Index].Extent[0].StartingOffset.QuadPart)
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
        Volumes[Free].Present = TRUE;
        Volumes[Free].Id = NextVolumeId++;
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
        Part->Gpt.PartitionType = PARTITION_BASIC_DATA_GUID;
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
UINT WINAPI GetSystemDirectoryW(PWSTR Buffer, UINT Size) { wcscpy(Buffer, L"Z:\\Windows"); return 10; }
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

    if (wcsncmp(*Text, Prefix, Length))
        return FALSE;
    *Number = wcstoul(*Text + Length, (PWSTR *)Text, 10);
    return TRUE;
}

NTSTATUS NTAPI
NtOpenFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes, PIO_STATUS_BLOCK Iosb, ULONG Share, ULONG Options)
{
    PCWSTR Name = Attributes->ObjectName->Buffer;
    ULONG Number, Part;

    if (ReadNumber(&Name, L"\\Device\\HarddiskVolume", &Number))
    {
        if (*Name)
            return STATUS_UNRECOGNIZED_VOLUME;
        *Handle = UlongToHandle(VOLUME_HANDLE + Number);
        return STATUS_SUCCESS;
    }
    if (!ReadNumber(&Name, L"\\Device\\Harddisk", &Number) || !ReadNumber(&Name, L"\\Partition", &Part) || Number >= DiskCount)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *Handle = UlongToHandle(Part ? OTHER_HANDLE : DISK_HANDLE + Number);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI NtClose(HANDLE Handle) { return STATUS_SUCCESS; }

NTSTATUS NTAPI
NtFsControlFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, ULONG Code, PVOID In,
                ULONG InSize, PVOID Out, ULONG OutSize)
{
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtQueryVolumeInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Size, FS_INFORMATION_CLASS Class)
{
    return STATUS_UNRECOGNIZED_VOLUME;
}

static FAKE_DISK *DiskOf(HANDLE Handle)
{
    ULONG Number = HandleToUlong(Handle) - DISK_HANDLE;

    HOST_CHECK_MSG(Number < DiskCount, "disk request on handle %x", HandleToUlong(Handle));
    return &Disks[Number];
}

NTSTATUS NTAPI
NtReadFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, PVOID Buffer, ULONG Length,
           PLARGE_INTEGER Offset, PULONG Key)
{
    FAKE_DISK *Disk = DiskOf(Handle);
    PUCHAR Sector = Buffer;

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
    if (WriteFails)
        return STATUS_IO_DEVICE_ERROR;
    DiskOf(Handle)->Wipes++;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI
NtDeviceIoControlFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK Iosb, ULONG Code,
                      PVOID In, ULONG InSize, PVOID Out, ULONG OutSize)
{
    FAKE_DISK *Disk = DiskOf(Handle);
    ULONG Number = (ULONG)(Disk - Disks), Index, Used = 0;
    PDRIVE_LAYOUT_INFORMATION_EX Layout;
    PDISK_GEOMETRY Geometry;

    if (WriteFails && (Code == IOCTL_DISK_SET_DRIVE_LAYOUT_EX || Code == IOCTL_DISK_CREATE_DISK))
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
            return STATUS_NOT_SUPPORTED;

        case IOCTL_DISK_GET_LENGTH_INFO:
            ((PGET_LENGTH_INFORMATION)Out)->Length.QuadPart = 200 * MB;
            return STATUS_SUCCESS;

        case IOCTL_DISK_GET_DRIVE_LAYOUT_EX:
            for (Index = 0; Index < PARTS; Index++)
            {
                if (Disk->Parts[Index].PartitionLength.QuadPart)
                    Used = Index + 1;
            }
            if (Disk->Style == PARTITION_STYLE_MBR)
                Used = (Used + 3) / 4 * 4;
            if (OutSize < FIELD_OFFSET(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry[Used]))
                return STATUS_BUFFER_TOO_SMALL;
            Layout = Out;
            memset(Layout, 0, OutSize);
            Layout->PartitionStyle = Disk->Style;
            Layout->PartitionCount = Used;
            if (Disk->Style == PARTITION_STYLE_GPT)
            {
                Layout->Gpt.StartingUsableOffset.QuadPart = 34 * 512;
                Layout->Gpt.UsableLength.QuadPart = 200 * MB - 67 * 512;
                Layout->Gpt.MaxPartitionCount = 128;
            }
            memcpy(Layout->PartitionEntry, Disk->Parts, Used * sizeof(Disk->Parts[0]));
            return STATUS_SUCCESS;

        case IOCTL_DISK_SET_DRIVE_LAYOUT_EX:
            Layout = In;
            HOST_CHECK(Layout->PartitionCount <= PARTS);
            Disk->Writes++;
            memset(Disk->Parts, 0, sizeof(Disk->Parts));
            for (Index = 0; Index < Layout->PartitionCount; Index++)
            {
                if (!Layout->PartitionEntry[Index].PartitionLength.QuadPart)
                    continue;
                Layout->PartitionEntry[Index].PartitionNumber = ++Used;
                Disk->Parts[Index] = Layout->PartitionEntry[Index];
            }
            UpdateVolumes(Number);
            return STATUS_SUCCESS;

        case IOCTL_DISK_CREATE_DISK:
            Disk->Style = ((PCREATE_DISK)In)->PartitionStyle;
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

static BOOL NextVolume(int From, PWSTR Name)
{
    for (; From < VOLUMES; From++)
    {
        if (Volumes[From].Present)
        {
            StringCchPrintfW(Name, MAX_PATH, L"\\\\?\\Volume{%lu-0000}\\", Volumes[From].Id);
            return TRUE;
        }
    }
    LastError = ERROR_NO_MORE_FILES;
    return FALSE;
}

static int VolumeNamed(PCWSTR Name)
{
    PCWSTR Brace = wcschr(Name, L'{');
    int Index;

    for (Index = 0; Brace && Index < VOLUMES; Index++)
    {
        if (Volumes[Index].Present && Volumes[Index].Id == wcstoul(Brace + 1, NULL, 10))
            return Index;
    }
    HOST_CHECK_MSG(FALSE, "unknown volume");
    return 0;
}

static WCHAR Found[MAX_PATH];

HANDLE WINAPI FindFirstVolumeW(PWSTR Name, DWORD Size)
{
    if (!NextVolume(0, Name))
        return INVALID_HANDLE_VALUE;
    wcscpy(Found, Name);
    return UlongToHandle(OTHER_HANDLE);
}

BOOL WINAPI FindNextVolumeW(HANDLE Handle, PWSTR Name, DWORD Size)
{
    if (!NextVolume(VolumeNamed(Found) + 1, Name))
        return FALSE;
    wcscpy(Found, Name);
    return TRUE;
}

BOOL WINAPI FindVolumeClose(HANDLE Handle) { return TRUE; }

DWORD WINAPI QueryDosDeviceW(PCWSTR Name, PWSTR Target, DWORD Size)
{
    StringCchPrintfW(Target, Size, L"\\Device\\HarddiskVolume%d", VolumeNamed(Name));
    return 1;
}

BOOL WINAPI
DeviceIoControl(HANDLE Handle, DWORD Code, LPVOID In, DWORD InSize, LPVOID Out, DWORD OutSize, LPDWORD Returned,
                LPOVERLAPPED Overlapped)
{
    FAKE_VOLUME *Volume = &Volumes[HandleToUlong(Handle) - VOLUME_HANDLE];
    PVOLUME_DISK_EXTENTS Extents = Out;

    HOST_CHECK(Code == IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS && HandleToUlong(Handle) - VOLUME_HANDLE < VOLUMES);
    LastError = ERROR_INVALID_FUNCTION;
    if (!Volume->Extents)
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
    FAKE_VOLUME *Volume = &Volumes[VolumeNamed(Name)];

    memset(Paths, 0, 5 * sizeof(WCHAR));
    if (Volume->Letter)
    {
        Paths[0] = Volume->Letter;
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
    if (wcscmp(Name, L"SystemPartition"))
    {
        wcscpy((PWSTR)Data, L"ufs.dll");
        return ERROR_SUCCESS;
    }
    if (SystemVolume == NONE)
        return ERROR_FILE_NOT_FOUND;
    /* The value is a prefix of the device name: a short one fits two volumes */
    if (OtherSystemVolume != NONE)
        wcscpy((PWSTR)Data, L"\\Device\\HarddiskVolume");
    else
        StringCchPrintfW((PWSTR)Data, 64, L"\\Device\\HarddiskVolume%d", SystemVolume);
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

static FAKE_VOLUME *DeviceVolume(PCUNICODE_STRING Path)
{
    PCWSTR Name = Path->Buffer;
    ULONG Number;

    HOST_CHECK(ReadNumber(&Name, L"\\Device\\HarddiskVolume", &Number) && Number < VOLUMES && Volumes[Number].Present);
    return &Volumes[Number];
}

/* Sets the size of a volume and of its partition. The other volumes move in the list, as after a new enumeration. */
static void Resize(FAKE_VOLUME *Volume, LONGLONG Bytes)
{
    FAKE_DISK *Disk = &Disks[Volume->Extent[0].DiskNumber];
    FAKE_VOLUME First;
    ULONG Index;

    for (Index = 0; Index < PARTS; Index++)
    {
        if (Disk->Parts[Index].StartingOffset.QuadPart == Volume->Extent[0].StartingOffset.QuadPart)
            Disk->Parts[Index].PartitionLength.QuadPart += Bytes;
    }
    Volume->Extent[0].ExtentLength.QuadPart += Bytes;
    Volume->Resizes++;
    First = Volumes[0];
    memmove(&Volumes[0], &Volumes[1], (VOLUMES - 1) * sizeof(Volumes[0]));
    Volumes[VOLUMES - 1] = First;
}

NTSTATUS NTAPI VolResizeQuery(PCUNICODE_STRING Path, PVOLRESIZE_INFO Info)
{
    memset(Info, 0, sizeof(*Info));
    Info->PartitionBytes = DeviceVolume(Path)->Extent[0].ExtentLength.QuadPart;
    Info->MaxReclaimableBytes = 20 * MB;
    Info->BytesPerSector = 512;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI VolResizeShrink(PCUNICODE_STRING Path, ULONGLONG Bytes, PVOLRESIZE_PROGRESS Progress, PVOID Context)
{
    Resize(DeviceVolume(Path), -(LONGLONG)Bytes);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI VolResizeExtend(PCUNICODE_STRING Path, ULONGLONG Bytes, BOOLEAN FileSystem)
{
    Resize(DeviceVolume(Path), Bytes);
    return STATUS_SUCCESS;
}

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
    return (CurrentVolume ? VolumeNamed(CurrentVolume->VolumeName) : NONE) == Volume;
}

static ULONG Changes(void)
{
    ULONG Index, Count = 0;

    for (Index = 0; Index < DISKS; Index++)
        Count += Disks[Index].Writes + Disks[Index].Wipes;
    for (Index = 0; Index < VOLUMES; Index++)
        Count += Volumes[Index].Formats + Volumes[Index].Resizes;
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
    DiskCount = DISKS;
    NextVolumeId = 100;
    SystemVolume = OtherSystemVolume = NONE;
    WriteFails = FormatFails = NoNewVolumes = FALSE;
    for (Index = 0; Index < DISKS; Index++)
    {
        Disks[Index].Style = Index == 2 ? PARTITION_STYLE_GPT : PARTITION_STYLE_MBR;
        AddPart(Index, 0, 1, 50, Index == 3 ? 0x42 : 7);
        if (Index != 2)
            AddPart(Index, 1, 51, 40, Index == 3 ? 0x42 : 7);
        UpdateVolumes(Index);
    }
    Volumes[5].Present = Volumes[6].Present = TRUE;
    Volumes[5].Id = 200;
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
                HOST_CHECK_MSG(Selected(Disk, NONE, NONE), "create %u case %d", Index, Case);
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
        HOST_CHECK(Selected(1, NONE, NONE) && Disks[1].Writes == !Case);
        WriteFails = FALSE;
        NothingToHit("delete partition");
        DELETE_PARTITION();
        HOST_CHECK(Disks[1].Writes == !Case && WasSaid(IDS_SELECT_NO_PARTITION));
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
        HOST_CHECK(Selected(1, NONE, NONE) && !!Disks[1].Wipes == !Case && !Disks[0].Wipes);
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
        HOST_CHECK(Selected(1, NONE, NONE) && Disks[1].Writes == !(Case & 1) && Changes() == Disks[1].Writes);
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
    FORMAT();
    HOST_CHECK(Volumes[2].Formats == 1 && Selected(0, 51, 2) && CurrentVolume->VolumeNumber == 2);
    FORMAT();
    HOST_CHECK(Volumes[2].Formats == 2 && Changes() == 2);
    FormatFails = TRUE;
    FORMAT();
    HOST_CHECK(Selected(0, 51, 2) && WasSaid(IDS_FORMAT_FAIL));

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
    HOST_CHECK(Volumes[0].Formats == 1 && Changes() == 2);
    Run(extend_main, L"extend", L"size=10", NULL);
    HOST_CHECK(Selected(0, 51, VOLUMES - 1) && Volumes[VOLUMES - 1].Resizes == 2);
}

/* If a selection ever does not fit together, no command that changes something takes it */
static void TestUncertain(void)
{
    static const struct { COMMAND_ROUTINE Routine; PCWSTR Words[4]; } Commands[] =
    {
        { active_main, { L"active" } }, { inactive_main, { L"inactive" } }, { setid_main, { L"set", L"id", L"id=07" } },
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
    return HOST_CHECK_DONE();
}
