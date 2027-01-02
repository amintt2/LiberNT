/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Preserve a transaction log and its staging files until recovery succeeds
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/filesystems/ntfs_new/txf.c"
#include <hostrt.h>

#define DEVICE L"\\Device\\Disk"
#define STAGING NTFS_TXF_STAGING_ROOT
#define LOG STAGING L"\\1.log"
#define FAILURE FailStatus

static NTSTATUS FailStatus = STATUS_IO_DEVICE_ERROR;
static ULONG LostOpens;

/* One name of a file, or a directory */
typedef struct
{
    BOOLEAN Used, Directory, ReadOnly, Opened;
    BOOLEAN NoFile; /* The directory lists the name, but its file is gone */
    BOOLEAN Free; /* The record is as it was, but free in the bitmap, so no open finds it */
    BOOLEAN Unreadable; /* The record cannot be read */
    PCWSTR Reused; /* Another file has the record, and an open of this name gets that file */
    WCHAR Path[48];
    PCWSTR Long; /* The long name, if this is only the short one of the same link */
    ULONGLONG Id;
    ULONG Size;
    UCHAR Data[2048];
} NODE;

typedef struct
{
    NODE *Node;
    ULONG Cursor;
    BOOLEAN Delete;
} OPEN;

static NODE Nodes[16];
static OPEN Opens[8];
static VolumeContextBlock Volume;
static DEVICE_OBJECT Disk;
static VPB Vpb = { .RealDevice = &Disk };
static DEVICE_OBJECT Device = { .Vpb = &Vpb };
static SE_EXPORTS Exports;
PSE_EXPORTS SeExports = &Exports;
static ULONG Calls, FailCall;
static BOOLEAN FailOn; /* All calls after FailCall fail too, as if the system had stopped there */
static NODE GoneLog; /* The log as it was deleted */
static BOOLEAN LogUnwritten;
static BOOLEAN BadIndex; /* The staging directory cannot be listed */
static BOOLEAN Locked, Unwritten, StartTransaction, PoolFailed;
/* The changes the log has, and what is wrong with the names of one of them */
static ULONG LoggedKinds = 0x3F;
static PCWSTR WrongName, WrongSource;

/*
 * What a power cut leaves. A change is in memory, then in the cache of the disk, and on the disk only once that cache
 * was emptied. The disk may store the changes in its cache, and the driver those in memory, in any order before that.
 */
typedef struct
{
    BOOLEAN InDisk, Stored, Changed[ARRAYSIZE(Nodes)];
    NODE After[ARRAYSIZE(Nodes)];
} WRITE;

static WRITE Writes[24];
static ULONG WriteCount;
static BOOLEAN Tracking;
static NODE LastNodes[ARRAYSIZE(Nodes)], Media[ARRAYSIZE(Nodes)];
static ULONG MediaWrite[ARRAYSIZE(Nodes)]; /* The number of the write each one on the disk is from */
static NTSTATUS MediaStatus = STATUS_SUCCESS;

static PTXN_PARAMETER_BLOCK Transaction;
PTXN_PARAMETER_BLOCK NTAPI IoGetTransactionParameterBlock(PFILE_OBJECT FileObject) { return Transaction; }

static VOID StartTracking(VOID)
{
    WriteCount = 0;
    RtlCopyMemory(LastNodes, Nodes, sizeof(Nodes));
    RtlCopyMemory(Media, Nodes, sizeof(Nodes));
    RtlZeroMemory(MediaWrite, sizeof(MediaWrite));
    Tracking = TRUE;
}

static VOID Track(VOID)
{
    WRITE *Write = &Writes[WriteCount];
    BOOLEAN Changed = FALSE;
    ULONG Index;

    if (!Tracking)
        return;
    HOST_CHECK(WriteCount < ARRAYSIZE(Writes));
    RtlZeroMemory(Write, sizeof(*Write));
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        if (!memcmp(&Nodes[Index], &LastNodes[Index], sizeof(NODE)))
            continue;
        Changed = Write->Changed[Index] = TRUE;
        Write->After[Index] = LastNodes[Index] = Nodes[Index];
    }
    WriteCount += Changed;
}

static VOID Store(const WRITE *Write, NODE *Target, PULONG From)
{
    ULONG Number = (ULONG)(Write - Writes) + 1, Index;

    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        if (Write->Changed[Index] && Number > From[Index])
        {
            Target[Index] = Write->After[Index];
            From[Index] = Number;
        }
    }
}

static VOID EmptyDiskCache(VOID)
{
    ULONG Index;

    for (Index = 0; Tracking && Index < WriteCount; Index++)
    {
        if (Writes[Index].InDisk && !Writes[Index].Stored)
        {
            Store(&Writes[Index], Media, MediaWrite);
            Writes[Index].Stored = TRUE;
        }
    }
}

/* Keeps the writes in Set of those that are not on the disk for certain. FALSE if there are no more sets. */
static BOOLEAN CutPower(ULONG Set)
{
    ULONG From[ARRAYSIZE(Nodes)];
    ULONG Index;

    Tracking = FALSE;
    RtlCopyMemory(Nodes, Media, sizeof(Nodes));
    RtlCopyMemory(From, MediaWrite, sizeof(From));
    for (Index = 0; Index < WriteCount; Index++)
    {
        if (Writes[Index].Stored)
            continue;
        if (Set & 1)
            Store(&Writes[Index], Nodes, From);
        Set >>= 1;
    }
    return Set == 0;
}

static BOOLEAN Fails(VOID)
{
    HOST_CHECK(Locked && Volume.TxfRecoveryThread == PsGetCurrentThread());
    return ++Calls == FailCall || (FailOn && FailCall && Calls > FailCall);
}

static NODE *Find(PCUNICODE_STRING Path)
{
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        UNICODE_STRING Name;

        RtlInitUnicodeString(&Name, Nodes[Index].Path);
        if (Nodes[Index].Used && RtlEqualUnicodeString(Path, &Name, TRUE))
            return &Nodes[Index];
    }
    return NULL;
}

static NODE *Lookup(PCWSTR Path)
{
    UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, Path);
    return Find(&Name);
}

static NODE *Add(PCUNICODE_STRING Path, ULONGLONG Id, BOOLEAN Directory)
{
    NODE *Node = Nodes;

    while (Node->Used)
        HOST_CHECK(++Node < Nodes + ARRAYSIZE(Nodes));
    RtlZeroMemory(Node, sizeof(*Node));
    HOST_CHECK(Path->Length < sizeof(Node->Path));
    RtlCopyMemory(Node->Path, Path->Buffer, Path->Length);
    Node->Used = TRUE;
    Node->Directory = Directory;
    Node->Id = Id;
    return Node;
}

static PCWSTR LinkName(const NODE *Node)
{
    return Node->Long ? Node->Long : Node->Path;
}

/* Both names of a link go together */
static VOID RemoveLink(NODE *Node)
{
    WCHAR Name[ARRAYSIZE(Node->Path)];
    ULONG Index;

    wcscpy(Name, LinkName(Node));
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        if (Nodes[Index].Used && !wcscmp(LinkName(&Nodes[Index]), Name))
            Nodes[Index].Used = FALSE;
    }
}

static NODE *AddFile(PCWSTR Path, ULONGLONG Id, UCHAR Data)
{
    UNICODE_STRING Name;
    NODE *Node;

    RtlInitUnicodeString(&Name, Path);
    Node = Add(&Name, Id, Data == 0);
    Node->Size = Data != 0;
    Node->Data[0] = Data;
    return Node;
}

static NTSTATUS OpenNode(NODE *Node, ULONG Options, PHANDLE Handle)
{
    OPEN *Open = Opens;

    if (!Node)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if ((Options & FILE_DIRECTORY_FILE) && !Node->Directory)
        return STATUS_NOT_A_DIRECTORY;
    if ((Options & FILE_NON_DIRECTORY_FILE) && Node->Directory)
        return STATUS_FILE_IS_A_DIRECTORY;
    while (Open->Node)
        HOST_CHECK(++Open < Opens + ARRAYSIZE(Opens));
    RtlZeroMemory(Open, sizeof(*Open));
    Open->Node = Node;
    *Handle = Open;
    return STATUS_SUCCESS;
}

VOID FASTCALL ExfAcquirePushLockExclusive(PEX_PUSH_LOCK Lock)
{
    if (Lock == &Volume.MetadataGate)
        return;
    HOST_CHECK(Lock == &Volume.TxfStagingLock && !Locked);
    Locked = TRUE;
    if (StartTransaction)
        Volume.TxfActiveCount = 1;
}

VOID FASTCALL ExfReleasePushLockExclusive(PEX_PUSH_LOCK Lock)
{
    if (Lock == &Volume.MetadataGate)
        return;
    HOST_CHECK(Lock == &Volume.TxfStagingLock && Locked);
    Locked = FALSE;
}

/* The driver writes and checks the log with the same routine, so any sum over all bytes does */
ULONG NTAPI RtlComputeCrc32(ULONG Sum, const UCHAR *Data, ULONG Length)
{
    while (Length--)
        Sum = Sum * 31 + *Data++;
    return Sum;
}

BOOLEAN NtfsVolumeIsReadOnly(PNtfsVolume Vol) { return FALSE; }
PNtfsMasterFileTable NtfsVolumeGetMft(PNtfsVolume Vol) { return NULL; }
VOID NtfsFileRecordDestroy(PNtfsFileRecord Record) { }

NTSTATUS NtfsMasterFileTableGetFileRecordFromQueryEx(PNtfsMasterFileTable Mft, PWCHAR Path, ULONG Length,
                                                     BOOLEAN Reparse, PULONG Remaining, PNtfsFileRecord *Record)
{
    UNICODE_STRING Name = { Length * sizeof(WCHAR), Length * sizeof(WCHAR), Path };

    *Record = (PVOID)Find(&Name);
    return *Record ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS NtfsMasterFileTableGetListedFile(PNtfsMasterFileTable Mft, ULONGLONG Reference, ULONGLONG Parent,
                                          PUNICODE_STRING Name, PBOOLEAN Allocated, PNtfsFileRecord *Record)
{
    ULONG Index;

    *Record = NULL;
    *Allocated = FALSE;
    if (Fails())
        return FAILURE;
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        NODE *Node = &Nodes[Index];
        PWCHAR Leaf = wcsrchr(Node->Path, L'\\');
        UNICODE_STRING Path, Listed;

        if (!Node->Used || Node->Id != Reference || !Leaf)
            continue;
        RtlInitUnicodeString(&Listed, Leaf + 1);
        Path.Buffer = Node->Path;
        Path.Length = Path.MaximumLength = (USHORT)((Leaf - Node->Path) * sizeof(WCHAR));
        if (!RtlEqualUnicodeString(&Listed, Name, TRUE) || !Find(&Path) || Find(&Path)->Id != Parent)
            continue;
        *Allocated = !Node->Free && !Node->NoFile;
        if (Node->Unreadable)
            return STATUS_FILE_CORRUPT_ERROR;
        if (Node->NoFile || Node->Reused)
            return STATUS_FILE_DELETED;
        *Record = (PVOID)Node;
        return STATUS_SUCCESS;
    }
    HostFail("no entry of a directory has the file 0x%llx", Reference);
}

