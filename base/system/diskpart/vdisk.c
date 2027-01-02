/*
 * PROJECT:     LiberNT DiskPart
 * LICENSE:     See COPYING in the top-level directory
 * PURPOSE:     Virtual disk commands
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include "diskpart.h"

#include <virtdisk.h>
#include "vdiskres.h"

#define VDISK_FAILURE ((EXIT_CODE)E_INVALIDARG)

/* How long an attached disk may take to show up in the disk list */
#define VDISK_FIND_ATTEMPTS 20
#define VDISK_FIND_DELAY_MS 250

static WCHAR VdiskPath[MAX_PATH];

/* Another file can take the path after the selection, so this is what the file was when it was selected */
typedef struct _VDISK_IDENTITY
{
    DWORD VolumeSerialNumber;
    DWORD FileIndexHigh;
    DWORD FileIndexLow;
    FILETIME CreationTime;
    ULONGLONG VirtualSize;
    GUID Identifier;
} VDISK_IDENTITY, *PVDISK_IDENTITY;

static VDISK_IDENTITY VdiskIdentity;

VOID
ForgetVdisk(VOID)
{
    VdiskPath[0] = UNICODE_NULL;
    RtlZeroMemory(&VdiskIdentity, sizeof(VdiskIdentity));
}

static const GUID VdiskVendorMicrosoft =
    { 0xec984aec, 0xa0f9, 0x47e9, { 0x90, 0x1f, 0x71, 0x41, 0x5a, 0x66, 0x34, 0x5b } };

static
BOOL
VdiskHasOption(
    _In_ INT argc,
    _In_ PWSTR *argv,
    _In_ PCWSTR Name)
{
    INT Index;

    for (Index = 2; Index < argc; Index++)
    {
        if (!_wcsicmp(argv[Index], Name))
            return TRUE;
    }
    return FALSE;
}

static
BOOL
VdiskOption(
    _In_ INT argc,
    _In_ PWSTR *argv,
    _In_ PCWSTR Name,
    _Out_writes_(Count) PWSTR Value,
    _In_ ULONG Count)
{
    SIZE_T NameLength = wcslen(Name);
    PCWSTR Text;
    SIZE_T Length;
    INT Index;

    for (Index = 2; Index < argc; Index++)
    {
        if (_wcsnicmp(argv[Index], Name, NameLength) || argv[Index][NameLength] != L'=')
            continue;
        Text = argv[Index] + NameLength + 1;
        Length = wcslen(Text);
        if (Length >= 2 && Text[0] == L'"' && Text[Length - 1] == L'"')
        {
            Text++;
            Length -= 2;
        }
        if (!Length || Length >= Count)
            return FALSE;
        memcpy(Value, Text, Length * sizeof(WCHAR));
        Value[Length] = UNICODE_NULL;
        return TRUE;
    }
    return FALSE;
}

/* An option of a command. One with a value has the size of its buffer. */
typedef struct _VDISK_OPTION
{
    PCWSTR Name;
    SIZE_T Count;
} VDISK_OPTION;

/*
 * A file name with spaces but without quotes arrives as several words, and its first word can be the name of another
 * virtual disk. So a word that is no option of the command, an option that is there twice and a value that can't be
 * used are errors. They must never be left out.
 */
static
BOOL
VdiskCheckOptions(
    _In_ INT argc,
    _In_ PWSTR *argv,
    _In_reads_(OptionCount) const VDISK_OPTION *Options,
    _In_ ULONG OptionCount)
{
    ULONG Option, Seen = 0;
    SIZE_T Length;
    PCWSTR Text;
    INT Index;

    for (Index = 2; Index < argc; Index++)
    {
        if (!_wcsicmp(argv[Index], L"noerr"))
            continue;
        for (Option = 0; Option < OptionCount; Option++)
        {
            Length = wcslen(Options[Option].Name);
            if (!_wcsnicmp(argv[Index], Options[Option].Name, Length) &&
                argv[Index][Length] == (Options[Option].Count ? L'=' : UNICODE_NULL))
            {
                break;
            }
        }
        if (Option == OptionCount || (Seen & (1 << Option)))
            return FALSE;
        Seen |= 1 << Option;
        if (!Options[Option].Count)
            continue;

        Text = argv[Index] + Length + 1;
        Length = wcslen(Text);
        if (Length >= 2 && Text[0] == L'"' && Text[Length - 1] == L'"')
        {
            Text++;
            Length -= 2;
        }
        if (!Length || Length >= Options[Option].Count || wcscspn(Text, L"\"") < Length)
            return FALSE;
    }
    return TRUE;
}

