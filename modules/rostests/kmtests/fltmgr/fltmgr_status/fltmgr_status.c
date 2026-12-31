/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Filter that turns the inline success of a file system into an error or a warning
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>
#include <fltkernel.h>

#include "fltmgr_status.h"

static KMT_MESSAGE_HANDLER TestMessageHandler;

static WCHAR ServicePath[260];
static PDRIVER_OBJECT TestDriverObject;
static PFLT_FILTER Filter;

static
NTSTATUS
ChangedStatus(
    _In_ PCUNICODE_STRING Name)
{
    static const UNICODE_STRING ErrorSuffix = RTL_CONSTANT_STRING(FLTSTATUS_ERROR_SUFFIX);
    static const UNICODE_STRING WarningSuffix = RTL_CONSTANT_STRING(FLTSTATUS_WARNING_SUFFIX);
    UNICODE_STRING End;

    if (Name->Length >= ErrorSuffix.Length)
    {
        End.Length = End.MaximumLength = ErrorSuffix.Length;
        End.Buffer = Name->Buffer + (Name->Length - End.Length) / sizeof(WCHAR);
        if (RtlEqualUnicodeString(&End, &ErrorSuffix, TRUE))
            return STATUS_ACCESS_DENIED;
    }
    if (Name->Length >= WarningSuffix.Length)
    {
        End.Length = End.MaximumLength = WarningSuffix.Length;
        End.Buffer = Name->Buffer + (Name->Length - End.Length) / sizeof(WCHAR);
        if (RtlEqualUnicodeString(&End, &WarningSuffix, TRUE))
            return STATUS_BUFFER_OVERFLOW;
    }
    return STATUS_SUCCESS;
}

static
FLT_PREOP_CALLBACK_STATUS
FLTAPI
PreOperation(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _Outptr_result_maybenull_ PVOID *CompletionContext)
{
    PFLT_FILE_NAME_INFORMATION Name;
    NTSTATUS Status;

    if (Data->RequestorMode == KernelMode || KeGetCurrentIrql() > PASSIVE_LEVEL || FltObjects->FileObject == NULL)
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    /* The test needs its lock, only the unlock changes */
    if (Data->Iopb->MajorFunction == IRP_MJ_LOCK_CONTROL && Data->Iopb->MinorFunction != IRP_MN_UNLOCK_SINGLE)
        return FLT_PREOP_SUCCESS_NO_CALLBACK;

    /* The name in the file object is valid only during the create */
    Status = FltGetFileNameInformation(Data, FLT_FILE_NAME_OPENED | FLT_FILE_NAME_QUERY_DEFAULT, &Name);
    if (!NT_SUCCESS(Status))
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    Status = ChangedStatus(&Name->Name);
    FltReleaseFileNameInformation(Name);
    if (Status == STATUS_SUCCESS)
        return FLT_PREOP_SUCCESS_NO_CALLBACK;
    if (FLT_IS_FASTIO_OPERATION(Data))
        return FLT_PREOP_DISALLOW_FASTIO;

    *CompletionContext = UlongToPtr(Status);
    return FLT_PREOP_SUCCESS_WITH_CALLBACK;
}

static
FLT_POSTOP_CALLBACK_STATUS
FLTAPI
PostOperation(
    _Inout_ PFLT_CALLBACK_DATA Data,
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_opt_ PVOID CompletionContext,
    _In_ FLT_POST_OPERATION_FLAGS Flags)
{
    UNREFERENCED_PARAMETER(FltObjects);

    if (!FlagOn(Flags, FLTFL_POST_OPERATION_DRAINING) && Data->IoStatus.Status == STATUS_SUCCESS)
    {
        Data->IoStatus.Status = (NTSTATUS)PtrToUlong(CompletionContext);
        if (NT_ERROR(Data->IoStatus.Status))
            Data->IoStatus.Information = 0;
    }
    return FLT_POSTOP_FINISHED_PROCESSING;
}

