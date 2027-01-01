/*
 * PROJECT:     LiberNT IP Helper API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Connectivity hints, Teredo port and multicast address tables
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define IPHLPAPI_DLL_LINKAGE

#include <stdarg.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <objbase.h>
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <libernt/nlaprobe.h>

#define GUID_TEXT_LENGTH 39

DWORD WINAPI ConvertGuidToStringW(const GUID *Guid, PWSTR Text, DWORD Length);

typedef struct _HINT_CHANGE
{
    struct _HINT_CHANGE *Next;
    PNETWORK_CONNECTIVITY_HINT_CHANGE_CALLBACK Callback;
    PVOID Context;
    NL_NETWORK_CONNECTIVITY_HINT Last;
    HANDLE Stop;
    HANDLE Network;
    HANDLE Probe;
    HANDLE Address;
    HANDLE Route;
    HANDLE Thread;
    DWORD CallbackThread;
    LONG References;
} HINT_CHANGE;

static SRWLOCK HintChangeLock = SRWLOCK_INIT;
static HINT_CHANGE *HintChanges;

static DWORD
GetAdapters(ULONG Flags, IP_ADAPTER_ADDRESSES **Adapters)
{
    ULONG Size = 16384, Error;

    do
    {
        *Adapters = HeapAlloc(GetProcessHeap(), 0, Size);
        if (!*Adapters)
            return ERROR_NOT_ENOUGH_MEMORY;
        Error = GetAdaptersAddresses(AF_UNSPEC, Flags, NULL, *Adapters, &Size);
        if (Error)
        {
            HeapFree(GetProcessHeap(), 0, *Adapters);
            *Adapters = NULL;
        }
    } while (Error == ERROR_BUFFER_OVERFLOW);
    return Error == ERROR_NO_DATA ? NO_ERROR : Error;
}

static NLA_PROBE_RESULT
GetProbeResult(NET_IFINDEX Index, PCWSTR Family)
{
    WCHAR Path[ARRAYSIZE(NLA_CONNECTIVITY_KEY) + GUID_TEXT_LENGTH] = NLA_CONNECTIVITY_KEY L"\\";
    DWORD Value, Size = sizeof(Value);
    NET_LUID Luid;
    GUID Id;

    if (ConvertInterfaceIndexToLuid(Index, &Luid) || ConvertInterfaceLuidToGuid(&Luid, &Id) ||
        ConvertGuidToStringW(&Id, Path + ARRAYSIZE(NLA_CONNECTIVITY_KEY), GUID_TEXT_LENGTH) ||
        RegGetValueW(HKEY_LOCAL_MACHINE, Path, Family, RRF_RT_REG_DWORD, NULL, &Value, &Size))
    {
        return NlaProbeNotRun;
    }
    return Value;
}

static NL_NETWORK_CONNECTIVITY_LEVEL_HINT
GetFamilyLevel(BOOL Connected, BOOL Routed, NLA_PROBE_RESULT Probe)
{
    if (!Connected)
        return NetworkConnectivityLevelHintNone;
    if (Probe == NlaProbeInternet || (Probe == NlaProbeNotRun && Routed))
        return NetworkConnectivityLevelHintInternetAccess;
    if (Probe == NlaProbeCaptivePortal)
        return NetworkConnectivityLevelHintConstrainedInternetAccess;
    return NetworkConnectivityLevelHintLocalAccess;
}

static ULONG
RankLevel(NL_NETWORK_CONNECTIVITY_LEVEL_HINT Level)
{
    switch (Level)
    {
        case NetworkConnectivityLevelHintInternetAccess:
            return 3;
        case NetworkConnectivityLevelHintConstrainedInternetAccess:
            return 2;
        case NetworkConnectivityLevelHintLocalAccess:
            return 1;
        default:
            return 0;
    }
}

static NL_NETWORK_CONNECTIVITY_LEVEL_HINT
GetAdapterLevel(const IP_ADAPTER_ADDRESSES *Adapter)
{
    const IP_ADAPTER_UNICAST_ADDRESS *Address;
    const IP_ADAPTER_GATEWAY_ADDRESS *Gateway;
    NL_NETWORK_CONNECTIVITY_LEVEL_HINT Level4, Level6;
    BOOL Connected4 = FALSE, Connected6 = FALSE, Routed4 = FALSE, Routed6 = FALSE;

    if (Adapter->OperStatus != IfOperStatusUp || Adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
        return NetworkConnectivityLevelHintNone;

    for (Address = Adapter->FirstUnicastAddress; Address; Address = Address->Next)
    {
        const SOCKADDR *Socket = Address->Address.lpSockaddr;

        if (Socket->sa_family == AF_INET)
        {
            Connected4 = TRUE;
        }
        else if (Socket->sa_family == AF_INET6)
        {
            const IN6_ADDR *Value = &((const SOCKADDR_IN6 *)Socket)->sin6_addr;

            Connected6 = TRUE;
            if (!IN6_IS_ADDR_LINKLOCAL(Value) && !IN6_IS_ADDR_SITELOCAL(Value))
                Routed6 = TRUE;
        }
    }
    for (Gateway = Adapter->FirstGatewayAddress; Gateway; Gateway = Gateway->Next)
    {
        if (Gateway->Address.lpSockaddr->sa_family == AF_INET)
            Routed4 = TRUE;
    }

    Level4 = GetFamilyLevel(Connected4, Routed4,
                            Connected4 ? GetProbeResult(Adapter->IfIndex, NLA_CONNECTIVITY_IPV4) : NlaProbeNotRun);
    Level6 = GetFamilyLevel(Connected6, Routed6,
                            Connected6 ? GetProbeResult(Adapter->Ipv6IfIndex, NLA_CONNECTIVITY_IPV6) : NlaProbeNotRun);
    return RankLevel(Level4) >= RankLevel(Level6) ? Level4 : Level6;
}

/* TODO: Windows also has a metered setting for each network; here only the setting of the medium exists */
static NL_NETWORK_CONNECTIVITY_COST_HINT
GetAdapterCost(const IP_ADAPTER_ADDRESSES *Adapter)
{
    DWORD Value, Size = sizeof(Value);
    PCWSTR Medium = L"Default";

    if (Adapter->IfType == IF_TYPE_ETHERNET_CSMACD)
        Medium = L"Ethernet";
    else if (Adapter->IfType == IF_TYPE_IEEE80211)
        Medium = L"WiFi";

    if (RegGetValueW(HKEY_LOCAL_MACHINE,
                     L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\NetworkList\\DefaultMediaCost",
                     Medium, RRF_RT_REG_DWORD, NULL, &Value, &Size))
    {
        return NetworkConnectivityCostHintUnknown;
    }
    if (Value == 1)
        return NetworkConnectivityCostHintUnrestricted;
    return Value == 2 ? NetworkConnectivityCostHintFixed : NetworkConnectivityCostHintUnknown;
}

