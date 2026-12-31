/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a special user APC is refused when the registers cannot be saved, and never delivered without them
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRUE 1
#define FALSE 0
#define NTAPI
#define FORCEINLINE static inline
#define _In_
#define _In_opt_
#define _Inout_
#define PAGED_CODE()
#define UNREFERENCED_PARAMETER(x) ((void)(x))
#define NT_SUCCESS(s) ((s) >= 0)
#define ALIGN_UP_BY(v, a) (((v) + (a) - 1) & ~((size_t)(a) - 1))
#define ASSERT(x) do { if (!(x)) { printf("  ASSERT %s\n", #x); fflush(stdout); abort(); } } while (0)
#define CONTAINING_RECORD(a, t, f) ((t *)((char *)(a) - offsetof(t, f)))
typedef void VOID, *PVOID, *HANDLE;
typedef unsigned char BOOLEAN, UCHAR;
typedef signed char CCHAR;
typedef short SHORT;
typedef int NTSTATUS, KLOCK_QUEUE_HANDLE;
typedef unsigned int ULONG;
typedef size_t SIZE_T;
typedef enum { KernelMode, UserMode } KPROCESSOR_MODE;
enum { OriginalApcEnvironment };
enum { PASSIVE_LEVEL, APC_LEVEL };
enum { NonPagedPool, TAG_PS_APC, IO_NO_INCREMENT, EVENT_ALL_ACCESS, THREAD_SET_CONTEXT };
#define STATUS_SUCCESS 0
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_THREAD_IS_TERMINATING ((NTSTATUS)0xC000004B)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC 1
#define KAPC_STATE_NORMAL_USER_APC_PENDING_MASK 0x02
#define KAPC_STATE_SPECIAL_USER_APC_PENDING_MASK 0x01
#define KI_APC_SPECIAL_USER 0x01
#define KI_USER_APC_FULL_STATE 0x01
#define KI_USER_APC_NOT_ALERTABLE 0x02
#define KI_USER_APC_STATE_OFFSET ALIGN_UP_BY(sizeof(KAPC), 16)

typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
typedef struct _KTRAP_FRAME *PKTRAP_FRAME;
typedef struct _KEXCEPTION_FRAME *PKEXCEPTION_FRAME;
typedef struct _KAPC KAPC, *PKAPC;
typedef VOID (*PKNORMAL_ROUTINE)(PVOID, PVOID, PVOID);
typedef VOID (*PKRUNDOWN_ROUTINE)(PKAPC);
typedef VOID (*PKKERNEL_ROUTINE)(PKAPC, PKNORMAL_ROUTINE *, PVOID *, PVOID *, PVOID *);
typedef struct
{
    LIST_ENTRY ApcListHead[2];
    BOOLEAN KernelApcInProgress, KernelApcPending, UserApcPending;
} KAPC_STATE, *PKAPC_STATE;
typedef struct
{
    struct { BOOLEAN Minimal; } Header;
    KAPC_STATE ApcState;
    SHORT SpecialApcDisable, KernelApcDisable;
} KTHREAD, *PKTHREAD;
typedef struct { KTHREAD Tcb; BOOLEAN SystemThread, Terminated; } ETHREAD, *PETHREAD;
struct _KAPC
{
    UCHAR SpareByte0;
    LIST_ENTRY ApcListEntry;
    PKKERNEL_ROUTINE KernelRoutine;
    PKRUNDOWN_ROUTINE RundownRoutine;
    PKNORMAL_ROUTINE NormalRoutine;
    PVOID NormalContext, SystemArgument1, SystemArgument2;
    CCHAR ApcMode;
    BOOLEAN Inserted;
};

static ETHREAD Target;
static int ExUserApcReserveObjectType, PsThreadType;
static ULONG StateLength, Blocks, Delivered, DeliveredFlags;
static SIZE_T LastLength;
static BOOLEAN FailAllocation, Refuse;

