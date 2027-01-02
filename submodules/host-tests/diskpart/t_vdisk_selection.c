/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check which disk the virtual disk commands leave selected
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>

/* The host C library has no such function; the command line only has a plain decimal number here */
static ULONGLONG _wcstoui64(PCWSTR Text, PWSTR *End, int Base)
{
    ULONGLONG Value = 0;

    for (; *Text >= L'0' && *Text <= L'9'; Text++)
        Value = Value * Base + (*Text - L'0');
    return Value;
}

#include <initguid.h>
#include "base/system/diskpart/vdisk.c"
#include "base/system/diskpart/focus.c"
#include "base/system/diskpart/interpreter.c"
#include <hostcheck.h>

#define MB (1024 * 1024ULL)
#define VDISK ((HANDLE)(ULONG_PTR)0x1234)
#define FILE_OF_VDISK ((HANDLE)(ULONG_PTR)0x1238)

LIST_ENTRY DiskListHead, VolumeListHead;
PDISKENTRY CurrentDisk;
PPARTENTRY CurrentPartition;
PVOLENTRY CurrentVolume;

/* The disks of the machine, as a new disk list shows them */
typedef struct _FAKE_DISK
{
    BOOL Present;
    ULONG Number;
    STORAGE_BUS_TYPE BusType;
    ULONGLONG Size;
} FAKE_DISK;

static FAKE_DISK Disks[4];
static WCHAR PhysicalPath[MAX_PATH], LaterPath[MAX_PATH], OpenedPath[MAX_PATH];
static ULONG ScansBeforeArrival, Scans, Sleeps, PathQueries, OpenHandles;
static DWORD AttachError, DetachError, InfoError;
static BOOL Attached, SaidAttached, SaidDetached, SaidUnknown, SaidDeselected, SaidChanged;
static BY_HANDLE_FILE_INFORMATION File;    /* What is at the path now */
static GUID Identifier;
static ULONGLONG VirtualSize;
static BOOL NoFileInfo, NoIdentifier;
static PARTENTRY OldPartition;
static VOLENTRY OldVolume;

static ULONG AddEntries(void)
{
    ULONG Index, Count = 0;

    InitializeListHead(&DiskListHead);
    for (Index = 0; Index < ARRAYSIZE(Disks); Index++)
    {
        PDISKENTRY Entry;

        if (!Disks[Index].Present || (Index == 2 && (!Attached || Scans <= ScansBeforeArrival)))
            continue;
        Entry = calloc(1, sizeof(*Entry));
        Entry->DiskNumber = Disks[Index].Number;
        Entry->BusType = Disks[Index].BusType;
        Entry->BytesPerSector = 512;
        Entry->SectorCount.QuadPart = Disks[Index].Size / 512;
        InsertTailList(&DiskListHead, &Entry->ListEntry);
        Count++;
    }
    return Count;
}

NTSTATUS CreatePartitionList(VOID)
{
    Scans++;
    CurrentDisk = NULL;
    CurrentPartition = NULL;
    AddEntries();
    return STATUS_SUCCESS;
}

VOID DestroyPartitionList(VOID)
{
    CurrentDisk = NULL;
    CurrentPartition = NULL;
    while (!IsListEmpty(&DiskListHead))
        free(CONTAINING_RECORD(RemoveHeadList(&DiskListHead), DISKENTRY, ListEntry));
}

PVOLENTRY GetVolumeFromPartition(PPARTENTRY PartEntry) { return NULL; }
PPARTENTRY GetPartitionForVolume(PVOLENTRY VolumeEntry) { return NULL; }
NTSTATUS CreateVolumeList(VOID) { CurrentVolume = NULL; return STATUS_SUCCESS; }
VOID DestroyVolumeList(VOID) { CurrentVolume = NULL; }

static void Said(UINT Id)
{
    SaidAttached |= Id == IDS_VDISK_ATTACHED;
    SaidDetached |= Id == IDS_VDISK_DETACHED;
    SaidUnknown |= Id == IDS_VDISK_DISK_UNKNOWN;
    SaidDeselected |= Id == IDS_VDISK_DESELECTED;
    SaidChanged |= Id == IDS_VDISK_CHANGED;
}

/* The file is missing, can't be opened or can't be created */
static BOOL NoFile, NoOpen, NoCreate;

