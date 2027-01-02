/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A rename or a link over an existing file keeps both files when a read, a write or an allocation fails
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "mounted_volume.h"

extern LONG RamVolumeFailPoolAfter, RamVolumeFailWriteAgain;
extern BOOLEAN RamVolumeFailOnce;
VOID RamVolumeSave(VOID);
VOID RamVolumeRestore(VOID);

NTSTATUS NtfsTxfCheckNewName(PVolumeContextBlock VolCB, PCUNICODE_STRING Name) { return STATUS_SUCCESS; }

#define FILLER L"a name of a length that leaves little room in the record of the file it belongs to, and then some more of it "
#define DATA_SIZE 9000
#define SMALL_DATA_SIZE 200

enum { NoFault, WriteOnce, WriteAlways, ReadOnce, ReadAlways, LibraryPool, DriverPool, FaultKinds,
       WriteTwice = FaultKinds };
static const PCSTR FaultNames[] = {"nothing", "one write", "writes", "one read", "reads", "library memory", "driver memory",
                                    "two writes"};

/* With WriteTwice: how many writes succeed between the two that fail */
static LONG WritesBetween;
static ULONG DataSize;

typedef struct
{
    PCSTR What;
    PCWSTR Old, New;
    BOOLEAN Link, Directory, Posix, Open;
    PCWSTR Other;       /* a second name of the file that is replaced */
    PCWSTR Parent;      /* the directory of the new name if it is another one */
    PCWSTR Alias;       /* the new name as the request spells it */
    BOOLEAN ShortNames;
    ULONG LongNames;    /* that the source has besides, so that one more name does not fit in its record */
    BOOLEAN FullTable;  /* and $MFT has no free record to take it */
    BOOLEAN OverFile;   /* the directory replaces a file, which has a second stream */
    BOOLEAN SmallData;  /* inside the record, which has no room for the new name until they leave it */
} REPLACE;

static const REPLACE Cases[] =
{
    {"rename", L"\\dir\\source", L"\\dir\\target"},
    {"rename to another directory", L"\\dir\\source", L"\\other\\target", .Parent = L"\\other"},
    {"rename over one of two names", L"\\dir\\source", L"\\dir\\target", .Other = L"\\other\\second"},
    {"rename with a full record", L"\\dir\\source", L"\\other\\target", .Parent = L"\\other", .LongNames = 2},
    {"rename over a short name", L"\\dir\\source of a long name", L"\\dir\\target of a long name", .Alias = L"\\dir\\TARGET~1",
     .ShortNames = TRUE},
    {"rename to another directory with short names", L"\\dir\\source of a long name", L"\\other\\target of a long name",
     .Parent = L"\\other", .ShortNames = TRUE},
    {"POSIX rename", L"\\dir\\source", L"\\dir\\target", .Posix = TRUE},
    {"POSIX rename over an open file", L"\\dir\\source", L"\\dir\\target", .Posix = TRUE, .Open = TRUE},
    {"POSIX rename over an open file of another directory", L"\\dir\\source", L"\\other\\target", .Posix = TRUE, .Open = TRUE,
     .Parent = L"\\other"},
    {"POSIX rename over one of two names of an open file", L"\\dir\\source", L"\\dir\\target", .Posix = TRUE, .Open = TRUE,
     .Other = L"\\other\\second"},
    {"POSIX rename over an open file with a short name", L"\\dir\\source of a long name", L"\\dir\\target of a long name",
     .Posix = TRUE, .Open = TRUE, .ShortNames = TRUE},
    {"POSIX rename over a directory", L"\\dir\\source", L"\\dir\\target", .Posix = TRUE, .Directory = TRUE},
    {"POSIX rename over a directory of another directory", L"\\dir\\source", L"\\other\\target", .Posix = TRUE, .Directory = TRUE,
     .Parent = L"\\other"},
    {"POSIX rename over an open directory", L"\\dir\\source", L"\\other\\target", .Posix = TRUE, .Directory = TRUE, .Open = TRUE,
     .Parent = L"\\other"},
    {"rename of a directory over a file", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE, .OverFile = TRUE},
    {"rename of a directory over a file of another directory", L"\\dir\\source", L"\\other\\target", .Directory = TRUE,
     .OverFile = TRUE, .Parent = L"\\other"},
    {"rename of a directory over one of two names of a file", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE,
     .OverFile = TRUE, .Other = L"\\other\\second"},
    {"link", L"\\dir\\source", L"\\dir\\target", .Link = TRUE},
    {"link in another directory", L"\\dir\\source", L"\\other\\target", .Link = TRUE, .Parent = L"\\other"},
    {"link over one of two names", L"\\dir\\source", L"\\other\\target", .Link = TRUE, .Parent = L"\\other", .Other = L"\\dir\\second"},
    {"link over a file with a short name", L"\\dir\\source of a long name", L"\\dir\\target of a long name", .Link = TRUE,
     .ShortNames = TRUE},
    {"link with a full record", L"\\dir\\source", L"\\other\\target", .Link = TRUE, .Parent = L"\\other", .LongNames = 2},
    {"rename with a full $MFT", L"\\dir\\source", L"\\other\\" FILLER, .Parent = L"\\other", .LongNames = 1, .FullTable = TRUE},
    {"link with a full $MFT", L"\\dir\\source", L"\\other\\" FILLER, .Link = TRUE, .Parent = L"\\other", .LongNames = 1,
     .FullTable = TRUE},
    {"rename that moves the data out of the record", L"\\dir\\source", L"\\dir\\" FILLER, .LongNames = 1, .SmallData = TRUE},
    {"rename to another directory that moves the data out of the record", L"\\dir\\source", L"\\other\\" FILLER,
     .Parent = L"\\other", .LongNames = 1, .SmallData = TRUE},
    {"POSIX rename over an open file that moves the data out of the record", L"\\dir\\source", L"\\other\\" FILLER,
     .Posix = TRUE, .Open = TRUE, .Parent = L"\\other", .LongNames = 1, .SmallData = TRUE},
    {"link that moves the data out of the record", L"\\dir\\source", L"\\other\\" FILLER, .Link = TRUE, .Parent = L"\\other",
     .LongNames = 1, .SmallData = TRUE},
};

