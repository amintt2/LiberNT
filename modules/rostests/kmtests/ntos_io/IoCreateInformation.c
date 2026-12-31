/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Copy intent, oplock keys and stream identifiers of a file object
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

#define NDEBUG
#include <debug.h>

static const GUID ParentKey = { 0x11111111, 1, 2, { 3, 4, 5, 6, 7, 8, 9, 10 } };
static const GUID TargetKey = { 0x22222222, 1, 2, { 3, 4, 5, 6, 7, 8, 9, 10 } };
static const GUID OplockKeyEcp =
    { 0x48850596, 0x3050, 0x4be7, { 0x98, 0x63, 0xfe, 0xc3, 0x50, 0xce, 0x8d, 0x7f } };

static PDEVICE_OBJECT TestDevice;
static PDRIVER_DISPATCH SavedDispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
static const UCHAR HookedFunctions[] = { IRP_MJ_CREATE, IRP_MJ_CLEANUP, IRP_MJ_CLOSE };
static ULONG CreatesSeen, EaLengthSeen, OptionsSeen;
static BOOLEAN SourceSeen, DestinationSeen;

static
NTSTATUS
NTAPI
TestDispatch(
    _In_ PDEVICE_OBJECT DeviceObject,
    _Inout_ PIRP Irp)
{
    PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);

    if (DeviceObject != TestDevice)
        return SavedDispatch[Stack->MajorFunction](DeviceObject, Irp);

    if (Stack->MajorFunction == IRP_MJ_CREATE)
    {
        CreatesSeen++;
        EaLengthSeen = Stack->Parameters.Create.EaLength;
        OptionsSeen = Stack->Parameters.Create.SecurityContext->FullCreateOptions;
        SourceSeen = IoCheckFileObjectOpenedAsCopySource(Stack->FileObject);
        DestinationSeen = IoCheckFileObjectOpenedAsCopyDestination(Stack->FileObject);
    }
    Irp->IoStatus.Status = STATUS_SUCCESS;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static
VOID
HookDispatch(
    _In_ BOOLEAN Hook)
{
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(HookedFunctions); i++)
    {
        PVOID *Slot = (PVOID *)&KmtDriverObject->MajorFunction[HookedFunctions[i]];

        if (Hook)
            SavedDispatch[HookedFunctions[i]] = InterlockedExchangePointer(Slot, (PVOID)TestDispatch);
        else
            InterlockedExchangePointer(Slot, (PVOID)SavedDispatch[HookedFunctions[i]]);
    }
}

static
NTSTATUS
OpenDevice(
    _In_ ULONG Options,
    _In_opt_ PVOID EaBuffer,
    _In_ ULONG EaLength,
    _In_opt_ PECP_LIST EcpList,
    _Out_ PFILE_OBJECT *FileObject)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\KmtestCreateInformation");
    IO_DRIVER_CREATE_CONTEXT Context;
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK IoStatus;
    HANDLE Handle;
    NTSTATUS Status;

    *FileObject = NULL;
    CreatesSeen = 0;
    InitializeObjectAttributes(&Attributes, &Name, OBJ_KERNEL_HANDLE, NULL, NULL);
    IoInitializeDriverCreateContext(&Context);
    Context.ExtraCreateParameter = EcpList;
    Status = IoCreateFileEx(&Handle, FILE_READ_ATTRIBUTES, &Attributes, &IoStatus, NULL, 0,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, Options, EaBuffer, EaLength,
                            CreateFileTypeNone, NULL, 0, &Context);
    if (!NT_SUCCESS(Status))
        return Status;
    Status = ObReferenceObjectByHandle(Handle, 0, *IoFileObjectType, KernelMode, (PVOID *)FileObject, NULL);
    ZwClose(Handle);
    return Status;
}

static
VOID
TestCopyIntent(VOID)
{
    EXTENDED_CREATE_DUAL_OPLOCK_KEYS Keys = { ParentKey, TargetKey };
    EXTENDED_CREATE_INFORMATION Information = { 0 };
    POPLOCK_KEY_CONTEXT Context;
    PFILE_OBJECT FileObject;
    NTSTATUS Status;

    Status = OpenDevice(0, NULL, 0, NULL, &FileObject);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (FileObject != NULL)
    {
        ok_eq_bool(SourceSeen, FALSE);
        ok_eq_bool(DestinationSeen, FALSE);
        ok_eq_pointer(IoGetOplockKeyContextEx(FileObject), NULL);
        ObDereferenceObject(FileObject);
    }

    Information.ExtendedCreateFlags = EX_CREATE_FLAG_FILE_SOURCE_OPEN_FOR_COPY;
    Status = OpenDevice(FILE_CONTAINS_EXTENDED_CREATE_INFORMATION, &Information, sizeof(Information), NULL, &FileObject);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (FileObject != NULL)
    {
        ok_eq_ulong(CreatesSeen, 1UL);
        ok_eq_ulong(EaLengthSeen, 0UL);
        ok_eq_hex(OptionsSeen & FILE_CONTAINS_EXTENDED_CREATE_INFORMATION, 0UL);
        ok_eq_bool(SourceSeen, TRUE);
        ok_eq_bool(DestinationSeen, FALSE);
        ok_eq_bool(IoCheckFileObjectOpenedAsCopySource(FileObject), TRUE);
        ObDereferenceObject(FileObject);
    }

    Information.ExtendedCreateFlags = EX_CREATE_FLAG_FILE_DEST_OPEN_FOR_COPY;
    Information.DualOplockKeys = &Keys;
    Status = OpenDevice(FILE_CONTAINS_EXTENDED_CREATE_INFORMATION, &Information, sizeof(Information), NULL, &FileObject);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (FileObject != NULL)
    {
        ok_eq_bool(SourceSeen, FALSE);
        ok_eq_bool(DestinationSeen, TRUE);
        Context = IoGetOplockKeyContextEx(FileObject);
        ok(Context != NULL, "the file object has no oplock keys\n");
        if (Context != NULL)
        {
            ok_eq_uint(Context->Version, OPLOCK_KEY_VERSION_WIN8);
            ok_eq_hex(Context->Flags, OPLOCK_KEY_FLAG_PARENT_KEY | OPLOCK_KEY_FLAG_TARGET_KEY);
            ok(IsEqualGUID(&Context->ParentOplockKey, &ParentKey), "wrong parent key\n");
            ok(IsEqualGUID(&Context->TargetOplockKey, &TargetKey), "wrong target key\n");
        }
        ObDereferenceObject(FileObject);
    }

    Status = OpenDevice(FILE_CONTAINS_EXTENDED_CREATE_INFORMATION, &Information, 1, NULL, &FileObject);
    ok_eq_hex(Status, STATUS_INVALID_PARAMETER);
    ok_eq_ulong(CreatesSeen, 0UL);
    if (FileObject != NULL)
        ObDereferenceObject(FileObject);
}

