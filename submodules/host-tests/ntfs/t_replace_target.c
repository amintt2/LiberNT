/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check open records when an NTFS directory entry is replaced
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/filesystems/ntfs_new/fileinfo.c"
#include "drivers/filesystems/ntfs_new/queryinfo.c"
#include <hostrt.h>

#define TARGET_REFERENCE 0x0003000000000031ULL
#define RECORD_COUNT 17

struct NtfsFileRecord
{
    FileRecordHeader Header;
    USHORT Links;
    ULONG Changes;
};

static VolumeContextBlock Volume;
static StreamContextBlock Parent, Stream, Unrelated;
static NtfsFileRecord Lookup, Source, Records[RECORD_COUNT], Bystander;
static ULONG Replacements, Destroys, Forgotten;
static NTSTATUS ReplaceStatus;
static BOOLEAN AllowFlush;

PNtfsMasterFileTable NtfsVolumeGetMft(PNtfsVolume Disk) { return (PNtfsMasterFileTable)Disk; }
ULONG NtfsFileRecordGetNumber(PNtfsFileRecord Record) { return (ULONG)TARGET_REFERENCE; }
ULONGLONG NtfsFileRecordGetReference(PNtfsFileRecord Record) { return TARGET_REFERENCE; }
USHORT NtfsFileRecordGetLinkCount(PNtfsFileRecord Record) { return Record->Links; }
PFileRecordHeader NtfsFileRecordGetHeader(PNtfsFileRecord Record) { return &Record->Header; }
NTSTATUS NtfsFileRecordCheckDurableState(PNtfsFileRecord Record) { return STATUS_SUCCESS; }
PAttribute NtfsFileRecordGetAttribute(PNtfsFileRecord Record, AttributeType Type, PWSTR Name) { return NULL; }
UINT64 NtfsAttributeGetPhysicalAllocationSize(PAttribute Attribute) { return 0; }

NTSTATUS NtfsMasterFileTableGetFileRecordFromQueryEx(PNtfsMasterFileTable Mft, PWCHAR Name, ULONG Length,
                                                      BOOLEAN OpenReparsePoint, PULONG Remaining, PNtfsFileRecord *File)
{
    *Remaining = 0;
    *File = &Lookup;
    return STATUS_SUCCESS;
}

VOID NtfsFileRecordDestroy(PNtfsFileRecord Record)
{
    HOST_CHECK(Record == &Lookup);
    Destroys++;
}

VOID NtfsEvictCachedRecord(PVolumeContextBlock VolCB, PCWSTR Name, USHORT Length, BOOLEAN Freed) { }
VOID NtfsEvictAllCachedRecords(PVolumeContextBlock VolCB) { Forgotten++; }
VOID NtfsForgetAllMissingNames(PVolumeContextBlock VolCB) { Forgotten++; }
VOID NtfsEvictCachedRecordsOfFile(PVolumeContextBlock VolCB, ULONGLONG Reference) { }

BOOLEAN NTAPI MmFlushImageSection(PSECTION_OBJECT_POINTERS Section, MMFLUSH_TYPE Type)
{
    HOST_CHECK(Section == &Stream.SectionObjectPointers && Type == MmFlushForDelete);
    HOST_CHECK(!NtfsStreamBucketLock(&Volume, TARGET_REFERENCE)->Owner);
    return AllowFlush;
}

VOID NtfsDereferenceStreamContext(PVolumeContextBlock VolCB, PStreamContextBlock StreamCB)
{
    HOST_CHECK(StreamCB == &Stream && StreamCB->ReferenceCount == 2);
    StreamCB->ReferenceCount--;
}

