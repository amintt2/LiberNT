/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the search bar finds, in which order, and how often it was opened
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "searchbar.h"

#define SEARCH_KEY L"Software\\LiberNT\\Search"
#define SEARCH_USE_KEY SEARCH_KEY L"\\Use"
#define RECENT_LIMIT 500
#define IDLE_ENTRIES 4

static const INT g_KindBonus[SearchKindCount] = { 8, 4, 0, 0 };

static ULONGLONG
SearchNow()
{
    ULARGE_INTEGER Now;
    FILETIME ft;

    GetSystemTimeAsFileTime(&ft);
    Now.LowPart = ft.dwLowDateTime;
    Now.HighPart = ft.dwHighDateTime;
    return Now.QuadPart;
}

static BOOL
SearchReadUse(HKEY hKey, PCWSTR pszPath, SEARCH_USE *pUse)
{
    DWORD cb = sizeof(*pUse), dwType;

    ZeroMemory(pUse, sizeof(*pUse));
    return RegQueryValueExW(hKey, pszPath, NULL, &dwType, (PBYTE)pUse, &cb) == ERROR_SUCCESS && dwType == REG_BINARY &&
           cb == sizeof(*pUse);
}

static int __cdecl
SearchCompare(const void *a, const void *b)
{
    const SEARCH_ENTRY *First = *(const SEARCH_ENTRY *const *)a, *Second = *(const SEARCH_ENTRY *const *)b;

    if (First->Score != Second->Score)
        return First->Score > Second->Score ? -1 : 1;
    if (First->Written != Second->Written && First->Kind == SearchKindFile && Second->Kind == SearchKindFile)
        return First->Written > Second->Written ? -1 : 1;
    if (First->Name.GetLength() != Second->Name.GetLength())
        return First->Name.GetLength() < Second->Name.GetLength() ? -1 : 1;
    return lstrcmpiW(First->Name, Second->Name);
}

VOID
CSearchData::Clear()
{
    m_Entries.SetCount(0);
}

static CStringW
SearchSettingsText(HMODULE hSettings, UINT uId)
{
    static const WORD English = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
    WCHAR szText[1024];
    HRSRC hResource;
    const WCHAR *pBlock;

    if (!uId)
        return CStringW();
    if (LoadStringW(hSettings, uId, szText, _countof(szText)))
        return szText;
    hResource = FindResourceExW(hSettings, RT_STRING, MAKEINTRESOURCEW(uId / 16 + 1), English);
    pBlock = hResource ? (const WCHAR *)LockResource(LoadResource(hSettings, hResource)) : NULL;
    if (!pBlock)
        return CStringW();
    for (UINT i = uId % 16; i; i--)
        pBlock += *pBlock + 1;
    return CStringW(pBlock + 1, *pBlock);
}

/* Settings lists its pages for the search itself, in searchlist.rc */
VOID
CSearchData::LoadSettings()
{
    WCHAR szFile[MAX_PATH];
    HMODULE hSettings;
    HRSRC hList;
    const WCHAR *pNext, *pEnd;

    if (m_Settings.GetCount() || !GetWindowsDirectoryW(szFile, _countof(szFile)) ||
        !PathAppendW(szFile, L"ImmersiveControlPanel\\SystemSettings.exe"))
    {
        return;
    }
    hSettings = LoadLibraryExW(szFile, NULL, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!hSettings)
        return;
    hList = FindResourceW(hSettings, L"SEARCHLIST", RT_RCDATA);
    pNext = hList ? (const WCHAR *)LockResource(LoadResource(hSettings, hList)) : NULL;
    pEnd = pNext ? pNext + SizeofResource(hSettings, hList) / sizeof(WCHAR) : NULL;
    while (pEnd - pNext > 3 && *pNext)
    {
        SIZE_T cchAddress = wcsnlen(pNext + 3, pEnd - pNext - 3), cchGlyph;
        const WCHAR *pGlyph = pNext + 3 + cchAddress + 1;
        SEARCH_ENTRY Entry;

        if (pGlyph >= pEnd)
            break;
        cchGlyph = wcsnlen(pGlyph, pEnd - pGlyph);
        Entry.Kind = SearchKindSetting;
        Entry.Name = SearchSettingsText(hSettings, pNext[0]);
        Entry.Detail = SearchSettingsText(hSettings, pNext[1]);
        Entry.Keywords = SearchSettingsText(hSettings, pNext[2]);
        Entry.Path = CStringW(L"ms-settings:") + CStringW(pNext + 3, (INT)cchAddress);
        Entry.Glyph = CStringW(pGlyph, (INT)cchGlyph);
        if (!Entry.Name.IsEmpty())
            m_Settings.Add(Entry);
        pNext = pGlyph + cchGlyph + 1;
    }
    FreeLibrary(hSettings);
}