INT __cdecl ConResPuts(PCON_STREAM Stream, UINT Id) { Said(Id); return 0; }
INT __cdecl ConResPrintf(PCON_STREAM Stream, UINT Id, ...) { Said(Id); return 0; }

VOID WINAPI Sleep(DWORD Milliseconds) { Sleeps++; }
HMODULE WINAPI GetModuleHandleW(PCWSTR Name) { return NULL; }
INT WINAPI LoadStringW(HINSTANCE Instance, UINT Id, PWSTR Buffer, INT Count) { return 0; }
DWORD WINAPI GetFileAttributesW(PCWSTR Path) { return NoFile ? INVALID_FILE_ATTRIBUTES : FILE_ATTRIBUTE_NORMAL; }

BOOL WINAPI
CloseHandle(HANDLE Handle)
{
    HOST_CHECK((Handle == VDISK || Handle == FILE_OF_VDISK) && OpenHandles);
    OpenHandles--;
    return TRUE;
}

HANDLE WINAPI
CreateFileW(PCWSTR Path, DWORD Access, DWORD Share, LPSECURITY_ATTRIBUTES Security, DWORD Disposition, DWORD Flags,
            HANDLE Template)
{
    /* The virtual disk must be open, or the path could still get another file */
    HOST_CHECK(OpenHandles == 1 && Access == FILE_READ_ATTRIBUTES && Disposition == OPEN_EXISTING);
    OpenHandles++;
    return FILE_OF_VDISK;
}

BOOL WINAPI
GetFileInformationByHandle(HANDLE Handle, LPBY_HANDLE_FILE_INFORMATION Information)
{
    HOST_CHECK(Handle == FILE_OF_VDISK);
    *Information = File;
    return !NoFileInfo;
}

DWORD WINAPI
OpenVirtualDisk(PVIRTUAL_STORAGE_TYPE Type, PCWSTR Path, VIRTUAL_DISK_ACCESS_MASK Mask, OPEN_VIRTUAL_DISK_FLAG Flags,
                POPEN_VIRTUAL_DISK_PARAMETERS Parameters, PHANDLE Handle)
{
    if (NoOpen)
        return ERROR_FILE_CORRUPT;
    StringCchCopyW(OpenedPath, ARRAYSIZE(OpenedPath), Path);
    *Handle = VDISK;
    OpenHandles++;
    return ERROR_SUCCESS;
}

DWORD WINAPI
CreateVirtualDisk(PVIRTUAL_STORAGE_TYPE Type, PCWSTR Path, VIRTUAL_DISK_ACCESS_MASK Mask, PSECURITY_DESCRIPTOR Security,
                  CREATE_VIRTUAL_DISK_FLAG Flags, ULONG ProviderFlags, PCREATE_VIRTUAL_DISK_PARAMETERS Parameters,
                  LPOVERLAPPED Overlapped, PHANDLE Handle)
{
    if (NoCreate)
        return ERROR_DISK_FULL;
    StringCchCopyW(OpenedPath, ARRAYSIZE(OpenedPath), Path);
    *Handle = VDISK;
    OpenHandles++;
    return ERROR_SUCCESS;
}

DWORD WINAPI
AttachVirtualDisk(HANDLE Handle, PSECURITY_DESCRIPTOR Security, ATTACH_VIRTUAL_DISK_FLAG Flags, ULONG ProviderFlags,
                  PATTACH_VIRTUAL_DISK_PARAMETERS Parameters, LPOVERLAPPED Overlapped)
{
    if (AttachError == ERROR_SUCCESS)
        Attached = TRUE;
    return AttachError;
}

DWORD WINAPI
DetachVirtualDisk(HANDLE Handle, DETACH_VIRTUAL_DISK_FLAG Flags, ULONG ProviderFlags)
{
    if (DetachError == ERROR_SUCCESS)
        Attached = FALSE;
    return DetachError;
}

DWORD WINAPI
GetVirtualDiskPhysicalPath(HANDLE Handle, PULONG Size, PWSTR Path)
{
    if (!Attached)
        return ERROR_DEV_NOT_EXIST;
    StringCbCopyW(Path, *Size, PathQueries++ && LaterPath[0] ? LaterPath : PhysicalPath);
    return ERROR_SUCCESS;
}