NTSTATUS NtfsMasterFileTableReplaceFile(PNtfsMasterFileTable Mft, PWCHAR OldName, ULONG OldLength, PWCHAR Name,
                                        ULONG Length, BOOLEAN Link, BOOLEAN ReplaceDirectory, PCWSTR ShortName,
                                        ULONG ShortLength, PNtfsFileRecord From, PNtfsFileRecord Record, BOOLEAN Keep,
                                        PBOOLEAN Deleted)
{
    HOST_CHECK(ExIsResourceAcquiredExclusiveLite(&Volume.MetadataResource));
    HOST_CHECK(!NtfsStreamBucketLock(&Volume, TARGET_REFERENCE)->Owner);
    HOST_CHECK(OldLength == wcslen(L"\\directory\\source") && !wcsncmp(OldName, L"\\directory\\source", OldLength));
    HOST_CHECK(Length == wcslen(L"\\directory\\target") && !wcsncmp(Name, L"\\directory\\target", Length));
    HOST_CHECK(!Link && ReplaceDirectory == !!(Lookup.Header.Flags & FR_IS_DIRECTORY) && !ShortName && !ShortLength);
    HOST_CHECK(From == &Source && Record == &Records[0] && Keep && !Deleted);
    Replacements++;
    if (NT_SUCCESS(ReplaceStatus))
    {
        Record->Links--;
        Record->Changes++;
    }
    else if (ReplaceStatus == STATUS_FILE_CORRUPT_ERROR)
    {
        Record->Changes++;
    }
    return ReplaceStatus;
}

NTSTATUS NtfsFileRecordRefresh(PNtfsFileRecord Record, PNtfsFileRecord Fresh)
{
    HOST_CHECK(!NtfsStreamBucketLock(&Volume, TARGET_REFERENCE)->Owner);
    HOST_CHECK(Fresh == &Records[0] && Record != Fresh);
    Record->Links = Fresh->Links;
    Record->Changes++;
    return NT_SUCCESS(ReplaceStatus) ? STATUS_SUCCESS : ReplaceStatus;
}

static VOID OpenStream(PStreamContextBlock Item, ULONGLONG Reference, BOOLEAN Directory)
{
    RtlZeroMemory(Item, sizeof(*Item));
    Item->ReferenceCount = 1;
    Item->FileReference = Reference;
    Item->RequestedType = Directory ? TypeIndexAllocation : TypeData;
    InitializeListHead(&Item->NativeScb.CcbList);
    InsertTailList(NtfsStreamHashBucket(&Volume, Reference), &Item->HashEntry);
}

static VOID OpenRecord(PFileContextBlock File, PStreamContextBlock Item, PNtfsFileRecord Record)
{
    File->FileRec = Record;
    File->StreamCB = Item;
    File->RequestedType = Item->RequestedType;
    InsertTailList(&Item->NativeScb.CcbList, &File->NativeCcb.StreamEntry);
}

