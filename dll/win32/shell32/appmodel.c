/*
 * PROJECT:     ReactOS Shell
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Modern shell compatibility entry points
 * COPYRIGHT:   Adapted from corresponding Wine shell32 and shcore implementations
 */

#include <stdarg.h>

#define COBJMACROS
#define WIN32_NO_STATUS
#define _INC_WINDOWS
#define COM_NO_WINDOWS_H

#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <wincon.h>
#include <winreg.h>
#include <winuser.h>
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <commctrl.h>

#include <wine/debug.h>

#include "shresdef.h"
#include "wine/shell32_main.h"

WINE_DEFAULT_DEBUG_CHANNEL(shell);

extern HINSTANCE shell32_hInstance;
INT WINAPI Shell_GetCachedImageIndexW(LPCWSTR szPath, INT nIndex, UINT bSimulateDoc);
BOOL SHELL32_UsesClassicIcons(VOID);
INT SHELL32_ClassicIconIndex(LPCWSTR file, INT index);

struct stock_icon
{
    WORD id;
    WORD resource;
    const WCHAR *module;
};

static const struct stock_icon stock_icons[] =
{
    { SIID_AUTOLIST, IDI_SHELL_SEARCH_DIRECTORY },
    { SIID_PRINTERNET, IDI_SHELL_NET_PRINTER },
    { SIID_SERVERSHARE, IDI_SHELL_SERVER },
    { SIID_PRINTERFAX, IDI_SHELL_FAX },
    { SIID_PRINTERFAXNET, IDI_SHELL_NET_FAX },
    { SIID_PRINTERFILE, IDI_SHELL_FILE_PRINTER },
    { SIID_STACK, IDI_SHELL_MULTIPLE_FILES },
    { SIID_MEDIASVCD, IDI_SHELL_CD },
    { SIID_STUFFEDFOLDER, IDI_SHELL_FOLDER },
    { SIID_DRIVEUNKNOWN, IDI_SHELL_DRIVE },
    { SIID_DRIVEDVD, IDI_SHELL_DVD_DRIVE },
    { SIID_MEDIADVD, IDI_SHELL_DVD_ROM },
    { SIID_MEDIADVDRAM, IDI_SHELL_DVD_RAM },
    { SIID_MEDIADVDRW, IDI_SHELL_DVDRW_ROM },
    { SIID_MEDIADVDR, IDI_SHELL_DVDR_ROM },
    { SIID_MEDIADVDROM, IDI_SHELL_DVD_ROM1 },
    { SIID_MEDIACDAUDIOPLUS, IDI_SHELL_CD_MUSIC2 },
    { SIID_MEDIACDRW, IDI_SHELL_CDRW },
    { SIID_MEDIACDR, IDI_SHELL_CDR },
    { SIID_MEDIACDBURN, IDI_SHELL_CD_POINT },
    { SIID_MEDIABLANKCD, IDI_SHELL_CD },
    { SIID_MEDIACDROM, IDI_SHELL_CD_ROM },
    { SIID_AUDIOFILES, IDI_SHELL_MUSIC_FILE },
    { SIID_IMAGEFILES, IDI_SHELL_PICTURE_FILE },
    { SIID_VIDEOFILES, IDI_SHELL_MOVIE_FILE },
    { SIID_MIXEDFILES, IDI_SHELL_FILES },
    { SIID_FOLDERBACK, IDI_SHELL_FOLDER_BACK },
    { SIID_FOLDERFRONT, IDI_SHELL_FOLDER_FRONT },
    { SIID_SHIELD, IDI_SHELL_SECURITY },
    { SIID_WARNING, 101, L"user32.dll" },
    { SIID_INFO, 104, L"user32.dll" },
    { SIID_ERROR, 103, L"user32.dll" },
    { SIID_KEY, IDI_SHELL_KEY },
    { SIID_SOFTWARE, IDI_SHELL_ADD_REM_PROGRAMS },
    { SIID_RENAME, IDI_SHELL_RENAME },
    { SIID_DELETE, IDI_SHELL_CONFIRM_DELETE },
    { SIID_MEDIAAUDIODVD, IDI_SHELL_CD_MUSIC2 },
    { SIID_MEDIAMOVIEDVD, IDI_SHELL_DVD_ROM },
    { SIID_MEDIAENHANCEDCD, IDI_SHELL_CD },
    { SIID_MEDIAENHANCEDDVD, IDI_SHELL_DVD_ROM },
    { SIID_MEDIAHDDVD, IDI_SHELL_DVD_ROM },
    { SIID_MEDIABLURAY, IDI_SHELL_DVD_ROM },
    { SIID_MEDIAVCD, IDI_SHELL_CD },
    { SIID_MEDIADVDPLUSR, IDI_SHELL_DVDR_ROM },
    { SIID_MEDIADVDPLUSRW, IDI_SHELL_DVDRW_ROM },
    { SIID_DESKTOPPC, IDI_SHELL_MY_COMPUTER },
    { SIID_MOBILEPC, IDI_SHELL_LAPTOP },
    { SIID_USERS, IDI_SHELL_USERS },
    { SIID_MEDIASMARTMEDIA, IDI_SHELL_SMART_MEDIA },
    { SIID_MEDIACOMPACTFLASH, IDI_SHELL_COMPACT_FLASH },
    { SIID_DEVICECELLPHONE, IDI_SHELL_PHONE },
    { SIID_DEVICECAMERA, IDI_SHELL_CAMERA1 },
    { SIID_DEVICEVIDEOCAMERA, IDI_SHELL_CAMCORDER },
    { SIID_DEVICEAUDIOPLAYER, IDI_SHELL_MP3_PLAYER },
    { SIID_NETWORKCONNECT, IDI_SHELL_NETWORK_CONNECTIONS },
    { SIID_INTERNET, IDI_SHELL_INTERNET_CHART },
    { SIID_ZIPFILE, 1, L"zipfldr.dll" },
    { SIID_SETTINGS, IDI_SHELL_SYSTEM_GEAR },
    { SIID_DRIVEHDDVD, IDI_SHELL_DVD_DRIVE },
    { SIID_DRIVEBD, IDI_SHELL_DVD_DRIVE },
    { SIID_MEDIAHDDVDROM, IDI_SHELL_DVD_ROM1 },
    { SIID_MEDIAHDDVDR, IDI_SHELL_DVDR_ROM },
    { SIID_MEDIAHDDVDRAM, IDI_SHELL_DVD_RAM },
    { SIID_MEDIABDROM, IDI_SHELL_DVD_ROM1 },
    { SIID_MEDIABDR, IDI_SHELL_DVDR_ROM },
    { SIID_MEDIABDRE, IDI_SHELL_DVDRW_ROM },
    { SIID_CLUSTEREDDRIVE, IDI_SHELL_TOOLS_DEFRAG },
};

