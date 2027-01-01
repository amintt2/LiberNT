/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The Start panel of the default design
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include "startlayout.h"

#define START_PANEL_CLASS L"StartMenuPanel"

HRESULT StartPanel_Popup(ITrayWindow *Tray, HWND hwndTray, HWND hwndTaskbar, const RECT *prcStartBtn, UINT uPosition,
                         BOOL bFromClick);
BOOL StartPanel_IsVisible(VOID);
VOID StartPanel_Warm(VOID);
VOID StartPanel_Refresh(VOID);
VOID StartPanel_Hide(VOID);
VOID StartPanel_Dismiss(VOID);
VOID StartPanel_Destroy(VOID);

/* What the accessible object of the panel reads from it. Items are numbered from 0 */
class CStartPanelView
{
public:
    virtual UINT ViewTitle() { return IDS_START; }
    virtual UINT ViewPrompt() { return IDS_SP_SEARCH; }
    virtual HWND ViewWindow() = 0;
    virtual HWND ViewSearch() = 0;
    virtual UINT ViewCount() = 0;
    virtual const START_ITEM *ViewItem(UINT Index) = 0;
    virtual CStringW ViewName(UINT Index) = 0;
    virtual CStringW ViewDetail(UINT Index) = 0;
    virtual BOOL ViewRect(UINT Index, RECT *Screen) = 0;
    virtual INT ViewFocus() = 0;
    virtual INT ViewSelection() = 0;
    virtual INT ViewHit(POINT Screen) = 0;
    virtual VOID ViewInvoke(UINT Index) = 0;
};

CStartPanelView *StartPanel_View(HWND hwnd);
LRESULT StartPanel_Accessible(HWND hwnd, WPARAM wParam);
