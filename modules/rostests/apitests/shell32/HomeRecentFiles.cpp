/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the recent files of Home
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "shelltest.h"
#include <knownfolders.h>
#include <shellutils.h>
#include <strsafe.h>
#include "../include/shellfixture.h"

static const WCHAR g_Home[] = L"shell:::{679F85CB-0220-4080-B29B-5540CC05AAB6}";
static const WCHAR g_Advanced[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
static WCHAR g_Dir[MAX_PATH], g_Recent[MAX_PATH], g_Token[FIXTURE_TOKEN];

static void
SetTrack(DWORD Track)
{
    SHSetValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs", REG_DWORD, &Track, sizeof(Track));
}

static BOOL
MakeFile(PCWSTR Dir, PCWSTR Prefix, DWORD Attributes, WCHAR (*Path)[MAX_PATH])
{
    BOOL Good = SUCCEEDED(StringCchPrintfW(*Path, MAX_PATH, L"%s\\%s%s.txt", Dir, Prefix, g_Token)) &&
                FixtureFile(*Path, NULL, 0, Attributes);

    ok(Good, "Cannot create %ls: %lu\n", *Path, GetLastError());
    return Good;
}

static void
LinkPath(PCWSTR Path, WCHAR (*Link)[MAX_PATH])
{
    StringCchPrintfW(*Link, MAX_PATH, L"%s\\%s.lnk", g_Recent, PathFindFileNameW(Path));
}

static void
SetLinkTime(PCWSTR Path, LONGLONG Seconds)
{
    WIN32_FILE_ATTRIBUTE_DATA Data;
    ULARGE_INTEGER Time;
    WCHAR Link[MAX_PATH];
    HANDLE File;

    LinkPath(Path, &Link);
    if (!GetFileAttributesExW(Path, GetFileExInfoStandard, &Data))
        return;
    Time.LowPart = Data.ftLastWriteTime.dwLowDateTime;
    Time.HighPart = Data.ftLastWriteTime.dwHighDateTime;
    Time.QuadPart += Seconds * 10000000;
    Data.ftLastWriteTime.dwLowDateTime = Time.LowPart;
    Data.ftLastWriteTime.dwHighDateTime = Time.HighPart;
    File = CreateFileW(Link, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "No recent link %ls\n", Link);
    if (File == INVALID_HANDLE_VALUE)
        return;
    ok(SetFileTime(File, NULL, NULL, &Data.ftLastWriteTime), "SetFileTime failed: %lu\n", GetLastError());
    CloseHandle(File);
}

static int
FindInHome(IShellFolder *Home, SHCONTF Flags, PCWSTR Path, PITEMID_CHILD *Found, BOOL *FolderAfterFile)
{
    CComPtr<IEnumIDList> Items;
    PITEMID_CHILD Item;
    BOOL SeenFile = FALSE;
    int Index = 0, Position = -1;

    if (Found)
        *Found = NULL;
    if (FolderAfterFile)
        *FolderAfterFile = FALSE;
    if (Home->EnumObjects(NULL, Flags, &Items) != S_OK)
        return -1;
    for (; Items->Next(1, &Item, NULL) == S_OK; Index++)
    {
        PCUITEMID_CHILD Child = Item;
        SFGAOF Attributes = SFGAO_FOLDER;
        STRRET Name;
        WCHAR Text[MAX_PATH];

        if (SUCCEEDED(Home->GetAttributesOf(1, &Child, &Attributes)))
        {
            if (!(Attributes & SFGAO_FOLDER))
                SeenFile = TRUE;
            else if (SeenFile && FolderAfterFile)
                *FolderAfterFile = TRUE;
        }
        if (Position < 0 && SUCCEEDED(Home->GetDisplayNameOf(Item, SHGDN_FORPARSING, &Name)) &&
            SUCCEEDED(StrRetToBufW(&Name, Item, Text, _countof(Text))) && !lstrcmpiW(Text, Path))
        {
            Position = Index;
            if (Found)
            {
                *Found = Item;
                continue;
            }
        }
        ILFree(Item);
    }
    return Position;
}

static BOOL
ColumnText(IShellFolder2 *Home, PCUITEMID_CHILD Item, UINT Column, PWSTR Text)
{
    SHELLDETAILS Details = {};

    Text[0] = UNICODE_NULL;
    return SUCCEEDED(Home->GetDetailsOf(Item, Column, &Details)) &&
           SUCCEEDED(StrRetToBufW(&Details.str, Item, Text, MAX_PATH));
}

static HRESULT
InvokeVerb(IShellFolder *Home, UINT Count, PCUITEMID_CHILD *Items, PCSTR Verb)
{
    CComPtr<IContextMenu> Menu;
    CMINVOKECOMMANDINFO Info = { sizeof(Info) };
    HMENU Popup;
    HRESULT hr = Home->GetUIObjectOf(NULL, Count, Items, IID_IContextMenu, NULL, (void **)&Menu);

    if (FAILED(hr))
        return hr;
    Popup = CreatePopupMenu();
    hr = Menu->QueryContextMenu(Popup, 0, 1, 0x7FFF, CMF_NORMAL);
    if (SUCCEEDED(hr))
    {
        Info.fMask = CMIC_MASK_FLAG_NO_UI;
        Info.lpVerb = Verb;
        Info.nShow = SW_SHOWNORMAL;
        hr = Menu->InvokeCommand(&Info);
    }
    DestroyMenu(Popup);
    return hr;
}

static void
TestShown(IShellFolder2 *Home)
{
    static const PCWSTR Prefixes[] = { L"old", L"new" };
    WCHAR Path[2][MAX_PATH], Text[MAX_PATH], Other[MAX_PATH];
    PITEMID_CHILD Item[2] = {};
    BOOL Mixed;
    int Position[2];

    for (UINT i = 0; i < 2; i++)
    {
        if (!MakeFile(g_Dir, Prefixes[i], FILE_ATTRIBUTE_NORMAL, &Path[i]))
            return;
        SHAddToRecentDocs(SHARD_PATHW, Path[i]);
        ok(FixtureIsRecent(g_Recent, Path[i]), "%ls was not recorded\n", Path[i]);
    }
    SetLinkTime(Path[0], -3600);
    SetLinkTime(Path[1], 3600);

    ok(FindInHome(Home, SHCONTF_FOLDERS, Path[1], NULL, NULL) < 0, "A list of folders holds a recent file\n");
    for (UINT i = 0; i < 2; i++)
        Position[i] = FindInHome(Home, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, Path[i], &Item[i], &Mixed);
    ok(Position[0] >= 0 && Position[1] >= 0, "Positions %d and %d\n", Position[0], Position[1]);
    ok(Position[1] < Position[0], "The newer file is at %d, the older at %d\n", Position[1], Position[0]);
    ok(!Mixed, "A pinned folder follows a recent file\n");
    if (Item[0] && Item[1])
    {
        SFGAOF Attributes = SFGAO_CANDELETE | SFGAO_CANMOVE | SFGAO_CANRENAME | SFGAO_FILESYSTEM;
        PCUITEMID_CHILD Child = Item[1];

        ok(HRESULT_CODE(Home->CompareIDs(0, Item[1], Item[0])) != 0, "Two files compare equal\n");
        ok((short)HRESULT_CODE(Home->CompareIDs(0, Item[1], Item[0])) < 0, "The view sorts the older file first\n");
        ok_hex(Home->GetAttributesOf(1, &Child, &Attributes), S_OK);
        ok_hex(Attributes, SFGAO_FILESYSTEM);

        ok(ColumnText(Home, Item[0], 1, Other) && Other[0], "No activity for the older file\n");
        ok(ColumnText(Home, Item[1], 1, Text) && Text[0], "No activity for the newer file\n");
        if (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_ENGLISH)
        {
            ok(!wcsncmp(Other, L"Modified ", 9), "A file written after it was opened says '%ls'\n", Other);
            ok(!wcsncmp(Text, L"Opened ", 7), "A file not written since says '%ls'\n", Text);
        }
        ok(ColumnText(Home, Item[1], 2, Text) && !lstrcmpiW(Text, g_Dir), "Location '%ls'\n", Text);

        ok(FAILED(InvokeVerb(Home, 1, &Child, "delete")), "Home deletes a recent file\n");
        ok(GetFileAttributesW(Path[1]) != INVALID_FILE_ATTRIBUTES, "The delete command of Home removed the file\n");

        ok_hex(InvokeVerb(Home, 1, &Child, "removefromrecent"), S_OK);
        ok(GetFileAttributesW(Path[1]) != INVALID_FILE_ATTRIBUTES, "Removing from the list deleted the file\n");
        ok(!FixtureIsRecent(g_Recent, Path[1]), "The record is still there\n");
        ok(FixtureIsRecent(g_Recent, Path[0]), "The other record is gone\n");
        ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path[1], NULL, NULL) < 0, "The removed file is still in Home\n");
        ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path[0], NULL, NULL) >= 0, "The other file left Home\n");
    }

    SetTrack(0);
    ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path[0], NULL, NULL) < 0, "Home shows recent files although they are off\n");
    SetTrack(1);
    DeleteFileW(Path[0]);
    ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path[0], NULL, NULL) < 0, "Home shows a file that is gone\n");
    DeleteFileW(Path[1]);
    for (UINT i = 0; i < 2; i++)
    {
        ILFree(Item[i]);
        FixtureForget(g_Recent, Path[i]);
    }
}

