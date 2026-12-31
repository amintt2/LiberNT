/*
 * PROJECT:     LiberNT Win32 Base API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     I/O rings, emulated in user mode over asynchronous file operations
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <string.h>

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <winternl.h>
#include <ioringapi.h>

#include "wine/kernelbase.h"

#if DBG
NTSYSAPI VOID NTAPI RtlAssert(PVOID FailedAssertion, PVOID FileName, ULONG LineNumber, PCHAR Message);
#define ASSERT(x) if (!(x)) { RtlAssert((PVOID)#x, (PVOID)__FILE__, __LINE__, (PCHAR)""); }
#else
#define ASSERT(x) ((VOID)0)
#endif

#ifndef FLUSH_FLAGS_FILE_DATA_ONLY
#define FLUSH_FLAGS_FILE_DATA_ONLY      0x00000001
#define FLUSH_FLAGS_NO_SYNC             0x00000002
#define FLUSH_FLAGS_FILE_DATA_SYNC_ONLY 0x00000004
#endif

#define IORING_MAX_SUBMISSION_QUEUE 0x10000
#define IORING_MAX_COMPLETION_QUEUE 0x20000
#define IORING_SEGMENT_SIZE         0x1000

typedef struct _IORING_FILE_SET
{
    LONG References;
    UINT32 Count;
    HANDLE Handles[ANYSIZE_ARRAY];
} IORING_FILE_SET, *PIORING_FILE_SET;

typedef struct _IORING_BUFFER_SET
{
    UINT32 Count;
    IORING_BUFFER_INFO Buffers[ANYSIZE_ARRAY];
} IORING_BUFFER_SET, *PIORING_BUFFER_SET;

typedef struct _IORING_ENTRY
{
    IORING_OP_CODE Code;
    IORING_SQE_FLAGS Flags;
    UINT_PTR UserData;
    IORING_HANDLE_REF File;
    IORING_BUFFER_REF Buffer;
    const VOID *Array;
    UINT32 Count;
    UINT32 Length;
    UINT64 Offset;
    UINT_PTR Target;
    ULONG Mode;
} IORING_ENTRY, *PIORING_ENTRY;

typedef struct _IORING_OPERATION
{
    LIST_ENTRY ListEntry;
    struct _IORING *Ring;
    IORING_ENTRY Entry;
    IO_STATUS_BLOCK IoStatus;
    HANDLE File;
    HANDLE Event;
    PIORING_FILE_SET Files;
} IORING_OPERATION, *PIORING_OPERATION;

typedef struct _IORING
{
    LIST_ENTRY ListEntry;
    LONG References;
    SRWLOCK Lock;
    CONDITION_VARIABLE Completed;
    IORING_VERSION Version;
    IORING_CREATE_FLAGS Flags;
    UINT32 SubmissionSize;
    UINT32 SubmissionCount;
    UINT32 CompletionSize;
    UINT32 CompletionHead;
    UINT32 CompletionCount;
    UINT32 Outstanding;
    UINT32 ActiveCount;
    BOOLEAN Submitting;
    BOOLEAN Starting;
    HANDLE Event;
    LIST_ENTRY PendingList;
    LIST_ENTRY ActiveList;
    PIORING_FILE_SET Files;
    PIORING_BUFFER_SET Buffers;
    PIORING_ENTRY Submissions;
    IORING_CQE Completions[ANYSIZE_ARRAY];
} IORING, *PIORING;

static SRWLOCK RingListLock = SRWLOCK_INIT;
static LIST_ENTRY RingList = { &RingList, &RingList };

static void StartOperations(PIORING Ring);

static void *AllocateMemory(SIZE_T Size)
{
    return RtlAllocateHeap(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
}

static void FreeMemory(void *Memory)
{
    RtlFreeHeap(GetProcessHeap(), 0, Memory);
}

static HRESULT ResultFromStatus(NTSTATUS Status)
{
    /* A warning is not a success: STATUS_BUFFER_OVERFLOW says that a message was only read in part */
    return NT_SUCCESS(Status) ? S_OK : HRESULT_FROM_WIN32(RtlNtStatusToDosErrorNoTeb(Status));
}

static void DereferenceFiles(PIORING_FILE_SET Files)
{
    LONG References;
    UINT32 i;

    if (!Files)
        return;
    References = InterlockedDecrement(&Files->References);
    ASSERT(References >= 0);
    if (References)
        return;
    for (i = 0; i < Files->Count; i++)
        if (Files->Handles[i] != INVALID_HANDLE_VALUE)
            NtClose(Files->Handles[i]);
    FreeMemory(Files);
}

