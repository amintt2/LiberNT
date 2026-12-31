/*
 * PROJECT:     LiberNT Power Profile Helper DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Device power list
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <winuser.h>
#define NTOS_MODE_USER
#include <ndk/pofuncs.h>
#include <cfgmgr32.h>
#include <powrprof.h>
#include <initguid.h>
#include <wdmguid.h>
#include <wmium.h>
#include <wine/debug.h>

WINE_DEFAULT_DEBUG_CHANNEL(powrprof);

#define DEVICEPOWER_KNOWN_FLAGS (DEVICEPOWER_HARDWAREID | DEVICEPOWER_AND_OPERATION | \
                                 DEVICEPOWER_FILTER_DEVICES_PRESENT | DEVICEPOWER_FILTER_WAKEENABLED | \
                                 DEVICEPOWER_FILTER_WAKEPROGRAMMABLE | DEVICEPOWER_FILTER_ON_NAME)

typedef struct _DEVICE_POWER_DATA
{
    ULONG PD_Size;
    DEVICE_POWER_STATE PD_MostRecentPowerState;
    ULONG PD_Capabilities;
    ULONG PD_D1Latency;
    ULONG PD_D2Latency;
    ULONG PD_D3Latency;
    DEVICE_POWER_STATE PD_PowerStateMapping[PowerSystemMaximum];
    SYSTEM_POWER_STATE PD_DeepestSystemWake;
} DEVICE_POWER_DATA;

typedef struct _DEVICE_POWER_ENTRY
{
    BOOL Present;
    ULONG Capabilities;
    PWSTR InstanceId;
    PWSTR Name;
    PWSTR HardwareIds;
} DEVICE_POWER_ENTRY, *PDEVICE_POWER_ENTRY;

typedef struct _DEVICE_POWER_LIST
{
    ULONG Count;
    ULONG Allocated;
    PDEVICE_POWER_ENTRY Entries;
} DEVICE_POWER_LIST, *PDEVICE_POWER_LIST;

static SRWLOCK DeviceListLock = SRWLOCK_INIT;
static PDEVICE_POWER_LIST OpenDeviceList;

/* The result ends with two terminators, whatever the registry holds */
static PWSTR
GetDeviceString(
    DEVINST DevInst,
    ULONG Property)
{
    ULONG Type, Size = 0;
    PWSTR Buffer;
    CONFIGRET Result;

    Result = CM_Get_DevNode_Registry_PropertyW(DevInst, Property, &Type, NULL, &Size, 0);
    if ((Result != CR_BUFFER_SMALL && Result != CR_SUCCESS) || Size < sizeof(WCHAR))
        return NULL;

    Buffer = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Size + 2 * sizeof(WCHAR));
    if (!Buffer)
        return NULL;
    Result = CM_Get_DevNode_Registry_PropertyW(DevInst, Property, &Type, Buffer, &Size, 0);
    if (Result != CR_SUCCESS || (Type != REG_SZ && Type != REG_MULTI_SZ) || !Buffer[0])
    {
        HeapFree(GetProcessHeap(), 0, Buffer);
        return NULL;
    }
    return Buffer;
}

static PWSTR
CopyString(
    PCWSTR String)
{
    SIZE_T Size = (wcslen(String) + 1) * sizeof(WCHAR);
    PWSTR Copy = HeapAlloc(GetProcessHeap(), 0, Size);

    if (Copy)
        memcpy(Copy, String, Size);
    return Copy;
}

static ULONG
GetDeviceCapabilities(
    DEVINST DevInst)
{
    static const ULONG Supported[PowerSystemMaximum] =
    {
        0, PDCAP_S0_SUPPORTED, PDCAP_S1_SUPPORTED, PDCAP_S2_SUPPORTED,
        PDCAP_S3_SUPPORTED, PDCAP_S4_SUPPORTED, PDCAP_S5_SUPPORTED
    };
    static const ULONG Wake[] =
    {
        0, PDCAP_WAKE_FROM_S0_SUPPORTED, PDCAP_WAKE_FROM_S1_SUPPORTED,
        PDCAP_WAKE_FROM_S2_SUPPORTED, PDCAP_WAKE_FROM_S3_SUPPORTED
    };
    DEVICE_POWER_DATA Data;
    ULONG Type, Size = sizeof(Data), Capabilities, State;

    if (CM_Get_DevNode_Registry_PropertyW(DevInst, CM_DRP_DEVICE_POWER_DATA, &Type, &Data, &Size, 0) != CR_SUCCESS ||
        Size != sizeof(Data))
    {
        return 0;
    }

    Capabilities = Data.PD_Capabilities;
    for (State = PowerSystemWorking; State < PowerSystemMaximum; State++)
    {
        if (Data.PD_PowerStateMapping[State] != PowerDeviceUnspecified)
            Capabilities |= Supported[State];
        if (State < _countof(Wake) && Data.PD_DeepestSystemWake >= State)
            Capabilities |= Wake[State];
    }
    return Capabilities;
}

