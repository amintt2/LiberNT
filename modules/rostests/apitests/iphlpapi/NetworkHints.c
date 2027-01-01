/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test connectivity hints, Teredo, multicast tables, DNS settings and extended statistics
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>

#define DECLARE(ret, name, args) static ret (WINAPI *p##name) args
DECLARE(DWORD, ConvertIpv4MaskToLength, (ULONG, PUINT8));
DECLARE(void, FreeDnsSettings, (DNS_SETTINGS *));
DECLARE(DWORD, GetAnycastIpAddressEntry, (PMIB_ANYCASTIPADDRESS_ROW));
DECLARE(DWORD, GetDnsSettings, (DNS_SETTINGS *));
DECLARE(DWORD, GetMulticastIpAddressEntry, (PMIB_MULTICASTIPADDRESS_ROW));
DECLARE(DWORD, GetMulticastIpAddressTable, (ADDRESS_FAMILY, PMIB_MULTICASTIPADDRESS_TABLE *));
DECLARE(DWORD, GetNetworkConnectivityHint, (NL_NETWORK_CONNECTIVITY_HINT *));
DECLARE(DWORD, GetNetworkConnectivityHintForInterface, (NET_IFINDEX, NL_NETWORK_CONNECTIVITY_HINT *));
DECLARE(ULONG, GetTcpStatisticsEx2, (PMIB_TCPSTATS2, ULONG));
DECLARE(DWORD, GetTeredoPort, (USHORT *));
DECLARE(ULONG, GetUdpStatisticsEx2, (PMIB_UDPSTATS2, ULONG));
DECLARE(DWORD, NotifyNetworkConnectivityHintChange,
        (PNETWORK_CONNECTIVITY_HINT_CHANGE_CALLBACK, PVOID, BOOLEAN, PHANDLE));
DECLARE(DWORD, NotifyTeredoPortChange, (PTEREDO_PORT_CHANGE_CALLBACK, PVOID, BOOLEAN, HANDLE *));
DECLARE(DWORD, SetDnsSettings, (const DNS_SETTINGS *));
static DWORD (__cdecl *pGetOwnerModuleFromPidAndInfo)(ULONG, ULONGLONG *, TCPIP_OWNER_MODULE_INFO_CLASS, PVOID, PDWORD);

static LONG HintCalls, TeredoCalls;
static NL_NETWORK_CONNECTIVITY_HINT InitialHint;

static BOOL
LoadFunctions(VOID)
{
    HMODULE Module = GetModuleHandleA("iphlpapi.dll");
    ULONG Missing = 0;

#define LOAD(name) \
    p##name = (PVOID)GetProcAddress(Module, #name); \
    ok(p##name != NULL, #name " is not exported\n"); \
    Missing += !p##name
    LOAD(ConvertIpv4MaskToLength);
    LOAD(FreeDnsSettings);
    LOAD(GetAnycastIpAddressEntry);
    LOAD(GetDnsSettings);
    LOAD(GetMulticastIpAddressEntry);
    LOAD(GetMulticastIpAddressTable);
    LOAD(GetNetworkConnectivityHint);
    LOAD(GetNetworkConnectivityHintForInterface);
    LOAD(GetOwnerModuleFromPidAndInfo);
    LOAD(GetTcpStatisticsEx2);
    LOAD(GetTeredoPort);
    LOAD(GetUdpStatisticsEx2);
    LOAD(NotifyNetworkConnectivityHintChange);
    LOAD(NotifyTeredoPortChange);
    LOAD(SetDnsSettings);
    return !Missing;
}

static VOID
TestMask(VOID)
{
    static const struct
    {
        ULONG Mask;
        UINT8 Length;
        DWORD Error;
    } Tests[] =
    {
        { 0x00000000, 0, NO_ERROR },
        { 0x80000000, 1, NO_ERROR },
        { 0xfffe0000, 15, NO_ERROR },
        { 0xffffff00, 24, NO_ERROR },
        { 0xfffffffe, 31, NO_ERROR },
        { 0xffffffff, 32, NO_ERROR },
        { 0xff00ff00, 0, ERROR_INVALID_PARAMETER },
        { 0x00ffffff, 0, ERROR_INVALID_PARAMETER },
        { 0x00000001, 0, ERROR_INVALID_PARAMETER },
    };
    UINT8 Length;
    DWORD Error;
    ULONG i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Length = 0xcc;
        Error = pConvertIpv4MaskToLength(htonl(Tests[i].Mask), &Length);
        ok(Error == Tests[i].Error, "%08lx: error %lu\n", Tests[i].Mask, Error);
        if (!Tests[i].Error)
            ok(Length == Tests[i].Length, "%08lx: length %u\n", Tests[i].Mask, Length);
    }
}