static void DereferenceRing(PIORING Ring)
{
    LONG References = InterlockedDecrement(&Ring->References);

    ASSERT(References >= 0);
    if (References)
        return;
    ASSERT(!Ring->Outstanding);
    ASSERT(IsListEmpty(&Ring->PendingList));
    ASSERT(IsListEmpty(&Ring->ActiveList));
    if (Ring->Event)
        NtClose(Ring->Event);
    DereferenceFiles(Ring->Files);
    FreeMemory(Ring->Buffers);
    FreeMemory(Ring->Submissions);
    FreeMemory(Ring);
}

static PIORING ReferenceRing(HIORING Handle)
{
    PIORING Ring = NULL;
    PLIST_ENTRY Entry;

    RtlAcquireSRWLockShared(&RingListLock);
    for (Entry = RingList.Flink; Entry != &RingList; Entry = Entry->Flink)
    {
        if (Entry == (PLIST_ENTRY)Handle)
        {
            Ring = CONTAINING_RECORD(Entry, IORING, ListEntry);
            InterlockedIncrement(&Ring->References);
            break;
        }
    }
    RtlReleaseSRWLockShared(&RingListLock);
    return Ring;
}

static BOOL IsOperationSupported(IORING_VERSION Version, IORING_OP_CODE Code)
{
    switch (Code)
    {
        case IORING_OP_NOP:
        case IORING_OP_READ:
        case IORING_OP_REGISTER_FILES:
        case IORING_OP_REGISTER_BUFFERS:
        case IORING_OP_CANCEL:
            return TRUE;
        case IORING_OP_WRITE:
        case IORING_OP_FLUSH:
            return Version >= IORING_VERSION_3;
        case IORING_OP_READ_SCATTER:
        case IORING_OP_WRITE_GATHER:
            return Version >= IORING_VERSION_4;
        default:
            return FALSE;
    }
}

static void CompleteOperation(PIORING_OPERATION Operation, NTSTATUS Status, ULONG_PTR Information)
{
    PIORING Ring = Operation->Ring;
    IORING_CQE *Completion;

    RtlAcquireSRWLockExclusive(&Ring->Lock);
    ASSERT(Ring->ActiveCount);
    ASSERT(Ring->Outstanding >= Ring->ActiveCount);
    ASSERT(Ring->CompletionCount < Ring->CompletionSize);
    RemoveEntryList(&Operation->ListEntry);
    Ring->ActiveCount--;
    Ring->Outstanding--;
    Completion = &Ring->Completions[(Ring->CompletionHead + Ring->CompletionCount) & (Ring->CompletionSize - 1)];
    Completion->UserData = Operation->Entry.UserData;
    Completion->ResultCode = ResultFromStatus(Status);
    Completion->Information = NT_ERROR(Status) ? 0 : Information;
    if (!Ring->CompletionCount++ && Ring->Event)
        NtSetEvent(Ring->Event, NULL);
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    RtlWakeAllConditionVariable(&Ring->Completed);

    if (Operation->Event)
        NtClose(Operation->Event);
    DereferenceFiles(Operation->Files);
    FreeMemory(Operation);
}

static void FinishTransfer(PIORING_OPERATION Operation, NTSTATUS Status)
{
    IO_STATUS_BLOCK FlushStatus;
    ULONG_PTR Information = 0;
    NTSTATUS Result;

    if (!NT_ERROR(Status))
        Information = Operation->IoStatus.Information;
    if (!NT_ERROR(Status) && (Operation->Entry.Mode & FILE_WRITE_FLAGS_WRITE_THROUGH) &&
        (Operation->Entry.Code == IORING_OP_WRITE || Operation->Entry.Code == IORING_OP_WRITE_GATHER))
    {
        Result = NtFlushBuffersFileEx(Operation->File, 0, NULL, 0, &FlushStatus);
        if (NT_ERROR(Result))
            Status = Result;
    }
    CompleteOperation(Operation, Status, Information);
}

static void CALLBACK TransferCallback(TP_CALLBACK_INSTANCE *Instance, void *Context, TP_WAIT *Wait, TP_WAIT_RESULT Result)
{
    PIORING_OPERATION Operation = Context;
    PIORING Ring = Operation->Ring;

    TpReleaseWait(Wait);
    FinishTransfer(Operation, Operation->IoStatus.Status);
    StartOperations(Ring);
    DereferenceRing(Ring);
}