static VOID
FreeDeviceList(
    PDEVICE_POWER_LIST List)
{
    ULONG Index;

    for (Index = 0; Index < List->Count; Index++)
    {
        HeapFree(GetProcessHeap(), 0, List->Entries[Index].InstanceId);
        HeapFree(GetProcessHeap(), 0, List->Entries[Index].Name);
        HeapFree(GetProcessHeap(), 0, List->Entries[Index].HardwareIds);
    }
    HeapFree(GetProcessHeap(), 0, List->Entries);
    HeapFree(GetProcessHeap(), 0, List);
}

static BOOL
AddDevice(
    PDEVICE_POWER_LIST List,
    PWSTR InstanceId)
{
    PDEVICE_POWER_ENTRY Entry = &List->Entries[List->Count];
    DEVINST DevInst;
    ULONG Status, Problem;

    if (CM_Locate_DevNodeW(&DevInst, InstanceId, CM_LOCATE_DEVNODE_PHANTOM) != CR_SUCCESS)
        return TRUE;

    Entry->InstanceId = CopyString(InstanceId);
    if (!Entry->InstanceId)
        return FALSE;
    List->Count++;

    Entry->Present = CM_Get_DevNode_Status(&Status, &Problem, DevInst, 0) == CR_SUCCESS;
    if (Entry->Present)
        Entry->Capabilities = GetDeviceCapabilities(DevInst);
    Entry->HardwareIds = GetDeviceString(DevInst, CM_DRP_HARDWAREID);
    Entry->Name = GetDeviceString(DevInst, CM_DRP_FRIENDLYNAME);
    if (!Entry->Name)
        Entry->Name = GetDeviceString(DevInst, CM_DRP_DEVICEDESC);
    if (!Entry->Name)
        Entry->Name = CopyString(InstanceId);
    return Entry->Name != NULL;
}

static PDEVICE_POWER_LIST
BuildDeviceList(VOID)
{
    PDEVICE_POWER_LIST List;
    PWSTR Ids = NULL, Id;
    ULONG Length;
    CONFIGRET Result;

    do
    {
        if (Ids)
            HeapFree(GetProcessHeap(), 0, Ids);
        Ids = NULL;
        Result = CM_Get_Device_ID_List_SizeW(&Length, NULL, CM_GETIDLIST_FILTER_NONE);
        if (Result != CR_SUCCESS)
            break;
        Ids = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ((SIZE_T)Length + 2) * sizeof(WCHAR));
        if (!Ids)
        {
            Result = CR_OUT_OF_MEMORY;
            break;
        }
        Result = CM_Get_Device_ID_ListW(NULL, Ids, Length, CM_GETIDLIST_FILTER_NONE);
    }
    while (Result == CR_BUFFER_SMALL);

    if (Result != CR_SUCCESS)
    {
        if (Ids)
            HeapFree(GetProcessHeap(), 0, Ids);
        SetLastError(CM_MapCrToWin32Err(Result, ERROR_GEN_FAILURE));
        return NULL;
    }

    List = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*List));
    if (List)
    {
        for (Id = Ids; *Id; Id += wcslen(Id) + 1)
            List->Allocated++;
        List->Entries = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                  max(List->Allocated, 1) * sizeof(*List->Entries));
        for (Id = Ids; List->Entries && *Id; Id += wcslen(Id) + 1)
        {
            if (!AddDevice(List, Id))
                break;
        }
        if (!List->Entries || *Id)
        {
            FreeDeviceList(List);
            List = NULL;
        }
    }
    HeapFree(GetProcessHeap(), 0, Ids);

    if (!List)
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return List;
}

static DWORD
OpenWakeSwitch(
    PDEVICE_POWER_ENTRY Entry,
    ULONG Access,
    PWSTR *InstanceName,
    WMIHANDLE *Handle)
{
    SIZE_T Length = wcslen(Entry->InstanceId) + 16;
    GUID Guid = GUID_POWER_DEVICE_WAKE_ENABLE;
    DWORD Error;

    *InstanceName = HeapAlloc(GetProcessHeap(), 0, Length * sizeof(WCHAR));
    if (!*InstanceName)
        return ERROR_NOT_ENOUGH_MEMORY;
    Error = WmiDevInstToInstanceNameW(*InstanceName, (ULONG)Length, Entry->InstanceId, 0) ? ERROR_SUCCESS : ERROR_INVALID_NAME;
    if (Error == ERROR_SUCCESS)
        Error = WmiOpenBlock(&Guid, Access, Handle);
    if (Error != ERROR_SUCCESS)
        HeapFree(GetProcessHeap(), 0, *InstanceName);
    return Error;
}