static ULONGLONG SourceReference, TargetReference;

static VOID Open(PCWSTR Name, ULONG Disposition, ULONG Options, UCHAR Flags, HOST_FILE *File)
{
    HOST_OPEN Request = {.Name = Name, .Disposition = Disposition, .Options = Options, .Access = FILE_READ_DATA | DELETE,
                         .Share = 7, .Flags = Flags};

    if (Create(&Request, File) != STATUS_SUCCESS)
        HostFail("%s was not opened: %x", File->Name, File->Status);
}

static ULONGLONG Make(PCWSTR Name, BOOLEAN Directory, UCHAR Letter)
{
    HOST_FILE File;
    UCHAR Data[DATA_SIZE];
    ULONG Length = DataSize;
    LARGE_INTEGER Zero = {{0}};
    ULONGLONG Reference;

    Open(Name, FILE_CREATE, Directory ? FILE_DIRECTORY_FILE : 0, 0, &File);
    memset(Data, Letter, sizeof(Data));
    LockVolume();
    if (!Directory && NtfsFileRecordWriteFileData(Context(&File)->FileRec, TypeData, NULL, Data, &Length, &Zero) != STATUS_SUCCESS)
        HostFail("the data of a file was not written");
    Reference = NtfsFileRecordGetReference(Context(&File)->FileRec);
    UnlockVolume();
    Close(&File);
    return Reference;
}

static VOID MakeStream(PCWSTR Name)
{
    static WCHAR Stream[] = L"stream";
    HOST_FILE File;
    UCHAR Data[DATA_SIZE] = {0};
    ULONG Length = sizeof(Data);
    LARGE_INTEGER Zero = {{0}};

    Open(Name, FILE_CREATE, 0, 0, &File);
    LockVolume();
    if (NtfsFileRecordWriteFileData(Context(&File)->FileRec, TypeData, Stream, Data, &Length, &Zero) != STATUS_SUCCESS)
        HostFail("a second stream was not written");
    UnlockVolume();
    Close(&File);
}

