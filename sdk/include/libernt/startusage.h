/*
 * PROJECT:     LiberNT Shell
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What Start remembers about the programs that were used
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <shlobj.h>
#include <shlwapi.h>

#define START_USAGE_KEY L"Software\\ReactOS\\StartMenu2\\RecentApps"
#define START_USAGE_LINKS_KEY START_USAGE_KEY L"\\Links"
#define START_USAGE_PROGRAMS_KEY START_USAGE_KEY L"\\Executables"

/* Recent holds the path of the folder of recent documents, or nothing */
static inline BOOL
StartUsageIsDocument(PCWSTR Path, PCWSTR Recent)
{
    PCWSTR Extension = PathFindExtensionW(Path);
    INT Length = lstrlenW(Recent);

    if (Length && !StrCmpNIW(Path, Recent, Length) && Path[Length] == L'\\')
        return TRUE;
    return lstrcmpiW(Extension, L".lnk") && lstrcmpiW(Extension, L".url") && lstrcmpiW(Extension, L".exe");
}

/* Earlier versions wrote documents opened from Start among the programs */
static inline VOID
StartUsageForgetDocuments(VOID)
{
    WCHAR Path[1024], Recent[MAX_PATH];
    DWORD Index = 0, Length;
    HKEY Key;
    LONG Error;

    if (FAILED(SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, SHGFP_TYPE_CURRENT, Recent)))
        Recent[0] = UNICODE_NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return;
    for (;;)
    {
        Length = ARRAYSIZE(Path);
        Error = RegEnumValueW(Key, Index, Path, &Length, NULL, NULL, NULL, NULL);
        if (Error != ERROR_SUCCESS && Error != ERROR_MORE_DATA)
            break;
        if (Error == ERROR_MORE_DATA || !StartUsageIsDocument(Path, Recent) || RegDeleteValueW(Key, Path) != ERROR_SUCCESS)
            Index++;
    }
    RegCloseKey(Key);
}
