/*
 * PROJECT:     LiberNT Windows Event Log API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Deliver new events to callbacks and signal waiting readers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <wchar.h>
#include "wevtapi_private.h"

#define NDEBUG
#include <libernt/debug.h>

/* The notice of a change can be missed between two waits, so a slow look at the logs backs it up */
#define WATCHED_INTERVAL   5000
#define UNWATCHED_INTERVAL 1000

#define SUBSCRIBE_VALID_FLAGS (EvtSubscribeOriginMask | EvtSubscribeTolerateQueryErrors | EvtSubscribeStrict)

struct _SUBSCRIPTION
{
    HANDLE Stop;
    HANDLE Change;
    HANDLE Signal;
    HANDLE Thread;
    DWORD ThreadId;
    EVT_SUBSCRIBE_CALLBACK Callback;
    PVOID Context;
    BOOL Strict;
};

BOOL
CanReadSubscription(
    _In_ const SUBSCRIPTION *Subscription)
{
    return Subscription->Callback == NULL;
}

VOID
StopSubscription(
    _In_ PSUBSCRIPTION Subscription)
{
    SetEvent(Subscription->Stop);
    /* A callback may close its own subscription and must not wait for itself */
    if (Subscription->Thread != NULL && GetCurrentThreadId() != Subscription->ThreadId)
        WaitForSingleObject(Subscription->Thread, INFINITE);
}

VOID
FreeSubscription(
    _In_opt_ PSUBSCRIPTION Subscription)
{
    if (Subscription == NULL)
        return;
    if (Subscription->Thread != NULL)
        CloseHandle(Subscription->Thread);
    if (Subscription->Signal != NULL)
        CloseHandle(Subscription->Signal);
    if (Subscription->Change != NULL)
        CloseHandle(Subscription->Change);
    if (Subscription->Stop != NULL)
        CloseHandle(Subscription->Stop);
    HeapFree(GetProcessHeap(), 0, Subscription);
}

static VOID
ReportError(const SUBSCRIPTION *Subscription, DWORD Error)
{
    Subscription->Callback(EvtSubscribeActionError, Subscription->Context, (EVT_HANDLE)(ULONG_PTR)Error);
}

static BOOL
IsStopped(const SUBSCRIPTION *Subscription)
{
    return WaitForSingleObject(Subscription->Stop, 0) == WAIT_OBJECT_0;
}

static VOID
PushEvents(struct channel_handle *Channel)
{
    const SUBSCRIPTION *Subscription = Channel->subscription;
    EVT_HANDLE Event;
    DWORD Error;

    while (!IsStopped(Subscription))
    {
        Error = next_event(Channel, &Event);
        if (Error == ERROR_NO_MORE_ITEMS || Error == ERROR_CANCELLED)
            return;
        if (Error != ERROR_SUCCESS)
        {
            ReportError(Subscription, Error);
            return;
        }
        Subscription->Callback(EvtSubscribeActionDeliver, Subscription->Context, Event);
        EvtClose(Event);
    }
}

static DWORD WINAPI
SubscriptionThread(LPVOID Parameter)
{
    struct channel_handle *Channel = Parameter;
    PSUBSCRIPTION Subscription = Channel->subscription;
    const HANDLE Waits[2] = {Subscription->Stop, Subscription->Change};
    const DWORD Interval = WatchEventQuery(Channel->query, Subscription->Change) ? WATCHED_INTERVAL
                                                                                : UNWATCHED_INTERVAL;
    BOOL Changed, Stale, Unread = TRUE;
    HMODULE Module;

    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)SubscriptionThread, &Module);
    do
    {
        UpdateEventQuery(Channel->query, &Changed, &Stale);
        if (Stale && Subscription->Strict && Subscription->Callback != NULL)
            ReportError(Subscription, ERROR_EVT_QUERY_RESULT_STALE);
        if (Changed || Unread)
        {
            if (Subscription->Callback != NULL)
            {
                PushEvents(Channel);
                Unread = FALSE;
            }
            else
            {
                Unread = HasQueryEvent(Channel->query);
                if (Unread)
                    SetEvent(Subscription->Signal);
            }
        }
    } while (WaitForMultipleObjects(ARRAYSIZE(Waits), Waits, FALSE, Interval) != WAIT_OBJECT_0);

    release_channel(Channel);
    FreeLibraryAndExitThread(Module, 0);
}

static DWORD
CreateSubscription(HANDLE Signal, EVT_SUBSCRIBE_CALLBACK Callback, PVOID Context, DWORD Flags,
                   PSUBSCRIPTION *Subscription)
{
    PSUBSCRIPTION New;
    DWORD Error;

    *Subscription = NULL;
    New = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*New));
    if (New == NULL)
        return ERROR_OUTOFMEMORY;
    New->Callback = Callback;
    New->Context = Context;
    New->Strict = (Flags & EvtSubscribeStrict) != 0;
    New->Stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    New->Change = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (New->Stop == NULL || New->Change == NULL ||
        (Signal != NULL && !DuplicateHandle(GetCurrentProcess(), Signal, GetCurrentProcess(), &New->Signal,
                                            EVENT_MODIFY_STATE, FALSE, 0)))
    {
        Error = GetLastError();
        FreeSubscription(New);
        return Error;
    }
    *Subscription = New;
    return ERROR_SUCCESS;
}