static NTSTATUS Replace(HOST_FILE *File, const REPLACE *Case, HOST_FILE *Parent)
{
    union
    {
        FILE_RENAME_INFORMATION Rename;
        FILE_LINK_INFORMATION Link;
        UCHAR Bytes[1024];
    } Data = {0};
    PCWSTR Path = Case->Alias ? Case->Alias : Case->New;
    PCWSTR Leaf = wcsrchr(Path, L'\\') + 1;
    ULONG Completed = HostCompletedIrps, Length = (ULONG)wcslen(Leaf) * sizeof(WCHAR);
    PIRP Irp = HostAllocateIrp(1);
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS Status;

    if (Case->Link)
    {
        Data.Link.ReplaceIfExists = TRUE;
        Data.Link.FileNameLength = Length;
        memcpy(Data.Link.FileName, Leaf, Length);
    }
    else
    {
        Data.Rename.Flags = FILE_RENAME_REPLACE_IF_EXISTS | (Case->Posix ? FILE_RENAME_POSIX_SEMANTICS : 0);
        Data.Rename.FileNameLength = Length;
        memcpy(Data.Rename.FileName, Leaf, Length);
    }
    Irp->AssociatedIrp.SystemBuffer = &Data;
    Stack->MajorFunction = IRP_MJ_SET_INFORMATION;
    Stack->DeviceObject = Device;
    Stack->FileObject = &File->Object;
    Stack->Parameters.SetFile.Length = sizeof(Data);
    Stack->Parameters.SetFile.FileInformationClass = Case->Link ? FileLinkInformation : FileRenameInformationEx;
    Stack->Parameters.SetFile.ReplaceIfExists = TRUE;
    Stack->Parameters.SetFile.FileObject = Parent ? &Parent->Object : NULL;
    Status = NtfsFsdSetInformation(Device, Irp);
    if (HostCompletedIrps != Completed + 1 || Irp->IoStatus.Status != Status)
        HostFail("%s returned %x with %x", Case->What, Status, Irp->IoStatus.Status);
    CheckIdle(Case->What);
    free(Irp);
    return Status;
}

static VOID Mount(const REPLACE *Case)
{
    DataSize = Case->SmallData ? SMALL_DATA_SIZE : DATA_SIZE;
    LockCount = 0;
    ClearNotes();
    RtlZeroMemory(&Vpb, sizeof(Vpb));
    NtfsSetGenerate8dot3Names(Case->ShortNames);
    MountVolume();
}

static VOID Unmount(VOID)
{
    NtfsVolumeDestroy(Volume->DiskVolume);
    Volume->DiskVolume = NULL;
}

static VOID Arm(ULONG Fault, LONG After)
{
    RamVolumeFailWriteAfter = Fault == WriteOnce || Fault == WriteAlways || Fault == WriteTwice ? After : -1;
    RamVolumeFailWriteAgain = Fault == WriteTwice ? WritesBetween : -1;
    RamVolumeFailReadAfter = Fault == ReadOnce || Fault == ReadAlways ? After : -1;
    RamVolumeFailPoolAfter = Fault == LibraryPool ? After : -1;
    HostPoolFailAfter = Fault == DriverPool ? After : -1;
    RamVolumeFailOnce = Fault == WriteOnce || Fault == WriteTwice || Fault == ReadOnce;
}

/* The letter in the data of a file, '/' for a directory, '-' if there is no such file */
static UCHAR Contents(PNtfsFileRecord Record)
{
    UCHAR Data[DATA_SIZE];
    ULONG Length = DataSize, Index;
    LARGE_INTEGER Zero = {{0}};

    if (!(NtfsFileRecordGetHeader(Record)->Flags & FR_IN_USE))
        return '-';
    if (NtfsFileRecordGetHeader(Record)->Flags & FR_IS_DIRECTORY)
        return '/';
    /* The length becomes what is left to read */
    if (NtfsFileRecordCopyData(Record, TypeData, NULL, Data, &Length, Zero.QuadPart) != STATUS_SUCCESS || Length)
        return '?';
    for (Index = 1; Index < DataSize && Data[Index] == Data[0]; Index++);
    return Index == DataSize ? Data[0] : '?';
}

static UCHAR ByReference(PNtfsVolume Disk, ULONGLONG Reference)
{
    PNtfsFileRecord Record = NULL;
    UCHAR Letter = '-';

    if (NtfsMasterFileTableGetFileRecordByReference(NtfsVolumeGetMft(Disk), Reference, &Record) == STATUS_SUCCESS)
        Letter = Contents(Record);
    if (Record)
        NtfsFileRecordDestroy(Record);
    return Letter;
}

static ULONGLONG ByName(PNtfsVolume Disk, PCWSTR Name, PUCHAR Letter, PULONG Links)
{
    PNtfsFileRecord Record = NULL;
    ULONG Rest = 0;
    ULONGLONG Reference = 0;
    WCHAR Path[300];

    *Letter = '-';
    *Links = 0;
    wcscpy(Path, Name);
    if (NtfsMasterFileTableGetFileRecordFromQueryEx(NtfsVolumeGetMft(Disk), Path, (ULONG)wcslen(Path), TRUE, &Rest, &Record) ==
            STATUS_SUCCESS && !Rest)
    {
        *Letter = Contents(Record);
        *Links = NtfsFileRecordGetLinkCount(Record);
        Reference = NtfsFileRecordGetReference(Record);
    }
    if (Record)
        NtfsFileRecordDestroy(Record);
    return Reference;
}

