/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The icons of Start, with a server that answers when the test lets it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <atlbase.h>
#include <atlstr.h>
#include <atlcoll.h>
#include <shlwapi.h>
#include <strsafe.h>

/* The sources of Explorer below find these instead of its header */
#define _EXPLORER_PRECOMP__H_
static BOOL StartMenu2_IsNetworkPath(PCWSTR pszPath);
static BOOL StartMenu2_LinkIconFile(PCWSTR pszLink, PWSTR pszFile, DWORD cchFile);
static HICON StartMenu2_LoadTypeIcon(PCWSTR pszPath);
static HICON StartMenu2_LoadPathIcon(PCWSTR pszPath, INT cxIcon, BOOL bShared);
static BOOL GetVersionInfoString(PCWSTR pszPath, PCWSTR pszName, PWSTR pszText, UINT cbText);

#ifndef START_ICONS_SOURCE
#include "../../../../base/shell/explorer/startqueue.cpp"
#define START_ICONS_SOURCE "../../../../base/shell/explorer/starticons.cpp"
#endif
#define private public
#include START_ICONS_SOURCE
#undef private

#define STAGE_TIMEOUT 20000
#define WM_ICONS (WM_APP + 1)

/* The width tells which icon it is */
enum
{
    TYPE_ICON = 8,
    FILE_ICON = 16
};

static HANDLE Answers;
static LONG RemoteLinksRead;
static INT LoaderPriority = THREAD_PRIORITY_NORMAL;

static BOOL
StartMenu2_IsNetworkPath(PCWSTR pszPath)
{
    return PathIsUNCW(pszPath);
}

static BOOL
StartMenu2_LinkIconFile(PCWSTR pszLink, PWSTR pszFile, DWORD cchFile)
{
    if (PathIsUNCW(pszLink))
        InterlockedIncrement(&RemoteLinksRead);
    return StrStrIW(pszLink, L"remote") && SUCCEEDED(StringCchCopyW(pszFile, cchFile, L"\\\\server\\share\\program.exe"));
}

static HICON
MakeIcon(INT Width)
{
    BYTE Mask[FILE_ICON * FILE_ICON / 8] = { 0 };

    return CreateIcon(NULL, Width, Width, 1, 1, Mask, Mask);
}

static HICON
StartMenu2_LoadTypeIcon(PCWSTR pszPath)
{
    /* On one processor the network thread then runs before this one goes on */
    SetThreadPriority(GetCurrentThread(), LoaderPriority);
    return MakeIcon(TYPE_ICON);
}

static HICON
StartMenu2_LoadPathIcon(PCWSTR pszPath, INT cxIcon, BOOL bShared)
{
    if (PathIsUNCW(pszPath) || StrStrIW(pszPath, L"remote"))
        WaitForSingleObject(Answers, INFINITE);
    return MakeIcon(FILE_ICON);
}

static BOOL
GetVersionInfoString(PCWSTR pszPath, PCWSTR pszName, PWSTR pszText, UINT cbText)
{
    return SUCCEEDED(StringCbCopyW(pszText, cbText, L"Program"));
}

static INT
WidthOf(HICON hIcon)
{
    ICONINFO Info;
    BITMAP Bitmap = { 0 };

    if (!hIcon || !GetIconInfo(hIcon, &Info))
        return 0;
    GetObjectW(Info.hbmMask, sizeof(Bitmap), &Bitmap);
    DeleteObject(Info.hbmMask);
    DeleteObject(Info.hbmColor);
    return Bitmap.bmWidth;
}

static PCWSTR
PathOf(PCWSTR pszFormat, UINT Index)
{
    static WCHAR szPath[MAX_PATH];

    StringCchPrintfW(szPath, _countof(szPath), pszFormat, Index);
    return szPath;
}

static UINT
CountIcons(CStartIcons &Icons, PCWSTR pszFormat, UINT Count, INT Width)
{
    UINT Found = 0;

    for (UINT i = 0; i < Count; i++)
        Found += WidthOf(Icons.Get(PathOf(pszFormat, i), 1, 32)) == Width;
    return Found;
}

