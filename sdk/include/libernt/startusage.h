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

/* Tells programs from documents by the name alone. Anything unknown is a document, which Start does not remember */
static inline BOOL
StartUsageIsProgram(PCWSTR Path)
{
    static const PCWSTR Extensions[] = { L".exe", L".com", L".bat", L".cmd", L".pif", L".scr", L".msc", L".cpl", L".appref-ms" };
    PCWSTR Extension = PathFindExtensionW(Path);
    UINT Index;

    for (Index = 0; Index < ARRAYSIZE(Extensions); Index++)
    {
        if (!lstrcmpiW(Extension, Extensions[Index]))
            return TRUE;
    }
    return FALSE;
}

/* Whether the path is a shortcut in the folders of the Start menu. They need not exist, and are not looked at */
static inline BOOL
StartUsageIsAppLink(PCWSTR Path)
{
    static const INT Folders[] = { CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS, CSIDL_STARTMENU, CSIDL_COMMON_STARTMENU };
    PCWSTR Extension = PathFindExtensionW(Path);
    WCHAR Folder[MAX_PATH];
    INT Length;
    UINT Index;

    if (lstrcmpiW(Extension, L".lnk") && lstrcmpiW(Extension, L".url"))
        return FALSE;
    for (Index = 0; Index < ARRAYSIZE(Folders); Index++)
    {
        if (FAILED(SHGetFolderPathW(NULL, Folders[Index] | CSIDL_FLAG_DONT_VERIFY, NULL, SHGFP_TYPE_CURRENT, Folder)))
            continue;
        Length = lstrlenW(Folder);
        if (Length && !StrCmpNIW(Path, Folder, Length) && Path[Length] == L'\\')
            return TRUE;
    }
    return FALSE;
}

/* Earlier versions wrote documents opened from Start among the programs. What a shortcut of the Start menu starts is not
   looked at here, Start does that itself */
static inline VOID
StartUsageForgetDocuments(VOID)
{
    WCHAR Path[1024];
    DWORD Index = 0, Length;
    HKEY Key;
    LONG Error;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, START_USAGE_LINKS_KEY, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return;
    for (;;)
    {
        Length = ARRAYSIZE(Path);
        Error = RegEnumValueW(Key, Index, Path, &Length, NULL, NULL, NULL, NULL);
        if (Error != ERROR_SUCCESS && Error != ERROR_MORE_DATA)
            break;
        if (Error == ERROR_MORE_DATA || StartUsageIsProgram(Path) || StartUsageIsAppLink(Path) ||
            RegDeleteValueW(Key, Path) != ERROR_SUCCESS)
        {
            Index++;
        }
    }
    RegCloseKey(Key);
}
