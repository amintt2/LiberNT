/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     File preview, in the preview pane and in the quick look window
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 *              Copyright 2026 LiberNT
 */

#include "cabinet.h"
#include "zonemark.h"
#include <wincodec.h>

#define PREVIEW_MARGIN 10
#define PREVIEW_MIN_SIZE 64
#define QUICK_LOOK_WIDTH 760
#define QUICK_LOOK_HEIGHT 560

BOOL
Cabinet_IsImageFile(PCWSTR path)
{
    PERCEIVED type = PERCEIVED_TYPE_UNSPECIFIED;
    PERCEIVEDFLAG flags = 0;
    PCWSTR extension = path ? PathFindExtensionW(path) : NULL;

    return extension && extension[0] && SUCCEEDED(AssocGetPerceivedType(extension, &type, &flags, NULL)) &&
           type == PERCEIVED_TYPE_IMAGE;
}

static HBITMAP
CreateImageBitmap(PCWSTR path, UINT maxWidth, UINT maxHeight, COLORREF back)
{
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    UINT width = 0, height = 0;
    HBITMAP bitmap = NULL, result = NULL;

    if (!path || !maxWidth || !maxHeight ||
        FAILED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARG(IWICImagingFactory, &factory))))
        return NULL;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                     &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&width, &height)) && width && height)
    {
        if (width > maxWidth)
        {
            height = max(1u, (UINT)((ULONGLONG)height * maxWidth / width));
            width = maxWidth;
        }
        if (height > maxHeight)
        {
            width = max(1u, (UINT)((ULONGLONG)width * maxHeight / height));
            height = maxHeight;
        }
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame, width, height, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
            SUCCEEDED(converter->Initialize(scaler, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0,
                                            WICBitmapPaletteTypeCustom)))
        {
            BITMAPINFO info = { { sizeof(BITMAPINFOHEADER) } };
            BYTE *bits = NULL;
            info.bmiHeader.biWidth = (LONG)width;
            info.bmiHeader.biHeight = -(LONG)height;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            bitmap = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
            if (bitmap && SUCCEEDED(converter->CopyPixels(NULL, width * 4, width * height * 4, bits)))
            {
                for (UINT i = 0; i < width * height; i++)
                {
                    BYTE *pixel = bits + i * 4;
                    UINT inverse = 255 - pixel[3];
                    pixel[0] = (BYTE)(pixel[0] + GetBValue(back) * inverse / 255);
                    pixel[1] = (BYTE)(pixel[1] + GetGValue(back) * inverse / 255);
                    pixel[2] = (BYTE)(pixel[2] + GetRValue(back) * inverse / 255);
                    pixel[3] = 255;
                }
                result = bitmap;
                bitmap = NULL;
            }
        }
    }
    if (bitmap)
        DeleteObject(bitmap);
    if (converter)
        converter->Release();
    if (scaler)
        scaler->Release();
    if (frame)
        frame->Release();
    if (decoder)
        decoder->Release();
    factory->Release();
    return result;
}

