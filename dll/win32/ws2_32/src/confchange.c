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

typedef struct _WS_CHANGE_HANDLE
{
    LIST_ENTRY Link;
    HANDLE Handle;
    DWORD Serials[2];
    BOOLEAN Watched;
} WS_CHANGE_HANDLE, *PWS_CHANGE_HANDLE;

static RTL_SRWLOCK WsChangeLock = RTL_SRWLOCK_INIT;
static LIST_ENTRY WsChangeHandles = {&WsChangeHandles, &WsChangeHandles};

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

static
VOID
WsReadSerials(IN HKEY RootKey,
              OUT PDWORD Serials)
{
    static const PCWSTR Catalogs[] = {L"Protocol_Catalog9", L"NameSpace_Catalog5"};
    DWORD Size, i;

    for (i = 0; i < ARRAYSIZE(Catalogs); i++)
    {
        Size = sizeof(Serials[i]);
        if (RegGetValueW(RootKey, Catalogs[i], L"Serial_Access_Num", RRF_RT_REG_DWORD, NULL, &Serials[i], &Size) != ERROR_SUCCESS)
            Serials[i] = 0;
    }
}

static
INT
WsCreateChangeHandle(OUT LPHANDLE Handle)
{
    PWS_CHANGE_HANDLE Change;
    HKEY Key = WsOpenRegistryRoot();

    if (!Key)
        return WSAENETDOWN;

    RtlAcquireSRWLockExclusive(&WsChangeLock);
    /* The program closes the handle itself, so an old entry can have the same value. */
    Change = WsFindChangeHandle(Key);
    if (!Change)
    {
        Change = HeapAlloc(WsSockHeap, 0, sizeof(*Change));
        if (Change)
            InsertTailList(&WsChangeHandles, &Change->Link);
    }
    if (Change)
    {
        Change->Handle = Key;
        Change->Watched = FALSE;
        WsReadSerials(Key, Change->Serials);
    }
    RtlReleaseSRWLockExclusive(&WsChangeLock);

    if (!Change)
    {
        RegCloseKey(Key);
        return WSA_NOT_ENOUGH_MEMORY;
    }
    *Handle = Key;
    return ERROR_SUCCESS;
}

static
VOID
NTAPI
WsChangeApc(IN PVOID Context,
            IN PIO_STATUS_BLOCK IoStatusBlock,
            IN ULONG Reserved)
{
    LPWSAOVERLAPPED_COMPLETION_ROUTINE Routine = Context;

    Routine(NT_SUCCESS(IoStatusBlock->Status) ? ERROR_SUCCESS : WSA_OPERATION_ABORTED, 0, (LPWSAOVERLAPPED)IoStatusBlock, 0);
}

static
INT
WsCompleteChange(IN LPWSAOVERLAPPED Overlapped OPTIONAL,
                 IN LPWSAOVERLAPPED_COMPLETION_ROUTINE Routine OPTIONAL)
{
    if (!Overlapped)
        return ERROR_SUCCESS;
    Overlapped->InternalHigh = 0;
    Overlapped->Internal = STATUS_SUCCESS;
    if (Routine)
    {
        if (!NT_SUCCESS(NtQueueApcThread(NtCurrentThread(), (PVOID)WsChangeApc, Routine, Overlapped, NULL)))
            return WSA_NOT_ENOUGH_MEMORY;
    }
    else if (Overlapped->hEvent)
    {
        SetEvent(Overlapped->hEvent);
    }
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
    IO_STATUS_BLOCK LocalStatus;
    PWS_CHANGE_HANDLE Change;
    BOOLEAN Changed = FALSE;
    DWORD Serials[2];
    NTSTATUS Status;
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

    RtlAcquireSRWLockExclusive(&WsChangeLock);
    Change = WsFindChangeHandle(*lpNotificationHandle);
    if (Change && !Change->Watched)
    {
        /* The registry only remembers changes after the first request on the key. */
        WsReadSerials(Change->Handle, Serials);
        Changed = !RtlEqualMemory(Serials, Change->Serials, sizeof(Serials));
        RtlCopyMemory(Change->Serials, Serials, sizeof(Serials));
        Change->Watched = !Changed;
    }
    RtlReleaseSRWLockExclusive(&WsChangeLock);
    if (!Change)
    {
        ErrorCode = WSA_INVALID_HANDLE;
        goto Exit;
    }
    if (Changed)
    {
        ErrorCode = WsCompleteChange(lpOverlapped, lpCompletionRoutine);
        goto Exit;
    }

    if (lpOverlapped)
        lpOverlapped->Internal = (ULONG_PTR)STATUS_PENDING;
    /* TODO: a registry key cannot report to a completion port */
    Status = NtNotifyChangeKey(*lpNotificationHandle,
                               lpOverlapped && !lpCompletionRoutine ? lpOverlapped->hEvent : NULL,
                               lpOverlapped && lpCompletionRoutine ? WsChangeApc : NULL,
                               lpCompletionRoutine,
                               lpOverlapped ? (PIO_STATUS_BLOCK)&lpOverlapped->Internal : &LocalStatus,
                               REG_NOTIFY_CHANGE_LAST_SET,
                               TRUE,
                               NULL,
                               0,
                               lpOverlapped != NULL);
    if (Status == STATUS_PENDING)
        ErrorCode = WSA_IO_PENDING;
    else if (Status == STATUS_INVALID_HANDLE || Status == STATUS_OBJECT_TYPE_MISMATCH)
        ErrorCode = WSA_INVALID_HANDLE;
    else if (!NT_SUCCESS(Status))
        ErrorCode = RtlNtStatusToDosError(Status);

Exit:
    if (ErrorCode == ERROR_SUCCESS)
        return ERROR_SUCCESS;
    SetLastError(ErrorCode);
    return SOCKET_ERROR;
}
