/*
 * PROJECT:     LiberNT Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What a create leaves on its file object: copy intent, oplock keys and stream identifiers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntoskrnl.h>
#include "../ioint.h"

#define NDEBUG
#include <debug.h>

#define TAG_IO_OPLOCK_KEYS 'kOoI'
#define TAG_IO_SFIO        'fSoI'

#define IOP_EXTENDED_CREATE_FLAGS \
    (EX_CREATE_FLAG_FILE_SOURCE_OPEN_FOR_COPY | EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY)

typedef struct _IOP_OPLOCK_KEYS
{
    OPLOCK_KEY_CONTEXT Context;
    OPLOCK_KEY_ECP_CONTEXT Target;
} IOP_OPLOCK_KEYS, *PIOP_OPLOCK_KEYS;

typedef struct _IOP_SFIO_STREAM
{
    struct _IOP_SFIO_STREAM *Next;
    PVOID Signature;
    DECLSPEC_ALIGN(MEMORY_ALLOCATION_ALIGNMENT) UCHAR Identifier[ANYSIZE_ARRAY];
} IOP_SFIO_STREAM, *PIOP_SFIO_STREAM;

static const GUID IopOplockKeyEcp =
    { 0x48850596, 0x3050, 0x4be7, { 0x98, 0x63, 0xfe, 0xc3, 0x50, 0xce, 0x8d, 0x7f } };
static const GUID IopDualOplockKeyEcp =
    { 0x41621a14, 0xb08b, 0x4df1, { 0xb6, 0x76, 0xa0, 0x5f, 0xfd, 0xf0, 0x1b, 0xea } };

static KSPIN_LOCK IopSfioStreamLock;

static
VOID
IopSetOplockKey(
    _Inout_ POPLOCK_KEY_CONTEXT Keys,
    _In_ USHORT Which,
    _In_ LPCGUID Key)
{
    static const GUID NoKey;

    ASSERT(Which == OPLOCK_KEY_FLAG_PARENT_KEY || Which == OPLOCK_KEY_FLAG_TARGET_KEY);
    if (IsEqualGUID(Key, &NoKey))
        return;
    if (Which == OPLOCK_KEY_FLAG_PARENT_KEY)
        Keys->ParentOplockKey = *Key;
    else
        Keys->TargetOplockKey = *Key;
    Keys->Flags |= Which;
}

NTSTATUS
IopCaptureExtendedCreate(
    _In_opt_ PVOID Buffer,
    _In_ ULONG Length,
    _In_ KPROCESSOR_MODE AccessMode,
    _Out_ PIOP_EXTENDED_CREATE Captured)
{
    EXTENDED_CREATE_INFORMATION Information;
    EXTENDED_CREATE_DUAL_OPLOCK_KEYS Keys;

    PAGED_CODE();

    RtlZeroMemory(Captured, sizeof(*Captured));
    RtlZeroMemory(&Information, sizeof(Information));
    RtlZeroMemory(&Keys, sizeof(Keys));

    /* The structure ended before the oplock keys when it was introduced */
    if (Buffer == NULL ||
        (Length != sizeof(Information) &&
         Length != FIELD_OFFSET(EXTENDED_CREATE_INFORMATION, DualOplockKeys)))
    {
        return STATUS_INVALID_PARAMETER;
    }

    _SEH2_TRY
    {
        if (AccessMode != KernelMode)
            ProbeForRead(Buffer, Length, TYPE_ALIGNMENT(EXTENDED_CREATE_INFORMATION));
        RtlCopyMemory(&Information, Buffer, Length);
        if (Information.DualOplockKeys != NULL)
        {
            if (AccessMode != KernelMode)
                ProbeForRead(Information.DualOplockKeys, sizeof(Keys), TYPE_ALIGNMENT(GUID));
            RtlCopyMemory(&Keys, Information.DualOplockKeys, sizeof(Keys));
        }
    }
    _SEH2_EXCEPT(AccessMode != KernelMode ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH)
    {
        _SEH2_YIELD(return _SEH2_GetExceptionCode());
    }
    _SEH2_END;

    if (Information.ExtendedCreateFlags & ~(LONGLONG)IOP_EXTENDED_CREATE_FLAGS)
        return STATUS_INVALID_PARAMETER;

    Captured->Flags = Information.ExtendedCreateFlags;
    Captured->EaBuffer = Information.EaBuffer;
    Captured->EaLength = Information.EaLength;
    IopSetOplockKey(&Captured->OplockKeys, OPLOCK_KEY_FLAG_PARENT_KEY, &Keys.ParentOplockKey);
    IopSetOplockKey(&Captured->OplockKeys, OPLOCK_KEY_FLAG_TARGET_KEY, &Keys.TargetOplockKey);
    if (Captured->OplockKeys.Flags != 0)
        Captured->OplockKeys.Version = OPLOCK_KEY_VERSION_WIN8;
    return STATUS_SUCCESS;
}

