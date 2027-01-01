/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Cancelling one session leaves the operations of the others alone
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#include "dll/win32/wevtapi/session.c"
#include "dll/win32/wevtapi/logapi.c"
#include <hostcheck.h>

#define EVENT_COUNT 5

static struct channel_handle *Handles[4];
static EVT_HANDLE CancelObject;
static BOOL Cancelling, CancelOnOpen, CancelOnRead, CancelOnLog;
static ULONG Reads, Written, Clears, LiveHandles, QueryCancels;
static DWORD LastError, WriterStatus;
static CANCEL_POINT QueryPoint;

DWORD WINAPI GetLastError(VOID) { return LastError; }
VOID WINAPI SetLastError(DWORD Error) { LastError = Error; }
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
LPVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size) { return calloc(1, Size); }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, LPVOID Memory) { free(Memory); return TRUE; }
BOOL WINAPI GetComputerNameExW(COMPUTER_NAME_FORMAT Format, LPWSTR Name, LPDWORD Size) { return FALSE; }
BOOL WINAPI CloseEventLog(HANDLE Log) { return TRUE; }
BOOL WINAPI ClearEventLogW(HANDLE Log, LPCWSTR Backup) { Clears++; return TRUE; }
BOOL WINAPI DeleteFileW(LPCWSTR Name) { return TRUE; }
BOOL WINAPI MoveFileExW(LPCWSTR Name, LPCWSTR Target, DWORD Flags) { return TRUE; }
DWORD WINAPI GetFileAttributesW(LPCWSTR Name) { return INVALID_FILE_ATTRIBUTES; }
DWORD OpenLogFile(PCWSTR Path, PWSTR *Full, PWSTR *Final, PHANDLE Log) { return ERROR_NOT_SUPPORTED; }
DWORD validate_channel_path(const WCHAR *Path) { return ERROR_SUCCESS; }
DWORD collect_channels(struct channel_path **Paths) { return ERROR_SUCCESS; }
void free_channel_paths(struct channel_path *Paths) { }
PCWSTR GetEventChannel(const EVENTLOGRECORD *Event) { return L"A"; }
VOID CancelEventQuery(PEVENT_QUERY Query) { QueryCancels++; }
VOID CloseEventQuery(PEVENT_QUERY Query) { }
BOOL IsCancelled(const CANCEL_POINT *Point) { return Point->Count != NULL && *Point->Count != Point->Start; }

static VOID CancelIf(BOOL Condition)
{
    if (Condition && Cancelling)
        HOST_CHECK(EvtCancel(CancelObject));
}

HANDLE WINAPI OpenEventLogW(LPCWSTR Server, LPCWSTR Name)
{
    CancelIf(CancelOnLog);
    return (HANDLE)1;
}

const struct channel_path *FindChannel(const struct channel_path *Channels, PCWSTR Name)
{
    static struct channel_path Path;

    return &Path;
}

DWORD OpenEventQuery(const struct channel_path *Channels, PCWSTR Path, PCWSTR Text, DWORD Flags,
                     const CANCEL_POINT *Cancel, PEVENT_QUERY *Query)
{
    CancelIf(CancelOnOpen);
    if (IsCancelled(Cancel))
        return ERROR_CANCELLED;
    *Query = (PEVENT_QUERY)1;
    Reads = 0;
    return ERROR_SUCCESS;
}

VOID SetQueryCancel(PEVENT_QUERY Query, const CANCEL_POINT *Cancel)
{
    memset(&QueryPoint, 0, sizeof(QueryPoint));
    if (Cancel != NULL)
        QueryPoint = *Cancel;
}

DWORD ReadQueryEvent(PEVENT_QUERY Query, EVENTLOGRECORD **Event, PBOOKMARK *Bookmark)
{
    *Event = NULL;
    if (Reads == EVENT_COUNT)
        return ERROR_NO_MORE_ITEMS;
    *Event = calloc(1, sizeof(**Event));
    CancelIf(CancelOnRead && Reads == 2);
    Reads++;
    return ERROR_SUCCESS;
}

DWORD CreateLogFile(PCWSTR Path, BOOL Overwrite, PLOG_WRITER *Writer)
{
    Written = 0;
    WriterStatus = 0xdead;
    *Writer = (PLOG_WRITER)1;
    return ERROR_SUCCESS;
}

DWORD WriteLogEvent(PLOG_WRITER Writer, const EVENTLOGRECORD *Record, PCWSTR Channel)
{
    Written++;
    return ERROR_SUCCESS;
}

DWORD CloseLogFile(PLOG_WRITER Writer, DWORD Status)
{
    WriterStatus = Status;
    return Status;
}

