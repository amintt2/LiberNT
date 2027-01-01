/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Shortcuts and network folders of Start, read away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <msi.h>
#include <libernt/startusage.h>
#include "startlinks.h"
#include "starturl.h"

enum
{
    START_LINKS_WAIT = 500,
    START_LINKS_LOCAL = 4096,
    START_LINKS_NETWORK = 256
};

BOOL
StartNormalizePath(PCWSTR pszPath, CStringW &Path)
{
    WCHAR szExpanded[MAX_PATH], szFull[MAX_PATH];
    PCWSTR pszExpanded = pszPath;
    DWORD cch;

    if (!pszPath || !*pszPath)
        return FALSE;
    cch = ExpandEnvironmentStringsW(pszPath, szExpanded, _countof(szExpanded));
    if (cch && cch <= _countof(szExpanded))
        pszExpanded = szExpanded;
    cch = GetFullPathNameW(pszExpanded, _countof(szFull), szFull, NULL);
    Path = cch && cch < _countof(szFull) ? szFull : pszExpanded;
    return !Path.IsEmpty();
}

static SM2ITEM *
StartFindChild(SM2ITEM *pParent, PCWSTR pszName, BOOL bFolder)
{
    for (SIZE_T i = 0; i < pParent->Children.GetCount(); i++)
    {
        SM2ITEM *pItem = pParent->Children[i];

        if (pItem->bFolder == bFolder && !pItem->szName.CompareNoCase(pszName))
            return pItem;
    }
    return NULL;
}

static SM2ITEM *
StartFindFolder(SM2ITEM *pParent, PCWSTR pszName, PCWSTR pszPath)
{
    SM2ITEM *pFolder = StartFindChild(pParent, pszName, TRUE);

    if (pFolder)
        return pFolder;
    pFolder = new SM2ITEM();
    if (!pFolder)
        return NULL;
    pFolder->bFolder = TRUE;
    pFolder->szName = pszName;
    pFolder->szPath = pszPath;
    pParent->Children.Add(pFolder);
    return pFolder;
}

