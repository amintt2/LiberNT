/*
 * PROJECT:     LiberNT EventLog Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tell clients about new events in a log
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "eventlog.h"

#define NDEBUG
#include <debug.h>

typedef struct _CHANGE_WATCH
{
    LIST_ENTRY Entry;
    PLOGHANDLE LogHandle;
    PLOGFILE LogFile;
    HANDLE Event;
} CHANGE_WATCH, *PCHANGE_WATCH;

/* Events are written before the RPC thread starts, so nothing here may need a set-up call */
static SRWLOCK WatchLock = SRWLOCK_INIT;
static LIST_ENTRY WatchList = {&WatchList, &WatchList};

/* The process is opened as the client, who could otherwise name the handle of somebody else */
static
NTSTATUS
CopyClientEvent(
    _In_ ULONG ProcessId,
    _In_ ULONG ClientEvent,
    _Out_ PHANDLE Event)
{
    HANDLE Process;
    DWORD Error = ERROR_SUCCESS;

    if (RpcImpersonateClient(NULL) != RPC_S_OK)
        return STATUS_ACCESS_DENIED;
    Process = OpenProcess(PROCESS_DUP_HANDLE, FALSE, ProcessId);
    RpcRevertToSelf();
    if (Process == NULL)
        return STATUS_ACCESS_DENIED;

    if (!DuplicateHandle(Process, UlongToHandle(ClientEvent), GetCurrentProcess(), Event, EVENT_MODIFY_STATE, FALSE, 0))
        Error = GetLastError();
    CloseHandle(Process);
    if (Error == ERROR_SUCCESS)
        return STATUS_SUCCESS;
    return Error == ERROR_ACCESS_DENIED ? STATUS_ACCESS_DENIED : STATUS_INVALID_HANDLE;
}

NTSTATUS
WatchLogFile(
    _In_ PLOGHANDLE LogHandle,
    _In_ ULONG ProcessId,
    _In_ ULONG ClientEvent)
{
    PCHANGE_WATCH Watch;
    NTSTATUS Status;

    Watch = HeapAlloc(GetProcessHeap(), 0, sizeof(*Watch));
    if (Watch == NULL)
        return STATUS_NO_MEMORY;
    Status = CopyClientEvent(ProcessId, ClientEvent, &Watch->Event);
    if (!NT_SUCCESS(Status))
    {
        HeapFree(GetProcessHeap(), 0, Watch);
        return Status;
    }

    Watch->LogHandle = LogHandle;
    Watch->LogFile = LogHandle->LogFile;
    AcquireSRWLockExclusive(&WatchLock);
    InsertTailList(&WatchList, &Watch->Entry);
    ReleaseSRWLockExclusive(&WatchLock);
    return STATUS_SUCCESS;
}

VOID
UnwatchLogFile(
    _In_ PLOGHANDLE LogHandle)
{
    PLIST_ENTRY Entry, Next;
    PCHANGE_WATCH Watch;

    AcquireSRWLockExclusive(&WatchLock);
    for (Entry = WatchList.Flink; Entry != &WatchList; Entry = Next)
    {
        Next = Entry->Flink;
        Watch = CONTAINING_RECORD(Entry, CHANGE_WATCH, Entry);
        if (Watch->LogHandle != LogHandle)
            continue;
        RemoveEntryList(Entry);
        CloseHandle(Watch->Event);
        HeapFree(GetProcessHeap(), 0, Watch);
    }
    ReleaseSRWLockExclusive(&WatchLock);
}

VOID
SignalLogChange(
    _In_ PLOGFILE LogFile)
{
    PLIST_ENTRY Entry;
    PCHANGE_WATCH Watch;

    AcquireSRWLockShared(&WatchLock);
    for (Entry = WatchList.Flink; Entry != &WatchList; Entry = Entry->Flink)
    {
        Watch = CONTAINING_RECORD(Entry, CHANGE_WATCH, Entry);
        if (Watch->LogFile == LogFile)
            PulseEvent(Watch->Event);
    }
    ReleaseSRWLockShared(&WatchLock);
}