VOID
CSearchData::AddApps(const SM2_DATA &Data)
{
    for (SIZE_T i = 0; i <= Data.Apps->GetCount(); i++)
    {
        const SM2ITEM *pItem = i < Data.Apps->GetCount() ? (*Data.Apps)[i] : Data.Settings;
        SEARCH_ENTRY Entry;

        if (!pItem || pItem->bFolder || (pItem == Data.Settings && i < Data.Apps->GetCount()))
            continue;
        Entry.Kind = SearchKindApp;
        Entry.Name = pItem->szName;
        Entry.Path = pItem->szPath;
        Entry.Written = pItem->Written;
        m_Entries.Add(Entry);
    }
}

VOID
CSearchData::AddRecentFiles()
{
    WCHAR szFolder[MAX_PATH], szFind[MAX_PATH], szPath[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE hFind;

    /* TODO: read a Recent folder on the network away from the thread of the taskbar, as the Start menu does */
    if (!StartMenu2_Tracks(TRUE) ||
        FAILED(SHGetFolderPathW(NULL, CSIDL_RECENT | CSIDL_FLAG_DONT_VERIFY, NULL, SHGFP_TYPE_CURRENT, szFolder)) ||
        StartMenu2_IsNetworkPath(szFolder) || !PathCombineW(szFind, szFolder, L"*.lnk"))
    {
        return;
    }
    hFind = FindFirstFileExW(szFind, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, 0);
    if (hFind == INVALID_HANDLE_VALUE)
        return;
    for (UINT i = 0; i < RECENT_LIMIT; i++)
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && PathCombineW(szPath, szFolder, fd.cFileName))
        {
            SEARCH_ENTRY Entry;

            PathRemoveExtensionW(fd.cFileName);
            Entry.Kind = SearchKindFile;
            Entry.Name = fd.cFileName;
            Entry.Path = szPath;
            Entry.Written = ((ULONGLONG)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
            m_Entries.Add(Entry);
        }
        if (!FindNextFileW(hFind, &fd))
            break;
    }
    FindClose(hFind);
}