DWORD WINAPI
GetVirtualDiskInformation(HANDLE Handle, PULONG Size, PGET_VIRTUAL_DISK_INFO Info, PULONG Used)
{
    if (Info->Version == GET_VIRTUAL_DISK_INFO_IDENTIFIER)
    {
        Info->Identifier = Identifier;
        return NoIdentifier ? ERROR_GEN_FAILURE : ERROR_SUCCESS;
    }
    HOST_CHECK(Info->Version == GET_VIRTUAL_DISK_INFO_SIZE);
    Info->Size.VirtualSize = VirtualSize;
    return Attached ? InfoError : ERROR_SUCCESS;
}

/* The commands of the other files */
#define OTHER_COMMAND(Name) EXIT_CODE Name(INT argc, PWSTR *argv) { HOST_CHECK(FALSE); return EXIT_SUCCESS; }
OTHER_COMMAND(ConvertGPT)
OTHER_COMMAND(ConvertMBR)
OTHER_COMMAND(CreateEfiPartition)
OTHER_COMMAND(CreateExtendedPartition)
OTHER_COMMAND(CreateLogicalPartition)
OTHER_COMMAND(CreateMsrPartition)
OTHER_COMMAND(CreatePrimaryPartition)
OTHER_COMMAND(DeletePartition)
OTHER_COMMAND(DetailDisk)
OTHER_COMMAND(DetailPartition)
OTHER_COMMAND(DetailVolume)
OTHER_COMMAND(DumpDisk)
OTHER_COMMAND(DumpPartition)
OTHER_COMMAND(ListDisk)
OTHER_COMMAND(ListPartition)
OTHER_COMMAND(ListVolume)
OTHER_COMMAND(SelectDisk)
OTHER_COMMAND(SelectPartition)
OTHER_COMMAND(SelectVolume)
OTHER_COMMAND(UniqueIdDisk)
OTHER_COMMAND(active_main)
OTHER_COMMAND(assign_main)
OTHER_COMMAND(automount_main)
OTHER_COMMAND(clean_main)
OTHER_COMMAND(extend_main)
OTHER_COMMAND(filesystems_main)
OTHER_COMMAND(format_main)
OTHER_COMMAND(gpt_main)
OTHER_COMMAND(help_main)
OTHER_COMMAND(inactive_main)
OTHER_COMMAND(remove_main)
OTHER_COMMAND(rescan_main)
OTHER_COMMAND(setid_main)
OTHER_COMMAND(shrink_main)
EXIT_CODE HelpCommand(PCOMMAND Command) { return EXIT_SUCCESS; }
VOID HelpCommandList(VOID) { }

static EXIT_CODE Run(EXIT_CODE (*Command)(INT, PWSTR *), PCWSTR Option, PCWSTR Second)
{
    PWSTR Arguments[] = { L"verb", L"vdisk", (PWSTR)Option, (PWSTR)Second, L"maximum=200", L"type=expandable" };

    SaidAttached = SaidDetached = SaidUnknown = SaidDeselected = SaidChanged = FALSE;
    return Command(Option ? (Second ? 6 : 3) : 2, Arguments);
}

static void SelectOld(void)
{
    CurrentDisk = CONTAINING_RECORD(DiskListHead.Flink, DISKENTRY, ListEntry);
    CurrentPartition = &OldPartition;
    CurrentVolume = &OldVolume;
}

/* Disk 0 and disk 1 are there, and disk 0 is selected with a partition and a volume. Disk 2 comes with the attach. */
static void Reset(void)
{
    static const FAKE_DISK Machine[] =
    {
        { TRUE, 0, BusTypeNvme, 200 * MB },
        { TRUE, 1, BusTypeFileBackedVirtual, 200 * MB },
        { TRUE, 2, BusTypeFileBackedVirtual, 200 * MB },
        { FALSE }
    };

    if (DiskListHead.Flink)
        DestroyPartitionList();
    memcpy(Disks, Machine, sizeof(Disks));
    StringCchCopyW(PhysicalPath, ARRAYSIZE(PhysicalPath), L"\\\\.\\PhysicalDrive2");
    LaterPath[0] = OpenedPath[0] = UNICODE_NULL;
    AttachError = DetachError = InfoError = ERROR_SUCCESS;
    Scans = Sleeps = PathQueries = ScansBeforeArrival = 0;
    Attached = NoFile = NoOpen = NoCreate = NoFileInfo = NoIdentifier = FALSE;
    VirtualSize = 200 * MB;
    memset(&Identifier, 1, sizeof(Identifier));
    memset(&File, 2, sizeof(File));
    AddEntries();
    HOST_CHECK(!OpenHandles);
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS);
    PathQueries = Scans = 0;
    SelectOld();
}

