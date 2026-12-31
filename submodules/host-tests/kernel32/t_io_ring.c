/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Order, draining, cancellation, limits and lifetime of I/O rings
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dll/win32/kernelbase/IoRing.c"
#include <hostcheck.h>

#define FILE_A ((HANDLE)(ULONG_PTR)0x100)
#define FILE_B ((HANDLE)(ULONG_PTR)0x104)
#define PENDING_FILE ((HANDLE)(ULONG_PTR)0x108)
#define MAX_WAITS 64

typedef struct { TP_WAIT *Wait; PTP_WAIT_CALLBACK Callback; PVOID Context; BOOL Armed; } FAKE_WAIT;
typedef struct { char Kind; HANDLE File; PVOID Buffer; ULONG Length; LONGLONG Offset; } CALL;

static FAKE_WAIT Waits[MAX_WAITS];
static CALL Calls[256];
static ULONG CallCount, WaitCount, EventSets, OpenHandles, Allocations, FlushFlags;
static ULONG_PTR NextHandle = 0x1000;
static LONG Locks;
static BOOL FailWait, CompleteOnSleep, FailAllocation;

PVOID NTAPI RtlAllocateHeap(PVOID Heap, ULONG Flags, SIZE_T Size)
{
    if (FailAllocation)
        return NULL;
    Allocations++;
    return calloc(1, Size);
}

BOOLEAN NTAPI RtlFreeHeap(PVOID Heap, ULONG Flags, PVOID Memory)
{
    if (Memory)
        Allocations--;
    free(Memory);
    return TRUE;
}

