/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Follow a log that grows, is cleared and loses its oldest events
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdlib.h>
#include <string.h>
#ifndef _I64_MIN
#define _I64_MIN (-9223372036854775807LL - 1)
#endif
#include "dll/win32/wevtapi/eventquery.c"
#include <hostcheck.h>

#define HIDDEN_EVENT 99
#define MAX_LOGS     2

static BOOL CancelOnOpen;

typedef struct _FAKE_LOG
{
    DWORD First;
    DWORD Next;
    WORD Ids[64];
    ULONG Watches;
} FAKE_LOG;

typedef struct _FAKE_HANDLE
{
    FAKE_LOG *Log;
    DWORD Current;
} FAKE_HANDLE;

struct _BOOKMARK
{
    INT64 Ids[MAX_LOGS];
    INT Current;
};

static FAKE_LOG Logs[MAX_LOGS];
static union
{
    struct channel_path Path;
    BYTE Space[sizeof(struct channel_path) + 2 * sizeof(WCHAR)];
} Channels[MAX_LOGS];
static ULONG RuleCount, OpenHandles;
static PEVENT_QUERY CancelOnMatch;
static volatile LONG Sessions[2], *CancelSession;
static ULONG CancelAfter;
static DWORD LastError;

DWORD WINAPI GetLastError(VOID) { return LastError; }
VOID WINAPI SetLastError(DWORD Error) { LastError = Error; }
HANDLE WINAPI GetProcessHeap(VOID) { return NULL; }
BOOL WINAPI HeapFree(HANDLE Heap, DWORD Flags, LPVOID Memory) { free(Memory); return TRUE; }
VOID WINAPI InitializeSRWLock(PSRWLOCK Lock) { Lock->Ptr = NULL; }
VOID WINAPI AcquireSRWLockExclusive(PSRWLOCK Lock) { HOST_CHECK(Lock->Ptr == NULL); Lock->Ptr = Lock; }
VOID WINAPI ReleaseSRWLockExclusive(PSRWLOCK Lock) { HOST_CHECK(Lock->Ptr == Lock); Lock->Ptr = NULL; }

LPVOID WINAPI HeapAlloc(HANDLE Heap, DWORD Flags, SIZE_T Size)
{
    return (Flags & HEAP_ZERO_MEMORY) ? calloc(1, Size) : malloc(Size);
}

static int NameIndex(PCWSTR Name)
{
    return Name[0] == L'B';
}

HANDLE WINAPI OpenEventLogW(LPCWSTR Server, LPCWSTR Name)
{
    FAKE_HANDLE *Handle = calloc(1, sizeof(*Handle));

    if (CancelOnOpen)
        ++*CancelSession;
    Handle->Log = &Logs[NameIndex(Name)];
    OpenHandles++;
    return Handle;
}

BOOL WINAPI CloseEventLog(HANDLE Log)
{
    OpenHandles--;
    free(Log);
    return TRUE;
}

BOOL WINAPI GetOldestEventLogRecord(HANDLE Log, PDWORD Oldest)
{
    const FAKE_LOG *Fake = ((FAKE_HANDLE *)Log)->Log;

    *Oldest = Fake->Next != Fake->First ? Fake->First : 0;
    return TRUE;
}

BOOL WINAPI GetNumberOfEventLogRecords(HANDLE Log, PDWORD Count)
{
    const FAKE_LOG *Fake = ((FAKE_HANDLE *)Log)->Log;

    *Count = Fake->Next - Fake->First;
    return TRUE;
}

BOOL WINAPI NotifyChangeEventLog(HANDLE Log, HANDLE Event)
{
    ((FAKE_HANDLE *)Log)->Log->Watches++;
    return TRUE;
}