static
PCWSTR
VdiskString(
    _In_ UINT Id,
    _Out_writes_(Count) PWSTR Buffer,
    _In_ ULONG Count)
{
    if (!LoadStringW(GetModuleHandleW(NULL), Id, Buffer, Count))
        Buffer[0] = UNICODE_NULL;
    return Buffer;
}

/*
 * "noerr" lets a script go on after a failure, and a person can go on typing. The commands that follow are meant for
 * the virtual disk, so the disk that was selected before must not get them.
 */
static
EXIT_CODE
VdiskFailSelection(
    _In_ INT argc,
    _In_ PWSTR *argv,
    _In_ UINT Message,
    _In_ BOOL HadSelection)
{
    FocusDisk(NULL);
    ConResPuts(StdErr, Message);
    if (HadSelection)
        ConResPuts(StdErr, IDS_VDISK_DESELECTED);
    return VdiskHasOption(argc, argv, L"noerr") ? EXIT_SUCCESS : VDISK_FAILURE;
}

static
EXIT_CODE
VdiskFail(
    _In_ INT argc,
    _In_ PWSTR *argv,
    _In_ UINT Message)
{
    return VdiskFailSelection(argc, argv, Message, CurrentDisk || CurrentVolume);
}

static
BOOL
VdiskStorageType(
    _In_ PCWSTR Path,
    _Out_ PVIRTUAL_STORAGE_TYPE Type)
{
    PCWSTR Extension = wcsrchr(Path, L'.');

    Type->VendorId = VdiskVendorMicrosoft;
    if (Extension && !_wcsicmp(Extension, L".vhd"))
        Type->DeviceId = VIRTUAL_STORAGE_TYPE_DEVICE_VHD;
    else if (Extension && !_wcsicmp(Extension, L".vhdx"))
        Type->DeviceId = VIRTUAL_STORAGE_TYPE_DEVICE_VHDX;
    else
        return FALSE;
    return TRUE;
}

/*
 * The open virtual disk tells its identifier and its size, but a copy has the same ones, so ask the file too. The
 * handle is open without FILE_SHARE_DELETE: until it is closed, no other file can take the path.
 */
