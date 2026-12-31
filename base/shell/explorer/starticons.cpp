/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Icons of the Start panel, loaded away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include "starticons.h"

enum
{
    START_ICONS_MAX = 128,
    START_ICONS_PENDING = 64
};

struct START_ICON_JOB : START_JOB
{
    WCHAR Path[MAX_PATH];
    ULONGLONG Written;
    INT Size;
    HICON hIcon;
    /* The description of a program, empty for other files */
    WCHAR Name[128];
    /* FALSE for a stand-in that the network lane replaces */
    BOOL bFinal;
    BOOL bStandIn;

    ~START_ICON_JOB() override
    {
        if (hIcon)
            DestroyIcon(hIcon);
    }

    VOID Load(START_QUEUE *pQueue, START_LANE Lane) override;

private:
    VOID LoadStandIn(START_QUEUE *pQueue, PCWSTR pszSource);
};

/* The stand-in is finished before the network lane gets the file, so it cannot come after the icon */
VOID
START_ICON_JOB::LoadStandIn(START_QUEUE *pQueue, PCWSTR pszSource)
{
    START_ICON_JOB *pLater = new START_ICON_JOB();

    hIcon = StartMenu2_LoadTypeIcon(pszSource);
    bStandIn = TRUE;
    bFinal = !pLater;
    if (pLater)
    {
        StringCchCopyW(pLater->Path, _countof(pLater->Path), Path);
        pLater->Written = Written;
        pLater->Size = Size;
    }
    StartQueue_Finish(pQueue, this);
    if (pLater && !StartQueue_Add(pQueue, StartLaneNetwork, pLater, START_ICONS_PENDING))
    {
        pLater->bFinal = pLater->bStandIn = TRUE;
        StartQueue_Finish(pQueue, pLater);
    }
}

VOID
START_ICON_JOB::Load(START_QUEUE *pQueue, START_LANE Lane)
{
    WCHAR szSource[MAX_PATH];
    BOOL bLink = !lstrcmpiW(PathFindExtensionW(Path), L".lnk");

    if (Lane == StartLaneLocal)
    {
        if (StartMenu2_IsNetworkPath(Path) || !bLink || !StartMenu2_LinkIconFile(Path, szSource, _countof(szSource)))
            StringCchCopyW(szSource, _countof(szSource), Path);
        if (StartMenu2_IsNetworkPath(szSource))
        {
            LoadStandIn(pQueue, szSource);
            return;
        }
    }
    hIcon = StartMenu2_LoadPathIcon(Path, Size, Lane == StartLaneLocal);
    if (!bLink)
        GetVersionInfoString(Path, L"FileDescription", Name, sizeof(Name));
    bFinal = TRUE;
    StartQueue_Finish(pQueue, this);
}

CStartIcons::~CStartIcons()
{
    while (m_Icons.GetCount())
        Remove(m_Icons.GetCount() - 1);
    if (m_pQueue)
        StartQueue_Release(m_pQueue);
}

VOID
CStartIcons::Attach(HWND hwnd, UINT Message)
{
    if (!m_pQueue)
        m_pQueue = StartQueue_Create();
    if (m_pQueue)
        StartQueue_Attach(m_pQueue, hwnd, Message);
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
    m_cPending -= m_Icons[i]->bPending && m_Icons[i]->Lane == StartLaneLocal;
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
    if (FAILED(StringCchCopyW(pJob->Path, _countof(pJob->Path), pIcon->Path)) ||
        !StartQueue_Add(m_pQueue, StartLaneLocal, pJob, START_ICONS_MAX))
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

    m_cKeep = 0;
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
        if (m_Icons[Oldest]->bPending)
            return NULL;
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

    return pIcon && !pIcon->bPending && !pIcon->bStandIn ? (PCWSTR)pIcon->Name : NULL;
}

VOID
CStartIcons::Take(START_ICON_JOB *pJob)
{
    START_ICON *pIcon = Find(pJob->Path, pJob->Written, pJob->Size);

    if (!pIcon || !pIcon->bPending)
        return;
    if (pJob->hIcon)
    {
        if (pIcon->hIcon)
            DestroyIcon(pIcon->hIcon);
        pIcon->hIcon = pJob->hIcon;
        pJob->hIcon = NULL;
    }
    m_cPending -= pIcon->Lane == StartLaneLocal;
    pIcon->Lane = StartLaneNetwork;
    pIcon->bPending = !pJob->bFinal;
    pIcon->bStandIn = pJob->bStandIn;
    if (pJob->bFinal && !pJob->bStandIn)
        pIcon->Name = pJob->Name;
}

BOOL
CStartIcons::Collect()
{
    START_JOB *pJobs = m_pQueue ? StartQueue_Take(m_pQueue) : NULL;

    for (START_JOB *pJob = pJobs; pJob; pJob = pJob->Next)
        Take(static_cast<START_ICON_JOB *>(pJob));
    StartQueue_FreeJobs(pJobs);
    if (pJobs && m_cKeep)
        Trim(m_cKeep);
    return pJobs != NULL;
}

VOID
CStartIcons::Trim(SIZE_T cKeep)
{
    m_cKeep = cKeep;
    for (SIZE_T i = m_Icons.GetCount(); i-- > 0;)
    {
        SIZE_T cNewer = 0;

        for (SIZE_T j = 0; j < m_Icons.GetCount(); j++)
            cNewer += m_Icons[j]->Used > m_Icons[i]->Used;
        if (!m_Icons[i]->bPending && (!m_Icons[i]->hIcon || m_Icons[i]->bStandIn || cNewer >= cKeep))
            Remove(i);
    }
}