static ULONG
Rank(NL_NETWORK_CONNECTIVITY_LEVEL_HINT Level)
{
    if (Level == NetworkConnectivityLevelHintInternetAccess)
        return 3;
    if (Level == NetworkConnectivityLevelHintConstrainedInternetAccess)
        return 2;
    return Level == NetworkConnectivityLevelHintLocalAccess;
}

static VOID NETIOAPI_API_
HintCallback(PVOID Context, NL_NETWORK_CONNECTIVITY_HINT Hint)
{
    ok(Context == &HintCalls, "Context %p\n", Context);
    if (InterlockedIncrement(&HintCalls) == 1)
        InitialHint = Hint;
}

static VOID NETIOAPI_API_
CancelCallback(PVOID Context, NL_NETWORK_CONNECTIVITY_HINT Hint)
{
    HANDLE *Handle = Context;

    UNREFERENCED_PARAMETER(Hint);
    ok(*Handle != NULL, "The handle is not set during the first notification\n");
    ok(CancelMibChangeNotify2(*Handle) == NO_ERROR, "Cancelling inside the callback failed\n");
}

/* Without a setting the cost is unknown, also for a connected interface */
static NL_NETWORK_CONNECTIVITY_COST_HINT
ExpectedCost(const MIB_IF_ROW2 *Row)
{
    DWORD Value, Size = sizeof(Value);
    PCWSTR Medium = L"Default";

    if (Row->Type == IF_TYPE_ETHERNET_CSMACD)
        Medium = L"Ethernet";
    else if (Row->Type == IF_TYPE_IEEE80211)
        Medium = L"WiFi";
    if (RegGetValueW(HKEY_LOCAL_MACHINE,
                     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NetworkList\\DefaultMediaCost",
                     Medium, RRF_RT_REG_DWORD, NULL, &Value, &Size) || (Value != 1 && Value != 2))
    {
        return NetworkConnectivityCostHintUnknown;
    }
    return Value == 2 ? NetworkConnectivityCostHintFixed : NetworkConnectivityCostHintUnrestricted;
}