static
VOID
IopOplockKeysFromEcps(
    _In_ PECP_LIST EcpList,
    _Inout_ POPLOCK_KEY_CONTEXT Keys)
{
    PDUAL_OPLOCK_KEY_ECP_CONTEXT Dual = NULL;
    POPLOCK_KEY_ECP_CONTEXT Single = NULL;
    ULONG Size = 0;

    PAGED_CODE();

    if (NT_SUCCESS(FsRtlFindExtraCreateParameter(EcpList, &IopDualOplockKeyEcp, (PVOID *)&Dual, &Size)) &&
        Dual != NULL && Size >= sizeof(*Dual))
    {
        RtlZeroMemory(Keys, sizeof(*Keys));
        Keys->Version = OPLOCK_KEY_VERSION_WIN8;
        if (Dual->ParentOplockKeySet)
        {
            Keys->ParentOplockKey = Dual->ParentOplockKey;
            Keys->Flags |= OPLOCK_KEY_FLAG_PARENT_KEY;
        }
        if (Dual->TargetOplockKeySet)
        {
            Keys->TargetOplockKey = Dual->TargetOplockKey;
            Keys->Flags |= OPLOCK_KEY_FLAG_TARGET_KEY;
        }
        return;
    }

    if (NT_SUCCESS(FsRtlFindExtraCreateParameter(EcpList, &IopOplockKeyEcp, (PVOID *)&Single, &Size)) &&
        Single != NULL && Size >= sizeof(*Single))
    {
        RtlZeroMemory(Keys, sizeof(*Keys));
        Keys->Version = OPLOCK_KEY_VERSION_WIN7;
        Keys->TargetOplockKey = Single->OplockKey;
        Keys->Flags = OPLOCK_KEY_FLAG_TARGET_KEY;
    }
}

