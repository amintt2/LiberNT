/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a socket opens transports only, not files or other devices
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <disposable.h>

static
VOID
TestRefused(
    _In_ PCSTR Caller,
    _In_ PCWSTR Name)
{
    NTSTATUS Status;
    HANDLE Socket;

    Status = AfdOpenTransport(Name, AFD_ENDPOINT_CONNECTIONLESS, &Socket);
    ok(!NT_SUCCESS(Status), "%s: %S gave a socket\n", Caller, Name);
    if (!NT_SUCCESS(Status))
        return;

    /* An AFD without the check sends requests of a transport to this device */
    if (IsDisposableMachine())
    {
        Status = AfdBindLoopback(Socket);
        ok(!NT_SUCCESS(Status), "%s: %S was bound\n", Caller, Name);
    }
    NtClose(Socket);
}

static
BOOL
CreatePrivateDirectory(
    _In_ PCWSTR Parent,
    _Out_writes_(Count) PWSTR Path,
    _In_ ULONG Count)
{
    ULONG i, Seed = GetTickCount();
    int Length;

    for (i = 0; i < 100; i++)
    {
        Length = _snwprintf(Path, Count, L"%safdname-%lx-%lx", Parent, GetCurrentProcessId(), Seed + i);
        if (Length < 0 || (ULONG)Length >= Count)
        {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return FALSE;
        }
        if (CreateDirectoryW(Path, NULL))
            return TRUE;
        if (GetLastError() != ERROR_ALREADY_EXISTS)
            return FALSE;
    }
    return FALSE;
}

static
VOID
TestPath(
    _In_ PCSTR Caller,
    _In_ PCWSTR Volume,
    _In_ PCWSTR Path)
{
    WCHAR Name[2 * MAX_PATH];
    int Length;

    Length = _snwprintf(Name, RTL_NUMBER_OF(Name), L"\\??\\%s", Path);
    ok(Length > 0 && Length < (int)RTL_NUMBER_OF(Name), "%s: %S is too long\n", Caller, Path);
    if (Length > 0 && Length < (int)RTL_NUMBER_OF(Name))
        TestRefused(Caller, Name);

    Length = _snwprintf(Name, RTL_NUMBER_OF(Name), L"%s%s", Volume, Path + 2);
    ok(Length > 0 && Length < (int)RTL_NUMBER_OF(Name), "%s: %S is too long\n", Caller, Path);
    if (Length > 0 && Length < (int)RTL_NUMBER_OF(Name))
        TestRefused(Caller, Name);
}