static VOID
TestHints(VOID)
{
    NL_NETWORK_CONNECTIVITY_HINT Hint, One;
    PMIB_IF_TABLE2 Table;
    HANDLE Handle;
    ULONG Best = 0, i;
    DWORD Error;

    memset(&Hint, 0xcc, sizeof(Hint));
    Error = pGetNetworkConnectivityHint(&Hint);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    ok(Hint.ConnectivityLevel >= NetworkConnectivityLevelHintNone &&
       Hint.ConnectivityLevel <= NetworkConnectivityLevelHintHidden, "Level %d\n", Hint.ConnectivityLevel);
    ok(Hint.ConnectivityCost <= NetworkConnectivityCostHintVariable, "Cost %d\n", Hint.ConnectivityCost);

    Error = GetIfTable2(&Table);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (!Error)
    {
        for (i = 0; i < Table->NumEntries; i++)
        {
            memset(&One, 0xcc, sizeof(One));
            Error = pGetNetworkConnectivityHintForInterface(Table->Table[i].InterfaceIndex, &One);
            ok(Error == NO_ERROR, "Interface %lu: error %lu\n", Table->Table[i].InterfaceIndex, Error);
            if (Error)
                continue;
            Best = max(Best, Rank(One.ConnectivityLevel));
            if (Rank(One.ConnectivityLevel))
                ok(One.ConnectivityCost == ExpectedCost(&Table->Table[i]), "Interface %lu: cost %d, expected %d\n",
                   Table->Table[i].InterfaceIndex, One.ConnectivityCost, ExpectedCost(&Table->Table[i]));
            else
                ok(One.ConnectivityCost == NetworkConnectivityCostHintUnknown, "Interface %lu: cost %d\n",
                   Table->Table[i].InterfaceIndex, One.ConnectivityCost);
        }
        FreeMibTable(Table);
        ok(Best == Rank(Hint.ConnectivityLevel), "Best interface %lu, aggregate level %d\n", Best, Hint.ConnectivityLevel);
    }
    Error = pGetNetworkConnectivityHintForInterface(0x7ffffffe, &One);
    ok(Error != NO_ERROR, "An unknown interface has a hint\n");

    Error = pNotifyNetworkConnectivityHintChange(HintCallback, &HintCalls, TRUE, &Handle);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (!Error)
    {
        ok(CancelMibChangeNotify2(Handle) == NO_ERROR, "Cancel failed\n");
        ok(HintCalls >= 1, "No initial notification\n");
        ok(InitialHint.ConnectivityLevel == Hint.ConnectivityLevel, "Level %d, expected %d\n",
           InitialHint.ConnectivityLevel, Hint.ConnectivityLevel);
    }
    HintCalls = 0;
    Error = pNotifyNetworkConnectivityHintChange(HintCallback, &HintCalls, FALSE, &Handle);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (!Error)
        ok(CancelMibChangeNotify2(Handle) == NO_ERROR, "Cancel failed\n");
    ok(HintCalls == 0, "%ld unexpected notifications\n", HintCalls);

    Handle = NULL;
    Error = pNotifyNetworkConnectivityHintChange(CancelCallback, &Handle, TRUE, &Handle);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
}

static VOID NETIOAPI_API_
TeredoCallback(PVOID Context, USHORT Port, MIB_NOTIFICATION_TYPE Type)
{
    UNREFERENCED_PARAMETER(Port);
    ok(Context == &TeredoCalls, "Context %p\n", Context);
    if (InterlockedIncrement(&TeredoCalls) == 1)
        ok(Type == MibInitialNotification, "Type %d\n", Type);
}

static VOID
TestTeredo(VOID)
{
    HANDLE Handle = NULL;
    USHORT Port = 0;
    DWORD Error;

    ok(pGetTeredoPort(NULL) == ERROR_INVALID_PARAMETER, "NULL port was accepted\n");
    Error = pGetTeredoPort(&Port);
    ok(Error == ERROR_NOT_READY || (Error == NO_ERROR && Port), "Error %lu, port %u\n", Error, Port);
    ok(pNotifyTeredoPortChange(NULL, NULL, FALSE, &Handle) == ERROR_INVALID_PARAMETER, "NULL callback was accepted\n");

    Error = pNotifyTeredoPortChange(TeredoCallback, &TeredoCalls, TRUE, &Handle);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (Error)
        return;
    ok(Handle != NULL, "No handle\n");
    ok(CancelMibChangeNotify2(Handle) == NO_ERROR, "Cancel failed\n");
    ok(TeredoCalls >= 1, "No initial notification\n");
}

static NET_IFINDEX
FirstInterface(VOID)
{
    PMIB_IF_TABLE2 Table;
    NET_IFINDEX Index = 0;

    if (GetIfTable2(&Table) == NO_ERROR)
    {
        if (Table->NumEntries)
            Index = Table->Table[0].InterfaceIndex;
        FreeMibTable(Table);
    }
    return Index;
}