static BOOL
IsFromInternet(PCWSTR path)
{
    WCHAR stream[MAX_PATH + _countof(ZONE_MARK_STREAM)];
    char mark[ZONE_MARK_MAX_SIZE];
    DWORD read = 0, error;
    HANDLE file;
    BOOL remote;

    if (FAILED(StringCchPrintfW(stream, _countof(stream), L"%s%s", path, ZONE_MARK_STREAM)))
        return TRUE;
    file = CreateFileW(stream, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
    {
        error = GetLastError();
        return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND && error != ERROR_INVALID_NAME &&
               error != ERROR_INVALID_PARAMETER && error != ERROR_NOT_SUPPORTED;
    }
    remote = !ReadFile(file, mark, sizeof(mark), &read, NULL) || ZoneMarkIsRemote(mark, read);
    CloseHandle(file);
    return remote;
}

CCabinetPreview::CCabinetPreview()
    : m_Host(NULL),
    m_Text(NULL),
    m_Image(NULL),
    m_Label(NULL),
    m_Current(NULL),
    m_Visible(FALSE),
    m_Loading(FALSE),
    m_Cancelled(FALSE),
    m_Handler(NULL),
    m_Bitmap(NULL),
    m_Pidl(NULL)
{
    SetRectEmpty(&m_Content);
}

CCabinetPreview::~CCabinetPreview()
{
    m_Loading = FALSE;
    Clear();
}

BOOL
CCabinetPreview::Create(HWND parent, HINSTANCE instance)
{
    m_Host = CreateWindowExW(0, WC_STATICW, NULL, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0, parent,
                             NULL, instance, NULL);
    m_Text = CreateWindowExW(0, WC_EDITW, L"", WS_CHILD | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,
                             0, 0, 0, parent, NULL, instance, NULL);
    m_Image = CreateWindowExW(0, WC_STATICW, NULL, WS_CHILD | SS_BITMAP | SS_CENTERIMAGE, 0, 0, 0, 0, parent, NULL,
                              instance, NULL);
    m_Label = CreateWindowExW(0, WC_STATICW, NULL, WS_CHILD | SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX, 0, 0, 0, 0,
                              parent, NULL, instance, NULL);
    m_Current = NULL;
    return m_Host && m_Text && m_Image && m_Label;
}

void
CCabinetPreview::SetFont(HFONT font)
{
    SendMessageW(m_Text, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(m_Label, WM_SETFONT, (WPARAM)font, TRUE);
}

void
CCabinetPreview::Place(const RECT *area, int margin, BOOL visible)
{
    HWND content[] = { m_Text, m_Image, m_Label };

    m_Visible = visible;
    if (visible)
    {
        m_Content = *area;
        InflateRect(&m_Content, -margin, -margin);
        MoveWindow(m_Host, area->left, area->top, area->right - area->left, area->bottom - area->top, TRUE);
        for (UINT i = 0; i < _countof(content); i++)
            MoveWindow(content[i], m_Content.left, m_Content.top, max(0, (int)(m_Content.right - m_Content.left)),
                       max(0, (int)(m_Content.bottom - m_Content.top)), TRUE);
        if (m_Handler)
        {
            RECT client;
            GetClientRect(m_Host, &client);
            m_Handler->SetRect(&client);
        }
    }
    if (m_Current)
        ShowWindow(m_Current, visible ? SW_SHOWNA : SW_HIDE);
}

BOOL
CCabinetPreview::Owns(HWND window) const
{
    return window && (window == m_Host || window == m_Text || window == m_Image || window == m_Label);
}

void
CCabinetPreview::Select(HWND window)
{
    if (m_Current && m_Current != window)
        ShowWindow(m_Current, SW_HIDE);
    m_Current = window;
    if (window)
        ShowWindow(window, m_Visible ? SW_SHOWNA : SW_HIDE);
}

void
CCabinetPreview::Unload()
{
    IPreviewHandler *handler = m_Handler;

    m_Handler = NULL;
    if (handler)
    {
        handler->Unload();
        handler->Release();
    }
}

/* A call to a handler in another process lets this thread handle messages */
BOOL
CCabinetPreview::Cancel()
{
    if (m_Loading)
        m_Cancelled = TRUE;
    return m_Loading;
}

void
CCabinetPreview::Clear()
{
    PIDLIST_ABSOLUTE pidl = m_Pidl;

    if (Cancel())
        return;
    m_Pidl = NULL;
    if (pidl)
        ILFree(pidl);
    Select(NULL);
    Unload();
    if (m_Text)
        SetWindowTextW(m_Text, L"");
    SetBitmap(NULL);
}

void
CCabinetPreview::SetBitmap(HBITMAP bitmap)
{
    HBITMAP old = m_Image ? (HBITMAP)SendMessageW(m_Image, STM_SETIMAGE, IMAGE_BITMAP, (LPARAM)bitmap) : NULL;

    if (old && old != bitmap)
        DeleteObject(old);
    if (m_Bitmap && m_Bitmap != bitmap && m_Bitmap != old)
        DeleteObject(m_Bitmap);
    m_Bitmap = bitmap;
    if (bitmap)
        Select(m_Image);
}

void
CCabinetPreview::ShowMessage(PCWSTR text)
{
    SetWindowTextW(m_Label, text);
    Select(m_Label);
}

SIZE
CCabinetPreview::ContentSize() const
{
    SIZE size = { max(m_Content.right - m_Content.left, (LONG)PREVIEW_MIN_SIZE),
                  max(m_Content.bottom - m_Content.top, (LONG)PREVIEW_MIN_SIZE) };

    return size;
}

BOOL
CCabinetPreview::StartHandler(IPreviewHandler *handler, IShellItem *item, PCWSTR path)
{
    IInitializeWithStream *withStream = NULL;
    IInitializeWithItem *withItem = NULL;
    IInitializeWithFile *withFile = NULL;
    HRESULT hr = E_NOINTERFACE;
    RECT client;

    if (SUCCEEDED(handler->QueryInterface(IID_PPV_ARG(IInitializeWithStream, &withStream))))
    {
        IStream *stream = NULL;
        hr = SHCreateStreamOnFileEx(path, STGM_READ | STGM_SHARE_DENY_NONE, 0, FALSE, NULL, &stream);
        if (SUCCEEDED(hr))
        {
            hr = withStream->Initialize(stream, STGM_READ);
            stream->Release();
        }
        withStream->Release();
    }
    else if (SUCCEEDED(handler->QueryInterface(IID_PPV_ARG(IInitializeWithItem, &withItem))))
    {
        hr = withItem->Initialize(item, STGM_READ);
        withItem->Release();
    }
    else if (SUCCEEDED(handler->QueryInterface(IID_PPV_ARG(IInitializeWithFile, &withFile))))
    {
        hr = withFile->Initialize(path, STGM_READ);
        withFile->Release();
    }
    if (FAILED(hr) || m_Cancelled)
        return FALSE;
    Select(m_Host);
    GetClientRect(m_Host, &client);
    if (SUCCEEDED(handler->SetWindow(m_Host, &client)) && !m_Cancelled && SUCCEEDED(handler->DoPreview()) &&
        !m_Cancelled)
        return TRUE;
    handler->Unload();
    Select(NULL);
    return FALSE;
}

BOOL
CCabinetPreview::LoadHandler(IShellItem *item, PCWSTR path)
{
    WCHAR text[64];
    DWORD length = _countof(text);
    CLSID clsid;
    IPreviewHandler *handler = NULL;
    PCWSTR extension = PathFindExtensionW(path);

    if (!extension[0] ||
        FAILED(AssocQueryStringW(ASSOCF_INIT_DEFAULTTOSTAR, ASSOCSTR_SHELLEXTENSION, extension,
                                 L"{8895b1c6-b41f-4c1c-a562-0d564250836f}", text, &length)) ||
        FAILED(CLSIDFromString(text, &clsid)) ||
        FAILED(CoCreateInstance(clsid, NULL, CLSCTX_LOCAL_SERVER, IID_PPV_ARG(IPreviewHandler, &handler))))
        return FALSE;
    if (!m_Cancelled && StartHandler(handler, item, path))
    {
        m_Handler = handler;
        return TRUE;
    }
    handler->Release();
    return FALSE;
}

BOOL
CCabinetPreview::LoadThumbnail(IShellItem *item)
{
    IShellItemImageFactory *factory = NULL;
    HBITMAP bitmap = NULL;
    HRESULT hr;

    if (FAILED(item->QueryInterface(IID_PPV_ARG(IShellItemImageFactory, &factory))))
        return FALSE;
    hr = factory->GetImage(ContentSize(), SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &bitmap);
    factory->Release();
    if (FAILED(hr) || !bitmap)
        return FALSE;
    SetBitmap(bitmap);
    return TRUE;
}

BOOL
CCabinetPreview::LoadImageFile(PCWSTR path)
{
    SIZE size = ContentSize();
    HBITMAP bitmap;

    if (!Cabinet_IsImageFile(path))
        return FALSE;
    bitmap = CreateImageBitmap(path, (UINT)size.cx, (UINT)size.cy, GetSysColor(COLOR_WINDOW));
    if (!bitmap)
        return FALSE;
    SetBitmap(bitmap);
    return TRUE;
}

BOOL
CCabinetPreview::LoadTextFile(PCWSTR path)
{
    PERCEIVED type = PERCEIVED_TYPE_UNSPECIFIED;
    PERCEIVEDFLAG flags = 0;
    HANDLE file;
    BYTE *data;
    DWORD read = 0;
    PWSTR text = NULL, lines;
    int count = 0, offset = 0, out = 0;
    UINT codePage = CP_UTF8;
    PCWSTR extension = path ? PathFindExtensionW(path) : NULL;

    if (!extension || !extension[0] || FAILED(AssocGetPerceivedType(extension, &type, &flags, NULL)) ||
        type != PERCEIVED_TYPE_TEXT)
        return FALSE;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return FALSE;
    data = (BYTE *)HeapAlloc(GetProcessHeap(), 0, 65536);
    if (!data || !ReadFile(file, data, 65536, &read, NULL))
    {
        CloseHandle(file);
        if (data)
            HeapFree(GetProcessHeap(), 0, data);
        return FALSE;
    }
    CloseHandle(file);
    if (read >= 2 && data[0] == 0xFF && data[1] == 0xFE)
    {
        count = (int)(read - 2) / (int)sizeof(WCHAR);
        text = (PWSTR)HeapAlloc(GetProcessHeap(), 0, (count + 1) * sizeof(WCHAR));
        if (text)
        {
            CopyMemory(text, data + 2, count * sizeof(WCHAR));
            text[count] = UNICODE_NULL;
        }
    }
    else
    {
        if (read >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF)
            offset = 3;
        else if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (LPCCH)data, (int)read, NULL, 0))
            codePage = CP_ACP;
        count = MultiByteToWideChar(codePage, 0, (LPCCH)data + offset, (int)read - offset, NULL, 0);
        text = (PWSTR)HeapAlloc(GetProcessHeap(), 0, (count + 1) * sizeof(WCHAR));
        if (text)
        {
            MultiByteToWideChar(codePage, 0, (LPCCH)data + offset, (int)read - offset, text, count);
            text[count] = UNICODE_NULL;
        }
    }
    HeapFree(GetProcessHeap(), 0, data);
    if (!text)
        return FALSE;
    lines = (PWSTR)HeapAlloc(GetProcessHeap(), 0, (count * 2 + 1) * sizeof(WCHAR));
    if (!lines)
    {
        HeapFree(GetProcessHeap(), 0, text);
        return FALSE;
    }
    for (int i = 0; i < count && text[i]; i++)
    {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r'))
            lines[out++] = L'\r';
        lines[out++] = text[i];
    }
    lines[out] = UNICODE_NULL;
    HeapFree(GetProcessHeap(), 0, text);
    SetWindowTextW(m_Text, lines);
    HeapFree(GetProcessHeap(), 0, lines);
    Select(m_Text);
    return TRUE;
}