/* The name leads to the directory that replaced a file: its entry has nothing of the file, and its child is there */
static VOID CheckMovedDirectory(PNtfsVolume Disk, const REPLACE *Case, PCWSTR Name)
{
    PCWSTR Leaf = wcsrchr(Name, L'\\') + 1;
    PNtfsFileRecord Record = NULL;
    PNtfsDirectory Listing = NtfsDirectoryCreate(Disk);
    NtfsDirectoryEntry Entry;
    WCHAR Path[100];
    ULONG Rest = 0, Found = 0, Links;
    BOOLEAN Restart = TRUE;
    UCHAR Letter;

    wcscpy(Path, Name);
    wcscat(Path, L"\\child");
    HOST_CHECK_MSG(ByName(Disk, Path, &Letter, &Links) && Letter == 'c', "%s: the directory lost its file", Case->What);
    wcscpy(Path, Name);
    Path[Leaf - 1 - Name] = 0;
    if (!Listing ||
        NtfsMasterFileTableGetFileRecordFromQueryEx(NtfsVolumeGetMft(Disk), Path, (ULONG)wcslen(Path), TRUE, &Rest, &Record) !=
            STATUS_SUCCESS || Rest || NtfsDirectoryLoadDirectory(Listing, Record) != STATUS_SUCCESS)
    {
        HostFail("%s: the parent was not listed", Case->What);
    }
    for (; NtfsDirectoryReadNext(Listing, Restart, &Entry) == STATUS_SUCCESS; Restart = FALSE)
    {
        if (wcscmp(Entry.Name, Leaf))
            continue;
        Found++;
        HOST_CHECK_MSG(Entry.FileReference == SourceReference && Entry.FileAttributes == FN_DIRECTORY &&
                       !Entry.EndOfFile && !Entry.AllocationSize, "%s: the entry has attributes %x, size %llu and %llu", Case->What,
                       Entry.FileAttributes, (ULONGLONG)Entry.EndOfFile, (ULONGLONG)Entry.AllocationSize);
    }
    HOST_CHECK_MSG(Found == 1, "%s: %u entries", Case->What, Found);
    NtfsDirectoryDestroy(Listing);
    NtfsFileRecordDestroy(Record);
}

/* If every read fails, the clusters reserved for a larger $MFT cannot be given back: that needs the cluster bitmap */
static BOOLEAN ReserveMayLeak;