static DWORD
GetHint(NET_IFINDEX Index, NL_NETWORK_CONNECTIVITY_HINT *Hint)
{
    NL_NETWORK_CONNECTIVITY_LEVEL_HINT Best = NetworkConnectivityLevelHintNone, Level;
    NL_NETWORK_CONNECTIVITY_COST_HINT Cost = NetworkConnectivityCostHintUnknown;
    IP_ADAPTER_ADDRESSES *Adapters, *Adapter;
    DWORD Error;

    Error = GetAdapters(GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
                        GAA_FLAG_SKIP_FRIENDLY_NAME | GAA_FLAG_INCLUDE_GATEWAYS, &Adapters);
    if (Error)
        return Error;
    for (Adapter = Adapters; Adapter; Adapter = Adapter->Next)
    {
        if (Index && Adapter->IfIndex != Index && Adapter->Ipv6IfIndex != Index)
            continue;
        Level = GetAdapterLevel(Adapter);
        if (RankLevel(Level) > RankLevel(Best))
        {
            Best = Level;
            Cost = GetAdapterCost(Adapter);
        }
    }
    if (Adapters)
        HeapFree(GetProcessHeap(), 0, Adapters);

    ZeroMemory(Hint, sizeof(*Hint));
    Hint->ConnectivityLevel = Best;
    Hint->ConnectivityCost = Cost;
    return NO_ERROR;
}

static BOOL
SameHint(const NL_NETWORK_CONNECTIVITY_HINT *Left, const NL_NETWORK_CONNECTIVITY_HINT *Right)
{
    return Left->ConnectivityLevel == Right->ConnectivityLevel && Left->ConnectivityCost == Right->ConnectivityCost &&
           Left->ApproachingDataLimit == Right->ApproachingDataLimit && Left->OverDataLimit == Right->OverDataLimit &&
           Left->Roaming == Right->Roaming;
}

NETIOAPI_API
GetNetworkConnectivityHint(NL_NETWORK_CONNECTIVITY_HINT *ConnectivityHint)
{
    if (!ConnectivityHint)
        return ERROR_INVALID_PARAMETER;
    return GetHint(0, ConnectivityHint);
}