static DWORD
QueryWakeEnabled(
    PDEVICE_POWER_ENTRY Entry,
    BOOLEAN *Enabled)
{
    DECLSPEC_ALIGN(8) BYTE Buffer[2048];
    PWNODE_SINGLE_INSTANCE Node = (PWNODE_SINGLE_INSTANCE)Buffer;
    ULONG Size = sizeof(Buffer);
    PWSTR InstanceName;
    WMIHANDLE Handle;
    DWORD Error;

    *Enabled = FALSE;
    if (!Entry->Present)
        return ERROR_NOT_SUPPORTED;
    Error = OpenWakeSwitch(Entry, WMIGUID_QUERY, &InstanceName, &Handle);
    if (Error != ERROR_SUCCESS)
        return Error;

    Error = WmiQuerySingleInstanceW(Handle, InstanceName, &Size, Buffer);
    if (Error == ERROR_SUCCESS)
    {
        if (Size < sizeof(*Node) || Size > sizeof(Buffer) || Node->SizeDataBlock < sizeof(BOOLEAN) ||
            Node->DataBlockOffset > Size - sizeof(BOOLEAN))
        {
            Error = ERROR_INVALID_DATA;
        }
        else
        {
            *Enabled = Buffer[Node->DataBlockOffset] != 0;
        }
    }
    WmiCloseBlock(Handle);
    HeapFree(GetProcessHeap(), 0, InstanceName);
    return Error;
}

static DWORD
SetWakeEnabled(
    PDEVICE_POWER_ENTRY Entry,
    BOOLEAN Enable)
{
    PWSTR InstanceName;
    WMIHANDLE Handle;
    DWORD Error;

    Error = OpenWakeSwitch(Entry, WMIGUID_SET, &InstanceName, &Handle);
    if (Error != ERROR_SUCCESS)
        return Error;
    Error = WmiSetSingleInstanceW(Handle, InstanceName, 0, sizeof(Enable), &Enable);
    WmiCloseBlock(Handle);
    HeapFree(GetProcessHeap(), 0, InstanceName);
    return Error;
}

static BOOL
IsDeviceNamed(
    PDEVICE_POWER_ENTRY Entry,
    PCWSTR Name)
{
    PCWSTR Id;

    if (!_wcsicmp(Entry->Name, Name))
        return TRUE;
    for (Id = Entry->HardwareIds; Id && *Id; Id += wcslen(Id) + 1)
    {
        if (!_wcsicmp(Id, Name))
            return TRUE;
    }
    return FALSE;
}

static BOOL
IsDeviceWanted(
    PDEVICE_POWER_ENTRY Entry,
    ULONG Flags,
    ULONG Capabilities,
    PCWSTR Name)
{
    ULONG Matching = Entry->Capabilities & Capabilities;
    BOOLEAN Enabled;

    if ((Flags & DEVICEPOWER_FILTER_DEVICES_PRESENT) && !Entry->Present)
        return FALSE;
    if ((Flags & DEVICEPOWER_HARDWAREID) && !Entry->HardwareIds)
        return FALSE;
    if (Name && !IsDeviceNamed(Entry, Name))
        return FALSE;
    if ((Flags & DEVICEPOWER_AND_OPERATION) ? Matching != Capabilities : (Capabilities && !Matching))
        return FALSE;
    if (Flags & (DEVICEPOWER_FILTER_WAKEENABLED | DEVICEPOWER_FILTER_WAKEPROGRAMMABLE))
    {
        if (QueryWakeEnabled(Entry, &Enabled) != ERROR_SUCCESS)
            return FALSE;
        if ((Flags & DEVICEPOWER_FILTER_WAKEENABLED) && !Enabled)
            return FALSE;
    }
    return TRUE;
}

BOOLEAN WINAPI
DevicePowerOpen(
    ULONG DebugMask)
{
    PDEVICE_POWER_LIST List, OldList;

    TRACE("(0x%lx)\n", DebugMask);

    if (DebugMask)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    List = BuildDeviceList();
    if (!List)
        return FALSE;

    AcquireSRWLockExclusive(&DeviceListLock);
    OldList = OpenDeviceList;
    OpenDeviceList = List;
    ReleaseSRWLockExclusive(&DeviceListLock);
    if (OldList)
        FreeDeviceList(OldList);
    return TRUE;
}

