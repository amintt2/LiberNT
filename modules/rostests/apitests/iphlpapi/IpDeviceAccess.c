/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check who can read and who can change the IP configuration
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <icmpapi.h>
#include <tcpioctl.h>
#include <tcpip_undoc.h>
#include <disposable.h>
#define NTOS_MODE_USER
#include <ndk/iofuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>

/* No interface has this number, so a request that is let through finds nothing to change */
#define NO_SUCH_INTERFACE 0x7FFFFFF0

static const PCWSTR Devices[] = {L"\\Device\\Ip", L"\\Device\\Ip6"};

static const struct
{
    ULONG Device;
    ULONG Code;
    ULONG Size;
    ULONG IndexOffset;
} Changes[] =
{
    {0, IOCTL_IP_SET_INTERFACE, sizeof(IP4_INTERFACE_INFO), FIELD_OFFSET(IP4_INTERFACE_INFO, Index)},
    {0, IOCTL_IP_SET_ROUTE, sizeof(IP4_ROUTE_INFO), FIELD_OFFSET(IP4_ROUTE_INFO, Index)},
    {0, IOCTL_IP_SET_ADDRESS, sizeof(IP4_ADDRESS_INFO), FIELD_OFFSET(IP4_ADDRESS_INFO, Index)},
    {1, IOCTL_IP6_SET_ADDRESS, sizeof(IP6_ADDRESS_SET), FIELD_OFFSET(IP6_ADDRESS_SET, Index)},
    {1, IOCTL_IP6_SET_ROUTE, sizeof(IP6_ROUTE_SET), FIELD_OFFSET(IP6_ROUTE_SET, Index)},
    {1, IOCTL_IP6_SET_INTERFACE, sizeof(IP6_INTERFACE_SET), FIELD_OFFSET(IP6_INTERFACE_SET, Index)},
    {1, IOCTL_IP6_SET_NEIGHBOR, sizeof(IP6_NEIGHBOR_SET), FIELD_OFFSET(IP6_NEIGHBOR_SET, Index)},
};

static BOOL Disposable;

static NTSTATUS
OpenName(HANDLE Root, PCWSTR Path, ACCESS_MASK Access, PHANDLE File)
{
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Iosb;
    UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, Root, NULL);
    return NtOpenFile(File, Access | SYNCHRONIZE, &Attributes, &Iosb, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_SYNCHRONOUS_IO_NONALERT);
}

static NTSTATUS
OpenDevice(ULONG Device, ACCESS_MASK Access, PHANDLE File)
{
    return OpenName(NULL, Devices[Device], Access, File);
}

/* Valid but for the interface, so that only STATUS_NOT_FOUND says that the driver knows the request and looked */
static NTSTATUS
SendChange(HANDLE File, ULONG Index)
{
    union
    {
        IP4_INTERFACE_INFO Interface;
        IP4_ADDRESS_INFO Address;
        IP6_INTERFACE_SET Interface6;
        IP6_ROUTE_SET Route6;
        UCHAR Bytes[512];
    } Data;
    IO_STATUS_BLOCK Iosb;

    C_ASSERT(sizeof(Data) >= sizeof(IP4_INTERFACE_INFO) && sizeof(Data) >= sizeof(IP6_INTERFACE_SET));
    ZeroMemory(&Data, sizeof(Data));
    if (Changes[Index].Code == IOCTL_IP_SET_INTERFACE)
        Data.Interface.BaseReachableTime = Data.Interface.RetransmitTime = 1000;
    else if (Changes[Index].Code == IOCTL_IP_SET_ADDRESS)
        Data.Address.Origin = IpPrefixOriginDhcp;
    *(PULONG)(Data.Bytes + Changes[Index].IndexOffset) = NO_SUCH_INTERFACE;
    return NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, Changes[Index].Code, &Data, Changes[Index].Size,
                                 &Data, Changes[Index].Size);
}

static VOID
CheckQueries(ULONG Device, HANDLE File, PCSTR Who)
{
    static ULONG Buffer[4096];
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;

    Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP_QUERY_PATHS, NULL, 0, Buffer, sizeof(Buffer));
    ok(Status == STATUS_SUCCESS || Status == STATUS_BUFFER_OVERFLOW, "%s: %S: paths returned %#lx\n", Who, Devices[Device], Status);
    if (Device == 1)
    {
        Buffer[0] = Ip6TableInterfaces;
        Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP6_QUERY_TABLE, Buffer, sizeof(ULONG),
                                       Buffer, sizeof(Buffer));
        ok(Status == STATUS_SUCCESS, "%s: the IPv6 interfaces returned %#lx\n", Who, Status);
    }
}