BOOL WINAPI ReadEventLogW(HANDLE Log, DWORD Flags, DWORD Offset, LPVOID Buffer, DWORD Size, DWORD *Read, DWORD *Needed)
{
    FAKE_HANDLE *Handle = Log;
    const FAKE_LOG *Fake = Handle->Log;
    EVENTLOGRECORD *Record = Buffer;
    DWORD Number;

    HOST_CHECK(((Flags & EVENTLOG_SEQUENTIAL_READ) != 0) != ((Flags & EVENTLOG_SEEK_READ) != 0));
    Number = (Flags & EVENTLOG_SEEK_READ) ? Offset : Handle->Current;
    if (Number == 0)
        Number = Fake->First;
    if (Number < Fake->First || Number >= Fake->Next)
    {
        LastError = (Flags & EVENTLOG_SEEK_READ) ? ERROR_INVALID_PARAMETER : ERROR_HANDLE_EOF;
        return FALSE;
    }
    /* Two records in each batch, so that a batch and the end of the log do not always agree */
    for (*Read = 0; Number < Fake->Next && *Read < 2 * sizeof(*Record); Number++, Record++)
    {
        memset(Record, 0, sizeof(*Record));
        Record->Length = sizeof(*Record);
        Record->RecordNumber = Number;
        Record->TimeGenerated = Number;
        Record->EventID = Fake->Ids[Number % 64];
        *Read += sizeof(*Record);
    }
    Handle->Current = Number;
    return TRUE;
}

DWORD validate_channel_path(const WCHAR *Path) { return ERROR_SUCCESS; }
PCWSTR GetSavedChannel(const EVENTLOGRECORD *Record) { return NULL; }
VOID FreeEventDocument(PEVENT_DOCUMENT Document) { }

DWORD OpenLogFile(PCWSTR Path, PWSTR *FullPath, PWSTR *FinalPath, PHANDLE Log)
{
    HOST_CHECK(FALSE);
    return ERROR_NOT_SUPPORTED;
}

DWORD CreateEventDocument(const EVENTLOGRECORD *Record, PCWSTR Channel, PEVENT_DOCUMENT *Document)
{
    *Document = (PEVENT_DOCUMENT)Record;
    return ERROR_SUCCESS;
}

BOOL MatchQueryRules(const QUERY_RULE *Rules, PCWSTR Channel, const EVENT_DOCUMENT *Document)
{
    if (CancelOnMatch != NULL)
        CancelEventQuery(CancelOnMatch);
    if (CancelSession != NULL && CancelAfter-- == 0)
        ++*CancelSession;
    return ((const EVENTLOGRECORD *)Document)->EventID != HIDDEN_EVENT;
}

DWORD ParseQueryRules(PCWSTR Path, PCWSTR Text, BOOL File, BOOL Tolerate, PQUERY_RULE *Rules)
{
    ULONG Index;

    *Rules = NULL;
    for (Index = RuleCount; Index-- != 0;)
    {
        PQUERY_RULE Rule = calloc(1, sizeof(*Rule));

        Rule->Channel = Channels[Index].Path.name;
        Rule->Next = *Rules;
        *Rules = Rule;
    }
    return ERROR_SUCCESS;
}

VOID FreeQueryRules(PQUERY_RULE Rules)
{
    PQUERY_RULE Next;

    for (; Rules != NULL; Rules = Next)
    {
        Next = Rules->Next;
        free(Rules);
    }
}

DWORD CreateBookmark(BOOL Backward, PBOOKMARK *Bookmark)
{
    *Bookmark = calloc(1, sizeof(**Bookmark));
    return ERROR_SUCCESS;
}

DWORD AddBookmarkEntry(PBOOKMARK Bookmark, PCWSTR Channel, INT64 Id, BOOL Current)
{
    Bookmark->Ids[NameIndex(Channel)] = Id;
    if (Current)
        Bookmark->Current = NameIndex(Channel);
    return ERROR_SUCCESS;
}

BOOL BookmarkHasCurrent(const BOOKMARK *Bookmark) { return TRUE; }
VOID ReleaseBookmark(PBOOKMARK Bookmark) { free(Bookmark); }

