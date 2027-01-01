/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A rename or a link in a transaction replaces only what it could replace outside of one
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/filesystems/ntfs_new/fileinfo.c"
#include "drivers/filesystems/ntfs_new/txf.c"
#include <hostrt.h>

#define STAGED NTFS_TXF_STAGING_ROOT L"\\1"
#define STAGED_SOURCE NTFS_TXF_STAGING_ROOT L"\\2"
#define REFERENCE(Number) (0x0001000000000000ULL | (Number))

/* One name on the volume: what its file is, and what its descriptor does not let the caller do */
typedef struct
{
    PCWSTR Path;
    ULONG Number;
    BOOLEAN Directory;
    ULONG Attributes;
    ACCESS_MASK Denied;
    FileRecordHeader Header;
    PCWSTR Long; /* The long name, if this is only the short one of the same link */
} NODE;

enum { Top, Folder, Source, Target, Copy, OtherName, Staging, NewFile };

static NODE Nodes[] =
{
    [Top] = {L"\\", 5, TRUE},
    [Folder] = {L"\\dir", 30, TRUE},
    [Source] = {L"\\dir\\source", 31},
    [Target] = {L"\\dir\\target", 32},
    [Copy] = {STAGED, 33},
    [OtherName] = {L"\\dir\\again", 31},
    [Staging] = {NTFS_TXF_STAGING_ROOT, 34, TRUE},
    [NewFile] = {STAGED_SOURCE, 35},
};

typedef struct
{
    PCSTR What;
    NTSTATUS Status;
    BOOLEAN Keep, Kernel, Restore, Backup, Directory, Open, Staged, Moved, Taken, Again, New, SourceDirectory, Short, Renamed;
    ULONG Flags, Attributes, CopyAttributes;
    ACCESS_MASK Denied, ParentDenied, CopyDenied;
} REQUEST;

static VolumeContextBlock Volume;
static PNtfsVolume Disk = (PNtfsVolume)&Nodes;
static ULONG Handles, Records;
static LONG FailAfter = -1; /* The allocation of the request that fails */
static BOOLEAN PoolFailed;
static SE_EXPORTS Exports;
PSE_EXPORTS SeExports = &Exports;

static NODE *Find(PCWSTR Name, ULONG Length)
{
    UNICODE_STRING Wanted = {(USHORT)(Length * sizeof(WCHAR)), (USHORT)(Length * sizeof(WCHAR)), (PWSTR)Name}, Path;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        RtlInitUnicodeString(&Path, Nodes[Index].Path);
        if (RtlEqualUnicodeString(&Wanted, &Path, TRUE))
            return &Nodes[Index];
    }
    return NULL;
}

PNtfsMasterFileTable NtfsVolumeGetMft(PNtfsVolume Given) { HOST_CHECK(Given == Disk); return NULL; }
PFileRecordHeader NtfsFileRecordGetHeader(PNtfsFileRecord File) { return &((NODE *)File)->Header; }
ULONG NtfsFileRecordGetNumber(PNtfsFileRecord File) { return ((NODE *)File)->Number; }
ULONGLONG NtfsFileRecordGetReference(PNtfsFileRecord File) { return REFERENCE(((NODE *)File)->Number); }
VOID NtfsFileRecordDestroy(PNtfsFileRecord File) { Records--; }