static BOOL NothingSelected(void) { return !CurrentDisk && !CurrentPartition && !CurrentVolume; }

static void Unidentified(const char *What)
{
    EXIT_CODE Result = Run(AttachVdisk, NULL, NULL);

    HOST_CHECK_MSG(Result != EXIT_SUCCESS, "%s: reported success", What);
    HOST_CHECK_MSG(NothingSelected(), "%s: something is selected", What);
    HOST_CHECK_MSG(SaidAttached && SaidUnknown && SaidDeselected, "%s: not said", What);
    HOST_CHECK_MSG(!OpenHandles, "%s: handle left open", What);
}

static void TestAttach(void)
{
    static const PCWSTR BadPaths[] =
    {
        L"\\\\.\\CDROM2", L"\\\\.\\PhysicalDrive", L"\\\\.\\PhysicalDrive2x", L"\\\\.\\PhysicalDrivex2",
        L"\\\\.\\PhysicalDrive4294967298", L"\\\\.\\PhysicalDrive4294967295", L"2", L""
    };
    ULONG Index;

    Reset();
    HOST_CHECK(Run(AttachVdisk, NULL, NULL) == EXIT_SUCCESS);
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == 2 && !CurrentPartition && !CurrentVolume);
    HOST_CHECK(SaidAttached && !SaidUnknown && !SaidDeselected && !Sleeps && !OpenHandles);

    /* A disk that the system lists late */
    Reset();
    ScansBeforeArrival = 3;
    HOST_CHECK(Run(AttachVdisk, L"readonly", NULL) == EXIT_SUCCESS);
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == 2 && Sleeps == 3);

    for (Index = 0; Index < ARRAYSIZE(BadPaths); Index++)
    {
        Reset();
        StringCchCopyW(PhysicalPath, ARRAYSIZE(PhysicalPath), BadPaths[Index]);
        Unidentified("bad path");
    }
    Reset();
    InfoError = ERROR_GEN_FAILURE;
    Unidentified("no size");
    Reset();
    Disks[2].Present = FALSE;
    Unidentified("not listed");
    HOST_CHECK(Sleeps < 100);
    Reset();
    Disks[2].Size = 100 * MB;
    Unidentified("other size");
    Reset();
    Disks[2].BusType = BusTypeSata;
    Unidentified("other bus");
    Reset();
    Disks[3] = Disks[2];
    Unidentified("two entries");
    Reset();
    StringCchCopyW(LaterPath, ARRAYSIZE(LaterPath), L"\\\\.\\PhysicalDrive1");
    Unidentified("number changed");

    /* A script that ignores the failure must not go on with disk 0 */
    Reset();
    AttachError = ERROR_SHARING_VIOLATION;
    HOST_CHECK(Run(AttachVdisk, NULL, NULL) != EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDeselected && !SaidAttached && !OpenHandles);
    Reset();
    AttachError = ERROR_SHARING_VIOLATION;
    HOST_CHECK(Run(AttachVdisk, L"noerr", NULL) == EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDeselected);
}

static void TestDetach(void)
{
    /* The attached disk is selected */
    Reset();
    HOST_CHECK(Run(AttachVdisk, NULL, NULL) == EXIT_SUCCESS);
    HOST_CHECK(Run(DetachVdisk, NULL, NULL) == EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDetached && !SaidDeselected && !OpenHandles);
    HOST_CHECK(DiskListHead.Blink != &DiskListHead &&
               CONTAINING_RECORD(DiskListHead.Blink, DISKENTRY, ListEntry)->DiskNumber == 1);

    /* Another disk is selected */
    Reset();
    Attached = TRUE;
    HOST_CHECK(Run(DetachVdisk, NULL, NULL) == EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDetached && SaidDeselected);

    /* Nothing was detached. What follows was meant for the virtual disk. */
    Reset();
    DetachError = ERROR_NOT_READY;
    HOST_CHECK(Run(DetachVdisk, NULL, NULL) != EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDeselected && !SaidDetached && !OpenHandles);
    Reset();
    DetachError = ERROR_NOT_READY;
    HOST_CHECK(Run(DetachVdisk, L"noerr", NULL) == EXIT_SUCCESS && NothingSelected() && SaidDeselected);
}