/* Only the built-in readers see a file from the Internet: no code that a program registered runs on it */
BOOL
CCabinetPreview::Load(IShellItem *item, PCIDLIST_ABSOLUTE pidl, PCWSTR none)
{
    SFGAOF attributes = 0;
    PWSTR path = NULL;
    BOOL shown = FALSE;

    if (Cancel())
        return FALSE;
    Clear();
    m_Pidl = ILClone(pidl);
    m_Cancelled = FALSE;
    m_Loading = TRUE;
    item->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &attributes);
    if ((!(attributes & SFGAO_FOLDER) || (attributes & SFGAO_STREAM)) &&
        SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path)
    {
        BOOL trusted = !IsFromInternet(path);

        shown = (trusted && LoadHandler(item, path)) || (!m_Cancelled && LoadImageFile(path)) ||
                (!m_Cancelled && trusted && LoadThumbnail(item)) || (!m_Cancelled && LoadTextFile(path));
    }
    CoTaskMemFree(path);
    m_Loading = FALSE;
    if (m_Cancelled)
    {
        m_Cancelled = FALSE;
        Clear();
        return FALSE;
    }
    if (!shown)
        ShowMessage(none);
    return TRUE;
}

CCabinetQuickLook::CCabinetQuickLook()
    : m_hwnd(NULL),
    m_Owner(NULL),
    m_ReloadMessage(0),
    m_Moving(FALSE)
{
    m_LoadedSize.cx = 0;
    m_LoadedSize.cy = 0;
}

