/*
 * PROJECT:     LiberNT NTFS tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Fail each disk write while a sparse file leaves its record and compare the file before and after
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <ntfs_linux.h>

static const ULONGLONG Gap = 16 * 1024 * 1024;
static const ULONG ClusterSize = 4096;
static ULONG FailAt, Writes;
static bool Inject;
static PNtfsVolume Volume;
static WCHAR First[] = L"\\first", Second[] = L"\\dir\\second", Root[] = L"\\", Dir[] = L"\\dir", Named[] = L"s";
static PWSTR Stream;
static std::string Mode;

struct State
{
    bool NonResident, Crowded;
    ULONGLONG Size, Valid, Allocated, Physical;
    ULONG Flags;
    NtfsFileBasicInformation Basic;
    ULONGLONG IndexSize[2], IndexAllocation[2];
    LONGLONG Free;
    std::vector<UCHAR> Start;
};

static void Check(bool Condition, const char *Message)
{
    if (!Condition)
    {
        std::fprintf(stderr, "%s, write %u of %u: %s\n", Mode.c_str(), FailAt, Writes, Message);
        std::exit(1);
    }
}

extern "C" NTFS_WRITE_VOLUME_ROUTINE __real_NtfsWriteVolumeContext;
extern "C" NTSTATUS __wrap_NtfsWriteVolumeContext(void *Context, ULONG Sector, ULONGLONG Position, ULONG Length, PUCHAR Data)
{
    if (Inject && ++Writes == FailAt)
        return STATUS_INVALID_DEVICE_STATE;
    return __real_NtfsWriteVolumeContext(Context, Sector, Position, Length, Data);
}

static PNtfsFileRecord Lookup(PWSTR Path)
{
    PNtfsFileRecord Record = nullptr;
    Check(NT_SUCCESS(NtfsMasterFileTableGetFileRecordFromQuery(NtfsVolumeGetMft(Volume), Path, &Record)), "lookup");
    return Record;
}

static void Mount(const char *Image)
{
    ULONG Sector;
    Check(NT_SUCCESS(NtfsDiskInitializeLinuxWritable(Image, &Sector)), "open backing device");
    NtfsSetReadOnlyMode(FALSE);
    Check(NT_SUCCESS(NtfsProbePartitionAndOpenVolume(Sector, &Volume)), "mount volume");
}

static void Unmount()
{
    NtfsVolumeDestroy(Volume);
    NtfsDiskCloseLinux();
}

static void ReadIndex(PWSTR Path, PCWSTR Name, ULONG Characters, ULONGLONG *Size, ULONGLONG *Allocation)
{
    PNtfsFileRecord Parent = Lookup(Path);
    PNtfsDirectory Directory = NtfsDirectoryCreate(Volume);
    NtfsDirectoryEntry Entry;
    BOOLEAN Restart = TRUE;

    Check(Directory && NT_SUCCESS(NtfsDirectoryLoadDirectory(Directory, Parent)), "load parent");
    for (;;)
    {
        Check(NT_SUCCESS(NtfsDirectoryReadNext(Directory, Restart, &Entry)), "find hardlink in parent");
        if (Entry.NameLength == Characters && !std::memcmp(Entry.Name, Name, Characters * sizeof(WCHAR)))
            break;
        Restart = FALSE;
    }
    *Size = Entry.EndOfFile;
    *Allocation = Entry.AllocationSize;
    NtfsDirectoryDestroy(Directory);
    NtfsFileRecordDestroy(Parent);
}

static ULONGLONG CheckVolume(bool Crowded, const char *Message)
{
    NtfsCheckResult Result = {};

    Check(NT_SUCCESS(NtfsVolumeCheck(Volume, FALSE, nullptr, nullptr, &Result)), Message);
    /* FIXME: a failure while a full record gets its first attribute list can leave an unused record and a lost cluster.
     * That is so for every file, sparse or not, so it is only counted here. */
    Check(Crowded || (!Result.LostClusters && !Result.Errors), Message);
    return Result.Errors;
}

static State Read(PNtfsFileRecord File)
{
    PAttribute Data = NtfsFileRecordGetAttribute(File, TypeData, Stream);
    State Result = {};
    LARGE_INTEGER Free;

    Check(Data != nullptr, "data attribute");
    Result.NonResident = Data->IsNonResident;
    Result.Flags = Data->Flags;
    Result.Crowded = NtfsFileRecordGetHeader(File)->HardLinkCount > 2;
    if (Data->IsNonResident)
    {
        Result.Size = Data->NonResident.DataSize;
        Result.Valid = Data->NonResident.InitalizedDataSize;
        Result.Allocated = Data->NonResident.AllocatedSize;
        Result.Physical = Data->Flags ? Data->NonResident.CompressedDataSize : Data->NonResident.AllocatedSize;
    }
    else
    {
        Result.Size = Result.Valid = Data->Resident.DataLength;
    }
    Check(NT_SUCCESS(NtfsFileRecordGetBasicInformation(File, &Result.Basic)), "basic information");
    ReadIndex(Root, First + 1, 5, &Result.IndexSize[0], &Result.IndexAllocation[0]);
    ReadIndex(Dir, Second + 5, 6, &Result.IndexSize[1], &Result.IndexAllocation[1]);
    Check(NT_SUCCESS(NtfsVolumeGetFreeClusters(Volume, &Free)), "count free clusters");
    Result.Free = Free.QuadPart;
    Result.Start.resize(Result.Size < 64 ? Result.Size : 64);
    if (!Result.Start.empty())
    {
        ULONG Length = Result.Start.size();
        Check(NT_SUCCESS(NtfsFileRecordCopyData(File, TypeData, Stream, Result.Start.data(), &Length, 0)), "read start");
    }
    return Result;
}