PAttribute NtfsFileRecordGetAttribute(NtfsFileRecord *Record, AttributeType Type, PWSTR Name)
{
    static Attribute Data;

    HOST_CHECK(Type == TypeData && !Name);
    Data.Resident.DataLength = ((NODE *)Record)->Size;
    return &Data;
}

NTSTATUS NtfsFileRecordCopyData(NtfsFileRecord *Record, AttributeType Type, PWSTR Name, PUCHAR Buffer, PULONG Length,
                                ULONGLONG Offset)
{
    HOST_CHECK(Type == TypeData && !Name && !Offset && *Length <= ((NODE *)Record)->Size);
    if (Fails())
        return FAILURE;
    RtlCopyMemory(Buffer, ((NODE *)Record)->Data, *Length);
    *Length = 0;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsFlushVolume(PVolumeContextBlock VolCB, BOOLEAN Purge)
{
    HOST_CHECK(!Purge);
    if (Fails())
        return FAILURE;
    Unwritten = FALSE;
    for (ULONG Index = 0; Index < WriteCount; Index++)
        Writes[Index].InDisk = TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsDiskFlushMediaKm(PDEVICE_OBJECT DeviceObject)
{
    HOST_CHECK(DeviceObject == Volume.StorageDevice);
    if (Fails())
        return FAILURE;
    EmptyDiskCache();
    return MediaStatus;
}

NTSTATUS NTAPI ObQueryNameString(PVOID Object, POBJECT_NAME_INFORMATION Name, ULONG Length, PULONG ReturnLength)
{
    HOST_CHECK(Object == &Disk);
    if (Fails())
        return FAILURE;
    RtlInitUnicodeString(&Name->Name, DEVICE);
    return STATUS_SUCCESS;
}

ULONG NTAPI RtlLengthSid(PSID Sid) { return 12; }
NTSTATUS NTAPI RtlCreateSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, ULONG Revision) { return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlCreateAcl(PACL Acl, ULONG Length, ULONG Revision) { return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlAddAccessAllowedAceEx(PACL Acl, ULONG Revision, ULONG Flags, ACCESS_MASK Access, PSID Sid) { return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlSetDaclSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, BOOLEAN Present, PACL Dacl, BOOLEAN Defaulted) { return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlSetOwnerSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, PSID Owner, BOOLEAN Defaulted) { return STATUS_SUCCESS; }
NTSTATUS NTAPI RtlSetControlSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, SECURITY_DESCRIPTOR_CONTROL Mask, SECURITY_DESCRIPTOR_CONTROL Bits) { return STATUS_SUCCESS; }
NTSTATUS NtfsSetInternalFileSecurity(PVolumeContextBlock VolCB, HANDLE Handle, SECURITY_INFORMATION Information, PSECURITY_DESCRIPTOR Descriptor) { return Fails() ? FAILURE : STATUS_SUCCESS; }

NTSTATUS NTAPI IoCreateFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Object, PIO_STATUS_BLOCK Io,
                            PLARGE_INTEGER Allocation, ULONG Attributes, ULONG Share, ULONG Disposition, ULONG Options,
                            PVOID Ea, ULONG EaLength, CREATE_FILE_TYPE Type, PVOID Extra, ULONG IoOptions)
{
    static const UNICODE_STRING Prefix = RTL_CONSTANT_STRING(DEVICE);
    UNICODE_STRING Path = *Object->ObjectName;

    HOST_CHECK(RtlPrefixUnicodeString(&Prefix, &Path, TRUE) && Disposition == FILE_OPEN);
    if (Fails())
        return FAILURE;
    /* The open comes back to the driver on this thread */
    HOST_CHECK(NtfsTxfRecoverIfPending(&Volume, &Device) == STATUS_SUCCESS);
    Path.Buffer += Prefix.Length / sizeof(WCHAR);
    Path.Length -= Prefix.Length;
    if (Find(&Path) && Find(&Path)->NoFile && !Find(&Path)->Free)
    {
        HOST_CHECK_MSG(++LostOpens < 100, "the same name is opened for ever");
        if (LostOpens == 100)
            exit(HOST_CHECK_DONE());
        return STATUS_FILE_CORRUPT_ERROR;
    }
    if (Find(&Path) && (Find(&Path)->Free || Find(&Path)->Unreadable))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (Find(&Path) && Find(&Path)->Reused)
        return OpenNode(Lookup(Find(&Path)->Reused), Options, Handle);
    return OpenNode(Find(&Path), Options, Handle);
}

NTSTATUS NTAPI ZwCreateFile(PHANDLE Handle, ACCESS_MASK Access, POBJECT_ATTRIBUTES Object, PIO_STATUS_BLOCK Io,
                            PLARGE_INTEGER Allocation, ULONG Attributes, ULONG Share, ULONG Disposition, ULONG Options,
                            PVOID Ea, ULONG EaLength)
{
    ULONG Index;

    HOST_CHECK((Options & FILE_OPEN_BY_FILE_ID) && Object->ObjectName->Length == sizeof(ULONGLONG));
    if (Fails())
        return FAILURE;
    for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
    {
        if (Nodes[Index].Used && Nodes[Index].Id == *(PULONGLONG)Object->ObjectName->Buffer)
            return OpenNode(&Nodes[Index], Options, Handle);
    }
    return STATUS_INVALID_PARAMETER;
}

NTSTATUS NTAPI ZwClose(HANDLE Handle)
{
    OPEN *Open = Handle;

    HOST_CHECK(Open->Node && Open->Node->Used);
    if (Open->Delete)
        RemoveLink(Open->Node);
    Track();
    Open->Node = NULL;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwQueryInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Io, PVOID Data, ULONG Length,
                                      FILE_INFORMATION_CLASS Class)
{
    NODE *Node = ((OPEN *)Handle)->Node;

    if (Fails())
        return FAILURE;
    RtlZeroMemory(Data, min(Length, sizeof(FILE_BASIC_INFORMATION)));
    Io->Information = Length;
    switch (Class)
    {
        case FileStandardInformation:
            ((PFILE_STANDARD_INFORMATION)Data)->EndOfFile.QuadPart = Node->Size;
            ((PFILE_STANDARD_INFORMATION)Data)->Directory = Node->Directory;
            break;
        case FileInternalInformation:
            ((PFILE_INTERNAL_INFORMATION)Data)->IndexNumber.QuadPart = Node->Id;
            break;
        case FileBasicInformation:
            ((PFILE_BASIC_INFORMATION)Data)->FileAttributes = Node->ReadOnly ? FILE_ATTRIBUTE_READONLY : FILE_ATTRIBUTE_NORMAL;
            break;
        case FileStreamInformation:
            Io->Information = 0;
            break;
        case FileNormalizedNameInformation:
            ((PFILE_NAME_INFORMATION)Data)->FileNameLength = wcslen(LinkName(Node)) * sizeof(WCHAR);
            RtlCopyMemory(((PFILE_NAME_INFORMATION)Data)->FileName, LinkName(Node), wcslen(LinkName(Node)) * sizeof(WCHAR));
            break;
        case FileNameInformation:
            ((PFILE_NAME_INFORMATION)Data)->FileNameLength = wcslen(Node->Path) * sizeof(WCHAR);
            RtlCopyMemory(((PFILE_NAME_INFORMATION)Data)->FileName, Node->Path, wcslen(Node->Path) * sizeof(WCHAR));
            break;
        default:
            HostFail("queried class %u", Class);
    }
    return STATUS_SUCCESS;
}

/* As the driver does it: the old file goes and the new one comes in one operation, or nothing happens */
static NTSTATUS SetName(NODE *Node, PFILE_RENAME_INFORMATION Rename, BOOLEAN Link, BOOLEAN Replace, BOOLEAN IgnoreReadOnly)
{
    NODE *Existing;
    PCWSTR Parent = ((OPEN *)Rename->RootDirectory)->Node->Path;
    WCHAR Buffer[ARRAYSIZE(Node->Path)] = { 0 };
    UNICODE_STRING Path = { 0, sizeof(Buffer), Buffer };
    UNICODE_STRING Leaf = { (USHORT)Rename->FileNameLength, (USHORT)Rename->FileNameLength, Rename->FileName };

    RtlAppendUnicodeToString(&Path, Parent);
    if (Parent[1])
        RtlAppendUnicodeToString(&Path, L"\\");
    RtlAppendUnicodeStringToString(&Path, &Leaf);
    Existing = Find(&Path);
    if (Existing)
    {
        if (!Replace || (!Link && Existing->Id == Node->Id))
            return STATUS_OBJECT_NAME_COLLISION;
        if (Existing->Id == Node->Id)
            return STATUS_SUCCESS;
        if (Existing->Directory || Existing->Opened || (Existing->ReadOnly && !IgnoreReadOnly))
            return STATUS_ACCESS_DENIED;
        RemoveLink(Existing);
    }
    if (Link)
        Add(&Path, Node->Id, FALSE);
    else
    {
        RemoveLink(Node);
        Node->Used = TRUE;
        Node->Long = NULL;
        RtlCopyMemory(Node->Path, Buffer, sizeof(Buffer));
    }
    return STATUS_SUCCESS;
}

static NTSTATUS SetInformation(HANDLE Handle, PVOID Data, ULONG Length, FILE_INFORMATION_CLASS Class)
{
    OPEN *Open = Handle;
    PFILE_RENAME_INFORMATION Rename = Data;
    ULONG Index;

    if (Fails())
        return FAILURE;
    if (Class == FileDispositionInformation && Open->Node == Lookup(LOG))
    {
        HOST_CHECK_MSG(!Unwritten, "the log goes before the disk has what it describes");
        GoneLog = *Open->Node;
    }
    else
        HOST_CHECK_MSG(!LogUnwritten, "a step is done before the disk has the log");
    Unwritten = TRUE;
    switch (Class)
    {
        case FileDispositionInformation:
            if (Open->Node->ReadOnly)
                return STATUS_CANNOT_DELETE;
            Open->Delete = ((PFILE_DISPOSITION_INFORMATION)Data)->DeleteFile;
            return STATUS_SUCCESS;
        case FileRenameInformation:
        case FileRenameInformationEx:
        case FileLinkInformation:
            /* The I/O manager's check */
            if (Length < sizeof(*Rename))
                return STATUS_INFO_LENGTH_MISMATCH;
            if (Class == FileRenameInformationEx)
                return SetName(Open->Node, Rename, FALSE, !!(Rename->Flags & FILE_RENAME_REPLACE_IF_EXISTS),
                               !!(Rename->Flags & FILE_RENAME_IGNORE_READONLY_ATTRIBUTE));
            return SetName(Open->Node, Rename, Class == FileLinkInformation, Rename->ReplaceIfExists, FALSE);
        case FileEndOfFileInformation:
            Open->Node->Size = ((PFILE_END_OF_FILE_INFORMATION)Data)->EndOfFile.LowPart;
            return STATUS_SUCCESS;
        case FileBasicInformation:
            for (Index = 0; Index < ARRAYSIZE(Nodes); Index++)
            {
                if (Nodes[Index].Id == Open->Node->Id && ((PFILE_BASIC_INFORMATION)Data)->FileAttributes)
                    Nodes[Index].ReadOnly = !!(((PFILE_BASIC_INFORMATION)Data)->FileAttributes & FILE_ATTRIBUTE_READONLY);
            }
            return STATUS_SUCCESS;
        default:
            HostFail("set class %u", Class);
    }
}

NTSTATUS NTAPI ZwSetInformationFile(HANDLE Handle, PIO_STATUS_BLOCK Io, PVOID Data, ULONG Length,
                                    FILE_INFORMATION_CLASS Class)
{
    NTSTATUS Status = SetInformation(Handle, Data, Length, Class);

    Track();
    return Status;
}

NTSTATUS NTAPI ZwReadFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Callback, PVOID Context, PIO_STATUS_BLOCK Io,
                          PVOID Data, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    NODE *Node = ((OPEN *)Handle)->Node;

    if (Fails())
        return FAILURE;
    if (Offset->QuadPart >= Node->Size)
        return STATUS_END_OF_FILE;
    Io->Information = min(Length, Node->Size - Offset->LowPart);
    RtlCopyMemory(Data, Node->Data + Offset->LowPart, Io->Information);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwWriteFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Callback, PVOID Context, PIO_STATUS_BLOCK Io,
                           PVOID Data, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    NODE *Node = ((OPEN *)Handle)->Node;

    if (Fails())
        return FAILURE;
    HOST_CHECK(Offset->QuadPart + Length <= sizeof(Node->Data));
    RtlCopyMemory(Node->Data + Offset->LowPart, Data, Length);
    Node->Size = max(Node->Size, Offset->LowPart + Length);
    Io->Information = Length;
    if (Node == Lookup(LOG))
    {
        HOST_CHECK_MSG(!Unwritten, "the log says that steps are done before the disk has them");
        LogUnwritten = TRUE;
    }
    else
        Unwritten = TRUE;
    Track();
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI ZwFlushBuffersFile(HANDLE Handle, PIO_STATUS_BLOCK Io)
{
    ULONG Index;

    LogUnwritten = FALSE;
    if (Fails())
        return FAILURE;
    for (Index = 0; Index < WriteCount; Index++)
        Writes[Index].InDisk |= Writes[Index].Changed[((OPEN *)Handle)->Node - Nodes];
    EmptyDiskCache();
    return MediaStatus;
}

NTSTATUS NTAPI ZwQueryDirectoryFile(HANDLE Handle, HANDLE Event, PIO_APC_ROUTINE Callback, PVOID Context,
                                    PIO_STATUS_BLOCK Io, PVOID Data, ULONG Size, FILE_INFORMATION_CLASS Class,
                                    BOOLEAN Single, PUNICODE_STRING Pattern, BOOLEAN Restart)
{
    PFILE_DIRECTORY_INFORMATION Entry = Data;
    PFILE_ID_BOTH_DIR_INFORMATION IdEntry = Data;
    OPEN *Open = Handle;
    ULONG Parent = wcslen(Open->Node->Path);
    PCWSTR Name = NULL;

    HOST_CHECK((Class == FileDirectoryInformation || Class == FileIdBothDirectoryInformation) && Single && !Pattern &&
               Open->Node->Directory);
    if (Fails())
        return FAILURE;
    if (BadIndex)
        return STATUS_FILE_CORRUPT_ERROR;
    if (Restart)
        Open->Cursor = 0;
    RtlZeroMemory(Data, Class == FileDirectoryInformation ? sizeof(*Entry) : sizeof(*IdEntry));
    while (!Name && Open->Cursor < ARRAYSIZE(Nodes) + 2)
    {
        NODE *Node = &Nodes[Open->Cursor - 2];

        if (Open->Cursor < 2)
            Name = Open->Cursor ? L".." : L".";
        else if (Node->Used && !_wcsnicmp(Node->Path, Open->Node->Path, Parent) && Node->Path[Parent] == L'\\' &&
                 !wcschr(Node->Path + Parent + 1, L'\\'))
        {
            Name = Node->Path + Parent + 1;
            if (Class == FileIdBothDirectoryInformation)
                IdEntry->FileId.QuadPart = Node->Id;
        }
        /* Both classes have the attributes and the length at the same place */
        if (Name)
            Entry->FileAttributes = Open->Cursor < 2 || Node->Directory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
        Open->Cursor++;
    }
    if (!Name)
        return STATUS_NO_MORE_FILES;
    Entry->FileNameLength = wcslen(Name) * sizeof(WCHAR);
    RtlCopyMemory(Class == FileDirectoryInformation ? Entry->FileName : IdEntry->FileName, Name, Entry->FileNameLength);
    return STATUS_SUCCESS;
}

static VOID Change(PNTFS_TXF_TRANSACTION Txf, PNTFS_TXF_CHANGE Entry, NTFS_TXF_KIND Kind, ULONGLONG Id, PCWSTR Name,
                   PCWSTR From, PCWSTR Physical)
{
    if (!(LoggedKinds & (1u << Kind)))
        return;
    RtlZeroMemory(Entry, sizeof(*Entry));
    Entry->Kind = Kind;
    if (WrongName)
        Name = WrongName;
    if (WrongSource)
        From = *WrongSource ? WrongSource : NULL;
    Entry->Identity = Id;
    RtlInitUnicodeString(&Entry->Name, Name);
    RtlInitUnicodeString(&Entry->Source, From);
    RtlInitUnicodeString(&Entry->Physical, Physical);
    InsertTailList(&Txf->Changes, &Entry->Link);
}

static PNTFS_TXF_LOG_HEADER SaveLog(PNTFS_TXF_TRANSACTION Txf, ULONG State)
{
    NODE *Log = AddFile(LOG, 41, 'g');

    HOST_CHECK(Txf->LogSize <= sizeof(Log->Data));
    RtlCopyMemory(Log->Data, Txf->Log, Txf->LogSize);
    Log->Size = Txf->LogSize;
    ExFreePoolWithTag(Txf->Log, TAG_NTFS_TXF);
    Txf->Log = NULL;
    ((PNTFS_TXF_LOG_HEADER)Log->Data)->State = State;
    FailCall = 0;
    Unwritten = LogUnwritten = StartTransaction = FALSE;
    return (PNTFS_TXF_LOG_HEADER)Log->Data;
}

/* The volume as a crash leaves it: a log of one change of each kind and the staged files it names */
static PNTFS_TXF_LOG_HEADER Crash(ULONG State)
{
    NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume };
    NTFS_TXF_CHANGE Changes[6];

    RtlZeroMemory(Nodes, sizeof(Nodes));
    AddFile(L"\\", 5, 0);
    AddFile(STAGING, 6, 0);
    AddFile(STAGING L"\\1.tmp", 11, 'c');
    AddFile(STAGING L"\\2.tmp", 21, 'n');
    AddFile(STAGING L"\\3.tmp", 31, 'x');
    AddFile(L"\\shadow", 12, 'o');
    AddFile(L"\\gone", 13, 'd');
    AddFile(L"\\old", 14, 'r');
    AddFile(L"\\file", 15, 'l');

    NtfsTxfFreeString(&Volume.TxfDeviceName);
    NtfsTxfInitializeVolume(&Volume);
    HOST_CHECK(Volume.TxfRecoveryPending);
    InitializeListHead(&Txf.Changes);
    Change(&Txf, &Changes[0], NtfsTxfCreated, 0, L"\\new", NULL, STAGING L"\\1.tmp");
    Change(&Txf, &Changes[1], NtfsTxfShadow, 12, L"\\shadow", NULL, STAGING L"\\2.tmp");
    Change(&Txf, &Changes[2], NtfsTxfDeleted, 13, L"\\gone", NULL, NULL);
    Change(&Txf, &Changes[3], NtfsTxfRenamed, 14, L"\\renamed", L"\\old", NULL);
    Change(&Txf, &Changes[4], NtfsTxfLinked, 15, L"\\link", L"\\file", NULL);
    Change(&Txf, &Changes[5], NtfsTxfLocked, 15, L"\\file", NULL, NULL);
    HOST_CHECK(NtfsTxfBuildLog(&Txf) == STATUS_SUCCESS && Txf.Log->Count == (ULONG)__builtin_popcount(LoggedKinds & ~(1u << NtfsTxfLocked)));
    return SaveLog(&Txf, State);
}