BOOL
StartEnumFolder(PCWSTR pszFolder, SM2ITEM *pParent, BOOL bFilesOnly, CStartLinks *pLinks)
{
    WCHAR szPath[MAX_PATH];
    WIN32_FIND_DATAW Data;
    HANDLE hFind;

    if (FAILED(StringCchPrintfW(szPath, _countof(szPath), L"%s\\*", pszFolder)))
        return FALSE;
    hFind = FindFirstFileW(szPath, &Data);
    if (hFind == INVALID_HANDLE_VALUE)
        return FALSE;
    do
    {
        PCWSTR pszExtension = PathFindExtensionW(Data.cFileName);
        SM2ITEM *pItem;

        if (!lstrcmpW(Data.cFileName, L".") || !lstrcmpW(Data.cFileName, L"..") ||
            (Data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ||
            FAILED(StringCchPrintfW(szPath, _countof(szPath), L"%s\\%s", pszFolder, Data.cFileName)))
        {
            continue;
        }
        if (Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            pItem = bFilesOnly ? NULL : StartFindFolder(pParent, Data.cFileName, szPath);
            if (pItem && pLinks && (Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && StartMenu2_IsNetworkPath(szPath))
                pLinks->List(szPath, FALSE, TRUE, pItem);
            else if (pItem)
                StartEnumFolder(szPath, pItem, FALSE, pLinks);
            continue;
        }
        if (lstrcmpiW(pszExtension, L".lnk") && lstrcmpiW(pszExtension, L".url"))
            continue;
        PathRemoveExtensionW(Data.cFileName);
        pItem = StartFindChild(pParent, Data.cFileName, FALSE) ? NULL : new SM2ITEM();
        if (!pItem)
            continue;
        pItem->szName = Data.cFileName;
        pItem->szPath = szPath;
        pItem->Created = ((ULONGLONG)Data.ftCreationTime.dwHighDateTime << 32) | Data.ftCreationTime.dwLowDateTime;
        pItem->Written = ((ULONGLONG)Data.ftLastWriteTime.dwHighDateTime << 32) | Data.ftLastWriteTime.dwLowDateTime;
        pParent->Children.Add(pItem);
    } while (FindNextFileW(hFind, &Data));
    FindClose(hFind);
    return TRUE;
}

static VOID
StartCopyLink(const SM2ITEM *pFrom, SM2ITEM *pTo)
{
    pTo->szTargetPath = pFrom->szTargetPath;
    pTo->szProduct = pFrom->szProduct;
    pTo->bProgram = pFrom->bProgram;
    pTo->bRemoteFolder = pFrom->bRemoteFolder;
    pTo->bTargetTried = TRUE;
}

static VOID
StartCopyTree(const SM2ITEM *pFrom, SM2ITEM *pTo)
{
    for (SIZE_T i = 0; i < pFrom->Children.GetCount(); i++)
    {
        const SM2ITEM *pChild = pFrom->Children[i];
        SM2ITEM *pItem;

        if (pChild->bFolder)
        {
            pItem = StartFindFolder(pTo, pChild->szName, pChild->szPath);
            if (pItem)
                StartCopyTree(pChild, pItem);
            continue;
        }
        pItem = StartFindChild(pTo, pChild->szName, FALSE) ? NULL : new SM2ITEM();
        if (!pItem)
            continue;
        pItem->szName = pChild->szName;
        pItem->szPath = pChild->szPath;
        pItem->Created = pChild->Created;
        pItem->Written = pChild->Written;
        if (pChild->bTargetTried)
            StartCopyLink(pChild, pItem);
        pTo->Children.Add(pItem);
    }
}

/* A web page or a game that a browser or a launcher opens. The profile functions would lock their cache while they wait */
static BOOL
StartReadUrl(PCWSTR pszPath)
{
    CHAR szText[8192];
    DWORD cb = 0;
    HANDLE hFile = CreateFileW(pszPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, 0, NULL);

    if (hFile == INVALID_HANDLE_VALUE)
        return FALSE;
    if (!ReadFile(hFile, szText, sizeof(szText), &cb, NULL))
        cb = 0;
    CloseHandle(hFile);
    /* What does not fit could name a file */
    return cb < sizeof(szText) && StartUrlIsProgram(szText, cb);
}

/* An item of the shell that is no file, such as a page of the control panel */
static BOOL
StartIsShellItem(IShellLinkW *pLink)
{
    PIDLIST_ABSOLUTE pidl = NULL;
    PWSTR pszName = NULL;
    BOOL bShell = FALSE;

    if (pLink->GetIDList(&pidl) == S_OK && pidl && SUCCEEDED(SHGetNameFromIDList(pidl, SIGDN_DESKTOPABSOLUTEPARSING, &pszName)))
        bShell = *pszName && PathGetDriveNumberW(pszName) < 0 && !PathIsUNCW(pszName);
    CoTaskMemFree(pszName);
    ILFree(pidl);
    return bShell;
}

static VOID
StartReadLink(SM2ITEM *pItem)
{
    WCHAR szPath[MAX_PATH] = L"", szProduct[39], szFeature[MAX_FEATURE_CHARS + 1], szComponent[39];
    PCWSTR pszExtension = PathFindExtensionW(pItem->szPath);
    CComPtr<IShellLinkW> pLink;
    CComPtr<IPersistFile> pPersist;
    CComPtr<IShellLinkDataList> pData;
    LPEXP_DARWIN_LINK pInstaller = NULL;
    CStringW Folder;
    DWORD cch;

    pItem->bTargetTried = TRUE;
    if (lstrcmpiW(pszExtension, L".lnk"))
    {
        pItem->bProgram = lstrcmpiW(pszExtension, L".url") ? StartUsageIsProgram(pItem->szPath) : StartReadUrl(pItem->szPath);
        return;
    }
    if (FAILED(pLink.CoCreateInstance(CLSID_ShellLink, IID_IShellLinkW)) ||
        FAILED(pLink->QueryInterface(IID_PPV_ARG(IPersistFile, &pPersist))) || FAILED(pPersist->Load(pItem->szPath, STGM_READ)))
    {
        return;
    }
    if (SUCCEEDED(pLink->GetPath(szPath, _countof(szPath), NULL, 0)) && StartNormalizePath(szPath, pItem->szTargetPath) &&
        !StartMenu2_IsNetworkPath(pItem->szTargetPath))
    {
        cch = GetLongPathNameW(pItem->szTargetPath, szPath, _countof(szPath));
        if (cch && cch < _countof(szPath))
            pItem->szTargetPath = szPath;
    }
    if (SUCCEEDED(pLink->QueryInterface(IID_PPV_ARG(IShellLinkDataList, &pData))) &&
        SUCCEEDED(pData->CopyDataBlock(EXP_DARWIN_ID_SIG, (PVOID *)&pInstaller)) && pInstaller)
    {
        LocalFree(pInstaller);
        if (MsiGetShortcutTargetW(pItem->szPath, szProduct, szFeature, szComponent) == ERROR_SUCCESS)
            pItem->szProduct = szProduct;
    }
    szPath[0] = UNICODE_NULL;
    pItem->bRemoteFolder = SUCCEEDED(pLink->GetWorkingDirectory(szPath, _countof(szPath))) && StartNormalizePath(szPath, Folder) &&
                           StartMenu2_IsNetworkPath(Folder);
    pItem->bProgram = !pItem->szProduct.IsEmpty() ||
                      (pItem->szTargetPath.IsEmpty() ? StartIsShellItem(pLink) : StartUsageIsProgram(pItem->szTargetPath));
}

static VOID
StartReadTree(SM2ITEM *pParent)
{
    for (SIZE_T i = 0; i < pParent->Children.GetCount(); i++)
    {
        if (pParent->Children[i]->bFolder)
            StartReadTree(pParent->Children[i]);
        else
            StartReadLink(pParent->Children[i]);
    }
}

/* What the queue of CStartLinks holds */
struct START_LINKS_JOB : START_JOB
{
    virtual VOID Deliver(CStartLinks *pLinks) = 0;
};

struct START_LINK_JOB : START_LINKS_JOB
{
    SM2ITEM *pItem;
    START_LANE Lane;

    ~START_LINK_JOB() override { delete pItem; }

    VOID Load(START_QUEUE *pQueue, START_LANE LoadLane) override
    {
        Lane = LoadLane;
        StartReadLink(pItem);
        StartQueue_Finish(pQueue, this);
    }

    VOID Deliver(CStartLinks *pLinks) override
    {
        pLinks->TakeLink(pItem, Lane);
        pItem = NULL;
    }
};

struct START_LISTING_JOB : START_LINKS_JOB
{
    WCHAR Folder[MAX_PATH];
    BOOL bFilesOnly;
    BOOL bRead;
    SM2ITEM *pTree;

    ~START_LISTING_JOB() override { delete pTree; }

    VOID Load(START_QUEUE *pQueue, START_LANE Lane) override
    {
        pTree = new SM2ITEM();
        if (pTree && !StartEnumFolder(Folder, pTree, bFilesOnly, NULL))
        {
            delete pTree;
            pTree = NULL;
        }
        if (pTree && bRead)
            StartReadTree(pTree);
        StartQueue_Finish(pQueue, this);
    }

    VOID Deliver(CStartLinks *pLinks) override
    {
        pLinks->TakeListing(Folder, pTree);
        pTree = NULL;
    }
};

struct START_DELETE_JOB : START_LINKS_JOB
{
    WCHAR Path[MAX_PATH];

    VOID Load(START_QUEUE *pQueue, START_LANE Lane) override
    {
        DeleteFileW(Path);
        StartQueue_Finish(pQueue, this);
    }

    VOID Deliver(CStartLinks *pLinks) override {}
};

CStartLinks::CStartLinks() : m_pQueue(StartQueue_Create()), m_cReading(0), m_bPatient(TRUE), m_bNews(FALSE)
{
    ZeroMemory(m_bLate, sizeof(m_bLate));
}

CStartLinks::~CStartLinks()
{
    if (m_pQueue)
        StartQueue_Release(m_pQueue);
    for (SIZE_T i = 0; i < m_Asked.GetCount(); i++)
        delete m_Asked[i];
    for (SIZE_T i = 0; i < m_Answers.GetCount(); i++)
        delete m_Answers[i];
    for (SIZE_T i = 0; i < m_Listings.GetCount(); i++)
    {
        delete m_Listings[i]->pTree;
        delete m_Listings[i];
    }
}

VOID
CStartLinks::Attach(HWND hwnd, UINT Message)
{
    if (m_pQueue)
        StartQueue_Attach(m_pQueue, hwnd, Message);
}

VOID
CStartLinks::TakeLink(SM2ITEM *pItem, START_LANE Lane)
{
    for (SIZE_T i = 0; i < m_Asked.GetCount(); i++)
    {
        if (m_Asked[i]->Written != pItem->Written || m_Asked[i]->Path.CompareNoCase(pItem->szPath))
            continue;
        delete m_Asked[i];
        m_Asked[i] = m_Asked[m_Asked.GetCount() - 1];
        m_Asked.SetCount(m_Asked.GetCount() - 1);
        break;
    }
    m_cReading -= Lane == StartLaneLocal;
    m_bLate[Lane] = FALSE;
    m_Answers.Add(pItem);
}

VOID
CStartLinks::TakeListing(PCWSTR pszFolder, SM2ITEM *pTree)
{
    for (SIZE_T i = 0; i < m_Listings.GetCount(); i++)
    {
        if (m_Listings[i]->Folder.CompareNoCase(pszFolder))
            continue;
        m_Listings[i]->bPending = FALSE;
        if (!pTree)
            return;
        m_bNews |= !m_Listings[i]->pTree;
        delete m_Listings[i]->pTree;
        m_Listings[i]->pTree = pTree;
        m_bLate[StartLaneNetwork] = FALSE;
        return;
    }
    delete pTree;
}

VOID
CStartLinks::Collect()
{
    START_JOB *pJobs = m_pQueue ? StartQueue_Take(m_pQueue) : NULL;

    for (START_JOB *pJob = pJobs; pJob; pJob = pJob->Next)
        static_cast<START_LINKS_JOB *>(pJob)->Deliver(this);
    StartQueue_FreeJobs(pJobs);
}

BOOL
CStartLinks::TakeNews()
{
    BOOL bNews = m_bNews;

    m_bNews = FALSE;
    return bNews;
}

/* After one wait in vain there is no other until something comes */
BOOL
CStartLinks::Wait(START_LANE Lane, ULONGLONG End)
{
    ULONGLONG Now = GetTickCount64();

    if (!m_bPatient || m_bLate[Lane])
        return FALSE;
    if (Now >= End || !StartQueue_Wait(m_pQueue, (DWORD)(End - Now)))
    {
        m_bLate[Lane] = TRUE;
        return FALSE;
    }
    Collect();
    return TRUE;
}

BOOL
CStartLinks::Answer(SM2ITEM *pItem)
{
    for (SIZE_T i = 0; i < m_Answers.GetCount(); i++)
    {
        if (m_Answers[i]->Written != pItem->Written || m_Answers[i]->szPath.CompareNoCase(pItem->szPath))
            continue;
        StartCopyLink(m_Answers[i], pItem);
        return TRUE;
    }
    return FALSE;
}

VOID
CStartLinks::Ask(const SM2ITEM *pItem)
{
    BOOL bNetwork = StartMenu2_IsNetworkPath(pItem->szPath);
    START_LINK_ASKED *pAsked;
    START_LINK_JOB *pJob;

    for (SIZE_T i = 0; i < m_Asked.GetCount(); i++)
    {
        if (m_Asked[i]->Written == pItem->Written && !m_Asked[i]->Path.CompareNoCase(pItem->szPath))
            return;
    }
    pAsked = new START_LINK_ASKED();
    pJob = new START_LINK_JOB();
    if (pJob)
        pJob->pItem = new SM2ITEM();
    if (pAsked && pJob && pJob->pItem)
    {
        pAsked->Path = pJob->pItem->szPath = pItem->szPath;
        pAsked->Written = pJob->pItem->Written = pItem->Written;
        if (StartQueue_Add(m_pQueue, bNetwork ? StartLaneNetwork : StartLaneLocal, pJob,
                           bNetwork ? START_LINKS_NETWORK : START_LINKS_LOCAL))
        {
            m_Asked.Add(pAsked);
            m_cReading += !bNetwork;
            return;
        }
    }
    delete pAsked;
    delete pJob;
}

VOID
CStartLinks::Resolve(SM2ITEM *const *ppItems, SIZE_T cItems)
{
    ULONGLONG End = GetTickCount64() + START_LINKS_WAIT;
    BOOL bAsked = FALSE;

    if (!m_pQueue)
        return;
    Collect();
    for (SIZE_T i = 0; i < cItems; i++)
    {
        if (ppItems[i]->bTargetTried || Answer(ppItems[i]))
            continue;
        Ask(ppItems[i]);
        bAsked = TRUE;
    }
    if (!bAsked)
        return;
    while (m_cReading && Wait(StartLaneLocal, End))
        ;
    for (SIZE_T i = 0; i < cItems; i++)
    {
        if (!ppItems[i]->bTargetTried)
            Answer(ppItems[i]);
    }
    if (m_cReading)
        return;
    for (SIZE_T i = 0; i < m_Answers.GetCount(); i++)
        delete m_Answers[i];
    m_Answers.SetCount(0);
}

VOID
CStartLinks::List(PCWSTR pszFolder, BOOL bFilesOnly, BOOL bRead, SM2ITEM *pParent)
{
    ULONGLONG End = GetTickCount64() + START_LINKS_WAIT;
    START_LISTING *pListing = NULL;
    START_LISTING_JOB *pJob;

    if (!m_pQueue)
        return;
    Collect();
    for (SIZE_T i = 0; i < m_Listings.GetCount() && !pListing; i++)
    {
        if (!m_Listings[i]->Folder.CompareNoCase(pszFolder))
            pListing = m_Listings[i];
    }
    if (!pListing)
    {
        pListing = new START_LISTING();
        if (!pListing)
            return;
        pListing->Folder = pszFolder;
        m_Listings.Add(pListing);
    }
    if (!pListing->bPending)
    {
        pJob = new START_LISTING_JOB();
        if (pJob)
        {
            pJob->bFilesOnly = bFilesOnly;
            pJob->bRead = bRead;
            pListing->bPending = SUCCEEDED(StringCchCopyW(pJob->Folder, _countof(pJob->Folder), pszFolder)) &&
                                 StartQueue_Add(m_pQueue, StartLaneNetwork, pJob, START_LINKS_NETWORK);
            if (!pListing->bPending)
                delete pJob;
        }
    }
    while (!pListing->pTree && pListing->bPending && Wait(StartLaneNetwork, End))
        ;
    if (!pListing->pTree)
        return;
    m_bNews = FALSE;
    StartCopyTree(pListing->pTree, pParent);
}

VOID
CStartLinks::Delete(PCWSTR pszPath)
{
    START_DELETE_JOB *pJob = m_pQueue ? new START_DELETE_JOB() : NULL;

    for (SIZE_T i = 0; i < m_Listings.GetCount(); i++)
    {
        SM2ITEM *pTree = m_Listings[i]->pTree;

        for (SIZE_T j = 0; pTree && j < pTree->Children.GetCount(); j++)
        {
            if (pTree->Children[j]->szPath.CompareNoCase(pszPath))
                continue;
            delete pTree->Children[j];
            pTree->Children[j] = pTree->Children[pTree->Children.GetCount() - 1];
            pTree->Children.SetCount(pTree->Children.GetCount() - 1);
            break;
        }
    }
    if (pJob && (FAILED(StringCchCopyW(pJob->Path, _countof(pJob->Path), pszPath)) ||
                 !StartQueue_Add(m_pQueue, StartLaneNetwork, pJob, START_LINKS_NETWORK)))
    {
        delete pJob;
    }
}

BOOL
CStartLinks::IsComplete() const
{
    for (SIZE_T i = 0; i < m_Listings.GetCount(); i++)
    {
        if (!m_Listings[i]->pTree)
            return FALSE;
    }
    return !m_Asked.GetCount();
}