#undef GetProcessHeap
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
VOID NTAPI RtlAssert(PVOID Assertion, PVOID File, ULONG Line, PCHAR Message)
{
    printf("assertion %s failed at line %u\n", (char *)Assertion, (unsigned)Line);
    exit(1);
}
VOID NTAPI RtlInitializeSRWLock(RTL_SRWLOCK *Lock) { Lock->Ptr = NULL; }
VOID NTAPI RtlInitializeConditionVariable(RTL_CONDITION_VARIABLE *Variable) { Variable->Ptr = NULL; }
VOID NTAPI RtlWakeAllConditionVariable(RTL_CONDITION_VARIABLE *Variable) { }
VOID NTAPI RtlAcquireSRWLockExclusive(RTL_SRWLOCK *Lock)
{
    if (Lock->Ptr)
        exit(2);
    Lock->Ptr = Lock;
    Locks++;
}
VOID NTAPI RtlReleaseSRWLockExclusive(RTL_SRWLOCK *Lock)
{
    if (!Lock->Ptr)
        exit(3);
    Lock->Ptr = NULL;
    Locks--;
}
VOID NTAPI RtlAcquireSRWLockShared(RTL_SRWLOCK *Lock) { RtlAcquireSRWLockExclusive(Lock); }
VOID NTAPI RtlReleaseSRWLockShared(RTL_SRWLOCK *Lock) { RtlReleaseSRWLockExclusive(Lock); }
ULONG NTAPI RtlNtStatusToDosErrorNoTeb(NTSTATUS Status)
{
    switch (Status)
    {
        case STATUS_INVALID_HANDLE: return ERROR_INVALID_HANDLE;
        case STATUS_NOT_FOUND: return ERROR_NOT_FOUND;
        case STATUS_BUFFER_OVERFLOW: return ERROR_MORE_DATA;
        case STATUS_CANCELLED: return ERROR_OPERATION_ABORTED;
        case STATUS_INVALID_PARAMETER: return ERROR_INVALID_PARAMETER;
        default: return ERROR_GEN_FAILURE;
    }
}
NTSTATUS NTAPI NtQuerySystemTime(PLARGE_INTEGER Time) { Time->QuadPart = 1000; return STATUS_SUCCESS; }
NTSTATUS NTAPI NtClose(HANDLE Handle) { OpenHandles--; return STATUS_SUCCESS; }
NTSTATUS NTAPI NtSetEvent(HANDLE Event, LONG *Previous) { EventSets++; return STATUS_SUCCESS; }
NTSTATUS NTAPI NtCreateEvent(PHANDLE Event, ACCESS_MASK Access, const OBJECT_ATTRIBUTES *Attributes, EVENT_TYPE Type, BOOLEAN State)
{
    *Event = (HANDLE)(NextHandle += 4);
    OpenHandles++;
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI NtDuplicateObject(HANDLE Process, HANDLE Source, HANDLE Target, PHANDLE Handle, ACCESS_MASK Access, ULONG Attributes, ULONG Options)
{
    if (!Source)
        return STATUS_INVALID_HANDLE;
    *Handle = Source;
    OpenHandles++;
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, const LARGE_INTEGER *Timeout)
{
    return STATUS_SUCCESS;
}

static NTSTATUS Transfer(char Kind, HANDLE File, IO_STATUS_BLOCK *IoStatus, PVOID Buffer, ULONG Length, LONGLONG Offset)
{
    CALL Call = { Kind, File, Buffer, Length, Offset };

    if (Locks)
        exit(4);
    Calls[CallCount++] = Call;
    if (File == PENDING_FILE && Kind != 'F')
    {
        if (FailWait)
        {
            IoStatus->Information = Length;
            IoStatus->Status = STATUS_SUCCESS;
        }
        return STATUS_PENDING;
    }
    IoStatus->Status = STATUS_SUCCESS;
    IoStatus->Information = Length;
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI NtReadFile(HANDLE File, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK IoStatus, PVOID Buffer, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    return Transfer('R', File, IoStatus, Buffer, Length, Offset->QuadPart);
}
NTSTATUS NTAPI NtWriteFile(HANDLE File, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK IoStatus, const void *Buffer, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    return Transfer('W', File, IoStatus, (PVOID)Buffer, Length, Offset->QuadPart);
}
NTSTATUS NTAPI NtReadFileScatter(HANDLE File, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK IoStatus, FILE_SEGMENT_ELEMENT *Segments, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    return Transfer('S', File, IoStatus, Segments, Length, Offset->QuadPart);
}
NTSTATUS NTAPI NtWriteFileGather(HANDLE File, HANDLE Event, PIO_APC_ROUTINE Apc, PVOID Context, PIO_STATUS_BLOCK IoStatus, FILE_SEGMENT_ELEMENT *Segments, ULONG Length, PLARGE_INTEGER Offset, PULONG Key)
{
    return Transfer('G', File, IoStatus, Segments, Length, Offset->QuadPart);
}
NTSTATUS NTAPI NtFlushBuffersFileEx(HANDLE File, ULONG Flags, void *Parameters, ULONG Size, IO_STATUS_BLOCK *IoStatus)
{
    FlushFlags = Flags;
    return Transfer('F', File, IoStatus, NULL, 0, 0);
}
NTSTATUS NTAPI TpAllocWait(TP_WAIT **Wait, PTP_WAIT_CALLBACK Callback, PVOID Context, TP_CALLBACK_ENVIRON *Environment)
{
    if (FailWait)
        return STATUS_NO_MEMORY;
    Waits[WaitCount].Callback = Callback;
    Waits[WaitCount].Context = Context;
    *Wait = (TP_WAIT *)&Waits[WaitCount++];
    return STATUS_SUCCESS;
}
VOID NTAPI TpSetWait(TP_WAIT *Wait, HANDLE Handle, LARGE_INTEGER *Timeout) { ((FAKE_WAIT *)Wait)->Armed = TRUE; }
VOID NTAPI TpReleaseWait(TP_WAIT *Wait) { ((FAKE_WAIT *)Wait)->Armed = FALSE; }

static void Finish(ULONG Index, NTSTATUS Status, ULONG_PTR Information)
{
    PIORING_OPERATION Operation = Waits[Index].Context;

    HOST_CHECK(Waits[Index].Armed);
    Operation->IoStatus.Status = Status;
    Operation->IoStatus.Information = Information;
    Waits[Index].Callback(NULL, Operation, (TP_WAIT *)&Waits[Index], WAIT_OBJECT_0);
}

NTSTATUS NTAPI NtCancelIoFileEx(HANDLE File, PIO_STATUS_BLOCK Target, PIO_STATUS_BLOCK IoStatus)
{
    ULONG i;

    for (i = 0; i < WaitCount; i++)
    {
        if (Waits[i].Armed && &((PIORING_OPERATION)Waits[i].Context)->IoStatus == Target)
        {
            Target->Status = STATUS_CANCELLED;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_NOT_FOUND;
}

NTSTATUS NTAPI RtlSleepConditionVariableSRW(RTL_CONDITION_VARIABLE *Variable, RTL_SRWLOCK *Lock, const LARGE_INTEGER *Timeout, ULONG Flags)
{
    ULONG i;

    if (!CompleteOnSleep)
        return STATUS_TIMEOUT;
    RtlReleaseSRWLockExclusive(Lock);
    for (i = 0; i < WaitCount && !Waits[i].Armed; i++);
    if (i == WaitCount)
        exit(5);
    Finish(i, STATUS_SUCCESS, 1);
    RtlAcquireSRWLockExclusive(Lock);
    return STATUS_SUCCESS;
}

static HIORING NewRing(IORING_VERSION Version, UINT32 Submissions)
{
    IORING_CREATE_FLAGS Flags = { 0 };
    HIORING Ring = NULL;

    CallCount = WaitCount = EventSets = 0;
    HOST_CHECK(CreateIoRing(Version, Flags, Submissions, 0, &Ring) == S_OK);
    return Ring;
}

static IORING_HANDLE_REF File(HANDLE Handle)
{
    IORING_HANDLE_REF Reference = { IORING_REF_RAW };

    Reference.Handle.Handle = Handle;
    return Reference;
}

static IORING_HANDLE_REF FileIndex(UINT32 Index)
{
    IORING_HANDLE_REF Reference = { IORING_REF_REGISTERED };

    Reference.Handle.Index = Index;
    return Reference;
}

static IORING_BUFFER_REF BufferIndex(UINT32 Index, UINT32 Offset)
{
    IORING_BUFFER_REF Reference = { IORING_REF_REGISTERED };

    Reference.Buffer.IndexAndOffset.BufferIndex = Index;
    Reference.Buffer.IndexAndOffset.Offset = Offset;
    return Reference;
}

static IORING_BUFFER_REF Memory(void *Address)
{
    IORING_BUFFER_REF Reference = { IORING_REF_RAW };

    Reference.Buffer.Address = Address;
    return Reference;
}

static BOOL Pop(HIORING Ring, UINT_PTR UserData, HRESULT Code, ULONG_PTR Information)
{
    IORING_CQE Entry;

    return PopIoRingCompletion(Ring, &Entry) == S_OK && Entry.UserData == UserData && Entry.ResultCode == Code &&
           Entry.Information == Information;
}

static HRESULT Read(HIORING Ring, HANDLE Handle, UINT_PTR UserData, IORING_SQE_FLAGS Flags)
{
    static char Data[16];

    return BuildIoRingReadFile(Ring, File(Handle), Memory(Data), 16, 32, UserData, Flags);
}

static void TestDrain(void)
{
    HIORING Ring = NewRing(IORING_VERSION_3, 8);
    IORING_CQE Entry;
    UINT32 Submitted;

    HOST_CHECK(SetIoRingCompletionEvent(Ring, FILE_B) == S_OK);
    HOST_CHECK(Read(Ring, PENDING_FILE, 1, 0) == S_OK);
    HOST_CHECK(Read(Ring, PENDING_FILE, 2, 0) == S_OK);
    HOST_CHECK(Read(Ring, FILE_A, 3, IOSQE_FLAGS_DRAIN_PRECEDING_OPS) == S_OK);
    HOST_CHECK(Read(Ring, FILE_A, 4, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, &Submitted) == S_OK && Submitted == 4);
    HOST_CHECK(CallCount == 2);
    HOST_CHECK(PopIoRingCompletion(Ring, &Entry) == S_FALSE);
    HOST_CHECK(SubmitIoRing(Ring, 5, 0, NULL) == E_INVALIDARG);
    HOST_CHECK(SubmitIoRing(Ring, 1, 10, &Submitted) == HRESULT_FROM_WIN32(ERROR_TIMEOUT) && Submitted == 0);
    Finish(1, STATUS_SUCCESS, 7);
    HOST_CHECK(CallCount == 2 && EventSets == 1);
    Finish(0, STATUS_CANCELLED, 9);
    HOST_CHECK(CallCount == 4 && EventSets == 1);
    HOST_CHECK(Pop(Ring, 2, S_OK, 7));
    HOST_CHECK(Pop(Ring, 1, HRESULT_FROM_WIN32(ERROR_OPERATION_ABORTED), 0));
    HOST_CHECK(Pop(Ring, 3, S_OK, 16));
    HOST_CHECK(Pop(Ring, 4, S_OK, 16));
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
}

static void TestWait(void)
{
    HIORING Ring = NewRing(IORING_VERSION_1, 4);

    CompleteOnSleep = TRUE;
    HOST_CHECK(Read(Ring, PENDING_FILE, 1, 0) == S_OK);
    HOST_CHECK(Read(Ring, PENDING_FILE, 2, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 2, INFINITE, NULL) == S_OK);
    HOST_CHECK(Pop(Ring, 1, S_OK, 1) && Pop(Ring, 2, S_OK, 1));
    CompleteOnSleep = FALSE;

    /* A part of a message: the warning and the bytes both arrive */
    HOST_CHECK(Read(Ring, PENDING_FILE, 4, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    Finish(WaitCount - 1, STATUS_BUFFER_OVERFLOW, 16);
    HOST_CHECK(Pop(Ring, 4, HRESULT_FROM_WIN32(ERROR_MORE_DATA), 16));
    FailWait = TRUE;
    HOST_CHECK(Read(Ring, PENDING_FILE, 3, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 1, INFINITE, NULL) == S_OK);
    HOST_CHECK(Pop(Ring, 3, S_OK, 16));
    FailWait = FALSE;
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
}

static void TestLimits(void)
{
    HIORING Ring = NewRing(IORING_VERSION_3, 2);
    IORING_CREATE_FLAGS Flags = { 0 };
    IORING_INFO Info;
    HIORING Other;
    ULONG i;

    HOST_CHECK(GetIoRingInfo(Ring, &Info) == S_OK && Info.SubmissionQueueSize == 2 && Info.CompletionQueueSize == 4);
    for (i = 0; i < 4; i++)
    {
        HOST_CHECK(Read(Ring, FILE_A, i, 0) == S_OK);
        HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    }
    HOST_CHECK(Read(Ring, FILE_A, 4, 0) == S_OK);
    HOST_CHECK(Read(Ring, FILE_A, 5, 0) == S_OK);
    HOST_CHECK(Read(Ring, FILE_A, 6, 0) == IORING_E_SUBMISSION_QUEUE_FULL);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == IORING_E_COMPLETION_QUEUE_TOO_FULL);
    HOST_CHECK(Pop(Ring, 0, S_OK, 16) && Pop(Ring, 1, S_OK, 16));
    FailAllocation = TRUE;
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == E_OUTOFMEMORY);
    FailAllocation = FALSE;
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    for (i = 2; i < 6; i++)
        HOST_CHECK(Pop(Ring, i, S_OK, 16));
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
    HOST_CHECK(CloseIoRing(Ring) == E_HANDLE && SubmitIoRing(Ring, 0, 0, NULL) == E_HANDLE);

    HOST_CHECK(CreateIoRing(IORING_VERSION_3, Flags, 0x10001, 0, &Other) == IORING_E_SUBMISSION_QUEUE_TOO_BIG);
    HOST_CHECK(CreateIoRing(IORING_VERSION_3, Flags, 1, 0x20001, &Other) == IORING_E_COMPLETION_QUEUE_TOO_BIG);
    HOST_CHECK(CreateIoRing((IORING_VERSION)4, Flags, 1, 1, &Other) == IORING_E_VERSION_NOT_SUPPORTED);
}

static void TestRegistration(void)
{
    HANDLE Handles[3] = { FILE_A, INVALID_HANDLE_VALUE, PENDING_FILE }, Bad[2] = { FILE_B, NULL };
    HIORING Ring = NewRing(IORING_VERSION_3, 16);
    IORING_BUFFER_INFO Buffer;
    char Data[64];

    Buffer.Address = Data;
    Buffer.Length = 64;
    HOST_CHECK(BuildIoRingRegisterFileHandles(Ring, 3, Handles, 1) == S_OK);
    HOST_CHECK(BuildIoRingRegisterBuffers(Ring, 1, &Buffer, 2) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(0), BufferIndex(0, 48), 16, 5, 3, 0) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(0), BufferIndex(0, 49), 16, 5, 4, 0) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(0), BufferIndex(0, 0xFFFFFFF8), 16, 5, 5, 0) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(1), BufferIndex(0, 0), 16, 5, 6, 0) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(3), BufferIndex(0, 0), 16, 5, 7, 0) == S_OK);
    HOST_CHECK(BuildIoRingReadFile(Ring, FileIndex(2), BufferIndex(0, 0), 16, 5, 8, 0) == S_OK);
    HOST_CHECK(BuildIoRingRegisterFileHandles(Ring, 2, Bad, 9) == S_OK);
    HOST_CHECK(BuildIoRingRegisterFileHandles(Ring, 0, NULL, 10) == S_OK);
    HOST_CHECK(BuildIoRingFlushFile(Ring, FileIndex(0), FILE_FLUSH_DATA, 11, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    HOST_CHECK(CallCount == 2 && Calls[0].Buffer == Data + 48 && Calls[0].Offset == 5 && Calls[1].File == PENDING_FILE);
    HOST_CHECK(Pop(Ring, 1, S_OK, 0) && Pop(Ring, 2, S_OK, 0) && Pop(Ring, 3, S_OK, 16));
    HOST_CHECK(Pop(Ring, 4, HRESULT_FROM_WIN32(ERROR_INVALID_PARAMETER), 0));
    HOST_CHECK(Pop(Ring, 5, HRESULT_FROM_WIN32(ERROR_INVALID_PARAMETER), 0));
    HOST_CHECK(Pop(Ring, 6, HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE), 0));
    HOST_CHECK(Pop(Ring, 7, HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE), 0));
    HOST_CHECK(Pop(Ring, 9, HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE), 0) && Pop(Ring, 10, S_OK, 0));
    HOST_CHECK(Pop(Ring, 11, HRESULT_FROM_WIN32(ERROR_INVALID_HANDLE), 0));
    HOST_CHECK(OpenHandles == 3);
    Finish(0, STATUS_SUCCESS, 16);
    HOST_CHECK(OpenHandles == 0);
    HOST_CHECK(Pop(Ring, 8, S_OK, 16));
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
}

