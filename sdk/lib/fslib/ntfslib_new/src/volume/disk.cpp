/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     NTFS filesystem driver
 * COPYRIGHT:   Copyright 2024 Carl Bialorucki <carl.bialorucki@reactos.org>
 *              Copyright 2024 Justin Miller <justin.miller@reactos.org>
 */

#include "ntfslib_new.h"
#include "ntfslib_new_internal.h"

NTSTATUS
Volume::ReadVolume(_In_    ULONGLONG Offset,
                   _In_    ULONG Length,
                   _Inout_ PUCHAR Buffer)
{
    ULONGLONG VolumeBytes;

    if (BytesPerSector == 0 ||
        SectorsInVolume > (ULONGLONG)-1 / BytesPerSector)
    {
        return STATUS_FILE_CORRUPT_ERROR;
    }

    VolumeBytes = SectorsInVolume * BytesPerSector;
    if (Offset > VolumeBytes || Length > VolumeBytes - Offset)
        return STATUS_END_OF_FILE;

    if (StagedWrites* Writes = CurrentStagedWrites())
        return Writes->Read(Offset, Length, Buffer);

    return NtfsReadVolumeContext(IoContext,
                                 BytesPerSector,
                                 Offset,
                                 Length,
                                 Buffer);
}

NTSTATUS
Volume::WriteVolume(_In_ ULONGLONG Offset, _In_ ULONG Length, _Inout_ PUCHAR Buffer,
                    _In_ NTFS_WRITE_VOLUME_ROUTINE *Write)
{
    ULONGLONG VolumeBytes;

    if (BytesPerSector == 0 ||
        SectorsInVolume > (ULONGLONG)-1 / BytesPerSector)
    {
        return STATUS_FILE_CORRUPT_ERROR;
    }

    VolumeBytes = SectorsInVolume * BytesPerSector;
    if (Offset > VolumeBytes || Length > VolumeBytes - Offset)
        return STATUS_DISK_FULL;

    if (StagedWrites* Writes = CurrentStagedWrites())
        return Writes->Write(Offset, Length, Buffer);

    return Write(IoContext, BytesPerSector, Offset, Length, Buffer);
}

NTSTATUS
Volume::FlushVolume()
{
    return NtfsFlushVolumeContext(IoContext);
}

StagedWrites*
Volume::CurrentStagedWrites() const
{
    return NtfsReadPointerAcquire(&StagingThread) == NtfsCurrentThread() ? Staged : NULL;
}

#define STAGED_BLOCK_SIZE 4096

StagedWrites::StagedWrites(_In_ Volume* DiskVolume)
    : DiskVolume(DiskVolume),
      BlockSize(DiskVolume->BytesPerSector > STAGED_BLOCK_SIZE ? DiskVolume->BytesPerSector : STAGED_BLOCK_SIZE)
{
    ASSERT(BlockSize % DiskVolume->BytesPerSector == 0);
    ASSERT(BlockSize / DiskVolume->BytesPerSector <= RTL_NUMBER_OF(Blocks[0]->LastWrite));
}

StagedWrites::~StagedWrites()
{
    ASSERT(DiskVolume->Staged != this);
    for (ULONG Index = 0; Index < StageCount; Index++)
    {
        while (Blocks[Index])
        {
            PNtfsStagedBlock Block = Blocks[Index];

            Blocks[Index] = Block->Next;
            delete[] reinterpret_cast<PUCHAR>(Block);
        }
    }
    FreeDataRun(ReleaseRuns);
}

void
StagedWrites::Begin()
{
    ASSERT(!DiskVolume->Staged && !DiskVolume->StagingThread);
    DiskVolume->Staged = this;
    NtfsWritePointerRelease(&DiskVolume->StagingThread, NtfsCurrentThread());
}

void
StagedWrites::End()
{
    ASSERT(DiskVolume->CurrentStagedWrites() == this);
    NtfsWritePointerRelease(&DiskVolume->StagingThread, NULL);
    DiskVolume->Staged = NULL;
}

