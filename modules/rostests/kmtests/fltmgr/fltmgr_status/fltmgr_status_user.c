/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The query and set services report the final status, also when a filter changed it after an inline completion
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

#include "fltmgr_status.h"

typedef enum
{
    QueryFile,
    SetFile,
    QueryVolume,
    SetEa,
    Unlock,
    ServiceCount
} SERVICE;

typedef struct
{
    SERVICE Service;
    HANDLE File;
    NTSTATUS Status;
    IO_STATUS_BLOCK IoStatus;
    FILE_STANDARD_INFORMATION Standard;
    FILE_BASIC_INFORMATION Basic;
    FILE_FS_SIZE_INFORMATION Size;
    union
    {
        FILE_FULL_EA_INFORMATION Ea;
        UCHAR EaBuffer[32];
    };
} REQUEST;

/* A service that never returns keeps using its request */
static REQUEST Requests[2][2][ServiceCount];

static
DWORD
WINAPI
RequestThread(
    _In_ PVOID Parameter)
{
    REQUEST *Request = Parameter;
    LARGE_INTEGER Offset = { { 0 } }, Length = { { 1 } };

    switch (Request->Service)
    {
        case QueryFile:
            Request->Status = NtQueryInformationFile(Request->File, &Request->IoStatus, &Request->Standard,
                                                     sizeof(Request->Standard), FileStandardInformation);
            break;
        case SetFile:
            /* Zero members leave the file as it is */
            Request->Status = NtSetInformationFile(Request->File, &Request->IoStatus, &Request->Basic,
                                                   sizeof(Request->Basic), FileBasicInformation);
            break;
        case SetEa:
            Request->Ea.EaNameLength = 4;
            Request->Ea.EaValueLength = 1;
            RtlCopyMemory(Request->Ea.EaName, "TEST\0x", 6);
            Request->Status = NtSetEaFile(Request->File, &Request->IoStatus, &Request->Ea,
                                          FIELD_OFFSET(FILE_FULL_EA_INFORMATION, EaName) + 6);
            break;
        case Unlock:
            Request->Status = NtUnlockFile(Request->File, &Request->IoStatus, &Offset, &Length, 0);
            break;
        default:
            Request->Status = NtQueryVolumeInformationFile(Request->File, &Request->IoStatus, &Request->Size,
                                                           sizeof(Request->Size), FileFsSizeInformation);
            break;
    }
    return 0;
}

static
BOOL
TestFile(
    _In_ PCWSTR Suffix,
    _In_ BOOL Warning,
    _In_ BOOL Asynchronous)
{
    static const PCSTR Names[] = { "query file", "set file", "query volume", "set EA", "unlock" };
    NTSTATUS Expected = Warning ? STATUS_BUFFER_OVERFLOW : STATUS_ACCESS_DENIED;
    WCHAR Directory[MAX_PATH], Path[MAX_PATH + 64];
    REQUEST *Request;
    HANDLE File, Thread;
    OVERLAPPED Lock = { 0 };
    ULONG Service;
    DWORD Wait, Moved;

    GetTempPathW(RTL_NUMBER_OF(Directory), Directory);
    StringCbPrintfW(Path, sizeof(Path), L"%s%lu.%lu.%s", Directory, GetCurrentProcessId(), GetTickCount(), Suffix);
    File = CreateFileW(Path, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                       FILE_FLAG_DELETE_ON_CLOSE | (Asynchronous ? FILE_FLAG_OVERLAPPED : 0), NULL);
    ok(File != INVALID_HANDLE_VALUE, "%ls: error %lu\n", Path, GetLastError());
    if (File == INVALID_HANDLE_VALUE)
        return TRUE;

    for (Service = 0; Service < ServiceCount; Service++)
    {
        Request = &Requests[Warning][Asynchronous][Service];
        Request->Service = Service;
        Request->File = File;
        if (Service == Unlock)
        {
            /* An event of its own, because the file event also tells about other requests */
            Lock.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
            ok(LockFileEx(File, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &Lock) ||
               (GetLastError() == ERROR_IO_PENDING && GetOverlappedResult(File, &Lock, &Moved, TRUE)),
               "No lock: %lu\n", GetLastError());
            CloseHandle(Lock.hEvent);
        }
        Thread = CreateThread(NULL, 0, RequestThread, Request, 0, NULL);
        ok(Thread != NULL, "No thread: %lu\n", GetLastError());
        if (!Thread)
            break;
        Wait = WaitForSingleObject(Thread, 10000);
        CloseHandle(Thread);
        ok(Wait == WAIT_OBJECT_0, "%s, warning %d, asynchronous %d: the service did not return\n",
           Names[Service], Warning, Asynchronous);
        if (Wait != WAIT_OBJECT_0)
            return FALSE;

        if (Service == SetEa &&
            (Request->Status == STATUS_EAS_NOT_SUPPORTED || Request->Status == STATUS_INVALID_DEVICE_REQUEST))
        {
            skip(FALSE, "The file system has no extended attributes\n");
            continue;
        }
        ok(Request->Status == Expected, "%s, warning %d, asynchronous %d: returned 0x%08lx, expected 0x%08lx\n",
           Names[Service], Warning, Asynchronous, Request->Status, Expected);
        if (Warning)
        {
            ok(Request->IoStatus.Status == Expected, "%s, asynchronous %d: status block 0x%08lx\n",
               Names[Service], Asynchronous, Request->IoStatus.Status);
        }
    }
    CloseHandle(File);
    return TRUE;
}

START_TEST(FltMgrStatus)
{
    DWORD Error = KmtLoadAndOpenDriver(L"FltMgrStatus", TRUE);
    BOOL Finished;

    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;
    Error = KmtSendToDriver(IOCTL_FLTSTATUS_START);
    ok_eq_int(Error, ERROR_SUCCESS);
    Finished = Error ||
               (TestFile(FLTSTATUS_WARNING_SUFFIX, TRUE, FALSE) &&
                TestFile(FLTSTATUS_WARNING_SUFFIX, TRUE, TRUE) &&
                TestFile(FLTSTATUS_ERROR_SUFFIX, FALSE, FALSE) &&
                TestFile(FLTSTATUS_ERROR_SUFFIX, FALSE, TRUE));

    /* The filter cannot go while a request of its files has not ended */
    if (!Finished)
        return;
    KmtCloseDriver();
    KmtUnloadDriver();
}