/* Takes what arrives until all icons are there */
static UINT
WaitForIcons(CStartIcons &Icons, PCWSTR pszFormat, UINT Count, INT Width)
{
    ULONGLONG End = GetTickCount64() + STAGE_TIMEOUT, Now;
    UINT Found;
    MSG Msg;

    while ((Found = CountIcons(Icons, pszFormat, Count, Width)) < Count && (Now = GetTickCount64()) < End)
    {
        if (MsgWaitForMultipleObjectsEx(0, NULL, (DWORD)(End - Now), QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_OBJECT_0)
            break;
        while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
        {
            if (Msg.message == WM_ICONS)
                Icons.Collect();
        }
    }
    return Found;
}

START_TEST(StartIcons)
{
    enum { REMOTE = 64, LOCAL = 40, KEPT = 48, ROUNDS = 3 };
    HWND Window = CreateWindowExW(0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);
    ULONGLONG End;
    UINT Found, Round, Pending;
    DWORD_PTR Processors, System;
    MSG Msg;

    Answers = CreateEventW(NULL, TRUE, FALSE, NULL);
    ok(Window && Answers, "The test could not start\n");
    {
        CStartIcons Icons;

        Icons.Attach(Window, WM_ICONS);
        Found = WaitForIcons(Icons, L"\\\\server\\share\\%u.lnk", REMOTE, TYPE_ICON);
        ok(Found == REMOTE, "%u of %u files on the server show the icon of their type\n", Found, REMOTE);
        ok(!RemoteLinksRead, "%ld shortcuts on the server were read as if they were local\n", RemoteLinksRead);
        Found = WaitForIcons(Icons, L"C:\\remote%u.lnk", 1, TYPE_ICON);
        ok(Found == 1, "A local shortcut to the server does not show the icon of its type\n");
        Found = WaitForIcons(Icons, L"C:\\local%u.exe", LOCAL, FILE_ICON);
        ok(Found == LOCAL, "%u of %u local icons load while the server is silent\n", Found, LOCAL);
        ok(!Icons.Name(L"\\\\server\\share\\1.lnk", 1), "A file on the server has a name before the server answered\n");

        /* As when Start closes. What the server sends then must not stay beyond the limit */
        Icons.Trim(KEPT);
        SetEvent(Answers);
        End = GetTickCount64() + STAGE_TIMEOUT;
        for (;;)
        {
            Icons.Collect();
            for (Pending = 0, Round = 0; Round < Icons.m_Icons.GetCount(); Round++)
                Pending += Icons.m_Icons[Round]->bPending;
            if (!Pending || GetTickCount64() >= End ||
                MsgWaitForMultipleObjectsEx(0, NULL, (DWORD)(End - GetTickCount64()), QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_OBJECT_0)
            {
                break;
            }
            while (PeekMessageW(&Msg, NULL, 0, 0, PM_REMOVE))
                ;
        }
        ok(!Pending, "%u files still wait for the server\n", Pending);
        ok(Icons.m_Icons.GetCount() <= KEPT, "%u icons are kept instead of %u\n", (UINT)Icons.m_Icons.GetCount(), KEPT);
    }

    /* The server is faster than the disk, so its icons overtake the stand-ins if anything lets them */
    ok(GetProcessAffinityMask(GetCurrentProcess(), &Processors, &System) &&
       SetProcessAffinityMask(GetCurrentProcess(), Processors & (~Processors + 1)), "The test cannot use one processor alone\n");
    LoaderPriority = THREAD_PRIORITY_LOWEST;
    for (Round = 0, Found = 0; Round < ROUNDS; Round++)
    {
        CStartIcons Icons;

        Icons.Attach(Window, WM_ICONS);
        Found += WaitForIcons(Icons, L"\\\\server\\share\\%u.exe", REMOTE, FILE_ICON);
    }
    ok(Found == ROUNDS * REMOTE, "%u of %u files on the server got their icon\n", Found, ROUNDS * REMOTE);
    SetProcessAffinityMask(GetCurrentProcess(), Processors);
    DestroyWindow(Window);
    CloseHandle(Answers);
}
