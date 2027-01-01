/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The query and set services return only with the final result of a request that was pending
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

#include "IoLateQuery.h"

typedef enum
{
    QueryFile,
    SetFile,
    QueryVolume,
    SetVolume,
    ServiceCount
} SERVICE;

typedef struct
{
    SERVICE Service;
    HANDLE File;
    NTSTATUS Status;
    IO_STATUS_BLOCK IoStatus;
    /* What the service had delivered at the moment it returned */
    IO_STATUS_BLOCK SeenIoStatus;
    union
    {
        FILE_STANDARD_INFORMATION Standard;
        FILE_BASIC_INFORMATION Basic;
        FILE_FS_SIZE_INFORMATION Size;
        FILE_FS_LABEL_INFORMATION Label;
        UCHAR Bytes[64];
    } Buffer, SeenBuffer;
} REQUEST;

/* Every request has its own memory, which stays valid even if a service returns too early */
static REQUEST Requests[2][ServiceCount][2];

static
DWORD
WINAPI
RequestThread(
    _In_ PVOID Parameter)
{
    REQUEST *Request = Parameter;

    switch (Request->Service)
    {
        case QueryFile:
            Request->Status = NtQueryInformationFile(Request->File, &Request->IoStatus, &Request->Buffer,
                                                     sizeof(Request->Buffer.Standard), FileStandardInformation);
            break;
        case SetFile:
            Request->Status = NtSetInformationFile(Request->File, &Request->IoStatus, &Request->Buffer,
                                                   sizeof(Request->Buffer.Basic), FileBasicInformation);
            break;
        case QueryVolume:
            Request->Status = NtQueryVolumeInformationFile(Request->File, &Request->IoStatus, &Request->Buffer,
                                                           sizeof(Request->Buffer.Size), FileFsSizeInformation);
            break;
        default:
            Request->Status = NtSetVolumeInformationFile(Request->File, &Request->IoStatus, &Request->Buffer,
                                                         sizeof(Request->Buffer.Label), FileFsLabelInformation);
            break;
    }
    Request->SeenIoStatus = Request->IoStatus;
    Request->SeenBuffer = Request->Buffer;
    return 0;
}

static
BOOL
TestRequest(
    _In_ HANDLE File,
    _In_ BOOL Asynchronous,
    _In_ SERVICE Service,
    _In_ BOOL Fail)
{
    static const PCSTR Names[] = { "query file", "set file", "query volume", "set volume" };
    static const ULONG Lengths[] = { sizeof(FILE_STANDARD_INFORMATION), 0, sizeof(FILE_FS_SIZE_INFORMATION), 0 };
    REQUEST *Request = &Requests[Asynchronous][Service][Fail];
    NTSTATUS Expected = Fail ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_SUCCESS;
    ULONG Length = Fail ? 0 : Lengths[Service];
    ULONG Index, Wrong = 0;
    HANDLE Thread;
    DWORD Error, Wait;

    Request->Service = Service;
    Request->File = File;
    RtlFillMemory(&Request->IoStatus, sizeof(Request->IoStatus), 0x5A);
    if (Service == QueryFile || Service == QueryVolume)
        RtlFillMemory(&Request->Buffer, sizeof(Request->Buffer), 0x5A);

    Thread = CreateThread(NULL, 0, RequestThread, Request, 0, NULL);
    ok(Thread != NULL, "No thread: %lu\n", GetLastError());
    if (!Thread)
        return FALSE;

    /* The driver keeps the request until it is told to complete it, so an early return can only report "pending" */
    Error = KmtSendToDriver(IOCTL_LATE_QUERY_WAIT);
    ok(Error == ERROR_SUCCESS, "%s, asynchronous %d: the request did not arrive: %lu\n", Names[Service], Asynchronous, Error);
    Error = KmtSendToDriver(Fail ? IOCTL_LATE_QUERY_FAIL : IOCTL_LATE_QUERY_SUCCEED);
    ok_eq_int(Error, ERROR_SUCCESS);

    Wait = WaitForSingleObject(Thread, 10000);
    ok(Wait == WAIT_OBJECT_0, "%s, asynchronous %d: the service did not return\n", Names[Service], Asynchronous);
    CloseHandle(Thread);
    if (Wait != WAIT_OBJECT_0)
        return FALSE;

    ok(Request->Status == Expected, "%s, asynchronous %d: returned 0x%08lx, expected 0x%08lx\n",
       Names[Service], Asynchronous, Request->Status, Expected);
    ok(Request->SeenIoStatus.Status == Expected, "%s, asynchronous %d: status block 0x%08lx, expected 0x%08lx\n",
       Names[Service], Asynchronous, Request->SeenIoStatus.Status, Expected);
    ok(Request->SeenIoStatus.Information == Length, "%s, asynchronous %d: %Iu bytes, expected %lu\n",
       Names[Service], Asynchronous, Request->SeenIoStatus.Information, Length);
    for (Index = 0; Index < Length; Index++)
        Wrong += Request->SeenBuffer.Bytes[Index] != LATE_QUERY_FILL;
    ok(Wrong == 0, "%s, asynchronous %d: %lu bytes are not the answer\n", Names[Service], Asynchronous, Wrong);
    return TRUE;
}

START_TEST(IoLateQuery)
{
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\Kmtest-IoLateQuery");
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status;
    HANDLE File;
    ULONG Asynchronous, Service;
    BOOL Finished = TRUE;
    DWORD Error = KmtLoadAndOpenDriver(L"IoLateQuery", FALSE);

    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;

    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    for (Asynchronous = 0; Finished && Asynchronous < 2; Asynchronous++)
    {
        Status = NtOpenFile(&File, FILE_GENERIC_READ | FILE_GENERIC_WRITE, &Attributes, &IoStatus,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, Asynchronous ? 0 : FILE_SYNCHRONOUS_IO_NONALERT);
        ok_eq_hex(Status, STATUS_SUCCESS);
        if (skip(NT_SUCCESS(Status), "The device could not be opened\n"))
            continue;
        for (Service = 0; Finished && Service < ServiceCount; Service++)
        {
            Finished = TestRequest(File, Asynchronous, Service, FALSE) &&
                       TestRequest(File, Asynchronous, Service, TRUE);
        }
        if (Finished)
            NtClose(File);
    }

    /* A request that never ended still uses the driver */
    if (!Finished)
        return;
    KmtCloseDriver();
    KmtUnloadDriver();
}