static NTSTATUS RegisterFiles(PIORING Ring, const HANDLE *Handles, UINT32 Count)
{
    PIORING_FILE_SET Files = NULL, Old;
    NTSTATUS Status;

    if (Count)
    {
        Files = AllocateMemory(FIELD_OFFSET(IORING_FILE_SET, Handles[Count]));
        if (!Files)
            return STATUS_NO_MEMORY;
        Files->References = 1;
        for (Files->Count = 0; Files->Count < Count; Files->Count++)
        {
            Files->Handles[Files->Count] = INVALID_HANDLE_VALUE;
            if (Handles[Files->Count] == INVALID_HANDLE_VALUE)
                continue;
            Status = NtDuplicateObject(NtCurrentProcess(), Handles[Files->Count], NtCurrentProcess(),
                                       &Files->Handles[Files->Count], 0, 0, DUPLICATE_SAME_ACCESS);
            if (NT_ERROR(Status))
            {
                DereferenceFiles(Files);
                return Status;
            }
        }
    }
    Old = Ring->Files;
    Ring->Files = Files;
    DereferenceFiles(Old);
    return STATUS_SUCCESS;
}

static NTSTATUS RegisterBuffers(PIORING Ring, const IORING_BUFFER_INFO *Buffers, UINT32 Count)
{
    PIORING_BUFFER_SET Set = NULL;

    if (Count)
    {
        Set = AllocateMemory(FIELD_OFFSET(IORING_BUFFER_SET, Buffers[Count]));
        if (!Set)
            return STATUS_NO_MEMORY;
        Set->Count = Count;
        memcpy(Set->Buffers, Buffers, Count * sizeof(*Buffers));
    }
    FreeMemory(Ring->Buffers);
    Ring->Buffers = Set;
    return STATUS_SUCCESS;
}

static NTSTATUS ResolveFile(PIORING Ring, const IORING_HANDLE_REF *Reference, HANDLE *File, PIORING_FILE_SET *Files)
{
    *Files = NULL;
    if (Reference->Kind == IORING_REF_RAW)
    {
        *File = Reference->Handle.Handle;
        return STATUS_SUCCESS;
    }
    if (!Ring->Files || Reference->Handle.Index >= Ring->Files->Count ||
        Ring->Files->Handles[Reference->Handle.Index] == INVALID_HANDLE_VALUE)
        return STATUS_INVALID_HANDLE;
    *File = Ring->Files->Handles[Reference->Handle.Index];
    *Files = Ring->Files;
    InterlockedIncrement(&Ring->Files->References);
    return STATUS_SUCCESS;
}

static NTSTATUS ResolveBuffer(PIORING Ring, const IORING_BUFFER_REF *Reference, UINT32 Length, void **Buffer)
{
    const IORING_BUFFER_INFO *Info;
    UINT32 Offset;

    if (Reference->Kind == IORING_REF_RAW)
    {
        *Buffer = Reference->Buffer.Address;
        return STATUS_SUCCESS;
    }
    Offset = Reference->Buffer.IndexAndOffset.Offset;
    if (!Ring->Buffers || Reference->Buffer.IndexAndOffset.BufferIndex >= Ring->Buffers->Count)
        return STATUS_INVALID_PARAMETER;
    Info = &Ring->Buffers->Buffers[Reference->Buffer.IndexAndOffset.BufferIndex];
    if (!Info->Address || Offset > Info->Length || Length > Info->Length - Offset)
        return STATUS_INVALID_PARAMETER;
    *Buffer = (BYTE *)Info->Address + Offset;
    return STATUS_SUCCESS;
}

static NTSTATUS CancelTarget(PIORING Ring, PIORING_OPERATION Cancel)
{
    PIORING_FILE_SET Files;
    PIORING_OPERATION Operation;
    IO_STATUS_BLOCK IoStatus;
    PLIST_ENTRY Entry;
    HANDLE File;
    NTSTATUS Status;

    Status = ResolveFile(Ring, &Cancel->Entry.File, &File, &Files);
    if (NT_ERROR(Status))
        return Status;

    Status = STATUS_NOT_FOUND;
    RtlAcquireSRWLockExclusive(&Ring->Lock);
    for (Entry = Ring->ActiveList.Flink; Entry != &Ring->ActiveList; Entry = Entry->Flink)
    {
        Operation = CONTAINING_RECORD(Entry, IORING_OPERATION, ListEntry);
        if (Operation != Cancel && Operation->Event && Operation->File == File &&
            Operation->Entry.UserData == Cancel->Entry.Target)
        {
            Status = NtCancelIoFileEx(File, &Operation->IoStatus, &IoStatus);
            break;
        }
    }
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    DereferenceFiles(Files);
    return Status;
}

