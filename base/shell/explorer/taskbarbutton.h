/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A button with a glyph that belongs to the task buttons
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <shellframe.h>
#undef SubclassWindow

class CTaskbarButton :
    public CWindowImpl<CTaskbarButton, CWindow, CControlWinTraits>
{
    PCWSTR m_GlyphName;
    INT m_GlyphSize;
    INT m_IconSize;
    HICON m_Glyph;
    COLORREF m_Ink;
    BOOL m_Hot;
    BOOL m_FrameStarted;

    VOID LoadGlyph(COLORREF Ink, INT Size)
    {
        if (m_Glyph && Ink == m_Ink && Size == m_IconSize)
            return;
        if (m_Glyph)
            DestroyIcon(m_Glyph);
        m_Ink = Ink;
        m_IconSize = Size;
        m_Glyph = ShellFrame::CreateGlyphIcon(m_GlyphName, Size, Ink);
    }

    static VOID Paint(HWND hWnd, HDC hdc, const RECT *prc, PVOID pContext)
    {
        CTaskbarButton *pThis = (CTaskbarButton *)pContext;
        BOOL Pushed = (pThis->SendMessageW(BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
        INT Plate = ShellScaleForDpi(40), Size = ShellScaleForDpi(pThis->m_GlyphSize);
        COLORREF Material = 0;
        RECT rcPlate;

        ShellGetTaskbarMaterial(&Material);
        rcPlate.left = (prc->right - Plate) / 2;
        rcPlate.top = (prc->bottom - Plate) / 2;
        rcPlate.right = rcPlate.left + Plate;
        rcPlate.bottom = rcPlate.top + Plate;
        if (Pushed || pThis->m_Hot)
            ShellDrawTrayPill(hdc, &rcPlate, Pushed ? TRAY_PILL_PRESSED : TRAY_PILL_HOT);
        pThis->LoadGlyph(ShellColorIsLight(Material) ? RGB(0, 0, 0) : RGB(255, 255, 255), Size);
        if (pThis->m_Glyph)
            DrawIconEx(hdc, (prc->right - Size) / 2, (prc->bottom - Size) / 2, pThis->m_Glyph, Size, Size, 0, NULL, DI_NORMAL);
        if (::GetFocus() == hWnd)
            DrawFocusRect(hdc, &rcPlate);
    }

    LRESULT OnPaint(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        PAINTSTRUCT ps;
        HDC hdc = wParam ? (HDC)wParam : BeginPaint(&ps);

        if (hdc)
            TrayPaintBuffered(m_hWnd, hdc, Paint, this);
        if (!wParam)
            EndPaint(&ps);
        return 0;
    }

    LRESULT OnEraseBackground(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        return TRUE;
    }

    LRESULT OnMouseMove(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        if (!m_Hot)
        {
            TRACKMOUSEEVENT Track = { sizeof(Track), TME_LEAVE, m_hWnd, 0 };

            m_Hot = TrackMouseEvent(&Track);
            Invalidate(FALSE);
        }
        bHandled = FALSE;
        return 0;
    }

    LRESULT OnMouseLeave(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        m_Hot = FALSE;
        Invalidate(FALSE);
        bHandled = FALSE;
        return 0;
    }

    LRESULT OnRedraw(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        LRESULT Result = DefWindowProc(uMsg, wParam, lParam);

        Invalidate(FALSE);
        return Result;
    }

public:
    CTaskbarButton(PCWSTR GlyphName, INT GlyphSize)
        : m_GlyphName(GlyphName), m_GlyphSize(GlyphSize), m_IconSize(0), m_Glyph(NULL), m_Ink(0), m_Hot(FALSE),
          m_FrameStarted(FALSE)
    {
    }

    ~CTaskbarButton()
    {
        if (m_Glyph)
            DestroyIcon(m_Glyph);
        if (m_FrameStarted)
            ShellFrame::Shutdown();
    }

    HWND Create(HWND hwndParent, PCWSTR Text)
    {
        if (!m_FrameStarted)
            m_FrameStarted = ShellFrame::Startup();
        HWND hwndButton = CreateWindowExW(0, L"Button", Text, WS_CHILD | WS_CLIPSIBLINGS | WS_TABSTOP | BS_OWNERDRAW,
                                          0, 0, 0, 0, hwndParent, NULL, hExplorerInstance, NULL);

        if (hwndButton && !SubclassWindow(hwndButton))
        {
            ::DestroyWindow(hwndButton);
            hwndButton = NULL;
        }
        return hwndButton;
    }

    BEGIN_MSG_MAP(CTaskbarButton)
        MESSAGE_HANDLER(WM_PAINT, OnPaint)
        MESSAGE_HANDLER(WM_PRINTCLIENT, OnPaint)
        MESSAGE_HANDLER(WM_ERASEBKGND, OnEraseBackground)
        MESSAGE_HANDLER(WM_MOUSEMOVE, OnMouseMove)
        MESSAGE_HANDLER(WM_MOUSELEAVE, OnMouseLeave)
        MESSAGE_HANDLER(BM_SETSTATE, OnRedraw)
        MESSAGE_HANDLER(WM_SETFOCUS, OnRedraw)
        MESSAGE_HANDLER(WM_KILLFOCUS, OnRedraw)
    END_MSG_MAP()
};
