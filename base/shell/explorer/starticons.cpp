/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Icons of the Start panel, loaded away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <errhandlingapi.h>
#include "starticons.h"

enum
{
    START_ICONS_MAX = 128,
    START_ICONS_PENDING = 64
};

/* A share that does not answer holds up the files on the network alone */
enum START_ICON_LANE
{
    StartLaneLocal,
    StartLaneNetwork,
    StartLaneCount
};

struct START_ICON_QUEUE
{
    LONG References;
    CRITICAL_SECTION Lock;
    HWND hwnd;
    UINT Message;
    BOOL bAbandoned;
    START_ICON_JOB *First[StartLaneCount];
    BOOL bRunning[StartLaneCount];
    START_ICON_JOB *Done;
};

struct START_ICON_THREAD
{
    START_ICON_QUEUE *pQueue;
    START_ICON_LANE Lane;
};

static VOID
StartFreeJobs(START_ICON_JOB *pJob)
{
    while (pJob)
    {
        START_ICON_JOB *pNext = pJob->Next;

        if (pJob->hIcon)
            DestroyIcon(pJob->hIcon);
        delete pJob;
        pJob = pNext;
    }
}

static VOID
StartReleaseQueue(START_ICON_QUEUE *pQueue)
{
    if (InterlockedDecrement(&pQueue->References))
        return;
    for (UINT i = 0; i < StartLaneCount; i++)
        StartFreeJobs(pQueue->First[i]);
    StartFreeJobs(pQueue->Done);
    DeleteCriticalSection(&pQueue->Lock);
    delete pQueue;
}

static VOID
StartAppendJob(START_ICON_JOB **ppList, START_ICON_JOB *pJob)
{
    while (*ppList)
        ppList = &(*ppList)->Next;
    pJob->Next = NULL;
    *ppList = pJob;
}

static VOID
StartFinishJob(START_ICON_QUEUE *pQueue, START_ICON_JOB *pJob)
{
    BOOL bNotify;

    EnterCriticalSection(&pQueue->Lock);
    bNotify = !pQueue->Done && pQueue->hwnd;
    StartAppendJob(&pQueue->Done, pJob);
    if (bNotify)
        PostMessageW(pQueue->hwnd, pQueue->Message, 0, 0);
    LeaveCriticalSection(&pQueue->Lock);
}

static BOOL StartQueueJob(START_ICON_QUEUE *pQueue, START_ICON_LANE Lane, START_ICON_JOB *pJob);

static VOID
StartLoadJob(START_ICON_QUEUE *pQueue, START_ICON_LANE Lane, START_ICON_JOB *pJob)
{
    WCHAR szSource[MAX_PATH];
    BOOL bLink = !lstrcmpiW(PathFindExtensionW(pJob->Path), L".lnk");

    if (Lane == StartLaneLocal)
    {
        if (!bLink || !StartMenu2_LinkIconFile(pJob->Path, szSource, _countof(szSource)))
            StringCchCopyW(szSource, _countof(szSource), pJob->Path);
        if (StartMenu2_IsNetworkPath(szSource))
        {
            START_ICON_JOB *pLater = new START_ICON_JOB(*pJob);

            pJob->hIcon = StartMenu2_LoadTypeIcon(szSource);
            pJob->bFinal = !pLater || !StartQueueJob(pQueue, StartLaneNetwork, pLater);
            if (pJob->bFinal)
                delete pLater;
            StartFinishJob(pQueue, pJob);
            return;
        }
    }
    pJob->hIcon = StartMenu2_LoadPathIcon(pJob->Path, pJob->Size, Lane == StartLaneLocal);
    if (!bLink)
        GetVersionInfoString(pJob->Path, L"FileDescription", pJob->Name, sizeof(pJob->Name));
    pJob->bFinal = TRUE;
    StartFinishJob(pQueue, pJob);
}

static DWORD WINAPI
StartIconThread(PVOID pParameter)
{
    START_ICON_THREAD Thread = *(START_ICON_THREAD *)pParameter;
    START_ICON_JOB *pJob;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    delete (START_ICON_THREAD *)pParameter;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, NULL);
    for (;;)
    {
        EnterCriticalSection(&Thread.pQueue->Lock);
        pJob = Thread.pQueue->bAbandoned ? NULL : Thread.pQueue->First[Thread.Lane];
        if (pJob)
            Thread.pQueue->First[Thread.Lane] = pJob->Next;
        else
            Thread.pQueue->bRunning[Thread.Lane] = FALSE;
        LeaveCriticalSection(&Thread.pQueue->Lock);
        if (!pJob)
            break;
        pJob->Next = NULL;
        StartLoadJob(Thread.pQueue, Thread.Lane, pJob);
    }
    StartReleaseQueue(Thread.pQueue);
    if (SUCCEEDED(hr))
        CoUninitialize();
    return 0;
}

/* The thread of a lane lives as long as there is something to load. The caller keeps the job on failure */
static BOOL
StartQueueJob(START_ICON_QUEUE *pQueue, START_ICON_LANE Lane, START_ICON_JOB *pJob)
{
    START_ICON_THREAD *pThread;
    HANDLE hThread;
    BOOL bQueued;

    EnterCriticalSection(&pQueue->Lock);
    bQueued = pQueue->bRunning[Lane];
    if (!bQueued)
    {
        pThread = new START_ICON_THREAD;
        if (pThread)
        {
            pThread->pQueue = pQueue;
            pThread->Lane = Lane;
            InterlockedIncrement(&pQueue->References);
            hThread = CreateThread(NULL, 0, StartIconThread, pThread, 0, NULL);
            bQueued = hThread != NULL;
            if (bQueued)
                CloseHandle(hThread);
            else
            {
                InterlockedDecrement(&pQueue->References);
                delete pThread;
            }
        }
        pQueue->bRunning[Lane] = bQueued;
    }
    if (bQueued)
        StartAppendJob(&pQueue->First[Lane], pJob);
    LeaveCriticalSection(&pQueue->Lock);
    return bQueued;
}

