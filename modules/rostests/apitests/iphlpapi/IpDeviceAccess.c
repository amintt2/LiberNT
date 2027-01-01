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

static NTSTATUS
OpenDevice(ULONG Device, ACCESS_MASK Access, PHANDLE File)
{
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Iosb;
    UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, Devices[Device]);
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtOpenFile(File, Access | SYNCHRONIZE, &Attributes, &Iosb, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_SYNCHRONOUS_IO_NONALERT);
}

static NTSTATUS
SendChange(HANDLE File, ULONG Index)
{
    union
    {
        IP4_INTERFACE_INFO Interface;
        IP6_INTERFACE_SET Interface6;
        IP6_ROUTE_SET Route6;
        UCHAR Bytes[512];
    } Data;
    IO_STATUS_BLOCK Iosb;

    C_ASSERT(sizeof(Data) >= sizeof(IP4_INTERFACE_INFO) && sizeof(Data) >= sizeof(IP6_INTERFACE_SET));
    ZeroMemory(&Data, sizeof(Data));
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

/* A handle without write access reads everything and changes nothing, whoever has it */
static VOID
CheckReadOnly(PCSTR Who)
{
    static const ACCESS_MASK Access[] = {0, FILE_READ_DATA, GENERIC_READ, GENERIC_EXECUTE};
    IO_STATUS_BLOCK Iosb;
    NTSTATUS Status;
    HANDLE File;
    ULONG Device, i, j;

    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        for (i = 0; i < ARRAYSIZE(Access); i++)
        {
            Status = OpenDevice(Device, Access[i], &File);
            ok(Status == STATUS_SUCCESS, "%s: %S: open for %#lx returned %#lx\n", Who, Devices[Device], Access[i], Status);
            if (!NT_SUCCESS(Status))
                continue;
            CheckQueries(Device, File, Who);
            for (j = 0; j < ARRAYSIZE(Changes); j++)
            {
                if (Changes[j].Device != Device)
                    continue;
                Status = SendChange(File, j);
                ok(Status == STATUS_ACCESS_DENIED, "%s: change %lu returned %#lx\n", Who, j, Status);
            }
            Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP_FLUSH_PATHS, NULL, 0, NULL, 0);
            ok(Status == STATUS_ACCESS_DENIED, "%s: %S: flush returned %#lx\n", Who, Devices[Device], Status);
            NtClose(File);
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
    ULONG Device, j;

    for (Device = 0; Device < ARRAYSIZE(Devices); Device++)
    {
        Status = OpenDevice(Device, FILE_WRITE_DATA, &File);
        ok(Status == STATUS_SUCCESS, "%S: open for writing returned %#lx\n", Devices[Device], Status);
        if (!NT_SUCCESS(Status))
            continue;
        CheckQueries(Device, File, "administrator, write access");
        for (j = 0; j < ARRAYSIZE(Changes); j++)
        {
            if (Changes[j].Device != Device)
                continue;
            Status = SendChange(File, j);
            ok(!NT_SUCCESS(Status) && Status != STATUS_ACCESS_DENIED, "change %lu returned %#lx\n", j, Status);
        }
        Status = NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_IP_FLUSH_PATHS, NULL, 0, NULL, 0);
        ok(Status == STATUS_SUCCESS, "%S: flush returned %#lx\n", Devices[Device], Status);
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

/* Returns the error of adding 2001:db8::ac:ce55 to the loopback interface. An address that was added is removed. */
static DWORD
AddAddress(VOID)
{
    static const UCHAR Address[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xac, 0xce, 0x55};
    MIB_UNICASTIPADDRESS_ROW Row;
    PMIB_IPINTERFACE_TABLE Table;
    MIB_IF_ROW2 Interface;
    DWORD Error, Deleted;
    ULONG i;

    Error = GetIpInterfaceTable(AF_INET6, &Table);
    if (Error)
        return Error;
    InitializeUnicastIpAddressEntry(&Row);
    for (i = 0; i < Table->NumEntries; i++)
    {
        ZeroMemory(&Interface, sizeof(Interface));
        Interface.InterfaceIndex = Table->Table[i].InterfaceIndex;
        if (GetIfEntry2(&Interface) == NO_ERROR && Interface.Type == IF_TYPE_SOFTWARE_LOOPBACK)
            Row.InterfaceIndex = Interface.InterfaceIndex;
    }
    FreeMibTable(Table);
    if (!Row.InterfaceIndex)
        return ERROR_NOT_FOUND;
    Row.Address.Ipv6.sin6_family = AF_INET6;
    CopyMemory(&Row.Address.Ipv6.sin6_addr, Address, sizeof(Address));
    Row.OnLinkPrefixLength = 128;
    Row.SkipAsSource = TRUE;
    Error = CreateUnicastIpAddressEntry(&Row);
    if (Error == NO_ERROR)
    {
        Deleted = DeleteUnicastIpAddressEntry(&Row);
        ok(Deleted == NO_ERROR, "The address was not removed, error %lu\n", Deleted);
    }
    return Error;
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
    NTSTATUS Status;
    HANDLE File;
    DWORD Error;
    ULONG i;

    if (IsLocalSystem())
        skip("The system account cannot stand for an ordinary user\n");
    else if (!ImpersonateOrdinaryUser())
        ok(FALSE, "No restricted token, error %lu\n", GetLastError());
    else
    {
        CheckReadingFunctions();
        Error = FlushIpPathTable(AF_UNSPEC);
        ok(Error == ERROR_ACCESS_DENIED, "User: FlushIpPathTable returned %lu\n", Error);
        Error = AddAddress();
        ok(Error == ERROR_ACCESS_DENIED, "User: adding an address returned %lu\n", Error);
        /* The devices and their codes are LiberNT's own */
        if (is_reactos())
        {
            CheckReadOnly("user");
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

    Error = FlushIpPathTable(AF_UNSPEC);
    if (Error == ERROR_ACCESS_DENIED)
    {
        skip("The other half needs an administrator\n");
        return;
    }
    ok(Error == NO_ERROR, "Administrator: FlushIpPathTable returned %lu\n", Error);
    Error = AddAddress();
    ok(Error == NO_ERROR, "Administrator: adding an address returned %lu\n", Error);
    if (is_reactos())
    {
        CheckReadOnly("administrator, no write access");
        CheckAdministrator();
        CheckOperators();
    }
}