BOOL FindBookmarkEntry(const BOOKMARK *Bookmark, PCWSTR Channel, BOOL Current, PINT64 Id)
{
    if (Current && Bookmark->Current != NameIndex(Channel))
        return FALSE;
    *Id = Bookmark->Ids[NameIndex(Channel)];
    return TRUE;
}

static void Write(ULONG Log, WORD Id)
{
    Logs[Log].Ids[Logs[Log].Next++ % 64] = Id;
}

static void Reset(ULONG Rules)
{
    ULONG Index;

    memset(Logs, 0, sizeof(Logs));
    for (Index = 0; Index < MAX_LOGS; Index++)
    {
        Logs[Index].First = Logs[Index].Next = 1;
        memcpy(Channels[Index].Path.name, Index ? L"B" : L"A", 2 * sizeof(WCHAR));
        Channels[Index].Path.next = Index + 1 < MAX_LOGS ? &Channels[Index + 1].Path : NULL;
    }
    RuleCount = Rules;
}

static PEVENT_QUERY Open(void)
{
    const CANCEL_POINT Never = {NULL, 0};
    PEVENT_QUERY Query = NULL;

    HOST_CHECK(OpenEventQuery(&Channels[0].Path, NULL, NULL, EvtQueryChannelPath | EvtQueryForwardDirection, &Never,
                              &Query) == 0);
    return Query;
}

static DWORD Next(PEVENT_QUERY Query)
{
    EVENTLOGRECORD *Event;
    DWORD Error = ReadQueryEvent(Query, &Event, NULL), Id;

    if (Error != ERROR_SUCCESS)
        return Error == ERROR_NO_MORE_ITEMS ? 0 : 0x80000000 | Error;
    Id = Event->EventID;
    free(Event);
    return Id;
}

static void Update(PEVENT_QUERY Query, BOOL ExpectedChanged, BOOL ExpectedStale, int Line)
{
    BOOL Changed, Stale;

    UpdateEventQuery(Query, &Changed, &Stale);
    if (Changed != ExpectedChanged || Stale != ExpectedStale)
        printf("line %d: changed %d stale %d\n", Line, Changed, Stale);
    HOST_CHECK(Changed == ExpectedChanged);
    HOST_CHECK(Stale == ExpectedStale);
}

#define UPDATE(Query, Changed, Stale) Update(Query, Changed, Stale, __LINE__)

static void TestFuture(void)
{
    PEVENT_QUERY Query;

    Reset(1);
    Write(0, 1);
    Write(0, 2);
    Write(0, 3);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeToFutureEvents, NULL, FALSE) == ERROR_SUCCESS);
    HOST_CHECK(!HasQueryEvent(Query));
    HOST_CHECK(Next(Query) == 0);
    UPDATE(Query, FALSE, FALSE);
    Write(0, HIDDEN_EVENT);
    UPDATE(Query, TRUE, FALSE);
    HOST_CHECK(!HasQueryEvent(Query));
    Write(0, 4);
    Write(0, 5);
    Write(0, 6);
    UPDATE(Query, TRUE, FALSE);
    UPDATE(Query, FALSE, FALSE);
    HOST_CHECK(HasQueryEvent(Query));
    HOST_CHECK(HasQueryEvent(Query));
    HOST_CHECK(Next(Query) == 4);
    HOST_CHECK(Next(Query) == 5);
    HOST_CHECK(Next(Query) == 6);
    HOST_CHECK(Next(Query) == 0);
    CloseEventQuery(Query);

    Reset(1);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeToFutureEvents, NULL, FALSE) == ERROR_SUCCESS);
    HOST_CHECK(Next(Query) == 0);
    Write(0, 7);
    UPDATE(Query, TRUE, FALSE);
    HOST_CHECK(Next(Query) == 7);
    CloseEventQuery(Query);
}