static void TestCreate(void)
{
    Reset();
    HOST_CHECK(Run(CreateVdisk, L"file=C:\\created.vhd", L"noerr") == EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDeselected && !OpenHandles);
    HOST_CHECK(Run(AttachVdisk, NULL, NULL) == EXIT_SUCCESS);
    HOST_CHECK(!_wcsicmp(OpenedPath, L"C:\\created.vhd"));
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == 2);
}

/* A "clean" after "select vdisk" must get the disk of that file or none, never the disk selected before */
static void TestSelect(void)
{
    ULONG Case;

    /* Measured on Windows 11: the disk of an attached file is selected, without partition and volume */
    Reset();
    Attached = TRUE;
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS);
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == 2 && !CurrentPartition && !CurrentVolume);
    HOST_CHECK(!SaidUnknown && !SaidDeselected && !OpenHandles);

    /* The same when a partition of that very disk is selected */
    CurrentPartition = &OldPartition;
    CurrentVolume = &OldVolume;
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS);
    HOST_CHECK(CurrentDisk && CurrentDisk->DiskNumber == 2 && !CurrentPartition && !CurrentVolume && !OpenHandles);

    /* Not attached: nothing is selected, but the file can be attached */
    Reset();
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS);
    HOST_CHECK(NothingSelected() && SaidDeselected && !SaidUnknown && !OpenHandles);
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS && NothingSelected() && !SaidDeselected);
    HOST_CHECK(Run(AttachVdisk, NULL, NULL) == EXIT_SUCCESS && CurrentDisk && CurrentDisk->DiskNumber == 2);

    /* Only a volume is selected, such as an optical disc */
    Reset();
    CurrentDisk = NULL;
    CurrentPartition = NULL;
    HOST_CHECK(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS && NothingSelected() && SaidDeselected);

    /* Attached, but nobody can tell which disk it is */
    for (Case = 0; Case < 5; Case++)
    {
        Reset();
        Attached = TRUE;
        switch (Case)
        {
            case 0: Disks[2].Present = FALSE; break;
            case 1: Disks[2].Size = 100 * MB; break;
            case 2: Disks[2].BusType = BusTypeSata; break;
            case 3: Disks[3] = Disks[2]; break;
            case 4: StringCchCopyW(PhysicalPath, ARRAYSIZE(PhysicalPath), L"\\\\.\\PhysicalDrive7"); break;
        }
        HOST_CHECK_MSG(Run(SelectVdisk, L"file=C:\\new.vhd", NULL) == EXIT_SUCCESS, "case %u: failed", Case);
        HOST_CHECK_MSG(NothingSelected(), "case %u: something is selected", Case);
        HOST_CHECK_MSG(SaidUnknown && SaidDeselected && !OpenHandles, "case %u: not said", Case);
    }
}

/* C:\\new.vhd was selected first. When the next file can't be used, an attach must not take the first one. */
static void TestForgotten(void)
{
    ULONG Case;

    for (Case = 0; Case < 7; Case++)
    {
        EXIT_CODE Result = FOCUS_FAILURE;
        PCWSTR NoErr = Case & 1 ? L"noerr" : L"wrong";

        Reset();
        OpenedPath[0] = UNICODE_NULL;
        switch (Case / 2)
        {
            case 0: NoFile = TRUE; Result = Run(SelectVdisk, L"file=C:\\gone.vhd", NULL); break;
            case 1: NoCreate = TRUE; Result = Run(CreateVdisk, L"file=C:\\full.vhd", NoErr); break;
            case 2: Result = Run(SelectVdisk, L"flie=C:\\other.vhd", NULL); break;
            case 3: ForgetVdisk(); break;
        }
        HOST_CHECK_MSG(Result != EXIT_SUCCESS || (Case / 2 == 1 && (Case & 1)), "case %u reported success", Case);
        HOST_CHECK_MSG(Case == 6 || (NothingSelected() && SaidDeselected), "case %u kept the disk", Case);
        NoFile = NoOpen = NoCreate = FALSE;
        HOST_CHECK_MSG(Run(AttachVdisk, NULL, NULL) != EXIT_SUCCESS && !Attached && !OpenedPath[0] && !SaidAttached,
                       "case %u attached the file that was selected before", Case);
        HOST_CHECK_MSG(NothingSelected() && !OpenHandles, "case %u: something is selected", Case);
    }

    Reset();
    NoFile = TRUE;
    {
        PWSTR Words[] = { L"select", L"vdisk", L"file=C:\\gone.vhd", L"noerr" };

        HOST_CHECK(SelectVdisk(ARRAYSIZE(Words), Words) == EXIT_SUCCESS);
        HOST_CHECK(NothingSelected());
    }
    NoFile = FALSE;
    OpenedPath[0] = UNICODE_NULL;
    HOST_CHECK(Run(AttachVdisk, L"noerr", NULL) == EXIT_SUCCESS && !Attached && !OpenedPath[0] && NothingSelected());
}

