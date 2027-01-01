/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Save and restore the color preferences of programs, of the system and of DWM, each on its own
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <libernt/colorscheme.h>

typedef struct _COLOR_PREFERENCES
{
    struct
    {
        BOOL Present;
        DWORD Type, Size;
        BYTE Data[256];
    } Value[3];
} COLOR_PREFERENCES;

static const struct
{
    LPCWSTR Key, Name;
} s_ColorPreferences[3] =
{
    { REACTOS_PERSONALIZE_KEY, L"AppsUseLightTheme" },
    { REACTOS_PERSONALIZE_KEY, L"SystemUsesLightTheme" },
    { REACTOS_DWM_SETTINGS_KEY, REACTOS_DWM_COLOR_SCHEME },
};

/* When this fails, the test must not write any of the preferences */
static __inline BOOL
SaveColorPreferences(COLOR_PREFERENCES *Saved)
{
    LONG Error;
    HKEY Key;
    UINT i;

    ZeroMemory(Saved, sizeof(*Saved));
    for (i = 0; i < ARRAYSIZE(s_ColorPreferences); i++)
    {
        Error = RegOpenKeyExW(HKEY_CURRENT_USER, s_ColorPreferences[i].Key, 0, KEY_QUERY_VALUE, &Key);
        if (Error == ERROR_SUCCESS)
        {
            Saved->Value[i].Size = sizeof(Saved->Value[i].Data);
            Error = RegQueryValueExW(Key, s_ColorPreferences[i].Name, NULL, &Saved->Value[i].Type, Saved->Value[i].Data,
                                     &Saved->Value[i].Size);
            RegCloseKey(Key);
        }
        Saved->Value[i].Present = Error == ERROR_SUCCESS;
        ok(Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND, "%ls could not be saved: %ld\n",
           s_ColorPreferences[i].Name, Error);
        if (Error == ERROR_FILE_NOT_FOUND)
            ZeroMemory(&Saved->Value[i], sizeof(Saved->Value[i]));
        else if (Error != ERROR_SUCCESS)
            return FALSE;
    }
    return TRUE;
}

static __inline VOID
RestoreColorPreferences(const COLOR_PREFERENCES *Saved)
{
    LONG Error;
    HKEY Key;
    UINT i;

    for (i = 0; i < ARRAYSIZE(s_ColorPreferences); i++)
    {
        Error = RegOpenKeyExW(HKEY_CURRENT_USER, s_ColorPreferences[i].Key, 0, KEY_SET_VALUE, &Key);
        if (Error == ERROR_SUCCESS)
        {
            if (Saved->Value[i].Present)
                Error = RegSetValueExW(Key, s_ColorPreferences[i].Name, 0, Saved->Value[i].Type, Saved->Value[i].Data,
                                       Saved->Value[i].Size);
            else
                Error = RegDeleteValueW(Key, s_ColorPreferences[i].Name);
            RegCloseKey(Key);
        }
        if (Error == ERROR_FILE_NOT_FOUND && !Saved->Value[i].Present)
            Error = ERROR_SUCCESS;
        ok(Error == ERROR_SUCCESS, "%ls was not restored: %ld\n", s_ColorPreferences[i].Name, Error);
    }
    DwmSettingsNotifyThemeChange();
    DwmSettingsBroadcastColorScheme();
}