NTSTATUS
StagedWrites::Read(_In_ ULONGLONG Offset,
                   _In_ ULONG Length,
                   _Inout_ PUCHAR Buffer) const
{
    ULONG SectorSize = DiskVolume->BytesPerSector;
    NTSTATUS Status;

    Status = NtfsReadVolumeContext(DiskVolume->IoContext, SectorSize, Offset, Length, Buffer);
    if (!NT_SUCCESS(Status))
        return Status;

    /* A later stage changed what an earlier one left. */
    for (ULONG Index = 0; Index < StageCount; Index++)
    {
        for (PNtfsStagedBlock Block = Blocks[Index]; Block; Block = Block->Next)
        {
            if (Block->Offset >= Offset + Length || Block->Offset + Block->Length <= Offset)
                continue;
            for (ULONG Sector = 0; Sector * SectorSize < Block->Length; Sector++)
            {
                ULONGLONG Start = Block->Offset + Sector * SectorSize;
                ULONGLONG Stop = min(Block->Offset + (Sector + 1) * SectorSize, Offset + Length);

                if (Start < Offset)
                    Start = Offset;
                if (!Block->LastWrite[Sector] || Start >= Stop)
                    continue;
                RtlCopyMemory(Buffer + (ULONG)(Start - Offset),
                              Block->Images + Block->Length + (ULONG)(Start - Block->Offset),
                              (ULONG)(Stop - Start));
            }
        }
    }
    return STATUS_SUCCESS;
}

NTSTATUS
StagedWrites::GetBlock(_In_ ULONGLONG Offset,
                       _Out_ PNtfsStagedBlock* Block)
{
    ULONGLONG VolumeBytes = DiskVolume->SectorsInVolume * DiskVolume->BytesPerSector;
    PNtfsStagedBlock NewBlock;
    ULONG Length;
    NTSTATUS Status;

    ASSERT(Offset % BlockSize == 0 && Offset < VolumeBytes);
    for (*Block = Blocks[Stage]; *Block; *Block = (*Block)->Next)
    {
        if ((*Block)->Offset == Offset)
            return STATUS_SUCCESS;
    }

    Length = (ULONG)min((ULONGLONG)BlockSize, VolumeBytes - Offset);
    NewBlock = reinterpret_cast<PNtfsStagedBlock>(
        new(PagedPool, TAG_STAGED_WRITES) UCHAR[FIELD_OFFSET(NtfsStagedBlock, Images) + 2 * Length]);
    if (!NewBlock)
        return STATUS_INSUFFICIENT_RESOURCES;

    RtlZeroMemory(NewBlock, FIELD_OFFSET(NtfsStagedBlock, Images));
    NewBlock->Offset = Offset;
    NewBlock->Length = Length;
    Status = Read(Offset, Length, NewBlock->Images);
    if (!NT_SUCCESS(Status))
    {
        delete[] reinterpret_cast<PUCHAR>(NewBlock);
        return Status;
    }
    RtlCopyMemory(NewBlock->Images + Length, NewBlock->Images, Length);
    NewBlock->Next = Blocks[Stage];
    Blocks[Stage] = NewBlock;
    *Block = NewBlock;
    return STATUS_SUCCESS;
}

NTSTATUS
StagedWrites::Write(_In_ ULONGLONG Offset,
                    _In_ ULONG Length,
                    _In_ const UCHAR* Buffer)
{
    ULONG Number = ++WriteCount | (RemovesNames ? RemovalFlag : 0);

    while (Length != 0)
    {
        ULONG BlockOffset = (ULONG)(Offset % BlockSize);
        ULONG Chunk = min(Length, BlockSize - BlockOffset);
        PNtfsStagedBlock Block;
        NTSTATUS Status;

        Status = GetBlock(Offset - BlockOffset, &Block);
        if (!NT_SUCCESS(Status))
        {
            if (NT_SUCCESS(Failure))
                Failure = Status;
            return Status;
        }

        ASSERT(Chunk <= Block->Length - BlockOffset);
        RtlCopyMemory(Block->Images + Block->Length + BlockOffset, Buffer, Chunk);
        for (ULONG Sector = BlockOffset / DiskVolume->BytesPerSector;
             Sector * DiskVolume->BytesPerSector < BlockOffset + Chunk;
             Sector++)
        {
            /* With a new name in it, the sector does not wait for the removals. */
            if (!RemovesNames || !Block->LastWrite[Sector] || (Block->LastWrite[Sector] & RemovalFlag))
                Block->LastWrite[Sector] = Number;
        }

        Offset += Chunk;
        Buffer += Chunk;
        Length -= Chunk;
    }
    return STATUS_SUCCESS;
}

