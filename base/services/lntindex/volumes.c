/*
 * PROJECT:     LiberNT File Name Index Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reads the file names of the fixed NTFS volumes once, and then only what changed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windows.h>
#include <winioctl.h>
#include <winternl.h>
#include <strsafe.h>
#include "lntindex.h"

#define NDEBUG
#include <debug.h>

#define JOURNAL_BYTES (4 * 1024 * 1024)
/* The file system holds its metadata lock while it fills one buffer */
#define ENUM_BYTES (16 * 1024)
#define CHANGE_BYTES (64 * 1024)
#define HIT_COUNT 1024
/* Below the time that the client waits */
#define SEARCH_MS 1500
#define RETRY_MS (5 * 60 * 1000)
#define NAME_REASONS (USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE | USN_REASON_RENAME_OLD_NAME | USN_REASON_RENAME_NEW_NAME | \
                      USN_REASON_BASIC_INFO_CHANGE | USN_REASON_HARD_LINK_CHANGE)

typedef struct _VOLUME
{
    CRITICAL_SECTION Lock;
    SEARCH_NAMES *Names;
    ULONGLONG JournalId;
    USN NextUsn;
    ULONGLONG RetryTime;
    BOOL Wanted;
} VOLUME;

static VOLUME Volumes[VOLUME_COUNT];
static HANDLE BuildEvent, BuildThread, Stopping;