static VOID
CheckChanges(ULONG Device, HANDLE File, NTSTATUS Expected, PCSTR Who)
{
    NTSTATUS Status;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Changes); i++)
    {
        if (Changes[i].Device != Device)
            continue;
        Status = SendChange(File, i);
        ok(Status == Expected, "%s: change %lu returned %#lx, expected %#lx\n", Who, i, Status, Expected);
    }
}

/* A handle without write access reads everything and changes nothing, whoever has it */
static VOID
CheckReadOnly(PCSTR Who)
{
    static const ACCESS_MASK Access[] = {0, FILE_READ_DATA, GENERIC_READ, GENERIC_EXECUTE};
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;
    HANDLE File;
    ULONG Device, i;

    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        for (i = 0; i < ARRAYSIZE(Access); i++)
        {
            Status = OpenDevice(Device, Access[i], &File);
            ok(Status == STATUS_SUCCESS, "%s: %S: open for %#lx returned %#lx\n", Who, Devices[Device], Access[i], Status);
            if (!NT_SUCCESS(Status))
                continue;
            CheckQueries(Device, File, Who);
            CheckChanges(Device, File, STATUS_ACCESS_DENIED, Who);
            if (Disposable)
            {
                Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP_FLUSH_PATHS, NULL, 0, NULL, 0);
                ok(Status == STATUS_ACCESS_DENIED, "%s: %S: flush returned %#lx\n", Who, Devices[Device], Status);
            }
            NtClose(File);
        }
    }
}

/* The rights of the device also count for a name behind it and for an open relative to a handle with fewer rights */
static VOID
CheckOtherNames(BOOL MayWrite, PCSTR Who)
{
    static const struct
    {
        BOOL Relative;
        ACCESS_MASK RootAccess;
        PCWSTR Name;
    } Ways[] =
    {
        {FALSE, 0, L"\\x"},
        {FALSE, 0, L"\\"},
        {TRUE, 0, L""},
        {TRUE, 0, L"x"},
        {TRUE, GENERIC_READ, L""},
        {TRUE, GENERIC_READ, L"x"},
    };
    static const ACCESS_MASK WriteAccess[] = {FILE_WRITE_DATA, GENERIC_WRITE, FILE_READ_DATA | FILE_WRITE_DATA};
    WCHAR Path[32];
    NTSTATUS Status;
    HANDLE Root, File;
    ULONG Device, i, j;

    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        for (i = 0; i < ARRAYSIZE(Ways); i++)
        {
            Root = NULL;
            Path[0] = UNICODE_NULL;
            if (Ways[i].Relative)
            {
                Status = OpenDevice(Device, Ways[i].RootAccess, &Root);
                ok(Status == STATUS_SUCCESS, "%s: %S: way %lu: the first open returned %#lx\n",
                   Who, Devices[Device], i, Status);
                if (!NT_SUCCESS(Status))
                    continue;
            }
            else
            {
                wcscpy(Path, Devices[Device]);
            }
            wcscat(Path, Ways[i].Name);

            /* If this fails, the refusals below prove nothing */
            Status = OpenName(Root, Path, FILE_READ_DATA, &File);
            ok(Status == STATUS_SUCCESS, "%s: %S: way %lu: open for reading returned %#lx\n",
               Who, Devices[Device], i, Status);
            if (NT_SUCCESS(Status))
            {
                CheckChanges(Device, File, STATUS_ACCESS_DENIED, Who);
                NtClose(File);
            }
            for (j = 0; j < ARRAYSIZE(WriteAccess); j++)
            {
                Status = OpenName(Root, Path, WriteAccess[j], &File);
                ok(Status == (MayWrite ? STATUS_SUCCESS : STATUS_ACCESS_DENIED),
                   "%s: %S: way %lu: open for %#lx returned %#lx\n", Who, Devices[Device], i, WriteAccess[j], Status);
                if (!NT_SUCCESS(Status))
                    continue;
                CheckChanges(Device, File, MayWrite ? STATUS_NOT_FOUND : STATUS_ACCESS_DENIED, Who);
                NtClose(File);
            }
            if (Root)
                NtClose(Root);
        }
    }
}

