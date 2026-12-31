/*
 * PROJECT:     LiberNT WinSock 2 API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Notification when a protocol or name space provider is installed or removed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ws2_32.h>
#include <ndk/cmfuncs.h>
#include <ndk/kefuncs.h>

#define NDEBUG
#include <debug.h>

/*
 * The handle of the program is the Winsock registry key. The registry reports every change below it, but only a
 * new serial number of a catalog completes a request. The watch belongs to the handle and outlives a request.
 */
typedef struct _WS_CHANGE_HANDLE
{
    LIST_ENTRY Link;
    HANDLE Handle;
    DWORD Serials[2];
    HANDLE Event;
    HANDLE Wait;
    IO_STATUS_BLOCK IoStatus;
    BOOLEAN Armed;
    LIST_ENTRY Requests;
} WS_CHANGE_HANDLE, *PWS_CHANGE_HANDLE;

typedef struct _WS_CHANGE_REQUEST
{
    LIST_ENTRY Link;
    LPWSAOVERLAPPED Overlapped;
    LPWSAOVERLAPPED_COMPLETION_ROUTINE Routine;
    HANDLE Thread;
    /* A request without an overlapped structure lives on the stack of the waiting thread */
    HANDLE Event;
    INT ErrorCode;
} WS_CHANGE_REQUEST, *PWS_CHANGE_REQUEST;

static RTL_SRWLOCK WsChangeLock = RTL_SRWLOCK_INIT;
static LIST_ENTRY WsChangeHandles = {&WsChangeHandles, &WsChangeHandles};

static VOID CALLBACK WsChangeWake(IN PVOID Context, IN BOOLEAN TimedOut);

static
PWS_CHANGE_HANDLE
WsFindChangeHandle(IN HANDLE Handle)
{
    PWS_CHANGE_HANDLE Change;
    PLIST_ENTRY Entry;

    for (Entry = WsChangeHandles.Flink; Entry != &WsChangeHandles; Entry = Entry->Flink)
    {
        Change = CONTAINING_RECORD(Entry, WS_CHANGE_HANDLE, Link);
        if (Change->Handle == Handle)
            return Change;
    }
    return NULL;
}

/* Fails when the handle was closed */
static
BOOLEAN
WsReadSerials(IN HKEY RootKey,
              OUT PDWORD Serials)
{
    static const PCWSTR Catalogs[] = {L"Protocol_Catalog9", L"NameSpace_Catalog5"};
    static const PCWSTR Current[] = {L"Current_Protocol_Catalog", L"Current_NameSpace_Catalog"};
    WCHAR Name[64];
    DWORD Size, i;
    LSTATUS Status;

    for (i = 0; i < ARRAYSIZE(Catalogs); i++)
    {
        Size = sizeof(Name);
        Status = RegGetValueW(RootKey, NULL, Current[i], RRF_RT_REG_SZ, NULL, Name, &Size);
        if (Status == ERROR_INVALID_HANDLE)
            return FALSE;
        Size = sizeof(Serials[i]);
        Status = RegGetValueW(RootKey, Status == ERROR_SUCCESS ? Name : Catalogs[i], L"Serial_Access_Num",
                              RRF_RT_REG_DWORD, NULL, &Serials[i], &Size);
        if (Status == ERROR_INVALID_HANDLE)
            return FALSE;
        if (Status != ERROR_SUCCESS)
            Serials[i] = 0;
    }
    return TRUE;
}

static
VOID
WsFreeChangeHandle(IN PWS_CHANGE_HANDLE Change)
{
    ASSERT(!Change->Armed);
    ASSERT(IsListEmpty(&Change->Requests));

    RemoveEntryList(&Change->Link);
    if (Change->Wait)
        UnregisterWaitEx(Change->Wait, NULL);
    CloseHandle(Change->Event);
    HeapFree(WsSockHeap, 0, Change);
}

/* The lock is held. After success WsChangeWake runs at the next change below the key, or when the handle is closed. */
static
INT
WsArmChangeHandle(IN PWS_CHANGE_HANDLE Change)
{
    NTSTATUS Status;

    if (!Change->Armed)
    {
        Status = NtNotifyChangeKey(Change->Handle,
                                   Change->Event,
                                   NULL,
                                   NULL,
                                   &Change->IoStatus,
                                   REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_THREAD_AGNOSTIC,
                                   TRUE,
                                   NULL,
                                   0,
                                   TRUE);
        if (Status == STATUS_INVALID_HANDLE || Status == STATUS_OBJECT_TYPE_MISMATCH)
            return WSA_INVALID_HANDLE;
        if (!NT_SUCCESS(Status))
            return RtlNtStatusToDosError(Status);
        Change->Armed = TRUE;
    }

    if (!Change->Wait &&
        !RegisterWaitForSingleObject(&Change->Wait, Change->Event, WsChangeWake, Change, INFINITE, WT_EXECUTEONLYONCE))
    {
        Change->Wait = NULL;
        return WSA_NOT_ENOUGH_MEMORY;
    }
    return ERROR_SUCCESS;
}