NETIOAPI_API
GetNetworkConnectivityHintForInterface(NET_IFINDEX InterfaceIndex, NL_NETWORK_CONNECTIVITY_HINT *ConnectivityHint)
{
    NET_LUID Luid;

    if (!ConnectivityHint || !InterfaceIndex)
        return ERROR_INVALID_PARAMETER;
    if (ConvertInterfaceIndexToLuid(InterfaceIndex, &Luid))
        return ERROR_FILE_NOT_FOUND;
    return GetHint(InterfaceIndex, ConnectivityHint);
}

static VOID
ReleaseHintChange(HINT_CHANGE *Change)
{
    if (InterlockedDecrement(&Change->References))
        return;
    if (Change->Address)
        CancelMibChangeNotify2(Change->Address);
    if (Change->Route)
        CancelMibChangeNotify2(Change->Route);
    if (Change->Stop)
        CloseHandle(Change->Stop);
    if (Change->Network)
        CloseHandle(Change->Network);
    if (Change->Probe)
        CloseHandle(Change->Probe);
    if (Change->Thread)
        CloseHandle(Change->Thread);
    HeapFree(GetProcessHeap(), 0, Change);
}

static VOID NETIOAPI_API_
AddressChanged(PVOID Context, PMIB_UNICASTIPADDRESS_ROW Row, MIB_NOTIFICATION_TYPE Type)
{
    UNREFERENCED_PARAMETER(Row);
    UNREFERENCED_PARAMETER(Type);
    SetEvent(Context);
}

static VOID NETIOAPI_API_
RouteChanged(PVOID Context, PMIB_IPFORWARD_ROW2 Row, MIB_NOTIFICATION_TYPE Type)
{
    UNREFERENCED_PARAMETER(Row);
    UNREFERENCED_PARAMETER(Type);
    SetEvent(Context);
}

static DWORD WINAPI
HintChangeThread(PVOID Parameter)
{
    HINT_CHANGE *Change = Parameter;
    HANDLE Events[3] = { Change->Stop, Change->Network, Change->Probe };
    NL_NETWORK_CONNECTIVITY_HINT Hint;
    DWORD Index = WAIT_OBJECT_0 + 2;
    HKEY Key;

    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, NLA_SERVICE_KEY, 0, KEY_NOTIFY, &Key))
        Key = NULL;
    for (;;)
    {
        if (Key && Index == WAIT_OBJECT_0 + 2)
            RegNotifyChangeKeyValue(Key, TRUE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, Change->Probe, TRUE);
        if (!GetHint(0, &Hint) && !SameHint(&Hint, &Change->Last) &&
            WaitForSingleObject(Change->Stop, 0) == WAIT_TIMEOUT)
        {
            Change->Last = Hint;
            Change->Callback(Change->Context, Hint);
        }
        Index = WaitForMultipleObjects(ARRAYSIZE(Events), Events, FALSE, INFINITE);
        if (Index != WAIT_OBJECT_0 + 1 && Index != WAIT_OBJECT_0 + 2)
            break;
    }
    if (Key)
        RegCloseKey(Key);
    ReleaseHintChange(Change);
    return 0;
}

static HINT_CHANGE *
CreateHintChange(VOID)
{
    HINT_CHANGE *Change = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*Change));

    if (Change)
    {
        Change->References = 1;
        Change->CallbackThread = GetCurrentThreadId();
    }
    return Change;
}

static VOID
PublishHintChange(HINT_CHANGE *Change, HANDLE *NotificationHandle)
{
    InterlockedIncrement(&Change->References);
    AcquireSRWLockExclusive(&HintChangeLock);
    Change->Next = HintChanges;
    HintChanges = Change;
    ReleaseSRWLockExclusive(&HintChangeLock);
    *NotificationHandle = Change;
}

BOOL
IphlpapiCancelHintChange(HANDLE NotificationHandle)
{
    HINT_CHANGE **Link, *Change;

    AcquireSRWLockExclusive(&HintChangeLock);
    for (Link = &HintChanges; (Change = *Link) != NULL && Change != NotificationHandle; Link = &Change->Next);
    if (Change)
        *Link = Change->Next;
    ReleaseSRWLockExclusive(&HintChangeLock);
    if (!Change)
        return FALSE;

    if (Change->Stop)
        SetEvent(Change->Stop);
    if (Change->Thread && Change->CallbackThread != GetCurrentThreadId())
        WaitForSingleObject(Change->Thread, INFINITE);
    ReleaseHintChange(Change);
    return TRUE;
}