/* A member of the group gets write access, without a token of one at hand this is read from the device */
static VOID
CheckOperators(VOID)
{
    SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    UCHAR Buffer[1024];
    PSECURITY_DESCRIPTOR Descriptor = (PSECURITY_DESCRIPTOR)Buffer;
    PACCESS_ALLOWED_ACE Ace;
    BOOL Present, Defaulted, Found;
    NTSTATUS Status;
    DWORD Length, i;
    HANDLE File;
    ULONG Device;
    PSID Operators;
    PACL Dacl;

    if (!AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_NETWORK_CONFIGURATION_OPS,
                                  0, 0, 0, 0, 0, 0, &Operators))
    {
        skip("No SID, error %lu\n", GetLastError());
        return;
    }
    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        Status = OpenDevice(Device, READ_CONTROL, &File);
        ok(Status == STATUS_SUCCESS, "%S: open returned %#lx\n", Devices[Device], Status);
        if (!NT_SUCCESS(Status))
            continue;
        Found = FALSE;
        Dacl = NULL;
        if (GetKernelObjectSecurity(File, DACL_SECURITY_INFORMATION, Descriptor, sizeof(Buffer), &Length) &&
            GetSecurityDescriptorDacl(Descriptor, &Present, &Dacl, &Defaulted) && Present && Dacl)
        {
            for (i = 0; i < Dacl->AceCount; i++)
            {
                if (GetAce(Dacl, i, (PVOID *)&Ace) && Ace->Header.AceType == ACCESS_ALLOWED_ACE_TYPE &&
                    EqualSid(&Ace->SidStart, Operators) && (Ace->Mask & (FILE_WRITE_DATA | GENERIC_WRITE)))
                {
                    Found = TRUE;
                }
            }
        }
        ok(Found, "%S: Network Configuration Operators have no write access\n", Devices[Device]);
        NtClose(File);
    }
    FreeSid(Operators);
}

static VOID
CheckAdministrator(VOID)
{
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;
    HANDLE File;
    ULONG Device;

    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        Status = OpenDevice(Device, FILE_WRITE_DATA, &File);
        ok(Status == STATUS_SUCCESS, "%S: open for writing returned %#lx\n", Devices[Device], Status);
        if (!NT_SUCCESS(Status))
            continue;
        CheckQueries(Device, File, "administrator, write access");
        CheckChanges(Device, File, STATUS_NOT_FOUND, "administrator, write access");
        if (Disposable)
        {
            Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP_FLUSH_PATHS, NULL, 0, NULL, 0);
            ok(Status == STATUS_SUCCESS, "%S: flush returned %#lx\n", Devices[Device], Status);
        }
        NtClose(File);
    }
}

/* What every user can do, through the functions that programs use */
static VOID
CheckReadingFunctions(VOID)
{
    PMIB_UNICASTIPADDRESS_TABLE Addresses;
    PMIB_IPINTERFACE_TABLE Interfaces;
    PMIB_IPFORWARD_TABLE2 Routes;
    PMIB_IPNET_TABLE2 Neighbors;
    PMIB_IPPATH_TABLE Paths;
    UCHAR Reply[sizeof(ICMP_ECHO_REPLY) + 64];
    HANDLE Icmp;
    DWORD Error;

    Error = GetIpInterfaceTable(AF_UNSPEC, &Interfaces);
    ok(Error == NO_ERROR, "GetIpInterfaceTable returned %lu\n", Error);
    if (!Error)
        FreeMibTable(Interfaces);
    Error = GetUnicastIpAddressTable(AF_UNSPEC, &Addresses);
    ok(Error == NO_ERROR, "GetUnicastIpAddressTable returned %lu\n", Error);
    if (!Error)
        FreeMibTable(Addresses);
    Error = GetIpForwardTable2(AF_UNSPEC, &Routes);
    ok(Error == NO_ERROR, "GetIpForwardTable2 returned %lu\n", Error);
    if (!Error)
        FreeMibTable(Routes);
    Error = GetIpNetTable2(AF_UNSPEC, &Neighbors);
    ok(Error == NO_ERROR || Error == ERROR_NOT_FOUND, "GetIpNetTable2 returned %lu\n", Error);
    if (!Error)
        FreeMibTable(Neighbors);
    Error = GetIpPathTable(AF_UNSPEC, &Paths);
    ok(Error == NO_ERROR || Error == ERROR_NOT_FOUND, "GetIpPathTable returned %lu\n", Error);
    if (!Error)
        FreeMibTable(Paths);

    Icmp = IcmpCreateFile();
    ok(Icmp != INVALID_HANDLE_VALUE, "IcmpCreateFile failed, error %lu\n", GetLastError());
    if (Icmp != INVALID_HANDLE_VALUE)
    {
        ok(IcmpSendEcho(Icmp, htonl(INADDR_LOOPBACK), "test", 4, NULL, Reply, sizeof(Reply), 2000) == 1,
           "The echo request failed, error %lu\n", GetLastError());
        IcmpCloseHandle(Icmp);
    }
    Icmp = Icmp6CreateFile();
    ok(Icmp != INVALID_HANDLE_VALUE, "Icmp6CreateFile failed, error %lu\n", GetLastError());
    if (Icmp != INVALID_HANDLE_VALUE)
        IcmpCloseHandle(Icmp);
}