/* The path of the selected file has another file before the attach or the detach, or does not say which one it has */
static void TestSwappedFile(void)
{
    ULONG Case;

    for (Case = 0; Case < 32; Case++)
    {
        EXIT_CODE Result;
        PCWSTR NoErr = Case & 8 ? L"noerr" : NULL;

        Reset();
        switch (Case & 7)
        {
            case 0: File.dwVolumeSerialNumber++; break;
            case 1: File.nFileIndexLow++; break;
            case 2: File.nFileIndexHigh++; break;
            case 3: File.ftCreationTime.dwLowDateTime++; break;
            case 4: VirtualSize += MB; break;
            case 5: Identifier.Data1++; break;
            case 6: NoFileInfo = TRUE; break;
            case 7: NoIdentifier = TRUE; break;
        }
        Attached = Case & 16;
        Result = Run(Case & 16 ? DetachVdisk : AttachVdisk, NoErr, NULL);
        HOST_CHECK_MSG((Result == EXIT_SUCCESS) == !!NoErr && SaidChanged && SaidDeselected, "case %u: not refused", Case);
        HOST_CHECK_MSG(!Attached == !(Case & 16) && !SaidAttached && !SaidDetached, "case %u: other file used", Case);
        HOST_CHECK_MSG(NothingSelected() && !OpenHandles, "case %u: something is selected", Case);

        /* The right file is back, but it has to be selected again */
        memset(&File, 2, sizeof(File));
        HOST_CHECK(Run(AttachVdisk, NULL, NULL) != EXIT_SUCCESS && NothingSelected() && !SaidAttached);
    }

    /* A file that does not say which one it is cannot be selected */
    for (Case = 0; Case < 2; Case++)
    {
        Reset();
        *(Case ? &NoFileInfo : &NoIdentifier) = TRUE;
        HOST_CHECK(Run(SelectVdisk, L"file=C:\\other.vhd", NULL) != EXIT_SUCCESS && NothingSelected() && !OpenHandles);
    }
}

static EXIT_CODE Script(PCWSTR Line)
{
    WCHAR Buffer[MAX_STRING_SIZE];

    StringCchCopyW(Buffer, ARRAYSIZE(Buffer), Line);
    return InterpretScript(Buffer);
}

/*
 * C:\\fp\\data.vhd is attached as disk 2. A line that names "data.vhd backup.vhd" without quotes, or that has anything
 * else a command does not know, must not use data.vhd or the file selected before.
 */