static HRESULT stock_icon_location(SHSTOCKICONID siid, WCHAR *path, INT *index)
{
    WCHAR system[MAX_PATH];
    UINT i;

    if (!GetModuleFileNameW(shell32_hInstance, path, MAX_PATH))
        return HRESULT_FROM_WIN32(GetLastError());
    *index = siid < SIID_AUTOLIST ? -(siid + 1) : -IDI_SHELL_DOCUMENT;
    for (i = 0; i < ARRAYSIZE(stock_icons); i++)
    {
        if (stock_icons[i].id != siid)
            continue;
        *index = -stock_icons[i].resource;
        if (stock_icons[i].module)
        {
            if (!GetSystemDirectoryW(system, ARRAYSIZE(system)))
                return HRESULT_FROM_WIN32(GetLastError());
            if (!PathCombineW(path, system, stock_icons[i].module))
                return E_FAIL;
        }
        break;
    }
    return S_OK;
}

static HICON blend_with_highlight(HICON icon)
{
    BITMAPINFO info = { { sizeof(BITMAPINFOHEADER) } };
    COLORREF highlight = GetSysColor(COLOR_HIGHLIGHT);
    DWORD *pixels = NULL, *mask = NULL, i, count;
    HICON selected = NULL;
    BOOL alpha = FALSE;
    ICONINFO parts;
    BITMAP bitmap;
    HDC dc;

    if (!GetIconInfo(icon, &parts))
        return NULL;
    dc = CreateCompatibleDC(NULL);
    if (dc && parts.hbmColor && GetObjectW(parts.hbmColor, sizeof(bitmap), &bitmap))
    {
        count = bitmap.bmWidth * bitmap.bmHeight;
        info.bmiHeader.biWidth = bitmap.bmWidth;
        info.bmiHeader.biHeight = -bitmap.bmHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        pixels = HeapAlloc(GetProcessHeap(), 0, count * sizeof(*pixels));
        mask = HeapAlloc(GetProcessHeap(), 0, count * sizeof(*mask));
        if (pixels && mask &&
            GetDIBits(dc, parts.hbmColor, 0, bitmap.bmHeight, pixels, &info, DIB_RGB_COLORS) &&
            GetDIBits(dc, parts.hbmMask, 0, bitmap.bmHeight, mask, &info, DIB_RGB_COLORS))
        {
            for (i = 0; i < count && !alpha; i++)
                alpha = (pixels[i] >> 24) != 0;
            for (i = 0; i < count; i++)
            {
                if (alpha ? !(pixels[i] >> 24) : (mask[i] & 0xffffff) != 0)
                    continue;
                pixels[i] = (pixels[i] & 0xff000000) |
                            (((pixels[i] >> 16 & 0xff) + GetRValue(highlight)) / 2) << 16 |
                            (((pixels[i] >> 8 & 0xff) + GetGValue(highlight)) / 2) << 8 |
                            ((pixels[i] & 0xff) + GetBValue(highlight)) / 2;
            }
            if (SetDIBits(dc, parts.hbmColor, 0, bitmap.bmHeight, pixels, &info, DIB_RGB_COLORS))
                selected = CreateIconIndirect(&parts);
        }
        HeapFree(GetProcessHeap(), 0, mask);
        HeapFree(GetProcessHeap(), 0, pixels);
    }
    if (dc)
        DeleteDC(dc);
    if (parts.hbmColor)
        DeleteObject(parts.hbmColor);
    DeleteObject(parts.hbmMask);
    return selected;
}

