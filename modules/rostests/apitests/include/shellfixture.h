/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Files, keys and recent links that belong to one run of a test, so that it never touches those of the user
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <shlobj.h>
#include <shobjidl.h>
#include <strsafe.h>

#define FIXTURE_TOKEN 13
#define FIXTURE_DEADLINE_MS 60000

static const WCHAR FixtureShellFolders[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";

typedef struct _FIXTURE_RECENT
{
    BYTE Data[2 * MAX_PATH * sizeof(WCHAR)];
    DWORD Size, Type;
    BOOL HadValue, Active;
} FIXTURE_RECENT;

/* Twelve random digits: a name that nobody else has */
static inline BOOL
FixtureToken(WCHAR (*Token)[FIXTURE_TOKEN])
{
    GUID Id;

    return SUCCEEDED(CoCreateGuid(&Id)) &&
           SUCCEEDED(StringCchPrintfW(*Token, FIXTURE_TOKEN, L"%08lx%04x", Id.Data1, Id.Data2));
}

/* Fails if the folder exists: the test then stops instead of using it */
static inline BOOL
FixtureFolder(PCWSTR Parent, PCWSTR Prefix, WCHAR (*Path)[MAX_PATH])
{
    WCHAR Temp[MAX_PATH], Long[MAX_PATH], Token[FIXTURE_TOKEN];

    if (!Parent)
    {
        if (!GetTempPathW(MAX_PATH, Temp) || !GetLongPathNameW(Temp, Long, MAX_PATH))
            return FALSE;
        if (lstrlenW(Long) > 3 && Long[lstrlenW(Long) - 1] == L'\\')
            Long[lstrlenW(Long) - 1] = UNICODE_NULL;
        Parent = Long;
    }
    return FixtureToken(&Token) &&
           SUCCEEDED(StringCchPrintfW(*Path, MAX_PATH, L"%s\\%s%s", Parent, Prefix, Token)) && CreateDirectoryW(*Path, NULL);
}

static inline BOOL
FixtureFile(PCWSTR Path, const void *Data, DWORD Size, DWORD Attributes)
{
    HANDLE File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_NEW, Attributes, NULL);
    DWORD Written = 0;
    BOOL Good;

    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Good = !Size || (WriteFile(File, Data, Size, &Written, NULL) && Written == Size);
    CloseHandle(File);
    return Good;
}

/* Fails if the key exists */
static inline BOOL
FixtureKey(HKEY Root, REGSAM View, PCWSTR Path, HKEY *Key)
{
    DWORD Disposition;
    HKEY New;

    if (RegCreateKeyExW(Root, Path, 0, NULL, 0, KEY_ALL_ACCESS | View, NULL, &New, &Disposition) != ERROR_SUCCESS)
        return FALSE;
    if (Disposition == REG_CREATED_NEW_KEY && Key)
    {
        *Key = New;
        return TRUE;
    }
    RegCloseKey(New);
    return Disposition == REG_CREATED_NEW_KEY;
}