/* Mounts the volume again, without the driver's memory of it, and looks at both files */
static VOID Check(const REPLACE *Case, PCSTR Where, LONG After, BOOLEAN Done, BOOLEAN Damaged, BOOLEAN Leaked)
{
    UCHAR Source = Case->Directory ? '/' : 's', Target = Case->Directory && !Case->OverFile ? '/' : 't', OldLetter, NewLetter, OtherLetter = '-';
    ULONG OldLinks, NewLinks, OtherLinks = 0, Extra = Case->LongNames;
    ULONGLONG OldFile, NewFile, OtherFile = 0;
    PNtfsVolume Disk;
    NtfsCheckResult Result;
    NTSTATUS Status;

    if (NtfsProbePartitionAndOpenVolume(512, &Disk) != STATUS_SUCCESS)
        HostFail("%s: the volume was not opened again", Case->What);
    OldFile = ByName(Disk, Case->Old, &OldLetter, &OldLinks);
    NewFile = ByName(Disk, Case->New, &NewLetter, &NewLinks);
    /* The file gets the name as the request spells it */
    if (Case->Alias && (Done || (Damaged && !NewFile)))
        NewFile = ByName(Disk, Case->Alias, &NewLetter, &NewLinks);
    if (Case->Other)
        OtherFile = ByName(Disk, Case->Other, &OtherLetter, &OtherLinks);
    if (Damaged)
    {
        /* The writes that undo the change failed too. No file has lost its data, and the source still has a name. */
        HOST_CHECK_MSG(ByReference(Disk, SourceReference) == Source && ByReference(Disk, TargetReference) == Target,
                       "%s without %s after %d: data was lost", Case->What, Where, After);
        HOST_CHECK_MSG((OldFile == SourceReference && OldLetter == Source) || (NewFile == SourceReference && NewLetter == Source),
                       "%s without %s after %d: the source has no name", Case->What, Where, After);
        HOST_CHECK_MSG(NewFile == SourceReference || NewFile == TargetReference,
                       "%s without %s after %d: the new name is gone", Case->What, Where, After);
        NtfsVolumeCheck(Disk, FALSE, NULL, NULL, &Result);
        HOST_CHECK_MSG(!Result.ClaimedClusters && !Result.ResolvedCrossLinks,
                       "%s without %s after %d (%d): %u clusters in use are free, %u are shared", Case->What, Where, After,
                       WritesBetween, (ULONG)Result.ClaimedClusters, (ULONG)Result.ResolvedCrossLinks);
        NtfsVolumeCheck(Disk, TRUE, NULL, NULL, &Result);
        HOST_CHECK_MSG(ByReference(Disk, SourceReference) == Source && ByReference(Disk, TargetReference) == Target,
                       "%s without %s after %d: the repair lost data", Case->What, Where, After);
    }
    else if (Done)
    {
        HOST_CHECK_MSG(NewFile == SourceReference && NewLetter == Source && NewLinks == 1 + Case->Link + Extra,
                       "%s without %s after %d: the new name has '%c' and %u links", Case->What, Where, After, NewLetter, NewLinks);
        HOST_CHECK_MSG(OldFile == (Case->Link ? SourceReference : 0), "%s without %s after %d: the old name is wrong", Case->What,
                       Where, After);
        HOST_CHECK_MSG(!Case->Other || (OtherFile == TargetReference && OtherLetter == Target && OtherLinks == 1),
                       "%s without %s after %d: the other name has '%c' and %u links", Case->What, Where, After, OtherLetter, OtherLinks);
        HOST_CHECK_MSG(Case->Other || Leaked || ByReference(Disk, TargetReference) == '-', "%s without %s after %d: the old file is still there",
                       Case->What, Where, After);
    }
    else
    {
        HOST_CHECK_MSG(OldFile == SourceReference && OldLetter == Source && OldLinks == 1 + Extra,
                       "%s without %s after %d: the source has '%c' and %u links", Case->What, Where, After, OldLetter, OldLinks);
        HOST_CHECK_MSG(NewFile == TargetReference && NewLetter == Target && NewLinks == 1 + !!Case->Other,
                       "%s without %s after %d: the target has '%c' and %u links", Case->What, Where, After, NewLetter, NewLinks);
    }
    if (Case->OverFile && !Damaged)
        CheckMovedDirectory(Disk, Case, Done ? Case->New : Case->Old);
    if (!Damaged && !Leaked)
    {
        Status = NtfsVolumeCheck(Disk, FALSE, NULL, NULL, &Result);
        HOST_CHECK_MSG(Status == STATUS_SUCCESS && ((!Result.Errors && !Result.LostClusters) ||
                                                     (ReserveMayLeak && Result.Errors == 1 && Result.LostClusters)),
                       "%s without %s after %d: the check found %x, %u errors and %u lost clusters", Case->What, Where, After, Status,
                       (ULONG)Result.Errors, (ULONG)Result.LostClusters);
    }
    NtfsVolumeDestroy(Disk);
}

/* What a program may do to a volume that is mounted still, whether it succeeds or not */
static VOID WriteAnotherFile(VOID)
{
    HOST_OPEN Request = {.Name = L"\\dir\\later", .Disposition = FILE_CREATE, .Access = FILE_READ_DATA | DELETE, .Share = 7};
    HOST_FILE File;
    UCHAR Data[DATA_SIZE];
    ULONG Length = sizeof(Data);
    LARGE_INTEGER Zero = {{0}};

    if (Create(&Request, &File) != STATUS_SUCCESS)
        return;
    memset(Data, 'x', sizeof(Data));
    LockVolume();
    (void)NtfsFileRecordWriteFileData(Context(&File)->FileRec, TypeData, NULL, Data, &Length, &Zero);
    UnlockVolume();
    Close(&File);
}