static VOID
TestMulticast(VOID)
{
    PMIB_MULTICASTIPADDRESS_TABLE Table = (PVOID)1;
    MIB_MULTICASTIPADDRESS_ROW Row;
    NET_IFINDEX Index = FirstInterface();
    DWORD Error, Unknown = ERROR_NOT_FOUND;
    ULONG i;

    ok(pGetMulticastIpAddressTable(AF_UNSPEC, NULL) == ERROR_INVALID_PARAMETER, "NULL table was accepted\n");
    ok(pGetMulticastIpAddressTable(1234, &Table) == ERROR_INVALID_PARAMETER, "Family 1234 was accepted\n");
    Table = (PVOID)1;
    Error = pGetMulticastIpAddressTable(AF_INET, &Table);
    ok(Error == NO_ERROR || Error == ERROR_NOT_SUPPORTED, "Error %lu\n", Error);
    if (Error == ERROR_NOT_SUPPORTED)
    {
        ok(Table == NULL, "The table is %p\n", Table);
        skip("This system cannot list multicast groups\n");
        Unknown = ERROR_NOT_SUPPORTED;
    }
    else if (!Error)
    {
        ok(Table->NumEntries != 0, "The table is empty\n");
        for (i = 0; i < Table->NumEntries; i++)
        {
            ok(Table->Table[i].Address.si_family == AF_INET, "Row %lu: family %u\n", i, Table->Table[i].Address.si_family);
            ok(IN_MULTICAST(ntohl(Table->Table[i].Address.Ipv4.sin_addr.s_addr)), "Row %lu is not multicast\n", i);
            memset(&Row, 0, sizeof(Row));
            Row.Address = Table->Table[i].Address;
            Row.InterfaceIndex = Table->Table[i].InterfaceIndex;
            Error = pGetMulticastIpAddressEntry(&Row);
            ok(Error == NO_ERROR, "Row %lu: error %lu\n", i, Error);
            ok(Row.InterfaceLuid.Value == Table->Table[i].InterfaceLuid.Value, "Row %lu: wrong interface\n", i);
            Index = Table->Table[i].InterfaceIndex;
        }
        FreeMibTable(Table);
    }

    memset(&Row, 0, sizeof(Row));
    ok(pGetMulticastIpAddressEntry(NULL) == ERROR_INVALID_PARAMETER, "NULL row was accepted\n");
    Row.InterfaceIndex = Index;
    ok(pGetMulticastIpAddressEntry(&Row) == ERROR_INVALID_PARAMETER, "A row without an address was accepted\n");
    Row.Address.Ipv4.sin_family = AF_INET;
    Row.Address.Ipv4.sin_addr.s_addr = htonl(0xefc80102);
    Error = pGetMulticastIpAddressEntry(&Row);
    if (Index)
        ok(Error == Unknown, "Error %lu, expected %lu\n", Error, Unknown);
    Row.InterfaceIndex = 0;
    ok(pGetMulticastIpAddressEntry(&Row) == ERROR_INVALID_PARAMETER, "A row without an interface was accepted\n");
    Row.InterfaceIndex = 0x7ffffffe;
    ok(pGetMulticastIpAddressEntry(&Row) == ERROR_FILE_NOT_FOUND, "An unknown interface was accepted\n");
}

static VOID
TestAnycast(VOID)
{
    MIB_ANYCASTIPADDRESS_ROW Anycast;
    NET_IFINDEX Index = FirstInterface();

    memset(&Anycast, 0, sizeof(Anycast));
    ok(pGetAnycastIpAddressEntry(NULL) == ERROR_INVALID_PARAMETER, "NULL row was accepted\n");
    ok(pGetAnycastIpAddressEntry(&Anycast) == ERROR_INVALID_PARAMETER, "An empty row was accepted\n");
    Anycast.Address.Ipv4.sin_family = AF_INET;
    Anycast.Address.Ipv4.sin_addr.s_addr = htonl(0xcb007109);
    Anycast.InterfaceIndex = Index;
    if (Index)
        ok(pGetAnycastIpAddressEntry(&Anycast) == ERROR_NOT_FOUND, "An unknown address was found\n");
}