/* Recent links go to this folder of the test until FixtureRecentEnd */
static inline BOOL
FixtureRecentBegin(FIXTURE_RECENT *Recent, PCWSTR Folder)
{
    WCHAR Path[MAX_PATH];
    HKEY Key;
    LONG Error;

    ZeroMemory(Recent, sizeof(*Recent));
    if (RegOpenKeyExW(HKEY_CURRENT_USER, FixtureShellFolders, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return FALSE;
    Recent->Size = sizeof(Recent->Data);
    Error = RegQueryValueExW(Key, L"Recent", NULL, &Recent->Type, Recent->Data, &Recent->Size);
    Recent->HadValue = Error == ERROR_SUCCESS;
    if (Error == ERROR_SUCCESS || Error == ERROR_FILE_NOT_FOUND)
        Recent->Active = RegSetValueExW(Key, L"Recent", 0, REG_SZ, (const BYTE *)Folder,
                                        (lstrlenW(Folder) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
    RegCloseKey(Key);
    return Recent->Active && SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_RECENT, NULL, SHGFP_TYPE_CURRENT, Path)) &&
           !lstrcmpiW(Path, Folder);
}

static inline void
FixtureRecentEnd(FIXTURE_RECENT *Recent)
{
    HKEY Key;

    if (!Recent->Active || RegOpenKeyExW(HKEY_CURRENT_USER, FixtureShellFolders, 0, KEY_SET_VALUE, &Key) != ERROR_SUCCESS)
        return;
    if (Recent->HadValue)
        RegSetValueExW(Key, L"Recent", 0, Recent->Type, Recent->Data, Recent->Size);
    else
        RegDeleteValueW(Key, L"Recent");
    RegCloseKey(Key);
    Recent->Active = FALSE;
}

static inline BOOL
FixtureLinkTarget(PCWSTR Link, WCHAR (*Target)[MAX_PATH])
{
    IShellLinkW *Shell = NULL;
    IPersistFile *File = NULL;
    HRESULT hr;

    (*Target)[0] = UNICODE_NULL;
#ifdef __cplusplus
    hr = CoCreateInstance(CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void **)&Shell);
    if (SUCCEEDED(hr))
        hr = Shell->QueryInterface(IID_IPersistFile, (void **)&File);
    if (SUCCEEDED(hr))
        hr = File->Load(Link, STGM_READ);
    if (SUCCEEDED(hr))
        hr = Shell->GetPath(*Target, MAX_PATH, NULL, SLGP_RAWPATH);
    if (File)
        File->Release();
    if (Shell)
        Shell->Release();
#else
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void **)&Shell);
    if (SUCCEEDED(hr))
        hr = Shell->lpVtbl->QueryInterface(Shell, &IID_IPersistFile, (void **)&File);
    if (SUCCEEDED(hr))
        hr = File->lpVtbl->Load(File, Link, STGM_READ);
    if (SUCCEEDED(hr))
        hr = Shell->lpVtbl->GetPath(Shell, *Target, MAX_PATH, NULL, SLGP_RAWPATH);
    if (File)
        File->lpVtbl->Release(File);
    if (Shell)
        Shell->lpVtbl->Release(Shell);
#endif
    return SUCCEEDED(hr) && (*Target)[0];
}

/* The link that a recorded file has in the folder of the test */
static inline BOOL
FixtureIsRecent(PCWSTR Recent, PCWSTR File)
{
    WCHAR Link[MAX_PATH], Target[MAX_PATH];
    PCWSTR Name = wcsrchr(File, L'\\');

    return Name && SUCCEEDED(StringCchPrintfW(Link, MAX_PATH, L"%s%s.lnk", Recent, Name)) && FixtureLinkTarget(Link, &Target) &&
           !lstrcmpiW(Target, File);
}

static inline void
FixtureForget(PCWSTR Recent, PCWSTR File)
{
    WCHAR Link[MAX_PATH];
    PCWSTR Name = wcsrchr(File, L'\\');

    if (Name && SUCCEEDED(StringCchPrintfW(Link, MAX_PATH, L"%s%s.lnk", Recent, Name)))
        DeleteFileW(Link);
}

/* Runs the message loop until Done is set or Object is signalled. FALSE: the deadline passed, the event never came. */
static inline BOOL
FixtureWait(const volatile BOOL *Done, HANDLE Object)
{
    ULONGLONG End = GetTickCount64() + FIXTURE_DEADLINE_MS;
    MSG Message;

    for (;;)
    {
        ULONGLONG Now = GetTickCount64();

        while (PeekMessageW(&Message, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&Message);
            DispatchMessageW(&Message);
        }
        if (Done && *Done)
            return TRUE;
        if (Now >= End)
            return FALSE;
        if (MsgWaitForMultipleObjectsEx(Object ? 1 : 0, &Object, (DWORD)(End - Now), QS_ALLINPUT, MWMO_INPUTAVAILABLE) ==
            WAIT_OBJECT_0 && Object)
            return TRUE;
    }
}

/* Only for a folder that FixtureFolder made */
static inline void
FixtureRemoveFolder(PCWSTR Path)
{
    WCHAR Child[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE Find;

    if (SUCCEEDED(StringCchPrintfW(Child, MAX_PATH, L"%s\\*", Path)))
    {
        Find = FindFirstFileW(Child, &Data);
        if (Find != INVALID_HANDLE_VALUE)
        {
            do
            {
                if (!lstrcmpW(Data.cFileName, L".") || !lstrcmpW(Data.cFileName, L"..") ||
                    FAILED(StringCchPrintfW(Child, MAX_PATH, L"%s\\%s", Path, Data.cFileName)))
                    continue;
                if (!(Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                {
                    SetFileAttributesW(Child, FILE_ATTRIBUTE_NORMAL);
                    DeleteFileW(Child);
                }
                else if (Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                    RemoveDirectoryW(Child);
                else
                    FixtureRemoveFolder(Child);
            } while (FindNextFileW(Find, &Data));
            FindClose(Find);
        }
    }
    RemoveDirectoryW(Path);
}