/* What the volume keeps of the logs it could not finish */
static LONG Kept(VOID)
{
    LONG Count = Volume.TxfDeviceName.Buffer != NULL;
    PLIST_ENTRY Entry, Change;

    for (Entry = Volume.TxfUnfinished.Flink; Entry != &Volume.TxfUnfinished; Entry = Entry->Flink)
    {
        PNTFS_TXF_TRANSACTION Txf = CONTAINING_RECORD(Entry, NTFS_TXF_TRANSACTION, Link);

        /* The others are those of the test */
        if (Txf->Transaction)
            continue;
        Count++;
        for (Change = Txf->Changes.Flink; Change != &Txf->Changes; Change = Change->Flink)
            Count++;
    }
    return Count;
}

/* An open that no transaction makes */
static NTSTATUS Open(ULONGLONG Id, ACCESS_MASK Access, ULONG Disposition)
{
    IO_SECURITY_CONTEXT Security = { .DesiredAccess = Access };
    StreamContextBlock Stream = { .FileReference = Id };
    FileContextBlock File = { .StreamCB = &Stream };
    IO_STACK_LOCATION Stack = { 0 };
    NTFS_TXF_OPEN Txf = { 0 };

    RtlInitUnicodeString(&File.FileName, L"\\any");
    Stack.Parameters.Create.SecurityContext = &Security;
    Stack.Parameters.Create.Options = Disposition << 24;
    return NtfsTxfCheckOpen(&Volume, &File, &Stack, &Txf);
}

static NTSTATUS Recover(VOID)
{
    LONG Allocated = HostPoolAllocations - HostPoolFrees - Kept();
    NTSTATUS Status;
    ULONG Index;

    Calls = 0;
    Status = NtfsTxfRecoverIfPending(&Volume, &Device);
    FailCall = 0;
    PoolFailed = HostPoolFailAfter == -1;
    HostPoolFailAfter = -1;
    HOST_CHECK(!Locked && !Volume.TxfRecoveryThread && !KeAreApcsDisabled());
    HOST_CHECK(HostPoolAllocations - HostPoolFrees - Kept() == Allocated);
    HOST_CHECK(Volume.TxfRecoveryPending || (IsListEmpty(&Volume.TxfUnfinished) && !Volume.TxfUnfinishedUnknown));
    for (Index = 0; Index < ARRAYSIZE(Opens); Index++)
        HOST_CHECK(!Opens[Index].Node);
    HOST_CHECK_MSG(!NT_SUCCESS(Status) || !Unwritten, "recovery succeeds before the disk has its result");
    return Status;
}

static BOOLEAN Is(PCWSTR Path, ULONGLONG Id)
{
    NODE *Node = Lookup(Path);

    return Id ? Node && Node->Id == Id : !Node;
}

static BOOLEAN Before(VOID)
{
    return Is(L"\\new", 0) && Lookup(L"\\shadow")->Data[0] == 'o' && Is(L"\\gone", 13) && Is(L"\\old", 14) &&
           Is(L"\\renamed", 0) && Is(L"\\link", 0) && Is(L"\\file", 15);
}

static BOOLEAN After(VOID)
{
    return Is(L"\\new", 11) && Lookup(L"\\shadow")->Data[0] == 'n' && Is(L"\\shadow", 12) && Is(L"\\gone", 0) &&
           Is(L"\\old", 0) && Is(L"\\renamed", 14) && Is(L"\\link", 15) && Is(L"\\file", 15) &&
           Lookup(L"\\shadow")->Size == 1;
}