NTSTATUS NtfsFileRecordGetBasicInformation(PNtfsFileRecord File, NtfsFileBasicInformation *Basic)
{
    RtlZeroMemory(Basic, sizeof(*Basic));
    Basic->FileAttributes = ((NODE *)File)->Attributes;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsMasterFileTableGetFileRecordFromQueryEx(PNtfsMasterFileTable Table, PWCHAR Name, ULONG Length,
                                                     BOOLEAN Follow, PULONG Remaining, PNtfsFileRecord *Record)
{
    NODE *Node = Find(Name, Length);

    *Remaining = 0;
    *Record = (PNtfsFileRecord)Node;
    Records += Node != NULL;
    return Node ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NtfsCheckRecordAccess(PNtfsFileRecord File, PSECURITY_SUBJECT_CONTEXT Subject, ACCESS_MASK Desired,
                               ACCESS_MASK Previous, KPROCESSOR_MODE Mode, PACCESS_MASK Granted, PPRIVILEGE_SET *Privileges)
{
    HOST_CHECK(Mode == UserMode);
    *Granted = Desired;
    *Privileges = NULL;
    return (((NODE *)File)->Denied & Desired) ? STATUS_ACCESS_DENIED : STATUS_SUCCESS;
}

BOOLEAN NtfsSplitParentName(PUNICODE_STRING Name, PUSHORT ParentLength, PWCHAR *LeafName, PUSHORT LeafLength)
{
    UNICODE_STRING Parent, Leaf;

    NtfsTxfSplit(Name, &Parent, &Leaf);
    *ParentLength = Parent.Length / sizeof(WCHAR);
    *LeafName = Leaf.Buffer;
    *LeafLength = Leaf.Length / sizeof(WCHAR);
    return TRUE;
}

NTSTATUS NTAPI IoCreateFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Attributes, PIO_STATUS_BLOCK Io,
                            PLARGE_INTEGER Size, ULONG FileAttributes, ULONG Share, ULONG Disposition, ULONG Options, PVOID Ea,
                            ULONG EaLength, CREATE_FILE_TYPE Type, PVOID Extra, ULONG Flags)
{
    PUNICODE_STRING Name = Attributes->ObjectName;
    ULONG Skip = Volume.TxfDeviceName.Length / sizeof(WCHAR);
    NODE *Node = Find(Name->Buffer + Skip, Name->Length / sizeof(WCHAR) - Skip);

    HOST_CHECK(Access == (FILE_READ_ATTRIBUTES | SYNCHRONIZE) && Disposition == FILE_OPEN);
    if (!Node)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    Handles++;
    *Handle = (HANDLE)Node;
    return STATUS_SUCCESS;
}

VOID NTAPI SeCaptureSubjectContext(PSECURITY_SUBJECT_CONTEXT Context) { }
VOID NTAPI SeReleaseSubjectContext(PSECURITY_SUBJECT_CONTEXT Context) { }
BOOLEAN NTAPI MmFlushImageSection(PSECTION_OBJECT_POINTERS Section, MMFLUSH_TYPE Type) { return TRUE; }
BOOLEAN NTAPI MmCanFileBeTruncated(PSECTION_OBJECT_POINTERS Section, PLARGE_INTEGER Size) { return TRUE; }

/* The stream with a view that can write, and the bucket lock that must be free when Mm or a dereference is called */
static PSECTION_OBJECT_POINTERS Mapped;
static PFAST_MUTEX BucketLock;
static ULONG Queries;

static VOID CheckUnlocked(VOID)
{
    if (!BucketLock)
        return;
    HOST_CHECK(ExTryToAcquireFastMutex(BucketLock));
    ExReleaseFastMutex(BucketLock);
}

ULONG NTAPI MmDoesFileHaveUserWritableReferences(PSECTION_OBJECT_POINTERS Section)
{
    Queries++;
    CheckUnlocked();
    return Section == Mapped;
}

VOID NtfsDereferenceStreamContext(PVolumeContextBlock VolCB, PStreamContextBlock Stream)
{
    CheckUnlocked();
    HOST_CHECK(Stream->ReferenceCount > 1);
    Stream->ReferenceCount--;
}

NTSTATUS NTAPI ZwClose(HANDLE Handle) { Handles--; return STATUS_SUCCESS; }

NTSTATUS NTAPI ZwQueryInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Io, PVOID Data, ULONG Length,
                                      FILE_INFORMATION_CLASS Class)
{
    RtlZeroMemory(Data, Length);
    if (Class == FileStandardInformation)
        ((PFILE_STANDARD_INFORMATION)Data)->Directory = ((NODE *)Handle)->Directory;
    else if (Class == FileNormalizedNameInformation)
    {
        PCWSTR Path = ((NODE *)Handle)->Long ? ((NODE *)Handle)->Long : ((NODE *)Handle)->Path;

        ((PFILE_NAME_INFORMATION)Data)->FileNameLength = wcslen(Path) * sizeof(WCHAR);
        RtlCopyMemory(((PFILE_NAME_INFORMATION)Data)->FileName, Path, wcslen(Path) * sizeof(WCHAR));
    }
    else
        ((PFILE_INTERNAL_INFORMATION)Data)->IndexNumber.QuadPart = REFERENCE(((NODE *)Handle)->Number);
    return STATUS_SUCCESS;
}