static
VOID
NTAPI
WsChangeApc(IN PVOID Context,
            IN PVOID Overlapped,
            IN PVOID ErrorCode)
{
    LPWSAOVERLAPPED_COMPLETION_ROUTINE Routine = Context;

    Routine(PtrToUlong(ErrorCode), 0, Overlapped, 0);
}

static
INT
WsCompleteChange(IN LPWSAOVERLAPPED Overlapped,
                 IN LPWSAOVERLAPPED_COMPLETION_ROUTINE Routine OPTIONAL,
                 IN HANDLE Thread,
                 IN INT ErrorCode)
{
    HANDLE Event = Overlapped->hEvent;

    Overlapped->InternalHigh = 0;
    /* The program can free the structure as soon as it sees the final status */
    InterlockedExchangePointer((PVOID *)&Overlapped->Internal,
                               (PVOID)(ULONG_PTR)(ErrorCode == ERROR_SUCCESS ? STATUS_SUCCESS : STATUS_CANCELLED));
    if (Routine)
    {
        /* TODO: a registry key cannot report to a completion port */
        if (!NT_SUCCESS(NtQueueApcThread(Thread, (PVOID)WsChangeApc, Routine, Overlapped, UlongToPtr(ErrorCode))))
            return WSA_NOT_ENOUGH_MEMORY;
    }
    else if (Event)
    {
        SetEvent(Event);
    }
    return ERROR_SUCCESS;
}

/* The lock is held */
static
VOID
WsCompleteRequests(IN PWS_CHANGE_HANDLE Change,
                   IN INT ErrorCode)
{
    PWS_CHANGE_REQUEST Request;

    while (!IsListEmpty(&Change->Requests))
    {
        Request = CONTAINING_RECORD(RemoveHeadList(&Change->Requests), WS_CHANGE_REQUEST, Link);
        if (!Request->Overlapped)
        {
            Request->ErrorCode = ErrorCode;
            SetEvent(Request->Event);
            continue;
        }
        WsCompleteChange(Request->Overlapped, Request->Routine, Request->Thread, ErrorCode);
        if (Request->Thread)
            CloseHandle(Request->Thread);
        HeapFree(WsSockHeap, 0, Request);
    }
}

/* The lock is held. Returns TRUE when a provider was installed, removed or changed since the last report. */
static
BOOLEAN
WsCatalogsChanged(IN PWS_CHANGE_HANDLE Change,
                  IN const DWORD *Serials)
{
    if (RtlEqualMemory(Serials, Change->Serials, sizeof(Change->Serials)))
        return FALSE;
    RtlCopyMemory(Change->Serials, Serials, sizeof(Change->Serials));
    return TRUE;
}

static
VOID
CALLBACK
WsChangeWake(IN PVOID Context,
             IN BOOLEAN TimedOut)
{
    PWS_CHANGE_HANDLE Change = Context;
    DWORD Serials[2];

    RtlAcquireSRWLockExclusive(&WsChangeLock);
    Change->Armed = FALSE;
    UnregisterWaitEx(Change->Wait, NULL);
    Change->Wait = NULL;

    /* Watch again before the serials are read, so that no change is missed */
    if (!Change->Handle || WsArmChangeHandle(Change) != ERROR_SUCCESS || !WsReadSerials(Change->Handle, Serials))
    {
        WsCompleteRequests(Change, WSA_OPERATION_ABORTED);
        if (Change->Armed)
            Change->Handle = NULL;
        else
            WsFreeChangeHandle(Change);
    }
    else if (!IsListEmpty(&Change->Requests) && WsCatalogsChanged(Change, Serials))
    {
        WsCompleteRequests(Change, ERROR_SUCCESS);
    }
    RtlReleaseSRWLockExclusive(&WsChangeLock);
}