NETIOAPI_API
NotifyNetworkConnectivityHintChange(
    PNETWORK_CONNECTIVITY_HINT_CHANGE_CALLBACK Callback,
    PVOID CallerContext,
    BOOLEAN InitialNotification,
    PHANDLE NotificationHandle)
{
    HINT_CHANGE *Change;
    DWORD Error, ThreadId;

    if (!Callback || !NotificationHandle)
        return ERROR_INVALID_PARAMETER;
    *NotificationHandle = NULL;

    Change = CreateHintChange();
    if (!Change)
        return ERROR_NOT_ENOUGH_MEMORY;
    Change->Callback = Callback;
    Change->Context = CallerContext;
    Change->Stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    Change->Network = CreateEventW(NULL, FALSE, FALSE, NULL);
    Change->Probe = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!Change->Stop || !Change->Network || !Change->Probe)
        Error = ERROR_NOT_ENOUGH_MEMORY;
    else
        Error = NotifyUnicastIpAddressChange(AF_UNSPEC, AddressChanged, Change->Network, FALSE, &Change->Address);
    if (!Error)
        Error = NotifyRouteChange2(AF_UNSPEC, RouteChanged, Change->Network, FALSE, &Change->Route);
    if (!Error)
        Error = GetHint(0, &Change->Last);
    if (!Error)
    {
        InterlockedIncrement(&Change->References);
        Change->Thread = CreateThread(NULL, 0, HintChangeThread, Change, CREATE_SUSPENDED, &ThreadId);
        if (!Change->Thread)
        {
            Error = GetLastError();
            InterlockedDecrement(&Change->References);
        }
    }
    if (!Error)
    {
        PublishHintChange(Change, NotificationHandle);
        if (InitialNotification)
            Callback(CallerContext, Change->Last);
        Change->CallbackThread = ThreadId;
        ResumeThread(Change->Thread);
    }
    ReleaseHintChange(Change);
    return Error;
}

NETIOAPI_API
GetTeredoPort(USHORT *Port)
{
    if (!Port)
        return ERROR_INVALID_PARAMETER;
    /* There is no Teredo client. */
    return ERROR_NOT_READY;
}

NETIOAPI_API
NotifyTeredoPortChange(
    PTEREDO_PORT_CHANGE_CALLBACK Callback,
    PVOID CallerContext,
    BOOLEAN InitialNotification,
    HANDLE *NotificationHandle)
{
    HINT_CHANGE *Change;

    if (!Callback || !NotificationHandle)
        return ERROR_INVALID_PARAMETER;
    *NotificationHandle = NULL;
    Change = CreateHintChange();
    if (!Change)
        return ERROR_NOT_ENOUGH_MEMORY;
    PublishHintChange(Change, NotificationHandle);
    if (InitialNotification)
        Callback(CallerContext, 0, MibInitialNotification);
    ReleaseHintChange(Change);
    return NO_ERROR;
}

NETIOAPI_API
ConvertIpv4MaskToLength(ULONG Mask, PUINT8 MaskLength)
{
    ULONG Host = ~ntohl(Mask);
    UINT8 Length = 32;

    if (!MaskLength || (Host & (Host + 1)))
        return ERROR_INVALID_PARAMETER;
    for (; Host; Host >>= 1)
        Length--;
    *MaskLength = Length;
    return NO_ERROR;
}

static ULONG
FillMulticastRows(ADDRESS_FAMILY Family, const IP_ADAPTER_ADDRESSES *Adapters, MIB_MULTICASTIPADDRESS_ROW *Rows)
{
    const IP_ADAPTER_MULTICAST_ADDRESS *Address;
    ULONG Count = 0;

    for (; Adapters; Adapters = Adapters->Next)
    {
        for (Address = Adapters->FirstMulticastAddress; Address; Address = Address->Next)
        {
            const SOCKADDR *Socket = Address->Address.lpSockaddr;

            if ((Socket->sa_family != AF_INET && Socket->sa_family != AF_INET6) ||
                (Family != AF_UNSPEC && Socket->sa_family != Family))
            {
                continue;
            }
            if (Rows)
            {
                MIB_MULTICASTIPADDRESS_ROW *Row = &Rows[Count];

                if (Socket->sa_family == AF_INET)
                {
                    Row->Address.Ipv4 = *(const SOCKADDR_IN *)Socket;
                    Row->InterfaceIndex = Adapters->IfIndex;
                }
                else
                {
                    Row->Address.Ipv6 = *(const SOCKADDR_IN6 *)Socket;
                    Row->InterfaceIndex = Adapters->Ipv6IfIndex;
                    Row->ScopeId = Row->Address.Ipv6.sin6_scope_struct;
                }
                Row->InterfaceLuid = Adapters->Luid;
            }
            Count++;
        }
    }
    return Count;
}