static NTSTATUS FlushFile(PIORING_OPERATION Operation)
{
    ULONG Flags;

    switch (Operation->Entry.Mode)
    {
        case FILE_FLUSH_DEFAULT: Flags = 0; break;
        case FILE_FLUSH_DATA: Flags = FLUSH_FLAGS_FILE_DATA_ONLY; break;
        case FILE_FLUSH_MIN_METADATA: Flags = FLUSH_FLAGS_FILE_DATA_SYNC_ONLY; break;
        case FILE_FLUSH_NO_SYNC: Flags = FLUSH_FLAGS_NO_SYNC; break;
        default: return STATUS_INVALID_PARAMETER;
    }
    return NtFlushBuffersFileEx(Operation->File, Flags, NULL, 0, &Operation->IoStatus);
}

static BOOL WaitForTransfer(PIORING_OPERATION Operation)
{
    TP_WAIT *Wait;

    if (NT_ERROR(TpAllocWait(&Wait, TransferCallback, Operation, NULL)))
        return FALSE;
    InterlockedIncrement(&Operation->Ring->References);
    TpSetWait(Wait, Operation->Event, NULL);
    return TRUE;
}

static void StartTransfer(PIORING Ring, PIORING_OPERATION Operation)
{
    PIORING_ENTRY Entry = &Operation->Entry;
    LARGE_INTEGER Offset;
    void *Buffer = NULL;
    HANDLE Event;
    NTSTATUS Status;

    Status = ResolveFile(Ring, &Entry->File, &Operation->File, &Operation->Files);
    if (!NT_ERROR(Status) && (Entry->Code == IORING_OP_READ || Entry->Code == IORING_OP_WRITE))
        Status = ResolveBuffer(Ring, &Entry->Buffer, Entry->Length, &Buffer);
    if (!NT_ERROR(Status))
        Status = NtCreateEvent(&Event, EVENT_ALL_ACCESS, NULL, NotificationEvent, FALSE);
    if (NT_ERROR(Status))
    {
        CompleteOperation(Operation, Status, 0);
        return;
    }

    RtlAcquireSRWLockExclusive(&Ring->Lock);
    Operation->Event = Event;
    RtlReleaseSRWLockExclusive(&Ring->Lock);

    Offset.QuadPart = Entry->Offset;
    Operation->IoStatus.Status = STATUS_PENDING;
    switch (Entry->Code)
    {
        case IORING_OP_READ:
            Status = NtReadFile(Operation->File, Event, NULL, NULL, &Operation->IoStatus,
                                Buffer, Entry->Length, &Offset, NULL);
            break;
        case IORING_OP_WRITE:
            Status = NtWriteFile(Operation->File, Event, NULL, NULL, &Operation->IoStatus,
                                 Buffer, Entry->Length, &Offset, NULL);
            break;
        case IORING_OP_READ_SCATTER:
            Status = NtReadFileScatter(Operation->File, Event, NULL, NULL, &Operation->IoStatus,
                                       (FILE_SEGMENT_ELEMENT *)Entry->Array, Entry->Length, &Offset, NULL);
            break;
        case IORING_OP_WRITE_GATHER:
            Status = NtWriteFileGather(Operation->File, Event, NULL, NULL, &Operation->IoStatus,
                                       (FILE_SEGMENT_ELEMENT *)Entry->Array, Entry->Length, &Offset, NULL);
            break;
        default:
            Status = FlushFile(Operation);
            break;
    }

    if (Status == STATUS_PENDING)
    {
        if (WaitForTransfer(Operation))
            return;
        NtWaitForSingleObject(Event, FALSE, NULL);
        Status = Operation->IoStatus.Status;
    }
    FinishTransfer(Operation, Status);
}

static void StartOperation(PIORING Ring, PIORING_OPERATION Operation)
{
    PIORING_ENTRY Entry = &Operation->Entry;
    NTSTATUS Status = STATUS_SUCCESS;

    switch (Entry->Code)
    {
        case IORING_OP_NOP:
            break;
        case IORING_OP_REGISTER_FILES:
            Status = RegisterFiles(Ring, Entry->Array, Entry->Count);
            break;
        case IORING_OP_REGISTER_BUFFERS:
            Status = RegisterBuffers(Ring, Entry->Array, Entry->Count);
            break;
        case IORING_OP_CANCEL:
            Status = CancelTarget(Ring, Operation);
            break;
        default:
            StartTransfer(Ring, Operation);
            return;
    }
    CompleteOperation(Operation, Status, 0);
}