static BOOLEAN StagingIsEmpty(VOID)
{
    return Is(LOG, 0) && Is(STAGING L"\\1.tmp", 0) && Is(STAGING L"\\2.tmp", 0) && Is(STAGING L"\\3.tmp", 0) &&
           Is(STAGING, 6);
}

/* Every call and every allocation fails once. Until the log is gone, the next try has to finish the work */
static ULONG CheckFailures(BOOLEAN Pool)
{
    ULONG Step, Retries = 0;

    for (Step = 0;; Step++)
    {
        NTSTATUS Status;
        BOOLEAN Hit;

        HOST_CHECK(Step < 200);
        Crash(NTFS_TXF_LOG_COMMITTED);
        if (Pool)
            HostPoolFailAfter = Step;
        else
            FailCall = Step + 1;
        Status = Recover();
        Hit = Pool ? PoolFailed : Calls > Step;
        HOST_CHECK_MSG(NT_SUCCESS(Status) == !Volume.TxfRecoveryPending, "step %u: 0x%08x", Step, Status);
        if (Volume.TxfRecoveryPending)
        {
            Retries++;
            HOST_CHECK_MSG(!Is(LOG, 0) || After(), "step %u: the log is gone too early", Step);
            HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending);
        }
        HOST_CHECK_MSG(After() && Is(LOG, 0), "step %u: not everything was applied", Step);
        if (!Hit)
        {
            HOST_CHECK(StagingIsEmpty() && Step > 10);
            return Retries;
        }
    }
}

static VOID CheckCorrupt(PCSTR Name)
{
    HOST_CHECK_MSG(Recover() == STATUS_FILE_CORRUPT_ERROR, "%s", Name);
    HOST_CHECK_MSG(Volume.TxfRecoveryPending && Before() && Is(LOG, 41) && Is(STAGING L"\\1.tmp", 11), "%s", Name);
}

/* A step whose flush failed is skipped by the next try, which still has to flush before it deletes the log */
static VOID CheckOneKind(NTFS_TXF_KIND Kind)
{
    ULONG Step;
    BOOLEAN Hit;

    LoggedKinds = 1u << Kind;
    for (Step = 1, Hit = TRUE; Hit; Step++)
    {
        Crash(NTFS_TXF_LOG_COMMITTED);
        FailCall = Step;
        Recover();
        Hit = Calls >= Step;
        HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && Is(LOG, 0), "kind %u, step %u", Kind, Step);
    }
    LoggedKinds = 0x3F;
}

static VOID CheckWrongName(NTFS_TXF_KIND Kind, PCWSTR Name, PCWSTR Source)
{
    LoggedKinds = 1u << Kind;
    WrongName = Name;
    WrongSource = Source;
    Crash(NTFS_TXF_LOG_COMMITTED);
    WrongName = WrongSource = NULL;
    CheckCorrupt("name");
    LoggedKinds = 0x3F;
}

static VOID Checksum(PNTFS_TXF_LOG_HEADER Log)
{
    Log->Checksum = RtlComputeCrc32(0, (PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE, Log->RecordBytes);
}

/* A rename or a link that takes the name of another file */
typedef struct
{
    PCSTR What;
    NTFS_TXF_KIND Kind;
    PCWSTR Name;
    ULONGLONG Old; /* The file the name has before; 51 is the source itself */
    BOOLEAN ReadOnly, Unpaired;
    BOOLEAN Short; /* The name is the short one of the source. The file keeps both, as after a rename outside. */
} PAIR;

static VOID SetPair(const PAIR *Pair, PNTFS_TXF_TRANSACTION Txf, PNTFS_TXF_CHANGE Changes)
{
    RtlZeroMemory(Nodes, sizeof(Nodes));
    AddFile(L"\\", 5, 0);
    AddFile(STAGING, 6, 0);
    AddFile(Pair->Name, Pair->Old, 'o')->ReadOnly = Pair->ReadOnly;
    if (Pair->Short)
        Lookup(Pair->Name)->Long = L"\\source";
    AddFile(L"\\source", 51, 'n');
    NtfsTxfFreeString(&Volume.TxfDeviceName);
    NtfsTxfInitializeVolume(&Volume);
    InitializeListHead(&Txf->Changes);
    Change(Txf, &Changes[0], NtfsTxfDeleted, Pair->Old, Pair->Name, NULL, NULL);
    Change(Txf, &Changes[1], Pair->Kind, 51, Pair->Name, L"\\source", NULL);
    Changes[0].Replaced = !Pair->Unpaired;
}

static PNTFS_TXF_LOG_HEADER CrashPair(const PAIR *Pair, ULONG State)
{
    NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume };
    NTFS_TXF_CHANGE Changes[2];

    SetPair(Pair, &Txf, Changes);
    HOST_CHECK(NtfsTxfBuildLog(&Txf) == STATUS_SUCCESS && Txf.Log->Count == 2);
    return SaveLog(&Txf, State);
}

static BOOLEAN PairBefore(const PAIR *Pair)
{
    return Is(Pair->Name, Pair->Old) && Is(L"\\source", 51);
}

static BOOLEAN PairAfter(const PAIR *Pair)
{
    return Is(Pair->Name, 51) && Is(L"\\source", Pair->Kind == NtfsTxfLinked || Pair->Short ? 51 : 0);
}

/* The system stops at each call, or has no memory at each allocation. Commit: in the commit itself, not in a replay */
static VOID CheckPair(const PAIR *Pair, BOOLEAN Pool, BOOLEAN Commit)
{
    ULONG Step, Failed = 0;
    BOOLEAN Hit;

    for (Step = 0, Hit = TRUE; Hit; Step++)
    {
        NTSTATUS Status;

        HOST_CHECK(Step < 200);
        CrashPair(Pair, NTFS_TXF_LOG_COMMITTED);
        if (Commit)
        {
            UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(DEVICE);
            NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume, .Prepared = TRUE };
            NTFS_TXF_CHANGE Changes[2];
            NODE Log = *Lookup(LOG);

            SetPair(Pair, &Txf, Changes);
            Nodes[ARRAYSIZE(Nodes) - 1] = Log;
            HOST_CHECK(NtfsTxfCopy(&Volume.TxfDeviceName, &DeviceName) == STATUS_SUCCESS);
            Calls = 0;
            if (Pool)
                HostPoolFailAfter = Step;
            else
                FailCall = Step + 1;
            Locked = TRUE;
            Volume.TxfRecoveryThread = PsGetCurrentThread();
            Status = NtfsTxfApply(&Txf) ? STATUS_SUCCESS : FAILURE;
            Volume.TxfRecoveryThread = NULL;
            Locked = FALSE;
            FailCall = 0;
            PoolFailed = HostPoolFailAfter == -1;
            HostPoolFailAfter = -1;
        }
        else
        {
            if (Pool)
                HostPoolFailAfter = Step;
            else
                FailCall = Step + 1;
            Status = Recover();
        }
        Hit = Pool ? PoolFailed : Calls > Step;
        /* A name of the source itself is the one thing the driver does in two steps. The source is there meanwhile. */
        HOST_CHECK_MSG(PairBefore(Pair) || PairAfter(Pair) || (Pair->Old == 51 && Is(L"\\source", 51)),
                       "%s, %s, %s %u: the old file is lost and the new one is not there", Pair->What,
                       Commit ? "commit" : "replay", Pool ? "allocation" : "call", Step);
        if (NT_SUCCESS(Status))
            HOST_CHECK_MSG(PairAfter(Pair), "%s, step %u: success, but not done", Pair->What, Step);
        Failed += !NT_SUCCESS(Status);
        HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && PairAfter(Pair) && Is(LOG, 0),
                       "%s, step %u: the next start does not finish it", Pair->What, Step);
    }
    HOST_CHECK(Failed != 0);
}

static VOID CheckPairs(VOID)
{
    static const PAIR Pairs[] =
    {
        {"rename", NtfsTxfRenamed, L"\\target", 50},
        {"link", NtfsTxfLinked, L"\\target", 50},
        {"rename over a read-only file", NtfsTxfRenamed, L"\\target", 50, TRUE},
        {"link over a read-only file", NtfsTxfLinked, L"\\target", 50, TRUE},
        {"rename to one character", NtfsTxfRenamed, L"\\t", 50},
        {"link of one character", NtfsTxfLinked, L"\\t", 50},
        {"rename to another name of the file", NtfsTxfRenamed, L"\\target", 51},
        {"link to another name of the file", NtfsTxfLinked, L"\\target", 51},
        {"rename to the short name of the file", NtfsTxfRenamed, L"\\target", 51, .Short = TRUE},
        {"link to the short name of the file", NtfsTxfLinked, L"\\target", 51, .Short = TRUE},
    };
    static const PAIR Old = {"a log of an older driver", NtfsTxfRenamed, L"\\target", 50, .Unpaired = TRUE};
    PNTFS_TXF_LOG_HEADER Log;
    PNTFS_TXF_LOG_RECORD First, Next;
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Pairs); Index++)
    {
        const PAIR *Pair = &Pairs[Index];

        CheckPair(Pair, FALSE, FALSE);
        CheckPair(Pair, TRUE, FALSE);
        CheckPair(Pair, FALSE, TRUE);
        CheckPair(Pair, TRUE, TRUE);

        CrashPair(Pair, NTFS_TXF_LOG_PREPARED);
        HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && PairBefore(Pair) && Is(LOG, 0), "%s: not committed", Pair->What);

        /* No source to take the place, or another file there: the old file stays. Another file in its place does, too. */
        CrashPair(Pair, NTFS_TXF_LOG_COMMITTED);
        Lookup(L"\\source")->Used = FALSE;
        HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && Is(Pair->Name, Pair->Old), "%s: no source", Pair->What);
        CrashPair(Pair, NTFS_TXF_LOG_COMMITTED);
        Lookup(L"\\source")->Id = 99;
        HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && Is(Pair->Name, Pair->Old) && Is(L"\\source", 99),
                       "%s: another source", Pair->What);
        CrashPair(Pair, NTFS_TXF_LOG_COMMITTED);
        Lookup(Pair->Name)->Id = 98;
        Recover();
        HOST_CHECK_MSG(Is(Pair->Name, 98) && Is(L"\\source", 51), "%s: another target", Pair->What);

        /* Somebody has the old file open: nothing is done until it is closed */
        if (Pair->Old != 51)
        {
            CrashPair(Pair, NTFS_TXF_LOG_COMMITTED);
            Lookup(Pair->Name)->Opened = TRUE;
            HOST_CHECK_MSG(Recover() == STATUS_ACCESS_DENIED && Volume.TxfRecoveryPending && PairBefore(Pair),
                           "%s: open", Pair->What);
            if (Lookup(Pair->Name))
                Lookup(Pair->Name)->Opened = FALSE;
            HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && PairAfter(Pair), "%s: closed", Pair->What);
        }
    }

    CrashPair(&Old, NTFS_TXF_LOG_COMMITTED);
    HOST_CHECK(Recover() == STATUS_SUCCESS && PairAfter(&Old) && Is(LOG, 0));

    for (Index = 0; Index < 4; Index++)
    {
        Log = CrashPair(&Pairs[0], NTFS_TXF_LOG_COMMITTED);
        First = (PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE);
        Next = (PNTFS_TXF_LOG_RECORD)((PUCHAR)First + ALIGN_UP_BY(sizeof(*First) + First->NameLength, sizeof(ULONGLONG)));
        HOST_CHECK(Next->Kind == NtfsTxfRenamed && Next->Identity == 51);
        if (Index == 0)
            Log->Count = 1;
        else if (Index == 1)
            Next->Kind = NtfsTxfDeleted;
        else if (Index == 2)
            ((PWCHAR)(Next + 1))[1] = L'#';
        else
            Next->Flags = First->Flags;
        Checksum(Log);
        HOST_CHECK_MSG(Recover() == STATUS_FILE_CORRUPT_ERROR && PairBefore(&Pairs[0]) && Is(LOG, 41), "half a pair, %u", Index);
    }
}

