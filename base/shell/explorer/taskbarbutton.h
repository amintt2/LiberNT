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
    BOOL m_Pressed;
    BOOL m_FrameStarted;
    HFONT m_Font;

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

    VOID PaintPill(HDC hdc, const RECT *prc, BOOL Pushed, BOOL Light)
    {
        COLORREF Ink = Light ? RGB(93, 93, 93) : RGB(207, 207, 207);
        INT Size = ShellScaleForDpi(16), Height = ShellScaleForDpi(32), Edge = ShellScaleForDpi(1);
        RECT rcPill = { ShellScaleForDpi(3), (prc->bottom - Height) / 2, prc->right - ShellScaleForDpi(3), 0 }, rcText;
        WCHAR Text[64] = L"";

        rcPill.bottom = rcPill.top + Height;
        ShellBlendRoundRect(hdc, &rcPill, Height / 2.0f, Light ? RGB(0, 0, 0) : RGB(255, 255, 255), 15);
        rcText = rcPill;
        InflateRect(&rcPill, -Edge, -Edge);
        ShellBlendRoundRect(hdc, &rcPill, (Height - 2 * Edge) / 2.0f, RGB(255, 255, 255),
                            Light ? (Pushed ? 77 : m_Hot ? 128 : 179) : (Pushed ? 0 : m_Hot ? 15 : 6));
        LoadGlyph(Ink, Size);
        rcText.left += ShellScaleForDpi(13);
        if (m_Glyph)
            DrawIconEx(hdc, rcText.left, (prc->bottom - Size) / 2, m_Glyph, Size, Size, 0, NULL, DI_NORMAL);
        rcText.left += Size + ShellScaleForDpi(8);
        rcText.right -= ShellScaleForDpi(8);
        GetWindowTextW(Text, _countof(Text));
        HGDIOBJ OldFont = SelectObject(hdc, m_Font);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, Ink);
        DrawTextW(hdc, Text, -1, &rcText, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(hdc, OldFont);
    }

    static VOID Paint(HWND hWnd, HDC hdc, const RECT *prc, PVOID pContext)
    {
        CTaskbarButton *pThis = (CTaskbarButton *)pContext;
        BOOL Pushed = (pThis->SendMessageW(BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
        INT Plate = ShellScaleForDpi(40), Size = ShellScaleForDpi(pThis->m_GlyphSize);
        COLORREF Material = 0;
        RECT rcPlate;

        ShellGetTaskbarMaterial(&Material);
        if (prc->right > ShellScaleForDpi(60))
        {
            pThis->PaintPill(hdc, prc, Pushed, ShellColorIsLight(Material));
            if (::GetFocus() == hWnd)
                DrawFocusRect(hdc, prc);
            return;
        }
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

    LRESULT OnMouseActivate(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        return MA_NOACTIVATE;
    }

    LRESULT OnLButtonDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        SetCapture();
        m_Pressed = TRUE;
        SendMessageW(BM_SETSTATE, TRUE, 0);
        return 0;
    }

    LRESULT OnLButtonUp(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        BOOL Pressed = m_Pressed;
        RECT rc;

        GetClientRect(&rc);
        ReleaseCapture();
        if (Pressed && PtInRect(&rc, pt))
            GetParent().SendMessageW(WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)m_hWnd);
        return 0;
    }

    LRESULT OnCaptureChanged(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        if (m_Pressed)
        {
            m_Pressed = FALSE;
            SendMessageW(BM_SETSTATE, FALSE, 0);
        }
        return 0;
    }

    LRESULT OnKeyDown(UINT uMsg, WPARAM wParam, LPARAM lParam, BOOL& bHandled)
    {
        /* The character of the key comes first: it would close a menu that the click opens */
        if (wParam == VK_RETURN)
            GetParent().PostMessageW(WM_COMMAND, MAKEWPARAM(0, BN_CLICKED), (LPARAM)m_hWnd);
        else if (wParam == VK_SPACE || !GetParent().SendMessageW(uMsg, wParam, lParam))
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
          m_Pressed(FALSE), m_FrameStarted(FALSE), m_Font(NULL)
    {
    }

    ~CTaskbarButton()
    {
        if (m_Glyph)
            DestroyIcon(m_Glyph);
        if (m_Font)
            DeleteObject(m_Font);
        if (m_FrameStarted)
            ShellFrame::Shutdown();
    }

    INT PillWidth()
    {
        WCHAR Text[64] = L"";
        SIZE Size = { 0 };
        HDC hdc = GetDC();

        if (hdc)
        {
            HGDIOBJ OldFont = SelectObject(hdc, m_Font);

            GetTextExtentPoint32W(hdc, Text, GetWindowTextW(Text, _countof(Text)), &Size);
            SelectObject(hdc, OldFont);
            ReleaseDC(hdc);
        }
        return max(ShellScaleForDpi(106), Size.cx + ShellScaleForDpi(57));
    }

    HWND Create(HWND hwndParent, PCWSTR Text)
    {
        NONCLIENTMETRICSW Metrics = { sizeof(Metrics) };

        if (!m_Font && SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(Metrics), &Metrics, 0))
        {
            Metrics.lfMessageFont.lfHeight = -ShellScaleForDpi(12);
            m_Font = CreateFontIndirectW(&Metrics.lfMessageFont);
        }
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
        MESSAGE_HANDLER(WM_MOUSEACTIVATE, OnMouseActivate)
        MESSAGE_HANDLER(WM_LBUTTONDOWN, OnLButtonDown)
        MESSAGE_HANDLER(WM_LBUTTONDBLCLK, OnLButtonDown)
        MESSAGE_HANDLER(WM_LBUTTONUP, OnLButtonUp)
        MESSAGE_HANDLER(WM_CAPTURECHANGED, OnCaptureChanged)
        MESSAGE_HANDLER(WM_KEYDOWN, OnKeyDown)
        MESSAGE_HANDLER(BM_SETSTATE, OnRedraw)
        MESSAGE_HANDLER(WM_SETFOCUS, OnRedraw)
        MESSAGE_HANDLER(WM_KILLFOCUS, OnRedraw)
    END_MSG_MAP()
};