static void TestCancelAndClose(void)
{
    HIORING Ring = NewRing(IORING_VERSION_3, 8);

    HOST_CHECK(Read(Ring, PENDING_FILE, 1, 0) == S_OK);
    HOST_CHECK(BuildIoRingCancelRequest(Ring, File(PENDING_FILE), 5, 2) == S_OK);
    HOST_CHECK(BuildIoRingCancelRequest(Ring, File(FILE_A), 1, 3) == S_OK);
    HOST_CHECK(BuildIoRingCancelRequest(Ring, File(PENDING_FILE), 1, 4) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    HOST_CHECK(Pop(Ring, 2, HRESULT_FROM_WIN32(ERROR_NOT_FOUND), 0));
    HOST_CHECK(Pop(Ring, 3, HRESULT_FROM_WIN32(ERROR_NOT_FOUND), 0));
    HOST_CHECK(Pop(Ring, 4, S_OK, 0));
    HOST_CHECK(((PIORING_OPERATION)Waits[0].Context)->IoStatus.Status == STATUS_CANCELLED);
    HOST_CHECK(Read(Ring, FILE_A, 5, IOSQE_FLAGS_DRAIN_PRECEDING_OPS) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 0, 0, NULL) == S_OK);
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
    HOST_CHECK(Allocations != 0);
    Finish(0, STATUS_CANCELLED, 0);
    HOST_CHECK(CallCount == 1);
}

