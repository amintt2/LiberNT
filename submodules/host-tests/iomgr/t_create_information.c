/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Copy intent, oplock keys and stream identifiers a create leaves on its file object
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/io/iomgr/createinfo.c"
#include "ntos/fsrtl/ecp.c"
#include <hostrt.h>

static const GUID Parent = { 1, 2, 3, { 4, 5, 6, 7, 8, 9, 10, 11 } };
static const GUID Target = { 21, 22, 23, { 24, 25, 26, 27, 28, 29, 30, 31 } };

NTSTATUS
NTAPI
IopAllocateFileObjectExtension(PFILE_OBJECT FileObject)
{
    if (FileObject->FileObjectExtension == NULL)
        FileObject->FileObjectExtension = ExAllocatePoolZero(NonPagedPool, sizeof(FILE_OBJECT_EXTENSION), TAG_IO);
    return FileObject->FileObjectExtension != NULL ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

static VOID
Release(PFILE_OBJECT File)
{
    if (File->FileObjectExtension != NULL)
    {
        IopReleaseCreateRecord(File->FileObjectExtension);
        ExFreePoolWithTag(File->FileObjectExtension, TAG_IO);
        File->FileObjectExtension = NULL;
    }
}

static VOID
TestCapture(VOID)
{
    EXTENDED_CREATE_DUAL_OPLOCK_KEYS Keys = { Parent, Target };
    EXTENDED_CREATE_INFORMATION Information = { 0 };
    IOP_EXTENDED_CREATE Captured;
    UCHAR Ea[8];

    Information.ExtendedCreateFlags = EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY;
    Information.EaBuffer = Ea;
    Information.EaLength = sizeof(Ea);
    Information.DualOplockKeys = &Keys;

    HOST_CHECK(IopCaptureExtendedCreate(&Information, sizeof(Information), KernelMode, &Captured) == STATUS_SUCCESS);
    HOST_CHECK(Captured.Flags == EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY);
    HOST_CHECK(Captured.EaBuffer == Ea && Captured.EaLength == sizeof(Ea));
    HOST_CHECK(Captured.OplockKeys.Version == OPLOCK_KEY_VERSION_WIN8);
    HOST_CHECK(Captured.OplockKeys.Flags == (OPLOCK_KEY_FLAG_PARENT_KEY | OPLOCK_KEY_FLAG_TARGET_KEY));
    HOST_CHECK(IsEqualGUID(&Captured.OplockKeys.ParentOplockKey, &Parent));
    HOST_CHECK(IsEqualGUID(&Captured.OplockKeys.TargetOplockKey, &Target));

    RtlZeroMemory(&Keys.ParentOplockKey, sizeof(GUID));
    HOST_CHECK(IopCaptureExtendedCreate(&Information, sizeof(Information), KernelMode, &Captured) == STATUS_SUCCESS);
    HOST_CHECK(Captured.OplockKeys.Flags == OPLOCK_KEY_FLAG_TARGET_KEY);

    HOST_CHECK(IopCaptureExtendedCreate(&Information, 24, KernelMode, &Captured) == STATUS_SUCCESS);
    HOST_CHECK(Captured.OplockKeys.Flags == 0 && Captured.EaBuffer == Ea);

    HOST_CHECK(IopCaptureExtendedCreate(NULL, 0, KernelMode, &Captured) == STATUS_INVALID_PARAMETER);
    HOST_CHECK(IopCaptureExtendedCreate(&Information, 0, KernelMode, &Captured) == STATUS_INVALID_PARAMETER);
    HOST_CHECK(IopCaptureExtendedCreate(&Information, sizeof(Information) + 8, KernelMode, &Captured) == STATUS_INVALID_PARAMETER);
    Information.ExtendedCreateFlags = 4;
    HOST_CHECK(IopCaptureExtendedCreate(&Information, sizeof(Information), KernelMode, &Captured) == STATUS_INVALID_PARAMETER);
}

static VOID
TestRecord(VOID)
{
    FILE_OBJECT File = { 0 };
    OPEN_PACKET Packet = { 0 };
    OPLOCK_KEY_CONTEXT Keys = { 0 };
    LONG Allocations = HostPoolAllocations, Frees = HostPoolFrees;

    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    HOST_CHECK(File.FileObjectExtension == NULL);
    HOST_CHECK(!IoCheckFileObjectOpenedAsCopySource(&File) && !IoCheckFileObjectOpenedAsCopyDestination(&File));
    HOST_CHECK(IoGetOplockKeyContext(&File) == NULL && IoGetOplockKeyContextEx(&File) == NULL);

    Packet.ExtendedCreateFlags = EX_CREATE_FLAG_FILE_SOURCE_OPEN_FOR_COPY;
    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    HOST_CHECK(IoCheckFileObjectOpenedAsCopySource(&File) && !IoCheckFileObjectOpenedAsCopyDestination(&File));
    HOST_CHECK(IoGetOplockKeyContextEx(&File) == NULL);
    Release(&File);

    Keys.Version = OPLOCK_KEY_VERSION_WIN8;
    Keys.Flags = OPLOCK_KEY_FLAG_PARENT_KEY;
    Keys.ParentOplockKey = Parent;
    Packet.ExtendedCreateFlags = EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY | IOP_EX_CREATE_OPLOCK_KEYS;
    Packet.CreateFileType = CreateFileTypeNone;
    Packet.MailslotOrPipeParameters = &Keys;
    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    HOST_CHECK(!IoCheckFileObjectOpenedAsCopySource(&File) && IoCheckFileObjectOpenedAsCopyDestination(&File));
    HOST_CHECK(IoGetOplockKeyContextEx(&File) != NULL && IoGetOplockKeyContext(&File) == NULL);
    HOST_CHECK(IsEqualGUID(&IoGetOplockKeyContextEx(&File)->ParentOplockKey, &Parent));
    Release(&File);
    HOST_CHECK(HostPoolAllocations - Allocations == HostPoolFrees - Frees);
}

static VOID
TestEcps(VOID)
{
    PDUAL_OPLOCK_KEY_ECP_CONTEXT Dual;
    POPLOCK_KEY_ECP_CONTEXT Single;
    POPLOCK_KEY_CONTEXT Keys;
    FILE_OBJECT File = { 0 };
    OPEN_PACKET Packet = { 0 };
    PECP_LIST List;

    HOST_CHECK(FsRtlAllocateExtraCreateParameterList(0, &List) == STATUS_SUCCESS);
    Packet.DriverCreateContext.ExtraCreateParameter = List;
    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    HOST_CHECK(File.FileObjectExtension == NULL);

    HOST_CHECK(FsRtlAllocateExtraCreateParameter(&IopOplockKeyEcp, sizeof(*Single), 0, NULL, 'tseT', (PVOID *)&Single) == STATUS_SUCCESS);
    Single->OplockKey = Target;
    HOST_CHECK(FsRtlInsertExtraCreateParameter(List, Single) == STATUS_SUCCESS);
    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    Keys = IoGetOplockKeyContextEx(&File);
    HOST_CHECK(Keys != NULL && Keys->Version == OPLOCK_KEY_VERSION_WIN7 && Keys->Flags == OPLOCK_KEY_FLAG_TARGET_KEY);
    HOST_CHECK(IoGetOplockKeyContext(&File) != NULL &&
               IsEqualGUID(&IoGetOplockKeyContext(&File)->OplockKey, &Target));
    Release(&File);

    HOST_CHECK(FsRtlAllocateExtraCreateParameter(&IopDualOplockKeyEcp, sizeof(*Dual), 0, NULL, 'tseT', (PVOID *)&Dual) == STATUS_SUCCESS);
    RtlZeroMemory(Dual, sizeof(*Dual));
    Dual->ParentOplockKey = Parent;
    Dual->ParentOplockKeySet = TRUE;
    Dual->TargetOplockKey = Target;
    HOST_CHECK(FsRtlInsertExtraCreateParameter(List, Dual) == STATUS_SUCCESS);
    HOST_CHECK(IopRecordCreate(&File, &Packet) == STATUS_SUCCESS);
    Keys = IoGetOplockKeyContextEx(&File);
    HOST_CHECK(Keys != NULL && Keys->Version == OPLOCK_KEY_VERSION_WIN8 && Keys->Flags == OPLOCK_KEY_FLAG_PARENT_KEY);
    HOST_CHECK(IoGetOplockKeyContext(&File) == NULL);
    Release(&File);
    FsRtlFreeExtraCreateParameterList(List);
}

static VOID
TestStreams(VOID)
{
    FILE_OBJECT File = { 0 };
    PVOID First, Second, Again;
    ULONG Allocations = HostPoolAllocations, Frees = HostPoolFrees;
    int One, Two, Three;

    HOST_CHECK(IoAllocateSfioStreamIdentifier(NULL, 8, &One, &First) == STATUS_INVALID_PARAMETER_1);
    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, 0, &One, &First) == STATUS_INVALID_PARAMETER_2);
    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, MAXULONG, &One, &First) == STATUS_INVALID_PARAMETER_2);
    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, 8, NULL, &First) == STATUS_INVALID_PARAMETER_3);
    HOST_CHECK(IoGetSfioStreamIdentifier(&File, &One) == NULL);
    HOST_CHECK(IoFreeSfioStreamIdentifier(&File, &One) == STATUS_NOT_FOUND);

    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, 40, &One, &First) == STATUS_SUCCESS);
    HOST_CHECK(First != NULL && ((ULONG_PTR)First & (MEMORY_ALLOCATION_ALIGNMENT - 1)) == 0);
    RtlFillMemory(First, 40, 0x5A);
    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, 8, &Two, &Second) == STATUS_SUCCESS);
    HOST_CHECK(IoAllocateSfioStreamIdentifier(&File, 8, &One, &Again) == STATUS_OBJECT_NAME_COLLISION && Again == NULL);
    HOST_CHECK(IoGetSfioStreamIdentifier(&File, &One) == First && IoGetSfioStreamIdentifier(&File, &Two) == Second);
    HOST_CHECK(IoFreeSfioStreamIdentifier(&File, &Three) == STATUS_NOT_FOUND);
    HOST_CHECK(IoFreeSfioStreamIdentifier(&File, &One) == STATUS_SUCCESS);
    HOST_CHECK(IoGetSfioStreamIdentifier(&File, &One) == NULL && IoGetSfioStreamIdentifier(&File, &Two) == Second);
    Release(&File);
    HOST_CHECK(HostPoolAllocations - Allocations == HostPoolFrees - Frees);
}

int
main(void)
{
    TestCapture();
    TestRecord();
    TestEcps();
    TestStreams();
    return HOST_CHECK_DONE();
}