/* An address that no other run has. It is ours to remove only after a call that said that it made it */
typedef struct
{
    MIB_UNICASTIPADDRESS_ROW Row;
    BOOL Usable;
    BOOL Created;
} TEST_ADDRESS, *PTEST_ADDRESS;

/* Ends the part with the address if it is not there as often as it must be, on all interfaces together */
static VOID
CheckAddress(PTEST_ADDRESS Address, ULONG Expected)
{
    PMIB_UNICASTIPADDRESS_TABLE Table;
    ULONG Count = 0, i;
    DWORD Error;

    Error = GetUnicastIpAddressTable(AF_INET6, &Table);
    ok(Error == NO_ERROR, "GetUnicastIpAddressTable returned %lu\n", Error);
    if (Error)
    {
        Address->Usable = FALSE;
        return;
    }
    for (i = 0; i < Table->NumEntries; i++)
    {
        Count += RtlEqualMemory(&Table->Table[i].Address.Ipv6.sin6_addr, &Address->Row.Address.Ipv6.sin6_addr,
                                sizeof(IN6_ADDR));
    }
    FreeMibTable(Table);
    ok(Count == Expected, "The address is there %lu times, expected %lu\n", Count, Expected);
    if (Count != Expected)
        Address->Usable = FALSE;
}

/* 2001:db8::/32 is for documentation. The address is for the loopback interface */
static VOID
PrepareAddress(PTEST_ADDRESS Address)
{
    static const UCHAR Prefix[4] = {0x20, 0x01, 0x0d, 0xb8};
    PMIB_UNICASTIPADDRESS_ROW Row = &Address->Row;
    PMIB_IPINTERFACE_TABLE Table;
    MIB_IF_ROW2 Interface;
    LARGE_INTEGER Counter;
    FILETIME Time;
    DWORD Error, ProcessId = GetCurrentProcessId();
    PUCHAR Bytes;
    ULONG i;

    Error = GetIpInterfaceTable(AF_INET6, &Table);
    ok(Error == NO_ERROR, "GetIpInterfaceTable returned %lu\n", Error);
    if (Error)
        return;
    InitializeUnicastIpAddressEntry(Row);
    for (i = 0; i < Table->NumEntries; i++)
    {
        ZeroMemory(&Interface, sizeof(Interface));
        Interface.InterfaceIndex = Table->Table[i].InterfaceIndex;
        if (GetIfEntry2(&Interface) == NO_ERROR && Interface.Type == IF_TYPE_SOFTWARE_LOOPBACK)
            Row->InterfaceIndex = Interface.InterfaceIndex;
    }
    FreeMibTable(Table);
    ok(Row->InterfaceIndex != 0, "There is no loopback interface\n");
    if (!Row->InterfaceIndex)
        return;

    QueryPerformanceCounter(&Counter);
    GetSystemTimeAsFileTime(&Time);
    Time.dwLowDateTime ^= Counter.LowPart;
    Row->Address.Ipv6.sin6_family = AF_INET6;
    Bytes = (PUCHAR)&Row->Address.Ipv6.sin6_addr;
    CopyMemory(Bytes, Prefix, sizeof(Prefix));
    CopyMemory(Bytes + 4, &ProcessId, sizeof(ProcessId));
    CopyMemory(Bytes + 8, &Time, sizeof(Time));
    Row->OnLinkPrefixLength = 128;
    Row->SkipAsSource = TRUE;

    Address->Usable = TRUE;
    CheckAddress(Address, 0);
}

static VOID
AddAddress(PTEST_ADDRESS Address, DWORD Expected, PCSTR Who)
{
    MIB_UNICASTIPADDRESS_ROW Row = Address->Row;
    DWORD Error;

    if (!Address->Usable)
        return;
    Error = CreateUnicastIpAddressEntry(&Row);
    ok(Error == Expected, "%s: adding an address returned %lu, expected %lu\n", Who, Error, Expected);
    if (Error == NO_ERROR)
        Address->Created = TRUE;
    if (Error != Expected)
        Address->Usable = FALSE;
}

/* Also after a failure: what this run made, it removes, and nothing else */
static VOID
RemoveAddress(PTEST_ADDRESS Address)
{
    DWORD Error;

    if (!Address->Created)
        return;
    Error = DeleteUnicastIpAddressEntry(&Address->Row);
    ok(Error == NO_ERROR, "The address was not removed, error %lu\n", Error);
    if (Error)
        Address->Usable = FALSE;
    else
        Address->Created = FALSE;
    CheckAddress(Address, 0);
}

