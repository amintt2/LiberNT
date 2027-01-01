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
#define NTOS_MODE_USER
#include <ndk/iofuncs.h>
#include <ndk/obfuncs.h>
#include <ndk/rtlfuncs.h>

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

START_TEST(TransportControlAccess)
{
    static const PCWSTR Open[] = {L"\\Device\\Udp", L"\\Device\\RawIp", L"\\Device\\Ip", L"\\Device\\Ip6"};
    static const ULONG Entities[] = {CL_NL_ENTITY, AT_ENTITY, CO_TL_ENTITY};
    NTSTATUS Status;
    HANDLE File;
    ULONG i, j;

    /* These requests are LiberNT's own transport interface; another system answers them in its own way */
    if (!is_reactos())
    {
        skip("The transport devices of this system are not under test\n");
        return;
    }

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
    Status = delete_address(File);
    ok(!NT_SUCCESS(Status) && Status != STATUS_ACCESS_DENIED, "TCP: address delete returned %#lx\n", Status);
    NtClose(File);
}
