/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Closing a handle cancels only the requests pending on it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/storage/mountmgr/mountmgr.c"
#include <hostrt.h>

static BOOLEAN LockHeld;
static DEVICE_EXTENSION Extension;
static DEVICE_OBJECT Device;
static IRP Requests[3], Close;
static IO_STACK_LOCATION Stacks[3], CloseStack;
static FILE_OBJECT Closed, Other;
static ULONG Completions[3], CloseCompletions;

VOID NTAPI IoAcquireCancelSpinLock(PKIRQL Irql)
{
    HOST_CHECK(!LockHeld);
    LockHeld = TRUE;
    *Irql = PASSIVE_LEVEL;
}

VOID NTAPI IoReleaseCancelSpinLock(KIRQL Irql)
{
    HOST_CHECK(LockHeld);
    LockHeld = FALSE;
}

VOID FASTCALL IofCompleteRequest(PIRP Irp, CCHAR Boost)
{
    ULONG i;

    HOST_CHECK(!LockHeld);
    if (Irp == &Close)
    {
        CloseCompletions++;
        return;
    }

    i = (ULONG)(Irp - Requests);
    HOST_CHECK(Irp->CancelRoutine == NULL);
    HOST_CHECK(Irp->IoStatus.Status == STATUS_CANCELLED);
    Completions[i]++;

    /* A completed request is gone, its links with it */
    Irp->Tail.Overlay.ListEntry.Flink = NULL;
    Irp->Tail.Overlay.ListEntry.Blink = NULL;
}

static VOID NTAPI Cancel(PDEVICE_OBJECT DeviceObject, PIRP Irp)
{
}

int main(void)
{
    ULONG i;

    Device.DeviceExtension = &Extension;
    InitializeListHead(&Extension.IrpListHead);
    for (i = 0; i < 3; i++)
    {
        Stacks[i].FileObject = i < 2 ? &Closed : &Other;
        Requests[i].Tail.Overlay.CurrentStackLocation = &Stacks[i];
        Requests[i].CancelRoutine = Cancel;
        InsertTailList(&Extension.IrpListHead, &Requests[i].Tail.Overlay.ListEntry);
    }
    CloseStack.FileObject = &Closed;
    Close.Tail.Overlay.CurrentStackLocation = &CloseStack;

    HOST_CHECK(MountMgrCleanup(&Device, &Close) == STATUS_SUCCESS);

    HOST_CHECK(!LockHeld);
    HOST_CHECK(Completions[0] == 1 && Completions[1] == 1 && Completions[2] == 0);
    HOST_CHECK(CloseCompletions == 1 && Close.IoStatus.Status == STATUS_SUCCESS);
    HOST_CHECK(Requests[2].CancelRoutine == Cancel);
    HOST_CHECK(Extension.IrpListHead.Flink == &Requests[2].Tail.Overlay.ListEntry);
    HOST_CHECK(Extension.IrpListHead.Blink == &Requests[2].Tail.Overlay.ListEntry);
    return HOST_CHECK_DONE();
}
