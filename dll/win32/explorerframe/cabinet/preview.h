/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     File preview, in the preview pane and in the quick look window
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *              Copyright 2026 LiberNT
 */

#pragma once

#define CABINET_QUICK_LOOK_CLASS L"CabinetQuickLook"

BOOL Cabinet_IsImageFile(PCWSTR path);

class CCabinetPreview
{
public:
    CCabinetPreview();
    ~CCabinetPreview();

    BOOL Create(HWND parent, HINSTANCE instance);
    void SetFont(HFONT font);
    void Place(const RECT *area, int margin, BOOL visible);
    void Clear();
    void ShowMessage(PCWSTR text);
    BOOL Load(IShellItem *item, PCIDLIST_ABSOLUTE pidl, PCWSTR none);
    BOOL Shows(PCIDLIST_ABSOLUTE pidl) const { return m_Pidl && pidl && ILIsEqual(m_Pidl, pidl); }
    BOOL Cancel();
    BOOL Owns(HWND window) const;

private:
    void Select(HWND window);
    void Unload();
    void SetBitmap(HBITMAP bitmap);
    BOOL LoadHandler(IShellItem *item, PCWSTR path);
    BOOL StartHandler(IPreviewHandler *handler, IShellItem *item, PCWSTR path);
    BOOL LoadImageFile(PCWSTR path);
    BOOL LoadThumbnail(IShellItem *item);
    BOOL LoadTextFile(PCWSTR path);
    SIZE ContentSize() const;

    HWND m_Host;
    HWND m_Text;
    HWND m_Image;
    HWND m_Label;
    HWND m_Current;
    RECT m_Content;
    BOOL m_Visible;
    BOOL m_Loading;
    BOOL m_Cancelled;
    IPreviewHandler *m_Handler;
    HBITMAP m_Bitmap;
    PIDLIST_ABSOLUTE m_Pidl;
};

class CCabinetQuickLook
{
public:
    CCabinetQuickLook();
    ~CCabinetQuickLook();

    BOOL Create(HWND owner, HINSTANCE instance, HFONT font, UINT reload);
    void Close();
    void SetTitle(PCWSTR title);
    void SetFont(HFONT font);
    void Reveal();
    BOOL IsOpen() const { return m_hwnd != NULL; }
    BOOL Contains(HWND window) const { return m_hwnd && (window == m_hwnd || IsChild(m_hwnd, window)); }
    HWND Hwnd() const { return m_hwnd; }
    CCabinetPreview &Preview() { return m_Preview; }

private:
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT OnMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void Place();
    void Reload();

    HWND m_hwnd;
    HWND m_Owner;
    UINT m_ReloadMessage;
    BOOL m_Moving;
    SIZE m_LoadedSize;
    CCabinetPreview m_Preview;
};