static void TestVersions(void)
{
    FILE_SEGMENT_ELEMENT Segments[2] = { { 0 } };
    HIORING Ring = NewRing(IORING_VERSION_2, 8);
    char Data[8];

    HOST_CHECK(IsIoRingOpSupported(Ring, IORING_OP_CANCEL) && !IsIoRingOpSupported(Ring, IORING_OP_FLUSH));
    HOST_CHECK(FAILED(BuildIoRingWriteFile(Ring, File(FILE_A), Memory(Data), 8, 0, 0, 1, 0)));
    HOST_CHECK(CloseIoRing(Ring) == S_OK);

    Ring = NewRing(IORING_VERSION_4, 8);
    HOST_CHECK(BuildIoRingWriteFile(Ring, File(FILE_A), Memory(Data), 8, 0, FILE_WRITE_FLAGS_WRITE_THROUGH, 1, 0) == S_OK);
    HOST_CHECK(BuildIoRingWriteFile(Ring, File(FILE_A), Memory(Data), 8, 0, 2, 1, 0) == E_INVALIDARG);
    HOST_CHECK(BuildIoRingFlushFile(Ring, File(FILE_A), FILE_FLUSH_NO_SYNC, 2, 0) == S_OK);
    HOST_CHECK(BuildIoRingFlushFile(Ring, File(FILE_A), 4, 2, 0) == E_INVALIDARG);
    HOST_CHECK(BuildIoRingReadFileScatter(Ring, File(FILE_A), 1, Segments, 4097, 0, 3, 0) == E_INVALIDARG);
    HOST_CHECK(BuildIoRingReadFileScatter(Ring, File(FILE_A), 2, Segments, 8192, 0, 3, 0) == S_OK);
    HOST_CHECK(BuildIoRingWriteFileGather(Ring, File(FILE_A), 2, Segments, 8192, 0, 0, 4, 0) == S_OK);
    HOST_CHECK(SubmitIoRing(Ring, 4, 0, NULL) == S_OK);
    HOST_CHECK(CallCount == 5 && Calls[0].Kind == 'W' && Calls[1].Kind == 'F' && Calls[2].Kind == 'F' &&
          Calls[3].Kind == 'S' && Calls[4].Kind == 'G' && FlushFlags == FLUSH_FLAGS_NO_SYNC);
    HOST_CHECK(Pop(Ring, 1, S_OK, 8) && Pop(Ring, 2, S_OK, 0) && Pop(Ring, 3, S_OK, 8192) && Pop(Ring, 4, S_OK, 8192));
    HOST_CHECK(CloseIoRing(Ring) == S_OK);
}

int main(void)
{
    TestDrain();
    TestWait();
    TestLimits();
    TestRegistration();
    TestCancelAndClose();
    TestVersions();
    HOST_CHECK(Allocations == 0 && OpenHandles == 0 && Locks == 0);
    return HOST_CHECK_DONE();
}
