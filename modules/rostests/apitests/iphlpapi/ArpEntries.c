/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test changes to the IPv4 neighbor table
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <disposable.h>

static const UCHAR FirstMac[6] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const UCHAR SecondMac[6] = { 0x02, 0x66, 0x77, 0x88, 0x99, 0xaa };

/* Returns NO_ERROR, ERROR_NOT_FOUND when the table was read and has no such entry, or another error */
static DWORD
FindEntry(DWORD Interface, DWORD Address, PMIB_IPNETROW Row)
{
    PMIB_IPNETTABLE Table = NULL;
    ULONG Size = 0, i;
    DWORD Error;

    while ((Error = GetIpNetTable(Table, &Size, FALSE)) == ERROR_INSUFFICIENT_BUFFER)
    {
        if (Table)
            HeapFree(GetProcessHeap(), 0, Table);
        Table = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!Table)
            return ERROR_NOT_ENOUGH_MEMORY;
    }
    if (Error == ERROR_NO_DATA || (!Error && !Table))
        Error = ERROR_NOT_FOUND;
    if (!Error)
    {
        Error = ERROR_NOT_FOUND;
        for (i = 0; i < Table->dwNumEntries; i++)
        {
            if (Table->table[i].dwIndex == Interface && Table->table[i].dwAddr == Address &&
                Table->table[i].dwType != MIB_IPNET_TYPE_INVALID)
            {
                *Row = Table->table[i];
                Error = NO_ERROR;
                break;
            }
        }
    }
    if (Table)
        HeapFree(GetProcessHeap(), 0, Table);
    return Error;
}

/* Only the flush drops entries that the test did not make */
static VOID
TestFlush(PMIB_IPNETROW Row)
{
    MIB_IPNETROW Found;
    DWORD Error;

    if (!IsDisposableMachine())
        return;
    Error = CreateIpNetEntry(Row);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (Error)
        return;
    Error = FlushIpNetTable(Row->dwIndex);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    Error = FindEntry(Row->dwIndex, Row->dwAddr, &Found);
    ok(Error == ERROR_NOT_FOUND, "Looking for the entry after FlushIpNetTable returned %lu\n", Error);
    if (Error != ERROR_NOT_FOUND)
        DeleteIpNetEntry(Row);
}

static DWORD
FindEthernet(VOID)
{
    PMIB_IF_TABLE2 Table;
    DWORD Index = 0;
    ULONG i;

    if (GetIfTable2(&Table))
        return 0;
    for (i = 0; i < Table->NumEntries && !Index; i++)
    {
        MIB_IPINTERFACE_ROW Row;

        if (Table->Table[i].Type != IF_TYPE_ETHERNET_CSMACD || Table->Table[i].OperStatus != IfOperStatusUp ||
            Table->Table[i].PhysicalAddressLength != sizeof(FirstMac))
        {
            continue;
        }
        InitializeIpInterfaceEntry(&Row);
        Row.Family = AF_INET;
        Row.InterfaceIndex = Table->Table[i].InterfaceIndex;
        if (!GetIpInterfaceEntry(&Row))
            Index = Row.InterfaceIndex;
    }
    FreeMibTable(Table);
    return Index;
}

START_TEST(ArpEntries)
{
    MIB_IPNETROW Row = { 0 }, Found = { 0 };
    DWORD Interface, Error;

    ok(CreateIpNetEntry(NULL) == ERROR_INVALID_PARAMETER, "CreateIpNetEntry accepted NULL\n");
    ok(SetIpNetEntry(NULL) == ERROR_INVALID_PARAMETER, "SetIpNetEntry accepted NULL\n");
    ok(DeleteIpNetEntry(NULL) == ERROR_INVALID_PARAMETER, "DeleteIpNetEntry accepted NULL\n");

    Interface = FindEthernet();
    if (!Interface)
    {
        skip("No Ethernet interface with IPv4 is up\n");
        return;
    }
    Row.dwIndex = Interface;
    Row.dwAddr = htonl(0xc0000237);
    Row.dwType = MIB_IPNET_TYPE_STATIC;
    /* An entry that is there belongs to someone else */
    Error = FindEntry(Interface, Row.dwAddr, &Found);
    if (Error != ERROR_NOT_FOUND)
    {
        skip("The test address is in use or the table cannot be read, error %lu\n", Error);
        return;
    }
    Error = CreateIpNetEntry(&Row);
    ok(Error == ERROR_INVALID_PARAMETER, "An entry without a physical address returned %lu\n", Error);
    if (Error == NO_ERROR)
        DeleteIpNetEntry(&Row);
    Row.dwPhysAddrLen = sizeof(FirstMac);
    memcpy(Row.bPhysAddr, FirstMac, sizeof(FirstMac));

    Error = CreateIpNetEntry(&Row);
    if (Error == ERROR_ACCESS_DENIED)
    {
        skip("Changing the neighbor table needs an administrator\n");
        return;
    }
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (Error)
        return;
    Error = FindEntry(Interface, Row.dwAddr, &Found);
    ok(Error == NO_ERROR, "Looking for the new entry returned %lu\n", Error);
    ok(Found.dwType == MIB_IPNET_TYPE_STATIC, "Type %lu\n", Found.dwType);
    ok(Found.dwPhysAddrLen == sizeof(FirstMac) && !memcmp(Found.bPhysAddr, FirstMac, sizeof(FirstMac)),
       "Wrong physical address\n");

    memcpy(Row.bPhysAddr, SecondMac, sizeof(SecondMac));
    Error = SetIpNetEntry(&Row);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    Error = FindEntry(Interface, Row.dwAddr, &Found);
    ok(Error == NO_ERROR, "Looking for the changed entry returned %lu\n", Error);
    ok(!memcmp(Found.bPhysAddr, SecondMac, sizeof(SecondMac)), "The physical address did not change\n");

    Error = DeleteIpNetEntry(&Row);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (Error)
        return;
    Error = FindEntry(Interface, Row.dwAddr, &Found);
    ok(Error == ERROR_NOT_FOUND, "Looking for the deleted entry returned %lu\n", Error);
    if (Error != ERROR_NOT_FOUND)
        return;
    ok(DeleteIpNetEntry(&Row) != NO_ERROR, "A missing entry was deleted\n");

    TestFlush(&Row);

    Row.dwIndex = 0x7ffffffe;
    ok(CreateIpNetEntry(&Row) == ERROR_INVALID_PARAMETER, "An unknown interface was accepted\n");
    ok(FlushIpNetTable(0x7ffffffe) == ERROR_INVALID_PARAMETER, "An unknown interface was flushed\n");
}