BOOLEAN WINAPI
DevicePowerClose(VOID)
{
    PDEVICE_POWER_LIST List;

    TRACE("()\n");

    AcquireSRWLockExclusive(&DeviceListLock);
    List = OpenDeviceList;
    OpenDeviceList = NULL;
    ReleaseSRWLockExclusive(&DeviceListLock);

    if (!List)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    FreeDeviceList(List);
    return TRUE;
}

BOOLEAN WINAPI
DevicePowerEnumDevices(
    ULONG QueryIndex,
    ULONG QueryInterpretationFlags,
    ULONG QueryFlags,
    PBYTE pReturnBuffer,
    PULONG pBufferSize)
{
    PDEVICE_POWER_LIST List, OwnList = NULL;
    PWSTR Name = NULL;
    PCWSTR Result;
    ULONG Index, Size;
    DWORD Error = ERROR_NO_MORE_ITEMS;

    TRACE("(%lu,0x%lx,0x%lx,%p,%p)\n", QueryIndex, QueryInterpretationFlags, QueryFlags, pReturnBuffer, pBufferSize);

    /* TODO: DEVICEPOWER_FILTER_HARDWARE is not documented */
    if (!pBufferSize || (QueryInterpretationFlags & ~DEVICEPOWER_KNOWN_FLAGS) ||
        ((QueryInterpretationFlags & DEVICEPOWER_FILTER_ON_NAME) && !pReturnBuffer))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    if (QueryInterpretationFlags & DEVICEPOWER_FILTER_ON_NAME)
    {
        Name = CopyString((PCWSTR)pReturnBuffer);
        if (!Name)
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
    }

    AcquireSRWLockShared(&DeviceListLock);
    List = OpenDeviceList;
    if (!List)
        List = OwnList = BuildDeviceList();
    if (!List)
        Error = GetLastError();

    for (Index = 0; List && Index < List->Count; Index++)
    {
        if (!IsDeviceWanted(&List->Entries[Index], QueryInterpretationFlags, QueryFlags, Name))
            continue;
        if (QueryIndex--)
            continue;

        Result = (QueryInterpretationFlags & DEVICEPOWER_HARDWAREID) ? List->Entries[Index].HardwareIds : List->Entries[Index].Name;
        Size = (ULONG)(wcslen(Result) + 1) * sizeof(WCHAR);
        Error = ERROR_SUCCESS;
        if (pReturnBuffer && *pBufferSize < Size)
            Error = ERROR_INSUFFICIENT_BUFFER;
        else if (pReturnBuffer)
            memcpy(pReturnBuffer, Result, Size);
        *pBufferSize = Size;
        break;
    }
    ReleaseSRWLockShared(&DeviceListLock);

    if (OwnList)
        FreeDeviceList(OwnList);
    if (Name)
        HeapFree(GetProcessHeap(), 0, Name);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error == ERROR_SUCCESS;
}

DWORD WINAPI
DevicePowerSetDeviceState(
    LPCWSTR DeviceDescription,
    ULONG SetFlags,
    PVOID SetData)
{
    PDEVICE_POWER_LIST List, OwnList = NULL;
    BOOLEAN Enabled;
    ULONG Index;
    DWORD Error = ERROR_FILE_NOT_FOUND;

    TRACE("(%s,0x%lx,%p)\n", debugstr_w(DeviceDescription), SetFlags, SetData);

    if (!DeviceDescription || SetData ||
        (SetFlags != DEVICEPOWER_SET_WAKEENABLED && SetFlags != DEVICEPOWER_CLEAR_WAKEENABLED))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_INVALID_PARAMETER;
    }

    AcquireSRWLockShared(&DeviceListLock);
    List = OpenDeviceList;
    if (!List)
        List = OwnList = BuildDeviceList();
    if (!List)
        Error = GetLastError();

    for (Index = 0; List && Index < List->Count; Index++)
    {
        if (!IsDeviceNamed(&List->Entries[Index], DeviceDescription))
            continue;
        Error = QueryWakeEnabled(&List->Entries[Index], &Enabled);
        if (Error != ERROR_SUCCESS)
            continue;
        Error = SetWakeEnabled(&List->Entries[Index], SetFlags == DEVICEPOWER_SET_WAKEENABLED);
        break;
    }
    ReleaseSRWLockShared(&DeviceListLock);

    if (OwnList)
        FreeDeviceList(OwnList);
    if (Error != ERROR_SUCCESS)
        SetLastError(Error);
    return Error;
}