static void replace_icon(HICON *icon, HICON copy)
{
    DestroyIcon(*icon);
    *icon = copy;
}

static HRESULT load_stock_icon(const WCHAR *path, INT index, UINT flags, HICON *result)
{
    BOOL small_icon = (flags & SHGSI_SMALLICON) != 0;
    INT width = GetSystemMetrics(small_icon ? SM_CXSMICON : SM_CXICON);
    INT height = GetSystemMetrics(small_icon ? SM_CYSMICON : SM_CYICON);
    INT list_width, list_height, classic;
    HIMAGELIST large_list, small_list, list;
    HICON icon = NULL;

    if (flags & (SHGSI_SHELLICONSIZE | SHGSI_LINKOVERLAY))
    {
        if (!Shell_GetImageLists(&large_list, &small_list))
            return E_FAIL;
        list = small_icon ? small_list : large_list;
        if (!ImageList_GetIconSize(list, &list_width, &list_height))
            return E_FAIL;
        if (flags & SHGSI_SHELLICONSIZE)
        {
            width = list_width;
            height = list_height;
        }
    }
    if (flags & SHGSI_LINKOVERLAY)
    {
        icon = SIC_LoadShortcutIcon(path, index, list);
        if (icon && (width != list_width || height != list_height))
            replace_icon(&icon, CopyImage(icon, IMAGE_ICON, width, height, 0));
    }
    else
    {
        classic = SHELL32_UsesClassicIcons() ? SHELL32_ClassicIconIndex(path, index) : 0;
        if (PrivateExtractIconsW(classic ? L"shell32.dll" : path, classic ? classic : index,
                                 width, height, &icon, NULL, 1, 0) != 1)
        {
            icon = NULL;
        }
    }
    if (icon && (flags & SHGSI_SELECTED))
        replace_icon(&icon, blend_with_highlight(icon));
    *result = icon;
    return icon ? S_OK : E_FAIL;
}

