/*
 * PROJECT:     LiberNT File Name Index Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Answers searches for file names with the rights of the user who asks
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <limits.h>
#include <windows.h>
#include <sddl.h>
#include "lntindex.h"

#define NDEBUG
#include <debug.h>

/* One instance of the pipe waits for the next client */
#define CONNECTION_LIMIT (SEARCH_FILES_INSTANCES - 1)
#define USER_LIMIT 2
#define IDLE_TIMEOUT 10000
#define STOP_WAIT_HINT 5000
/* Only the system serves the pipe. Users of this PC may ask, and nobody from the network */
#define PIPE_SECURITY L"D:P(D;;GA;;;NU)(A;;GA;;;SY)(A;;0x0012019B;;;IU)"

typedef struct _CONNECTION
{
    HANDLE Pipe;
    BYTE User[SECURITY_MAX_SID_SIZE];
} CONNECTION;

static CONNECTION Connections[CONNECTION_LIMIT];
static CRITICAL_SECTION ConnectionLock;
static HANDLE StopEvent, Slots;
static SERVICE_STATUS_HANDLE StatusHandle;

static void
ReportState(DWORD State, DWORD Error)
{
    SERVICE_STATUS Status = { SERVICE_WIN32_OWN_PROCESS, State };

    Status.dwControlsAccepted = State == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    Status.dwWin32ExitCode = Error;
    Status.dwWaitHint = State == SERVICE_RUNNING || State == SERVICE_STOPPED ? 0 : STOP_WAIT_HINT;
    SetServiceStatus(StatusHandle, &Status);
}

static DWORD WINAPI
ControlHandler(DWORD Control, DWORD Type, PVOID Data, PVOID Context)
{
    UNREFERENCED_PARAMETER(Type);
    UNREFERENCED_PARAMETER(Data);
    UNREFERENCED_PARAMETER(Context);
    if (Control == SERVICE_CONTROL_STOP || Control == SERVICE_CONTROL_SHUTDOWN)
    {
        ReportState(SERVICE_STOP_PENDING, NO_ERROR);
        SetEvent(StopEvent);
        return NO_ERROR;
    }
    return Control == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

/* Waits for the end of an operation of the pipe, or ends it when the service stops or nothing comes */
static BOOL
FinishPipe(HANDLE Pipe, OVERLAPPED *Overlapped, BOOL Started, DWORD Timeout, DWORD *Size)
{
    HANDLE Events[] = { Overlapped->hEvent, StopEvent };

    if (!Started && GetLastError() != ERROR_IO_PENDING)
        return FALSE;
    if (WaitForMultipleObjects(ARRAYSIZE(Events), Events, FALSE, Timeout) != WAIT_OBJECT_0)
        CancelIoEx(Pipe, Overlapped);
    return GetOverlappedResult(Pipe, Overlapped, Size, TRUE);
}

static void
StopImpersonating(void)
{
    /* The thread must never go on as the user */
    if (!RevertToSelf())
        TerminateProcess(GetCurrentProcess(), ERROR_CANNOT_IMPERSONATE);
}

static BOOL
IsImpersonating(void)
{
    SECURITY_IMPERSONATION_LEVEL Level = SecurityAnonymous;
    HANDLE Token;
    DWORD Size;
    BOOL Read;

    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
        return FALSE;
    Read = GetTokenInformation(Token, TokenImpersonationLevel, &Level, sizeof(Level), &Size);
    CloseHandle(Token);
    return Read && Level >= SecurityImpersonation;
}

static DWORD
BuildReply(const FOUND_FILE *Files, ULONG Count, SEARCH_FILES_REPLY *Reply)
{
    DWORD Used = sizeof(*Reply);
    ULONG i;

    for (i = 0; i < Count; i++)
    {
        SEARCH_FILES_ENTRY *Entry = (SEARCH_FILES_ENTRY *)((BYTE *)Reply + Used);
        SIZE_T Characters = lstrlenW(Files[i].Path) + 1;
        SIZE_T Size = (FIELD_OFFSET(SEARCH_FILES_ENTRY, Path) + Characters * sizeof(WCHAR) + sizeof(ULONG) - 1) & ~(sizeof(ULONG) - 1);

        if (Size > USHRT_MAX || Used + Size > SEARCH_FILES_REPLY_BYTES)
        {
            Reply->State |= SEARCH_FILES_MORE;
            continue;
        }
        ZeroMemory(Entry, Size);
        Entry->Size = (USHORT)Size;
        Entry->Score = (SHORT)Files[i].Score;
        Entry->Flags = Files[i].Flags;
        CopyMemory(Entry->Path, Files[i].Path, Characters * sizeof(WCHAR));
        Used += (DWORD)Size;
        Reply->Count++;
    }
    return Used;
}

static DWORD
Answer(HANDLE Pipe, SEARCH_FILES_REQUEST *Request, SEARCH_FILES_REPLY *Reply)
{
    FOUND_FILE Files[SEARCH_FILES_MAX];
    HANDLE Handles[VOLUME_COUNT];
    ULONG Limit = min(Request->Limit, SEARCH_FILES_MAX), Count = 0, i;
    SEARCH_QUERY Query;
    BOOL Ended = FALSE;
    DWORD Size;

    Request->Text[ARRAYSIZE(Request->Text) - 1] = UNICODE_NULL;
    SearchParse(Request->Text, &Query);
    ZeroMemory(Reply, sizeof(*Reply));
    Reply->Version = SEARCH_FILES_VERSION;
    Reply->Id = Request->Id;
    if (VolumesUpdate(Handles))
        Reply->State |= SEARCH_FILES_INCOMPLETE;
    if (Query.Count && Limit && ImpersonateNamedPipeClient(Pipe))
    {
        if (IsImpersonating())
            Count = VolumesFind(Handles, &Query, Files, Limit, Pipe, &Ended);
        /* A full answer always says so, for whether the names after it were refused is nobody's business */
        if (Ended || Count == Limit)
            Reply->State |= SEARCH_FILES_MORE;
        StopImpersonating();
    }
    for (i = 0; i < VOLUME_COUNT; i++)
    {
        if (Handles[i] != INVALID_HANDLE_VALUE)
            CloseHandle(Handles[i]);
    }
    Size = BuildReply(Files, Count, Reply);
    for (i = 0; i < Count; i++)
        HeapFree(GetProcessHeap(), 0, Files[i].Path);
    return Size;
}

static BOOL
ReadUser(HANDLE Pipe, PSID User)
{
    BYTE Buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    HANDLE Token = NULL;
    BOOL Read = FALSE;
    DWORD Size;

    if (!ImpersonateNamedPipeClient(Pipe))
        return FALSE;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &Token))
        Token = NULL;
    StopImpersonating();
    if (Token)
    {
        Read = GetTokenInformation(Token, TokenUser, Buffer, sizeof(Buffer), &Size) &&
               CopySid(SECURITY_MAX_SID_SIZE, User, ((TOKEN_USER *)Buffer)->User.Sid);
        CloseHandle(Token);
    }
    return Read;
}