static void TestOldest(void)
{
    PEVENT_QUERY Query;

    Reset(2);
    Write(0, 1);
    Write(1, 11);
    Write(1, 12);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeStartAtOldestRecord, NULL, FALSE) == ERROR_SUCCESS);
    HOST_CHECK(WatchEventQuery(Query, (HANDLE)1));
    HOST_CHECK(Logs[0].Watches == 1 && Logs[1].Watches == 1);
    UPDATE(Query, TRUE, FALSE);
    HOST_CHECK(Next(Query) == 1);
    HOST_CHECK(Next(Query) == 11);
    HOST_CHECK(Next(Query) == 12);
    HOST_CHECK(Next(Query) == 0);
    Write(0, 2);
    UPDATE(Query, TRUE, FALSE);
    HOST_CHECK(Next(Query) == 2);
    HOST_CHECK(Next(Query) == 0);
    CloseEventQuery(Query);
}

static void TestBookmark(void)
{
    BOOKMARK Mark = {{2, 0}, 0};
    PEVENT_QUERY Query;

    Reset(1);
    Write(0, 1);
    Write(0, 2);
    Write(0, 3);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeStartAfterBookmark, &Mark, TRUE) == ERROR_SUCCESS);
    HOST_CHECK(Next(Query) == 3);
    HOST_CHECK(Next(Query) == 0);
    CloseEventQuery(Query);

    Logs[0].Ids[2] = HIDDEN_EVENT;
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeStartAfterBookmark, &Mark, TRUE) == ERROR_NOT_FOUND);
    CloseEventQuery(Query);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeStartAfterBookmark, &Mark, FALSE) == ERROR_SUCCESS);
    HOST_CHECK(Next(Query) == 3);
    CloseEventQuery(Query);
}

static void TestClear(void)
{
    PEVENT_QUERY Query;
    DWORD Seek;

    for (Seek = 0; Seek < 2; Seek++)
    {
        Reset(1);
        Write(0, 1);
        Write(0, 2);
        Write(0, 3);
        Query = Open();
        HOST_CHECK(StartEventQuery(Query, Seek ? EvtSubscribeToFutureEvents : EvtSubscribeStartAtOldestRecord, NULL,
                                   FALSE) == ERROR_SUCCESS);
        HOST_CHECK(WatchEventQuery(Query, (HANDLE)1));
        while (Next(Query) != 0);
        UPDATE(Query, !Seek, FALSE);
        Logs[0].Next = 1;
        UPDATE(Query, TRUE, TRUE);
        HOST_CHECK(Logs[0].Watches == 2);
        UPDATE(Query, FALSE, FALSE);
        HOST_CHECK(Next(Query) == 0);
        Write(0, 21);
        UPDATE(Query, TRUE, FALSE);
        HOST_CHECK(Next(Query) == 21);
        HOST_CHECK(Next(Query) == 0);
        CloseEventQuery(Query);
    }

    Reset(1);
    Write(0, 1);
    Write(0, 2);
    Write(0, 3);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeToFutureEvents, NULL, FALSE) == ERROR_SUCCESS);
    Logs[0].Next = 1;
    Write(0, 31);
    Write(0, 32);
    UPDATE(Query, TRUE, TRUE);
    HOST_CHECK(Next(Query) == 31);
    HOST_CHECK(Next(Query) == 32);
    CloseEventQuery(Query);
}

static void TestWrap(void)
{
    PEVENT_QUERY Query;
    WORD Id;

    Reset(1);
    Write(0, 1);
    Write(0, 2);
    Query = Open();
    HOST_CHECK(StartEventQuery(Query, EvtSubscribeStartAtOldestRecord, NULL, FALSE) == ERROR_SUCCESS);
    HOST_CHECK(Next(Query) == 1);
    for (Id = 3; Id <= 9; Id++)
        Write(0, Id);
    Logs[0].First = 3;
    UPDATE(Query, TRUE, FALSE);
    HOST_CHECK(Next(Query) == 2);
    HOST_CHECK(Next(Query) == 3);
    HOST_CHECK(Next(Query) == 4);
    Write(0, 10);
    Logs[0].First = 7;
    UPDATE(Query, TRUE, TRUE);
    HOST_CHECK(Next(Query) == 7);
    HOST_CHECK(Next(Query) == 8);
    HOST_CHECK(Next(Query) == 9);
    HOST_CHECK(Next(Query) == 10);
    HOST_CHECK(Next(Query) == 0);
    UPDATE(Query, FALSE, FALSE);
    CloseEventQuery(Query);
}