VOID
CSearchData::ReadUse()
{
    BOOL bTracked[] = { StartMenu2_Tracks(FALSE), StartMenu2_Tracks(TRUE) };
    ULONGLONG Now = SearchNow();
    SEARCH_USE Use;
    HKEY hKey;

    if (RegOpenKeyExW(HKEY_CURRENT_USER, SEARCH_USE_KEY, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
        return;
    for (SIZE_T i = 0; i < m_Entries.GetCount(); i++)
    {
        if (bTracked[m_Entries[i].Kind == SearchKindFile] && SearchReadUse(hKey, m_Entries[i].Path, &Use))
            m_Entries[i].Use = SearchUseBonus(&Use, Now);
    }
    RegCloseKey(hKey);
}

VOID
CSearchData::Refresh()
{
    SM2_DATA Data;

    Clear();
    if (StartMenu2_RefreshItems(&Data))
        AddApps(Data);
    LoadSettings();
    for (SIZE_T i = 0; i < m_Settings.GetCount(); i++)
        m_Entries.Add(m_Settings[i]);
    AddRecentFiles();
    ReadUse();
}

VOID
CSearchData::Find(PCWSTR pszText, CAtlArray<SEARCH_ENTRY> &Found)
{
    static const SIZE_T Limits[SearchKindCount] = { 5, 5, 6, 1 };
    CAtlArray<SEARCH_ENTRY *> Order;
    SIZE_T Counts[SearchKindCount] = {};
    WCHAR szDecimal[4] = L".", szSum[96];
    SEARCH_QUERY Query;

    Found.SetCount(0);
    SearchParse(pszText, &Query);
    GetLocaleInfoW(LOCALE_USER_DEFAULT, LOCALE_SDECIMAL, szDecimal, _countof(szDecimal));
    if (Query.Count && SearchEvaluate(pszText, szDecimal[0], szSum, _countof(szSum)))
    {
        SEARCH_ENTRY Entry;

        Entry.Kind = SearchKindSum;
        Entry.Name = szSum;
        Entry.Detail = pszText;
        Entry.Score = SEARCH_EXACT * 2;
        Found.Add(Entry);
    }
    for (SIZE_T i = 0; i < m_Entries.GetCount(); i++)
    {
        SEARCH_ENTRY &Entry = m_Entries[i];

        if (!Query.Count)
        {
            Entry.Score = Entry.Kind == SearchKindFile ? 1 : Entry.Use;
        }
        else if (Entry.Kind == SearchKindFile)
        {
            CHAR Folded[MAX_PATH * 3];

            Entry.Score = SearchScoreFolded(&Query, Folded, SearchFold(Entry.Name, Entry.Name.GetLength(), Folded, sizeof(Folded)));
        }
        else
        {
            Entry.Score = SearchScore(&Query, Entry.Name, Entry.Keywords.IsEmpty() ? NULL : (PCWSTR)Entry.Keywords);
        }
        if (!Entry.Score)
            continue;
        if (Query.Count)
            Entry.Score += Entry.Use + g_KindBonus[Entry.Kind];
        Order.Add(&Entry);
    }
    qsort(Order.GetData(), Order.GetCount(), sizeof(SEARCH_ENTRY *), SearchCompare);
    for (SIZE_T i = 0; i < Order.GetCount(); i++)
    {
        SEARCH_KIND Kind = Order[i]->Kind;

        if (Counts[Kind]++ < (Query.Count ? Limits[Kind] : IDLE_ENTRIES))
            Found.Add(*Order[i]);
    }
}

VOID
CSearchData::Record(const SEARCH_ENTRY &Entry)
{
    ULONGLONG Now = SearchNow();
    SEARCH_USE Use;
    HKEY hKey;

    /* Files of the index come without a use, and the shell notes them as recent */
    if (Entry.Kind == SearchKindFile && lstrcmpiW(PathFindExtensionW(Entry.Path), L".lnk"))
        return;
    if (Entry.Kind == SearchKindSum || !StartMenu2_Tracks(Entry.Kind == SearchKindFile) ||
        RegCreateKeyExW(HKEY_CURRENT_USER, SEARCH_USE_KEY, 0, NULL, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &hKey, NULL) != ERROR_SUCCESS)
    {
        return;
    }
    SearchReadUse(hKey, Entry.Path, &Use);
    SearchAddUse(&Use, Now);
    RegSetValueExW(hKey, Entry.Path, 0, REG_BINARY, (const BYTE *)&Use, sizeof(Use));

    /* What was not opened for months counts for nothing and is forgotten */
    for (DWORD i = 0;;)
    {
        WCHAR szName[1024];
        DWORD cchName = _countof(szName), cbUse = sizeof(Use), dwType;
        LONG Error = RegEnumValueW(hKey, i, szName, &cchName, NULL, &dwType, (PBYTE)&Use, &cbUse);

        if (Error != ERROR_SUCCESS && Error != ERROR_MORE_DATA)
            break;
        if (Error != ERROR_SUCCESS || (dwType == REG_BINARY && cbUse == sizeof(Use) && SearchUseBonus(&Use, Now)) ||
            RegDeleteValueW(hKey, szName) != ERROR_SUCCESS)
        {
            i++;
        }
    }
    RegCloseKey(hKey);
}

VOID
SearchBar_ClearHistory(VOID)
{
    SHDeleteKeyW(HKEY_CURRENT_USER, SEARCH_USE_KEY);
}