static
BOOL
VdiskReadIdentity(
    _In_ HANDLE Handle,
    _In_ PCWSTR Path,
    _Out_ PVDISK_IDENTITY Identity)
{
    BY_HANDLE_FILE_INFORMATION Information;
    GET_VIRTUAL_DISK_INFO Info;
    HANDLE File;
    ULONG Size;
    BOOL Success;

    RtlZeroMemory(Identity, sizeof(*Identity));
    Size = sizeof(Info);
    Info.Version = GET_VIRTUAL_DISK_INFO_SIZE;
    if (GetVirtualDiskInformation(Handle, &Size, &Info, NULL) != ERROR_SUCCESS)
        return FALSE;
    Identity->VirtualSize = Info.Size.VirtualSize;
    Size = sizeof(Info);
    Info.Version = GET_VIRTUAL_DISK_INFO_IDENTIFIER;
    if (GetVirtualDiskInformation(Handle, &Size, &Info, NULL) != ERROR_SUCCESS)
        return FALSE;
    Identity->Identifier = Info.Identifier;

    File = CreateFileW(Path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Success = GetFileInformationByHandle(File, &Information);
    CloseHandle(File);
    if (!Success)
        return FALSE;
    Identity->VolumeSerialNumber = Information.dwVolumeSerialNumber;
    Identity->FileIndexHigh = Information.nFileIndexHigh;
    Identity->FileIndexLow = Information.nFileIndexLow;
    Identity->CreationTime = Information.ftCreationTime;
    return TRUE;
}

/* Remember the file of this handle as the selected one */
static
BOOL
VdiskRemember(
    _In_ HANDLE Handle,
    _In_ PCWSTR Path)
{
    if (!VdiskReadIdentity(Handle, Path, &VdiskIdentity) ||
        FAILED(StringCchCopyW(VdiskPath, ARRAYSIZE(VdiskPath), Path)))
    {
        ForgetVdisk();
        return FALSE;
    }
    return TRUE;
}

/* Opens the selected file. ERROR_FILE_INVALID: it is not that file any more, or nobody can tell. */
static
DWORD
VdiskOpen(
    _In_ VIRTUAL_DISK_ACCESS_MASK Mask,
    _Out_ PHANDLE Handle)
{
    VIRTUAL_STORAGE_TYPE Type;
    VDISK_IDENTITY Identity;
    DWORD Error;

    if (!VdiskStorageType(VdiskPath, &Type))
        return ERROR_INVALID_PARAMETER;
    Error = OpenVirtualDisk(&Type, VdiskPath, Mask, OPEN_VIRTUAL_DISK_FLAG_NONE, NULL, Handle);
    if (Error != ERROR_SUCCESS)
        return Error;
    if (VdiskReadIdentity(*Handle, VdiskPath, &Identity) && !memcmp(&Identity, &VdiskIdentity, sizeof(Identity)))
        return ERROR_SUCCESS;
    CloseHandle(*Handle);
    *Handle = NULL;
    ForgetVdisk();
    return ERROR_FILE_INVALID;
}

static
VOID
VdiskFormatSize(
    _In_ ULONGLONG Bytes,
    _Out_writes_(Count) PWSTR Text,
    _In_ ULONG Count)
{
    static const UINT Units[] = { IDS_UNIT_B, IDS_UNIT_KB, IDS_UNIT_MB, IDS_UNIT_GB, IDS_UNIT_TB };
    WCHAR Name[16];
    ULONG Unit = 0;

    while (Unit + 1 < ARRAYSIZE(Units) && Bytes >= 10240)
    {
        Bytes /= 1024;
        Unit++;
    }
    StringCchPrintfW(Text, Count, L"%I64u %s", Bytes, VdiskString(Units[Unit], Name, ARRAYSIZE(Name)));
}

static
BOOL
VdiskParseDiskNumber(
    _In_ PCWSTR Path,
    _Out_ PULONG Number)
{
    static const WCHAR Prefix[] = L"\\\\.\\PhysicalDrive";
    ULONGLONG Value = 0;
    PCWSTR Digit;

    if (_wcsnicmp(Path, Prefix, ARRAYSIZE(Prefix) - 1))
        return FALSE;
    Digit = Path + ARRAYSIZE(Prefix) - 1;
    if (!*Digit)
        return FALSE;
    for (; *Digit; Digit++)
    {
        if (*Digit < L'0' || *Digit > L'9')
            return FALSE;
        Value = Value * 10 + (*Digit - L'0');
        if (Value >= MAXULONG)
            return FALSE;
    }
    *Number = (ULONG)Value;
    return TRUE;
}

static
BOOL
VdiskDiskNumber(
    _In_ HANDLE Handle,
    _Out_ PULONG Number)
{
    WCHAR Path[MAX_PATH];
    ULONG Size = sizeof(Path);

    if (GetVirtualDiskPhysicalPath(Handle, &Size, Path) != ERROR_SUCCESS)
        return FALSE;
    return VdiskParseDiskNumber(Path, Number);
}

/* Reads the disks and volumes again. Nothing is selected afterwards. */
static
VOID
VdiskRescan(VOID)
{
    DestroyVolumeList();
    DestroyPartitionList();
    CreatePartitionList();
    CreateVolumeList();
}

/*
 * Finds the disk of an attached virtual disk in a new disk list. The number alone is not trusted, because a number
 * is used again once its disk is gone: the entry must also be a virtual disk of the same size, and the virtual disk
 * must still have that number after the list was read.
 */
static
PDISKENTRY
VdiskFindDisk(
    _In_ HANDLE Handle)
{
    GET_VIRTUAL_DISK_INFO Info;
    PDISKENTRY DiskEntry, Found;
    ULONG Size = sizeof(Info), Attempt, Number, Again, Matches;
    PLIST_ENTRY Entry;

    Info.Version = GET_VIRTUAL_DISK_INFO_SIZE;
    if (!VdiskDiskNumber(Handle, &Number) ||
        GetVirtualDiskInformation(Handle, &Size, &Info, NULL) != ERROR_SUCCESS)
    {
        return NULL;
    }

    for (Attempt = 0; Attempt < VDISK_FIND_ATTEMPTS; Attempt++)
    {
        if (Attempt)
            Sleep(VDISK_FIND_DELAY_MS);
        VdiskRescan();
        if (!VdiskDiskNumber(Handle, &Again) || Again != Number)
            return NULL;

        Found = NULL;
        Matches = 0;
        for (Entry = DiskListHead.Flink; Entry != &DiskListHead; Entry = Entry->Flink)
        {
            DiskEntry = CONTAINING_RECORD(Entry, DISKENTRY, ListEntry);
            if (DiskEntry->DiskNumber != Number)
                continue;
            Matches++;
            if (DiskEntry->BusType == BusTypeFileBackedVirtual &&
                DiskEntry->SectorCount.QuadPart * DiskEntry->BytesPerSector == Info.Size.VirtualSize)
            {
                Found = DiskEntry;
            }
        }
        if (Found && Matches == 1)
            return Found;
    }
    return NULL;
}

/*
 * The commands that follow are meant for the virtual disk selected or created now. Select its disk, or nothing when it
 * is not attached or its disk is not known for sure, but never keep the disk that was selected before.
 */
static
VOID
VdiskFocus(
    _In_opt_ HANDLE Handle)
{
    BOOL HadSelection = CurrentDisk || CurrentVolume;
    PDISKENTRY DiskEntry = NULL;
    ULONG Number;

    FocusDisk(NULL);
    if (Handle && VdiskDiskNumber(Handle, &Number))
    {
        DiskEntry = VdiskFindDisk(Handle);
        if (!DiskEntry)
            ConResPuts(StdErr, IDS_VDISK_DISK_UNKNOWN);
    }
    FocusDisk(DiskEntry);
    if (HadSelection && !DiskEntry)
        ConResPuts(StdOut, IDS_VDISK_DESELECTED);
}

EXIT_CODE
SelectVdisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    static const VDISK_OPTION Options[] = { { L"file", MAX_PATH } };
    WCHAR Path[MAX_PATH];
    VIRTUAL_STORAGE_TYPE Type;
    HANDLE Handle;
    DWORD Attributes;
    BOOL Remembered;

    /* If this fails, an "attach vdisk" that follows must not get the file selected before */
    ForgetVdisk();

    if (!VdiskCheckOptions(argc, argv, Options, ARRAYSIZE(Options)) ||
        !VdiskOption(argc, argv, L"file", Path, ARRAYSIZE(Path)))
    {
        return VdiskFail(argc, argv, IDS_VDISK_INVALID_ARGS);
    }
    Attributes = GetFileAttributesW(Path);
    if (Attributes == INVALID_FILE_ATTRIBUTES || (Attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        !VdiskStorageType(Path, &Type))
    {
        return VdiskFail(argc, argv, IDS_VDISK_NOT_FOUND);
    }
    if (OpenVirtualDisk(&Type, Path, VIRTUAL_DISK_ACCESS_GET_INFO, OPEN_VIRTUAL_DISK_FLAG_NONE, NULL,
                        &Handle) != ERROR_SUCCESS)
    {
        return VdiskFail(argc, argv, IDS_VDISK_OPEN_FAILED);
    }
    Remembered = VdiskRemember(Handle, Path);
    if (!Remembered)
    {
        CloseHandle(Handle);
        return VdiskFail(argc, argv, IDS_VDISK_OPEN_FAILED);
    }
    ConResPuts(StdOut, IDS_VDISK_SELECTED);
    VdiskFocus(Handle);
    CloseHandle(Handle);
    return EXIT_SUCCESS;
}

EXIT_CODE
AttachVdisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    static const VDISK_OPTION Options[] = { { L"readonly" }, { L"usefilesd" }, { L"sd", MAX_STRING_SIZE } };
    BOOL ReadOnly = VdiskHasOption(argc, argv, L"readonly");
    ATTACH_VIRTUAL_DISK_FLAG Flags = ATTACH_VIRTUAL_DISK_FLAG_PERMANENT_LIFETIME;
    BOOL HadSelection = CurrentDisk || CurrentVolume;
    PDISKENTRY DiskEntry;
    HANDLE Handle;
    DWORD Error;

    /*
     * The commands that follow are meant for the attached disk. Drop the earlier selection first, so that after any
     * failure (which "noerr" lets a script ignore) a "clean" or "format" finds nothing rather than another disk.
     */
    FocusDisk(NULL);

    /* A file name here is not the file that would be attached */
    if (!VdiskCheckOptions(argc, argv, Options, ARRAYSIZE(Options)))
    {
        ForgetVdisk();
        return VdiskFailSelection(argc, argv, IDS_VDISK_INVALID_ARGS, HadSelection);
    }
    if (!VdiskPath[0])
        return VdiskFailSelection(argc, argv, IDS_VDISK_NONE_SELECTED, HadSelection);
    if (ReadOnly)
        Flags |= ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY;
    Error = VdiskOpen(ReadOnly ? VIRTUAL_DISK_ACCESS_ATTACH_RO | VIRTUAL_DISK_ACCESS_GET_INFO
                               : VIRTUAL_DISK_ACCESS_ATTACH_RW | VIRTUAL_DISK_ACCESS_GET_INFO,
                      &Handle);
    if (Error != ERROR_SUCCESS)
        return VdiskFailSelection(argc, argv, Error == ERROR_FILE_INVALID ? IDS_VDISK_CHANGED : IDS_VDISK_OPEN_FAILED,
                                  HadSelection);
    Error = AttachVirtualDisk(Handle, NULL, Flags, 0, NULL, NULL);
    if (Error != ERROR_SUCCESS)
    {
        CloseHandle(Handle);
        return VdiskFailSelection(argc, argv, IDS_VDISK_ATTACH_FAILED, HadSelection);
    }
    ConResPuts(StdOut, IDS_VDISK_ATTACHED);

    DiskEntry = VdiskFindDisk(Handle);
    CloseHandle(Handle);
    if (!DiskEntry)
        return VdiskFailSelection(argc, argv, IDS_VDISK_DISK_UNKNOWN, TRUE);
    FocusDisk(DiskEntry);
    return EXIT_SUCCESS;
}

