/*
 * PROJECT:     LiberNT Windows Event Log API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Read the events a query selects from all of its channels
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "bookmark.h"
#include "eventdoc.h"

struct channel_path
{
    struct channel_path *next;
    DWORD length;
    WCHAR name[1];
};

typedef struct _EVENT_QUERY EVENT_QUERY, *PEVENT_QUERY;

/* An operation ends when the count of its session is no longer the one it started with */
typedef struct _CANCEL_POINT
{
    const volatile LONG *Count;
    LONG Start;
} CANCEL_POINT, *PCANCEL_POINT;

BOOL
IsCancelled(
    _In_ const CANCEL_POINT *Point);

const struct channel_path *
FindChannel(
    _In_opt_ const struct channel_path *Channels,
    _In_ PCWSTR Name);

DWORD
OpenEventQuery(
    _In_opt_ const struct channel_path *Channels,
    _In_opt_ PCWSTR Path,
    _In_opt_ PCWSTR Text,
    _In_ DWORD Flags,
    _In_ const CANCEL_POINT *Cancel,
    _Outptr_ PEVENT_QUERY *Query);

/* Lets the session of an operation cancel the reads of the query, until it is called with NULL */
VOID
SetQueryCancel(
    _Inout_ PEVENT_QUERY Query,
    _In_opt_ const CANCEL_POINT *Cancel);

DWORD
ReadQueryEvent(
    _Inout_ PEVENT_QUERY Query,
    _Outptr_ EVENTLOGRECORD **Event,
    _Outptr_opt_ PBOOKMARK *Bookmark);

DWORD
StartEventQuery(
    _Inout_ PEVENT_QUERY Query,
    _In_ DWORD Origin,
    _In_opt_ const BOOKMARK *Bookmark,
    _In_ BOOL Strict);

BOOL
WatchEventQuery(
    _Inout_ PEVENT_QUERY Query,
    _In_ HANDLE Change);

VOID
UpdateEventQuery(
    _Inout_ PEVENT_QUERY Query,
    _Out_ PBOOL Changed,
    _Out_ PBOOL Stale);

BOOL
HasQueryEvent(
    _Inout_ PEVENT_QUERY Query);

VOID
CancelEventQuery(
    _Inout_ PEVENT_QUERY Query);

LONG
GetQueryCancels(
    _In_ const EVENT_QUERY *Query);

DWORD
SeekEventQuery(
    _Inout_ PEVENT_QUERY Query,
    _In_ INT64 Offset,
    _In_opt_ const BOOKMARK *Bookmark,
    _In_ DWORD Origin,
    _In_ BOOL Strict);

DWORD
GetEventQueryProperty(
    _In_ const EVENT_QUERY *Query,
    _In_ EVT_QUERY_PROPERTY_ID Id,
    _In_ DWORD Size,
    _Out_writes_bytes_opt_(Size) PEVT_VARIANT Buffer,
    _Out_ PDWORD Used);

VOID
CloseEventQuery(
    _In_opt_ PEVENT_QUERY Query);