static DWORD
StartThread(struct channel_handle *Channel)
{
    PSUBSCRIPTION Subscription = Channel->subscription;
    HMODULE Module;
    DWORD Error;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)SubscriptionThread, &Module))
        return GetLastError();
    InterlockedIncrement(&Channel->refs);
    Subscription->Thread = CreateThread(NULL, 0, SubscriptionThread, Channel, CREATE_SUSPENDED,
                                        &Subscription->ThreadId);
    if (Subscription->Thread != NULL)
        return ERROR_SUCCESS;
    Error = GetLastError();
    InterlockedDecrement(&Channel->refs);
    FreeLibrary(Module);
    return Error;
}

static DWORD
OpenSubscription(struct channel_handle *Channel, PCWSTR Path, PCWSTR Query, EVT_HANDLE Bookmark, DWORD Flags,
                 const CANCEL_POINT *Cancel)
{
    const DWORD Origin = Flags & EvtSubscribeOriginMask;
    DWORD QueryFlags = EvtQueryChannelPath | EvtQueryForwardDirection;
    struct channel_handle *Mark;
    PBOOKMARK Snapshot = NULL;
    DWORD Error;

    if (Flags & EvtSubscribeTolerateQueryErrors)
        QueryFlags |= EvtQueryTolerateQueryErrors;
    if (Origin == EvtSubscribeStartAfterBookmark)
    {
        Mark = acquire_channel(Bookmark, CHANNEL_BOOKMARK);
        if (Mark == NULL)
            return ERROR_INVALID_HANDLE;
        Snapshot = AcquireHandleBookmark(Mark);
        release_channel(Mark);
    }
    Error = collect_channels(&Channel->paths);
    if (Error == ERROR_SUCCESS)
        Error = OpenEventQuery(Channel->paths, Path, Query, QueryFlags, Cancel, &Channel->query);
    if (Error == ERROR_SUCCESS)
    {
        SetQueryCancel(Channel->query, Cancel);
        Error = StartEventQuery(Channel->query, Origin, Snapshot, (Flags & EvtSubscribeStrict) != 0);
        SetQueryCancel(Channel->query, NULL);
    }
    ReleaseBookmark(Snapshot);
    return Error;
}

EVT_HANDLE
WINAPI
EvtSubscribe(
    _In_opt_ EVT_HANDLE Session,
    _In_opt_ HANDLE SignalEvent,
    _In_opt_ LPCWSTR ChannelPath,
    _In_opt_ LPCWSTR Query,
    _In_opt_ EVT_HANDLE Bookmark,
    _In_opt_ PVOID Context,
    _In_opt_ EVT_SUBSCRIBE_CALLBACK Callback,
    _In_ DWORD Flags)
{
    const DWORD Origin = Flags & EvtSubscribeOriginMask;
    struct channel_handle *Channel;
    OPERATION Operation;
    EVT_HANDLE Handle;
    HANDLE Thread;
    DWORD Error;

    Error = CheckSession(Session);
    if (Error == ERROR_SUCCESS &&
        ((SignalEvent == NULL) == (Callback == NULL) || Origin == 0 || (Flags & ~SUBSCRIBE_VALID_FLAGS) != 0 ||
         (Bookmark != NULL) != (Origin == EvtSubscribeStartAfterBookmark)))
    {
        Error = ERROR_INVALID_PARAMETER;
    }
    if (Error != ERROR_SUCCESS)
    {
        SetLastError(Error);
        return NULL;
    }

    Channel = alloc_channel(CHANNEL_SUBSCRIPTION);
    if (Channel == NULL)
        return NULL;
    Channel->session = Session;
    Error = BeginOperation(Session, &Operation);
    if (Error == ERROR_SUCCESS)
    {
        Error = OpenSubscription(Channel, ChannelPath, Query, Bookmark, Flags, &Operation.Cancel);
        EndOperation(&Operation);
    }
    if (Error == ERROR_SUCCESS)
        Error = CreateSubscription(SignalEvent, Callback, Context, Flags, &Channel->subscription);
    if (Error == ERROR_SUCCESS)
        Error = StartThread(Channel);
    if (Error != ERROR_SUCCESS)
    {
        release_channel(Channel);
        SetLastError(Error);
        return NULL;
    }
    /* The thread waits until the handle is known, because a callback may close it at once */
    Thread = Channel->subscription->Thread;
    Handle = register_channel(Channel);
    ResumeThread(Thread);
    SetLastError(ERROR_SUCCESS);
    return Handle;
}