/* The steps of a transaction in which a later one gives a file the name an earlier one looked for */
typedef struct
{
    PCSTR What;
    struct { PCWSTR Name; ULONGLONG Id; } Before[4], After[4];
    struct { NTFS_TXF_KIND Kind; ULONGLONG Id; PCWSTR Name, Source, Physical; BOOLEAN Replaced; } Steps[5];
    ULONGLONG Written; /* The file that gets the data of the staged one */
} CHAIN;

/* The number of records that are done, as the log has it on the disk. Older drivers leave it 0. */
#define APPLIED(Log) (((PULONG)(Log))[6])

/* The file of a transaction that is not done goes away with it */
static BOOLEAN IsStaged(PCWSTR Name)
{
    return wcsncmp(Name, STAGING, ARRAYSIZE(STAGING) - 1) == 0;
}

static BOOLEAN ChainIs(const CHAIN *Chain, BOOLEAN After)
{
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Chain->Before); Index++)
    {
        PCWSTR Name = After ? Chain->After[Index].Name : Chain->Before[Index].Name;

        if (Name && !IsStaged(Name) && !Is(Name, After ? Chain->After[Index].Id : Chain->Before[Index].Id))
            return FALSE;
    }
    for (Index = 0; Chain->Written && Index < ARRAYSIZE(Nodes); Index++)
    {
        if (Nodes[Index].Used && Nodes[Index].Id == Chain->Written &&
            (Nodes[Index].Size != 1 || Nodes[Index].Data[0] != (After ? 's' : 'f')))
        {
            return FALSE;
        }
    }
    return TRUE;
}

static VOID CheckNothingLost(const CHAIN *Chain, PCSTR How, ULONG Step)
{
    ULONG Index, Node;

    for (Index = 0; Index < ARRAYSIZE(Chain->Before) && Chain->Before[Index].Name; Index++)
    {
        for (Node = 0; Node < ARRAYSIZE(Nodes); Node++)
        {
            if (Nodes[Node].Used && Nodes[Node].Id == Chain->Before[Index].Id)
                break;
        }
        HOST_CHECK_MSG(Node < ARRAYSIZE(Nodes) || !Chain->Before[Index].Id || IsStaged(Chain->Before[Index].Name), "%s, %s %u: file %u is lost", Chain->What, How, Step,
                       (ULONG)Chain->Before[Index].Id);
    }
}

static VOID AddBefore(const CHAIN *Chain)
{
    ULONG Index;

    RtlZeroMemory(Nodes, sizeof(Nodes));
    AddFile(L"\\", 5, 0);
    AddFile(STAGING, 6, 0);
    for (Index = 0; Index < ARRAYSIZE(Chain->Before) && Chain->Before[Index].Name; Index++)
    {
        if (Chain->Before[Index].Id)
            AddFile(Chain->Before[Index].Name, Chain->Before[Index].Id, IsStaged(Chain->Before[Index].Name) ? 's' : 'f');
    }
}

static PNTFS_TXF_LOG_HEADER SetChain(const CHAIN *Chain, PNTFS_TXF_TRANSACTION Txf, PNTFS_TXF_CHANGE Changes, ULONG State)
{
    PNTFS_TXF_LOG_HEADER Log;
    ULONG Index;

    AddBefore(Chain);
    NtfsTxfFreeString(&Volume.TxfDeviceName);
    NtfsTxfInitializeVolume(&Volume);
    InitializeListHead(&Txf->Changes);
    for (Index = 0; Index < ARRAYSIZE(Chain->Steps) && Chain->Steps[Index].Name; Index++)
    {
        Change(Txf, &Changes[Index], Chain->Steps[Index].Kind, Chain->Steps[Index].Id, Chain->Steps[Index].Name,
               Chain->Steps[Index].Source, Chain->Steps[Index].Physical);
        Changes[Index].Replaced = Chain->Steps[Index].Replaced;
    }
    HOST_CHECK(NtfsTxfBuildLog(Txf) == STATUS_SUCCESS);
    Log = Txf->Log;
    Index = Txf->LogSize;
    SaveLog(Txf, State);
    if (State == NTFS_TXF_LOG_COMMITTED)
        return (PNTFS_TXF_LOG_HEADER)Lookup(LOG)->Data;
    /* The transaction is prepared and keeps the log */
    Log = ExAllocatePoolZero(PagedPool, Index, TAG_NTFS_TXF);
    RtlCopyMemory(Log, Lookup(LOG)->Data, Index);
    Txf->Log = Log;
    return Log;
}

static NTSTATUS CommitChain(PNTFS_TXF_TRANSACTION Txf)
{
    UNICODE_STRING DeviceName = RTL_CONSTANT_STRING(DEVICE);
    LONG After = HostPoolFailAfter;

    HostPoolFailAfter = -1;
    HOST_CHECK(NtfsTxfCopy(&Volume.TxfDeviceName, &DeviceName) == STATUS_SUCCESS);
    HOST_CHECK(OpenNode(Lookup(LOG), 0, &Txf->LogHandle) == STATUS_SUCCESS);
    InsertTailList(&Volume.TxfTransactions, &Txf->Link);
    Volume.TxfActiveCount = 1;
    Volume.TxfRecoveryPending = FALSE;
    HostPoolFailAfter = After;
    Calls = 0;
    Locked = TRUE;
    Volume.TxfRecoveryThread = PsGetCurrentThread();
    NtfsTxfEnd(Txf, TRUE);
    Volume.TxfRecoveryThread = NULL;
    Locked = FALSE;
    FailCall = 0;
    PoolFailed = HostPoolFailAfter == -1;
    HostPoolFailAfter = -1;
    HOST_CHECK(!Txf->LogHandle && !Volume.TxfActiveCount);
    if (Txf->Log)
        ExFreePoolWithTag(Txf->Log, TAG_NTFS_TXF);
    return Volume.TxfRecoveryPending ? FAILURE : STATUS_SUCCESS;
}

/* One call or one allocation fails, or the system stops at a call: in the commit, or in the replay after it */
static VOID CheckChain(const CHAIN *Chain, BOOLEAN Commit, BOOLEAN Pool, BOOLEAN Stop)
{
    PCSTR How = Commit ? (Pool ? "commit, allocation" : Stop ? "commit, stopped at call" : "commit, call")
                       : (Pool ? "replay, allocation" : Stop ? "replay, stopped at call" : "replay, call");
    ULONG Step;
    BOOLEAN Hit;

    for (Step = 0, Hit = TRUE; Hit; Step++)
    {
        NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume, .Id = 1, .Prepared = TRUE, .References = 2, .Transaction = (PVOID)&Disk };
        NTFS_TXF_CHANGE Changes[ARRAYSIZE(Chain->Steps)];
        NTSTATUS Status;
        ULONG Index;

        HOST_CHECK(Step < 300);
        SetChain(Chain, &Txf, Changes, Commit ? NTFS_TXF_LOG_PREPARED : NTFS_TXF_LOG_COMMITTED);
        if (Pool)
            HostPoolFailAfter = Step;
        else
            FailCall = Step + 1;
        FailOn = Stop;
        Status = Commit ? CommitChain(&Txf) : Recover();
        FailOn = FALSE;
        Hit = Pool ? PoolFailed : Calls > Step;
        CheckNothingLost(Chain, How, Step);
        if (NT_SUCCESS(Status) && !Stop)
            HOST_CHECK_MSG(ChainIs(Chain, TRUE), "%s, %s %u: success, but not done", Chain->What, How, Step);

        /* The next start finds the log, if it is still there */
        Volume.TxfRecoveryPending = TRUE;
        Unwritten = LogUnwritten = FALSE;
        Status = Recover();
        CheckNothingLost(Chain, How, Step);
        HOST_CHECK_MSG(Status == STATUS_SUCCESS && Is(LOG, 0), "%s, %s %u: the next start fails with %x", Chain->What, How,
                       Step, Status);
        HOST_CHECK_MSG(ChainIs(Chain, TRUE) || (Commit && Stop && ChainIs(Chain, FALSE)),
                       "%s, %s %u: the next start does not finish it", Chain->What, How, Step);
        if (Hit)
            continue;

        /* The deletion of the log did not reach the disk. The log is done, whatever became of the files since. */
        for (Index = 0; Index < 2; Index++)
        {
            NODE Saved[ARRAYSIZE(Nodes)];

            if (Index)
                AddBefore(Chain);
            HOST_CHECK(GoneLog.Used);
            if (!Lookup(STAGING))
                AddFile(STAGING, 6, 0);
            *AddFile(L"\\x", 1, 'x') = GoneLog;
            RtlCopyMemory(Saved, Nodes, sizeof(Nodes));
            Volume.TxfRecoveryPending = TRUE;
            HOST_CHECK(Recover() == STATUS_SUCCESS && Is(LOG, 0));
            HOST_CHECK_MSG(ChainIs(Chain, !Index), "%s, %s: a log that was done is applied again, %u", Chain->What, How, Index);
        }
    }
}

/*
 * The power fails at a call, or only that call fails and the power does after the last one. The disk has any of the writes
 * it did not have to store yet.
 */
static VOID CheckPowerCuts(const CHAIN *Chain, BOOLEAN Commit, BOOLEAN Stop)
{
    PCSTR How = Commit ? (Stop ? "commit, power cut at call" : "commit, power cut after failed call")
                       : (Stop ? "replay, power cut at call" : "replay, power cut after failed call");
    ULONG Step, Set;
    BOOLEAN Hit;

    for (Step = 0, Hit = TRUE; Hit; Step++)
    {
        NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume, .Id = 1, .Prepared = TRUE, .References = 2, .Transaction = (PVOID)&Disk };
        NTFS_TXF_CHANGE Changes[ARRAYSIZE(Chain->Steps)];

        HOST_CHECK(Step < 300);
        SetChain(Chain, &Txf, Changes, Commit ? NTFS_TXF_LOG_PREPARED : NTFS_TXF_LOG_COMMITTED);
        StartTracking();
        FailCall = Step + 1;
        FailOn = Stop;
        if (Commit)
            CommitChain(&Txf);
        else
            Recover();
        FailOn = FALSE;
        Hit = Calls > Step;

        for (Set = 0; CutPower(Set); Set++)
        {
            NODE *Log = Lookup(LOG);
            BOOLEAN Done = !Log || ((PNTFS_TXF_LOG_HEADER)Log->Data)->State == NTFS_TXF_LOG_COMMITTED;
            NTSTATUS Status;

            HOST_CHECK(Set < 1024);
            Volume.TxfRecoveryPending = TRUE;
            Unwritten = LogUnwritten = FALSE;
            Status = Recover();
            CheckNothingLost(Chain, How, Step);
            HOST_CHECK_MSG(Status == STATUS_SUCCESS && Is(LOG, 0) && ChainIs(Chain, Done),
                           "%s, %s %u, writes %x: the next start gives %x and not the files %s the transaction", Chain->What,
                           How, Step, Set, Status, Done ? "after" : "before");
        }
    }
}

