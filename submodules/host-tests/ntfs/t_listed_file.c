/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tell a file that is gone from one that cannot be read, by the entry of its directory
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "mounted_volume.h"

VOID RamVolumeSave(VOID);
VOID RamVolumeRestore(VOID);
NTSTATUS NtfsReadVolume(ULONGLONG Offset, ULONG Length, PUCHAR Buffer);
NTSTATUS NtfsWriteVolume(ULONGLONG Offset, ULONG Length, PUCHAR Buffer);

#define CLUSTER_SIZE 4096
#define RECORD_SIZE 1024
#define NUMBER(Reference) ((ULONG)(Reference))

static ULONGLONG MftOffset, BitmapOffset;

static VOID Patch(ULONGLONG Offset, ULONG Length, const VOID *Data)
{
    UCHAR Sector[512];
    ULONG InSector = (ULONG)(Offset % sizeof(Sector));

    HOST_CHECK(NtfsReadVolume(Offset - InSector, sizeof(Sector), Sector) == STATUS_SUCCESS);
    RtlCopyMemory(Sector + InSector, Data, Length);
    HOST_CHECK(NtfsWriteVolume(Offset - InSector, sizeof(Sector), Sector) == STATUS_SUCCESS);
}

/* Where the volume has its $MFT and the bitmap of that. Both start with their first run. */
static VOID FindTables(VOID)
{
    UCHAR Record[RECORD_SIZE];
    ULONG Offset, Index;
    PUCHAR Runs;

    HOST_CHECK(NtfsReadVolume(0, 512, Record) == STATUS_SUCCESS);
    MftOffset = *(PULONGLONG)(Record + 0x30) * CLUSTER_SIZE;
    HOST_CHECK(NtfsReadVolume(MftOffset, sizeof(Record), Record) == STATUS_SUCCESS);
    for (Offset = *(PUSHORT)(Record + 0x14); *(PULONG)(Record + Offset) != TypeBitmap; Offset += *(PULONG)(Record + Offset + 4))
        HOST_CHECK(*(PULONG)(Record + Offset) < TypeBitmap);
    HOST_CHECK(Record[Offset + 8]);
    Runs = Record + Offset + *(PUSHORT)(Record + Offset + 0x20);
    for (Index = Runs[0] >> 4; Index; Index--)
        BitmapOffset = (BitmapOffset << 8) | Runs[(Runs[0] & 15) + Index];
    BitmapOffset *= CLUSTER_SIZE;
}

static VOID FreeInBitmap(ULONGLONG Reference)
{
    UCHAR Byte;
    UCHAR Sector[512];
    ULONGLONG Offset = BitmapOffset + NUMBER(Reference) / 8;

    HOST_CHECK(NtfsReadVolume(Offset & ~511ULL, sizeof(Sector), Sector) == STATUS_SUCCESS);
    Byte = Sector[Offset % 512];
    HOST_CHECK_MSG(Byte & (1 << (NUMBER(Reference) % 8)), "this is not the bitmap");
    Byte &= ~(1 << (NUMBER(Reference) % 8));
    Patch(Offset, 1, &Byte);
}

static ULONGLONG Reference(PCWSTR Name)
{
    PNtfsFileRecord Record = NULL;
    ULONGLONG Result = 0;
    ULONG Rest = 0;
    WCHAR Path[64];

    wcscpy(Path, Name);
    if (NtfsMasterFileTableGetFileRecordFromQueryEx(NtfsVolumeGetMft(Volume->DiskVolume), Path, (ULONG)wcslen(Path), TRUE,
                                                    &Rest, &Record) == STATUS_SUCCESS && !Rest)
        Result = NtfsFileRecordGetReference(Record);
    if (Record)
        NtfsFileRecordDestroy(Record);
    return Result;
}

static NTSTATUS Listed(ULONGLONG File, ULONGLONG Parent, PCWSTR Name, PBOOLEAN Allocated)
{
    PNtfsFileRecord Record = (PVOID)1;
    UNICODE_STRING Leaf;
    UCHAR Data[100] = {0};
    ULONG Length = sizeof(Data);
    NTSTATUS Status;

    RtlInitUnicodeString(&Leaf, Name);
    Status = NtfsMasterFileTableGetListedFile(NtfsVolumeGetMft(Volume->DiskVolume), File, Parent, &Leaf, Allocated, &Record);
    HOST_CHECK(NT_SUCCESS(Status) == (Record != NULL));
    if (Record)
    {
        /* What recovery reads of a log whose record is free */
        HOST_CHECK(NtfsFileRecordCopyData(Record, TypeData, NULL, Data, &Length, 0) == STATUS_SUCCESS && !Length &&
                   Data[0] == 'd' && Data[99] == 'd');
        NtfsFileRecordDestroy(Record);
    }
    return Status;
}