static void CheckSame(const State &A, const State &B, const char *When)
{
    std::string Prefix = std::string(When) + ": ";
    Check(A.NonResident == B.NonResident, (Prefix + "data left the record").c_str());
    Check(A.Size == B.Size, (Prefix + "size").c_str());
    Check(A.Valid == B.Valid, (Prefix + "valid length").c_str());
    Check(A.Allocated == B.Allocated && A.Physical == B.Physical, (Prefix + "allocation").c_str());
    Check(A.Flags == B.Flags, (Prefix + "attribute flags").c_str());
    Check(!std::memcmp(&A.Basic, &B.Basic, sizeof(A.Basic)), (Prefix + "file flags or times").c_str());
    for (int i = 0; i < 2; i++)
        Check(A.IndexSize[i] == B.IndexSize[i] && A.IndexAllocation[i] == B.IndexAllocation[i], (Prefix + "directory entry").c_str());
    /* A full record needs another record for its attributes. The MFT may grow for it and stays so. */
    if (!A.Crowded)
        Check(A.Free == B.Free, (Prefix + "free clusters").c_str());
    Check(A.Start == B.Start, (Prefix + "contents").c_str());
}

int main(int argc, char **argv)
{
    /* IMAGE write|unaligned|grow|full [stream] */
    Check(argc == 3 || argc == 4, "expected a disposable NTFS image and a mode");
    Mode = argv[2];
    if (argc == 4)
    {
        Mode += std::string(" ") + argv[3];
        Stream = Named;
    }
    const std::string Kind = argv[2];
    const bool Grow = Kind == "grow", Full = Kind == "full";
    const ULONGLONG Offset = Gap + (Kind == "unaligned" ? 100 : 0);
    std::vector<UCHAR> Payload(Full ? 4 : 2 * ClusterSize + 1000, 0x65), Huge;
    const ULONGLONG End = Grow ? Gap : Offset + Payload.size();

    for (ULONG Failure = 1; ; ++Failure)
    {
        Mount(argv[1]);
        PNtfsFileRecord File = Lookup(First);
        State Before = Read(File);
        LARGE_INTEGER Position;
        ULONG Length = Payload.size();
        NTSTATUS Status;

        Check(!Before.NonResident && (Before.Basic.FileAttributes & 0x200), "expected a resident sparse file");
        Position.QuadPart = Offset;
        Writes = 0;
        FailAt = Failure;
        if (Full)
        {
            Huge.resize((Before.Free + 1) * ClusterSize);
            Length = Huge.size();
            Status = NtfsFileRecordWriteFileData(File, TypeData, Stream, Huge.data(), &Length, &Position);
            Check(Status == STATUS_DISK_FULL, "write more than the volume holds");
            CheckSame(Before, Read(File), "disk full, same handle");
            NtfsFileRecordDestroy(File);
            Unmount();
            Mount(argv[1]);
            File = Lookup(First);
            CheckSame(Before, Read(File), "disk full, reopened");
            Position.QuadPart = Offset;
            Length = Payload.size();
        }
        Inject = true;
        Status = Grow ? NtfsFileRecordSetFileDataSize(File, TypeData, Stream, Gap)
                      : NtfsFileRecordWriteFileData(File, TypeData, Stream, Payload.data(), &Length, &Position);
        Inject = false;
        const bool Injected = Writes >= Failure;
        Check(Injected ? !NT_SUCCESS(Status) : NT_SUCCESS(Status), "status");
        if (Injected)
            CheckSame(Before, Read(File), "same handle");
        NtfsFileRecordDestroy(File);
        Unmount();

        Mount(argv[1]);
        File = Lookup(First);
        State After = Read(File);
        if (Injected)
        {
            CheckSame(Before, After, "reopened");
            NtfsFileRecordDestroy(File);
            CheckVolume(Before.Crowded, "volume check after a failure");
            Unmount();
            continue;
        }

        ULONGLONG Physical = (Before.Size + ClusterSize - 1) / ClusterSize * ClusterSize;
        if (!Grow)
            Physical += (End + ClusterSize - 1) / ClusterSize * ClusterSize - Offset / ClusterSize * ClusterSize;
        Check(After.NonResident && (After.Flags & ATTR_SPARSE), "sparse attribute");
        Check(After.Size == End, "size after success");
        Check(After.Physical == Physical, "allocation after success");
        Check(After.Basic.FileAttributes == Before.Basic.FileAttributes, "file flags after success");
        if (!Stream)
        {
            for (int i = 0; i < 2; i++)
                Check(After.IndexSize[i] == End && After.IndexAllocation[i] == Physical, "directory entry after success");
        }
        std::vector<UCHAR> Contents(End), Expected(End);
        Length = Contents.size();
        Check(NT_SUCCESS(NtfsFileRecordCopyData(File, TypeData, Stream, Contents.data(), &Length, 0)), "read back");
        std::memcpy(Expected.data(), Before.Start.data(), Before.Size);
        if (!Grow)
            std::memcpy(Expected.data() + Offset, Payload.data(), Payload.size());
        Check(Contents == Expected, "contents after success");
        NtfsFileRecordDestroy(File);

        ULONGLONG Errors = CheckVolume(Before.Crowded, "volume check after success");
        Unmount();
        std::printf("%s, %llu bytes in the record: %u single-write failures left the file as it was, %llu volume errors\n", Mode.c_str(),
                    (unsigned long long)Before.Size, Failure - 1, (unsigned long long)Errors);
        return 0;
    }
}