HRESULT WINAPI SHGetStockIconInfo(SHSTOCKICONID siid, UINT uFlags, SHSTOCKICONINFO *psii)
{
    HRESULT hr;

    TRACE("(%d, 0x%x, %p)\n", siid, uFlags, psii);

    if (psii == NULL || psii->cbSize != sizeof(*psii))
        return E_INVALIDARG;

    psii->hIcon = NULL;
    psii->iSysImageIndex = -1;
    psii->iIcon = -1;
    if (siid < 0 || siid >= SIID_MAX_ICONS)
        return E_INVALIDARG;

    hr = stock_icon_location(siid, psii->szPath, &psii->iIcon);
    if (SUCCEEDED(hr) && (uFlags & SHGSI_SYSICONINDEX))
    {
        psii->iSysImageIndex = Shell_GetCachedImageIndexW(psii->szPath, psii->iIcon, 0);
        if (psii->iSysImageIndex < 0)
            hr = E_FAIL;
    }
    if (SUCCEEDED(hr) && (uFlags & SHGSI_ICON))
        hr = load_stock_icon(psii->szPath, psii->iIcon, uFlags, &psii->hIcon);
    return hr;
}

HRESULT WINAPI ApplicationAssociationRegistration_Constructor(IUnknown *, REFIID, void **);

HRESULT WINAPI SHCreateAssociationRegistration(REFIID riid, void **ppv)
{
    if (!ppv) return E_INVALIDARG;
    return ApplicationAssociationRegistration_Constructor(NULL, riid, ppv);
}

struct protocol_assoc_handler
{
    IAssocHandler IAssocHandler_iface;
    LONG ref;
    WCHAR *executable;
    WCHAR *ui_name;
};

struct protocol_assoc_enumerator
{
    IEnumAssocHandlers IEnumAssocHandlers_iface;
    LONG ref;
    IAssocHandler *handler;
    BOOL consumed;
};

struct protocol_assoc_invoker
{
    IAssocHandlerInvoker IAssocHandlerInvoker_iface;
    LONG ref;
    IAssocHandler *handler;
    IDataObject *data_object;
};

static inline struct protocol_assoc_handler *impl_from_protocol_assoc_handler(IAssocHandler *iface)
{
    return CONTAINING_RECORD(iface, struct protocol_assoc_handler, IAssocHandler_iface);
}

static inline struct protocol_assoc_enumerator *impl_from_protocol_assoc_enumerator(IEnumAssocHandlers *iface)
{
    return CONTAINING_RECORD(iface, struct protocol_assoc_enumerator, IEnumAssocHandlers_iface);
}

static inline struct protocol_assoc_invoker *impl_from_protocol_assoc_invoker(IAssocHandlerInvoker *iface)
{
    return CONTAINING_RECORD(iface, struct protocol_assoc_invoker, IAssocHandlerInvoker_iface);
}

static WCHAR *protocol_assoc_heap_strdup(const WCHAR *source)
{
    SIZE_T size = (lstrlenW(source) + 1) * sizeof(*source);
    WCHAR *copy = HeapAlloc(GetProcessHeap(), 0, size);

    if (copy)
        memcpy(copy, source, size);
    return copy;
}

static HRESULT protocol_assoc_task_strdup(const WCHAR *source, WCHAR **destination)
{
    SIZE_T size;

    if (!destination)
        return E_POINTER;

    *destination = NULL;
    size = (lstrlenW(source) + 1) * sizeof(*source);
    if (!(*destination = CoTaskMemAlloc(size)))
        return E_OUTOFMEMORY;

    memcpy(*destination, source, size);
    return S_OK;
}

