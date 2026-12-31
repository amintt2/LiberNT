/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Asks the service that knows all file names, away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <libernt/searchfiles.h>
#include "searchbar.h"

#define ANSWER_TIMEOUT 2000

CSearchFiles::CSearchFiles() : m_hWnd(NULL), m_uMsg(0), m_hEvent(NULL), m_hThread(NULL), m_Asked(0), m_Answered(0), m_bStop(FALSE)
{
    InitializeCriticalSection(&m_Lock);
}

CSearchFiles::~CSearchFiles()
{
    Stop();
    DeleteCriticalSection(&m_Lock);
}

VOID
CSearchFiles::Attach(HWND hWnd, UINT uMsg)
{
    m_hWnd = hWnd;
    m_uMsg = uMsg;
}

VOID
CSearchFiles::Stop()
{
    if (m_hThread)
    {
        EnterCriticalSection(&m_Lock);
        m_bStop = TRUE;
        LeaveCriticalSection(&m_Lock);
        SetEvent(m_hEvent);
        WaitForSingleObject(m_hThread, INFINITE);
        CloseHandle(m_hThread);
    }
    if (m_hEvent)
        CloseHandle(m_hEvent);
    m_hThread = m_hEvent = NULL;
    m_bStop = FALSE;
}

VOID
CSearchFiles::Ask(PCWSTR pszText)
{
    if (!m_hEvent)
        m_hEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (m_hEvent && !m_hThread)
        m_hThread = CreateThread(NULL, 0, ThreadProc, this, 0, NULL);
    if (!m_hThread)
        return;
    EnterCriticalSection(&m_Lock);
    m_Text = pszText;
    m_Asked++;
    m_Found.SetCount(0);
    LeaveCriticalSection(&m_Lock);
    SetEvent(m_hEvent);
}

BOOL
CSearchFiles::Take(CAtlArray<SEARCH_ENTRY> &Found)
{
    BOOL bCurrent;

    EnterCriticalSection(&m_Lock);
    bCurrent = m_Answered == m_Asked;
    if (bCurrent)
    {
        Found.SetCount(0);
        for (SIZE_T i = 0; i < m_Found.GetCount(); i++)
            Found.Add(m_Found[i]);
    }
    LeaveCriticalSection(&m_Lock);
    return bCurrent;
}

DWORD WINAPI
CSearchFiles::ThreadProc(PVOID pParameter)
{
    ((CSearchFiles *)pParameter)->Run();
    return 0;
}

VOID
CSearchFiles::Run()
{
    CHeapPtr<BYTE> Buffer;
    SEARCH_FILES_REPLY *pReply;

    if (!Buffer.Allocate(SEARCH_FILES_REPLY_BYTES))
        return;
    pReply = (SEARCH_FILES_REPLY *)(BYTE *)Buffer;
    while (WaitForSingleObject(m_hEvent, INFINITE) == WAIT_OBJECT_0)
    {
        const SEARCH_FILES_ENTRY *pEntry = NULL;
        SEARCH_FILES_REQUEST Request = { SEARCH_FILES_VERSION, 0, SEARCH_FILES_MAX };
        CAtlArray<SEARCH_ENTRY> Found;
        DWORD Error;
        HANDLE hPipe;
        BOOL bStop;

        EnterCriticalSection(&m_Lock);
        bStop = m_bStop;
        Request.Id = m_Asked;
        StringCchCopyW(Request.Text, _countof(Request.Text), m_Text);
        LeaveCriticalSection(&m_Lock);
        if (bStop)
            break;

        /* Without the service the bar finds recent files only */
        Error = SearchFilesConnect(&hPipe);
        if (Error == ERROR_SUCCESS)
        {
            Error = SearchFilesAsk(hPipe, &Request, pReply, SEARCH_FILES_REPLY_BYTES, ANSWER_TIMEOUT);
            CloseHandle(hPipe);
        }
        for (ULONG i = 0; Error == ERROR_SUCCESS && i < pReply->Count; i++)
        {
            SEARCH_ENTRY Entry;
            PCWSTR pszName;

            pEntry = SearchFilesEntry(pReply, pEntry);
            pszName = wcsrchr(pEntry->Path, L'\\');
            /* What a link leads to is found itself. The shell opens no longer paths than these */
            if (!pszName || wcslen(pEntry->Path) >= MAX_PATH ||
                (!(pEntry->Flags & SEARCH_NAME_FOLDER) && !lstrcmpiW(PathFindExtensionW(pszName), L".lnk")))
            {
                continue;
            }
            Entry.Kind = SearchKindFile;
            Entry.Name = pszName + 1;
            Entry.Path = pEntry->Path;
            Entry.Detail = CStringW(pEntry->Path, (INT)(pszName - pEntry->Path));
            if (Entry.Detail.GetLength() == 2)
                Entry.Detail += L'\\';
            Entry.Score = pEntry->Score;
            Found.Add(Entry);
        }

        EnterCriticalSection(&m_Lock);
        if (Request.Id == m_Asked)
        {
            m_Answered = Request.Id;
            m_Found.SetCount(0);
            for (SIZE_T i = 0; i < Found.GetCount(); i++)
                m_Found.Add(Found[i]);
            PostMessageW(m_hWnd, m_uMsg, 0, 0);
        }
        LeaveCriticalSection(&m_Lock);
    }
}