static void TestCancel(void)
{
    PEVENT_QUERY Query;
    ULONG Index;

    Reset(1);
    for (Index = 0; Index < 5; Index++)
        Write(0, HIDDEN_EVENT);
    Write(0, 1);
    Query = Open();
    CancelOnMatch = Query;
    HOST_CHECK(Next(Query) == (0x80000000 | ERROR_CANCELLED));
    CancelOnMatch = NULL;
    HOST_CHECK(GetQueryCancels(Query) == 1);
    HOST_CHECK(Next(Query) == 1);
    CancelEventQuery(Query);
    HOST_CHECK(GetQueryCancels(Query) == 2);
    HOST_CHECK(Next(Query) == 0);
    CloseEventQuery(Query);
}

static void TestSessions(void)
{
    CANCEL_POINT Points[2] = {{&Sessions[0], 0}, {&Sessions[1], 0}};
    BOOKMARK Mark = {{40, 0}, 0};
    PEVENT_QUERY First, Second;
    ULONG Index;

    Reset(1);
    for (Index = 0; Index < 50; Index++)
        Write(0, HIDDEN_EVENT);
    Write(0, 5);
    First = Open();
    Second = Open();
    SetQueryCancel(First, &Points[0]);
    SetQueryCancel(Second, &Points[1]);
    CancelSession = &Sessions[0];
    CancelAfter = 10;
    HOST_CHECK(Next(Second) == 5);
    HOST_CHECK(Sessions[0] == 1 && Sessions[1] == 0);
    HOST_CHECK(Next(First) == (0x80000000 | ERROR_CANCELLED));
    SetQueryCancel(First, NULL);
    HOST_CHECK(Next(First) == 5);
    CloseEventQuery(First);
    CloseEventQuery(Second);

    First = Open();
    Points[0].Start = Sessions[0];
    SetQueryCancel(First, &Points[0]);
    CancelAfter = 20;
    HOST_CHECK(Next(First) == (0x80000000 | ERROR_CANCELLED));
    CloseEventQuery(First);

    Reset(1);
    for (Index = 0; Index < 50; Index++)
        Write(0, 1);
    for (Index = 0; Index < 2; Index++)
    {
        First = Open();
        Points[0].Start = Sessions[0];
        Points[1].Start = Sessions[1];
        SetQueryCancel(First, &Points[Index]);
        CancelAfter = 20;
        HOST_CHECK(StartEventQuery(First, EvtSubscribeStartAfterBookmark, &Mark, TRUE) ==
                   (Index == 0 ? ERROR_CANCELLED : ERROR_SUCCESS));
        CloseEventQuery(First);
    }

    Reset(2);
    CancelOnOpen = TRUE;
    for (Index = 0; Index < 2; Index++)
    {
        Points[Index].Start = Sessions[Index];
        First = NULL;
        HOST_CHECK(OpenEventQuery(&Channels[0].Path, NULL, NULL, EvtQueryChannelPath, &Points[Index], &First) ==
                   (Index == 0 ? ERROR_CANCELLED : ERROR_SUCCESS));
        HOST_CHECK((First == NULL) == (Index == 0));
        CloseEventQuery(First);
    }
    CancelOnOpen = FALSE;
    CancelSession = NULL;
}

int main(void)
{
    TestSessions();
    TestFuture();
    TestOldest();
    TestBookmark();
    TestClear();
    TestWrap();
    TestCancel();
    HOST_CHECK(OpenHandles == 0);
    return HOST_CHECK_DONE();
}
