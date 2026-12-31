/*
 * PROJECT:     LiberNT kernel-mode tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A query about a file has its answer when NtQueryInformationFile returns, however the file was opened
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <kmt_test.h>

static
VOID
TestQueries(
    _In_ ULONG Options)
{
    static const WCHAR Expected[] = L"\\late";
    struct
    {
        FILE_NAME_INFORMATION Name;
        WCHAR Rest[16];
    } Buffer;
    UNICODE_STRING Name = RTL_CONSTANT_STRING(L"\\Device\\Kmtest-IoLateQuery");
    OBJECT_ATTRIBUTES Attributes;
    FILE_STANDARD_INFORMATION Standard;
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status;
    HANDLE File;

    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtOpenFile(&File, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Attributes, &IoStatus, FILE_SHARE_READ | FILE_SHARE_WRITE, Options);
    ok_eq_hex(Status, STATUS_SUCCESS);
    if (skip(NT_SUCCESS(Status), "The device could not be opened\n"))
        return;

    RtlFillMemory(&Buffer, sizeof(Buffer), 0x5A);
    RtlFillMemory(&IoStatus, sizeof(IoStatus), 0x5A);
    Status = NtQueryInformationFile(File, &IoStatus, &Buffer, sizeof(Buffer), FileNameInformation);
    ok_eq_hex(Status, STATUS_SUCCESS);
    ok_eq_hex(IoStatus.Status, STATUS_SUCCESS);
    ok_eq_ulongptr(IoStatus.Information, FIELD_OFFSET(FILE_NAME_INFORMATION, FileName) + sizeof(Expected) - sizeof(WCHAR));
    ok_eq_ulong(Buffer.Name.FileNameLength, (ULONG)(sizeof(Expected) - sizeof(WCHAR)));
    ok(RtlEqualMemory(Buffer.Name.FileName, Expected, sizeof(Expected) - sizeof(WCHAR)), "The name is not in the buffer\n");

    Status = NtQueryInformationFile(File, &IoStatus, &Standard, sizeof(Standard), FileStandardInformation);
    ok_eq_hex(Status, STATUS_OBJECT_NAME_NOT_FOUND);

    /* A request that is still under way must not outlive the buffers of this function */
    WaitForSingleObject(File, 10000);
    NtClose(File);
}

START_TEST(IoLateQuery)
{
    DWORD Error = KmtLoadDriver(L"IoLateQuery", FALSE);

    ok_eq_int(Error, ERROR_SUCCESS);
    if (Error)
        return;
    TestQueries(FILE_SYNCHRONOUS_IO_NONALERT);
    TestQueries(0);
    KmtUnloadDriver();
}
