/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The context menu of an app or file in the Start menus
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <commctrl.h>
#include <menuglyphs.h>
#include <libernt/startpins.h>
#include "startitemmenu.h"

static VOID
StartMenuRemoveVerb(IContextMenu *pContextMenu, HMENU hMenu, UINT cCommands, PCWSTR pszVerb)
{
    for (UINT i = 0; i < cCommands; ++i)
    {
        WCHAR szVerb[64] = L"";

        if (SUCCEEDED(pContextMenu->GetCommandString(i, GCS_VERBW, NULL, (LPSTR)szVerb, _countof(szVerb))) &&
            !lstrcmpiW(szVerb, pszVerb))
        {
            DeleteMenu(hMenu, SM2_CONTEXT_FIRST + i, MF_BYCOMMAND);
        }
    }
}

static VOID
StartMenuCleanSeparators(HMENU hMenu)
{
    MENUITEMINFOW mii = { sizeof(mii), MIIM_FTYPE };
    BOOL bPrevious = TRUE;
    INT i = 0;

    while (i < GetMenuItemCount(hMenu) && GetMenuItemInfoW(hMenu, i, TRUE, &mii))
    {
        BOOL bSeparator = (mii.fType & MFT_SEPARATOR) != 0;

        if (bSeparator && bPrevious)
            DeleteMenu(hMenu, i, MF_BYPOSITION);
        else
            i++;
        bPrevious = bSeparator;
    }
    if (i > 0 && bPrevious)
        DeleteMenu(hMenu, i - 1, MF_BYPOSITION);
}

static INT_PTR CALLBACK
StartMenuRenameProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    PWSTR pszName = (PWSTR)GetWindowLongPtrW(hwnd, DWLP_USER);

    if (msg == WM_INITDIALOG)
    {
        SetWindowLongPtrW(hwnd, DWLP_USER, lParam);
        SendDlgItemMessageW(hwnd, IDC_STARTMENU_NAME, EM_SETLIMITTEXT, MAX_PATH - 1, 0);
        SetDlgItemTextW(hwnd, IDC_STARTMENU_NAME, (PCWSTR)lParam);
        SendDlgItemMessageW(hwnd, IDC_STARTMENU_NAME, EM_SETSEL, 0, -1);
        return TRUE;
    }
    if (msg == WM_COMMAND)
    {
        if (LOWORD(wParam) == IDOK && pszName && GetDlgItemTextW(hwnd, IDC_STARTMENU_NAME, pszName, MAX_PATH))
            EndDialog(hwnd, IDOK);
        else if (LOWORD(wParam) == IDCANCEL)
            EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

static HRESULT
StartMenuRename(HWND hwnd, IShellFolder *pParent, PCUITEMID_CHILD pidlChild, PCWSTR pszOldPath)
{
    STRRET Name;
    WCHAR szName[MAX_PATH], szNewPath[MAX_PATH];
    PITEMID_CHILD pidlNew = NULL;
    HRESULT hr = pParent->GetDisplayNameOf(pidlChild, SHGDN_INFOLDER | SHGDN_FOREDITING, &Name);

    if (SUCCEEDED(hr))
        hr = StrRetToBufW(&Name, pidlChild, szName, _countof(szName));
    if (FAILED(hr))
        return hr;
    if (DialogBoxParamW(hExplorerInstance, MAKEINTRESOURCEW(IDD_STARTMENU_RENAME), hwnd, StartMenuRenameProc,
                        (LPARAM)szName) != IDOK)
    {
        return S_FALSE;
    }

    hr = pParent->SetNameOf(hwnd, pidlChild, szName, SHGDN_INFOLDER | SHGDN_FOREDITING, &pidlNew);
    if (SUCCEEDED(hr) && pidlNew && SUCCEEDED(pParent->GetDisplayNameOf(pidlNew, SHGDN_FORPARSING, &Name)) &&
        SUCCEEDED(StrRetToBufW(&Name, pidlNew, szNewPath, _countof(szNewPath))))
    {
        StartMenu2_RenameUsage(pszOldPath, szNewPath);
    }
    ILFree(pidlNew);
    if (FAILED(hr))
    {
        WCHAR szError[512];

        if (!FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, HRESULT_CODE(hr), 0, szError,
                            _countof(szError), NULL))
        {
            StringCchCopyW(szError, _countof(szError), SM2Str(IDS_SM2_RENAME_FAILED));
        }
        MessageBoxW(hwnd, szError, SM2Str(IDS_SM2_RENAME), MB_OK | MB_ICONERROR);
    }
    return hr;
}