/* A disk that cannot be told to empty its cache has none */
static VOID CheckNoDiskCache(const CHAIN *Chain, BOOLEAN Commit)
{
    NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume, .Id = 1, .Prepared = TRUE, .References = 2, .Transaction = (PVOID)&Disk };
    NTFS_TXF_CHANGE Changes[ARRAYSIZE(Chain->Steps)];
    NTSTATUS Status;

    SetChain(Chain, &Txf, Changes, Commit ? NTFS_TXF_LOG_PREPARED : NTFS_TXF_LOG_COMMITTED);
    MediaStatus = STATUS_INVALID_DEVICE_REQUEST;
    Status = Commit ? CommitChain(&Txf) : Recover();
    MediaStatus = STATUS_SUCCESS;
    HOST_CHECK_MSG(Status == STATUS_SUCCESS && ChainIs(Chain, TRUE) && Is(LOG, 0) &&
                   ((PNTFS_TXF_LOG_HEADER)GoneLog.Data)->State == NTFS_TXF_LOG_COMMITTED &&
                   APPLIED(GoneLog.Data) == ((PNTFS_TXF_LOG_HEADER)GoneLog.Data)->Count,
                   "%s, %u: a disk without a cache fails with %x", Chain->What, Commit, Status);
}

static VOID CheckChains(VOID)
{
    static const CHAIN Chains[] =
    {
        {"a deleted name for another link of the file", {{L"\\b", 50}, {L"\\e", 50}}, {{L"\\b", 50}, {L"\\e", 0}},
         {{NtfsTxfDeleted, 50, L"\\b"}, {NtfsTxfRenamed, 50, L"\\b", L"\\e"}}},
        {"a replaced name for another link of the file", {{L"\\b", 50}, {L"\\c", 52}, {L"\\e", 50}},
         {{L"\\b", 50}, {L"\\c", 52}, {L"\\e", 0}},
         {{NtfsTxfDeleted, 50, L"\\b", .Replaced = TRUE}, {NtfsTxfRenamed, 52, L"\\b", L"\\c"},
          {NtfsTxfRenamed, 52, L"\\c", L"\\b"}, {NtfsTxfRenamed, 50, L"\\b", L"\\e"}}},
        {"two replaced names", {{L"\\b", 50}, {L"\\c", 52}, {L"\\e", 50}}, {{L"\\b", 50}, {L"\\c", 0}, {L"\\e", 0}, {L"\\d", 52}},
         {{NtfsTxfLinked, 52, L"\\d", L"\\c"}, {NtfsTxfDeleted, 50, L"\\b", .Replaced = TRUE},
          {NtfsTxfRenamed, 52, L"\\b", L"\\c"}, {NtfsTxfDeleted, 52, L"\\b", .Replaced = TRUE},
          {NtfsTxfRenamed, 50, L"\\b", L"\\e"}}},
        {"two new files", {{L"\\l", 0}, {L"\\m", 0}, {STAGING L"\\1.tmp", 11}, {STAGING L"\\2.tmp", 12}},
         {{L"\\l", 11}, {L"\\m", 12}},
         {{NtfsTxfCreated, 11, L"\\l", NULL, STAGING L"\\1.tmp"}, {NtfsTxfCreated, 12, L"\\m", NULL, STAGING L"\\2.tmp"}}},
        {"a new file for the name of a link", {{L"\\b", 50}, {L"\\l", 0}, {STAGING L"\\1.tmp", 11}}, {{L"\\b", 50}, {L"\\l", 11}},
         {{NtfsTxfLinked, 50, L"\\l", L"\\b"}, {NtfsTxfDeleted, 50, L"\\l"},
          {NtfsTxfCreated, 11, L"\\l", NULL, STAGING L"\\1.tmp"}}},
        {"new data for a file that is renamed", {{L"\\b", 50}, {L"\\d", 0}, {STAGING L"\\1.tmp", 21}}, {{L"\\b", 0}, {L"\\d", 50}},
         {{NtfsTxfShadow, 50, L"\\b", NULL, STAGING L"\\1.tmp"}, {NtfsTxfRenamed, 50, L"\\d", L"\\b"}}, .Written = 50},
    };
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Chains) * 6; Index++)
        CheckChain(&Chains[Index / 6], Index % 2, Index % 6 / 2 == 1, Index % 6 / 2 == 2);

    for (Index = 0; Index < ARRAYSIZE(Chains) * 2; Index++)
    {
        CheckPowerCuts(&Chains[Index / 2], Index % 2, TRUE);
        CheckPowerCuts(&Chains[Index / 2], Index % 2, FALSE);
        CheckNoDiskCache(&Chains[Index / 2], Index % 2);
    }

    /* More than there is, and a place between the two changes of one step */
    for (Index = 0; Index < 2; Index++)
    {
        NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume };
        NTFS_TXF_CHANGE Changes[ARRAYSIZE(Chains[1].Steps)];

        APPLIED(SetChain(&Chains[1], &Txf, Changes, NTFS_TXF_LOG_COMMITTED)) = Index ? 5 : 1;
        HOST_CHECK_MSG(Recover() == STATUS_FILE_CORRUPT_ERROR && ChainIs(&Chains[1], FALSE) && Is(LOG, 41),
                       "a wrong number of steps done, %u", Index);
    }
}

/* The files a log still writes into keep their data until it is done. SHADOW as the file system numbers it. */
#define SHADOW ((7ULL << 48) | 12)
#define OTHER ((7ULL << 48) | 15)
#define WRITABLE(Id) (Open(Id, FILE_WRITE_DATA, FILE_OPEN) == STATUS_SUCCESS)

static VOID CheckGuarded(PCSTR How)
{
    HOST_CHECK_MSG(Volume.TxfRecoveryPending, "%s: not pending", How);
    HOST_CHECK_MSG(Open(SHADOW, FILE_WRITE_DATA, FILE_OPEN) == STATUS_SHARING_VIOLATION &&
                   Open(SHADOW, DELETE, FILE_OPEN) == STATUS_SHARING_VIOLATION &&
                   Open(SHADOW, FILE_READ_DATA, FILE_OVERWRITE) == STATUS_SHARING_VIOLATION, "%s: the file can be changed", How);
    HOST_CHECK_MSG(Open(SHADOW, FILE_READ_DATA | FILE_EXECUTE, FILE_OPEN) == STATUS_SUCCESS, "%s: the file cannot be read", How);
}

static PNTFS_TXF_LOG_HEADER CrashShadow(ULONG State)
{
    PNTFS_TXF_LOG_HEADER Log;

    LoggedKinds = (1u << NtfsTxfShadow) | (1u << NtfsTxfDeleted);
    Log = Crash(State);
    LoggedKinds = 0x3F;
    HOST_CHECK(((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->Kind == NtfsTxfShadow);
    ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->Identity = SHADOW;
    Lookup(L"\\shadow")->Id = SHADOW;
    Checksum(Log);
    return Log;
}

static VOID CheckGuard(VOID)
{
    static const CHAIN Chain = {"a file that is written", {{L"\\b", SHADOW}, {L"\\d", OTHER}, {STAGING L"\\1.tmp", 21}},
        {{L"\\b", SHADOW}, {L"\\d", 0}},
        {{NtfsTxfShadow, SHADOW, L"\\b", NULL, STAGING L"\\1.tmp"}, {NtfsTxfDeleted, OTHER, L"\\d"}}, .Written = SHADOW};
    PNTFS_TXF_LOG_HEADER Log;
    static NODE Second;
    ULONG Step, Pending = 0, Unknown = 0;
    NTSTATUS Status;
    BOOLEAN Hit;

    /* A commit that fails at any call, and a recovery that keeps failing */
    for (Step = 1, Hit = TRUE; Hit; Step++)
    {
        NTFS_TXF_TRANSACTION Txf = { .VolCB = &Volume, .Id = 1, .Prepared = TRUE, .References = 2, .Transaction = (PVOID)&Disk };
        NTFS_TXF_CHANGE Changes[ARRAYSIZE(Chain.Steps)];

        SetChain(&Chain, &Txf, Changes, NTFS_TXF_LOG_PREPARED);
        Volume.TxfUnfinishedUnknown = FALSE;
        FailCall = Step;
        FailOn = TRUE;
        Status = CommitChain(&Txf);
        Hit = Calls >= Step;
        if (!NT_SUCCESS(Status))
        {
            Pending++;
            CheckGuarded("after the commit");
            HOST_CHECK(WRITABLE(OTHER));
            FailCall = 1;
            HOST_CHECK(!NT_SUCCESS(Recover()));
            CheckGuarded("after a recovery");
            /* Recovery does nothing while another transaction runs, and says it succeeded */
            Volume.TxfActiveCount = 1;
            HOST_CHECK(NtfsTxfRecoverIfPending(&Volume, &Device) == STATUS_SUCCESS);
            CheckGuarded("with another transaction");
            Volume.TxfActiveCount = 0;
        }
        FailOn = FALSE;
        HOST_CHECK(NT_SUCCESS(Status) || Recover() == STATUS_SUCCESS);
        HOST_CHECK(!Volume.TxfRecoveryPending && WRITABLE(SHADOW) && Txf.References == 2);
    }
    HOST_CHECK(Pending > 3);

    /* The same after a start, where only the log knows the files */
    for (Step = 1, Hit = TRUE; Hit; Step++)
    {
        CrashShadow(NTFS_TXF_LOG_COMMITTED);
        CheckGuarded("before recovery");
        HOST_CHECK(!WRITABLE(OTHER));
        FailCall = Step;
        Status = Recover();
        Hit = Calls >= Step;
        if (!NT_SUCCESS(Status) && Lookup(LOG) && ((PNTFS_TXF_LOG_HEADER)Lookup(LOG)->Data)->Applied == 0)
        {
            CheckGuarded("after the start");
            /* Without the name of the volume no log can be opened */
            HOST_CHECK_MSG(WRITABLE(OTHER) == (Step > 1), "call %u: one failure, but other files cannot be written", Step);
        }
        HOST_CHECK(Recover() == STATUS_SUCCESS && WRITABLE(SHADOW) && WRITABLE(OTHER));
    }
    HOST_CHECK(Step > 10);

    /* The system stops answering at any call. A log that was not read can have any file. */
    for (Step = 1, Hit = TRUE; Hit; Step++)
    {
        CrashShadow(NTFS_TXF_LOG_COMMITTED);
        FailCall = Step;
        FailOn = TRUE;
        Status = Recover();
        Hit = Calls >= Step;
        if (!NT_SUCCESS(Status))
        {
            CheckGuarded("without the log");
            HOST_CHECK(Volume.TxfUnfinishedUnknown && !WRITABLE(OTHER) && Open(OTHER, FILE_READ_DATA, FILE_OPEN) == STATUS_SUCCESS);
            Unknown++;
            /* The system still starts from its own volume */
            Disk.Flags = DO_SYSTEM_BOOT_PARTITION;
            FailCall = 1;
            HOST_CHECK(!NT_SUCCESS(Recover()) && WRITABLE(OTHER) && Open(OTHER, FILE_READ_DATA, FILE_OPEN) == STATUS_SUCCESS);
            Disk.Flags = 0;
        }
        FailOn = FALSE;
        HOST_CHECK(Recover() == STATUS_SUCCESS && WRITABLE(SHADOW) && WRITABLE(OTHER));
    }
    HOST_CHECK(Unknown > 5);

    /* No memory to read the log or to keep its files */
    for (Step = 0; Step < 40; Step++)
    {
        CrashShadow(NTFS_TXF_LOG_COMMITTED);
        /* Only the file is not there to write into: a wrong record after it */
        Log = (PNTFS_TXF_LOG_HEADER)Lookup(LOG)->Data;
        ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE + NtfsTxfLogRecordSize(
            ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->NameLength,
            ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->SourceLength,
            ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->PhysicalLength)))->Kind = NtfsTxfLocked + 1;
        Checksum(Log);
        HostPoolFailAfter = Step;
        HOST_CHECK(!NT_SUCCESS(Recover()));
        CheckGuarded("without memory");
        HOST_CHECK(WRITABLE(OTHER) == !Volume.TxfUnfinishedUnknown);
        HOST_CHECK(Recover() == STATUS_FILE_CORRUPT_ERROR && !Volume.TxfUnfinishedUnknown && WRITABLE(OTHER));
        CheckGuarded("with memory again");
        NtfsTxfSetUnfinished(&Volume, NULL, FALSE);
    }

    /* Nothing is written by a log that did not commit or is not valid, or by steps that are done */
    Log = CrashShadow(NTFS_TXF_LOG_COMMITTED);
    Log->Checksum++;
    HOST_CHECK(Recover() == STATUS_FILE_CORRUPT_ERROR && WRITABLE(SHADOW) && WRITABLE(OTHER));
    /* but a good one behind it is done */
    Second = *Lookup((CrashShadow(NTFS_TXF_LOG_COMMITTED), LOG));
    Log = CrashShadow(NTFS_TXF_LOG_COMMITTED);
    Log->Checksum++;
    *AddFile(STAGING L"\\2.log", 42, 'g') = Second;
    wcscpy(Nodes[Lookup(LOG) - Nodes + 1].Path, STAGING L"\\2.log");
    CheckGuarded("the second log");
    HOST_CHECK(Recover() == STATUS_FILE_CORRUPT_ERROR && WRITABLE(OTHER) && WRITABLE(SHADOW));
    HOST_CHECK(Lookup(L"\\shadow")->Data[0] == 'n' && Is(LOG, 41) && Is(STAGING L"\\2.log", 0));
    NtfsTxfSetUnfinished(&Volume, NULL, FALSE);
}

