/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Finish a request with a stack event before its caller returns, also where kernel APCs are held back
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "ntos/io/iomgr/iocomplete.c"
#include "ntos/io/iomgr/iofileinfo.c"
#include <hostrt.h>

#define PATTERN 0x12345678

typedef enum { Inline, Pended } ANSWER;

static ANSWER Answer;
static NTSTATUS Result;
static DRIVER_OBJECT Driver;
static DEVICE_OBJECT Device = { .DriverObject = &Driver, .StackSize = 1 };
static FILE_OBJECT File;
static PIRP PendingIrp;
static PKAPC HeldApc;
static ULONG Requests, Waits;

PDEVICE_OBJECT NTAPI IoGetRelatedDeviceObject(PFILE_OBJECT FileObject) { return &Device; }

VOID NTAPI KeInitializeApc(PKAPC Apc, PKTHREAD Thread, KAPC_ENVIRONMENT Environment, PKKERNEL_ROUTINE KernelRoutine,
                           PKRUNDOWN_ROUTINE RundownRoutine, PKNORMAL_ROUTINE NormalRoutine, KPROCESSOR_MODE Mode, PVOID Context)
{
    Apc->KernelRoutine = KernelRoutine;
}

static VOID Deliver(PKAPC Apc)
{
    PKNORMAL_ROUTINE Normal = NULL;
    PVOID Context = NULL, Argument1 = Apc->SystemArgument1, Argument2 = NULL;
    KIRQL OldIrql;

    KeRaiseIrql(APC_LEVEL, &OldIrql);
    Apc->KernelRoutine(Apc, &Normal, &Context, &Argument1, &Argument2);
    KeLowerIrql(OldIrql);
}

/* A guarded region: the APC waits until the thread leaves it, which is after the caller of the request returned */
BOOLEAN NTAPI KeInsertQueueApc(PKAPC Apc, PVOID Argument1, PVOID Argument2, KPRIORITY Increment)
{
    HOST_CHECK(!HeldApc);
    Apc->SystemArgument1 = Argument1;
    HeldApc = Apc;
    return TRUE;
}

NTSTATUS NTAPI KeWaitForSingleObject(PVOID Object, KWAIT_REASON Reason, KPROCESSOR_MODE Mode, BOOLEAN Alertable, PLARGE_INTEGER Timeout)
{
    PIRP Irp = PendingIrp;

    HOST_CHECK(Irp && Object == Irp->UserEvent && !KeReadStateEvent(Object));
    Waits++;
    PendingIrp = NULL;
    IofCompleteRequest(Irp, IO_NO_INCREMENT);
    HOST_CHECK(HeldApc != NULL);
    Deliver(HeldApc);
    HeldApc = NULL;
    HOST_CHECK(KeReadStateEvent(Object));
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI Dispatch(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
    Requests++;
    Irp->IoStatus.Status = Result;
    Irp->IoStatus.Information = NT_ERROR(Result) ? 0 : sizeof(ULONG);
    if (IoGetCurrentIrpStackLocation(Irp)->MajorFunction != IRP_MJ_SET_INFORMATION && !NT_ERROR(Result))
        *(PULONG)Irp->AssociatedIrp.SystemBuffer = PATTERN;
    if (Answer == Pended)
    {
        IoMarkIrpPending(Irp);
        PendingIrp = Irp;
        return STATUS_PENDING;
    }
    IofCompleteRequest(Irp, IO_NO_INCREMENT);
    return Result;
}

static VOID Check(ANSWER Next, NTSTATUS Expected)
{
    LONG References = HostObjectReferences, Allocations = HostPoolAllocations - HostPoolFrees;
    ULONG Request, Value, Returned;
    NTSTATUS Status;

    Answer = Next;
    Result = Expected;
    for (Request = 0; Request < 3; Request++)
    {
        Value = 0;
        Returned = MAXULONG;
        Requests = Waits = 0;
        if (Request == 0)
            Status = IopQueryDeviceInformation(&File, FileInternalInformation, sizeof(Value), &Value, &Returned, TRUE);
        else if (Request == 1)
            Status = IopQueryDeviceInformation(&File, FileFsDeviceInformation, sizeof(Value), &Value, &Returned, FALSE);
        else
            Status = IoSetInformation(&File, FileBasicInformation, sizeof(Value), &Value);
        HOST_CHECK_MSG(Status == Expected && Requests == 1, "request %u returned 0x%08x", Request, Status);
        HOST_CHECK_MSG(!HeldApc, "request %u: a completion that writes to the stack of the caller comes after its return", Request);
        HeldApc = NULL;
        HOST_CHECK(Waits == (Next == Pended));
        HOST_CHECK_MSG(Request == 2 || Returned == (NT_ERROR(Expected) ? 0 : sizeof(Value)), "request %u: length %u", Request, Returned);
        HOST_CHECK(Value == (Request == 2 || NT_ERROR(Expected) ? 0 : PATTERN));
        HOST_CHECK_MSG(HostObjectReferences == References, "request %u keeps the file", Request);
        HOST_CHECK_MSG((LONG)(HostPoolAllocations - HostPoolFrees) == Allocations, "request %u is not freed", Request);
    }
}

int main(void)
{
    ULONG Index;

    for (Index = 0; Index < ARRAYSIZE(Driver.MajorFunction); Index++)
        Driver.MajorFunction[Index] = Dispatch;
    Check(Inline, STATUS_SUCCESS);
    Check(Inline, STATUS_BUFFER_OVERFLOW);
    Check(Inline, STATUS_INVALID_PARAMETER);
    Check(Pended, STATUS_SUCCESS);
    Check(Pended, STATUS_INVALID_PARAMETER);
    return HOST_CHECK_DONE();
}
