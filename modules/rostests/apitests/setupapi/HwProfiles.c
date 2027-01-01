/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hardware profile list and names
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>

START_TEST(HwProfiles)
{
    HWPROFILEINFO_W Current, Info;
    DWORD List[64], Required = 0, Active = MAXDWORD, Length = 0, LengthA = 0, i;
    WCHAR Name[MAX_PROFILE_LEN], Same[MAX_PROFILE_LEN];
    CHAR NameA[MAX_PROFILE_LEN * 2], Expected[MAX_PROFILE_LEN * 2];
    CONFIGRET cr;
    BOOL Ret;

    cr = CM_Get_Hardware_Profile_Info_ExW((ULONG)-1, &Current, 0, NULL);
    ok(cr == CR_SUCCESS, "Current profile: 0x%lx\n", cr);
    cr = CM_Get_Hardware_Profile_Info_ExW(0, &Info, 0, NULL);
    ok(cr == CR_SUCCESS && Info.HWPI_ulHWProfile != 0, "First profile: 0x%lx, id %lu\n", cr, Info.HWPI_ulHWProfile);
    cr = CM_Get_Hardware_Profile_Info_ExW(5000, &Info, 0, NULL);
    ok(cr == CR_NO_MORE_HW_PROFILES, "Profile index 5000: 0x%lx\n", cr);

    SetLastError(0xdeadbeef);
    Ret = SetupDiGetHwProfileList(NULL, 0, &Required, NULL);
    ok(!Ret && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "No buffer: ret %d error 0x%lx\n", Ret, GetLastError());
    ok(Required >= 1 && Required <= ARRAYSIZE(List), "%lu profiles\n", Required);

    memset(List, 0, sizeof(List));
    Ret = SetupDiGetHwProfileList(List, ARRAYSIZE(List), &Required, &Active);
    ok(Ret, "SetupDiGetHwProfileList: 0x%lx\n", GetLastError());
    ok(Active < Required && List[Active] == Current.HWPI_ulHWProfile, "Active index %lu of %lu, expected profile %lu\n",
       Active, Required, Current.HWPI_ulHWProfile);
    for (i = 0; i < Required && i < ARRAYSIZE(List); i++)
        ok(List[i] != 0, "Entry %lu is the profile template\n", i);

    SetLastError(0xdeadbeef);
    Ret = SetupDiGetHwProfileListExW(List, ARRAYSIZE(List), &Required, NULL, NULL, List);
    ok(!Ret && GetLastError() == ERROR_INVALID_PARAMETER, "Reserved: ret %d error 0x%lx\n", Ret, GetLastError());

    SetLastError(0xdeadbeef);
    Ret = SetupDiGetHwProfileFriendlyNameW(0, NULL, 0, &Length);
    ok(!Ret && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "No name buffer: ret %d error 0x%lx\n", Ret, GetLastError());
    ok(Length == (DWORD)lstrlenW(Current.HWPI_szFriendlyName) + 1, "Name length %lu\n", Length);
    Ret = SetupDiGetHwProfileFriendlyNameW(0, Name, Length, NULL);
    ok(Ret && !lstrcmpW(Name, Current.HWPI_szFriendlyName), "Current name %s, error 0x%lx\n", wine_dbgstr_w(Name),
       GetLastError());
    Ret = SetupDiGetHwProfileFriendlyNameExW(Current.HWPI_ulHWProfile, Same, ARRAYSIZE(Same), NULL, NULL, NULL);
    ok(Ret && !lstrcmpW(Same, Current.HWPI_szFriendlyName), "Name by id %s, error 0x%lx\n", wine_dbgstr_w(Same),
       GetLastError());

    WideCharToMultiByte(CP_ACP, 0, Current.HWPI_szFriendlyName, -1, Expected, sizeof(Expected), NULL, NULL);
    Ret = SetupDiGetHwProfileFriendlyNameA(0, NameA, sizeof(NameA), &LengthA);
    ok(Ret && !strcmp(NameA, Expected) && LengthA == strlen(Expected) + 1, "ANSI name %s, length %lu, error 0x%lx\n",
       NameA, LengthA, GetLastError());

    SetLastError(0xdeadbeef);
    Ret = SetupDiGetHwProfileFriendlyNameW(9999, Name, ARRAYSIZE(Name), NULL);
    ok(!Ret && GetLastError() == ERROR_INVALID_HWPROFILE, "Unknown profile: ret %d error 0x%lx\n", Ret, GetLastError());
}
