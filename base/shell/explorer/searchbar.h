/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The search bar that Win+S opens over any window
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <libernt/search.h>
#include "startpanel.h"

#define SEARCH_BAR_CLASS L"LiberNTSearchBar"

enum SEARCH_KIND
{
    SearchKindApp,
    SearchKindSetting,
    SearchKindFile,
    SearchKindSum,
    SearchKindCount
};

struct SEARCH_ENTRY
{
    SEARCH_KIND Kind;
    CStringW Name;
    CStringW Detail;
    CStringW Keywords;
    /* What opens the entry: a file, a link to it or an address */
    CStringW Path;
    CStringW Glyph;
    ULONGLONG Written;
    INT Use;
    INT Score;

    SEARCH_ENTRY() : Kind(SearchKindApp), Written(0), Use(0), Score(0) {}
};

/* What can be found without the index of file names, copied so that it outlives the lists of the Start menu */
class CSearchData
{
public:
    VOID Refresh();
    VOID Clear();
    /* The entries that answer the text, the best first in every kind. An empty text gives what was used last */
    VOID Find(PCWSTR pszText, CAtlArray<SEARCH_ENTRY> &Found);
    /* An entry was opened from the search bar */
    VOID Record(const SEARCH_ENTRY &Entry);

private:
    VOID LoadSettings();
    VOID AddApps(const SM2_DATA &Data);
    VOID AddRecentFiles();
    VOID ReadUse();

    CAtlArray<SEARCH_ENTRY> m_Entries;
    CAtlArray<SEARCH_ENTRY> m_Settings;
};

/* All other files. A thread asks for them, and only the answer to the last question counts */
class CSearchFiles
{
public:
    CSearchFiles();
    ~CSearchFiles();
    /* The message says that Take has an answer */
    VOID Attach(HWND hWnd, UINT uMsg);
    VOID Ask(PCWSTR pszText);
    BOOL Take(CAtlArray<SEARCH_ENTRY> &Found, BOOL *pbMore);
    VOID Stop();

private:
    static DWORD WINAPI ThreadProc(PVOID pParameter);
    VOID Run();

    CRITICAL_SECTION m_Lock;
    HWND m_hWnd;
    UINT m_uMsg;
    HANDLE m_hEvent;
    HANDLE m_hThread;
    CStringW m_Text;
    ULONG m_Asked;
    ULONG m_Answered;
    BOOL m_bMore;
    BOOL m_bStop;
    CAtlArray<SEARCH_ENTRY> m_Found;
};

VOID SearchBar_Toggle(HWND hwndTray);
VOID SearchBar_Hide(VOID);
VOID SearchBar_ClearHistory(VOID);
VOID SearchBar_Destroy(VOID);
CStartPanelView *SearchBar_View(HWND hwnd);