/* One thread at a time starts the operations of a ring, in the order of their submission; it alone uses the registrations */
static void StartOperations(PIORING Ring)
{
    PIORING_OPERATION Operation;

    RtlAcquireSRWLockExclusive(&Ring->Lock);
    if (Ring->Starting)
    {
        RtlReleaseSRWLockExclusive(&Ring->Lock);
        return;
    }
    Ring->Starting = TRUE;
    while (!IsListEmpty(&Ring->PendingList))
    {
        Operation = CONTAINING_RECORD(Ring->PendingList.Flink, IORING_OPERATION, ListEntry);
        if ((Operation->Entry.Flags & IOSQE_FLAGS_DRAIN_PRECEDING_OPS) && Ring->ActiveCount)
            break;
        RemoveEntryList(&Operation->ListEntry);
        InsertTailList(&Ring->ActiveList, &Operation->ListEntry);
        Ring->ActiveCount++;
        RtlReleaseSRWLockExclusive(&Ring->Lock);
        StartOperation(Ring, Operation);
        RtlAcquireSRWLockExclusive(&Ring->Lock);
    }
    Ring->Starting = FALSE;
    RtlReleaseSRWLockExclusive(&Ring->Lock);
}

HRESULT WINAPI QueryIoRingCapabilities(IORING_CAPABILITIES *Capabilities)
{
    if (!Capabilities)
        return E_POINTER;
    Capabilities->MaxVersion = IORING_VERSION_4;
    Capabilities->MaxSubmissionQueueSize = IORING_MAX_SUBMISSION_QUEUE;
    Capabilities->MaxCompletionQueueSize = IORING_MAX_COMPLETION_QUEUE;
    Capabilities->FeatureFlags = IORING_FEATURE_UM_EMULATION | IORING_FEATURE_SET_COMPLETION_EVENT;
    return S_OK;
}

static UINT32 RoundToPowerOfTwo(UINT32 Value)
{
    UINT32 Result = 1;

    while (Result < Value)
        Result <<= 1;
    return Result;
}

HRESULT WINAPI CreateIoRing(IORING_VERSION Version, IORING_CREATE_FLAGS Flags, UINT32 SubmissionSize,
                            UINT32 CompletionSize, HIORING *Handle)
{
    PIORING Ring;

    if (!Handle)
        return E_POINTER;
    *Handle = NULL;
    if (Version != IORING_VERSION_1 && Version != IORING_VERSION_2 &&
        Version != IORING_VERSION_3 && Version != IORING_VERSION_4)
        return IORING_E_VERSION_NOT_SUPPORTED;
    if (Flags.Required != IORING_CREATE_REQUIRED_FLAGS_NONE)
        return IORING_E_REQUIRED_FLAG_NOT_SUPPORTED;
    if (SubmissionSize > IORING_MAX_SUBMISSION_QUEUE)
        return IORING_E_SUBMISSION_QUEUE_TOO_BIG;
    if (CompletionSize > IORING_MAX_COMPLETION_QUEUE)
        return IORING_E_COMPLETION_QUEUE_TOO_BIG;

    SubmissionSize = RoundToPowerOfTwo(SubmissionSize);
    CompletionSize = RoundToPowerOfTwo(max(CompletionSize, 2 * SubmissionSize));

    Ring = AllocateMemory(FIELD_OFFSET(IORING, Completions[CompletionSize]));
    if (!Ring)
        return E_OUTOFMEMORY;
    Ring->Submissions = AllocateMemory(SubmissionSize * sizeof(IORING_ENTRY));
    if (!Ring->Submissions)
    {
        FreeMemory(Ring);
        return E_OUTOFMEMORY;
    }
    Ring->References = 1;
    RtlInitializeSRWLock(&Ring->Lock);
    RtlInitializeConditionVariable(&Ring->Completed);
    InitializeListHead(&Ring->PendingList);
    InitializeListHead(&Ring->ActiveList);
    Ring->Version = Version;
    Ring->Flags = Flags;
    Ring->SubmissionSize = SubmissionSize;
    Ring->CompletionSize = CompletionSize;

    RtlAcquireSRWLockExclusive(&RingListLock);
    InsertHeadList(&RingList, &Ring->ListEntry);
    RtlReleaseSRWLockExclusive(&RingListLock);
    *Handle = (HIORING)&Ring->ListEntry;
    return S_OK;
}