EXIT_CODE
DetachVdisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    BOOL OtherSelected;
    HANDLE Handle;
    ULONG Number;
    DWORD Error;

    if (!VdiskCheckOptions(argc, argv, NULL, 0))
    {
        ForgetVdisk();
        return VdiskFail(argc, argv, IDS_VDISK_INVALID_ARGS);
    }
    if (!VdiskPath[0])
        return VdiskFail(argc, argv, IDS_VDISK_NONE_SELECTED);
    Error = VdiskOpen(VIRTUAL_DISK_ACCESS_DETACH | VIRTUAL_DISK_ACCESS_GET_INFO, &Handle);
    if (Error != ERROR_SUCCESS)
        return VdiskFail(argc, argv, Error == ERROR_FILE_INVALID ? IDS_VDISK_CHANGED : IDS_VDISK_OPEN_FAILED);
    OtherSelected = CurrentDisk ? !VdiskDiskNumber(Handle, &Number) || CurrentDisk->DiskNumber != Number
                                : CurrentVolume != NULL;
    Error = DetachVirtualDisk(Handle, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
    CloseHandle(Handle);
    if (Error != ERROR_SUCCESS)
        return VdiskFail(argc, argv, IDS_VDISK_NOT_ATTACHED);

    /* The next disk that arrives can get the number of this one, so no entry of it may stay listed or selected */
    VdiskRescan();
    ConResPuts(StdOut, IDS_VDISK_DETACHED);
    if (OtherSelected)
        ConResPuts(StdOut, IDS_VDISK_DESELECTED);
    return EXIT_SUCCESS;
}