/* One record cannot be removed, the other one still is, and the failure is reported */
static void
TestLocked(IShellFolder2 *Home)
{
    static const PCWSTR Prefixes[] = { L"locked", L"free" };
    WCHAR Path[2][MAX_PATH], Link[2][MAX_PATH];
    PITEMID_CHILD Item[2] = {};
    HANDLE Lock;

    for (UINT i = 0; i < 2; i++)
    {
        if (!MakeFile(g_Dir, Prefixes[i], FILE_ATTRIBUTE_NORMAL, &Path[i]))
            return;
        SHAddToRecentDocs(SHARD_PATHW, Path[i]);
        LinkPath(Path[i], &Link[i]);
        ok(FixtureIsRecent(g_Recent, Path[i]), "%ls was not recorded\n", Path[i]);
        FindInHome(Home, SHCONTF_NONFOLDERS, Path[i], &Item[i], NULL);
    }
    ok(Item[0] && Item[1], "The two files are not in Home\n");
    Lock = CreateFileW(Link[0], GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    ok(Lock != INVALID_HANDLE_VALUE, "Cannot lock %ls: %lu\n", Link[0], GetLastError());
    if (Item[0] && Item[1] && Lock != INVALID_HANDLE_VALUE)
    {
        PCUITEMID_CHILD Both[2] = { Item[0], Item[1] };

        ok_hex(InvokeVerb(Home, 2, Both, "removefromrecent"), HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION));
        ok(GetFileAttributesW(Link[0]) != INVALID_FILE_ATTRIBUTES, "The locked record is gone\n");
        ok(GetFileAttributesW(Link[1]) == INVALID_FILE_ATTRIBUTES, "The other record is still there\n");
        CloseHandle(Lock);
        Lock = INVALID_HANDLE_VALUE;
        ok_hex(InvokeVerb(Home, 1, Both, "removefromrecent"), S_OK);
        ok(GetFileAttributesW(Link[0]) == INVALID_FILE_ATTRIBUTES, "The unlocked record is still there\n");
    }
    if (Lock != INVALID_HANDLE_VALUE)
        CloseHandle(Lock);
    for (UINT i = 0; i < 2; i++)
    {
        ILFree(Item[i]);
        FixtureForget(g_Recent, Path[i]);
    }
}