static VOID
TestDnsSettings(VOID)
{
    DNS_SETTINGS Settings = { DNS_SETTINGS_VERSION1 }, Changed = { DNS_SETTINGS_VERSION1 }, Check = { DNS_SETTINGS_VERSION1 };
    static const WCHAR Parameters[] = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    WCHAR Name[256];
    DWORD Size = ARRAYSIZE(Name), Error;
    LSTATUS Saved;

    Error = pGetDnsSettings(&Settings);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (Error)
        return;
    ok(GetComputerNameExW(ComputerNameDnsHostname, Name, &Size), "Error %lu\n", GetLastError());
    ok(Settings.Hostname && !_wcsicmp(Settings.Hostname, Name), "Host name %s, expected %s\n",
       wine_dbgstr_w(Settings.Hostname), wine_dbgstr_w(Name));

    Saved = RegGetValueW(HKEY_LOCAL_MACHINE, Parameters, L"SearchList", RRF_RT_ANY, NULL, NULL, NULL);
    ok(Saved == ERROR_SUCCESS || Saved == ERROR_FILE_NOT_FOUND, "Error %ld\n", Saved);
    if (Saved == ERROR_SUCCESS && !Settings.SearchList)
    {
        skip("The search list cannot be restored\n");
        pFreeDnsSettings(&Settings);
        return;
    }

    Changed.Flags = DNS_SETTING_SEARCHLIST;
    Changed.SearchList = L"one.example,two.example";
    Error = pSetDnsSettings(&Changed);
    if (Error == ERROR_ACCESS_DENIED)
    {
        skip("Changing the DNS settings needs an administrator\n");
    }
    else
    {
        ok(Error == NO_ERROR, "Error %lu\n", Error);
        Error = pGetDnsSettings(&Check);
        ok(Error == NO_ERROR, "Error %lu\n", Error);
        if (!Error)
        {
            ok(Check.SearchList && !wcscmp(Check.SearchList, Changed.SearchList), "Search list %s\n",
               wine_dbgstr_w(Check.SearchList));
            pFreeDnsSettings(&Check);
        }
        Changed.SearchList = Settings.SearchList ? Settings.SearchList : L"";
        ok(pSetDnsSettings(&Changed) == NO_ERROR, "The search list was not restored\n");
        if (Saved == ERROR_FILE_NOT_FOUND)
        {
            Saved = RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, Parameters, L"SearchList");
            ok(Saved == ERROR_SUCCESS || Saved == ERROR_FILE_NOT_FOUND, "Error %ld\n", Saved);
        }
    }
    pFreeDnsSettings(&Settings);
}

static VOID
TestStatistics(VOID)
{
    MIB_TCPSTATS TcpBefore, TcpAfter;
    MIB_UDPSTATS UdpBefore, UdpAfter;
    MIB_TCPSTATS2 Tcp;
    MIB_UDPSTATS2 Udp;

    ok(pGetTcpStatisticsEx2(NULL, AF_INET) == ERROR_INVALID_PARAMETER, "NULL statistics were accepted\n");
    ok(pGetTcpStatisticsEx2(&Tcp, 1234) == ERROR_INVALID_PARAMETER, "Family 1234 was accepted\n");
    ok(pGetUdpStatisticsEx2(&Udp, 1234) == ERROR_INVALID_PARAMETER, "Family 1234 was accepted\n");

    ok(GetTcpStatisticsEx(&TcpBefore, AF_INET) == NO_ERROR, "GetTcpStatisticsEx failed\n");
    ok(pGetTcpStatisticsEx2(&Tcp, AF_INET) == NO_ERROR, "GetTcpStatisticsEx2 failed\n");
    ok(GetTcpStatisticsEx(&TcpAfter, AF_INET) == NO_ERROR, "GetTcpStatisticsEx failed\n");
    ok(Tcp.dwRtoMin == TcpBefore.dwRtoMin, "RtoMin %lu, expected %lu\n", Tcp.dwRtoMin, TcpBefore.dwRtoMin);
    ok(Tcp.dwMaxConn == TcpBefore.dwMaxConn, "MaxConn %lu, expected %lu\n", Tcp.dwMaxConn, TcpBefore.dwMaxConn);
    ok((DWORD)Tcp.dw64InSegs - TcpBefore.dwInSegs <= TcpAfter.dwInSegs - TcpBefore.dwInSegs, "Wrong InSegs\n");
    ok((DWORD)Tcp.dw64OutSegs - TcpBefore.dwOutSegs <= TcpAfter.dwOutSegs - TcpBefore.dwOutSegs, "Wrong OutSegs\n");

    ok(GetUdpStatisticsEx(&UdpBefore, AF_INET) == NO_ERROR, "GetUdpStatisticsEx failed\n");
    ok(pGetUdpStatisticsEx2(&Udp, AF_INET) == NO_ERROR, "GetUdpStatisticsEx2 failed\n");
    ok(GetUdpStatisticsEx(&UdpAfter, AF_INET) == NO_ERROR, "GetUdpStatisticsEx failed\n");
    ok((DWORD)Udp.dw64InDatagrams - UdpBefore.dwInDatagrams <= UdpAfter.dwInDatagrams - UdpBefore.dwInDatagrams,
       "Wrong InDatagrams\n");
    ok((DWORD)Udp.dw64OutDatagrams - UdpBefore.dwOutDatagrams <= UdpAfter.dwOutDatagrams - UdpBefore.dwOutDatagrams,
       "Wrong OutDatagrams\n");
}

