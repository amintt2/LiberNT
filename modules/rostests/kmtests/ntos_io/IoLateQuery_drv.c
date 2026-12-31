/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Driver that answers a query about a file only after its dispatch routine has returned
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

static KMT_IRP_HANDLER QueryInformation;

static
VOID
NTAPI
AnswerQuery(
    _In_ PVOID IoObject,
    _In_opt_ PVOID Context,
    _In_ PIO_WORKITEM WorkItem)
{
    static const WCHAR Name[] = L"\\late";
    PIRP Irp = Context;
    PFILE_NAME_INFORMATION Information = Irp->AssociatedIrp.SystemBuffer;

    UNREFERENCED_PARAMETER(IoObject);

    IoFreeWorkItem(WorkItem);
    Irp->IoStatus.Status = STATUS_OBJECT_NAME_NOT_FOUND;
    Irp->IoStatus.Information = 0;
    if (IoGetCurrentIrpStackLocation(Irp)->Parameters.QueryFile.FileInformationClass == FileNameInformation)
    {
        Information->FileNameLength = sizeof(Name) - sizeof(WCHAR);
        RtlCopyMemory(Information->FileName, Name, Information->FileNameLength);
        Irp->IoStatus.Status = STATUS_SUCCESS;
        Irp->IoStatus.Information = FIELD_OFFSET(FILE_NAME_INFORMATION, FileName) + Information->FileNameLength;
    }
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static
NTSTATUS
QueryInformation(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN PIO_STACK_LOCATION IoStackLocation)
{
    PIO_WORKITEM WorkItem = IoAllocateWorkItem(DeviceObject);

    UNREFERENCED_PARAMETER(IoStackLocation);

    if (!WorkItem)
    {
        Irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    IoMarkIrpPending(Irp);
    IoQueueWorkItemEx(WorkItem, AnswerQuery, DelayedWorkQueue, Irp);
    return STATUS_PENDING;
}

NTSTATUS
TestEntry(
    IN PDRIVER_OBJECT DriverObject,
    IN PCUNICODE_STRING RegistryPath,
    OUT PCWSTR *DeviceName,
    IN OUT INT *Flags)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
    UNREFERENCED_PARAMETER(RegistryPath);
    UNREFERENCED_PARAMETER(Flags);

    *DeviceName = L"IoLateQuery";
    return KmtRegisterIrpHandler(IRP_MJ_QUERY_INFORMATION, NULL, QueryInformation);
}

VOID
TestUnload(
    IN PDRIVER_OBJECT DriverObject)
{
    PAGED_CODE();

    UNREFERENCED_PARAMETER(DriverObject);
}