/* The changes of a transaction in the order the commit makes them */
static ULONG Count(PNTFS_TXF_TRANSACTION Txf, NTFS_TXF_KIND Kind, PCWSTR Name)
{
    UNICODE_STRING Wanted;
    PLIST_ENTRY Entry;
    ULONG Found = 0;

    RtlInitUnicodeString(&Wanted, Name);
    for (Entry = Txf->Changes.Flink; Entry != &Txf->Changes; Entry = Entry->Flink)
    {
        PNTFS_TXF_CHANGE Change = CONTAINING_RECORD(Entry, NTFS_TXF_CHANGE, Link);

        Found += !Name || (Change->Kind == Kind && NtfsTxfEqual(&Change->Name, &Wanted));
    }
    return Found;
}

static VOID Record(PNTFS_TXF_TRANSACTION Txf, NTFS_TXF_KIND Kind, PCWSTR Name, PCWSTR From, PCWSTR Physical,
                   ULONG Number, BOOLEAN Directory)
{
    UNICODE_STRING Names[3];

    RtlInitUnicodeString(&Names[0], Name);
    RtlInitUnicodeString(&Names[1], From);
    RtlInitUnicodeString(&Names[2], Physical);
    HOST_CHECK(NtfsTxfRecord(Txf, Kind, &Names[0], From ? &Names[1] : NULL, Physical ? &Names[2] : NULL,
                             REFERENCE(Number), REFERENCE(Number), Directory, NULL) == STATUS_SUCCESS);
}