/* Takes over pszPins */
VOID
StartMenu_ChangePin(PWSTR pszPins, PCWSTR pszPath, UINT uCommand)
{
    PWSTR pszNew;

    if (!pszPins)
        return;
    switch (uCommand)
    {
        case SM2_CONTEXT_PIN:
            pszNew = StartPinsAdd(pszPins, pszPath);
            if (pszNew)
            {
                LocalFree(pszPins);
                pszPins = pszNew;
            }
            break;
        case SM2_CONTEXT_UNPIN:
            StartPinsRemove(pszPins, pszPath);
            break;
        default:
            StartPinsMove(pszPins, pszPath, uCommand == SM2_CONTEXT_MOVE_LEFT ? -1 : 1);
            break;
    }
    StartPinsWrite(pszPins);
    LocalFree(pszPins);
}

static VOID
StartMenuAddPinCommands(HMENU hMenu, PCWSTR pszPins, PCWSTR pszPath)
{
    UINT Index = pszPins ? StartPinsFind(pszPins, pszPath) : START_PINS_NONE;
    BOOL bPinned = Index != START_PINS_NONE;
    UINT uCommand = bPinned ? SM2_CONTEXT_UNPIN : SM2_CONTEXT_PIN;

    if (GetMenuItemCount(hMenu) > 0)
        InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_SEPARATOR, 0, NULL);
    if (bPinned && StartPinsGet(pszPins, Index + 1))
        InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_STRING, SM2_CONTEXT_MOVE_RIGHT, SM2Str(IDS_SM2_MOVERIGHT));
    if (bPinned && Index > 0)
        InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_STRING, SM2_CONTEXT_MOVE_LEFT, SM2Str(IDS_SM2_MOVELEFT));
    InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_STRING, uCommand, SM2Str(bPinned ? IDS_SM2_UNPIN : IDS_SM2_PIN));
    ShellFrame::SetMenuGlyph(hMenu, uCommand, FALSE, bPinned ? L"pin_off_16_regular" : L"pin_16_regular");
}

static VOID
StartMenuAppend(HMENU hMenu, UINT uCommand, UINT uLabel, PCWSTR pszGlyph)
{
    AppendMenuW(hMenu, MF_STRING, uCommand, SM2Str(uLabel));
    ShellFrame::SetMenuGlyph(hMenu, uCommand, FALSE, pszGlyph);
}

/* The shell looks at the file to make its menu, which the taskbar must not wait for when a server has it */
HMENU
CStartItemMenu::CreateRemote(START_MENU_ITEM Kind, BOOL bFolder)
{
    HMENU hMenu = CreatePopupMenu();

    if (!hMenu)
        return NULL;
    StartMenuAppend(hMenu, SM2_CONTEXT_OPEN, IDS_SP_OPEN, L"open_16_regular");
    if (bFolder)
        return hMenu;
    if (Kind != StartMenuFile)
        StartMenuAppend(hMenu, SM2_CONTEXT_RUNAS, IDS_SP_RUNAS, L"shield_16_regular");
    StartMenuAppend(hMenu, SM2_CONTEXT_LOCATION, IDS_SP_LOCATION, L"folder_open_16_regular");
    return hMenu;
}