static void TestExtraWords(void)
{
    static const PCWSTR Refused[] =
    {
        L"select vdisk file=C:\\fp\\data.vhd backup.vhd",
        L"select vdisk file=C:\\fp\\data.vhd \"backup.vhd\"",
        L"select vdisk file=C:\\fp\\data.vhd \"backup copy.vhd\"",
        L"select vdisk file=\"C:\\fp\\data.vhd\" backup.vhd",
        L"select vdisk file=\"C:\\fp\\data.vhd\"backup.vhd",
        L"select vdisk file=\"C:\\fp\\data.vhd\" \"",
        L"select vdisk backup.vhd file=C:\\fp\\data.vhd",
        L"select vdisk file=C:\\fp\\data.vhd file=C:\\fp\\backup.vhd",
        L"select vdisk file=C:\\fp\\data.vhd FILE=C:\\fp\\data.vhd",
        L"select vdisk file=C:\\fp\\data.vhd readonly",
        L"select vdisk file= C:\\fp\\data.vhd",
        L"select vdisk file=\"\"",
        L"select vdisk \"file=C:\\fp\\data.vhd\"",
        L"create vdisk file=C:\\fp\\data.vhd backup.vhd maximum=200",
        L"create vdisk file=C:\\fp\\data.vhd \"backup.vhd\" maximum=200",
        L"create vdisk file=C:\\fp\\data.vhd file=C:\\fp\\backup.vhd maximum=200",
        L"create vdisk file=C:\\fp\\new.vhd parent=C:\\fp\\data.vhd backup.vhd",
        L"create vdisk file=C:\\fp\\new.vhd source=C:\\fp\\data.vhd backup.vhd",
        L"create vdisk file=C:\\fp\\new.vhd maximum=200 parent=",
        L"create vdisk file=C:\\fp\\new.vhd maximum=200 source=\"\"",
        L"create vdisk file=C:\\fp\\new.vhd maximum=20 0",
        L"attach vdisk file=C:\\fp\\data.vhd",
        L"attach vdisk \"backup.vhd\"",
        L"attach vdisk readonly readonly",
        L"detach vdisk file=C:\\fp\\data.vhd",
    };
    static const PCWSTR Accepted[][2] =
    {
        { L"select vdisk file=C:\\fp\\data.vhd", L"C:\\fp\\data.vhd" },
        { L"select vdisk noerr file=C:\\fp\\data.vhd", L"C:\\fp\\data.vhd" },
        { L"SELECT VDISK FILE=\"C:\\fp\\data.vhd backup.vhd\" NOERR\n", L"C:\\fp\\data.vhd backup.vhd" },
        { L"create vdisk file=\"C:\\fp\\a b.vhd\" maximum=200 type=fixed noerr", L"C:\\fp\\a b.vhd" },
        { L"create vdisk file=C:\\a.vhd parent=\"C:\\fp\\a b.vhd\" sd=\"O:BA G:BA\"", L"C:\\a.vhd" },
        { L"create vdisk file=C:\\a.vhd source=\"C:\\fp\\a b.vhd\" maximum=200 type=expandable", L"C:\\a.vhd" },
        { L"attach vdisk readonly noerr", L"C:\\new.vhd" },
        { L"attach vdisk usefilesd", L"C:\\new.vhd" },
        { L"attach vdisk sd=\"O:BA G:BA\"", L"C:\\new.vhd" },
        { L"detach vdisk noerr", L"C:\\new.vhd" },
    };
    WCHAR Line[MAX_STRING_SIZE];
    ULONG Case, Index, NoErr;

    for (Case = 0; Case < ARRAYSIZE(Refused) + 1; Case++)
    {
        for (NoErr = 0; NoErr < 2; NoErr++)
        {
            EXIT_CODE Result;

            if (Case < ARRAYSIZE(Refused))
            {
                StringCchPrintfW(Line, ARRAYSIZE(Line), L"%ls%ls", Refused[Case], NoErr ? L" noerr" : L"");
            }
            else
            {
                /* A parent that is too long must not give a disk without a parent */
                StringCchCopyW(Line, ARRAYSIZE(Line), L"create vdisk file=C:\\a.vhd maximum=200 parent=C:\\");
                for (Index = 0; Index < MAX_PATH; Index++)
                    StringCchCatW(Line, ARRAYSIZE(Line), L"p");
                if (NoErr)
                    StringCchCatW(Line, ARRAYSIZE(Line), L" noerr");
            }

            Reset();
            Attached = TRUE;
            OpenedPath[0] = UNICODE_NULL;
            Result = Script(Line);
            /* An open quote takes the noerr with it */
            if (!NoErr)
                HOST_CHECK_MSG(Result != EXIT_SUCCESS, "line %u: not refused", Case);
            HOST_CHECK_MSG(NothingSelected() && !OpenedPath[0] && !OpenHandles && Attached, "line %u: a file is used", Case);

            Attached = FALSE;
            HOST_CHECK_MSG(Script(L"attach vdisk") != EXIT_SUCCESS && !Attached && !OpenedPath[0] && NothingSelected(),
                           "line %u: a file can still be attached", Case);
        }
    }

    for (Case = 0; Case < ARRAYSIZE(Accepted); Case++)
    {
        Reset();
        Attached = Accepted[Case][0][0] != L'a';
        OpenedPath[0] = UNICODE_NULL;
        HOST_CHECK_MSG(Script(Accepted[Case][0]) == EXIT_SUCCESS && !OpenHandles, "line %u: refused", Case);
        HOST_CHECK_MSG(!_wcsicmp(OpenedPath, Accepted[Case][1]), "line %u: other file", Case);
    }
}

int main(void)
{
    TestExtraWords();
    TestAttach();
    TestDetach();
    TestCreate();
    TestSelect();
    TestForgotten();
    TestSwappedFile();
    return HOST_CHECK_DONE();
}