static VOID Run(const REQUEST *Request, BOOLEAN Link)
{
    static StreamContextBlock Streams[2];
    union { FILE_RENAME_INFORMATION Rename; FILE_LINK_INFORMATION Link; UCHAR Bytes[128]; } Buffer = {{{{ 0 }}}};
    const ULONG Outstanding = HostPoolAllocations - HostPoolFrees;
    PCWSTR OldPath = Request->Moved ? L"\\moved\\source" : L"\\dir\\source";
    PCWSTR NewPath = Request->Again ? (Request->Moved ? L"\\moved\\again" : L"\\dir\\again") :
                     Request->Moved ? L"\\moved\\target" : L"\\dir\\target";
    UNICODE_STRING OldName, NewName, Parent, Leaf;
    KPROCESSOR_MODE Mode = Request->Kernel ? KernelMode : UserMode;
    NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume }, Other = { .VolCB = &Volume, .ActiveThread = (PVOID)1 };
    FileContextBlock File = { 0 };
    FILE_OBJECT Object = { 0 };
    IO_STACK_LOCATION Stack = { 0 };
    ULONG Index, Before, Flags;
    NTSTATUS Status;

    RtlInitUnicodeString(&OldName, OldPath);
    RtlInitUnicodeString(&NewName, NewPath);
    NtfsTxfSplit(&NewName, &Parent, &Leaf);
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        Nodes[Index].Attributes = 0;
        Nodes[Index].Denied = 0;
    }
    Nodes[Target].Directory = Request->Directory;
    Nodes[Target].Attributes = Request->Attributes;
    Nodes[Target].Denied = Request->Denied;
    Nodes[Folder].Denied = Request->ParentDenied;
    Nodes[Source].Directory = Request->SourceDirectory;
    Nodes[OtherName].Long = Request->Short ? L"\\dir\\source" : NULL;
    /* What callers may do in the staging directory says nothing about the directory the name goes to */
    Nodes[Staging].Denied = FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY;
    Nodes[Copy].Attributes = Request->CopyAttributes;
    Nodes[Copy].Denied = Request->CopyDenied;
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
        Nodes[Index].Header.Flags = Nodes[Index].Directory ? FR_IS_DIRECTORY : 0;

    RtlZeroMemory(&Volume, sizeof(Volume));
    RtlZeroMemory(Streams, sizeof(Streams));
    Volume.DiskVolume = Disk;
    RtlInitUnicodeString(&Volume.TxfDeviceName, L"\\Device\\Volume1");
    ExInitializeFastMutex(&Volume.TxfMutex);
    ExInitializeResourceLite(&Volume.MetadataResource);
    ExAcquireResourceExclusiveLite(&Volume.MetadataResource, TRUE);
    InitializeListHead(&Volume.TxfTransactions);
    InitializeListHead(&Volume.TxfUnfinished);
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        InitializeListHead(NtfsStreamHashBucket(&Volume, Nodes[Index].Number));
        ExInitializeFastMutex(NtfsStreamBucketLock(&Volume, Nodes[Index].Number));
    }
    for (Index = 0; Index < ARRAYSIZE(Streams); Index++)
    {
        ExInitializeResourceLite(&Streams[Index].PagingIoResource);
        Streams[Index].FileReference = REFERENCE(Nodes[Index ? Target : Source].Number);
        Streams[Index].UncleanCount = Index ? Request->Open : 1;
        Streams[Index].ReferenceCount = 1;
        InsertTailList(NtfsStreamHashBucket(&Volume, Streams[Index].FileReference), &Streams[Index].HashEntry);
    }

    InitializeListHead(&Txf.Changes);
    InitializeListHead(&Txf.Readers);
    InitializeListHead(&Other.Changes);
    InitializeListHead(&Other.Readers);
    InsertTailList(&Volume.TxfTransactions, &Txf.Link);
    InsertTailList(&Volume.TxfTransactions, &Other.Link);
    if (Request->Taken)
        Record(&Other, NtfsTxfLocked, L"\\dir\\target", NULL, NULL, Nodes[Target].Number, FALSE);
    if (Request->Staged)
        Record(&Txf, NtfsTxfShadow, L"\\dir\\target", NULL, STAGED, Nodes[Target].Number, FALSE);
    if (Request->Moved)
        Record(&Txf, NtfsTxfRenamed, L"\\moved", L"\\dir", L"\\dir", Nodes[Folder].Number, TRUE);

    if (Request->Renamed)
        Record(&Txf, NtfsTxfRenamed, L"\\dir\\source", L"\\dir\\first", L"\\dir\\first", Nodes[Source].Number, FALSE);
    if (Request->New)
        Record(&Txf, NtfsTxfCreated, L"\\dir\\source", NULL, STAGED_SOURCE, Nodes[NewFile].Number, FALSE);

    File.Txf = &Txf;
    File.FileRec = (PNtfsFileRecord)&Nodes[Request->New ? NewFile : Source];
    File.StreamCB = &Streams[0];
    File.DesiredAccess = DELETE | FILE_WRITE_ATTRIBUTES;
    File.RestoreAccess = Request->Restore;
    File.CreateOptions = Request->Backup ? FILE_OPEN_FOR_BACKUP_INTENT : 0;
    RtlInitUnicodeString(&File.FileName, Request->New ? STAGED_SOURCE : L"\\dir\\source");
    HOST_CHECK(NtfsTxfCopy(&File.TxfLogicalName, &OldName) == STATUS_SUCCESS);
    Before = Count(&Txf, 0, NULL);

    Flags = Request->Flags | (Request->Keep ? 0 : FILE_RENAME_REPLACE_IF_EXISTS);
    Stack.FileObject = &Object;
    HostPoolFailAfter = FailAfter;
    if (Link)
    {
        Buffer.Link.ReplaceIfExists = !Request->Keep;
        Buffer.Link.FileNameLength = Leaf.Length;
        RtlCopyMemory(Buffer.Link.FileName, Leaf.Buffer, Buffer.Link.FileNameLength);
        Status = NtfsSetLinkInformation(&Volume, &File, &Stack, &Buffer.Link, sizeof(Buffer), Mode);
    }
    else
    {
        Stack.Parameters.SetFile.FileInformationClass = FileRenameInformationEx;
        Buffer.Rename.Flags = Flags;
        Buffer.Rename.FileNameLength = Leaf.Length;
        RtlCopyMemory(Buffer.Rename.FileName, Leaf.Buffer, Buffer.Rename.FileNameLength);
        Status = NtfsSetRenameInformation(&Volume, &File, &Object, &Stack, &Buffer.Rename, sizeof(Buffer), Mode);
    }

    PoolFailed = FailAfter != -1 && HostPoolFailAfter == -1;
    HostPoolFailAfter = -1;
    HOST_CHECK_MSG(Status == (PoolFailed ? STATUS_INSUFFICIENT_RESOURCES : Request->Status), "%s, %s, allocation %d: 0x%x",
                   Link ? "link" : "rename", Request->What, (int)FailAfter, (unsigned)Status);
    if (NT_SUCCESS(Request->Status) && !PoolFailed)
    {
        HOST_CHECK_MSG(Count(&Txf, NtfsTxfDeleted, NewPath) == 1 &&
                       Count(&Txf, Link ? NtfsTxfLinked : NtfsTxfRenamed, NewPath) == 1 &&
                       Count(&Txf, 0, NULL) == Before + 2, "%s: the changes", Request->What);
        /* The commit makes the two in one step */
        HOST_CHECK(CONTAINING_RECORD(Txf.Changes.Blink->Blink, NTFS_TXF_CHANGE, Link)->Replaced &&
                   !CONTAINING_RECORD(Txf.Changes.Blink, NTFS_TXF_CHANGE, Link)->Replaced);
        HOST_CHECK(File.TxfLogicalName.Length == (Link ? OldName.Length : NewName.Length));
    }
    else
    {
        HOST_CHECK_MSG(Count(&Txf, 0, NULL) == Before, "%s, %s, allocation %d: refused, but the transaction changed",
                       Link ? "link" : "rename", Request->What, (int)FailAfter);
        HOST_CHECK(File.TxfLogicalName.Length == OldName.Length);
    }
    HOST_CHECK(!Handles && !Records);

    while (!IsListEmpty(&Txf.Changes))
        NtfsTxfFreeChange(CONTAINING_RECORD(RemoveHeadList(&Txf.Changes), NTFS_TXF_CHANGE, Link));
    while (!IsListEmpty(&Other.Changes))
        NtfsTxfFreeChange(CONTAINING_RECORD(RemoveHeadList(&Other.Changes), NTFS_TXF_CHANGE, Link));
    NtfsTxfFreeString(&File.TxfLogicalName);
    ExReleaseResourceLite(&Volume.MetadataResource);
    HOST_CHECK(HostPoolAllocations - HostPoolFrees == Outstanding);
}