static BOOL
IsAdministrator(VOID)
{
    SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    BOOL Member = FALSE;
    PSID Administrators;

    if (AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &Administrators))
    {
        if (!CheckTokenMembership(NULL, Administrators, &Member))
            Member = FALSE;
        FreeSid(Administrators);
    }
    return Member;
}

static BOOL
ImpersonateOrdinaryUser(VOID)
{
    SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    SID_AND_ATTRIBUTES DenyOnly[2] = {{0}};
    HANDLE Token = NULL, Restricted = NULL;
    BOOL Result = FALSE;

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token) &&
        AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &DenyOnly[0].Sid) &&
        AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_NETWORK_CONFIGURATION_OPS,
                                 0, 0, 0, 0, 0, 0, &DenyOnly[1].Sid) &&
        CreateRestrictedToken(Token, DISABLE_MAX_PRIVILEGE, ARRAYSIZE(DenyOnly), DenyOnly, 0, NULL, 0, NULL, &Restricted))
    {
        Result = ImpersonateLoggedOnUser(Restricted);
    }
    if (Restricted)
        CloseHandle(Restricted);
    if (DenyOnly[1].Sid)
        FreeSid(DenyOnly[1].Sid);
    if (DenyOnly[0].Sid)
        FreeSid(DenyOnly[0].Sid);
    if (Token)
        CloseHandle(Token);
    return Result;
}

static BOOL
IsLocalSystem(VOID)
{
    SID_IDENTIFIER_AUTHORITY NtAuthority = {SECURITY_NT_AUTHORITY};
    BOOL Member = FALSE;
    PSID System;

    if (AllocateAndInitializeSid(&NtAuthority, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &System))
    {
        if (!CheckTokenMembership(NULL, System, &Member))
            Member = FALSE;
        FreeSid(System);
    }
    return Member;
}

START_TEST(IpDeviceAccess)
{
    TEST_ADDRESS Address = {{{0}}};
    NTSTATUS Status;
    HANDLE File;
    DWORD Error;
    ULONG i;

    /* A user who is let through by mistake also changes the machine */
    Disposable = IsDisposableMachine();
    if (Disposable)
        PrepareAddress(&Address);

    if (IsLocalSystem())
        skip("The system account cannot stand for an ordinary user\n");
    else if (!ImpersonateOrdinaryUser())
        ok(FALSE, "No restricted token, error %lu\n", GetLastError());
    else
    {
        CheckReadingFunctions();
        if (Disposable)
        {
            Error = FlushIpPathTable(AF_UNSPEC);
            ok(Error == ERROR_ACCESS_DENIED, "User: FlushIpPathTable returned %lu\n", Error);
        }
        AddAddress(&Address, ERROR_ACCESS_DENIED, "User");
        /* The devices and their codes are LiberNT's own */
        if (is_reactos())
        {
            CheckReadOnly("user");
            CheckOtherNames(FALSE, "user");
            for (i = 0; i < ARRAYSIZE(Devices); i++)
            {
                Status = OpenDevice(i, FILE_WRITE_DATA, &File);
                ok(Status == STATUS_ACCESS_DENIED, "User: %S: open for writing returned %#lx\n", Devices[i], Status);
                if (NT_SUCCESS(Status))
                    NtClose(File);
            }
        }
        if (!RevertToSelf())
        {
            ok(FALSE, "RevertToSelf failed, error %lu\n", GetLastError());
            ExitProcess(1);
        }
    }

    /* A user who was let through by mistake did it for this run */
    RemoveAddress(&Address);
    if (Address.Usable)
        CheckAddress(&Address, 0);

    if (!IsAdministrator())
    {
        skip("The other half needs an administrator\n");
        return;
    }
    if (Disposable)
    {
        Error = FlushIpPathTable(AF_UNSPEC);
        ok(Error == NO_ERROR, "Administrator: FlushIpPathTable returned %lu\n", Error);
    }
    AddAddress(&Address, NO_ERROR, "Administrator");
    if (Address.Usable)
        CheckAddress(&Address, 1);
    AddAddress(&Address, ERROR_OBJECT_ALREADY_EXISTS, "Administrator, once more");
    RemoveAddress(&Address);
    if (is_reactos())
    {
        CheckReadOnly("administrator, no write access");
        CheckOtherNames(TRUE, "administrator");
        CheckAdministrator();
        CheckOperators();
    }
}