/* The user is known before the first request, so that connections that never ask count too */
static CONNECTION *
AddConnection(HANDLE Pipe)
{
    BYTE User[SECURITY_MAX_SID_SIZE];
    CONNECTION *Free = NULL;
    ULONG Count = 0, i;

    if (!ReadUser(Pipe, User))
        return NULL;
    EnterCriticalSection(&ConnectionLock);
    for (i = 0; i < CONNECTION_LIMIT; i++)
    {
        if (!Connections[i].Pipe)
            Free = &Connections[i];
        else if (EqualSid(Connections[i].User, User))
            Count++;
    }
    if (Count >= USER_LIMIT)
        Free = NULL;
    if (Free)
    {
        Free->Pipe = Pipe;
        CopySid(sizeof(Free->User), Free->User, User);
    }
    LeaveCriticalSection(&ConnectionLock);
    return Free;
}

static void
RemoveConnection(CONNECTION *Connection)
{
    EnterCriticalSection(&ConnectionLock);
    Connection->Pipe = NULL;
    LeaveCriticalSection(&ConnectionLock);
    ReleaseSemaphore(Slots, 1, NULL);
}

static DWORD WINAPI
ConnectionThread(PVOID Parameter)
{
    CONNECTION *Connection = Parameter;
    HANDLE Pipe = Connection->Pipe;
    SEARCH_FILES_REPLY *Reply = HeapAlloc(GetProcessHeap(), 0, SEARCH_FILES_REPLY_BYTES);
    OVERLAPPED Overlapped = { 0 };
    SEARCH_FILES_REQUEST Request;
    DWORD Size;

    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    while (Reply && Overlapped.hEvent &&
           FinishPipe(Pipe, &Overlapped, ReadFile(Pipe, &Request, sizeof(Request), NULL, &Overlapped), IDLE_TIMEOUT, &Size) &&
           Size == sizeof(Request) && Request.Version == SEARCH_FILES_VERSION)
    {
        Size = Answer(Pipe, &Request, Reply);
        if (!FinishPipe(Pipe, &Overlapped, WriteFile(Pipe, Reply, Size, NULL, &Overlapped), IDLE_TIMEOUT, &Size))
            break;
    }
    if (Overlapped.hEvent)
        CloseHandle(Overlapped.hEvent);
    HeapFree(GetProcessHeap(), 0, Reply);
    DisconnectNamedPipe(Pipe);
    CloseHandle(Pipe);
    RemoveConnection(Connection);
    return 0;
}