static
INT
WsCreateChangeHandle(OUT LPHANDLE Handle)
{
    PWS_CHANGE_HANDLE Change, Old;
    HMODULE Module;
    HKEY Key = WsOpenRegistryRoot();

    if (!Key)
        return WSAENETDOWN;

    /* The thread pool calls this module for as long as the program keeps the handle */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                            (PCWSTR)WsChangeWake, &Module))
    {
        RegCloseKey(Key);
        return WSASYSCALLFAILURE;
    }

    Change = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, sizeof(*Change));
    if (Change)
        Change->Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!Change || !Change->Event)
    {
        if (Change)
            HeapFree(WsSockHeap, 0, Change);
        RegCloseKey(Key);
        return WSA_NOT_ENOUGH_MEMORY;
    }
    Change->Handle = Key;
    InitializeListHead(&Change->Requests);
    WsReadSerials(Key, Change->Serials);

    RtlAcquireSRWLockExclusive(&WsChangeLock);
    /* The program closes the handle itself, so an old entry can have the same value. */
    Old = WsFindChangeHandle(Key);
    if (Old)
    {
        Old->Handle = NULL;
        if (!Old->Armed)
            WsFreeChangeHandle(Old);
    }
    InsertTailList(&WsChangeHandles, &Change->Link);
    RtlReleaseSRWLockExclusive(&WsChangeLock);

    *Handle = Key;
    return ERROR_SUCCESS;
}

/*
 * @implemented
 */
INT
WSAAPI
WSAProviderConfigChange(IN OUT LPHANDLE lpNotificationHandle,
                        IN LPWSAOVERLAPPED lpOverlapped,
                        IN LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine)
{
    WS_CHANGE_REQUEST Waiting = {{NULL}};
    PWS_CHANGE_REQUEST Request = &Waiting;
    PWS_CHANGE_HANDLE Change;
    DWORD Serials[2];
    INT ErrorCode;

    DPRINT("WSAProviderConfigChange: %p\n", lpNotificationHandle);

    if ((ErrorCode = WsSlowProlog()) != ERROR_SUCCESS)
        goto Exit;
    if (!lpNotificationHandle)
    {
        ErrorCode = WSAEFAULT;
        goto Exit;
    }
    if (!*lpNotificationHandle)
    {
        ErrorCode = WsCreateChangeHandle(lpNotificationHandle);
        goto Exit;
    }

    /* Everything that can fail comes before the request is visible to the thread pool */
    ErrorCode = WSA_NOT_ENOUGH_MEMORY;
    if (lpOverlapped)
    {
        Request = HeapAlloc(WsSockHeap, HEAP_ZERO_MEMORY, sizeof(*Request));
        if (!Request)
            goto Exit;
        Request->Overlapped = lpOverlapped;
        Request->Routine = lpCompletionRoutine;
        if (lpCompletionRoutine &&
            !DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &Request->Thread,
                             THREAD_SET_CONTEXT, FALSE, 0))
        {
            Request->Thread = NULL;
            goto Cleanup;
        }
    }
    else
    {
        Request->Event = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (!Request->Event)
            goto Exit;
    }

    RtlAcquireSRWLockExclusive(&WsChangeLock);
    Change = WsFindChangeHandle(*lpNotificationHandle);
    ErrorCode = Change ? WsArmChangeHandle(Change) : WSA_INVALID_HANDLE;
    if (ErrorCode == ERROR_SUCCESS && !WsReadSerials(Change->Handle, Serials))
        ErrorCode = WSA_INVALID_HANDLE;
    if (ErrorCode != ERROR_SUCCESS)
    {
        RtlReleaseSRWLockExclusive(&WsChangeLock);
        goto Cleanup;
    }
    if (WsCatalogsChanged(Change, Serials))
    {
        /* Something changed since the last report */
        WsCompleteRequests(Change, ERROR_SUCCESS);
        RtlReleaseSRWLockExclusive(&WsChangeLock);
        if (lpOverlapped)
            ErrorCode = WsCompleteChange(lpOverlapped, lpCompletionRoutine, Request->Thread, ERROR_SUCCESS);
        goto Cleanup;
    }
    if (lpOverlapped)
        lpOverlapped->Internal = (ULONG_PTR)STATUS_PENDING;
    InsertTailList(&Change->Requests, &Request->Link);
    RtlReleaseSRWLockExclusive(&WsChangeLock);

    if (lpOverlapped)
    {
        ErrorCode = WSA_IO_PENDING;
        goto Exit;
    }
    WaitForSingleObject(Request->Event, INFINITE);
    ErrorCode = Request->ErrorCode;

Cleanup:
    if (Request->Thread)
        CloseHandle(Request->Thread);
    if (Request->Event)
        CloseHandle(Request->Event);
    if (Request != &Waiting)
        HeapFree(WsSockHeap, 0, Request);

Exit:
    if (ErrorCode == ERROR_SUCCESS)
        return ERROR_SUCCESS;
    SetLastError(ErrorCode);
    return SOCKET_ERROR;
}
