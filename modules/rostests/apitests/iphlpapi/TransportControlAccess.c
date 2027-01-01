/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Check that machine-wide network changes are only taken from the administrators' TCP device
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <tdiinfo.h>
#include <tcpioctl.h>
#include <libernt/drivers/qosmark.h>
#include <libernt/drivers/udprecv.h>
#define NTOS_MODE_USER
#include <ndk/iofuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>
#include <tdi.h>

/* No link, transport or address has this number, so a request that is let through finds nothing to change */
#define NO_SUCH_INSTANCE 0x7FFFFFF0

static NTSTATUS open_device(PCWSTR Path, ACCESS_MASK Access, PHANDLE File)
{
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Iosb;
    UNICODE_STRING Name;

    RtlInitUnicodeString(&Name, Path);
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtOpenFile(File, Access | SYNCHRONIZE, &Attributes, &Iosb, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      FILE_SYNCHRONOUS_IO_NONALERT);
}

static NTSTATUS set_provider(HANDLE File, ULONG Entity)
{
    struct
    {
        TCP_REQUEST_SET_INFORMATION_EX Request;
        UCHAR Data[128];
    } Input;
    IO_STATUS_BLOCK Iosb;

    ZeroMemory(&Input, sizeof(Input));
    Input.Request.ID.toi_entity.tei_entity = Entity;
    Input.Request.ID.toi_entity.tei_instance = NO_SUCH_INSTANCE;
    Input.Request.ID.toi_class = INFO_CLASS_PROTOCOL;
    Input.Request.ID.toi_type = INFO_TYPE_PROVIDER;
    Input.Request.ID.toi_id = IP_MIB_ARPTABLE_ENTRY_ID;
    Input.Request.BufferSize = sizeof(Input.Data);
    return NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_TCP_SET_INFORMATION_EX,
                                 &Input, sizeof(Input), NULL, 0);
}

static NTSTATUS delete_address(HANDLE File)
{
    ULONG Context = NO_SUCH_INSTANCE;
    IO_STATUS_BLOCK Iosb;

    return NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_DELETE_IP_ADDRESS,
                                 &Context, sizeof(Context), NULL, 0);
}

static NTSTATUS set_option(HANDLE File, ULONG Type, ULONG Option, ULONG Value)
{
    struct
    {
        TCP_REQUEST_SET_INFORMATION_EX Request;
        ULONG Space;
    } Input;
    IO_STATUS_BLOCK Iosb;

    ZeroMemory(&Input, sizeof(Input));
    Input.Request.ID.toi_entity.tei_entity = CL_TL_ENTITY;
    Input.Request.ID.toi_class = INFO_CLASS_PROTOCOL;
    Input.Request.ID.toi_type = Type;
    Input.Request.ID.toi_id = Option;
    Input.Request.BufferSize = sizeof(Value);
    CopyMemory(Input.Request.Buffer, &Value, sizeof(Value));
    return NtDeviceIoControlFile(File, NULL, NULL, NULL, &Iosb, IOCTL_TCP_SET_INFORMATION_EX,
                                 &Input, sizeof(Input), NULL, 0);
}

/* Opens an address object for a free UDP port on 127.0.0.1 */
static NTSTATUS open_udp_address(PHANDLE File)
{
    union
    {
        FILE_FULL_EA_INFORMATION Ea;
        UCHAR Bytes[FIELD_OFFSET(FILE_FULL_EA_INFORMATION, EaName) + TDI_TRANSPORT_ADDRESS_LENGTH + 1 + sizeof(TA_IP_ADDRESS)];
    } Buffer;
    OBJECT_ATTRIBUTES Attributes;
    IO_STATUS_BLOCK Iosb;
    UNICODE_STRING Name;
    TA_IP_ADDRESS Address;

    ZeroMemory(&Address, sizeof(Address));
    Address.TAAddressCount = 1;
    Address.Address[0].AddressLength = TDI_ADDRESS_LENGTH_IP;
    Address.Address[0].AddressType = TDI_ADDRESS_TYPE_IP;
    Address.Address[0].Address[0].in_addr = htonl(INADDR_LOOPBACK);
    ZeroMemory(&Buffer, sizeof(Buffer));
    Buffer.Ea.EaNameLength = TDI_TRANSPORT_ADDRESS_LENGTH;
    Buffer.Ea.EaValueLength = sizeof(Address);
    CopyMemory(Buffer.Ea.EaName, TdiTransportAddress, TDI_TRANSPORT_ADDRESS_LENGTH + 1);
    CopyMemory(Buffer.Ea.EaName + TDI_TRANSPORT_ADDRESS_LENGTH + 1, &Address, sizeof(Address));

    RtlInitUnicodeString(&Name, L"\\Device\\Udp");
    InitializeObjectAttributes(&Attributes, &Name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return NtCreateFile(File, FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, &Attributes, &Iosb, NULL, 0,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT,
                        &Buffer, sizeof(Buffer));
}

/* The receive window and the DSCP mark are set by AFD only. Other options of an own address stay available. */
static void test_kernel_options(void)
{
    int Size = 32 * 1024;
    NTSTATUS Status;
    WSADATA Data;
    HANDLE File;
    SOCKET Socket;

    Status = open_udp_address(&File);
    ok(Status == STATUS_SUCCESS, "The address object returned %#lx\n", Status);
    if (NT_SUCCESS(Status))
    {
        Status = set_option(File, INFO_TYPE_ADDRESS_OBJECT, AO_OPTION_TTL, 64);
        ok(Status == STATUS_SUCCESS, "The TTL returned %#lx\n", Status);
        Status = set_option(File, INFO_TYPE_ADDRESS_OBJECT, AO_OPTION_UDP_RECEIVE_WINDOW, 0);
        ok(Status == STATUS_ACCESS_DENIED, "The receive window returned %#lx\n", Status);
        Status = set_option(File, INFO_TYPE_ADDRESS_OBJECT, AO_OPTION_QOS_DSCP, 46);
        ok(Status == STATUS_ACCESS_DENIED, "The DSCP mark returned %#lx\n", Status);
        Status = set_option(File, INFO_TYPE_CONNECTION, TCP_SOCKET_QOS_DSCP, 46);
        ok(Status == STATUS_ACCESS_DENIED, "The DSCP mark of a connection returned %#lx\n", Status);
        NtClose(File);
    }

    if (WSAStartup(MAKEWORD(2, 2), &Data))
    {
        skip("No Winsock\n");
        return;
    }
    Socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    ok(Socket != INVALID_SOCKET, "socket failed, error %d\n", WSAGetLastError());
    if (Socket != INVALID_SOCKET)
    {
        struct sockaddr_in Address = {0};

        Address.sin_family = AF_INET;
        Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        ok(!bind(Socket, (struct sockaddr *)&Address, sizeof(Address)), "bind failed, error %d\n", WSAGetLastError());
        ok(!setsockopt(Socket, SOL_SOCKET, SO_RCVBUF, (const char *)&Size, sizeof(Size)),
           "SO_RCVBUF failed, error %d\n", WSAGetLastError());
        closesocket(Socket);
    }
    WSACleanup();
}

/* Keeps the user and the other groups, as the filtered token of an administrator does */
static BOOL impersonate_without_administrators(void)
{
    SID_IDENTIFIER_AUTHORITY Authority = {SECURITY_NT_AUTHORITY};
    SID_AND_ATTRIBUTES DenyOnly = {0};
    HANDLE Token = NULL, Restricted = NULL;
    BOOL Result = FALSE;

    if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &Token) &&
        AllocateAndInitializeSid(&Authority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &DenyOnly.Sid) &&
        CreateRestrictedToken(Token, 0, 1, &DenyOnly, 0, NULL, 0, NULL, &Restricted))
        Result = ImpersonateLoggedOnUser(Restricted);
    if (Restricted)
        CloseHandle(Restricted);
    if (DenyOnly.Sid)
        FreeSid(DenyOnly.Sid);
    if (Token)
        CloseHandle(Token);
    return Result;
}