static HANDLE
CreateInstance(SECURITY_ATTRIBUTES *Security, DWORD Flags)
{
    return CreateNamedPipeW(SEARCH_FILES_PIPE, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | Flags,
                            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, SEARCH_FILES_INSTANCES,
                            SEARCH_FILES_REPLY_BYTES, sizeof(SEARCH_FILES_REQUEST), 0, Security);
}

static BOOL
WaitForClient(HANDLE Pipe, OVERLAPPED *Overlapped)
{
    BOOL Connected = ConnectNamedPipe(Pipe, Overlapped);
    DWORD Size;

    if (!Connected && GetLastError() == ERROR_PIPE_CONNECTED)
        return TRUE;
    return FinishPipe(Pipe, Overlapped, Connected, INFINITE, &Size);
}

static DWORD
Serve(void)
{
    SECURITY_ATTRIBUTES Security = { sizeof(Security) };
    HANDLE Waits[] = { StopEvent, Slots }, Pipe, Next, Thread;
    OVERLAPPED Overlapped = { 0 };
    CONNECTION *Connection;
    DWORD Error = NO_ERROR;

    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(PIPE_SECURITY, SDDL_REVISION_1, &Security.lpSecurityDescriptor, NULL))
        return GetLastError();
    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Pipe = Overlapped.hEvent ? CreateInstance(&Security, FILE_FLAG_FIRST_PIPE_INSTANCE) : INVALID_HANDLE_VALUE;
    if (Pipe == INVALID_HANDLE_VALUE)
        Error = GetLastError();
    while (Pipe != INVALID_HANDLE_VALUE && WaitForMultipleObjects(ARRAYSIZE(Waits), Waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
    {
        Connection = WaitForClient(Pipe, &Overlapped) ? AddConnection(Pipe) : NULL;
        if (!Connection)
        {
            DisconnectNamedPipe(Pipe);
            ReleaseSemaphore(Slots, 1, NULL);
            continue;
        }
        /* The next instance is there before this one can end, so that the name is never free for another program */
        Next = CreateInstance(&Security, 0);
        if (Next == INVALID_HANDLE_VALUE)
            Error = GetLastError();
        Thread = CreateThread(NULL, 0, ConnectionThread, Connection, 0, NULL);
        if (Thread)
        {
            CloseHandle(Thread);
        }
        else
        {
            CloseHandle(Pipe);
            RemoveConnection(Connection);
        }
        Pipe = Next;
    }
    if (Pipe != INVALID_HANDLE_VALUE)
        CloseHandle(Pipe);
    if (Overlapped.hEvent)
        CloseHandle(Overlapped.hEvent);
    LocalFree(Security.lpSecurityDescriptor);
    return Error;
}

static void WINAPI
ServiceMain(DWORD Count, PWSTR *Arguments)
{
    DWORD Error;
    ULONG i;

    UNREFERENCED_PARAMETER(Count);
    UNREFERENCED_PARAMETER(Arguments);
    StatusHandle = RegisterServiceCtrlHandlerExW(SEARCH_FILES_SERVICE, ControlHandler, NULL);
    if (!StatusHandle)
        return;
    ReportState(SERVICE_START_PENDING, NO_ERROR);
    InitializeCriticalSection(&ConnectionLock);
    StopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Slots = CreateSemaphoreW(NULL, CONNECTION_LIMIT, CONNECTION_LIMIT, NULL);
    if (!StopEvent || !Slots || !VolumesStart(StopEvent))
    {
        ReportState(SERVICE_STOPPED, ERROR_NOT_ENOUGH_MEMORY);
        return;
    }
    ReportState(SERVICE_RUNNING, NO_ERROR);
    Error = Serve();
    if (Error != NO_ERROR)
        DPRINT1("The pipe of the file name index failed, error %lu\n", Error);
    SetEvent(StopEvent);
    for (i = 0; i < CONNECTION_LIMIT; i++)
        WaitForSingleObject(Slots, INFINITE);
    VolumesStop();
    ReportState(SERVICE_STOPPED, Error);
}

int
wmain(void)
{
    SERVICE_TABLE_ENTRYW Services[] = { { SEARCH_FILES_SERVICE, ServiceMain }, { NULL, NULL } };

    return StartServiceCtrlDispatcherW(Services) ? 0 : (int)GetLastError();
}