/* An open in a transaction */
static NTSTATUS OpenTransacted(VOID)
{
    TXN_PARAMETER_BLOCK Parameters = { .Length = sizeof(Parameters), .TransactionObject = &Parameters };
    IO_SECURITY_CONTEXT Security = { .DesiredAccess = FILE_READ_DATA };
    FILE_OBJECT File = { 0 };
    DEVICE_OBJECT VolumeDevice = { .Vpb = &Vpb, .DeviceExtension = &Volume };
    DECLSPEC_ALIGN(16) UCHAR Buffer[sizeof(IRP) + sizeof(IO_STACK_LOCATION)] = { 0 };
    PIRP Irp = (PIRP)Buffer;
    NTFS_TXF_OPEN Txf = { 0 };

    Transaction = &Parameters;
    RtlInitUnicodeString(&File.FileName, L"\\any");
    Irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)(Irp + 1);
    IoGetCurrentIrpStackLocation(Irp)->FileObject = &File;
    IoGetCurrentIrpStackLocation(Irp)->Parameters.Create.SecurityContext = &Security;
    IoGetCurrentIrpStackLocation(Irp)->Parameters.Create.Options = FILE_OPEN << 24;
    return NtfsTxfPrepareCreate(&VolumeDevice, Irp, &Txf);
}

static VOID NextMount(VOID)
{
    NtfsTxfSetUnfinished(&Volume, NULL, FALSE);
    NtfsTxfFreeString(&Volume.TxfDeviceName);
    NtfsTxfInitializeVolume(&Volume);
    HOST_CHECK(Volume.TxfRecoveryPending);
}

/* Opens files for a long time. Returns how many of the opens tried to recover. */
static ULONG OpenMany(ULONGLONG Wait, NTSTATUS Expected)
{
    ULONG Index, Tries = 0;

    for (Index = 0; Index < 500; Index++)
    {
        HostSetInterruptTime(KeQueryInterruptTime() + Wait);
        HOST_CHECK_MSG(Recover() == Expected && Volume.TxfRecoveryPending, "open %u", Index);
        Tries += Calls != 0;
    }
    return Tries;
}

/* A power cut can leave names in the staging directory whose files are gone */
static VOID CheckNamesThatStay(VOID)
{
    Crash(NTFS_TXF_LOG_COMMITTED);
    Volume.TxfNextId = 0;
    AddFile(STAGING L"\\5-1", 51, 'x')->NoFile = TRUE;
    AddFile(STAGING L"\\7-2", 52, 'x')->NoFile = TRUE;
    AddFile(STAGING L"\\8-1", 53, 'x');
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After());
    HOST_CHECK(Lookup(STAGING L"\\5-1") && Lookup(STAGING L"\\7-2") && !Lookup(STAGING L"\\8-1"));
    HOST_CHECK_MSG(Volume.TxfNextId == 7, "a new transaction would use the name of an old one: %u", Volume.TxfNextId);
}

/* The disk as a power cut leaves it, with one log whose name is there but whose file is not, or not for certain */
typedef enum { Gone, GoneFree, FreeFinished, FreePrepared, FreeInvalid, FreeTiny, ReusedFile, ReusedDirectory, DeadKinds,
               FreeUnfinished = DeadKinds, UnreadableRecord, DamagedIndex, EntryKinds } ENTRY_KIND;

static NODE *CrashEntry(ENTRY_KIND Kind)
{
    PNTFS_TXF_LOG_HEADER Log = CrashShadow(Kind == FreePrepared ? NTFS_TXF_LOG_PREPARED : NTFS_TXF_LOG_COMMITTED);
    NODE *Node = Lookup(LOG);

    Volume.TxfNextId = 0;
    BadIndex = Kind == DamagedIndex;
    wcscpy(Lookup(L"\\file")->Path, L"\\other");
    LostOpens = 0;
    Node->NoFile = Kind == Gone || Kind == GoneFree;
    Node->Free = Kind >= GoneFree && Kind <= FreeTiny;
    Node->Free |= Kind == FreeUnfinished;
    Node->Unreadable = Kind == UnreadableRecord;
    if (Kind == FreeFinished)
        Log->Applied = Log->Count;
    else if (Kind == FreeInvalid)
        Log->Checksum++;
    else if (Kind == FreeTiny)
        Node->Size = 1;
    else if (Kind == ReusedFile)
        Node->Reused = L"\\other";
    else if (Kind == ReusedDirectory)
        Node->Reused = AddFile(L"\\folder", 99, 0)->Path;
    return Node;
}

static VOID CheckEntries(VOID)
{
    static NODE Good;
    ENTRY_KIND Kind;
    ULONG Step;
    NTSTATUS Status;
    BOOLEAN Hit;

    for (Kind = Gone; Kind < DeadKinds; Kind++)
    {
        /* Only the name is left: the volume is as if it were not there, and a new log does not get the name */
        CrashEntry(Kind);
        Status = Recover();
        HOST_CHECK_MSG(Status == STATUS_SUCCESS && !Volume.TxfRecoveryPending, "entry %u: 0x%08x", Kind, Status);
        HOST_CHECK_MSG(WRITABLE(OTHER) && WRITABLE(SHADOW), "entry %u: the volume cannot be written", Kind);
        HOST_CHECK_MSG(Lookup(LOG) && Volume.TxfNextId == 1, "entry %u: next number %u", Kind, Volume.TxfNextId);
        HOST_CHECK_MSG(Is(L"\\other", 15) && Lookup(L"\\shadow")->Data[0] == 'o' && Is(L"\\gone", 13), "entry %u: a file changed", Kind);
        HOST_CHECK(Kind != ReusedDirectory || Is(L"\\folder", 99));

        /* A real log behind it is done, and until then its file keeps its data, whichever call fails */
        Good = *Lookup((CrashShadow(NTFS_TXF_LOG_COMMITTED), LOG));
        for (Step = 1, Hit = TRUE; Hit; Step++)
        {
            CrashEntry(Kind);
            *AddFile(STAGING L"\\2.log", 42, 'g') = Good;
            wcscpy(Nodes[Lookup(LOG) - Nodes + (Kind == ReusedDirectory ? 2 : 1)].Path, STAGING L"\\2.log");
            Lookup(STAGING L"\\2.log")->Id = 42;
            FailCall = Step;
            Status = Recover();
            Hit = Calls >= Step;
            if (!NT_SUCCESS(Status) && Lookup(STAGING L"\\2.log") &&
                ((PNTFS_TXF_LOG_HEADER)Lookup(STAGING L"\\2.log")->Data)->Applied == 0)
            {
                CheckGuarded("a real log behind a dead one");
                HOST_CHECK_MSG(WRITABLE(OTHER) == (Step > 1), "entry %u, call %u", Kind, Step);
            }
            Status = Recover();
            HOST_CHECK_MSG(Status == STATUS_SUCCESS && !Volume.TxfRecoveryPending && WRITABLE(SHADOW) && WRITABLE(OTHER) &&
                           Lookup(L"\\shadow")->Data[0] == 'n' && Is(L"\\gone", 0) && Is(STAGING L"\\2.log", 0),
                           "entry %u, call %u: the real log is not done: 0x%08x", Kind, Step, Status);
        }
        HOST_CHECK(Step > 10);
    }

    /* A committed log that still has steps to do keeps its files and the files it writes into, and only these */
    CrashEntry(FreeUnfinished);
    HOST_CHECK(!NT_SUCCESS(Recover()));
    CheckGuarded("an unfinished log in a free record");
    HOST_CHECK(WRITABLE(OTHER) && Lookup(LOG) && Is(STAGING L"\\2.tmp", 21) && Lookup(L"\\shadow")->Data[0] == 'o');

    /* The log is not known, so it can have any file, but the system still starts */
    for (Kind = UnreadableRecord; Kind < EntryKinds; Kind++)
    {
        CrashEntry(Kind);
        HOST_CHECK(!NT_SUCCESS(Recover()));
        CheckGuarded("an unknown log");
        HOST_CHECK(!WRITABLE(OTHER) && Lookup(LOG) && Is(STAGING L"\\2.tmp", 21));
        Disk.Flags = DO_SYSTEM_BOOT_PARTITION;
        NextMount();
        HOST_CHECK(!NT_SUCCESS(Recover()) && WRITABLE(OTHER) && Open(OTHER, FILE_READ_DATA, FILE_OPEN) == STATUS_SUCCESS);
        Disk.Flags = 0;
    }
    BadIndex = FALSE;
    NtfsTxfSetUnfinished(&Volume, NULL, FALSE);

    /* The cleanup of staged files does not delete a file that has the record of one by now */
    Crash(NTFS_TXF_LOG_COMMITTED);
    AddFile(L"\\mine", 98, 'm');
    AddFile(STAGING L"\\5-1", 98, 'x')->Reused = L"\\mine";
    HOST_CHECK(Recover() == STATUS_SUCCESS && After() && Is(L"\\mine", 98) && Lookup(STAGING L"\\5-1"));
}

