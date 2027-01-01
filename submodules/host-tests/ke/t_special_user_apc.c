/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a special user APC is refused when the registers cannot be saved, and never delivered without them
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "ntos/ke/apcobj.c"
#include "ntos/ps/psstate.c"
#include <hostrt.h>

POBJECT_TYPE PsThreadType, ExUserApcReserveObjectType;
static ETHREAD Target;
static EPROCESS Process;
static ULONG StateLength, Blocks, Delivered, DeliveredFlags;
static SIZE_T LastLength;
static BOOLEAN FailAllocation, Refuse;

PVOID NTAPI ExAllocatePoolWithTag(POOL_TYPE Type, SIZE_T Length, ULONG Tag)
{
    LastLength = Length;
    if (FailAllocation)
        return NULL;
    Blocks++;
    return malloc(Length);
}

VOID NTAPI ExFreePoolWithTag(PVOID Block, ULONG Tag) { Blocks--; free(Block); }

NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE Handle, ACCESS_MASK Access, POBJECT_TYPE Type, KPROCESSOR_MODE Mode,
                                         PVOID *Object, POBJECT_HANDLE_INFORMATION Information)
{
    HOST_CHECK(Mode == UserMode && Access == THREAD_SET_CONTEXT);
    ObReferenceObject(&Target);
    *Object = &Target;
    return STATUS_SUCCESS;
}

PEPROCESS NTAPI PsGetThreadProcess(PETHREAD Thread) { return &Process; }
PVOID NTAPI PsGetProcessWow64Process(PEPROCESS Owner) { return NULL; }
VOID FASTCALL KiExitDispatcher(KIRQL OldIrql) { KeLowerIrql(OldIrql); }
VOID FASTCALL HalRequestSoftwareInterrupt(KIRQL Irql) { HOST_CHECK(Irql == APC_LEVEL); }
VOID NTAPI KiIpiSend(KAFFINITY TargetSet, ULONG Request) { HOST_CHECK(Request == IPI_APC); }
ULONG NTAPI KiGetUserXStateStorageLength(VOID) { return StateLength; }

/* What an architecture with extended registers does: use the room behind the APC, then give the block back */
VOID NTAPI KiInitializeUserApc(PKEXCEPTION_FRAME ExceptionFrame, PKTRAP_FRAME TrapFrame, PKNORMAL_ROUTINE NormalRoutine,
                               PVOID NormalContext, PVOID SystemArgument1, PVOID SystemArgument2, ULONG Flags, PKAPC StateApc)
{
    HOST_CHECK((StateApc != NULL) == (StateLength != 0 && (Flags & KI_USER_APC_FULL_STATE)));
    if (StateApc)
    {
        HOST_CHECK(LastLength >= KI_USER_APC_STATE_OFFSET + StateLength);
        memset((PUCHAR)StateApc + KI_USER_APC_STATE_OFFSET, 0x55, StateLength);
        StateApc->RundownRoutine(StateApc);
    }
    Delivered++;
    DeliveredFlags = Flags;
}

static VOID NTAPI Routine(PVOID Context, PVOID Argument1, PVOID Argument2) { }

static NTSTATUS Queue(ULONG Flags)
{
    memset(&Target, 0, sizeof(Target));
    InitializeListHead(&Target.Tcb.ApcState.ApcListHead[KernelMode]);
    InitializeListHead(&Target.Tcb.ApcState.ApcListHead[UserMode]);
    Target.Tcb.ApcStatePointer[OriginalApcEnvironment] = &Target.Tcb.ApcState;
    Target.Tcb.State = Running;
    Target.Tcb.PreviousMode = UserMode;
    Target.Tcb.ApcQueueable = !Refuse;
    Delivered = DeliveredFlags = 0;
    return NtQueueApcThreadEx2(NULL, NULL, Flags, Routine, NULL, NULL, NULL);
}

static VOID Deliver(VOID)
{
    KIRQL OldIrql = KfRaiseIrql(APC_LEVEL);

    KiDeliverApcList(UserMode, NULL, NULL);
    KeLowerIrql(OldIrql);
}

#define CHECK(Condition) HOST_CHECK_MSG(Condition, "state length %u", StateLength)

int main(void)
{
    static const ULONG Lengths[] = { 0, 1024, 12000 };
    LONG References = HostObjectReferences;
    ULONG i;

    KeGetCurrentPrcb()->CurrentThread = &Target.Tcb;
    for (i = 0; i < RTL_NUMBER_OF(Lengths); i++)
    {
        StateLength = Lengths[i];

        CHECK(Queue(QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) == STATUS_SUCCESS);
        CHECK(LastLength >= sizeof(KAPC) + StateLength);

        /* Memory running out after the call no longer matters */
        FailAllocation = TRUE;
        Deliver();
        CHECK(Delivered == 1);
        CHECK(DeliveredFlags == (KI_USER_APC_FULL_STATE | KI_USER_APC_NOT_ALERTABLE));
        CHECK(Blocks == 0);

        CHECK(Queue(QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(IsListEmpty(&Target.Tcb.ApcState.ApcListHead[UserMode]));
        CHECK(Target.Tcb.ApcState.UserApcPending == 0);
        FailAllocation = FALSE;

        Refuse = TRUE;
        CHECK(Queue(QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) == STATUS_UNSUCCESSFUL);
        CHECK(Blocks == 0);
        Refuse = FALSE;

        /* An ordinary one waits for the thread to be alertable */
        CHECK(Queue(0) == STATUS_SUCCESS);
        CHECK(LastLength == sizeof(KAPC));
        Deliver();
        CHECK(Delivered == 0 && Blocks == 1);
        Target.Tcb.ApcState.UserApcPending = KAPC_STATE_NORMAL_USER_APC_PENDING_MASK;
        Deliver();
        CHECK(Delivered == 1 && DeliveredFlags == 0);
        CHECK(Blocks == 0);
    }

    HOST_CHECK(HostObjectReferences == References);
    return HOST_CHECK_DONE();
}
