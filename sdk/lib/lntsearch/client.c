/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Asks the service that knows all file names
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stddef.h>
#include <windows.h>
#include <aclapi.h>
#include <libernt/searchfiles.h>

#define CONNECT_TRIES 5
#define CONNECT_PAUSE_MS 50

/* Another program could serve the name before the service does, and would read what is typed */
static BOOL
IsServedBySystem(HANDLE Pipe)
{
    PSECURITY_DESCRIPTOR Descriptor = NULL;
    PSID Owner = NULL;
    BOOL Trusted;

    if (GetSecurityInfo(Pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &Owner, NULL, NULL, NULL, &Descriptor) != ERROR_SUCCESS)
        return FALSE;
    Trusted = Owner && (IsWellKnownSid(Owner, WinLocalSystemSid) || IsWellKnownSid(Owner, WinBuiltinAdministratorsSid));
    LocalFree(Descriptor);
    return Trusted;
}

DWORD
SearchFilesConnect(HANDLE *Pipe)
{
    DWORD Mode = PIPE_READMODE_MESSAGE, Error, i;

    for (i = 1;; i++)
    {
        /* The service opens the folders as this user, so it needs more than the name of the user */
        *Pipe = CreateFileW(SEARCH_FILES_PIPE, SEARCH_FILES_ACCESS, 0, NULL, OPEN_EXISTING,
                            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IMPERSONATION | SECURITY_EFFECTIVE_ONLY, NULL);
        if (*Pipe != INVALID_HANDLE_VALUE)
            break;
        Error = GetLastError();
        if (Error != ERROR_PIPE_BUSY || i == CONNECT_TRIES)
            return Error;
        /* After every connection the pipe is busy until the service waits for the next one */
        WaitNamedPipeW(SEARCH_FILES_PIPE, CONNECT_PAUSE_MS);
    }
    if (!IsServedBySystem(*Pipe))
        Error = ERROR_ACCESS_DENIED;
    else if (!SetNamedPipeHandleState(*Pipe, &Mode, NULL, NULL))
        Error = GetLastError();
    else
        return ERROR_SUCCESS;
    CloseHandle(*Pipe);
    *Pipe = INVALID_HANDLE_VALUE;
    return Error;
}

static BOOL
IsReplyValid(const SEARCH_FILES_REQUEST *Request, const SEARCH_FILES_REPLY *Reply, DWORD Size)
{
    const BYTE *Next = (const BYTE *)(Reply + 1), *End = (const BYTE *)Reply + Size;
    ULONG i;

    if (Size < sizeof(*Reply) || Reply->Version != SEARCH_FILES_VERSION || Reply->Id != Request->Id || Reply->Count > SEARCH_FILES_MAX)
        return FALSE;
    for (i = 0; i < Reply->Count; i++)
    {
        const SEARCH_FILES_ENTRY *Entry = (const SEARCH_FILES_ENTRY *)Next;
        SIZE_T Characters;

        if ((SIZE_T)(End - Next) < sizeof(*Entry) || Entry->Size < sizeof(*Entry) || Entry->Size % sizeof(ULONG) ||
            Entry->Size > (SIZE_T)(End - Next))
        {
            return FALSE;
        }
        Characters = (Entry->Size - offsetof(SEARCH_FILES_ENTRY, Path)) / sizeof(WCHAR);
        if (wcsnlen(Entry->Path, Characters) == Characters)
            return FALSE;
        Next += Entry->Size;
    }
    return TRUE;
}

DWORD
SearchFilesAsk(HANDLE Pipe, const SEARCH_FILES_REQUEST *Request, SEARCH_FILES_REPLY *Buffer, DWORD Size, HANDLE Cancel, DWORD Timeout)
{
    OVERLAPPED Overlapped = { 0 };
    DWORD Read = 0, Error = ERROR_SUCCESS, Wait;
    HANDLE Events[2];

    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!Overlapped.hEvent)
        return GetLastError();
    if (!TransactNamedPipe(Pipe, (PVOID)Request, sizeof(*Request), Buffer, Size, NULL, &Overlapped) && GetLastError() != ERROR_IO_PENDING)
    {
        Error = GetLastError();
    }
    else
    {
        Events[0] = Overlapped.hEvent;
        Events[1] = Cancel;
        Wait = WaitForMultipleObjects(Cancel ? 2 : 1, Events, FALSE, Timeout);
        if (Wait != WAIT_OBJECT_0)
        {
            CancelIoEx(Pipe, &Overlapped);
            Error = Wait == WAIT_OBJECT_0 + 1 ? ERROR_CANCELLED : ERROR_TIMEOUT;
        }
        if (!GetOverlappedResult(Pipe, &Overlapped, &Read, TRUE) && Error == ERROR_SUCCESS)
            Error = GetLastError();
    }
    CloseHandle(Overlapped.hEvent);
    if (Error == ERROR_SUCCESS && !IsReplyValid(Request, Buffer, Read))
        Error = ERROR_INVALID_DATA;
    return Error;
}

DWORD
SearchFilesQuery(const SEARCH_FILES_REQUEST *Request, SEARCH_FILES_REPLY *Buffer, DWORD Size, HANDLE Cancel, DWORD Timeout)
{
    DWORD Error, i;
    HANDLE Pipe;

    for (i = 1;; i++)
    {
        Error = SearchFilesConnect(&Pipe);
        if (Error == ERROR_SUCCESS)
        {
            Error = SearchFilesAsk(Pipe, Request, Buffer, Size, Cancel, Timeout);
            CloseHandle(Pipe);
        }
        if (Error == ERROR_SUCCESS || Error == ERROR_TIMEOUT || Error == ERROR_CANCELLED || Error == ERROR_FILE_NOT_FOUND || i == CONNECT_TRIES)
            return Error;
        if (!Cancel)
            Sleep(CONNECT_PAUSE_MS);
        else if (WaitForSingleObject(Cancel, CONNECT_PAUSE_MS) == WAIT_OBJECT_0)
            return ERROR_CANCELLED;
    }
}

const SEARCH_FILES_ENTRY *
SearchFilesEntry(const SEARCH_FILES_REPLY *Reply, const SEARCH_FILES_ENTRY *Previous)
{
    return Previous ? (const SEARCH_FILES_ENTRY *)((const BYTE *)Previous + Previous->Size) : (const SEARCH_FILES_ENTRY *)(Reply + 1);
}