/* The open record is what the volume holds, although nothing could be read after the change */
static VOID CheckOpenRecord(const REPLACE *Case, PCSTR Where, LONG After, HOST_FILE *File)
{
    PFileRecordHeader Open = NtfsFileRecordGetHeader(Context(File)->FileRec);
    PNtfsFileRecord Record = NULL;
    PAttribute Data;

    HOST_CHECK(NtfsFileRecordCheckDurableState(Context(File)->FileRec) == STATUS_SUCCESS);
    /* A link may not have been able to write the new change time next to each name. Nothing else may be written back. */
    HOST_CHECK(NtfsFileRecordRefreshNames(Context(File)->FileRec) == STATUS_SUCCESS);
    if (NtfsMasterFileTableGetFileRecordByReference(NtfsVolumeGetMft(Volume->DiskVolume), SourceReference, &Record) !=
        STATUS_SUCCESS)
    {
        HostFail("%s: the record of the source was not read", Case->What);
    }
    HOST_CHECK_MSG(Open->ActualSize == NtfsFileRecordGetHeader(Record)->ActualSize &&
                   !memcmp(Open + 1, NtfsFileRecordGetHeader(Record) + 1, Open->ActualSize - sizeof(*Open)),
                   "%s without %s after %d: the open record is an old one", Case->What, Where, After);
    Data = Case->SmallData ? NtfsFileRecordGetAttribute(Record, TypeData, NULL) : NULL;
    HOST_CHECK_MSG(!Case->SmallData || (Data && Data->IsNonResident), "%s: the data stayed in the record", Case->What);
    NtfsFileRecordDestroy(Record);
}

/* One request with one fault. FALSE if it ended before it came to the fault. */
static BOOLEAN Run(const REPLACE *Case, ULONG Fault, LONG After)
{
    HOST_FILE File, Parent, Target;
    BOOLEAN Hit, Failed, Always = Fault == WriteAlways || Fault == ReadAlways, Damaged = FALSE;
    LONG Pending;
    ULONGLONG Before;
    NTSTATUS Status;

    ReserveMayLeak = Case->FullTable && Fault == ReadAlways;
    RamVolumeRestore();
    Mount(Case);
    Open(Case->Old, FILE_OPEN, 0, 0, &File);
    if (Case->Parent)
        Open(Case->New, FILE_OPEN, 0, SL_OPEN_TARGET_DIRECTORY, &Parent);
    if (Case->Open)
        Open(Case->New, FILE_OPEN, 0, 0, &Target);
    Before = RamVolumeHash();
    Arm(Fault, After);
    Status = Replace(&File, Case, Case->Parent ? &Parent : NULL);
    Pending = Fault == WriteTwice ? max(RamVolumeFailWriteAfter, RamVolumeFailWriteAgain) :
              Fault == WriteOnce || Fault == WriteAlways ? RamVolumeFailWriteAfter :
              Fault == ReadOnce || Fault == ReadAlways ? RamVolumeFailReadAfter :
              Fault == LibraryPool ? RamVolumeFailPoolAfter : HostPoolFailAfter;
    Failed = Fault == WriteTwice && RamVolumeFailWriteAgain < 0;
    Arm(NoFault, 0);
    Hit = Fault != NoFault && (Always ? Pending == 0 : Pending < 0);
    Failed = Failed || Hit;
    HOST_CHECK_MSG(NT_SUCCESS(Status) || Failed, "%s failed with %x", Case->What, Status);

    if (!NT_SUCCESS(Status))
    {
        if ((Fault == WriteAlways || Fault == WriteTwice) && After)
        {
            Damaged = RamVolumeHash() != Before;
            /* Nobody may take the change for one that did not happen, nor write from what was known before it */
            if (!Case->FullTable)
                HOST_CHECK_MSG(Damaged == (Status == STATUS_FILE_CORRUPT_ERROR), "%s without %s after %d (%d): %x", Case->What,
                               FaultNames[Fault], After, WritesBetween, Status);
            if (Status == STATUS_FILE_CORRUPT_ERROR)
            {
                HOST_CHECK(NtfsFileRecordCheckDurableState(Context(&File)->FileRec) != STATUS_SUCCESS);
                HOST_CHECK(!Case->Open || NtfsFileRecordCheckDurableState(Context(&Target)->FileRec) != STATUS_SUCCESS);
                WriteAnotherFile();
            }
        }
        else if (!Case->FullTable) /* $MFT stays larger */
            HOST_CHECK_MSG(RamVolumeHash() == Before, "%s without %s after %d: %x changed the volume", Case->What, FaultNames[Fault],
                           After, Status);
        if (Case->Open)
            HOST_CHECK_MSG(!Stream(&Target)->DeletePending && !Stream(&Target)->Unlinked &&
                           NtfsFileRecordGetLinkCount(Context(&Target)->FileRec) == 1 + !!Case->Other,
                           "%s without %s after %d: the open file was marked", Case->What, FaultNames[Fault], After);
        Check(Case, FaultNames[Fault], After, FALSE, Damaged, FALSE);
        if (!Damaged)
        {
            /* The mounted volume has not lost track either */
            Status = Replace(&File, Case, Case->Parent ? &Parent : NULL);
            HOST_CHECK_MSG(Status == STATUS_SUCCESS, "%s again after %s at %d: %x", Case->What, FaultNames[Fault], After, Status);
            Fault = NoFault;
        }
    }
    if (Damaged)
        return Hit;
    CheckOpenRecord(Case, FaultNames[Fault], After, &File);
    if (Case->Open)
    {
        HOST_CHECK_MSG(Contents(Context(&Target)->FileRec) == (Case->Directory && !Case->OverFile ? '/' : 't'), "%s: the open file lost its data", Case->What);
        HOST_CHECK(Stream(&Target)->Unlinked == !Case->Other && Stream(&Target)->DeletePending == !Case->Other);
        Close(&Target);
    }
    if (Case->Parent)
        Close(&Parent);
    Close(&File);
    Unmount();
    /* A fault after the names have changed only keeps the old file's space */
    Check(Case, FaultNames[Fault], After, TRUE, FALSE, Failed && Fault != NoFault);
    return Hit;
}