HRESULT WINAPI CloseIoRing(HIORING Handle)
{
    PIORING_OPERATION Operation;
    LIST_ENTRY Abandoned;
    PIORING Ring = NULL;
    PLIST_ENTRY Entry;

    RtlAcquireSRWLockExclusive(&RingListLock);
    for (Entry = RingList.Flink; Entry != &RingList; Entry = Entry->Flink)
    {
        if (Entry == (PLIST_ENTRY)Handle)
        {
            Ring = CONTAINING_RECORD(Entry, IORING, ListEntry);
            RemoveEntryList(Entry);
            break;
        }
    }
    RtlReleaseSRWLockExclusive(&RingListLock);
    if (!Ring)
        return E_HANDLE;

    InitializeListHead(&Abandoned);
    RtlAcquireSRWLockExclusive(&Ring->Lock);
    while (!IsListEmpty(&Ring->PendingList))
    {
        Entry = RemoveHeadList(&Ring->PendingList);
        InsertTailList(&Abandoned, Entry);
        Ring->Outstanding--;
    }
    if (Ring->Event)
        NtClose(Ring->Event);
    Ring->Event = NULL;
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    RtlWakeAllConditionVariable(&Ring->Completed);

    while (!IsListEmpty(&Abandoned))
    {
        Operation = CONTAINING_RECORD(RemoveHeadList(&Abandoned), IORING_OPERATION, ListEntry);
        FreeMemory(Operation);
    }
    DereferenceRing(Ring);
    return S_OK;
}

HRESULT WINAPI GetIoRingInfo(HIORING Handle, IORING_INFO *Info)
{
    PIORING Ring;

    if (!Info)
        return E_POINTER;
    if (!(Ring = ReferenceRing(Handle)))
        return E_HANDLE;
    Info->IoRingVersion = Ring->Version;
    Info->Flags = Ring->Flags;
    Info->SubmissionQueueSize = Ring->SubmissionSize;
    Info->CompletionQueueSize = Ring->CompletionSize;
    DereferenceRing(Ring);
    return S_OK;
}

BOOL WINAPI IsIoRingOpSupported(HIORING Handle, IORING_OP_CODE Code)
{
    PIORING Ring = ReferenceRing(Handle);
    BOOL Supported;

    if (!Ring)
        return FALSE;
    Supported = IsOperationSupported(Ring->Version, Code);
    DereferenceRing(Ring);
    return Supported;
}

HRESULT WINAPI SetIoRingCompletionEvent(HIORING Handle, HANDLE Event)
{
    HANDLE Duplicate = NULL, Old;
    PIORING Ring;

    if (!(Ring = ReferenceRing(Handle)))
        return E_HANDLE;
    if (Event && (Event == INVALID_HANDLE_VALUE ||
                  NT_ERROR(NtDuplicateObject(NtCurrentProcess(), Event, NtCurrentProcess(), &Duplicate,
                                             EVENT_MODIFY_STATE, 0, 0))))
    {
        DereferenceRing(Ring);
        return E_INVALIDARG;
    }
    RtlAcquireSRWLockExclusive(&Ring->Lock);
    Old = Ring->Event;
    Ring->Event = Duplicate;
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    if (Old)
        NtClose(Old);
    DereferenceRing(Ring);
    return S_OK;
}

HRESULT WINAPI PopIoRingCompletion(HIORING Handle, IORING_CQE *Completion)
{
    IORING_CQE Entry;
    HRESULT Result = S_FALSE;
    PIORING Ring;

    if (!Completion)
        return E_POINTER;
    if (!(Ring = ReferenceRing(Handle)))
        return E_HANDLE;
    RtlAcquireSRWLockExclusive(&Ring->Lock);
    if (Ring->CompletionCount)
    {
        Entry = Ring->Completions[Ring->CompletionHead];
        Ring->CompletionHead = (Ring->CompletionHead + 1) & (Ring->CompletionSize - 1);
        Ring->CompletionCount--;
        Result = S_OK;
    }
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    DereferenceRing(Ring);
    if (Result == S_OK)
        *Completion = Entry;
    return Result;
}