START_TEST(TransportControlAccess)
{
    static const PCWSTR Open[] = {L"\\Device\\Udp", L"\\Device\\RawIp", L"\\Device\\Ip", L"\\Device\\Ip6"};
    static const ULONG Entities[] = {CL_NL_ENTITY, AT_ENTITY, CO_TL_ENTITY};
    NTSTATUS Status, Results[ARRAYSIZE(Entities)];
    BOOL Impersonated;
    HANDLE File;
    ULONG i, j;

    /* These requests are LiberNT's own transport interface; another system answers them in its own way */
    if (!is_reactos())
    {
        skip("The transport devices of this system are not under test\n");
        return;
    }

    test_kernel_options();

    for (i = 0; i < ARRAYSIZE(Open); i++)
    {
        Status = open_device(Open[i], FILE_READ_DATA | FILE_WRITE_DATA, &File);
        /* Only an administrator gets write access to the two IP devices */
        if (Status == STATUS_ACCESS_DENIED && i >= 2)
            continue;
        ok(Status == STATUS_SUCCESS, "%S: open returned %#lx\n", Open[i], Status);
        if (!NT_SUCCESS(Status))
            continue;
        for (j = 0; j < ARRAYSIZE(Entities); j++)
        {
            Status = set_provider(File, Entities[j]);
            ok(Status == STATUS_ACCESS_DENIED, "%S: set for entity %#lx returned %#lx\n", Open[i], Entities[j], Status);
        }
        Status = delete_address(File);
        ok(Status == STATUS_ACCESS_DENIED, "%S: address delete returned %#lx\n", Open[i], Status);
        NtClose(File);
    }

    Status = open_device(L"\\Device\\Tcp", FILE_READ_DATA | FILE_WRITE_DATA, &File);
    if (Status == STATUS_ACCESS_DENIED)
    {
        skip("Not an administrator, the TCP device cannot be opened for writing\n");
        return;
    }
    ok(Status == STATUS_SUCCESS, "TCP: open returned %#lx\n", Status);
    if (!NT_SUCCESS(Status))
        return;
    /* An administrator still gets as far as the missing instance */
    for (j = 0; j < ARRAYSIZE(Entities); j++)
    {
        Status = set_provider(File, Entities[j]);
        ok(!NT_SUCCESS(Status) && Status != STATUS_ACCESS_DENIED,
           "TCP: set for entity %#lx returned %#lx\n", Entities[j], Status);
    }
    /* A handle with write access is what an operator has: enough for routes and neighbors, not for connections */
    Impersonated = impersonate_without_administrators();
    ok(Impersonated, "Cannot impersonate, error %lu\n", GetLastError());
    if (Impersonated)
    {
        for (j = 0; j < ARRAYSIZE(Entities); j++)
            Results[j] = set_provider(File, Entities[j]);
        ok(RevertToSelf(), "RevertToSelf failed, error %lu\n", GetLastError());
        for (j = 0; j < ARRAYSIZE(Entities); j++)
        {
            ok(!NT_SUCCESS(Results[j]) && (Results[j] == STATUS_ACCESS_DENIED) == (Entities[j] == CO_TL_ENTITY),
               "TCP: without the group, set for entity %#lx returned %#lx\n", Entities[j], Results[j]);
        }
    }
    Status = delete_address(File);
    ok(!NT_SUCCESS(Status) && Status != STATUS_ACCESS_DENIED, "TCP: address delete returned %#lx\n", Status);
    NtClose(File);
}
