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

StagedWrites::StagedWrites(_In_ Volume* DiskVolume)
    : DiskVolume(DiskVolume)
{
}

StagedWrites::~StagedWrites()
{
    ASSERT(DiskVolume->Staged != this);
    while (First)
    {
        PNtfsStagedWrite Write = First;

        First = Write->Next;
        delete[] reinterpret_cast<PUCHAR>(Write);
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

/* Puts what a held write leaves over the part of Buffer it covers. */
void
StagedWrites::Overlay(_In_ const NtfsStagedWrite* Write,
                      _In_ ULONGLONG Offset,
                      _In_ ULONG Length,
                      _Inout_ PUCHAR Buffer)
{
    ULONGLONG Start = Write->Offset > Offset ? Write->Offset : Offset;
    ULONGLONG Stop = Write->Offset + Write->Length < Offset + Length ? Write->Offset + Write->Length : Offset + Length;

    if (Start < Stop)
    {
        RtlCopyMemory(Buffer + (ULONG)(Start - Offset),
                      Write->Images + (ULONG)(Start - Write->Offset),
                      (ULONG)(Stop - Start));
    }
}

NTSTATUS
StagedWrites::Read(_In_ ULONGLONG Offset,
                   _In_ ULONG Length,
                   _Inout_ PUCHAR Buffer) const
{
    NTSTATUS Status;

    Status = NtfsReadVolumeContext(DiskVolume->IoContext, DiskVolume->BytesPerSector, Offset, Length, Buffer);
    if (!NT_SUCCESS(Status))
        return Status;
    for (PNtfsStagedWrite Write = First; Write; Write = Write->Next)
        Overlay(Write, Offset, Length, Buffer);
    return STATUS_SUCCESS;
}

NTSTATUS
StagedWrites::Write(_In_ ULONGLONG Offset,
                    _In_ ULONG Length,
                    _In_ const UCHAR* Buffer)
{
    ULONG SectorSize = DiskVolume->BytesPerSector;
    ULONG SectorOffset = (ULONG)(Offset % SectorSize);
    ULONG HeldLength;
    PNtfsStagedWrite NewWrite;
    NTSTATUS Status = STATUS_SUCCESS;

    if (Length == 0)
        return STATUS_SUCCESS;
    ASSERT(Length <= MAXULONG / 4 - 2 * SectorSize);
    HeldLength = ALIGN_UP_BY(SectorOffset + Length, SectorSize);

    NewWrite = reinterpret_cast<PNtfsStagedWrite>(
        new(PagedPool, TAG_STAGED_WRITES) UCHAR[FIELD_OFFSET(NtfsStagedWrite, Images) + 2 * HeldLength]);
    if (!NewWrite)
        Status = STATUS_INSUFFICIENT_RESOURCES;
    else if (HeldLength != Length)
        Status = Read(Offset - SectorOffset, HeldLength, NewWrite->Images);
    if (!NT_SUCCESS(Status))
    {
        delete[] reinterpret_cast<PUCHAR>(NewWrite);
        if (NT_SUCCESS(Failure))
            Failure = Status;
        return Status;
    }

    RtlCopyMemory(NewWrite->Images + SectorOffset, Buffer, Length);
    NewWrite->Next = NULL;
    NewWrite->Previous = NULL;
    NewWrite->Offset = Offset - SectorOffset;
    NewWrite->Length = HeldLength;
    NewWrite->Stage = Stage;
    NewWrite->Deferred = DefersWrites;
    if (Last)
        Last->Next = NewWrite;
    else
        First = NewWrite;
    Last = NewWrite;
    return STATUS_SUCCESS;
}

void
StagedWrites::StartRelease()
{
    ASSERT(Stage == NameStage && !DefersWrites);
    Stage = ReleaseStage;
}

/* The writes of a stage in the order they are published, from NULL to NULL. */
PNtfsStagedWrite
StagedWrites::NextToPublish(_In_ ULONG Stage,
                            _In_opt_ PNtfsStagedWrite Write) const
{
    BOOLEAN Deferred = Write ? Write->Deferred : FALSE;

    Write = Write ? Write->Next : First;
    for (;;)
    {
        for (; Write; Write = Write->Next)
        {
            if (Write->Stage == Stage && Write->Deferred == Deferred)
                return Write;
        }
        if (Deferred)
            return NULL;
        Deferred = TRUE;
        Write = First;
    }
}

/* Settles what every write of the stage finds and leaves. This is all that can fail before the first one. */
NTSTATUS
StagedWrites::Prepare(_In_ ULONG Stage)
{
    for (PNtfsStagedWrite Write = First; Write; Write = Write->Next)
    {
        if (Write->Stage != Stage || !Write->Deferred)
            continue;
        /* It goes after these, which the operation made later, and must not take them back. */
        for (PNtfsStagedWrite Later = Write->Next; Later; Later = Later->Next)
        {
            if (Later->Stage == Stage && !Later->Deferred)
                Overlay(Later, Write->Offset, Write->Length, Write->Images);
        }
    }

    for (PNtfsStagedWrite Write = NextToPublish(Stage, NULL); Write; Write = NextToPublish(Stage, Write))
    {
        PUCHAR OldImage = Write->Images + Write->Length;
        NTSTATUS Status;

        Status = NtfsReadVolumeContext(DiskVolume->IoContext,
                                       DiskVolume->BytesPerSector,
                                       Write->Offset,
                                       Write->Length,
                                       OldImage);
        if (!NT_SUCCESS(Status))
            return Status;
        for (PNtfsStagedWrite Earlier = NextToPublish(Stage, NULL);
             Earlier != Write;
             Earlier = NextToPublish(Stage, Earlier))
        {
            Overlay(Earlier, Write->Offset, Write->Length, OldImage);
        }
    }
    return STATUS_SUCCESS;
}

/*
 * Takes the published writes back, the last one first. A write refers only to
 * what earlier ones put on the volume. So when one cannot be taken back, those
 * before it have to stay: without them it would name clusters that are free or
 * hold something else.
 */
void
StagedWrites::Undo(_In_ PNtfsStagedWrite Write)
{
    for (; Write; Write = Write->Previous)
    {
        PUCHAR OldImage = Write->Images + Write->Length;
        NTSTATUS Status;

        Status = NtfsWriteVolumeContext(DiskVolume->IoContext,
                                        DiskVolume->BytesPerSector,
                                        Write->Offset,
                                        Write->Length,
                                        OldImage);
        if (NT_SUCCESS(Status))
            continue;

        /* The write that failed first may never have reached the volume. */
        if (NT_SUCCESS(NtfsReadVolumeContext(DiskVolume->IoContext,
                                             DiskVolume->BytesPerSector,
                                             Write->Offset,
                                             Write->Length,
                                             Write->Images)) &&
            RtlCompareMemory(Write->Images, OldImage, Write->Length) == Write->Length)
        {
            continue;
        }
        DPRINT1("A failed change could not be undone: 0x%lx. The volume needs a check.\n", Status);
        Uncertain = TRUE;
        return;
    }
}

NTSTATUS
StagedWrites::Publish(_In_ ULONG Stage)
{
    PNtfsStagedWrite Published = NULL;
    NTSTATUS Status;

    ASSERT(Stage < StageCount && NT_SUCCESS(Failure));
    ASSERT(DiskVolume->Staged != this);

    Status = Prepare(Stage);
    if (!NT_SUCCESS(Status))
        return Status;

    for (PNtfsStagedWrite Write = NextToPublish(Stage, NULL); Write; Write = NextToPublish(Stage, Write))
    {
        if (RtlCompareMemory(Write->Images, Write->Images + Write->Length, Write->Length) == Write->Length)
            continue;
        /* A failed write may have changed any part of it. */
        Write->Previous = Published;
        Published = Write;
        Status = NtfsWriteVolumeContext(DiskVolume->IoContext,
                                        DiskVolume->BytesPerSector,
                                        Write->Offset,
                                        Write->Length,
                                        Write->Images);
        if (!NT_SUCCESS(Status))
        {
            Undo(Published);
            return Status;
        }
    }
    return STATUS_SUCCESS;
}