static ULONGLONG TableSize(VOID)
{
    NtfsVolumeInformation Information;

    if (NtfsVolumeQueryInformation(Volume->DiskVolume, &Information) != STATUS_SUCCESS)
        HostFail("the size of $MFT is not known");
    return Information.MftValidDataLength;
}

static VOID Prepare(const REPLACE *Case, ULONG Fillers)
{
    WCHAR Name[40];
    ULONG Index;

    if (RamVolumeFormat() != STATUS_SUCCESS)
        HostFail("the volume was not formatted");
    Mount(Case);
    Make(L"\\dir", TRUE, 0);
    Make(L"\\other", TRUE, 0);
    SourceReference = Make(Case->Old, Case->Directory, 's');
    TargetReference = Make(Case->New, Case->Directory && !Case->OverFile, 't');
    if (Case->OverFile)
    {
        WCHAR Stream[100];

        wcscpy(Stream, Case->New);
        wcscat(Stream, L":stream");
        MakeStream(Stream);
        Make(L"\\dir\\source\\child", FALSE, 'c');
    }
    if (Case->Other || Case->LongNames)
    {
        static const PCWSTR Full[] = {L"\\dir\\1" FILLER FILLER, L"\\dir\\2" FILLER FILLER};
        ULONG Index;

        for (Index = 0; Index < (Case->Other ? 1 : Case->LongNames); Index++)
        {
            REPLACE Link = {"a second name", .New = Case->Other ? Case->Other : Full[Index], .Link = TRUE};
            HOST_FILE File, Parent;

            Open(Case->Other ? Case->New : Case->Old, FILE_OPEN, 0, 0, &File);
            Open(Link.New, FILE_OPEN, 0, SL_OPEN_TARGET_DIRECTORY, &Parent);
            if (Replace(&File, &Link, &Parent) != STATUS_SUCCESS)
                HostFail("%s: a second name was not made", Case->What);
            Close(&Parent);
            Close(&File);
        }
    }
    for (Index = 0; Case->FullTable && Index < Fillers; Index++)
    {
        ULONGLONG Size = TableSize();

        wcscpy(Name, L"\\dir\\fill000");
        Name[9] += (WCHAR)(Index / 100);
        Name[10] += (WCHAR)(Index / 10 % 10);
        Name[11] += (WCHAR)(Index % 10);
        Make(Name, TRUE, 0);
        if (Index && TableSize() != Size)
        {
            /* Once more, up to the record before this one */
            Unmount();
            Prepare(Case, Index);
            return;
        }
    }
    Unmount();
    RamVolumeSave();
}

static VOID CheckReadOnly(const REPLACE *Case)
{
    NtfsFileBasicInformation Basic;
    HOST_FILE File, Target;
    ULONGLONG Before;
    NTSTATUS Status;

    Prepare(Case, 999);
    Mount(Case);
    Open(Case->New, FILE_OPEN, 0, 0, &Target);
    LockVolume();
    if (NtfsFileRecordGetBasicInformation(Context(&Target)->FileRec, &Basic) != STATUS_SUCCESS)
        HostFail("the attributes of the target were not read");
    Basic.FileAttributes |= FILE_ATTRIBUTE_READONLY;
    if (NtfsFileRecordSetBasicInformation(Context(&Target)->FileRec, &Basic) != STATUS_SUCCESS)
        HostFail("the target was not made read-only");
    UnlockVolume();
    Close(&Target);
    Before = RamVolumeHash();

    Open(Case->Old, FILE_OPEN, 0, 0, &File);
    Status = Replace(&File, Case, NULL);
    HOST_CHECK_MSG(Status == STATUS_ACCESS_DENIED, "%s over a read-only file: %x", Case->What, Status);
    HOST_CHECK_MSG(RamVolumeHash() == Before, "%s over a read-only file changed the volume", Case->What);
    Close(&File);
    Unmount();
    Check(Case, "a writable target", 0, FALSE, FALSE, FALSE);
}