static HRESULT protocol_assoc_query_string(ASSOCSTR string_type, const WCHAR *protocol, WCHAR **value)
{
    DWORD length = 0;
    HRESULT hr;

    *value = NULL;
    hr = AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, string_type, protocol, L"open", NULL, &length);
    if (hr != S_FALSE && FAILED(hr))
        return hr;
    if (!length)
        return HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION);

    if (!(*value = HeapAlloc(GetProcessHeap(), 0, length * sizeof(**value))))
        return E_OUTOFMEMORY;

    hr = AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, string_type, protocol, L"open", *value, &length);
    if (FAILED(hr))
    {
        HeapFree(GetProcessHeap(), 0, *value);
        *value = NULL;
    }
    return hr;
}

static HRESULT WINAPI protocol_assoc_handler_QueryInterface(IAssocHandler *iface, REFIID riid, void **object)
{
    if (!object)
        return E_POINTER;

    *object = NULL;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IAssocHandler))
        return E_NOINTERFACE;

    *object = iface;
    IAssocHandler_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI protocol_assoc_handler_AddRef(IAssocHandler *iface)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    return InterlockedIncrement(&handler->ref);
}

static ULONG WINAPI protocol_assoc_handler_Release(IAssocHandler *iface)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    ULONG ref = InterlockedDecrement(&handler->ref);

    if (!ref)
    {
        HeapFree(GetProcessHeap(), 0, handler->executable);
        HeapFree(GetProcessHeap(), 0, handler->ui_name);
        HeapFree(GetProcessHeap(), 0, handler);
    }
    return ref;
}

static HRESULT WINAPI protocol_assoc_handler_GetName(IAssocHandler *iface, WCHAR **name)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    return protocol_assoc_task_strdup(handler->executable, name);
}

static HRESULT WINAPI protocol_assoc_handler_GetUIName(IAssocHandler *iface, WCHAR **ui_name)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    return protocol_assoc_task_strdup(handler->ui_name, ui_name);
}

static HRESULT WINAPI protocol_assoc_handler_GetIconLocation(IAssocHandler *iface, WCHAR **path, int *index)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    HRESULT hr;

    if (!index)
        return E_POINTER;

    hr = protocol_assoc_task_strdup(handler->executable, path);
    if (SUCCEEDED(hr))
        *index = 0;
    return hr;
}

static HRESULT WINAPI protocol_assoc_handler_IsRecommended(IAssocHandler *iface)
{
    return S_OK;
}

static HRESULT WINAPI protocol_assoc_handler_MakeDefault(IAssocHandler *iface, const WCHAR *description)
{
    return E_ACCESSDENIED;
}

static HRESULT WINAPI protocol_assoc_handler_Invoke(IAssocHandler *iface, IDataObject *data_object)
{
    struct protocol_assoc_handler *handler = impl_from_protocol_assoc_handler(iface);
    FORMATETC format = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    SHELLEXECUTEINFOW execute_info = {sizeof(execute_info)};
    STGMEDIUM medium;
    WCHAR item[MAX_PATH];
    HDROP drop;
    HRESULT hr;

    if (!data_object)
        return E_INVALIDARG;

    hr = IDataObject_GetData(data_object, &format, &medium);
    if (FAILED(hr))
        return hr;

    drop = GlobalLock(medium.hGlobal);
    if (!drop || !DragQueryFileW(drop, 0, item, sizeof(item) / sizeof(item[0])))
        hr = HRESULT_FROM_WIN32(GetLastError());
    else
    {
        execute_info.fMask = SEE_MASK_FLAG_NO_UI;
        execute_info.lpFile = handler->executable;
        execute_info.lpParameters = item;
        execute_info.nShow = SW_SHOWNORMAL;
        hr = ShellExecuteExW(&execute_info) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    }
    if (drop)
        GlobalUnlock(medium.hGlobal);
    ReleaseStgMedium(&medium);
    return hr;
}

static HRESULT WINAPI protocol_assoc_invoker_QueryInterface(IAssocHandlerInvoker *iface, REFIID riid, void **object)
{
    if (!object)
        return E_POINTER;

    *object = NULL;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IAssocHandlerInvoker))
        return E_NOINTERFACE;

    *object = iface;
    IAssocHandlerInvoker_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI protocol_assoc_invoker_AddRef(IAssocHandlerInvoker *iface)
{
    struct protocol_assoc_invoker *invoker = impl_from_protocol_assoc_invoker(iface);
    return InterlockedIncrement(&invoker->ref);
}