VOID
CStartItemMenu::Show(CStartMenuHost *pHost, SM2ITEM *pItem, START_MENU_ITEM Kind, POINT ptScreen)
{
    CStringW ItemPath = pItem->szPath, UninstallLink;
    HWND hwnd = pHost->MenuWindow();
    PIDLIST_ABSOLUTE pidl = NULL;
    CComPtr<IShellFolder> Parent;
    CComPtr<IContextMenu> ContextMenu;
    PCUITEMID_CHILD pidlChild = NULL;
    HMENU hMenu = NULL;
    BOOL bRemote;
    HRESULT hr = S_OK;

    if (!pItem->bFolder)
        StartMenu2_Resolve(pItem);
    bRemote = StartMenu2_IsRemote(pItem);
    if (bRemote)
    {
        hMenu = CreateRemote(Kind, pItem->bFolder);
    }
    else
    {
        pidl = ILCreateFromPathW(ItemPath);
        hr = pidl ? SHBindToParent(pidl, IID_PPV_ARG(IShellFolder, &Parent), &pidlChild) : E_FAIL;
        if (SUCCEEDED(hr))
            hr = Parent->GetUIObjectOf(hwnd, 1, &pidlChild, IID_NULL_PPV_ARG(IContextMenu, &ContextMenu));
        if (SUCCEEDED(hr))
            hMenu = CreatePopupMenu();
    }
    if (hMenu && !bRemote)
        hr = ContextMenu->QueryContextMenu(hMenu, 0, SM2_CONTEXT_FIRST, SM2_CONTEXT_LAST,
                                           CMF_NORMAL | CMF_CANRENAME | (GetKeyState(VK_SHIFT) < 0 ? CMF_EXTENDEDVERBS : 0));
    if (!hMenu || FAILED(hr))
    {
        if (hMenu)
            DestroyMenu(hMenu);
        ILFree(pidl);
        return;
    }

    UINT cCommands = HRESULT_CODE(hr);

    if (!pItem->bFolder && Kind != StartMenuFile)
    {
        PWSTR pszPins = pHost->MenuPins();

        StartMenuAddPinCommands(hMenu, pszPins, ItemPath);
        LocalFree(pszPins);
    }
    if (Kind != StartMenuApp)
    {
        static const PCWSTR Verbs[] = { L"cut", L"delete", L"link", L"createlink", L"rename" };
        UINT cVerbs = _countof(Verbs) - (Kind == StartMenuUsedApp && !lstrcmpiW(PathFindExtensionW(ItemPath), L".lnk"));

        for (UINT i = 0; i < cVerbs && ContextMenu; i++)
            StartMenuRemoveVerb(ContextMenu, hMenu, cCommands, Verbs[i]);
        StartMenuCleanSeparators(hMenu);
        if (GetMenuItemCount(hMenu) > 0)
            AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(hMenu, MF_STRING, SM2_CONTEXT_REMOVE_RECENT, SM2Str(IDS_SM2_REMOVE));
        ShellFrame::SetMenuGlyph(hMenu, SM2_CONTEXT_REMOVE_RECENT, FALSE, L"dismiss_16_regular");
    }
    if (!pItem->bFolder && Kind != StartMenuFile && StartMenu2_UninstallLink(pItem, UninstallLink))
    {
        if (GetMenuItemCount(hMenu) > 0)
            AppendMenuW(hMenu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(hMenu, MF_STRING, SM2_CONTEXT_UNINSTALL, SM2Str(IDS_SM2_UNINSTALL));
        ShellFrame::SetMenuGlyph(hMenu, SM2_CONTEXT_UNINSTALL, FALSE, L"delete_16_regular");
    }

    if (GetMenuItemCount(hMenu) > 0)
    {
        m_ContextMenu2.Release();
        m_ContextMenu3.Release();
        if (ContextMenu)
            ContextMenu->QueryInterface(IID_PPV_ARG(IContextMenu3, &m_ContextMenu3));
        if (ContextMenu && !m_ContextMenu3)
            ContextMenu->QueryInterface(IID_PPV_ARG(IContextMenu2, &m_ContextMenu2));

        m_bOpen = TRUE;
        SetForegroundWindow(hwnd);
        UINT uCommand = TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, ptScreen.x, ptScreen.y, hwnd, NULL);
        m_ContextMenu3.Release();
        m_ContextMenu2.Release();
        PostMessageW(hwnd, WM_NULL, 0, 0);

        if (uCommand == SM2_CONTEXT_REMOVE_RECENT)
        {
            pHost->MenuRemove(pItem);
        }
        else if (uCommand == SM2_CONTEXT_UNINSTALL)
        {
            pHost->MenuHide();
            StartMenu2_Execute(NULL, UninstallLink);
        }
        else if (uCommand >= SM2_CONTEXT_PIN && uCommand <= SM2_CONTEXT_MOVE_RIGHT)
        {
            StartMenu_ChangePin(pHost->MenuPins(), ItemPath, uCommand);
            pHost->MenuRefresh();
        }
        else if (uCommand >= SM2_CONTEXT_OPEN && uCommand <= SM2_CONTEXT_LOCATION)
        {
            pHost->MenuHide();
            StartMenu2_Launch(pItem, uCommand == SM2_CONTEXT_OPEN    ? StartLaunchOpen
                                     : uCommand == SM2_CONTEXT_RUNAS ? StartLaunchRunAs
                                                                     : StartLaunchLocation);
        }
        else if (uCommand >= SM2_CONTEXT_FIRST && uCommand < SM2_CONTEXT_FIRST + cCommands)
        {
            Run(pHost, pItem, Parent, pidl, pidlChild, ContextMenu, uCommand - SM2_CONTEXT_FIRST, ptScreen);
        }
        m_bOpen = FALSE;
        if (IsWindowVisible(hwnd) && GetForegroundWindow() == hwnd)
            pHost->MenuFocus();
    }

    DestroyMenu(hMenu);
    ILFree(pidl);
}

