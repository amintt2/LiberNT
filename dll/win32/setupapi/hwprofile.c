/*
 * PROJECT:     LiberNT Setup API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Hardware profile queries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "setupapi_private.h"

#define CURRENT_PROFILE_INDEX ((ULONG)-1)

static BOOL
ConnectProfileMachine(
    IN PCWSTR MachineName OPTIONAL,
    IN PVOID Reserved,
    OUT HMACHINE *Machine)
{
    CONFIGRET cr;

    *Machine = NULL;
    if (Reserved)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!MachineName || !*MachineName)
        return TRUE;

    cr = CM_Connect_MachineW(MachineName, Machine);
    if (cr != CR_SUCCESS)
    {
        SetLastError(GetErrorCodeFromCrCode(cr));
        return FALSE;
    }
    return TRUE;
}

static VOID
DisconnectProfileMachine(
    IN HMACHINE Machine)
{
    if (Machine)
        CM_Disconnect_Machine(Machine);
}

/***********************************************************************
 *              SetupDiGetHwProfileListExW (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileListExW(
    OUT PDWORD HwProfileList,
    IN DWORD HwProfileListSize,
    OUT PDWORD RequiredSize,
    OUT PDWORD CurrentlyActiveIndex OPTIONAL,
    IN PCWSTR MachineName OPTIONAL,
    IN PVOID Reserved)
{
    HWPROFILEINFO_W Current, Info;
    HMACHINE Machine;
    DWORD Count, Active = 0;
    CONFIGRET cr;

    TRACE("%p %lu %p %p %s %p\n", HwProfileList, HwProfileListSize, RequiredSize, CurrentlyActiveIndex,
          debugstr_w(MachineName), Reserved);

    if (!RequiredSize || (!HwProfileList && HwProfileListSize))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!ConnectProfileMachine(MachineName, Reserved, &Machine))
        return FALSE;

    cr = CM_Get_Hardware_Profile_Info_ExW(CURRENT_PROFILE_INDEX, &Current, 0, Machine);
    for (Count = 0; cr == CR_SUCCESS; Count++)
    {
        cr = CM_Get_Hardware_Profile_Info_ExW(Count, &Info, 0, Machine);
        if (cr != CR_SUCCESS)
            break;
        if (Count < HwProfileListSize)
            HwProfileList[Count] = Info.HWPI_ulHWProfile;
        if (Info.HWPI_ulHWProfile == Current.HWPI_ulHWProfile)
            Active = Count;
    }
    DisconnectProfileMachine(Machine);

    if (cr != CR_NO_MORE_HW_PROFILES)
    {
        SetLastError(GetErrorCodeFromCrCode(cr));
        return FALSE;
    }

    *RequiredSize = Count;
    if (CurrentlyActiveIndex)
        *CurrentlyActiveIndex = Active;
    if (Count > HwProfileListSize)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return TRUE;
}

/***********************************************************************
 *              SetupDiGetHwProfileListExA (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileListExA(
    OUT PDWORD HwProfileList,
    IN DWORD HwProfileListSize,
    OUT PDWORD RequiredSize,
    OUT PDWORD CurrentlyActiveIndex OPTIONAL,
    IN PCSTR MachineName OPTIONAL,
    IN PVOID Reserved)
{
    PWSTR MachineNameW = NULL;
    BOOL ret;

    if (MachineName && !(MachineNameW = pSetupMultiByteToUnicode(MachineName, CP_ACP)))
        return FALSE;

    ret = SetupDiGetHwProfileListExW(HwProfileList, HwProfileListSize, RequiredSize, CurrentlyActiveIndex,
                                     MachineNameW, Reserved);
    MyFree(MachineNameW);
    return ret;
}

/***********************************************************************
 *              SetupDiGetHwProfileList (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileList(
    OUT PDWORD HwProfileList,
    IN DWORD HwProfileListSize,
    OUT PDWORD RequiredSize,
    OUT PDWORD CurrentlyActiveIndex OPTIONAL)
{
    return SetupDiGetHwProfileListExW(HwProfileList, HwProfileListSize, RequiredSize, CurrentlyActiveIndex, NULL, NULL);
}

static BOOL
GetProfileName(
    IN DWORD HwProfile,
    IN PCWSTR MachineName OPTIONAL,
    IN PVOID Reserved,
    OUT HWPROFILEINFO_W *Info)
{
    HMACHINE Machine;
    ULONG Index;
    CONFIGRET cr;

    if (!ConnectProfileMachine(MachineName, Reserved, &Machine))
        return FALSE;

    if (!HwProfile)
    {
        cr = CM_Get_Hardware_Profile_Info_ExW(CURRENT_PROFILE_INDEX, Info, 0, Machine);
    }
    else
    {
        for (Index = 0; ; Index++)
        {
            cr = CM_Get_Hardware_Profile_Info_ExW(Index, Info, 0, Machine);
            if (cr != CR_SUCCESS || Info->HWPI_ulHWProfile == HwProfile)
                break;
        }
    }
    DisconnectProfileMachine(Machine);

    if (cr == CR_SUCCESS)
    {
        Info->HWPI_szFriendlyName[ARRAYSIZE(Info->HWPI_szFriendlyName) - 1] = UNICODE_NULL;
        return TRUE;
    }
    SetLastError(cr == CR_NO_MORE_HW_PROFILES ? ERROR_INVALID_HWPROFILE : GetErrorCodeFromCrCode(cr));
    return FALSE;
}

/***********************************************************************
 *              SetupDiGetHwProfileFriendlyNameExW (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileFriendlyNameExW(
    IN DWORD HwProfile,
    OUT PWSTR FriendlyName,
    IN DWORD FriendlyNameSize,
    OUT PDWORD RequiredSize OPTIONAL,
    IN PCWSTR MachineName OPTIONAL,
    IN PVOID Reserved)
{
    HWPROFILEINFO_W Info;
    DWORD Length;

    TRACE("%lu %p %lu %p %s %p\n", HwProfile, FriendlyName, FriendlyNameSize, RequiredSize, debugstr_w(MachineName),
          Reserved);

    if (!FriendlyName && FriendlyNameSize)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!GetProfileName(HwProfile, MachineName, Reserved, &Info))
        return FALSE;

    Length = lstrlenW(Info.HWPI_szFriendlyName) + 1;
    if (RequiredSize)
        *RequiredSize = Length;
    if (FriendlyNameSize < Length)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    lstrcpyW(FriendlyName, Info.HWPI_szFriendlyName);
    return TRUE;
}

/***********************************************************************
 *              SetupDiGetHwProfileFriendlyNameExA (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileFriendlyNameExA(
    IN DWORD HwProfile,
    OUT PSTR FriendlyName,
    IN DWORD FriendlyNameSize,
    OUT PDWORD RequiredSize OPTIONAL,
    IN PCSTR MachineName OPTIONAL,
    IN PVOID Reserved)
{
    HWPROFILEINFO_W Info;
    PWSTR MachineNameW = NULL;
    DWORD Length;
    BOOL ret;

    if (!FriendlyName && FriendlyNameSize)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (MachineName && !(MachineNameW = pSetupMultiByteToUnicode(MachineName, CP_ACP)))
        return FALSE;
    ret = GetProfileName(HwProfile, MachineNameW, Reserved, &Info);
    MyFree(MachineNameW);
    if (!ret)
        return FALSE;

    Length = WideCharToMultiByte(CP_ACP, 0, Info.HWPI_szFriendlyName, -1, NULL, 0, NULL, NULL);
    if (!Length)
        return FALSE;
    if (RequiredSize)
        *RequiredSize = Length;
    if (FriendlyNameSize < Length)
    {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    return WideCharToMultiByte(CP_ACP, 0, Info.HWPI_szFriendlyName, -1, FriendlyName, FriendlyNameSize, NULL, NULL) != 0;
}

/***********************************************************************
 *              SetupDiGetHwProfileFriendlyNameW (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileFriendlyNameW(
    IN DWORD HwProfile,
    OUT PWSTR FriendlyName,
    IN DWORD FriendlyNameSize,
    OUT PDWORD RequiredSize OPTIONAL)
{
    return SetupDiGetHwProfileFriendlyNameExW(HwProfile, FriendlyName, FriendlyNameSize, RequiredSize, NULL, NULL);
}

/***********************************************************************
 *              SetupDiGetHwProfileFriendlyNameA (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetHwProfileFriendlyNameA(
    IN DWORD HwProfile,
    OUT PSTR FriendlyName,
    IN DWORD FriendlyNameSize,
    OUT PDWORD RequiredSize OPTIONAL)
{
    return SetupDiGetHwProfileFriendlyNameExA(HwProfile, FriendlyName, FriendlyNameSize, RequiredSize, NULL, NULL);
}