static VOID
TestOwnerModule(VOID)
{
    TCPIP_OWNER_MODULE_BASIC_INFO *Info;
    ULONGLONG Module[TCPIP_OWNING_MODULE_SIZE] = { 0 };
    WCHAR Path[MAX_PATH], *Name;
    DWORD Size = 0, Error;

    Error = pGetOwnerModuleFromPidAndInfo(GetCurrentProcessId(), Module, TCPIP_OWNER_MODULE_INFO_BASIC, NULL, &Size);
    ok(Error == ERROR_INSUFFICIENT_BUFFER, "Error %lu\n", Error);
    ok(Size > sizeof(*Info), "Size %lu\n", Size);
    if (Error != ERROR_INSUFFICIENT_BUFFER)
        return;
    Info = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size);
    Error = pGetOwnerModuleFromPidAndInfo(GetCurrentProcessId(), Module, TCPIP_OWNER_MODULE_INFO_BASIC, Info, &Size);
    ok(Error == NO_ERROR, "Error %lu\n", Error);
    if (!Error)
    {
        GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
        Name = wcsrchr(Path, L'\\');
        ok(Name && !_wcsicmp(Info->pModuleName, Name + 1), "Module %s\n", wine_dbgstr_w(Info->pModuleName));
    }
    HeapFree(GetProcessHeap(), 0, Info);
}

static VOID
TestRouteChange(VOID)
{
    MIB_IPFORWARD_ROW2 Route;
    OVERLAPPED Overlapped = { 0 };
    HANDLE Handle = NULL;
    DWORD Error;

    Overlapped.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    Error = NotifyRouteChange(&Handle, &Overlapped);
    ok(Error == ERROR_IO_PENDING, "Error %lu\n", Error);
    if (Error == ERROR_IO_PENDING)
    {
        InitializeIpForwardEntry(&Route);
        Route.InterfaceIndex = 1;
        Route.DestinationPrefix.Prefix.Ipv4.sin_family = AF_INET;
        Route.DestinationPrefix.Prefix.Ipv4.sin_addr.s_addr = htonl(0xcb007100);
        Route.DestinationPrefix.PrefixLength = 24;
        Route.NextHop.Ipv4.sin_family = AF_INET;
        Error = CreateIpForwardEntry2(&Route);
        if (Error)
        {
            skip("The test route was not created: %lu\n", Error);
            ok(CancelIPChangeNotify(&Overlapped), "Error %lu\n", GetLastError());
        }
        else
        {
            ok(WaitForSingleObject(Overlapped.hEvent, 10000) == WAIT_OBJECT_0, "The new route was not reported\n");
            ok(DeleteIpForwardEntry2(&Route) == NO_ERROR, "The test route was not deleted\n");
        }
    }
    CloseHandle(Overlapped.hEvent);
}

static VOID
TestRelease(VOID)
{
    IP_ADAPTER_INDEX_MAP Map = { 0 };

    ok(IpReleaseAddress(NULL) == ERROR_INVALID_PARAMETER, "NULL adapter was accepted\n");
    ok(IpReleaseAddress(&Map) == ERROR_INVALID_PARAMETER, "An empty name was accepted\n");
    lstrcpyW(Map.Name, L"\\Device\\Tcpip_{12345678-1234-1234-1234-1234567890AB}");
    ok(IpReleaseAddress(&Map) == ERROR_INVALID_PARAMETER, "An unknown adapter was accepted\n");
}

START_TEST(NetworkHints)
{
    TestRouteChange();
    TestRelease();
    if (!LoadFunctions())
        return;
    TestMask();
    TestHints();
    TestTeredo();
    TestMulticast();
    TestAnycast();
    TestDnsSettings();
    TestStatistics();
    TestOwnerModule();
}