/* The ring is locked. Every entry gets its operation before the first one is queued, so a failure leaves the queue as it was */
static HRESULT QueueSubmissions(PIORING Ring)
{
    PIORING_OPERATION Operation;
    PLIST_ENTRY Entry;
    LIST_ENTRY List;
    UINT32 i;

    if (Ring->Submitting)
        return IORING_E_SUBMIT_IN_PROGRESS;
    if (Ring->SubmissionCount > Ring->CompletionSize - Ring->CompletionCount - Ring->Outstanding)
        return IORING_E_COMPLETION_QUEUE_TOO_FULL;

    InitializeListHead(&List);
    for (i = 0; i < Ring->SubmissionCount; i++)
    {
        Operation = AllocateMemory(sizeof(*Operation));
        if (!Operation)
        {
            while (!IsListEmpty(&List))
                FreeMemory(CONTAINING_RECORD(RemoveHeadList(&List), IORING_OPERATION, ListEntry));
            return E_OUTOFMEMORY;
        }
        Operation->Ring = Ring;
        Operation->Entry = Ring->Submissions[i];
        InsertTailList(&List, &Operation->ListEntry);
    }
    while (!IsListEmpty(&List))
    {
        Entry = RemoveHeadList(&List);
        InsertTailList(&Ring->PendingList, Entry);
    }
    Ring->Outstanding += Ring->SubmissionCount;
    Ring->SubmissionCount = 0;
    Ring->Submitting = TRUE;
    return S_OK;
}

HRESULT WINAPI SubmitIoRing(HIORING Handle, UINT32 WaitOperations, UINT32 Milliseconds, UINT32 *SubmittedEntries)
{
    LARGE_INTEGER Now, Deadline, *Timeout = NULL;
    UINT32 Submitted;
    HRESULT Result;
    PIORING Ring;

    if (SubmittedEntries)
        *SubmittedEntries = 0;
    if (!(Ring = ReferenceRing(Handle)))
        return E_HANDLE;

    RtlAcquireSRWLockExclusive(&Ring->Lock);
    Submitted = Ring->SubmissionCount;
    if (WaitOperations > Submitted + Ring->Outstanding + Ring->CompletionCount)
        Result = E_INVALIDARG;
    else
        Result = QueueSubmissions(Ring);
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    if (FAILED(Result))
    {
        DereferenceRing(Ring);
        return Result;
    }

    StartOperations(Ring);

    if (WaitOperations && Milliseconds != INFINITE)
    {
        NtQuerySystemTime(&Now);
        Deadline.QuadPart = Now.QuadPart + (ULONGLONG)Milliseconds * 10000;
        Timeout = &Deadline;
    }
    RtlAcquireSRWLockExclusive(&Ring->Lock);
    Ring->Submitting = FALSE;
    while (Ring->CompletionCount < WaitOperations && Ring->Outstanding)
    {
        if (RtlSleepConditionVariableSRW(&Ring->Completed, &Ring->Lock, Timeout, 0) == STATUS_TIMEOUT)
        {
            if (Ring->CompletionCount < WaitOperations)
                Result = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            break;
        }
    }
    RtlReleaseSRWLockExclusive(&Ring->Lock);
    if (SubmittedEntries)
        *SubmittedEntries = Submitted;
    DereferenceRing(Ring);
    return Result;
}

static HRESULT BuildEntry(HIORING Handle, const IORING_ENTRY *Entry)
{
    HRESULT Result = S_OK;
    PIORING Ring;

    if (!(Ring = ReferenceRing(Handle)))
        return E_HANDLE;
    if (!IsOperationSupported(Ring->Version, Entry->Code))
        Result = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);
    else if ((Entry->Flags & ~IOSQE_FLAGS_DRAIN_PRECEDING_OPS) || (Entry->Flags && Ring->Version < IORING_VERSION_3))
        Result = IORING_E_REQUIRED_FLAG_NOT_SUPPORTED;
    else
    {
        RtlAcquireSRWLockExclusive(&Ring->Lock);
        if (Ring->SubmissionCount == Ring->SubmissionSize)
            Result = IORING_E_SUBMISSION_QUEUE_FULL;
        else
            Ring->Submissions[Ring->SubmissionCount++] = *Entry;
        RtlReleaseSRWLockExclusive(&Ring->Lock);
    }
    DereferenceRing(Ring);
    return Result;
}

HRESULT WINAPI BuildIoRingReadFile(HIORING Handle, IORING_HANDLE_REF File, IORING_BUFFER_REF Buffer, UINT32 Length,
                                   UINT64 Offset, UINT_PTR UserData, IORING_SQE_FLAGS Flags)
{
    IORING_ENTRY Entry = { IORING_OP_READ, Flags, UserData, File, Buffer };

    Entry.Length = Length;
    Entry.Offset = Offset;
    return BuildEntry(Handle, &Entry);
}