void
StagedWrites::StartRelease()
{
    ASSERT(Stage == NameStage);
    Stage = ReleaseStage;
    RemovesNames = FALSE;
}

/* The writes in the order they are published: all of them, then once more those that take names away. */
ULONG
StagedWrites::WriteAt(_In_ ULONG Index) const
{
    return Index < WriteCount ? Index + 1 : (Index - WriteCount + 1) | RemovalFlag;
}

/* Writes what one of the held writes changed last, neighbours together. A restore goes on past a failure. */
NTSTATUS
StagedWrites::WriteSectors(_Inout_ PNtfsStagedBlock Block,
                           _In_ ULONG Write,
                           _In_ BOOLEAN Restore)
{
    ULONG SectorSize = DiskVolume->BytesPerSector;
    ULONG Count = Block->Length / SectorSize;
    PUCHAR Image = Block->Images + (Restore ? 0 : Block->Length);
    NTSTATUS Result = STATUS_SUCCESS;

    ASSERT(Write != 0);
    for (ULONG First = 0; First < Count; First++)
    {
        ULONG Last = First;
        NTSTATUS Status;

        while (Last < Count && Block->LastWrite[Last] == Write &&
               (!Restore || (Block->WrittenSectors & (1 << Last))))
        {
            /* A failed write may have changed any part of it. */
            Block->WrittenSectors |= (UCHAR)(1 << Last);
            Last++;
        }
        if (Last == First)
            continue;
        Status = NtfsWriteVolumeContext(DiskVolume->IoContext,
                                        SectorSize,
                                        Block->Offset + First * SectorSize,
                                        (Last - First) * SectorSize,
                                        Image + First * SectorSize);
        if (!NT_SUCCESS(Status))
        {
            if (!Restore)
                return Status;
            if (NT_SUCCESS(Result))
                Result = Status;
        }
        First = Last;
    }
    return Result;
}

void
StagedWrites::RestoreStage(_In_ ULONG Stage)
{
    NTSTATUS Result = STATUS_SUCCESS;

    /* Backwards, so that the new name goes last from where it was put first. */
    for (ULONG Index = 2 * WriteCount; Index-- != 0;)
    {
        for (PNtfsStagedBlock Block = Blocks[Stage]; Block; Block = Block->Next)
        {
            NTSTATUS Status = WriteSectors(Block, WriteAt(Index), TRUE);

            if (!NT_SUCCESS(Status))
                Result = Status;
        }
    }
    if (!NT_SUCCESS(Result))
        DPRINT1("A failed change could not be undone: 0x%lx. The volume needs a check.\n", Result);
}

NTSTATUS
StagedWrites::Publish(_In_ ULONG Stage)
{
    NTSTATUS Status = STATUS_SUCCESS;

    ASSERT(Stage < StageCount && NT_SUCCESS(Failure));
    ASSERT(DiskVolume->Staged != this);

    /*
     * In the order of the operation, which writes a record after what it
     * refers to; a sector it changed again waits for its last contents.
     */
    for (ULONG Index = 0; NT_SUCCESS(Status) && Index < 2 * WriteCount; Index++)
    {
        for (PNtfsStagedBlock Block = Blocks[Stage]; NT_SUCCESS(Status) && Block; Block = Block->Next)
            Status = WriteSectors(Block, WriteAt(Index), FALSE);
    }

    if (!NT_SUCCESS(Status))
        RestoreStage(Stage);
    return Status;
}