/* These stay as they were: the open file, POSIX semantics, and a file over a directory */
static VOID CheckRefused(const REPLACE *Case, NTSTATUS Expected)
{
    HOST_FILE File, Target;
    ULONGLONG Before;
    NTSTATUS Status;

    Prepare(Case, 999);
    Mount(Case);
    Open(Case->Old, FILE_OPEN, 0, 0, &File);
    if (Case->Open)
        Open(Case->New, FILE_OPEN, 0, 0, &Target);
    Before = RamVolumeHash();
    Status = Replace(&File, Case, NULL);
    HOST_CHECK_MSG(Status == Expected, "%s: %x", Case->What, Status);
    HOST_CHECK_MSG(RamVolumeHash() == Before, "%s changed the volume", Case->What);
    if (Case->Open)
        Close(&Target);
    Close(&File);
    Unmount();
    Check(Case, "a right to do so", 0, FALSE, FALSE, FALSE);
}

int main(void)
{
    static const struct
    {
        REPLACE Case;
        NTSTATUS Status;
    } Refused[] =
    {
        {{"a directory over an open file", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE, .OverFile = TRUE, .Open = TRUE},
         STATUS_ACCESS_DENIED},
        {{"a directory over a file with POSIX semantics", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE,
          .OverFile = TRUE, .Posix = TRUE}, STATUS_NOT_A_DIRECTORY},
        {{"a directory over an open file with POSIX semantics", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE,
          .OverFile = TRUE, .Posix = TRUE, .Open = TRUE}, STATUS_NOT_A_DIRECTORY},
        {{"a directory over a directory", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE}, STATUS_ACCESS_DENIED},
        /* t_txf_rename.c expects the same of a transaction */
        {{"a file over its own short name", L"\\dir\\source of a long name", L"\\dir\\target", .Alias = L"\\dir\\SOURCE~1",
          .ShortNames = TRUE}, STATUS_OBJECT_NAME_COLLISION},
    };
    static const REPLACE ReadOnly[] =
    {
        {"rename", L"\\dir\\source", L"\\dir\\target"},
        {"POSIX rename", L"\\dir\\source", L"\\dir\\target", .Posix = TRUE},
        {"link", L"\\dir\\source", L"\\dir\\target", .Link = TRUE},
        {"rename of a directory", L"\\dir\\source", L"\\dir\\target", .Directory = TRUE, .OverFile = TRUE},
    };
    ULONG Index, Fault;
    LONG After, Total = 0, Pairs = 0;

    for (Index = 0; Index < ARRAYSIZE(ReadOnly); Index++)
        CheckReadOnly(&ReadOnly[Index]);
    for (Index = 0; Index < ARRAYSIZE(Refused); Index++)
        CheckRefused(&Refused[Index].Case, Refused[Index].Status);
    for (Index = 0; Index < ARRAYSIZE(Cases); Index++)
    {
        Prepare(&Cases[Index], 999);
        Run(&Cases[Index], NoFault, 0);
        for (Fault = NoFault + 1; Fault < FaultKinds; Fault++)
        {
            for (After = 0; Run(&Cases[Index], Fault, After); After++)
                Total++;
            HOST_CHECK_MSG(After > 0, "%s needed no %s", Cases[Index].What, FaultNames[Fault]);
            fprintf(stderr, "%s: %d %s\n", Cases[Index].What, After, FaultNames[Fault]);
        }
        /* A write fails, and so does one of those that take back the earlier ones */
        for (After = 0; ; After++)
        {
            for (WritesBetween = 0; Run(&Cases[Index], WriteTwice, After); WritesBetween++)
                Pairs++;
            if (!WritesBetween)
                break;
        }
        WritesBetween = 0;
    }
    fprintf(stderr, "%d faults, %d pairs of them\n", Total, Pairs);
    return HOST_CHECK_DONE();
}
