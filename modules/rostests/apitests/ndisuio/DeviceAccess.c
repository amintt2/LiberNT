/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the access to the NDISUIO device and for requests before an adapter is opened
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windows.h>
#include <disposable.h>
#include <winioctl.h>
#include <ndk/iofuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>
#include <ntddndis.h>
#include <nuiouser.h>

static
NTSTATUS
OpenDevice(PCWSTR Name, ACCESS_MASK Access, PHANDLE Handle)
{
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK IoStatus;
    UNICODE_STRING String;

    *Handle = NULL;
    RtlInitUnicodeString(&String, Name);
    InitializeObjectAttributes(&Attributes, &String, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtOpenFile(Handle, Access | SYNCHRONIZE, &Attributes, &IoStatus, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_SYNCHRONOUS_IO_NONALERT);
}

static
VOID
TestOpen(PCSTR Caller, NTSTATUS Expected)
{
    static const PCWSTR Names[] = { NDISUIO_DEVICE_NAME_NT, NDISUIO_DEVICE_NAME_NT L"\\x" };
    static const ACCESS_MASK Rights[] = { FILE_READ_ATTRIBUTES, GENERIC_READ, GENERIC_WRITE, GENERIC_READ | GENERIC_WRITE };
    NTSTATUS Status;
    HANDLE Device;
    ULONG i, j;

    for (i = 0; i < RTL_NUMBER_OF(Names); i++)
    {
        for (j = 0; j < RTL_NUMBER_OF(Rights); j++)
        {
            Status = OpenDevice(Names[i], Rights[j], &Device);
            ok(Status == Expected, "%s: opening %ls with 0x%lx returned 0x%lx\n", Caller, Names[i], Rights[j], Status);
            if (NT_SUCCESS(Status))
                NtClose(Device);
        }
    }
}

static
VOID
TestUnbound(VOID)
{
    NDISUIO_SET_OID Oid = { 0 };
    IO_STATUS_BLOCK IoStatus;
    LARGE_INTEGER Offset = { { 0 } };
    UCHAR Frame[64] = { 0 };
    NTSTATUS Status;
    HANDLE Device;

    Status = OpenDevice(NDISUIO_DEVICE_NAME_NT, GENERIC_READ, &Device);
    ok(Status == STATUS_SUCCESS, "Opening for reading returned 0x%lx\n", Status);
    if (NT_SUCCESS(Status))
    {
        Status = NtDeviceIoControlFile(Device, NULL, NULL, NULL, &IoStatus, IOCTL_NDISUIO_SET_OID_VALUE,
                                       &Oid, sizeof(Oid), NULL, 0);
        ok(Status == STATUS_ACCESS_DENIED, "Setting an OID without write access returned 0x%lx\n", Status);
        NtClose(Device);
    }

    Status = OpenDevice(NDISUIO_DEVICE_NAME_NT, GENERIC_READ | GENERIC_WRITE, &Device);
    ok(Status == STATUS_SUCCESS, "Opening for reading and writing returned 0x%lx\n", Status);
    if (!NT_SUCCESS(Status))
        return;
    Status = NtDeviceIoControlFile(Device, NULL, NULL, NULL, &IoStatus, IOCTL_NDISUIO_SET_OID_VALUE,
                                   &Oid, sizeof(Oid), NULL, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Setting an OID without an adapter returned 0x%lx\n", Status);

    /* A driver without the check stops the system here */
    if (!IsDisposableMachine())
    {
        NtClose(Device);
        return;
    }
    Status = NtReadFile(Device, NULL, NULL, NULL, &IoStatus, Frame, sizeof(Frame), &Offset, NULL);
    ok(Status == STATUS_INVALID_DEVICE_STATE, "Reading without an adapter returned 0x%lx\n", Status);
    Status = NtWriteFile(Device, NULL, NULL, NULL, &IoStatus, Frame, sizeof(Frame), &Offset, NULL);
    ok(Status == STATUS_INVALID_DEVICE_STATE, "Writing without an adapter returned 0x%lx\n", Status);
    NtClose(Device);
}

START_TEST(DeviceAccess)
{
    BYTE Admins[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES DenyOnly = { Admins, 0 };
    HANDLE Token, Device, Restricted = NULL;
    DWORD Size = sizeof(Admins);
    BOOL Member = FALSE;
    NTSTATUS Status;

    ok(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Size), "CreateWellKnownSid failed with %lu\n",
       GetLastError());
    if (!CheckTokenMembership(NULL, Admins, &Member) || !Member)
    {
        skip("The test needs an administrator\n");
        return;
    }
    Status = OpenDevice(NDISUIO_DEVICE_NAME_NT, FILE_READ_ATTRIBUTES, &Device);
    if (Status == STATUS_OBJECT_NAME_NOT_FOUND)
    {
        skip("The NDISUIO driver is not loaded\n");
        return;
    }
    if (NT_SUCCESS(Status))
        NtClose(Device);

    TestOpen("Administrator", STATUS_SUCCESS);

    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token))
    {
        ok(FALSE, "OpenProcessToken failed with %lu\n", GetLastError());
        return;
    }
    ok(CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &DenyOnly, 0, NULL, 0, NULL, &Restricted),
       "CreateRestrictedToken failed with %lu\n", GetLastError());
    CloseHandle(Token);
    if (!Restricted)
        return;
    if (ImpersonateLoggedOnUser(Restricted))
    {
        TestOpen("Ordinary user", STATUS_ACCESS_DENIED);
        ok(RevertToSelf(), "RevertToSelf failed with %lu\n", GetLastError());
    }
    else
    {
        ok(FALSE, "ImpersonateLoggedOnUser failed with %lu\n", GetLastError());
    }
    CloseHandle(Restricted);

    TestUnbound();
}