static ULONG WINAPI protocol_assoc_invoker_Release(IAssocHandlerInvoker *iface)
{
    struct protocol_assoc_invoker *invoker = impl_from_protocol_assoc_invoker(iface);
    ULONG ref = InterlockedDecrement(&invoker->ref);

    if (!ref)
    {
        IAssocHandler_Release(invoker->handler);
        IDataObject_Release(invoker->data_object);
        HeapFree(GetProcessHeap(), 0, invoker);
    }
    return ref;
}

static HRESULT WINAPI protocol_assoc_invoker_SupportsSelection(IAssocHandlerInvoker *iface)
{
    struct protocol_assoc_invoker *invoker = impl_from_protocol_assoc_invoker(iface);
    FORMATETC format = {CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return IDataObject_QueryGetData(invoker->data_object, &format);
}

static HRESULT WINAPI protocol_assoc_invoker_Invoke(IAssocHandlerInvoker *iface)
{
    struct protocol_assoc_invoker *invoker = impl_from_protocol_assoc_invoker(iface);
    return IAssocHandler_Invoke(invoker->handler, invoker->data_object);
}

static const IAssocHandlerInvokerVtbl protocol_assoc_invoker_vtbl =
{
    protocol_assoc_invoker_QueryInterface,
    protocol_assoc_invoker_AddRef,
    protocol_assoc_invoker_Release,
    protocol_assoc_invoker_SupportsSelection,
    protocol_assoc_invoker_Invoke
};

static HRESULT WINAPI protocol_assoc_handler_CreateInvoker(IAssocHandler *iface, IDataObject *data_object, IAssocHandlerInvoker **result)
{
    struct protocol_assoc_invoker *invoker;

    if (!result)
        return E_POINTER;
    *result = NULL;
    if (!data_object)
        return E_INVALIDARG;

    if (!(invoker = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*invoker))))
        return E_OUTOFMEMORY;

    invoker->IAssocHandlerInvoker_iface.lpVtbl = &protocol_assoc_invoker_vtbl;
    invoker->ref = 1;
    invoker->handler = iface;
    invoker->data_object = data_object;
    IAssocHandler_AddRef(iface);
    IDataObject_AddRef(data_object);
    *result = &invoker->IAssocHandlerInvoker_iface;
    return S_OK;
}

static const IAssocHandlerVtbl protocol_assoc_handler_vtbl =
{
    protocol_assoc_handler_QueryInterface,
    protocol_assoc_handler_AddRef,
    protocol_assoc_handler_Release,
    protocol_assoc_handler_GetName,
    protocol_assoc_handler_GetUIName,
    protocol_assoc_handler_GetIconLocation,
    protocol_assoc_handler_IsRecommended,
    protocol_assoc_handler_MakeDefault,
    protocol_assoc_handler_Invoke,
    protocol_assoc_handler_CreateInvoker
};

static HRESULT protocol_assoc_handler_create(const WCHAR *protocol, IAssocHandler **result)
{
    struct protocol_assoc_handler *handler;
    WCHAR *friendly_name = NULL;
    WCHAR *executable = NULL;
    HRESULT hr;

    *result = NULL;
    hr = protocol_assoc_query_string(ASSOCSTR_EXECUTABLE, protocol, &executable);
    if (FAILED(hr))
        return hr;

    hr = protocol_assoc_query_string(ASSOCSTR_FRIENDLYAPPNAME, protocol, &friendly_name);
    if (FAILED(hr) && !(friendly_name = protocol_assoc_heap_strdup(PathFindFileNameW(executable))))
        hr = E_OUTOFMEMORY;
    if (FAILED(hr))
    {
        HeapFree(GetProcessHeap(), 0, executable);
        return hr;
    }

    if (!(handler = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*handler))))
    {
        HeapFree(GetProcessHeap(), 0, executable);
        HeapFree(GetProcessHeap(), 0, friendly_name);
        return E_OUTOFMEMORY;
    }

    handler->IAssocHandler_iface.lpVtbl = &protocol_assoc_handler_vtbl;
    handler->ref = 1;
    handler->executable = executable;
    handler->ui_name = friendly_name;
    *result = &handler->IAssocHandler_iface;
    return S_OK;
}

