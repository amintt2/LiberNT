/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The context menu of an app or file in the Start menus
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

enum
{
    SM2_CONTEXT_FIRST = 1,
    SM2_CONTEXT_LAST = 0x6FFF,
    SM2_CONTEXT_REMOVE_RECENT = 0x7000,
    SM2_CONTEXT_PIN = 0x7001,
    SM2_CONTEXT_UNPIN = 0x7002,
    SM2_CONTEXT_MOVE_LEFT = 0x7003,
    SM2_CONTEXT_MOVE_RIGHT = 0x7004,
    SM2_CONTEXT_UNINSTALL = 0x7005,
    SM2_CONTEXT_OPEN = 0x7006,
    SM2_CONTEXT_RUNAS = 0x7007,
    SM2_CONTEXT_LOCATION = 0x7008
};

enum START_MENU_ITEM
{
    StartMenuApp,
    StartMenuUsedApp,
    StartMenuFile
};

/* What the menu needs from the window that shows the item. MenuPins returns the list in effect, for LocalFree */
class CStartMenuHost
{
public:
    virtual HWND MenuWindow() = 0;
    virtual VOID MenuHide() = 0;
    virtual VOID MenuRefresh() = 0;
    virtual VOID MenuFocus() = 0;
    virtual VOID MenuRemove(SM2ITEM *pItem) = 0;
    virtual PWSTR MenuPins() = 0;
};

class CStartItemMenu
{
public:
    CStartItemMenu() : m_bOpen(FALSE) {}

    BOOL IsOpen() const { return m_bOpen; }
    VOID Show(CStartMenuHost *pHost, SM2ITEM *pItem, START_MENU_ITEM Kind, POINT ptScreen);
    BOOL HandleMessage(UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT *pResult);

private:
    static HMENU CreateRemote(START_MENU_ITEM Kind, BOOL bFolder);
    VOID Run(CStartMenuHost *pHost, SM2ITEM *pItem, IShellFolder *pParent, PCIDLIST_ABSOLUTE pidl, PCUITEMID_CHILD pidlChild,
             IContextMenu *pContextMenu, UINT uCommand, POINT ptScreen);

    BOOL m_bOpen;
    CComPtr<IContextMenu2> m_ContextMenu2;
    CComPtr<IContextMenu3> m_ContextMenu3;
};

VOID StartMenu_ChangePin(PWSTR pszPins, PCWSTR pszPath, UINT uCommand);