/* Without memory for any part of it, the transaction keeps the old file and the source where they are */
static VOID RunWithoutMemory(const REQUEST *Request, BOOLEAN Link)
{
    FailAfter = 0;
    do
        Run(Request, Link);
    while (PoolFailed && ++FailAfter < 100);
    HOST_CHECK_MSG(FailAfter > 4 && FailAfter < 100, "%s: %d allocations", Request->What, (int)FailAfter);
    FailAfter = -1;
}

/* A transaction must not use a file that somebody can still write through a view, also when its handle is closed */
static VOID CheckWriters(VOID)
{
    enum { File = 5, Streams = 3 };
    static StreamContextBlock Stream[Streams + 1];
    PLIST_ENTRY Bucket = NtfsStreamHashBucket(&Volume, File);
    ULONG Index, Used;

    RtlZeroMemory(&Volume, sizeof(Volume));
    InitializeListHead(Bucket);
    BucketLock = NtfsStreamBucketLock(&Volume, File);
    ExInitializeFastMutex(BucketLock);
    HOST_CHECK(!NtfsTxfStreamHasWriters(&Volume, File));

    /* The last one belongs to another file with the same bucket */
    for (Index = 0; Index <= Streams; Index++)
    {
        Stream[Index].FileReference = Index == Streams ? File + (1ULL << 48) : File;
        Stream[Index].ReferenceCount = 1;
        InsertTailList(Bucket, &Stream[Index].HashEntry);
    }
    HOST_CHECK(NtfsStreamHashBucket(&Volume, Stream[Streams].FileReference) == Bucket);
    Queries = 0;
    HOST_CHECK(!NtfsTxfStreamHasWriters(&Volume, File) && Queries == Streams);
    for (Index = 0; Index <= Streams; Index++)
    {
        Mapped = &Stream[Index].SectionObjectPointers;
        HOST_CHECK_MSG(NtfsTxfStreamHasWriters(&Volume, File) == (Index < Streams), "a view of stream %u", (unsigned)Index);
        Mapped = NULL;
        HOST_CHECK(!NtfsTxfStreamHasWriters(&Volume, File));
        Stream[Index].ShareAccess.Writers = 1;
        HOST_CHECK_MSG(NtfsTxfStreamHasWriters(&Volume, File) == (Index < Streams), "a handle of stream %u", (unsigned)Index);
        Stream[Index].ShareAccess.Writers = 0;
        for (Used = 0; Used <= Streams; Used++)
            HOST_CHECK(Stream[Used].ReferenceCount == 1);
    }
    BucketLock = NULL;
}