NETIOAPI_API
GetMulticastIpAddressTable(ADDRESS_FAMILY Family, PMIB_MULTICASTIPADDRESS_TABLE *Table)
{
    IP_ADAPTER_ADDRESSES *Adapters;
    ULONG Count;
    DWORD Error;

    if (!Table || (Family != AF_UNSPEC && Family != AF_INET && Family != AF_INET6))
        return ERROR_INVALID_PARAMETER;
    *Table = NULL;
    Error = GetAdapters(GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_DNS_SERVER |
                        GAA_FLAG_SKIP_FRIENDLY_NAME, &Adapters);
    if (Error)
        return Error;

    Count = FillMulticastRows(Family, Adapters, NULL);
    if (!Count)
    {
        Error = ERROR_NOT_FOUND;
    }
    else
    {
        *Table = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                           FIELD_OFFSET(MIB_MULTICASTIPADDRESS_TABLE, Table) + Count * sizeof(MIB_MULTICASTIPADDRESS_ROW));
        if (*Table)
            (*Table)->NumEntries = FillMulticastRows(Family, Adapters, (*Table)->Table);
        else
            Error = ERROR_NOT_ENOUGH_MEMORY;
    }
    if (Adapters)
        HeapFree(GetProcessHeap(), 0, Adapters);
    return Error;
}

static DWORD
CheckAddressKey(const SOCKADDR_INET *Address, const NET_LUID *Luid, NET_IFINDEX Index, NET_LUID *Interface)
{
    if (Address->si_family != AF_INET && Address->si_family != AF_INET6)
        return ERROR_INVALID_PARAMETER;
    if (Luid->Value)
    {
        *Interface = *Luid;
        return ConvertInterfaceLuidToIndex(Interface, &Index) ? ERROR_FILE_NOT_FOUND : NO_ERROR;
    }
    if (!Index)
        return ERROR_INVALID_PARAMETER;
    return ConvertInterfaceIndexToLuid(Index, Interface) ? ERROR_FILE_NOT_FOUND : NO_ERROR;
}

static BOOL
SameAddress(const SOCKADDR_INET *Left, const SOCKADDR_INET *Right)
{
    if (Left->si_family != Right->si_family)
        return FALSE;
    if (Left->si_family == AF_INET)
        return Left->Ipv4.sin_addr.s_addr == Right->Ipv4.sin_addr.s_addr;
    return IN6_ADDR_EQUAL(&Left->Ipv6.sin6_addr, &Right->Ipv6.sin6_addr);
}

NETIOAPI_API
GetMulticastIpAddressEntry(PMIB_MULTICASTIPADDRESS_ROW Row)
{
    PMIB_MULTICASTIPADDRESS_TABLE Table;
    NET_LUID Luid;
    DWORD Error;
    ULONG Index;

    if (!Row)
        return ERROR_INVALID_PARAMETER;
    Error = CheckAddressKey(&Row->Address, &Row->InterfaceLuid, Row->InterfaceIndex, &Luid);
    if (!Error)
        Error = GetMulticastIpAddressTable(Row->Address.si_family, &Table);
    if (Error)
        return Error;
    Error = ERROR_NOT_FOUND;
    for (Index = 0; Index < Table->NumEntries; Index++)
    {
        if (Table->Table[Index].InterfaceLuid.Value == Luid.Value && SameAddress(&Table->Table[Index].Address, &Row->Address))
        {
            *Row = Table->Table[Index];
            Error = NO_ERROR;
            break;
        }
    }
    FreeMibTable(Table);
    return Error;
}

NETIOAPI_API
GetAnycastIpAddressEntry(PMIB_ANYCASTIPADDRESS_ROW Row)
{
    PMIB_ANYCASTIPADDRESS_TABLE Table;
    NET_LUID Luid;
    DWORD Error;
    ULONG Index;

    if (!Row)
        return ERROR_INVALID_PARAMETER;
    Error = CheckAddressKey(&Row->Address, &Row->InterfaceLuid, Row->InterfaceIndex, &Luid);
    if (!Error)
        Error = GetAnycastIpAddressTable(Row->Address.si_family, &Table);
    if (Error)
        return Error;
    Error = ERROR_NOT_FOUND;
    for (Index = 0; Index < Table->NumEntries; Index++)
    {
        if (Table->Table[Index].InterfaceLuid.Value == Luid.Value && SameAddress(&Table->Table[Index].Address, &Row->Address))
        {
            *Row = Table->Table[Index];
            Error = NO_ERROR;
            break;
        }
    }
    FreeMibTable(Table);
    return Error;
}
