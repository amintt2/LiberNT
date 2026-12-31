/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Icons of the Start panel, loaded away from the thread of the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

struct START_ICON_JOB
{
    START_ICON_JOB *Next;
    WCHAR Path[MAX_PATH];
    ULONGLONG Written;
    INT Size;
    HICON hIcon;
    /* The description of a program, empty for other files */
    WCHAR Name[128];
    /* FALSE for the icon of the file type, which stands in for a file on the network until that answers */
    BOOL bFinal;
};

struct START_ICON_QUEUE;

struct START_ICON
{
    CStringW Path;
    ULONGLONG Written;
    INT Size;
    HICON hIcon;
    CStringW Name;
    BOOL bPending;
    UINT Used;
};

/* Belongs to the thread of the taskbar. Only the queue is shared with the loading threads */
class CStartIcons
{
public:
    CStartIcons() : m_pQueue(NULL), m_Clock(0), m_cPending(0) {}
    ~CStartIcons();

    /* Message is posted to hwnd when Collect has something to take */
    VOID Attach(HWND hwnd, UINT Message);
    /* The icon of a file, or NULL while it loads. It stays valid until the next call of Collect or Trim */
    HICON Get(PCWSTR pszPath, ULONGLONG Written, INT Size);
    /* The description that came with the icon, or NULL as long as it is not known */
    PCWSTR Name(PCWSTR pszPath, ULONGLONG Written);
    /* Takes over the icons that are loaded and tells whether there were any */
    BOOL Collect();
    /* Frees all but the icons used last, and forgets the files without one so that they are tried again */
    VOID Trim(SIZE_T cKeep);

private:
    START_ICON *Find(PCWSTR pszPath, ULONGLONG Written, INT Size);
    VOID Remove(SIZE_T i);
    BOOL Queue(START_ICON *pIcon);

    START_ICON_QUEUE *m_pQueue;
    CAtlArray<START_ICON *> m_Icons;
    UINT m_Clock;
    UINT m_cPending;
};