static
NTSTATUS
FLTAPI
InstanceSetup(
    _In_ PCFLT_RELATED_OBJECTS FltObjects,
    _In_ FLT_INSTANCE_SETUP_FLAGS Flags,
    _In_ DEVICE_TYPE VolumeDeviceType,
    _In_ FLT_FILESYSTEM_TYPE VolumeFilesystemType)
{
    UNREFERENCED_PARAMETER(FltObjects);
    UNREFERENCED_PARAMETER(Flags);
    UNREFERENCED_PARAMETER(VolumeFilesystemType);

    return VolumeDeviceType == FILE_DEVICE_DISK_FILE_SYSTEM ? STATUS_SUCCESS : STATUS_FLT_DO_NOT_ATTACH;
}

static CONST FLT_OPERATION_REGISTRATION Operations[] =
{
    { IRP_MJ_QUERY_INFORMATION, 0, PreOperation, PostOperation },
    { IRP_MJ_SET_INFORMATION, 0, PreOperation, PostOperation },
    { IRP_MJ_QUERY_VOLUME_INFORMATION, 0, PreOperation, PostOperation },
    { IRP_MJ_SET_EA, 0, PreOperation, PostOperation },
    { IRP_MJ_LOCK_CONTROL, 0, PreOperation, PostOperation },
    { IRP_MJ_OPERATION_END }
};

static CONST FLT_REGISTRATION Registration =
{
    sizeof(FLT_REGISTRATION),
    FLT_REGISTRATION_VERSION,
    0,
    NULL,
    Operations,
    NULL,
    InstanceSetup
};

static
NTSTATUS
WriteInstanceRegistry(VOID)
{
    static WCHAR InstanceName[] = L"FltMgrStatus Instance";
    static WCHAR Altitude[] = L"370128";
    WCHAR Path[320];
    ULONG Flags = 0;
    NTSTATUS Status;

    RtlStringCbPrintfW(Path, sizeof(Path), L"%ls\\Instances", ServicePath);
    Status = RtlCreateRegistryKey(RTL_REGISTRY_ABSOLUTE, Path);
    if (NT_SUCCESS(Status))
        Status = RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, Path, L"DefaultInstance", REG_SZ, InstanceName, sizeof(InstanceName));
    if (!NT_SUCCESS(Status))
        return Status;

    RtlStringCbPrintfW(Path, sizeof(Path), L"%ls\\Instances\\%ls", ServicePath, InstanceName);
    Status = RtlCreateRegistryKey(RTL_REGISTRY_ABSOLUTE, Path);
    if (NT_SUCCESS(Status))
        Status = RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, Path, L"Altitude", REG_SZ, Altitude, sizeof(Altitude));
    if (NT_SUCCESS(Status))
        Status = RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, Path, L"Flags", REG_DWORD, &Flags, sizeof(Flags));
    return Status;
}

static
NTSTATUS
TestMessageHandler(
    IN PDEVICE_OBJECT DeviceObject,
    IN ULONG ControlCode,
    IN PVOID Buffer OPTIONAL,
    IN SIZE_T InLength,
    IN OUT PSIZE_T OutLength)
{
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(DeviceObject);
    UNREFERENCED_PARAMETER(Buffer);
    UNREFERENCED_PARAMETER(InLength);
    UNREFERENCED_PARAMETER(OutLength);

    if (ControlCode != IOCTL_FLTSTATUS_START || Filter != NULL)
        return STATUS_NOT_SUPPORTED;

    Status = WriteInstanceRegistry();
    if (NT_SUCCESS(Status))
        Status = FltRegisterFilter(TestDriverObject, &Registration, &Filter);
    if (!NT_SUCCESS(Status))
    {
        Filter = NULL;
        return Status;
    }
    return FltStartFiltering(Filter);
}

NTSTATUS
TestEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PCUNICODE_STRING RegistryPath,
    OUT PCWSTR *DeviceName,
    IN OUT INT *Flags)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(Flags);

    TestDriverObject = DriverObject;
    if (RegistryPath->Length >= sizeof(ServicePath))
        return STATUS_NAME_TOO_LONG;
    RtlCopyMemory(ServicePath, RegistryPath->Buffer, RegistryPath->Length);
    ServicePath[RegistryPath->Length / sizeof(WCHAR)] = UNICODE_NULL;

    *DeviceName = L"FltMgrStatus";
    return KmtRegisterMessageHandler(0, NULL, TestMessageHandler);
}

VOID
TestUnload(
    IN PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);

    if (Filter != NULL)
    {
        FltUnregisterFilter(Filter);
        Filter = NULL;
    }
}