struct channel_handle *alloc_channel(enum channel_kind Kind)
{
    struct channel_handle *Channel = calloc(1, sizeof(*Channel));

    Channel->refs = 1;
    Channel->kind = Kind;
    LiveHandles++;
    return Channel;
}

EVT_HANDLE register_channel(struct channel_handle *Channel)
{
    ULONG Index;

    for (Index = 0; Handles[Index] != NULL; Index++);
    Handles[Index] = Channel;
    return (EVT_HANDLE)(ULONG_PTR)(Index + 1);
}

struct channel_handle *acquire_any_channel(EVT_HANDLE Handle)
{
    struct channel_handle *Channel = (ULONG_PTR)Handle <= 4 ? Handles[(ULONG_PTR)Handle - 1] : NULL;

    if (Channel != NULL)
        Channel->refs++;
    return Channel;
}

struct channel_handle *acquire_channel(EVT_HANDLE Handle, enum channel_kind Kind)
{
    struct channel_handle *Channel = acquire_any_channel(Handle);

    if (Channel == NULL || Channel->kind == Kind)
        return Channel;
    Channel->refs--;
    return NULL;
}

void release_channel(struct channel_handle *Channel)
{
    if (--Channel->refs != 0)
        return;
    LiveHandles--;
    free(Channel);
}

static DWORD Export(EVT_HANDLE Session)
{
    return EvtExportLog(Session, L"A", NULL, L"target", EvtExportLogChannelPath) ? ERROR_SUCCESS : LastError;
}

static DWORD Clear(EVT_HANDLE Session)
{
    return EvtClearLog(Session, L"A", NULL, 0) ? ERROR_SUCCESS : LastError;
}

int main(void)
{
    WCHAR Far[] = L"far", Near[] = L".";
    EVT_RPC_LOGIN Login = {Near};
    EVT_HANDLE Sessions[4] = {NULL}, Query;
    struct channel_handle *Channel;
    ULONG Worker, Target, Expected, Index;

    for (Index = 1; Index < 3; Index++)
        Sessions[Index] = EvtOpenSession(EvtRpcLogin, &Login, 0, 0);
    Login.Server = Far;
    Sessions[3] = EvtOpenSession(EvtRpcLogin, &Login, 0, 0);

    HOST_CHECK(Export(NULL) == ERROR_SUCCESS && Written == EVENT_COUNT && QueryPoint.Count != NULL);
    Cancelling = TRUE;
    for (Worker = 0; Worker < 3; Worker++)
    {
        for (Target = 0; Target < 3; Target++)
        {
            Expected = Worker == Target ? ERROR_CANCELLED : ERROR_SUCCESS;
            CancelObject = Sessions[Target];

            CancelOnRead = TRUE;
            HOST_CHECK(Export(Sessions[Worker]) == Expected);
            HOST_CHECK(WriterStatus == Expected && Written == (Expected ? 3 : EVENT_COUNT));
            HOST_CHECK(IsCancelled(&QueryPoint) == (Expected != 0));
            CancelOnRead = FALSE;
            CancelOnOpen = TRUE;
            HOST_CHECK(Export(Sessions[Worker]) == Expected);
            CancelOnOpen = FALSE;
            CancelOnLog = TRUE;
            Clears = 0;
            HOST_CHECK(Clear(Sessions[Worker]) == Expected);
            HOST_CHECK(Clears == (Expected ? 0 : 1));
            CancelOnLog = FALSE;
            HOST_CHECK(Export(Sessions[Worker]) == ERROR_SUCCESS);
        }
    }

    HOST_CHECK(Export(Sessions[3]) == ERROR_NOT_SUPPORTED);
    HOST_CHECK(CheckSession(Sessions[3]) == ERROR_NOT_SUPPORTED && CheckSession(Sessions[1]) == ERROR_SUCCESS);
    Channel = alloc_channel(CHANNEL_QUERY);
    Channel->query = (PEVENT_QUERY)1;
    HOST_CHECK(Handles[3] == NULL);
    Query = register_channel(Channel);
    HOST_CHECK(Export(Query) == ERROR_INVALID_HANDLE);
    CancelObject = Query;
    CancelOnRead = TRUE;
    HOST_CHECK(Export(Sessions[1]) == ERROR_SUCCESS && QueryCancels == 1);
    for (Index = 0; Index < 4; Index++)
    {
        HOST_CHECK(Handles[Index]->refs == 1);
        release_channel(Handles[Index]);
    }
    HOST_CHECK(LiveHandles == 0);
    return HOST_CHECK_DONE();
}