static VOID Replace(ULONG Count, BOOLEAN Directory, USHORT Links, LONG FailPool, NTSTATUS Expected)
{
    static FileContextBlock Files[RECORD_COUNT + 3];
    static NTFS_LCB_ENTRY Link;
    UNICODE_STRING OldName = RTL_CONSTANT_STRING(L"\\directory\\source");
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\directory\\target");
    UNICODE_STRING Leaf = RTL_CONSTANT_STRING(L"target");
    PLIST_ENTRY Hash = NtfsStreamHashBucket(&Volume, TARGET_REFERENCE);
    PLIST_ENTRY LinkHash = NtfsLinkHashBucket(&Volume, &Parent.NativeScb, &Leaf);
    ULONG Outstanding = HostPoolAllocations - HostPoolFrees;
    /* After a change that was not undone either, no open record may be written from what it held before */
    BOOLEAN Success = NT_SUCCESS(Expected), Uncertain = Expected == STATUS_FILE_CORRUPT_ERROR;
    ULONG Index;
    NTSTATUS Status;

    Replacements = Destroys = Forgotten = 0;
    Lookup.Header.Flags = Directory ? FR_IS_DIRECTORY : 0;
    Lookup.Links = Links;
    InitializeListHead(Hash);
    InitializeListHead(LinkHash);
    InitializeListHead(&Parent.NativeScb.ChildLcbList);
    Link.Lcb.ParentScb = &Parent.NativeScb;
    Link.Lcb.FileName = Leaf;
    InsertTailList(LinkHash, &Link.HashEntry);
    InsertTailList(&Parent.NativeScb.ChildLcbList, &Link.Lcb.ParentEntry);
    OpenStream(&Stream, TARGET_REFERENCE, Directory);
    OpenStream(&Unrelated, TARGET_REFERENCE + NTFS_STREAM_HASH_BUCKETS, Directory);
    OpenRecord(&Files[Count], &Unrelated, &Bystander);
    OpenRecord(&Files[Count + 1], &Stream, NULL);
    RtlZeroMemory(Records, sizeof(Records));
    for (Index = 0; Index < Count; Index++)
    {
        Records[Index].Header.Flags = Lookup.Header.Flags;
        Records[Index].Links = Links;
        OpenRecord(&Files[Index], &Stream, &Records[Index]);
    }
    OpenRecord(&Files[Count + 2], &Stream, &Records[Count - 1]);

    ExAcquireResourceExclusiveLite(&Volume.MetadataResource, TRUE);
    HostPoolFailAfter = FailPool;
    Status = NtfsReplaceOpenTarget(&Volume, &Source, &OldName, &Name, TARGET_REFERENCE & 0x0000FFFFFFFFFFFFULL, Directory, NULL,
                                   &Parent, &Leaf);
    HostPoolFailAfter = -1;
    for (Index = 0; Index < Count; Index++)
    {
        FILE_STANDARD_INFORMATION Info = {0};
        NTFS_QUERY Query = { .VolCB = &Volume, .FileCB = &Files[Index], .Buffer = &Info, .Length = sizeof(Info) };

        HOST_CHECK(NtfsQueryStandard(&Query) == STATUS_SUCCESS);
        HOST_CHECK(Info.Directory == Directory);
        HOST_CHECK(Info.NumberOfLinks == Links - Success && Info.DeletePending == (Success && Links == 1));
    }
    ExReleaseResourceLite(&Volume.MetadataResource);

    HOST_CHECK(Status == Expected);
    HOST_CHECK(Replacements == (Expected != STATUS_INSUFFICIENT_RESOURCES && Expected != STATUS_ACCESS_DENIED));
    HOST_CHECK(Forgotten == (Uncertain ? 2 : 0));
    HOST_CHECK(Destroys == 1 && Stream.ReferenceCount == 1);
    HOST_CHECK(Stream.Unlinked == (Success && Links == 1) && Stream.DeletePending == Stream.Unlinked);
    HOST_CHECK(!Unrelated.Unlinked && !Unrelated.DeletePending && !Bystander.Changes);
    HOST_CHECK(NtfsIsLinkDetached(&Link.Lcb) == Success && IsListEmpty(LinkHash) == Success);
    for (Index = 0; Index < Count; Index++)
        HOST_CHECK_MSG(Records[Index].Links == Links - Success && Records[Index].Changes == (Success || Uncertain),
                       "record %u of %u has %u links after %u changes", Index + 1, Count,
                       Records[Index].Links, Records[Index].Changes);
    HOST_CHECK(!NtfsStreamBucketLock(&Volume, TARGET_REFERENCE)->Owner);
    HOST_CHECK(HostPoolAllocations - HostPoolFrees == Outstanding);
}

int main(void)
{
    ExInitializeFastMutex(NtfsStreamBucketLock(&Volume, TARGET_REFERENCE));
    ExInitializeResourceLite(&Volume.MetadataResource);
    Volume.DiskVolume = (PNtfsVolume)&Volume;
    AllowFlush = TRUE;
    Replace(8, TRUE, 1, 0, STATUS_SUCCESS);
    Replace(9, TRUE, 1, -1, STATUS_SUCCESS);
    Replace(12, TRUE, 1, -1, STATUS_SUCCESS);
    Replace(RECORD_COUNT, TRUE, 1, -1, STATUS_SUCCESS);
    Replace(12, TRUE, 1, 0, STATUS_INSUFFICIENT_RESOURCES);
    Replace(RECORD_COUNT, FALSE, 1, 1, STATUS_INSUFFICIENT_RESOURCES);
    Replace(12, FALSE, 2, -1, STATUS_SUCCESS);
    ReplaceStatus = STATUS_IO_DEVICE_ERROR;
    Replace(12, FALSE, 1, -1, STATUS_IO_DEVICE_ERROR);
    ReplaceStatus = STATUS_FILE_CORRUPT_ERROR;
    Replace(12, FALSE, 1, -1, STATUS_FILE_CORRUPT_ERROR);
    Replace(RECORD_COUNT, TRUE, 1, -1, STATUS_FILE_CORRUPT_ERROR);
    AllowFlush = FALSE;
    Replace(12, FALSE, 1, -1, STATUS_ACCESS_DENIED);
    return HOST_CHECK_DONE();
}