CStartIcons::~CStartIcons()
{
    while (m_Icons.GetCount())
        Remove(m_Icons.GetCount() - 1);
    if (!m_pQueue)
        return;
    EnterCriticalSection(&m_pQueue->Lock);
    m_pQueue->hwnd = NULL;
    m_pQueue->bAbandoned = TRUE;
    LeaveCriticalSection(&m_pQueue->Lock);
    StartReleaseQueue(m_pQueue);
}

VOID
CStartIcons::Attach(HWND hwnd, UINT Message)
{
    if (!m_pQueue)
    {
        m_pQueue = new START_ICON_QUEUE();
        if (!m_pQueue)
            return;
        m_pQueue->References = 1;
        InitializeCriticalSection(&m_pQueue->Lock);
    }
    EnterCriticalSection(&m_pQueue->Lock);
    m_pQueue->hwnd = hwnd;
    m_pQueue->Message = Message;
    LeaveCriticalSection(&m_pQueue->Lock);
}

START_ICON *
CStartIcons::Find(PCWSTR pszPath, ULONGLONG Written, INT Size)
{
    for (SIZE_T i = 0; i < m_Icons.GetCount(); i++)
    {
        if (m_Icons[i]->Written == Written && (!Size || m_Icons[i]->Size == Size) && !m_Icons[i]->Path.CompareNoCase(pszPath))
            return m_Icons[i];
    }
    return NULL;
}

VOID
CStartIcons::Remove(SIZE_T i)
{
    if (m_Icons[i]->hIcon)
        DestroyIcon(m_Icons[i]->hIcon);
    m_cPending -= m_Icons[i]->bPending;
    delete m_Icons[i];
    m_Icons[i] = m_Icons[m_Icons.GetCount() - 1];
    m_Icons.SetCount(m_Icons.GetCount() - 1);
}

BOOL
CStartIcons::Queue(START_ICON *pIcon)
{
    START_ICON_JOB *pJob = m_pQueue ? new START_ICON_JOB() : NULL;

    if (!pJob)
        return FALSE;
    pJob->Written = pIcon->Written;
    pJob->Size = pIcon->Size;
    if (FAILED(StringCchCopyW(pJob->Path, _countof(pJob->Path), pIcon->Path)) || !StartQueueJob(m_pQueue, StartLaneLocal, pJob))
    {
        delete pJob;
        return FALSE;
    }
    return TRUE;
}

HICON
CStartIcons::Get(PCWSTR pszPath, ULONGLONG Written, INT Size)
{
    START_ICON *pIcon = Find(pszPath, Written, Size);
    SIZE_T Oldest = 0;

    if (pIcon)
    {
        pIcon->Used = ++m_Clock;
        return pIcon->hIcon;
    }
    /* What is still in view asks again when one of these arrives */
    if (m_cPending >= START_ICONS_PENDING)
        return NULL;
    if (m_Icons.GetCount() >= START_ICONS_MAX)
    {
        for (SIZE_T i = 1; i < m_Icons.GetCount(); i++)
        {
            if (!m_Icons[i]->bPending && (m_Icons[Oldest]->bPending || m_Icons[i]->Used < m_Icons[Oldest]->Used))
                Oldest = i;
        }
        Remove(Oldest);
    }
    pIcon = new START_ICON();
    if (!pIcon)
        return NULL;
    pIcon->Path = pszPath;
    pIcon->Written = Written;
    pIcon->Size = Size;
    pIcon->Used = ++m_Clock;
    pIcon->bPending = Queue(pIcon);
    m_cPending += pIcon->bPending;
    m_Icons.Add(pIcon);
    return NULL;
}

PCWSTR
CStartIcons::Name(PCWSTR pszPath, ULONGLONG Written)
{
    START_ICON *pIcon = Find(pszPath, Written, 0);

    return pIcon && !pIcon->bPending ? (PCWSTR)pIcon->Name : NULL;
}

BOOL
CStartIcons::Collect()
{
    START_ICON_JOB *pJobs, *pJob;

    if (!m_pQueue)
        return FALSE;
    EnterCriticalSection(&m_pQueue->Lock);
    pJobs = m_pQueue->Done;
    m_pQueue->Done = NULL;
    LeaveCriticalSection(&m_pQueue->Lock);
    for (pJob = pJobs; pJob; pJob = pJob->Next)
    {
        START_ICON *pIcon = Find(pJob->Path, pJob->Written, pJob->Size);

        if (!pIcon)
            continue;
        if (pJob->hIcon)
        {
            if (pIcon->hIcon)
                DestroyIcon(pIcon->hIcon);
            pIcon->hIcon = pJob->hIcon;
            pJob->hIcon = NULL;
        }
        if (pJob->bFinal)
        {
            pIcon->Name = pJob->Name;
            m_cPending -= pIcon->bPending;
            pIcon->bPending = FALSE;
        }
    }
    StartFreeJobs(pJobs);
    return pJobs != NULL;
}

VOID
CStartIcons::Trim(SIZE_T cKeep)
{
    for (SIZE_T i = m_Icons.GetCount(); i-- > 0;)
    {
        SIZE_T cNewer = 0;

        for (SIZE_T j = 0; j < m_Icons.GetCount(); j++)
            cNewer += m_Icons[j]->Used > m_Icons[i]->Used;
        if (!m_Icons[i]->bPending && (!m_Icons[i]->hIcon || cNewer >= cKeep))
            Remove(i);
    }
}
