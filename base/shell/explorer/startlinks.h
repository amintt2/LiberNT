/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Shortcuts and network folders of Start, read away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "startqueue.h"

struct START_LINK_ASKED
{
    CStringW Path;
    ULONGLONG Written;
};

struct START_LISTING
{
    CStringW Folder;
    /* NULL until the folder has answered */
    SM2ITEM *pTree;
    BOOL bPending;
};

/* Belongs to the thread of the taskbar. The shell can look at the target of a shortcut while it reads it, so even a local
   shortcut can wait for a server */
class CStartLinks
{
public:
    CStartLinks();
    ~CStartLinks();

    /* Message is posted to hwnd when Collect has something to take */
    VOID Attach(HWND hwnd, UINT Message);
    /* Whether the calls below may wait a moment for an answer */
    VOID SetPatience(BOOL bPatient) { m_bPatient = bPatient; }
    /* Fills in what the items start, as far as it is known, and asks for the rest */
    VOID Resolve(SM2ITEM *const *ppItems, SIZE_T cItems);
    /* Adds the content of a folder on the network as it was at its last answer, and asks again. bRead also resolves the items */
    VOID List(PCWSTR pszFolder, BOOL bFilesOnly, BOOL bRead, SM2ITEM *pParent);
    VOID Delete(PCWSTR pszPath);
    VOID Collect();
    /* TRUE once after a folder answered for the first time */
    BOOL TakeNews();
    BOOL IsReading() const { return m_cReading != 0; }
    /* No question is open and every folder has answered */
    BOOL IsComplete() const;

    /* For the answers */
    VOID TakeLink(SM2ITEM *pItem, START_LANE Lane);
    VOID TakeListing(PCWSTR pszFolder, SM2ITEM *pTree);

private:
    BOOL Answer(SM2ITEM *pItem);
    VOID Ask(const SM2ITEM *pItem);
    BOOL Wait(START_LANE Lane, ULONGLONG End);

    START_QUEUE *m_pQueue;
    CAtlArray<START_LINK_ASKED *> m_Asked;
    CAtlArray<SM2ITEM *> m_Answers;
    CAtlArray<START_LISTING *> m_Listings;
    UINT m_cReading;
    BOOL m_bPatient;
    BOOL m_bNews;
    BOOL m_bLate[StartLaneCount];
};

BOOL StartNormalizePath(PCWSTR pszPath, CStringW &Path);
/* FALSE when the folder cannot be read. pLinks lists the folders below that lead to the network, and is NULL on a thread that
   may wait for them itself */
BOOL StartEnumFolder(PCWSTR pszFolder, SM2ITEM *pParent, BOOL bFilesOnly, CStartLinks *pLinks);