EXIT_CODE
DetailVdisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    GET_VIRTUAL_DISK_INFO Info;
    WCHAR Virtual[32], Physical[32], Guid[40], Parent[MAX_PATH], Word[64];
    VIRTUAL_STORAGE_TYPE Type;
    ULONG Size, DiskNumber;
    BOOL Attached, Child = FALSE;
    DWORD Error;
    HANDLE Handle;

    if (!VdiskPath[0])
        return VdiskFail(argc, argv, IDS_VDISK_NONE_SELECTED);
    Error = VdiskOpen(VIRTUAL_DISK_ACCESS_GET_INFO, &Handle);
    if (Error != ERROR_SUCCESS)
        return VdiskFail(argc, argv, Error == ERROR_FILE_INVALID ? IDS_VDISK_CHANGED : IDS_VDISK_OPEN_FAILED);

    Attached = VdiskDiskNumber(Handle, &DiskNumber);
    RtlZeroMemory(&Type, sizeof(Type));
    Size = sizeof(Info);
    Info.Version = GET_VIRTUAL_DISK_INFO_VIRTUAL_STORAGE_TYPE;
    if (Attached && GetVirtualDiskInformation(Handle, &Size, &Info, NULL) == ERROR_SUCCESS)
        Type = Info.VirtualStorageType;

    Virtual[0] = Physical[0] = UNICODE_NULL;
    Size = sizeof(Info);
    Info.Version = GET_VIRTUAL_DISK_INFO_SIZE;
    if (GetVirtualDiskInformation(Handle, &Size, &Info, NULL) == ERROR_SUCCESS)
    {
        VdiskFormatSize(Info.Size.VirtualSize, Virtual, ARRAYSIZE(Virtual));
        VdiskFormatSize(Info.Size.PhysicalSize, Physical, ARRAYSIZE(Physical));
    }

    Parent[0] = UNICODE_NULL;
    Size = sizeof(Info);
    Info.Version = GET_VIRTUAL_DISK_INFO_PROVIDER_SUBTYPE;
    if (GetVirtualDiskInformation(Handle, &Size, &Info, NULL) == ERROR_SUCCESS && Info.ProviderSubtype == 4)
    {
        PGET_VIRTUAL_DISK_INFO Location;

        Child = TRUE;
        Size = sizeof(GET_VIRTUAL_DISK_INFO) + sizeof(Parent);
        Location = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
        if (Location)
        {
            Location->Version = GET_VIRTUAL_DISK_INFO_PARENT_LOCATION;
            if (GetVirtualDiskInformation(Handle, &Size, Location, NULL) == ERROR_SUCCESS)
                StringCchCopyW(Parent, ARRAYSIZE(Parent), Location->ParentLocation.ParentLocationBuffer);
            HeapFree(GetProcessHeap(), 0, Location);
        }
    }
    CloseHandle(Handle);

    StringCchPrintfW(Guid, ARRAYSIZE(Guid), L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                     Type.VendorId.Data1, Type.VendorId.Data2, Type.VendorId.Data3,
                     Type.VendorId.Data4[0], Type.VendorId.Data4[1], Type.VendorId.Data4[2], Type.VendorId.Data4[3],
                     Type.VendorId.Data4[4], Type.VendorId.Data4[5], Type.VendorId.Data4[6], Type.VendorId.Data4[7]);
    ConResPrintf(StdOut, IDS_VDISK_DEVICE_TYPE, Type.DeviceId, VdiskString(IDS_VDISK_UNKNOWN, Word, ARRAYSIZE(Word)));
    ConResPrintf(StdOut, IDS_VDISK_VENDOR, Guid,
                 VdiskString(IsEqualGUID(&Type.VendorId, &VdiskVendorMicrosoft) ? IDS_VDISK_VENDOR_MICROSOFT : IDS_VDISK_UNKNOWN,
                             Word, ARRAYSIZE(Word)));
    ConResPrintf(StdOut, IDS_VDISK_STATE,
                 VdiskString(Attached ? IDS_VDISK_STATE_ATTACHED : IDS_VDISK_STATE_ADDED, Word, ARRAYSIZE(Word)));
    ConResPrintf(StdOut, IDS_VDISK_VIRTUAL_SIZE, Virtual);
    ConResPrintf(StdOut, IDS_VDISK_PHYSICAL_SIZE, Physical);
    ConResPrintf(StdOut, IDS_VDISK_FILENAME, VdiskPath);
    ConResPrintf(StdOut, IDS_VDISK_IS_CHILD, VdiskString(Child ? IDS_VDISK_YES : IDS_VDISK_NO, Word, ARRAYSIZE(Word)));
    ConResPrintf(StdOut, IDS_VDISK_PARENT, Parent);
    if (Attached)
        ConResPrintf(StdOut, IDS_VDISK_DISK, DiskNumber);
    else
        ConResPuts(StdOut, IDS_VDISK_NO_DISK);
    return EXIT_SUCCESS;
}