static
VOID
TestFiles(
    _In_ PCSTR Caller,
    _In_ PCWSTR Parent)
{
    WCHAR Directory[MAX_PATH], Missing[MAX_PATH], Present[MAX_PATH], Volume[MAX_PATH], Drive[3];
    HANDLE File;
    int Length;

    lstrcpynW(Drive, Parent, RTL_NUMBER_OF(Drive));
    if (!QueryDosDeviceW(Drive, Volume, RTL_NUMBER_OF(Volume)))
    {
        skip("%s: %S has no device\n", Caller, Drive);
        return;
    }
    if (!CreatePrivateDirectory(Parent, Directory, RTL_NUMBER_OF(Directory)))
    {
        ok(FALSE, "%s: no directory in %S: %lu\n", Caller, Parent, GetLastError());
        return;
    }

    Length = _snwprintf(Missing, RTL_NUMBER_OF(Missing), L"%s\\missing", Directory);
    if (Length > 0 && Length < (int)RTL_NUMBER_OF(Missing))
        Length = _snwprintf(Present, RTL_NUMBER_OF(Present), L"%s\\present", Directory);
    if (Length <= 0 || Length >= (int)RTL_NUMBER_OF(Present))
    {
        skip("%s: %S is too long\n", Caller, Directory);
        goto remove;
    }

    TestPath(Caller, Volume, Missing);
    if (GetFileAttributesW(Missing) != INVALID_FILE_ATTRIBUTES)
    {
        ok(FALSE, "%s: the socket created %S\n", Caller, Missing);
        DeleteFileW(Missing);
    }

    File = CreateFileW(Present, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    ok(File != INVALID_HANDLE_VALUE, "%s: no file %S: %lu\n", Caller, Present, GetLastError());
    if (File != INVALID_HANDLE_VALUE)
    {
        CloseHandle(File);
        TestPath(Caller, Volume, Present);
        ok(DeleteFileW(Present), "%s: %S was not deleted: %lu\n", Caller, Present, GetLastError());
    }
    TestRefused(Caller, Volume);

remove:
    ok(RemoveDirectoryW(Directory), "%s: %S was not removed: %lu\n", Caller, Directory, GetLastError());
}

/* The handle to the address is for the options of the socket only */
static
VOID
TestHandleAccess(
    _In_ PCSTR Caller,
    _In_ HANDLE Socket)
{
    ULONG Which = AFD_ADDRESS_HANDLE;
    AFD_TDI_HANDLE_DATA Handles = { NULL, NULL };
    OBJECT_BASIC_INFORMATION Information;
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status;
    HANDLE Event;

    Status = NtCreateEvent(&Event, EVENT_ALL_ACCESS, NULL, NotificationEvent, FALSE);
    ok(Status == STATUS_SUCCESS, "%s: NtCreateEvent returned %#lx\n", Caller, Status);
    if (!NT_SUCCESS(Status))
        return;
    Status = NtDeviceIoControlFile(Socket, Event, NULL, NULL, &IoStatus, IOCTL_AFD_GET_TDI_HANDLES, &Which, sizeof(Which),
                                   &Handles, sizeof(Handles));
    if (Status == STATUS_PENDING)
    {
        NtWaitForSingleObject(Event, FALSE, NULL);
        Status = IoStatus.Status;
    }
    NtClose(Event);
    ok(Status == STATUS_SUCCESS, "%s: the handles returned %#lx\n", Caller, Status);
    if (!NT_SUCCESS(Status) || !Handles.TdiAddressHandle)
        return;

    Status = NtQueryObject(Handles.TdiAddressHandle, ObjectBasicInformation, &Information, sizeof(Information), NULL);
    ok(Status == STATUS_SUCCESS, "%s: NtQueryObject returned %#lx\n", Caller, Status);
    if (NT_SUCCESS(Status))
    {
        ok(Information.GrantedAccess == (FILE_WRITE_DATA | SYNCHRONIZE), "%s: the address has the access %#lx\n", Caller,
           Information.GrantedAccess);
    }
    NtClose(Handles.TdiAddressHandle);
}

static
VOID
TestCaller(
    _In_ PCSTR Caller,
    _In_ PCWSTR Directory)
{
    static const PCWSTR Refused[] =
    {
        L"\\??\\GLOBALROOT\\Device\\Udp",
        L"\\??\\GLOBALROOT\\Device\\RawIp\\1",
        L"Device\\Udp",
        L"\\Device",
        L"\\Device\\",
        L"\\Device\\\\Udp",
        L"\\Device\\UdpX",
        L"\\Device\\Null",
        L"\\Device\\NamedPipe\\afdname",
        L"\\Device\\Mup\\localhost\\afdname",
        L"\\Device\\Afd\\Endpoint",
        L"\\Device\\Ip",
    };
    static const PCWSTR Accepted[] =
    {
        L"\\Device\\Udp",
        L"\\DEVICE\\udp",
        L"\\Device\\Tcp",
        L"\\Device\\Udp6",
        L"\\Device\\Tcp6",
        L"\\Device\\Afunix",
        L"\\Device\\BthTdi",
    };
    static const int Families[] = { AF_INET, AF_INET6, AF_UNIX };
    NTSTATUS Status;
    HANDLE Handle;
    SOCKET Socket;
    ULONG i;

    for (i = 0; i < RTL_NUMBER_OF(Refused); i++)
        TestRefused(Caller, Refused[i]);
    TestFiles(Caller, Directory);

    for (i = 0; i < RTL_NUMBER_OF(Accepted); i++)
    {
        Status = AfdOpenTransport(Accepted[i], AFD_ENDPOINT_CONNECTIONLESS, &Handle);
        ok(Status == STATUS_SUCCESS, "%s: %S returned %#lx\n", Caller, Accepted[i], Status);
        if (!NT_SUCCESS(Status))
            continue;
        if (i < 2)
        {
            Status = AfdBindLoopback(Handle);
            ok(Status == STATUS_SUCCESS, "%s: the bind of %S returned %#lx\n", Caller, Accepted[i], Status);
            if (NT_SUCCESS(Status))
                TestHandleAccess(Caller, Handle);
        }
        NtClose(Handle);
    }

    for (i = 0; i < RTL_NUMBER_OF(Families); i++)
    {
        Socket = socket(Families[i], SOCK_STREAM, 0);
        ok(Socket != INVALID_SOCKET, "%s: family %d failed with %d\n", Caller, Families[i], WSAGetLastError());
        if (Socket != INVALID_SOCKET)
            closesocket(Socket);
    }
}

START_TEST(transportname)
{
    UCHAR Admins[SECURITY_MAX_SID_SIZE];
    SID_AND_ATTRIBUTES DenyOnly = { Admins, 0 };
    HANDLE Token, Restricted = NULL;
    DWORD Size = sizeof(Admins);
    WCHAR Directory[MAX_PATH];
    BOOL Member = FALSE;
    WSADATA Data;
    int Result;

    ok(CreateWellKnownSid(WinBuiltinAdministratorsSid, NULL, Admins, &Size), "CreateWellKnownSid failed with %lu\n",
       GetLastError());
    if (!CheckTokenMembership(NULL, Admins, &Member) || !Member)
    {
        skip("The test needs an administrator\n");
        return;
    }
    Size = GetTempPathW(RTL_NUMBER_OF(Directory), Directory);
    ok(Size != 0 && Size < RTL_NUMBER_OF(Directory), "GetTempPathW returned %lu\n", Size);
    if (Size == 0 || Size >= RTL_NUMBER_OF(Directory))
        return;
    Result = WSAStartup(MAKEWORD(2, 2), &Data);
    ok(Result == 0, "WSAStartup failed with %d\n", Result);
    if (Result != 0)
        return;

    TestCaller("Administrator", Directory);

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token))
    {
        ok(CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, 1, &DenyOnly, 0, NULL, 0, NULL, &Restricted),
           "CreateRestrictedToken failed with %lu\n", GetLastError());
        CloseHandle(Token);
    }
    if (Restricted && ImpersonateLoggedOnUser(Restricted))
    {
        TestCaller("Ordinary user", Directory);
        ok(RevertToSelf(), "RevertToSelf failed with %lu\n", GetLastError());
    }
    else
    {
        ok(FALSE, "No ordinary user: %lu\n", GetLastError());
    }

    if (Restricted)
        CloseHandle(Restricted);
    WSACleanup();
}
