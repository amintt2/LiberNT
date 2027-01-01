/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the name of a bind operation and the removal of a failed miniport
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "drivers/network/ndis/ndis/50stubs.c"
#include <hostrt.h>

static const WCHAR Description[] = L"PCI Ethernet Adapter";
static WCHAR Friendly[201];
static BOOLEAN HasFriendly;
static PDEVICE_OBJECT Invalidated;

NTSTATUS NTAPI IoGetDeviceProperty(PDEVICE_OBJECT DeviceObject, DEVICE_REGISTRY_PROPERTY Property, ULONG Length, PVOID Buffer, PULONG Needed)
{
    const WCHAR *Value = Property == DevicePropertyFriendlyName ? Friendly : Description;
    ULONG Size = Property == DevicePropertyFriendlyName ? sizeof(Friendly) : sizeof(Description);

    (void)DeviceObject;
    if (Property == DevicePropertyFriendlyName && !HasFriendly)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *Needed = Size;
    if (Length < Size)
        return STATUS_BUFFER_TOO_SMALL;
    memcpy(Buffer, Value, Size);
    return STATUS_SUCCESS;
}

VOID NTAPI IoInvalidateDeviceState(PDEVICE_OBJECT PhysicalDeviceObject) { Invalidated = PhysicalDeviceObject; }

int main(void)
{
    static LOGICAL_ADAPTER Adapter;
    static DEVICE_OBJECT Pdo, Fdo;
    NDIS_BIND_CONTEXT Bind;
    UNICODE_STRING Name;
    ULONG i;

    for (i = 0; i < 200; i++)
        Friendly[i] = L'A' + i % 26;
    Adapter.NdisMiniportBlock.PhysicalDeviceObject = &Pdo;
    Adapter.NdisMiniportBlock.DeviceObject = &Fdo;
    Bind.Header.Signature = NDIS_BIND_SIGNATURE;
    Bind.Header.Adapter = &Adapter;

    HOST_CHECK(NdisQueryBindInstanceName(&Name, &Bind) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(Name.Length == sizeof(Description) - sizeof(WCHAR) && memcmp(Name.Buffer, Description, sizeof(Description)) == 0);
    ExFreePool(Name.Buffer);
    HasFriendly = TRUE;
    HOST_CHECK(NdisQueryBindInstanceName(&Name, &Bind) == NDIS_STATUS_SUCCESS);
    HOST_CHECK(Name.Length == 200 * sizeof(WCHAR) && memcmp(Name.Buffer, Friendly, sizeof(Friendly)) == 0);
    ExFreePool(Name.Buffer);
    HOST_CHECK(HostPoolAllocations == HostPoolFrees);

    HOST_CHECK(NdisMRemoveMiniport(&Adapter) == NDIS_STATUS_SUCCESS);
    HOST_CHECK((Adapter.NdisMiniportBlock.PnPFlags & PNP_DEVICE_FAILED) && Invalidated == &Pdo);

    Invalidated = NULL;
    Adapter.NdisMiniportBlock.PhysicalDeviceObject = &Fdo;
    HOST_CHECK(NdisMRemoveMiniport(&Adapter) == NDIS_STATUS_FAILURE && Invalidated == NULL);
    HOST_CHECK(NdisQueryBindInstanceName(&Name, &Bind) == NDIS_STATUS_FAILURE && Name.Buffer == NULL);
    return HOST_CHECK_DONE();
}