static
VOID
TestOplockKeyEcp(VOID)
{
    POPLOCK_KEY_ECP_CONTEXT Ecp, Single;
    PFILE_OBJECT First, Second, Plain;
    PECP_LIST List;
    NTSTATUS Status;

    Status = FsRtlAllocateExtraCreateParameterList(0, &List);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (skip(NT_SUCCESS(Status), "no extra create parameter list\n"))
        return;
    Status = FsRtlAllocateExtraCreateParameter(&OplockKeyEcp, sizeof(*Ecp), 0, NULL, 'tseT', (PVOID *)&Ecp);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (skip(NT_SUCCESS(Status), "no extra create parameter\n"))
    {
        FsRtlFreeExtraCreateParameterList(List);
        return;
    }
    RtlZeroMemory(Ecp, sizeof(*Ecp));
    Ecp->OplockKey = TargetKey;
    Status = FsRtlInsertExtraCreateParameter(List, Ecp);
    ok_eq_hex(Status, STATUS_SUCCESS);

    ok_eq_hex(OpenDevice(0, NULL, 0, List, &First), STATUS_SUCCESS);
    ok_eq_hex(OpenDevice(0, NULL, 0, List, &Second), STATUS_SUCCESS);
    ok_eq_hex(OpenDevice(0, NULL, 0, NULL, &Plain), STATUS_SUCCESS);
    if (First != NULL && Second != NULL && Plain != NULL)
    {
        Single = IoGetOplockKeyContext(First);
        ok(Single != NULL && IsEqualGUID(&Single->OplockKey, &TargetKey), "the oplock key was not kept\n");
        ok_eq_bool(FsRtlOplockKeysEqual(First, Second), TRUE);
        ok_eq_bool(FsRtlOplockKeysEqual(First, Plain), FALSE);
    }
    if (First != NULL)
        ObDereferenceObject(First);
    if (Second != NULL)
        ObDereferenceObject(Second);
    if (Plain != NULL)
        ObDereferenceObject(Plain);
    FsRtlFreeExtraCreateParameterList(List);
}

static
VOID
TestStreamIdentifiers(VOID)
{
#ifdef _WIN64
    PVOID First, Second;
    PFILE_OBJECT FileObject;
    ULONG One, Two;
    NTSTATUS Status;

    Status = OpenDevice(0, NULL, 0, NULL, &FileObject);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (skip(FileObject != NULL, "no file object\n"))
        return;
    ok_eq_pointer(IoGetSfioStreamIdentifier(FileObject, &One), NULL);
    ok_eq_hex(IoAllocateSfioStreamIdentifier(FileObject, 32, &One, &First), STATUS_SUCCESS);
    ok_eq_hex(IoAllocateSfioStreamIdentifier(FileObject, 32, &Two, &Second), STATUS_SUCCESS);
    ok(First != NULL && First != Second, "identifiers %p and %p\n", First, Second);
    ok_eq_pointer(IoGetSfioStreamIdentifier(FileObject, &One), First);
    ok_eq_pointer(IoGetSfioStreamIdentifier(FileObject, &Two), Second);
    ok_eq_hex(IoFreeSfioStreamIdentifier(FileObject, &One), STATUS_SUCCESS);
    ok_eq_pointer(IoGetSfioStreamIdentifier(FileObject, &One), NULL);
    ObDereferenceObject(FileObject);
#endif
}

START_TEST(IoCreateInformation)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\KmtestCreateInformation");
    NTSTATUS Status;

    Status = IoCreateDevice(KmtDriverObject, 0, &Name, FILE_DEVICE_UNKNOWN, 0, FALSE, &TestDevice);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (!NT_SUCCESS(Status))
        return;
    TestDevice->Flags &= ~DO_DEVICE_INITIALIZING;
    HookDispatch(TRUE);

    TestCopyIntent();
    TestOplockKeyEcp();
    TestStreamIdentifiers();

    HookDispatch(FALSE);
    IoDeleteDevice(TestDevice);
    TestDevice = NULL;
}
