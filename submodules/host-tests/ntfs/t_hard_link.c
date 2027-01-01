/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Create a hard link while the file record cannot be read again
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/filesystems/ntfs_new/ntfspch.h"
#include <hostrt.h>
#include "drivers/filesystems/ntfs_new/fileinfo.c"

static NTSTATUS RereadStatus, RefreshStatus;
static BOOLEAN RecordKnowsLink;
static ULONG LinksCreated, NamesWritten, StaleNamesWritten;

PNtfsMasterFileTable NtfsVolumeGetMft(PNtfsVolume Volume) { return NULL; }
PFileRecordHeader NtfsFileRecordGetHeader(PNtfsFileRecord File) { static FileRecordHeader Header; return &Header; }
ULONG NtfsFileRecordGetNumber(PNtfsFileRecord File) { return 100; }
VOID NtfsFileRecordDestroy(PNtfsFileRecord File) { }
VOID NtfsEvictCachedRecord(PVolumeContextBlock Volume, PCWSTR Name, USHORT Length, BOOLEAN Children) { }
VOID NtfsEvictCachedRecordsOfFile(PVolumeContextBlock Volume, ULONGLONG FileReference) { }
VOID NtfsForgetMissingName(PVolumeContextBlock Volume, PCWSTR Name, USHORT Length) { }
NTSTATUS NtfsTxfCheckNewName(PVolumeContextBlock Volume, PCUNICODE_STRING Name) { return STATUS_SUCCESS; }

BOOLEAN NtfsSplitParentName(PUNICODE_STRING Name, PUSHORT ParentLength, PWCHAR *LeafName, PUSHORT LeafLength)
{
    *ParentLength = 1;
    *LeafName = Name->Buffer + 1;
    *LeafLength = 1;
    return TRUE;
}

NTSTATUS NtfsCheckRecordAccess(PNtfsFileRecord File, PSECURITY_SUBJECT_CONTEXT Subject, ACCESS_MASK Desired,
                               ACCESS_MASK Previous, KPROCESSOR_MODE Mode, PACCESS_MASK Granted, PPRIVILEGE_SET *Privileges)
{
    *Granted = Desired;
    *Privileges = NULL;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsMasterFileTableGetFileRecordFromQueryEx(PNtfsMasterFileTable Table, PWCHAR Name, ULONG Length,
                                                     BOOLEAN Follow, PULONG Remaining, PNtfsFileRecord *Record)
{
    static ULONGLONG Reread;

    *Record = NULL;
    *Remaining = 0;
    if (Name[Length - 1] == L'n')
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (Name[Length - 1] == L'o' && !NT_SUCCESS(RereadStatus))
        return RereadStatus;
    *Record = (PNtfsFileRecord)&Reread;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsMasterFileTableCreateHardLink(PNtfsMasterFileTable Table, PWCHAR Target, ULONG TargetLength, PWCHAR Link,
                                           ULONG LinkLength)
{
    LinksCreated++;
    return STATUS_SUCCESS;
}

NTSTATUS NtfsFileRecordRefresh(PNtfsFileRecord File, PNtfsFileRecord From)
{
    RecordKnowsLink = NT_SUCCESS(RefreshStatus);
    return RefreshStatus;
}

BOOLEAN NtfsFileRecordNamesAreOutdated(PNtfsFileRecord File) { return TRUE; }

NTSTATUS NtfsFileRecordRefreshNames(PNtfsFileRecord File)
{
    NamesWritten++;
    StaleNamesWritten += !RecordKnowsLink;
    return STATUS_SUCCESS;
}

static VOID Link(NTSTATUS Reread, NTSTATUS Refresh)
{
    static WCHAR OldName[] = { L'\\', L'o' };
    static VolumeContextBlock Volume;
    static FileContextBlock File;
    static StreamContextBlock Stream;
    static ULONGLONG Record, Disk;
    union { FILE_LINK_INFORMATION Link; UCHAR Bytes[64]; } Buffer = {{{ 0 }}};
    IO_STACK_LOCATION Stack = { 0 };
    ULONG Written = NT_SUCCESS(Reread) && NT_SUCCESS(Refresh);

    memset(&Volume, 0, sizeof(Volume));
    memset(&File, 0, sizeof(File));
    Volume.DiskVolume = (PNtfsVolume)&Disk;
    ExInitializeResourceLite(&Volume.MetadataResource);
    File.FileRec = (PNtfsFileRecord)&Record;
    File.StreamCB = &Stream;
    File.FileName.Buffer = OldName;
    File.FileName.Length = File.FileName.MaximumLength = sizeof(OldName);
    Buffer.Link.FileNameLength = sizeof(WCHAR);
    Buffer.Link.FileName[0] = L'n';
    RereadStatus = Reread;
    RefreshStatus = Refresh;
    RecordKnowsLink = FALSE;
    LinksCreated = NamesWritten = StaleNamesWritten = 0;

    /* The link is on the volume, whatever happens to the open record afterwards */
    HOST_CHECK(NtfsSetLinkInformation(&Volume, &File, &Stack, &Buffer.Link, sizeof(Buffer), 0) == STATUS_SUCCESS);
    HOST_CHECK(LinksCreated == 1);
    HOST_CHECK(StaleNamesWritten == 0);
    HOST_CHECK(NamesWritten == Written);
}

int main(void)
{
    Link(STATUS_SUCCESS, STATUS_SUCCESS);
    Link(STATUS_INSUFFICIENT_RESOURCES, STATUS_SUCCESS);
    Link(STATUS_SUCCESS, STATUS_INSUFFICIENT_RESOURCES);
    return HOST_CHECK_DONE();
}