VOID
CStartItemMenu::Run(CStartMenuHost *pHost, SM2ITEM *pItem, IShellFolder *pParent, PCIDLIST_ABSOLUTE pidl,
                    PCUITEMID_CHILD pidlChild, IContextMenu *pContextMenu, UINT uCommand, POINT ptScreen)
{
    CStringW ItemPath = pItem->szPath;
    BOOL bFolder = pItem->bFolder, bLaunch, bRename, bKeepOpen;
    CMINVOKECOMMANDINFOEX Info = { sizeof(Info) };
    HWND hwnd = pHost->MenuWindow();
    WCHAR szVerb[64] = L"";
    HRESULT hr;

    pContextMenu->GetCommandString(uCommand, GCS_VERBW, NULL, (LPSTR)szVerb, _countof(szVerb));
    bLaunch = !bFolder && (!lstrcmpiW(szVerb, L"open") || !lstrcmpiW(szVerb, L"runas") || !lstrcmpiW(szVerb, L"runasuser"));
    bRename = !lstrcmpiW(szVerb, L"rename");
    bKeepOpen = bRename || !lstrcmpiW(szVerb, L"taskbarpin") || !lstrcmpiW(szVerb, L"taskbarunpin") || !lstrcmpiW(szVerb, L"copy");
    if (!bKeepOpen)
        pHost->MenuHide();

    Info.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
    if (GetKeyState(VK_SHIFT) < 0)
        Info.fMask |= CMIC_MASK_SHIFT_DOWN;
    if (GetKeyState(VK_CONTROL) < 0)
        Info.fMask |= CMIC_MASK_CONTROL_DOWN;
    Info.hwnd = hwnd;
    Info.lpVerb = MAKEINTRESOURCEA(uCommand);
    Info.lpVerbW = MAKEINTRESOURCEW(uCommand);
    Info.nShow = SW_SHOWNORMAL;
    Info.ptInvoke = ptScreen;
    if (bRename)
        hr = StartMenuRename(hwnd, pParent, pidlChild, ItemPath);
    else if (!lstrcmpiW(szVerb, L"opencontaining"))
        hr = SHOpenFolderAndSelectItems(pidl, 0, NULL, 0);
    else
        hr = pContextMenu->InvokeCommand((LPCMINVOKECOMMANDINFO)&Info);
    if (bLaunch && SUCCEEDED(hr))
        StartMenu2_TrackLaunch(ItemPath);
    pHost->MenuRefresh();
}

BOOL
CStartItemMenu::HandleMessage(UINT uMsg, WPARAM wParam, LPARAM lParam, LRESULT *pResult)
{
    *pResult = 0;
    if (m_ContextMenu3)
        return SUCCEEDED(m_ContextMenu3->HandleMenuMsg2(uMsg, wParam, lParam, pResult));
    return m_ContextMenu2 && SUCCEEDED(m_ContextMenu2->HandleMenuMsg(uMsg, wParam, lParam));
}