int main(void)
{
    enum { Ro = FILE_ATTRIBUTE_READONLY, Ignore = FILE_RENAME_IGNORE_READONLY_ATTRIBUTE, Posix = FILE_RENAME_POSIX_SEMANTICS };
    static const REQUEST Both[] =
    {
        {"plain", STATUS_SUCCESS},
        {"read-only", STATUS_ACCESS_DENIED, .Attributes = Ro},
        {"read-only, for the kernel", STATUS_ACCESS_DENIED, .Attributes = Ro, .Kernel = TRUE},
        {"no right to delete the file", STATUS_SUCCESS, .Denied = DELETE},
        {"no right to delete in the directory", STATUS_SUCCESS, .ParentDenied = FILE_DELETE_CHILD},
        {"no right to delete", STATUS_ACCESS_DENIED, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"no right to delete, for the kernel", STATUS_SUCCESS, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD, .Kernel = TRUE},
        {"read-only, not to be replaced", STATUS_OBJECT_NAME_COLLISION, .Attributes = Ro, .Keep = TRUE},
        {"a directory", STATUS_ACCESS_DENIED, .Directory = TRUE},
        {"used by another transaction", STATUS_SHARING_VIOLATION, .Taken = TRUE},
        {"no right to delete, used by another transaction", STATUS_ACCESS_DENIED, .Denied = DELETE,
         .ParentDenied = FILE_DELETE_CHILD, .Taken = TRUE},
        /* The transaction sees its own copy of the file, with the attributes and the descriptor it gave it */
        {"a copy", STATUS_SUCCESS, .Staged = TRUE},
        {"a copy made read-only", STATUS_ACCESS_DENIED, .Staged = TRUE, .CopyAttributes = Ro},
        {"a copy made writable", STATUS_SUCCESS, .Staged = TRUE, .Attributes = Ro},
        {"a copy, no right to delete", STATUS_ACCESS_DENIED, .Staged = TRUE, .CopyDenied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        /* ... and the directory under the name it gave it */
        {"a moved directory", STATUS_SUCCESS, .Moved = TRUE, .Denied = DELETE},
        {"a moved directory, no right to delete", STATUS_ACCESS_DENIED, .Moved = TRUE, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"a moved directory, read-only", STATUS_ACCESS_DENIED, .Moved = TRUE, .Attributes = Ro},
        {"open", STATUS_ACCESS_DENIED, .Open = TRUE},
        {"a copy of an open file", STATUS_ACCESS_DENIED, .Staged = TRUE, .Open = TRUE},
        {"open, used by another transaction", STATUS_SHARING_VIOLATION, .Open = TRUE, .Taken = TRUE},
        {"no right to add", STATUS_ACCESS_DENIED, .ParentDenied = FILE_ADD_FILE},
        {"a new file", STATUS_SUCCESS, .New = TRUE},
        {"a new file, no right to add", STATUS_ACCESS_DENIED, .New = TRUE, .ParentDenied = FILE_ADD_FILE},
        {"a moved directory, no right to add", STATUS_ACCESS_DENIED, .Moved = TRUE, .ParentDenied = FILE_ADD_FILE},
        /* Another name of the source is not a file that gets lost */
        {"its own other name", STATUS_SUCCESS, .Again = TRUE, .ParentDenied = FILE_DELETE_CHILD},
    };
    static const REQUEST Rename[] =
    {
        {"read-only, ignored", STATUS_SUCCESS, .Attributes = Ro, .Flags = Ignore},
        {"read-only, ignored, for the kernel", STATUS_SUCCESS, .Attributes = Ro, .Flags = Ignore, .Kernel = TRUE},
        {"read-only, ignored without the right to", STATUS_ACCESS_DENIED, .Attributes = Ro, .Flags = Ignore,
         .Denied = FILE_WRITE_ATTRIBUTES},
        {"restore", STATUS_SUCCESS, .Restore = TRUE, .Backup = TRUE, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"restore, read-only", STATUS_ACCESS_DENIED, .Restore = TRUE, .Backup = TRUE, .Attributes = Ro},
        {"restore, not asked for", STATUS_ACCESS_DENIED, .Restore = TRUE, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"backup without the privilege", STATUS_ACCESS_DENIED, .Backup = TRUE, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"POSIX", STATUS_SUCCESS, .Flags = Posix},
        {"POSIX, open", STATUS_ACCESS_DENIED, .Flags = Posix, .Open = TRUE},
        {"POSIX, a directory", STATUS_FILE_IS_A_DIRECTORY, .Flags = Posix, .Directory = TRUE},
        {"a directory", STATUS_SUCCESS, .SourceDirectory = TRUE},
        {"POSIX, of a directory", STATUS_NOT_A_DIRECTORY, .Flags = Posix, .SourceDirectory = TRUE},
        {"POSIX, of a directory, no right to delete", STATUS_ACCESS_DENIED, .Flags = Posix, .SourceDirectory = TRUE,
         .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
        {"both directories", STATUS_ACCESS_DENIED, .SourceDirectory = TRUE, .Directory = TRUE},
        {"a directory, no right to add one", STATUS_ACCESS_DENIED, .SourceDirectory = TRUE, .ParentDenied = FILE_ADD_SUBDIRECTORY},
        {"POSIX, its own other name", STATUS_SUCCESS, .Flags = Posix, .Again = TRUE},
        {"its own other name in a moved directory", STATUS_SUCCESS, .Again = TRUE, .Moved = TRUE},
        /* As outside of a transaction. To give the file the name, the commit would have to delete both first. */
        {"its own short name", STATUS_OBJECT_NAME_COLLISION, .Again = TRUE, .Short = TRUE},
        {"POSIX, its own short name", STATUS_OBJECT_NAME_COLLISION, .Flags = Posix, .Again = TRUE, .Short = TRUE},
        {"its own short name in a moved directory", STATUS_OBJECT_NAME_COLLISION, .Again = TRUE, .Short = TRUE, .Moved = TRUE},
        /* The short name went with the long one when the transaction renamed the file */
        {"the short name it had", STATUS_SUCCESS, .Again = TRUE, .Short = TRUE, .Renamed = TRUE},
    };
    static const REQUEST Link[] =
    {
        {"restore", STATUS_ACCESS_DENIED, .Restore = TRUE, .Backup = TRUE, .Denied = DELETE, .ParentDenied = FILE_DELETE_CHILD},
    };
    ULONG Index;

    CheckWriters();
    for (Index = 0; Index < ARRAYSIZE(Both); Index++)
    {
        Run(&Both[Index], FALSE);
        Run(&Both[Index], TRUE);
        if (NT_SUCCESS(Both[Index].Status))
        {
            RunWithoutMemory(&Both[Index], FALSE);
            RunWithoutMemory(&Both[Index], TRUE);
        }
    }
    for (Index = 0; Index < ARRAYSIZE(Rename); Index++)
    {
        Run(&Rename[Index], FALSE);
        if (Rename[Index].Again)
            RunWithoutMemory(&Rename[Index], FALSE);
    }
    for (Index = 0; Index < ARRAYSIZE(Link); Index++)
        Run(&Link[Index], TRUE);
    return HOST_CHECK_DONE();
}