EXIT_CODE
CreateVdisk(
    _In_ INT argc,
    _In_ PWSTR *argv)
{
    static const VDISK_OPTION Options[] =
    {
        { L"file", MAX_PATH }, { L"parent", MAX_PATH }, { L"source", MAX_PATH }, { L"maximum", 64 }, { L"type", 64 },
        { L"sd", MAX_STRING_SIZE }
    };
    CREATE_VIRTUAL_DISK_PARAMETERS Parameters;
    WCHAR Path[MAX_PATH], Text[64], Parent[MAX_PATH], Source[MAX_PATH];
    CREATE_VIRTUAL_DISK_FLAG Flags = CREATE_VIRTUAL_DISK_FLAG_NONE;
    VIRTUAL_STORAGE_TYPE Type;
    ULONGLONG Megabytes = 0;
    BOOL HasParent, HasSource, Remembered;
    HANDLE Handle;
    DWORD Error;

    /* If this fails, an "attach vdisk" that follows must not get the file selected before */
    ForgetVdisk();

    if (!VdiskCheckOptions(argc, argv, Options, ARRAYSIZE(Options)) ||
        !VdiskOption(argc, argv, L"file", Path, ARRAYSIZE(Path)) || !VdiskStorageType(Path, &Type))
    {
        return VdiskFail(argc, argv, IDS_VDISK_INVALID_ARGS);
    }
    HasParent = VdiskOption(argc, argv, L"parent", Parent, ARRAYSIZE(Parent));
    HasSource = VdiskOption(argc, argv, L"source", Source, ARRAYSIZE(Source));
    if (VdiskOption(argc, argv, L"maximum", Text, ARRAYSIZE(Text)))
        Megabytes = _wcstoui64(Text, NULL, 10);
    if (!HasParent && !Megabytes)
        return VdiskFail(argc, argv, IDS_VDISK_INVALID_ARGS);
    if (VdiskOption(argc, argv, L"type", Text, ARRAYSIZE(Text)))
    {
        if (!_wcsicmp(Text, L"fixed"))
            Flags = CREATE_VIRTUAL_DISK_FLAG_FULL_PHYSICAL_ALLOCATION;
        else if (_wcsicmp(Text, L"expandable"))
            return VdiskFail(argc, argv, IDS_VDISK_INVALID_ARGS);
    }
    else if (!HasParent)
    {
        Flags = CREATE_VIRTUAL_DISK_FLAG_FULL_PHYSICAL_ALLOCATION;
    }

    RtlZeroMemory(&Parameters, sizeof(Parameters));
    Parameters.Version = CREATE_VIRTUAL_DISK_VERSION_2;
    Parameters.Version2.MaximumSize = Megabytes * 1024 * 1024;
    Parameters.Version2.ParentPath = HasParent ? Parent : NULL;
    Parameters.Version2.SourcePath = HasSource ? Source : NULL;
    Error = CreateVirtualDisk(&Type, Path, VIRTUAL_DISK_ACCESS_NONE, NULL, Flags, 0, &Parameters, NULL, &Handle);
    if (Error != ERROR_SUCCESS)
        return VdiskFail(argc, argv, IDS_VDISK_CREATE_FAILED);
    Remembered = VdiskRemember(Handle, Path);
    CloseHandle(Handle);
    if (!Remembered)
        return VdiskFail(argc, argv, IDS_VDISK_OPEN_FAILED);
    ConResPuts(StdOut, IDS_VDISK_CREATED);
    VdiskFocus(NULL);
    return EXIT_SUCCESS;
}