static HANDLE
OpenVolume(ULONG Index)
{
    WCHAR Path[] = L"\\\\.\\A:";

    Path[4] += (WCHAR)Index;
    return CreateFileW(Path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
}

static BOOL
IsIndexed(ULONG Index)
{
    WCHAR Root[] = L"A:\\", FileSystem[16];

    Root[0] += (WCHAR)Index;
    /* TODO: volumes with another file system have no change journal and need a walk through their folders */
    return GetDriveTypeW(Root) == DRIVE_FIXED &&
           GetVolumeInformationW(Root, NULL, 0, NULL, NULL, NULL, FileSystem, ARRAYSIZE(FileSystem)) && !lstrcmpiW(FileSystem, L"NTFS");
}

static BOOL
QueryJournal(HANDLE Handle, USN_JOURNAL_DATA_V0 *Journal)
{
    CREATE_USN_JOURNAL_DATA Create = { JOURNAL_BYTES, JOURNAL_BYTES / 4 };
    DWORD Size;

    if (DeviceIoControl(Handle, FSCTL_QUERY_USN_JOURNAL, NULL, 0, Journal, sizeof(*Journal), &Size, NULL))
        return TRUE;
    return GetLastError() == ERROR_JOURNAL_NOT_ACTIVE &&
           DeviceIoControl(Handle, FSCTL_CREATE_USN_JOURNAL, &Create, sizeof(Create), NULL, 0, &Size, NULL) &&
           DeviceIoControl(Handle, FSCTL_QUERY_USN_JOURNAL, NULL, 0, Journal, sizeof(*Journal), &Size, NULL);
}

static BOOL
ReadRootReference(ULONG Index, ULONGLONG *Reference)
{
    BY_HANDLE_FILE_INFORMATION Information;
    WCHAR Root[] = L"A:\\";
    HANDLE Handle;
    BOOL Read;

    Root[0] += (WCHAR)Index;
    Handle = CreateFileW(Root, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (Handle == INVALID_HANDLE_VALUE)
        return FALSE;
    Read = GetFileInformationByHandle(Handle, &Information);
    CloseHandle(Handle);
    if (Read)
        *Reference = ((ULONGLONG)Information.nFileIndexHigh << 32) | Information.nFileIndexLow;
    return Read;
}

static void
LinksChanged(void *Context, SEARCH_NAMES *Names, uint64_t Reference)
{
    UNICODE_STRING Name = { sizeof(Reference), sizeof(Reference), (PWSTR)&Reference };
    DECLSPEC_ALIGN(8) BYTE Buffer[sizeof(USN_RECORD_V2) + 256 * sizeof(WCHAR)];
    PUSN_RECORD_V2 Record = (PUSN_RECORD_V2)Buffer;
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Status;
    HANDLE File;
    DWORD Size = 0;

    SearchNamesRemove(Names, Reference);
    InitializeObjectAttributes(&Attributes, &Name, 0, (HANDLE)Context, NULL);
    if (NtOpenFile(&File, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Attributes, &Status, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   FILE_OPEN_BY_FILE_ID | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT) != STATUS_SUCCESS)
    {
        return;
    }
    if (DeviceIoControl(File, FSCTL_READ_FILE_USN_DATA, NULL, 0, Buffer, sizeof(Buffer), &Size, NULL) && Size >= sizeof(*Record))
    {
        Record->Reason = 0;
        SearchNamesApply(Names, Record, Size, LinksChanged, Context);
    }
    CloseHandle(File);
}

static SEARCH_NAMES *
ReadNames(ULONG Index, HANDLE Handle)
{
    MFT_ENUM_DATA_V0 Input = { 0, 0, MAXLONGLONG };
    ULONGLONG Root, *Buffer;
    SEARCH_NAMES *Names;
    DWORD Size, Error = ERROR_SUCCESS;

    if (!ReadRootReference(Index, &Root))
        return NULL;
    Names = SearchNamesCreate(Root);
    Buffer = HeapAlloc(GetProcessHeap(), 0, ENUM_BYTES);
    while (Names && Buffer && Error == ERROR_SUCCESS)
    {
        if (WaitForSingleObject(Stopping, 0) == WAIT_OBJECT_0)
            Error = ERROR_CANCELLED;
        else if (!DeviceIoControl(Handle, FSCTL_ENUM_USN_DATA, &Input, sizeof(Input), Buffer, ENUM_BYTES, &Size, NULL))
            Error = GetLastError();
        else if (Size < sizeof(*Buffer) || *Buffer <= Input.StartFileReferenceNumber ||
                 !SearchNamesApply(Names, Buffer + 1, Size - sizeof(*Buffer), LinksChanged, Handle))
            Error = ERROR_INVALID_DATA;
        else
            Input.StartFileReferenceNumber = *Buffer;
    }
    HeapFree(GetProcessHeap(), 0, Buffer);
    if (Error != ERROR_HANDLE_EOF)
    {
        DPRINT1("The names of volume %c: were not read, error %lu\n", (char)('A' + Index), Error);
        SearchNamesDelete(Names);
        return NULL;
    }
    return Names;
}

static void
BuildVolume(ULONG Index)
{
    HANDLE Handle = OpenVolume(Index);
    USN_JOURNAL_DATA_V0 Journal;
    SEARCH_NAMES *Names = NULL;

    /* The journal is asked first, so that nothing that changes meanwhile is missed */
    if (Handle != INVALID_HANDLE_VALUE)
    {
        if (QueryJournal(Handle, &Journal))
            Names = ReadNames(Index, Handle);
        CloseHandle(Handle);
    }
    EnterCriticalSection(&Volumes[Index].Lock);
    SearchNamesDelete(Volumes[Index].Names);
    Volumes[Index].Names = Names;
    Volumes[Index].Wanted = FALSE;
    if (Names)
    {
        Volumes[Index].JournalId = Journal.UsnJournalID;
        Volumes[Index].NextUsn = Journal.NextUsn;
    }
    Volumes[Index].RetryTime = Names ? 0 : GetTickCount64() + RETRY_MS;
    LeaveCriticalSection(&Volumes[Index].Lock);
}

static DWORD WINAPI
BuildThreadProc(PVOID Parameter)
{
    HANDLE Events[] = { Stopping, BuildEvent };
    ULONG i;

    UNREFERENCED_PARAMETER(Parameter);
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    while (WaitForMultipleObjects(ARRAYSIZE(Events), Events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1)
    {
        for (i = 0; i < VOLUME_COUNT; i++)
        {
            if (InterlockedCompareExchange((LONG *)&Volumes[i].Wanted, TRUE, TRUE))
                BuildVolume(i);
        }
        /* The names are only read again when somebody searches */
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
    }
    return 0;
}

/* FALSE when the names have to be read again from the start */
static BOOL
ReadChanges(VOLUME *Volume, HANDLE Handle)
{
    READ_USN_JOURNAL_DATA_V0 Input = { Volume->NextUsn, NAME_REASONS, FALSE, 0, 0, Volume->JournalId };
    USN_JOURNAL_DATA_V0 Journal;
    USN *Buffer;
    BOOL Read = TRUE;
    DWORD Size;

    if (!Volume->Names || !QueryJournal(Handle, &Journal) || Journal.UsnJournalID != Volume->JournalId || Journal.FirstUsn > Volume->NextUsn)
        return FALSE;
    if (Journal.NextUsn == Volume->NextUsn)
        return TRUE;
    Buffer = HeapAlloc(GetProcessHeap(), 0, CHANGE_BYTES);
    if (!Buffer)
        return FALSE;
    while (Read && Input.StartUsn < Journal.NextUsn)
    {
        Read = DeviceIoControl(Handle, FSCTL_READ_USN_JOURNAL, &Input, sizeof(Input), Buffer, CHANGE_BYTES, &Size, NULL) &&
               Size >= sizeof(*Buffer) && *Buffer > Input.StartUsn &&
               SearchNamesApply(Volume->Names, Buffer + 1, Size - sizeof(*Buffer), LinksChanged, Handle);
        if (Read)
            Input.StartUsn = *Buffer;
    }
    Volume->NextUsn = Input.StartUsn;
    HeapFree(GetProcessHeap(), 0, Buffer);
    return Read;
}

BOOL
VolumesUpdate(HANDLE Handles[VOLUME_COUNT])
{
    DWORD Drives = GetLogicalDrives();
    BOOL Incomplete = FALSE;
    ULONG i;

    for (i = 0; i < VOLUME_COUNT; i++)
    {
        VOLUME *Volume = &Volumes[i];

        Handles[i] = (Drives & (1 << i)) && IsIndexed(i) ? OpenVolume(i) : INVALID_HANDLE_VALUE;
        EnterCriticalSection(&Volume->Lock);
        if (Handles[i] == INVALID_HANDLE_VALUE)
        {
            SearchNamesDelete(Volume->Names);
            Volume->Names = NULL;
        }
        else if (!Volume->Wanted && GetTickCount64() >= Volume->RetryTime && !ReadChanges(Volume, Handles[i]))
        {
            Volume->Wanted = TRUE;
            SetEvent(BuildEvent);
        }
        if (Volume->Wanted && Handles[i] != INVALID_HANDLE_VALUE)
            Incomplete = TRUE;
        LeaveCriticalSection(&Volume->Lock);
    }
    return Incomplete;
}

static BOOL
AddFile(FOUND_FILE *Files, ULONG *Count, ULONG Limit, ULONG Index, PCWSTR Path, int Score, unsigned Flags)
{
    SIZE_T Length = lstrlenW(Path) + 3;
    FOUND_FILE File = { NULL, Score, Flags };
    ULONG Position;

    if (*Count == Limit && Score <= Files[Limit - 1].Score)
        return FALSE;
    File.Path = HeapAlloc(GetProcessHeap(), 0, Length * sizeof(WCHAR));
    if (!File.Path)
        return FALSE;
    StringCchPrintfW(File.Path, Length, L"%c:%s", (WCHAR)(L'A' + Index), Path);
    if (*Count == Limit)
        HeapFree(GetProcessHeap(), 0, Files[--*Count].Path);
    for (Position = (*Count)++; Position && Files[Position - 1].Score < Score; Position--)
        Files[Position] = Files[Position - 1];
    Files[Position] = File;
    return TRUE;
}

typedef struct _VOLUME_SEARCH
{
    const SEARCH_QUERY *Query;
    FOUND_FILE *Files;
    ULONG Count;
    ULONG Limit;
    HANDLE Pipe;
    ULONGLONG EndTime;
    BOOL Ended;
    VOLUME_ACCESS Access;
    SEARCH_HIT Hits[HIT_COUNT];
    uint64_t Folders[FOLDER_LIMIT];
    WCHAR Path[PATH_CHARS];
} VOLUME_SEARCH;

static BOOL
HasEnded(VOLUME_SEARCH *Search)
{
    if (!Search->Ended)
    {
        Search->Ended = GetTickCount64() >= Search->EndTime || WaitForSingleObject(Stopping, 0) == WAIT_OBJECT_0 ||
                        !PeekNamedPipe(Search->Pipe, NULL, 0, NULL, NULL, NULL);
    }
    return Search->Ended;
}

/* Refused names do not count, so the search goes on until there are enough files or no more names */
static void
FindInVolume(VOLUME_SEARCH *Search, ULONG Index, HANDLE Handle)
{
    VOLUME *Volume = &Volumes[Index];
    SIZE_T Found = HIT_COUNT, i;
    SEARCH_HIT After;
    BOOL First = TRUE;
    ULONG Taken = 0;

    ZeroMemory(&Search->Access, sizeof(Search->Access));
    Search->Access.Volume = Handle;
    while (Found == HIT_COUNT && !HasEnded(Search))
    {
        EnterCriticalSection(&Volume->Lock);
        Found = Volume->Names ? SearchNamesFind(Volume->Names, Search->Query, First ? NULL : &After, Search->Hits, HIT_COUNT) : 0;
        LeaveCriticalSection(&Volume->Lock);
        for (i = 0; i < Found; i++)
        {
            const SEARCH_HIT *Hit = &Search->Hits[i];
            unsigned Flags = 0;
            SIZE_T Depth;

            if (i % 16 == 15 && HasEnded(Search))
                return;
            EnterCriticalSection(&Volume->Lock);
            Depth = Volume->Names ? SearchNamesPath(Volume->Names, Hit->Record, Search->Path, PATH_CHARS, Search->Folders, FOLDER_LIMIT, &Flags) : 0;
            LeaveCriticalSection(&Volume->Lock);
            if (!Depth || !AccessMaySee(&Search->Access, Search->Path, Search->Folders, Depth))
                continue;
            /* The names come in the order of their score, so none of the others can be better */
            if (!AddFile(Search->Files, &Search->Count, Search->Limit, Index, Search->Path, Hit->Score, Flags) || ++Taken == Search->Limit)
                return;
        }
        if (Found)
            After = Search->Hits[Found - 1];
        First = FALSE;
    }
}

ULONG
VolumesFind(const HANDLE Handles[VOLUME_COUNT], const SEARCH_QUERY *Query, FOUND_FILE *Files, ULONG Limit, HANDLE Pipe, BOOL *Ended)
{
    VOLUME_SEARCH *Search = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Search));
    ULONG Count, i;

    *Ended = TRUE;
    if (!Search)
        return 0;
    Search->Query = Query;
    Search->Files = Files;
    Search->Limit = Limit;
    Search->Pipe = Pipe;
    Search->EndTime = GetTickCount64() + SEARCH_MS;
    for (i = 0; i < VOLUME_COUNT; i++)
    {
        if (Handles[i] != INVALID_HANDLE_VALUE)
            FindInVolume(Search, i, Handles[i]);
    }
    Count = Search->Count;
    *Ended = Search->Ended;
    HeapFree(GetProcessHeap(), 0, Search);
    return Count;
}

BOOL
VolumesStart(HANDLE StopEvent)
{
    HANDLE Handles[VOLUME_COUNT];
    ULONG i;

    Stopping = StopEvent;
    for (i = 0; i < VOLUME_COUNT; i++)
        InitializeCriticalSection(&Volumes[i].Lock);
    BuildEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    BuildThread = BuildEvent ? CreateThread(NULL, 0, BuildThreadProc, NULL, 0, NULL) : NULL;
    if (!BuildThread)
        return FALSE;
    VolumesUpdate(Handles);
    for (i = 0; i < VOLUME_COUNT; i++)
    {
        if (Handles[i] != INVALID_HANDLE_VALUE)
            CloseHandle(Handles[i]);
    }
    return TRUE;
}

void
VolumesStop(void)
{
    ULONG i;

    if (BuildThread)
    {
        WaitForSingleObject(BuildThread, INFINITE);
        CloseHandle(BuildThread);
    }
    if (BuildEvent)
        CloseHandle(BuildEvent);
    for (i = 0; i < VOLUME_COUNT; i++)
    {
        SearchNamesDelete(Volumes[i].Names);
        DeleteCriticalSection(&Volumes[i].Lock);
    }
}