static VOID CheckParked(VOID)
{
    static const NTSTATUS Lasting[] = { STATUS_OBJECT_NAME_COLLISION, STATUS_FILE_CORRUPT_ERROR };
    static NODE Second;
    PNTFS_TXF_LOG_HEADER Log;
    ULONG Index, Step, Tries, Parked;
    NTSTATUS Status;
    BOOLEAN Hit;

    /* Another file has the name that the log gives to one of its files, and behind this log is a good one */
    LoggedKinds = 1u << NtfsTxfDeleted;
    Second = *Lookup((Crash(NTFS_TXF_LOG_COMMITTED), LOG));
    LoggedKinds = 0x3F & ~(1u << NtfsTxfDeleted);
    Crash(NTFS_TXF_LOG_COMMITTED);
    LoggedKinds = 0x3F;
    *AddFile(STAGING L"\\2.log", 42, 'g') = Second;
    wcscpy(Lookup(LOG)->Path, STAGING L"\\2.log");
    AddFile(L"\\renamed", 77, 'z');
    HOST_CHECK(OpenMany(10000000, STATUS_OBJECT_NAME_COLLISION) == 1);
    HOST_CHECK_MSG(Is(LOG, 0) && Is(L"\\gone", 0), "the good log waits for the other");
    HOST_CHECK_MSG(Is(STAGING L"\\2.log", 41) && Is(L"\\old", 14) && Is(L"\\renamed", 77) && Is(L"\\link", 0),
                   "the log or a file it names is lost");
    HOST_CHECK(WRITABLE(OTHER) && Open(OTHER, FILE_READ_DATA, FILE_OPEN) == STATUS_SUCCESS);
    HOST_CHECK(OpenTransacted() == STATUS_RM_METADATA_CORRUPT);
    NextMount();
    HOST_CHECK(OpenMany(10000000, STATUS_OBJECT_NAME_COLLISION) == 1);
    Lookup(L"\\renamed")->Used = FALSE;
    NextMount();
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After() && StagingIsEmpty());

    /* A log that is not valid. Its staged files stay too. */
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Log->Checksum++;
    HOST_CHECK(OpenMany(10000000, STATUS_FILE_CORRUPT_ERROR) == 1 && Before() && WRITABLE(SHADOW) && WRITABLE(OTHER));
    HOST_CHECK(Is(LOG, 41) && Is(STAGING L"\\1.tmp", 11) && Is(STAGING L"\\2.tmp", 21));

    /* Any call fails once with such an error, and nothing tries again until the next mount */
    for (Index = 0; Index < ARRAYSIZE(Lasting); Index++)
    {
        for (Step = 1, Hit = TRUE, Parked = 0; Hit; Step++)
        {
            Crash(NTFS_TXF_LOG_COMMITTED);
            FailStatus = Lasting[Index];
            FailCall = Step;
            Status = Recover();
            Hit = Calls >= Step;
            FailStatus = STATUS_IO_DEVICE_ERROR;
            if (!Volume.TxfRecoveryParked)
            {
                /* The name of the volume or the files of the logs are not known yet */
                HOST_CHECK(NT_SUCCESS(Status) || (Volume.TxfUnfinishedUnknown && Recover() == STATUS_SUCCESS));
                continue;
            }
            Parked++;
            HOST_CHECK_MSG(OpenMany(10000000, Status) == 0 && (Is(LOG, 41) || After()), "call %u: 0x%08x", Step, Status);
            NextMount();
            HOST_CHECK_MSG(Recover() == STATUS_SUCCESS && After() && StagingIsEmpty(), "call %u: the next mount does not finish", Step);
        }
        HOST_CHECK_MSG(Parked > 10, "only %u calls stopped recovery", Parked);
    }

    /* The disk does not answer: a few tries at once, more after a while, then no more */
    Crash(NTFS_TXF_LOG_COMMITTED);
    for (Index = Tries = 0; Index < 500; Index++)
    {
        FailCall = 1;
        FailOn = TRUE;
        HOST_CHECK(Recover() == STATUS_IO_DEVICE_ERROR);
        Tries += Calls != 0;
        if (Index == 499)
            HOST_CHECK_MSG(Tries == NTFS_TXF_RECOVERY_TRIES_AT_ONCE + 1, "%u tries without a wait", Tries);
    }
    for (Index = 0; Index < 500; Index++)
    {
        HostSetInterruptTime(KeQueryInterruptTime() + 10000000);
        FailCall = 1;
        HOST_CHECK(Recover() == STATUS_IO_DEVICE_ERROR);
        Tries += Calls != 0;
    }
    HOST_CHECK_MSG(Tries == NTFS_TXF_RECOVERY_TRIES && Volume.TxfRecoveryParked, "%u tries", Tries);
    HOST_CHECK(!WRITABLE(OTHER) && Open(OTHER, FILE_READ_DATA, FILE_OPEN) == STATUS_SUCCESS && Is(LOG, 41));
    FailOn = FALSE;
    NextMount();
    HOST_CHECK(Recover() == STATUS_SUCCESS && After() && StagingIsEmpty());

    /* It answers again after some time */
    Crash(NTFS_TXF_LOG_COMMITTED);
    FailOn = TRUE;
    for (Index = 0; Index < 20; Index++)
    {
        FailCall = 1;
        HOST_CHECK(Recover() == STATUS_IO_DEVICE_ERROR);
    }
    FailOn = FALSE;
    HOST_CHECK(Recover() == STATUS_IO_DEVICE_ERROR && !Calls);
    HostSetInterruptTime(KeQueryInterruptTime() + 10000000);
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After() && StagingIsEmpty());
}

int main(void)
{
    PNTFS_TXF_LOG_HEADER Log;
    PNTFS_TXF_LOG_RECORD Record;
    static NODE Second;
    ULONG Kind;

    ExInitializeResourceLite(&Volume.MetadataResource);

    Crash(NTFS_TXF_LOG_COMMITTED);
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After() && StagingIsEmpty());
    HOST_CHECK(Calls != 0 && Recover() == STATUS_SUCCESS && Calls == 0);
    HOST_CHECK(CheckFailures(FALSE) > 10 && CheckFailures(TRUE) > 5);

    /* Nothing of a transaction that did not commit is applied */
    Crash(NTFS_TXF_LOG_PREPARED);
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && Before() && StagingIsEmpty());

    /* A file that took the name of one of the log later is another file */
    Crash(NTFS_TXF_LOG_COMMITTED);
    Lookup(L"\\gone")->Id = Lookup(L"\\old")->Id = Lookup(L"\\file")->Id = 99;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && StagingIsEmpty());
    HOST_CHECK(Is(L"\\gone", 99) && Is(L"\\old", 99) && Is(L"\\renamed", 0) && Is(L"\\link", 0) && Is(L"\\new", 11));

    /* The files are gone altogether */
    Crash(NTFS_TXF_LOG_COMMITTED);
    Lookup(L"\\gone")->Used = Lookup(L"\\old")->Used = Lookup(L"\\file")->Used = Lookup(L"\\shadow")->Used = FALSE;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && StagingIsEmpty() && Is(L"\\new", 11));

    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Log->Signature++;
    CheckCorrupt("signature");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Log->Version++;
    CheckCorrupt("version");
    Crash(0);
    CheckCorrupt("state");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Log->Checksum++;
    CheckCorrupt("checksum");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Log->RecordBytes += 8;
    CheckCorrupt("size of the records");
    Crash(NTFS_TXF_LOG_COMMITTED);
    Lookup(LOG)->Size = NTFS_TXF_LOG_HEADER_SIZE - 1;
    CheckCorrupt("size of the file");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Record = (PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE);
    Record->NameLength++;
    Checksum(Log);
    CheckCorrupt("odd name");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Record = (PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE);
    Record->Kind = NtfsTxfLocked + 1;
    Checksum(Log);
    CheckCorrupt("kind");
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    Record = (PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE);
    /* The staged file of a create has to be in the staging directory */
    ((PWCHAR)((PUCHAR)(Record + 1) + Record->NameLength + Record->SourceLength))[1] = L'#';
    Checksum(Log);
    CheckCorrupt("staged file elsewhere");

    CheckWrongName(NtfsTxfCreated, L"new", NULL);
    CheckWrongName(NtfsTxfCreated, STAGING L"\\9.tmp", NULL);
    CheckWrongName(NtfsTxfRenamed, NULL, L"old");
    CheckWrongName(NtfsTxfRenamed, NULL, STAGING L"\\3.tmp");
    CheckWrongName(NtfsTxfRenamed, NULL, L"");
    CheckWrongName(NtfsTxfLinked, NULL, L"");
    LoggedKinds = 1u << NtfsTxfDeleted;
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    ((PNTFS_TXF_LOG_RECORD)((PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE))->NameLength++;
    Checksum(Log);
    CheckCorrupt("odd name of the only change");
    LoggedKinds = 0x3F;

    for (Kind = NtfsTxfCreated; Kind < NtfsTxfLocked; Kind++)
        CheckOneKind(Kind);

    /* A record behind those the checksum covers is not one of the log */
    LoggedKinds = 1u << NtfsTxfDeleted;
    Log = Crash(NTFS_TXF_LOG_COMMITTED);
    RtlCopyMemory((PUCHAR)Log + Lookup(LOG)->Size, (PUCHAR)Log + NTFS_TXF_LOG_HEADER_SIZE, Log->RecordBytes);
    Lookup(LOG)->Size += Log->RecordBytes;
    Log->Count++;
    HOST_CHECK(Recover() == STATUS_FILE_CORRUPT_ERROR && Volume.TxfRecoveryPending && Is(LOG, 41));

    /* Every committed log is applied, not only the first */
    LoggedKinds = 1u << NtfsTxfDeleted;
    Second = *Lookup((Crash(NTFS_TXF_LOG_COMMITTED), LOG));
    LoggedKinds = 0x3F & ~(1u << NtfsTxfDeleted);
    Crash(NTFS_TXF_LOG_COMMITTED);
    *AddFile(STAGING L"\\2.log", 42, 'g') = Second;
    wcscpy(Lookup(LOG)->Path, STAGING L"\\2.log");
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After() && StagingIsEmpty());
    LoggedKinds = 0x3F;

    CheckPairs();
    CheckChains();
    CheckGuard();
    CheckParked();
    CheckNamesThatStay();
    CheckEntries();

    /* Recovery waits for running transactions, also for one that starts before it has the lock */
    Crash(NTFS_TXF_LOG_COMMITTED);
    Volume.TxfActiveCount = 1;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Calls && Volume.TxfRecoveryPending && Before());
    Volume.TxfActiveCount = 0;
    StartTransaction = TRUE;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Calls && Volume.TxfRecoveryPending && Before());
    Volume.TxfActiveCount = 0;
    StartTransaction = FALSE;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && After());

    Crash(NTFS_TXF_LOG_COMMITTED);
    Lookup(LOG)->Used = FALSE;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && Before() && StagingIsEmpty());
    Crash(NTFS_TXF_LOG_COMMITTED);
    Lookup(STAGING)->Used = FALSE;
    HOST_CHECK(Recover() == STATUS_SUCCESS && !Volume.TxfRecoveryPending && Before());
    return HOST_CHECK_DONE();
}