HRESULT WINAPI BuildIoRingWriteFile(HIORING Handle, IORING_HANDLE_REF File, IORING_BUFFER_REF Buffer, UINT32 Length,
                                    UINT64 Offset, FILE_WRITE_FLAGS WriteFlags, UINT_PTR UserData, IORING_SQE_FLAGS Flags)
{
    IORING_ENTRY Entry = { IORING_OP_WRITE, Flags, UserData, File, Buffer };

    if (WriteFlags & ~FILE_WRITE_FLAGS_WRITE_THROUGH)
        return E_INVALIDARG;
    Entry.Length = Length;
    Entry.Offset = Offset;
    Entry.Mode = WriteFlags;
    return BuildEntry(Handle, &Entry);
}

HRESULT WINAPI BuildIoRingFlushFile(HIORING Handle, IORING_HANDLE_REF File, FILE_FLUSH_MODE Mode, UINT_PTR UserData,
                                    IORING_SQE_FLAGS Flags)
{
    IORING_ENTRY Entry = { IORING_OP_FLUSH, Flags, UserData, File };

    if ((ULONG)Mode > FILE_FLUSH_NO_SYNC)
        return E_INVALIDARG;
    Entry.Mode = Mode;
    return BuildEntry(Handle, &Entry);
}

static HRESULT BuildSegments(HIORING Handle, IORING_ENTRY *Entry, UINT32 Count, FILE_SEGMENT_ELEMENT *Segments,
                             UINT32 Length, UINT64 Offset)
{
    if (!Segments || Count < Length / IORING_SEGMENT_SIZE + (Length % IORING_SEGMENT_SIZE != 0))
        return E_INVALIDARG;
    Entry->Array = Segments;
    Entry->Count = Count;
    Entry->Length = Length;
    Entry->Offset = Offset;
    return BuildEntry(Handle, Entry);
}

HRESULT WINAPI BuildIoRingReadFileScatter(HIORING Handle, IORING_HANDLE_REF File, UINT32 Count,
                                          FILE_SEGMENT_ELEMENT Segments[], UINT32 Length, UINT64 Offset,
                                          UINT_PTR UserData, IORING_SQE_FLAGS Flags)
{
    IORING_ENTRY Entry = { IORING_OP_READ_SCATTER, Flags, UserData, File };

    return BuildSegments(Handle, &Entry, Count, Segments, Length, Offset);
}

HRESULT WINAPI BuildIoRingWriteFileGather(HIORING Handle, IORING_HANDLE_REF File, UINT32 Count,
                                          FILE_SEGMENT_ELEMENT Segments[], UINT32 Length, UINT64 Offset,
                                          FILE_WRITE_FLAGS WriteFlags, UINT_PTR UserData, IORING_SQE_FLAGS Flags)
{
    IORING_ENTRY Entry = { IORING_OP_WRITE_GATHER, Flags, UserData, File };

    if (WriteFlags & ~FILE_WRITE_FLAGS_WRITE_THROUGH)
        return E_INVALIDARG;
    Entry.Mode = WriteFlags;
    return BuildSegments(Handle, &Entry, Count, Segments, Length, Offset);
}

HRESULT WINAPI BuildIoRingCancelRequest(HIORING Handle, IORING_HANDLE_REF File, UINT_PTR Target, UINT_PTR UserData)
{
    IORING_ENTRY Entry = { IORING_OP_CANCEL, IOSQE_FLAGS_NONE, UserData, File };

    Entry.Target = Target;
    return BuildEntry(Handle, &Entry);
}

HRESULT WINAPI BuildIoRingRegisterFileHandles(HIORING Handle, UINT32 Count, HANDLE const Handles[], UINT_PTR UserData)
{
    IORING_ENTRY Entry = { IORING_OP_REGISTER_FILES, IOSQE_FLAGS_NONE, UserData };

    if (Count && !Handles)
        return E_INVALIDARG;
    Entry.Array = Handles;
    Entry.Count = Count;
    return BuildEntry(Handle, &Entry);
}

HRESULT WINAPI BuildIoRingRegisterBuffers(HIORING Handle, UINT32 Count, IORING_BUFFER_INFO const Buffers[], UINT_PTR UserData)
{
    IORING_ENTRY Entry = { IORING_OP_REGISTER_BUFFERS, IOSQE_FLAGS_NONE, UserData };

    if (Count && !Buffers)
        return E_INVALIDARG;
    Entry.Array = Buffers;
    Entry.Count = Count;
    return BuildEntry(Handle, &Entry);
}