static VOID Make(PCWSTR Name, ULONG Options)
{
    HOST_OPEN Open = {.Name = Name, .Disposition = FILE_OPEN_IF, .Options = Options, .Access = FILE_READ_DATA, .Share = 7};
    HOST_FILE File;
    UCHAR Data[100];
    ULONG Length = sizeof(Data);
    LARGE_INTEGER Zero = {{0}};

    HOST_CHECK(Create(&Open, &File) == STATUS_SUCCESS);
    memset(Data, 'd', sizeof(Data));
    LockVolume();
    HOST_CHECK((Options & FILE_DIRECTORY_FILE) ||
               NtfsFileRecordWriteFileData(Context(&File)->FileRec, TypeData, Context(&File)->RequestedStream, Data, &Length,
                                           &Zero) == STATUS_SUCCESS);
    UnlockVolume();
    Close(&File);
}

int main(void)
{
    static const USHORT NotInUse = 0;
    static const UCHAR NoRecord[4] = {0};
    ULONGLONG Parent, File, Header;
    USHORT Sequence;
    BOOLEAN Allocated;
    NTSTATUS Status;

    HOST_CHECK(RamVolumeFormat() == STATUS_SUCCESS);
    MountVolume();
    Make(L"\\staging", FILE_DIRECTORY_FILE);
    Make(L"\\other", FILE_DIRECTORY_FILE);
    Make(L"\\staging\\1.log", 0);
    Parent = Reference(L"\\staging");
    File = Reference(L"\\staging\\1.log");
    Header = (FindTables(), MftOffset + NUMBER(File) * RECORD_SIZE);
    Sequence = (USHORT)(File >> 48);
    HOST_CHECK(Parent && File);

    HOST_CHECK(Listed(File, Parent, L"1.log", &Allocated) == STATUS_SUCCESS && Allocated);
    HOST_CHECK(Listed(File, Parent, L"1.LOG", &Allocated) == STATUS_SUCCESS && Allocated);
    /* The record has another file by now: another number of use, or the same one with another name or directory */
    HOST_CHECK(Listed(File + (1ULL << 48), Parent, L"1.log", &Allocated) == STATUS_FILE_DELETED);
    HOST_CHECK(Listed(File, Parent, L"2.log", &Allocated) == STATUS_FILE_DELETED);
    HOST_CHECK(Listed(File, Reference(L"\\other"), L"1.log", &Allocated) == STATUS_FILE_DELETED);
    RamVolumeSave();

    /* Only the bit went to the disk before the power cut */
    FreeInBitmap(File);
    MountVolume();
    HOST_CHECK(!Reference(L"\\staging\\1.log"));
    HOST_CHECK(Listed(File, Parent, L"1.log", &Allocated) == STATUS_SUCCESS && !Allocated);

    /* The record too, but not the entry of the directory */
    Patch(Header + 0x16, sizeof(NotInUse), &NotInUse);
    MountVolume();
    HOST_CHECK(Listed(File, Parent, L"1.log", &Allocated) == STATUS_FILE_DELETED && !Allocated);

    RamVolumeRestore();
    Sequence++;
    Patch(Header + 0x10, sizeof(Sequence), &Sequence);
    MountVolume();
    HOST_CHECK(Listed(File, Parent, L"1.log", &Allocated) == STATUS_FILE_DELETED && Allocated);

    /* A record that is not one, or that the disk does not give, says nothing about the file */
    RamVolumeRestore();
    Patch(Header, sizeof(NoRecord), NoRecord);
    MountVolume();
    Status = Listed(File, Parent, L"1.log", &Allocated);
    HOST_CHECK_MSG(!NT_SUCCESS(Status) && Status != STATUS_FILE_DELETED, "0x%08x", Status);
    RamVolumeRestore();
    MountVolume();
    RamVolumeFailReadAfter = 0;
    Status = Listed(File, Parent, L"1.log", &Allocated);
    RamVolumeFailReadAfter = -1;
    HOST_CHECK_MSG(!NT_SUCCESS(Status) && Status != STATUS_FILE_DELETED, "0x%08x", Status);
    HOST_CHECK(Listed(File, Parent, L"1.log", &Allocated) == STATUS_SUCCESS && Allocated);
    return HOST_CHECK_DONE();
}