CCabinetQuickLook::~CCabinetQuickLook()
{
    Close();
}

BOOL
CCabinetQuickLook::Create(HWND owner, HINSTANCE instance, HFONT font, UINT reload)
{
    WNDCLASSEXW wc = { sizeof(wc) };
    MONITORINFO monitor = { sizeof(monitor) };
    UINT dpi = GetDpiForWindow(owner);
    RECT window;
    int width, height, left, top;

    if (m_hwnd)
        return TRUE;
    if (!GetClassInfoExW(instance, CABINET_QUICK_LOOK_CLASS, &wc))
    {
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WindowProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = CABINET_QUICK_LOOK_CLASS;
        if (!RegisterClassExW(&wc))
            return FALSE;
    }
    if (!GetWindowRect(owner, &window) ||
        !GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
        return FALSE;
    width = min(MulDiv(QUICK_LOOK_WIDTH, dpi, 96), (int)(monitor.rcWork.right - monitor.rcWork.left));
    height = min(MulDiv(QUICK_LOOK_HEIGHT, dpi, 96), (int)(monitor.rcWork.bottom - monitor.rcWork.top));
    left = (window.left + window.right - width) / 2;
    top = (window.top + window.bottom - height) / 2;
    left = max((int)monitor.rcWork.left, min(left, (int)monitor.rcWork.right - width));
    top = max((int)monitor.rcWork.top, min(top, (int)monitor.rcWork.bottom - height));
    m_Owner = owner;
    m_ReloadMessage = reload;
    if (!CreateWindowExW(0, CABINET_QUICK_LOOK_CLASS, NULL, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME |
                         WS_CLIPCHILDREN, left, top, width, height, owner, NULL, instance, this))
        return FALSE;
    if (!m_Preview.Create(m_hwnd, instance))
    {
        Close();
        return FALSE;
    }
    m_Preview.SetFont(font);
    Place();
    GetClientRect(m_hwnd, &window);
    m_LoadedSize.cx = window.right;
    m_LoadedSize.cy = window.bottom;
    return TRUE;
}

void
CCabinetQuickLook::Close()
{
    if (m_hwnd)
        DestroyWindow(m_hwnd);
}

void
CCabinetQuickLook::SetTitle(PCWSTR title)
{
    if (m_hwnd)
        SetWindowTextW(m_hwnd, title);
}

void
CCabinetQuickLook::SetFont(HFONT font)
{
    if (m_hwnd)
        m_Preview.SetFont(font);
}

void
CCabinetQuickLook::Reveal()
{
    if (m_hwnd && !IsWindowVisible(m_hwnd))
        ShowWindow(m_hwnd, SW_SHOWNOACTIVATE);
}

void
CCabinetQuickLook::Place()
{
    RECT client;

    GetClientRect(m_hwnd, &client);
    m_Preview.Place(&client, MulDiv(PREVIEW_MARGIN, GetDpiForWindow(m_hwnd), 96), TRUE);
}

void
CCabinetQuickLook::Reload()
{
    RECT client;

    GetClientRect(m_hwnd, &client);
    if (client.right == m_LoadedSize.cx && client.bottom == m_LoadedSize.cy)
        return;
    m_LoadedSize.cx = client.right;
    m_LoadedSize.cy = client.bottom;
    m_Preview.Clear();
    PostMessageW(m_Owner, m_ReloadMessage, 0, 0);
}

LRESULT CALLBACK
CCabinetQuickLook::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    CCabinetQuickLook *self = (CCabinetQuickLook *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    if (msg == WM_NCCREATE)
    {
        self = (CCabinetQuickLook *)((CREATESTRUCTW *)lParam)->lpCreateParams;
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    }
    return self ? self->OnMessage(msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT
CCabinetQuickLook::OnMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    HWND hwnd = m_hwnd;

    switch (msg)
    {
        case WM_ENTERSIZEMOVE:
            m_Moving = TRUE;
            break;
        case WM_EXITSIZEMOVE:
            m_Moving = FALSE;
            Reload();
            break;
        case WM_SIZE:
            Place();
            if (!m_Moving && IsWindowVisible(hwnd))
                Reload();
            return 0;
        case WM_DPICHANGED:
        {
            const RECT *rc = (const RECT *)lParam;
            SetWindowPos(hwnd, NULL, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            SetTextColor((HDC)wParam, GetSysColor(COLOR_WINDOWTEXT));
            SetBkMode((HDC)wParam, TRANSPARENT);
            return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
        case WM_DESTROY:
            m_Preview.Clear();
            break;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            m_hwnd = NULL;
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