#define KiArchUserApcStateLength() StateLength
static PVOID ExAllocatePoolWithTag(int Type, SIZE_T Length, int Tag)
{
    (void)Type; (void)Tag;
    LastLength = Length;
    if (FailAllocation)
        return NULL;
    Blocks++;
    return malloc(Length);
}
static VOID ExFreePoolWithTag(PVOID Block, int Tag) { (void)Tag; Blocks--; free(Block); }
static KPROCESSOR_MODE ExGetPreviousMode(VOID) { return UserMode; }
static NTSTATUS ObReferenceObjectByHandle(HANDLE Handle, ULONG Access, int Type, KPROCESSOR_MODE Mode, PVOID *Object, PVOID Information)
{
    (void)Handle; (void)Access; (void)Type; (void)Mode; (void)Information;
    *Object = &Target;
    return STATUS_SUCCESS;
}
static VOID ObDereferenceObject(PVOID Object) { (void)Object; }
static PVOID PsGetThreadProcess(PETHREAD Thread) { return Thread; }
static PVOID PsGetProcessWow64Process(PVOID Process) { (void)Process; return NULL; }
static PKTHREAD KeGetCurrentThread(VOID) { return &Target.Tcb; }
static int KeGetCurrentIrql(VOID) { return APC_LEVEL; }
static VOID KeLowerIrql(int Irql) { (void)Irql; }
static VOID KfRaiseIrql(int Irql) { (void)Irql; }
static VOID KeMemoryBarrier(VOID) { }
static VOID KiAcquireApcLockRaiseToSynch(PKTHREAD Thread, KLOCK_QUEUE_HANDLE *Handle) { (void)Thread; (void)Handle; }
static VOID KiReleaseApcLock(KLOCK_QUEUE_HANDLE *Handle) { (void)Handle; }
static VOID KiCheckForKernelApcDelivery(VOID) { }
static BOOLEAN IsListEmpty(PLIST_ENTRY Head) { return Head->Flink == Head; }
static VOID RemoveEntryList(PLIST_ENTRY Entry) { Entry->Flink->Blink = Entry->Blink; Entry->Blink->Flink = Entry->Flink; }
static VOID KeInitializeApc(PKAPC Apc, PKTHREAD Thread, int Environment, PKKERNEL_ROUTINE Kernel, PKRUNDOWN_ROUTINE Rundown,
                            PKNORMAL_ROUTINE Normal, CCHAR Mode, PVOID Context)
{
    (void)Thread; (void)Environment;
    memset(Apc, 0, sizeof(*Apc));
    Apc->KernelRoutine = Kernel;
    Apc->RundownRoutine = Rundown;
    Apc->NormalRoutine = Normal;
    Apc->ApcMode = Mode;
    Apc->NormalContext = Context;
}
static BOOLEAN KeInsertQueueApc(PKAPC Apc, PVOID A, PVOID B, int Boost)
{
    PLIST_ENTRY Head = &Target.Tcb.ApcState.ApcListHead[UserMode];

    (void)A; (void)B; (void)Boost;
    if (Refuse)
        return FALSE;
    Apc->ApcListEntry.Flink = Head;
    Apc->ApcListEntry.Blink = Head->Blink;
    Head->Blink->Flink = &Apc->ApcListEntry;
    Head->Blink = &Apc->ApcListEntry;
    Target.Tcb.ApcState.UserApcPending |= Apc->SpareByte0 ? KAPC_STATE_SPECIAL_USER_APC_PENDING_MASK
                                                         : KAPC_STATE_NORMAL_USER_APC_PENDING_MASK;
    return TRUE;
}
/* What an architecture with extended registers does: use the room behind the APC, then give the block back */
static VOID KiInitializeUserApc(PKEXCEPTION_FRAME E, PKTRAP_FRAME T, PKNORMAL_ROUTINE N, PVOID C, PVOID A, PVOID B, ULONG Flags, PKAPC StateApc)
{
    (void)E; (void)T; (void)N; (void)C; (void)A; (void)B;
    ASSERT((StateApc != NULL) == (StateLength != 0 && (Flags & KI_USER_APC_FULL_STATE)));
    if (StateApc)
    {
        ASSERT(LastLength >= KI_USER_APC_STATE_OFFSET + StateLength);
        memset((char *)StateApc + KI_USER_APC_STATE_OFFSET, 0x55, StateLength);
        StateApc->RundownRoutine(StateApc);
    }
    Delivered++;
    DeliveredFlags = Flags;
}

#include "special_user_apc_ke.h"
#include "special_user_apc_ps.h"

static VOID Routine(PVOID C, PVOID A, PVOID B) { (void)C; (void)A; (void)B; }
static int Failures;
#define CHECK(x) do { if (!(x)) { printf("line %d, state length %u: %s\n", __LINE__, StateLength, #x); Failures++; } } while (0)

static NTSTATUS Queue(ULONG Flags)
{
    PLIST_ENTRY Head = Target.Tcb.ApcState.ApcListHead;

    memset(&Target, 0, sizeof(Target));
    Head[KernelMode].Flink = Head[KernelMode].Blink = &Head[KernelMode];
    Head[UserMode].Flink = Head[UserMode].Blink = &Head[UserMode];
    Delivered = DeliveredFlags = 0;
    return NtQueueApcThreadEx2(NULL, NULL, Flags, Routine, NULL, NULL, NULL);
}

int main(void)
{
    static const ULONG Lengths[] = { 0, 1024, 12000 };
    unsigned i;

    for (i = 0; i < sizeof(Lengths) / sizeof(*Lengths); i++)
    {
        StateLength = Lengths[i];

        CHECK(Queue(QUEUE_USER_APC_FLAGS_SPECIAL_USER_APC) == STATUS_SUCCESS);
        CHECK(LastLength >= sizeof(KAPC) + StateLength);

        /* Memory running out after the call no longer matters */
        FailAllocation = TRUE;
        KiDeliverApcList(UserMode, NULL, NULL);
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

        CHECK(Queue(0) == STATUS_SUCCESS);
        CHECK(LastLength == sizeof(KAPC));
        KiDeliverApcList(UserMode, NULL, NULL);
        CHECK(Delivered == 1 && DeliveredFlags == 0);
        CHECK(Blocks == 0);
    }

    printf("%d failures\n", Failures);
    return Failures != 0;
}