static HRESULT WINAPI protocol_assoc_enumerator_QueryInterface(IEnumAssocHandlers *iface, REFIID riid, void **object)
{
    if (!object)
        return E_POINTER;

    *object = NULL;
    if (!IsEqualIID(riid, &IID_IUnknown) && !IsEqualIID(riid, &IID_IEnumAssocHandlers))
        return E_NOINTERFACE;

    *object = iface;
    IEnumAssocHandlers_AddRef(iface);
    return S_OK;
}

static ULONG WINAPI protocol_assoc_enumerator_AddRef(IEnumAssocHandlers *iface)
{
    struct protocol_assoc_enumerator *enumerator = impl_from_protocol_assoc_enumerator(iface);
    return InterlockedIncrement(&enumerator->ref);
}

static ULONG WINAPI protocol_assoc_enumerator_Release(IEnumAssocHandlers *iface)
{
    struct protocol_assoc_enumerator *enumerator = impl_from_protocol_assoc_enumerator(iface);
    ULONG ref = InterlockedDecrement(&enumerator->ref);

    if (!ref)
    {
        IAssocHandler_Release(enumerator->handler);
        HeapFree(GetProcessHeap(), 0, enumerator);
    }
    return ref;
}

static HRESULT WINAPI protocol_assoc_enumerator_Next(IEnumAssocHandlers *iface, ULONG count, IAssocHandler **handlers, ULONG *fetched)
{
    struct protocol_assoc_enumerator *enumerator = impl_from_protocol_assoc_enumerator(iface);

    if (!handlers || (!fetched && count != 1))
        return E_POINTER;
    if (fetched)
        *fetched = 0;
    if (!count || enumerator->consumed)
        return S_FALSE;

    handlers[0] = enumerator->handler;
    IAssocHandler_AddRef(handlers[0]);
    enumerator->consumed = TRUE;
    if (fetched)
        *fetched = 1;
    return count == 1 ? S_OK : S_FALSE;
}

static const IEnumAssocHandlersVtbl protocol_assoc_enumerator_vtbl =
{
    protocol_assoc_enumerator_QueryInterface,
    protocol_assoc_enumerator_AddRef,
    protocol_assoc_enumerator_Release,
    protocol_assoc_enumerator_Next
};

HRESULT WINAPI SHAssocEnumHandlersForProtocolByApplication(const WCHAR *protocol, REFIID riid, void **handlers)
{
    struct protocol_assoc_enumerator *enumerator;
    IAssocHandler *handler;
    HRESULT hr;

    TRACE("(%s, %s, %p)\n", debugstr_w(protocol), debugstr_guid(riid), handlers);

    if (!handlers)
        return E_POINTER;
    *handlers = NULL;
    if (!protocol || !riid)
        return E_INVALIDARG;

    hr = protocol_assoc_handler_create(protocol, &handler);
    if (FAILED(hr))
        return hr;

    if (!(enumerator = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*enumerator))))
    {
        IAssocHandler_Release(handler);
        return E_OUTOFMEMORY;
    }

    enumerator->IEnumAssocHandlers_iface.lpVtbl = &protocol_assoc_enumerator_vtbl;
    enumerator->ref = 1;
    enumerator->handler = handler;
    hr = IEnumAssocHandlers_QueryInterface(&enumerator->IEnumAssocHandlers_iface, riid, handlers);
    IEnumAssocHandlers_Release(&enumerator->IEnumAssocHandlers_iface);
    return hr;
}

HRESULT WINAPI SHQueryUserNotificationState(QUERY_USER_NOTIFICATION_STATE *pquns)
{
    TRACE("(%p)\n", pquns);

    if (pquns == NULL)
        return E_INVALIDARG;

    *pquns = QUNS_ACCEPTS_NOTIFICATIONS;
    return S_OK;
}