static void
TestHidden(IShellFolder2 *Home)
{
    WCHAR Path[MAX_PATH], Temp[MAX_PATH], Long[MAX_PATH];

    if (MakeFile(g_Dir, L"hidden", FILE_ATTRIBUTE_HIDDEN, &Path))
    {
        SHAddToRecentDocs(SHARD_PATHW, Path);
        ok(FixtureIsRecent(g_Recent, Path), "No record of the hidden file\n");
        ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path, NULL, NULL) < 0, "Home shows a hidden file\n");
        FixtureForget(g_Recent, Path);
    }
    GetTempPathW(_countof(Temp), Temp);
    GetLongPathNameW(Temp, Long, _countof(Long));
    PathRemoveBackslashW(Long);
    if (MakeFile(Long, L"temporary", FILE_ATTRIBUTE_NORMAL, &Path))
    {
        SHAddToRecentDocs(SHARD_PATHW, Path);
        ok(FixtureIsRecent(g_Recent, Path), "No record of the temporary file\n");
        ok(FindInHome(Home, SHCONTF_NONFOLDERS, Path, NULL, NULL) < 0, "Home shows a temporary file\n");
        FixtureForget(g_Recent, Path);
        DeleteFileW(Path);
    }
}

START_TEST(HomeRecentFiles)
{
    CComHeapPtr<ITEMIDLIST> Pidl;
    CComPtr<IShellFolder2> Home;
    FIXTURE_RECENT Recent = {};
    PWSTR Documents = NULL;
    DWORD Track = 0, Size = sizeof(Track);
    BOOL HadTrack;
    HRESULT hr;

    ok_hex(OleInitialize(NULL), S_OK);
    hr = SHParseDisplayName(g_Home, NULL, &Pidl, 0, NULL);
    if (SUCCEEDED(hr))
        hr = SHBindToObject(NULL, Pidl, NULL, IID_PPV_ARG(IShellFolder2, &Home));
    if (SUCCEEDED(hr))
        hr = SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_CREATE, NULL, &Documents);
    ok_hex(hr, S_OK);
    if (FAILED(hr) || SHRestricted(REST_NORECENTDOCSHISTORY))
        skip("Home or the recent documents are not available\n");
    else if (!FixtureToken(&g_Token) || !FixtureFolder(Documents, L"HomeRecentFiles", &g_Dir))
        ok(FALSE, "No folder for the test: %lu\n", GetLastError());
    else
    {
        HadTrack = SHGetValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs", NULL, &Track, &Size) == ERROR_SUCCESS;
        if (FixtureFolder(g_Dir, L"recent", &g_Recent) && FixtureRecentBegin(&Recent, g_Recent))
        {
            SetTrack(1);
            TestShown(Home);
            TestLocked(Home);
            TestHidden(Home);
            if (HadTrack)
                SetTrack(Track);
            else
                SHDeleteValueW(HKEY_CURRENT_USER, g_Advanced, L"Start_TrackDocs");
        }
        else
            ok(FALSE, "The recent links have no folder of their own: %lu\n", GetLastError());
        FixtureRecentEnd(&Recent);
        FixtureRemoveFolder(g_Dir);
    }
    CoTaskMemFree(Documents);
    Home.Release();
    OleUninitialize();
}