NTSTATUS
IopRecordCreate(
    _Inout_ PFILE_OBJECT FileObject,
    _In_ POPEN_PACKET OpenPacket)
{
    PFILE_OBJECT_EXTENSION Extension;
    OPLOCK_KEY_CONTEXT Keys = { 0 };
    PIOP_OPLOCK_KEYS Recorded = NULL;
    ULONG Flags = 0;
    NTSTATUS Status;

    PAGED_CODE();

    if (OpenPacket->ExtendedCreateFlags & IOP_EX_CREATE_OPLOCK_KEYS)
    {
        ASSERT(OpenPacket->CreateFileType == CreateFileTypeNone && OpenPacket->MailslotOrPipeParameters != NULL);
        Keys = *(POPLOCK_KEY_CONTEXT)OpenPacket->MailslotOrPipeParameters;
    }
    if (OpenPacket->DriverCreateContext.ExtraCreateParameter != NULL)
        IopOplockKeysFromEcps(OpenPacket->DriverCreateContext.ExtraCreateParameter, &Keys);
    if (OpenPacket->ExtendedCreateFlags & EX_CREATE_FLAG_FILE_SOURCE_OPEN_FOR_COPY)
        Flags |= IOP_FILE_OBJECT_EXT_COPY_SOURCE;
    if (OpenPacket->ExtendedCreateFlags & EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY)
        Flags |= IOP_FILE_OBJECT_EXT_COPY_DESTINATION;
    if (Flags == 0 && Keys.Flags == 0)
        return STATUS_SUCCESS;

    Status = IopAllocateFileObjectExtension(FileObject);
    if (!NT_SUCCESS(Status))
        return Status;
    Extension = FileObject->FileObjectExtension;
    ASSERT(Extension != NULL && Extension->OplockKeys == NULL);

    if (Keys.Flags != 0)
    {
        Recorded = ExAllocatePoolZero(NonPagedPoolNx, sizeof(*Recorded), TAG_IO_OPLOCK_KEYS);
        if (Recorded == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        Recorded->Context = Keys;
        Recorded->Target.OplockKey = Keys.TargetOplockKey;
        Extension->OplockKeys = Recorded;
    }
    InterlockedOr((PLONG)&Extension->FoExtFlags, Flags);
    return STATUS_SUCCESS;
}

VOID
IopReleaseCreateRecord(
    _Inout_ PFILE_OBJECT_EXTENSION Extension)
{
    PIOP_SFIO_STREAM Stream;

    if (Extension->OplockKeys != NULL)
    {
        ExFreePoolWithTag(Extension->OplockKeys, TAG_IO_OPLOCK_KEYS);
        Extension->OplockKeys = NULL;
    }
    while ((Stream = Extension->SfioStreams) != NULL)
    {
        Extension->SfioStreams = Stream->Next;
        ExFreePoolWithTag(Stream, TAG_IO_SFIO);
    }
}

static
BOOLEAN
IopFileObjectHasFlag(
    _In_ PFILE_OBJECT FileObject,
    _In_ ULONG Flag)
{
    PFILE_OBJECT_EXTENSION Extension;

    ASSERT(FileObject != NULL);
    Extension = FileObject->FileObjectExtension;
    return Extension != NULL && (Extension->FoExtFlags & Flag) != 0;
}

BOOLEAN
NTAPI
IoCheckFileObjectOpenedAsCopySource(
    _In_ PFILE_OBJECT FileObject)
{
    return IopFileObjectHasFlag(FileObject, IOP_FILE_OBJECT_EXT_COPY_SOURCE);
}

BOOLEAN
NTAPI
IoCheckFileObjectOpenedAsCopyDestination(
    _In_ PFILE_OBJECT FileObject)
{
    return IopFileObjectHasFlag(FileObject, IOP_FILE_OBJECT_EXT_COPY_DESTINATION);
}

POPLOCK_KEY_CONTEXT
NTAPI
IoGetOplockKeyContextEx(
    _In_ PFILE_OBJECT FileObject)
{
    PFILE_OBJECT_EXTENSION Extension;

    ASSERT(FileObject != NULL);
    Extension = FileObject->FileObjectExtension;
    if (Extension == NULL || Extension->OplockKeys == NULL)
        return NULL;
    return &Extension->OplockKeys->Context;
}

POPLOCK_KEY_ECP_CONTEXT
NTAPI
IoGetOplockKeyContext(
    _In_ PFILE_OBJECT FileObject)
{
    POPLOCK_KEY_CONTEXT Context = IoGetOplockKeyContextEx(FileObject);

    if (Context == NULL || !(Context->Flags & OPLOCK_KEY_FLAG_TARGET_KEY))
        return NULL;
    return &CONTAINING_RECORD(Context, IOP_OPLOCK_KEYS, Context)->Target;
}

static
PIOP_SFIO_STREAM *
IopFindSfioStream(
    _In_ PFILE_OBJECT_EXTENSION Extension,
    _In_ PVOID Signature)
{
    PIOP_SFIO_STREAM *Link = &Extension->SfioStreams;

    while (*Link != NULL && (*Link)->Signature != Signature)
        Link = &(*Link)->Next;
    return Link;
}

NTSTATUS
NTAPI
IoAllocateSfioStreamIdentifier(
    _In_ PFILE_OBJECT FileObject,
    _In_ ULONG Length,
    _In_ PVOID Signature,
    _Out_ PVOID *StreamIdentifier)
{
    PFILE_OBJECT_EXTENSION Extension;
    PIOP_SFIO_STREAM Stream, *Link;
    NTSTATUS Status;
    KIRQL OldIrql;

    if (FileObject == NULL)
        return STATUS_INVALID_PARAMETER_1;
    if (Length == 0 || Length > MAXULONG - FIELD_OFFSET(IOP_SFIO_STREAM, Identifier))
        return STATUS_INVALID_PARAMETER_2;
    if (Signature == NULL)
        return STATUS_INVALID_PARAMETER_3;
    ASSERT(StreamIdentifier != NULL);
    *StreamIdentifier = NULL;

    Status = IopAllocateFileObjectExtension(FileObject);
    if (!NT_SUCCESS(Status))
        return Status;
    Extension = FileObject->FileObjectExtension;
    ASSERT(Extension != NULL);

    Stream = ExAllocatePoolZero(NonPagedPoolNx, FIELD_OFFSET(IOP_SFIO_STREAM, Identifier) + (SIZE_T)Length, TAG_IO_SFIO);
    if (Stream == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    Stream->Signature = Signature;

    KeAcquireSpinLock(&IopSfioStreamLock, &OldIrql);
    Link = IopFindSfioStream(Extension, Signature);
    if (*Link != NULL)
        Status = STATUS_OBJECT_NAME_COLLISION;
    else
        *Link = Stream;
    KeReleaseSpinLock(&IopSfioStreamLock, OldIrql);

    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(Stream, TAG_IO_SFIO);
        return Status;
    }
    *StreamIdentifier = Stream->Identifier;
    return STATUS_SUCCESS;
}

PVOID
NTAPI
IoGetSfioStreamIdentifier(
    _In_ PFILE_OBJECT FileObject,
    _In_ PVOID Signature)
{
    PFILE_OBJECT_EXTENSION Extension;
    PIOP_SFIO_STREAM Stream;
    KIRQL OldIrql;

    ASSERT(FileObject != NULL);
    Extension = FileObject->FileObjectExtension;
    if (Extension == NULL)
        return NULL;
    KeAcquireSpinLock(&IopSfioStreamLock, &OldIrql);
    Stream = *IopFindSfioStream(Extension, Signature);
    KeReleaseSpinLock(&IopSfioStreamLock, OldIrql);
    return Stream != NULL ? Stream->Identifier : NULL;
}

NTSTATUS
NTAPI
IoFreeSfioStreamIdentifier(
    _In_ PFILE_OBJECT FileObject,
    _In_ PVOID Signature)
{
    PFILE_OBJECT_EXTENSION Extension;
    PIOP_SFIO_STREAM Stream, *Link;
    KIRQL OldIrql;

    if (FileObject == NULL || Signature == NULL)
        return STATUS_INVALID_PARAMETER;
    Extension = FileObject->FileObjectExtension;
    if (Extension == NULL)
        return STATUS_NOT_FOUND;

    KeAcquireSpinLock(&IopSfioStreamLock, &OldIrql);
    Link = IopFindSfioStream(Extension, Signature);
    Stream = *Link;
    if (Stream != NULL)
        *Link = Stream->Next;
    KeReleaseSpinLock(&IopSfioStreamLock, OldIrql);

    if (Stream == NULL)
        return STATUS_NOT_FOUND;
    ExFreePoolWithTag(Stream, TAG_IO_SFIO);
    return STATUS_SUCCESS;
}
