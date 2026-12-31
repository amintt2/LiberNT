/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests the icons and flags of SHGetStockIconInfo
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <ndk/rtlfuncs.h>
#include <apitest_iathook.h>

BOOL WINAPI Shell_GetImageLists(HIMAGELIST *large_list, HIMAGELIST *small_list);
INT WINAPI Shell_GetCachedImageIndexW(LPCWSTR path, INT index, UINT simulate_doc);

typedef struct
{
    LONG width, height;
    DWORD *color, *mask;
} PIXELS;

static BOOL read_icon(HICON icon, PIXELS *pixels)
{
    BITMAPINFO info = { { sizeof(BITMAPINFOHEADER) } };
    BITMAP color, mask;
    ICONINFO parts;
    BOOL ret = FALSE;
    HDC dc;

    ZeroMemory(pixels, sizeof(*pixels));
    if (!GetIconInfo(icon, &parts))
        return FALSE;
    dc = CreateCompatibleDC(NULL);
    if (dc && parts.hbmColor &&
        GetObjectW(parts.hbmColor, sizeof(color), &color) == sizeof(color) &&
        GetObjectW(parts.hbmMask, sizeof(mask), &mask) == sizeof(mask) &&
        color.bmWidth == mask.bmWidth && color.bmHeight == mask.bmHeight)
    {
        pixels->width = color.bmWidth;
        pixels->height = color.bmHeight;
        pixels->color = calloc(color.bmWidth * color.bmHeight, sizeof(DWORD));
        pixels->mask = calloc(color.bmWidth * color.bmHeight, sizeof(DWORD));
        info.bmiHeader.biWidth = color.bmWidth;
        info.bmiHeader.biHeight = -color.bmHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        ret = pixels->color && pixels->mask &&
              GetDIBits(dc, parts.hbmColor, 0, color.bmHeight, pixels->color, &info,
                        DIB_RGB_COLORS) == color.bmHeight &&
              GetDIBits(dc, parts.hbmMask, 0, color.bmHeight, pixels->mask, &info,
                        DIB_RGB_COLORS) == color.bmHeight;
    }
    if (dc)
        DeleteDC(dc);
    if (parts.hbmColor)
        DeleteObject(parts.hbmColor);
    DeleteObject(parts.hbmMask);
    if (!ret)
    {
        free(pixels->color);
        free(pixels->mask);
        ZeroMemory(pixels, sizeof(*pixels));
    }
    return ret;
}

static void free_pixels(PIXELS *pixels)
{
    free(pixels->color);
    free(pixels->mask);
}

static BOOL is_hidden(const PIXELS *pixels, LONG i)
{
    return !(pixels->color[i] >> 24) && (pixels->mask[i] & 0xffffff);
}

static BOOL is_close(DWORD a, DWORD b)
{
    UINT shift;

    for (shift = 0; shift < 32; shift += 8)
    {
        if (abs((INT)(a >> shift & 0xff) - (INT)(b >> shift & 0xff)) > 1)
            return FALSE;
    }
    return TRUE;
}

static BOOL same_pixels(const PIXELS *a, const PIXELS *b)
{
    LONG i;

    if (a->width != b->width || a->height != b->height)
        return FALSE;
    for (i = 0; i < a->width * a->height; i++)
    {
        if (!is_close(a->color[i], b->color[i]) && !(is_hidden(a, i) && is_hidden(b, i)))
            return FALSE;
    }
    return TRUE;
}

static ULONGLONG get_difference(const PIXELS *a, const PIXELS *b)
{
    ULONGLONG sum = 0;
    UINT shift;
    LONG i;

    for (i = 0; i < a->width * a->height; i++)
    {
        for (shift = 0; shift < 32; shift += 8)
            sum += abs((INT)(a->color[i] >> shift & 0xff) - (INT)(b->color[i] >> shift & 0xff));
    }
    return sum;
}

static UINT visible_pixels(const PIXELS *pixels)
{
    LONG i, count = pixels->width * pixels->height;
    UINT opaque = 0, unmasked = 0;

    for (i = 0; i < count; i++)
    {
        opaque += (pixels->color[i] >> 24) != 0;
        unmasked += !(pixels->mask[i] & 0xffffff);
    }
    return opaque ? opaque : unmasked;
}

static BOOL get_stock(SHSTOCKICONID id, UINT flags, SHSTOCKICONINFO *info, PIXELS *pixels)
{
    HRESULT hr;
    BOOL ret;

    memset(info, 0x55, sizeof(*info));
    info->cbSize = sizeof(*info);
    hr = SHGetStockIconInfo(id, SHGSI_ICON | flags, info);
    ok(hr == S_OK, "%d, flags %#x: got %#lx\n", id, flags, hr);
    if (FAILED(hr))
        return FALSE;
    ok(info->hIcon != NULL, "%d, flags %#x: no icon\n", id, flags);
    ret = read_icon(info->hIcon, pixels);
    ok(ret, "%d, flags %#x: cannot read the icon\n", id, flags);
    DestroyIcon(info->hIcon);
    return ret;
}

static BOOL is_documented(INT id)
{
    static const BYTE gaps[] = { 14, 18, 19, 20, 21, 24, 25, 26, 27, 33, 34, 35, 36, 37, 38, 39,
                                 41, 42, 43, 44, 45, 46, 48 };

    return id >= 0 && id <= SIID_CLUSTEREDDRIVE && (id <= SIID_SETTINGS || id >= SIID_DRIVEHDDVD) &&
           !memchr(gaps, id, sizeof(gaps));
}

static void test_ids(void)
{
    SHSTOCKICONINFO info;
    PIXELS document, pixels;
    HICON icon;
    INT id;

    if (!get_stock(SIID_DOCNOASSOC, SHGSI_LARGEICON, &info, &document))
        return;
    for (id = 0; id <= SIID_CLUSTEREDDRIVE; id++)
    {
        if (!is_documented(id) || !get_stock(id, SHGSI_LARGEICON | SHGSI_SYSICONINDEX, &info, &pixels))
            continue;
        ok(visible_pixels(&pixels) != 0, "%d: the icon is blank\n", id);
        if (id != SIID_DOCNOASSOC)
            ok(!same_pixels(&document, &pixels), "%d: got the icon of a document without an application\n", id);
        free_pixels(&pixels);
        icon = NULL;
        ok(PrivateExtractIconsW(info.szPath, info.iIcon, 32, 32, &icon, NULL, 1, 0) == 1 && icon,
           "%d: no icon %d in %ls\n", id, info.iIcon, info.szPath);
        if (icon)
            DestroyIcon(icon);
        ok(info.iSysImageIndex >= 0, "%d: system image index %d\n", id, info.iSysImageIndex);
        ok_int(info.iSysImageIndex, Shell_GetCachedImageIndexW(info.szPath, info.iIcon, 0));
    }
    free_pixels(&document);
}

static void test_messages(void)
{
    static const struct { SHSTOCKICONID id; PCWSTR system; } messages[] =
    {
        { SIID_WARNING, (PCWSTR)IDI_WARNING },
        { SIID_INFO, (PCWSTR)IDI_INFORMATION },
        { SIID_ERROR, (PCWSTR)IDI_ERROR },
    };
    ULONGLONG difference, smallest;
    PIXELS stock, system;
    SHSTOCKICONINFO info;
    UINT i, j, nearest;
    HICON icon;

    for (i = 0; i < ARRAYSIZE(messages); i++)
    {
        if (!get_stock(messages[i].id, SHGSI_LARGEICON, &info, &stock))
            continue;
        nearest = ARRAYSIZE(messages);
        smallest = MAXULONGLONG;
        for (j = 0; j < ARRAYSIZE(messages); j++)
        {
            icon = LoadImageW(NULL, messages[j].system, IMAGE_ICON, stock.width, stock.height, LR_SHARED);
            ok(icon != NULL, "No system icon %u\n", j);
            if (!icon || !read_icon(icon, &system))
            {
                ok(FALSE, "Cannot read the system icon %u\n", j);
                continue;
            }
            if (system.width == stock.width && system.height == stock.height)
            {
                difference = get_difference(&stock, &system);
                if (difference < smallest)
                {
                    smallest = difference;
                    nearest = j;
                }
            }
            else
            {
                ok(FALSE, "System icon %u is %ldx%ld, expected %ldx%ld\n", j, system.width, system.height,
                   stock.width, stock.height);
            }
            free_pixels(&system);
        }
        ok(nearest == i, "Stock icon %d looks like the system icon %u, not %u\n", messages[i].id, nearest, i);
        free_pixels(&stock);
    }
}

static void test_files(void)
{
    static const struct { SHSTOCKICONID id; PCWSTR name; DWORD attributes; } files[] =
    {
        { SIID_FOLDER, L"folder", FILE_ATTRIBUTE_DIRECTORY },
        { SIID_DOCNOASSOC, L"file.libernt_no_program", FILE_ATTRIBUTE_NORMAL },
        { SIID_ZIPFILE, L"archive.zip", FILE_ATTRIBUTE_NORMAL },
    };
    PIXELS stock, shell;
    SHSTOCKICONINFO info;
    SHFILEINFOW file;
    UINT i;

    for (i = 0; i < ARRAYSIZE(files); i++)
    {
        ZeroMemory(&file, sizeof(file));
        ok(SHGetFileInfoW(files[i].name, files[i].attributes, &file, sizeof(file),
                          SHGFI_ICON | SHGFI_LARGEICON | SHGFI_SHELLICONSIZE | SHGFI_USEFILEATTRIBUTES) != 0 &&
           file.hIcon, "%ls: no icon\n", files[i].name);
        if (!file.hIcon)
            continue;
        if (!read_icon(file.hIcon, &shell))
            ok(FALSE, "%ls: cannot read the icon\n", files[i].name);
        else if (get_stock(files[i].id, SHGSI_LARGEICON | SHGSI_SHELLICONSIZE, &info, &stock))
        {
            ok(same_pixels(&stock, &shell), "%d: not the icon of %ls\n", files[i].id, files[i].name);
            free_pixels(&stock);
        }
        free_pixels(&shell);
        DestroyIcon(file.hIcon);
    }
}

static void test_distinct(void)
{
    static const SHSTOCKICONID ids[] =
    {
        SIID_DOCNOASSOC, SIID_APPLICATION, SIID_FOLDER, SIID_DRIVEREMOVE, SIID_DRIVEFIXED, SIID_DRIVENET,
        SIID_DRIVECD, SIID_PRINTER, SIID_RECYCLER, SIID_RECYCLERFULL, SIID_LOCK, SIID_KEY, SIID_SHIELD, SIID_WARNING, SIID_INFO,
        SIID_ERROR, SIID_USERS, SIID_SETTINGS, SIID_DESKTOPPC, SIID_MOBILEPC, SIID_FOLDERBACK, SIID_FOLDERFRONT,
    };
    PIXELS icons[ARRAYSIZE(ids)] = { 0 };
    SHSTOCKICONINFO info;
    UINT i, j;

    for (i = 0; i < ARRAYSIZE(ids); i++)
    {
        if (!get_stock(ids[i], SHGSI_LARGEICON, &info, &icons[i]))
            continue;
        for (j = 0; j < i; j++)
        {
            if (icons[j].color)
                ok(!same_pixels(&icons[i], &icons[j]), "%d and %d have the same icon\n", ids[i], ids[j]);
        }
    }
    for (i = 0; i < ARRAYSIZE(ids); i++)
        free_pixels(&icons[i]);
}

/* What lies between the two parts of a folder shows above the front part */
static void test_folder_parts(void)
{
    PIXELS back, front;
    SHSTOCKICONINFO info;
    UINT seen = 0;
    LONG i;

    if (!get_stock(SIID_FOLDERBACK, SHGSI_LARGEICON, &info, &back))
        return;
    if (get_stock(SIID_FOLDERFRONT, SHGSI_LARGEICON, &info, &front))
    {
        for (i = 0; i < back.width * back.height && i < front.width * front.height; i++)
            seen += (back.color[i] >> 24) == 0xff && !(front.color[i] >> 24);
        ok(seen >= (UINT)back.width, "the front covers all but %u pixels of the back\n", seen);
        free_pixels(&front);
    }
    free_pixels(&back);
}

static void test_sizes(void)
{
    HIMAGELIST large_list, small_list;
    INT width, height, large_x, large_y, small_x, small_y;
    SHSTOCKICONINFO info;
    PIXELS pixels;
    UINT i;

    ok(Shell_GetImageLists(&large_list, &small_list), "Shell_GetImageLists failed\n");
    ImageList_GetIconSize(large_list, &large_x, &large_y);
    ImageList_GetIconSize(small_list, &small_x, &small_y);
    for (i = 0; i < 16; i++)
    {
        UINT flags = (i & 1 ? SHGSI_SMALLICON : SHGSI_LARGEICON) | (i & 2 ? SHGSI_SHELLICONSIZE : 0) |
                     (i & 4 ? SHGSI_LINKOVERLAY : 0) | (i & 8 ? SHGSI_SELECTED : 0);

        width = i & 2 ? (i & 1 ? small_x : large_x) : GetSystemMetrics(i & 1 ? SM_CXSMICON : SM_CXICON);
        height = i & 2 ? (i & 1 ? small_y : large_y) : GetSystemMetrics(i & 1 ? SM_CYSMICON : SM_CYICON);
        if (!get_stock(SIID_WARNING, flags, &info, &pixels))
            continue;
        ok(pixels.width == width && pixels.height == height, "Flags %#x: got %ldx%ld, expected %dx%d\n",
           flags, pixels.width, pixels.height, width, height);
        ok(visible_pixels(&pixels) != 0, "Flags %#x: the icon is blank\n", flags);
        ok_int(info.iSysImageIndex, -1);
        free_pixels(&pixels);
    }
}

static BOOL is_between(BYTE value, BYTE a, BYTE b)
{
    return value + 1 >= min(a, b) && value <= max(a, b) + 1;
}

static void test_modifiers(SHSTOCKICONID id, UINT size)
{
    COLORREF highlight = GetSysColor(COLOR_HIGHLIGHT);
    PIXELS plain, linked, selected;
    SHSTOCKICONINFO info, linked_info;
    UINT outside = 0, changed = 0;
    LONG i;

    if (!get_stock(id, size | SHGSI_SYSICONINDEX, &info, &plain))
        return;
    if (get_stock(id, size | SHGSI_SYSICONINDEX | SHGSI_LINKOVERLAY, &linked_info, &linked))
    {
        ok(!same_pixels(&plain, &linked), "%d, size %#x: no link overlay\n", id, size);
        ok_int(linked_info.iIcon, info.iIcon);
        ok_int(linked_info.iSysImageIndex, info.iSysImageIndex);
        free_pixels(&linked);
    }
    if (get_stock(id, size | SHGSI_SELECTED, &linked_info, &selected))
    {
        for (i = 0; i < plain.width * plain.height; i++)
        {
            DWORD from = plain.color[i], to = selected.color[i];

            if ((from >> 24) != 0xff)
                continue;
            changed += from != to;
            outside += !is_between(to >> 16, from >> 16, GetRValue(highlight)) ||
                       !is_between(to >> 8, from >> 8, GetGValue(highlight)) ||
                       !is_between(to, from, GetBValue(highlight));
        }
        ok(changed != 0, "%d, size %#x: the selected icon is not blended\n", id, size);
        ok(outside == 0, "%d, size %#x: %u pixels are not between the icon and the highlight color\n", id, size, outside);
        free_pixels(&selected);
    }
    free_pixels(&plain);
}

typedef enum
{
    FAIL_NOTHING,
    FAIL_EXTRACT,
    FAIL_DC,
    FAIL_SET_BITS,
    FAIL_CREATE,
    FAIL_COPY,
    FAIL_BLIT,
} FAILURE;

static FAILURE failing;
static UINT failures;
static INT icon_size;
static BOOL theme_active;
static HICON live_icons[16];
static UINT live_count;

static BOOL fails(FAILURE failure)
{
    if (failing != failure)
        return FALSE;
    failures++;
    return TRUE;
}

static HICON track_icon(HICON icon)
{
    if (icon && live_count < ARRAYSIZE(live_icons))
        live_icons[live_count++] = icon;
    return icon;
}

static UINT WINAPI hook_PrivateExtractIconsW(LPCWSTR file, int index, int width, int height, HICON *icons,
                                             UINT *ids, UINT count, UINT flags)
{
    UINT ret;

    if (fails(FAIL_EXTRACT))
        return 0;
    ret = PrivateExtractIconsW(file, index, width, height, icons, ids, count, flags);
    if (ret == 1 && icons)
        track_icon(*icons);
    return ret;
}

static HICON WINAPI hook_CreateIconIndirect(PICONINFO info)
{
    return fails(FAIL_CREATE) ? NULL : track_icon(CreateIconIndirect(info));
}

static HANDLE WINAPI hook_CopyImage(HANDLE image, UINT type, int width, int height, UINT flags)
{
    HANDLE copy;

    if (type != IMAGE_ICON)
        return CopyImage(image, type, width, height, flags);
    if (fails(FAIL_COPY))
        return NULL;
    copy = CopyImage(image, type, width, height, flags);
    return track_icon(copy);
}

static BOOL WINAPI hook_DestroyIcon(HICON icon)
{
    UINT i;

    for (i = 0; i < live_count; i++)
    {
        if (live_icons[i] == icon)
        {
            live_icons[i] = live_icons[--live_count];
            break;
        }
    }
    return DestroyIcon(icon);
}

static HDC WINAPI hook_CreateCompatibleDC(HDC dc)
{
    return fails(FAIL_DC) ? NULL : CreateCompatibleDC(dc);
}

static int WINAPI hook_SetDIBits(HDC dc, HBITMAP bitmap, UINT start, UINT lines, const VOID *bits,
                                 const BITMAPINFO *info, UINT usage)
{
    return fails(FAIL_SET_BITS) ? 0 : SetDIBits(dc, bitmap, start, lines, bits, info, usage);
}

static BOOL WINAPI hook_MaskBlt(HDC dest, int x, int y, int width, int height, HDC source, int source_x,
                                int source_y, HBITMAP mask, int mask_x, int mask_y, DWORD rop)
{
    return fails(FAIL_BLIT) ? FALSE : MaskBlt(dest, x, y, width, height, source, source_x, source_y,
                                              mask, mask_x, mask_y, rop);
}

static int WINAPI hook_GetSystemMetrics(int index)
{
    return icon_size && (index == SM_CXICON || index == SM_CYICON) ? icon_size : GetSystemMetrics(index);
}

static BOOL WINAPI hook_IsThemeActive(void)
{
    return theme_active;
}

typedef struct
{
    PCSTR module, name;
    void *hook;
    ULONG_PTR original;
} HOOK;

static HOOK failure_hooks[] =
{
    { "user32.dll", "PrivateExtractIconsW", hook_PrivateExtractIconsW },
    { "user32.dll", "CreateIconIndirect", hook_CreateIconIndirect },
    { "user32.dll", "CopyImage", hook_CopyImage },
    { "user32.dll", "DestroyIcon", hook_DestroyIcon },
    { "user32.dll", "GetSystemMetrics", hook_GetSystemMetrics },
    { "gdi32.dll", "CreateCompatibleDC", hook_CreateCompatibleDC },
    { "gdi32.dll", "SetDIBits", hook_SetDIBits },
    { "gdi32.dll", "MaskBlt", hook_MaskBlt },
};

static HOOK theme_hooks[] =
{
    { "uxtheme.dll", "IsThemeActive", hook_IsThemeActive },
};

static void remove_hooks(HOOK *hooks, UINT count)
{
    HMODULE shell32 = GetModuleHandleW(L"shell32.dll");

    while (count--)
        ok(RestoreIat(shell32, hooks[count].module, hooks[count].name, hooks[count].original),
           "Cannot restore %s\n", hooks[count].name);
}

static BOOL set_hooks(HOOK *hooks, UINT count)
{
    HMODULE shell32 = GetModuleHandleW(L"shell32.dll");
    UINT i;

    for (i = 0; i < count; i++)
    {
        if (!RedirectIat(shell32, hooks[i].module, hooks[i].name, (ULONG_PTR)hooks[i].hook, &hooks[i].original))
        {
            remove_hooks(hooks, i);
            return FALSE;
        }
    }
    return TRUE;
}

static void test_failures(void)
{
    static const struct { FAILURE failure; UINT flags; BOOL resize; } tests[] =
    {
        { FAIL_EXTRACT, 0 },
        { FAIL_EXTRACT, SHGSI_LINKOVERLAY },
        { FAIL_DC, SHGSI_SELECTED },
        { FAIL_SET_BITS, SHGSI_SELECTED },
        { FAIL_CREATE, SHGSI_SELECTED },
        { FAIL_DC, SHGSI_LINKOVERLAY },
        { FAIL_CREATE, SHGSI_LINKOVERLAY },
        { FAIL_BLIT, SHGSI_LINKOVERLAY },
        { FAIL_BLIT, SHGSI_LINKOVERLAY | SHGSI_SELECTED },
        { FAIL_COPY, SHGSI_LINKOVERLAY, TRUE },
        { FAIL_COPY, SHGSI_LINKOVERLAY | SHGSI_SELECTED, TRUE },
    };
    INT list_width, list_height;
    HIMAGELIST large_list, small_list;
    SHSTOCKICONINFO info;
    PIXELS plain, icon;
    HICON result;
    HRESULT hr;
    UINT i;

    if (!Shell_GetImageLists(&large_list, &small_list) ||
        !ImageList_GetIconSize(large_list, &list_width, &list_height))
    {
        ok(FALSE, "No image lists\n");
        return;
    }
    info.cbSize = sizeof(info);
    ok_hex(SHGetStockIconInfo(SIID_FOLDER, SHGSI_SYSICONINDEX, &info), S_OK);
    if (!set_hooks(failure_hooks, ARRAYSIZE(failure_hooks)))
        return;

    failing = FAIL_EXTRACT;
    failures = 0;
    hr = SHGetStockIconInfo(SIID_CLUSTEREDDRIVE, SHGSI_SYSICONINDEX, &info);
    ok(FAILED(hr), "No system image index: got %#lx\n", hr);
    ok(failures != 0, "The icon was not extracted\n");
    ok_int(info.iSysImageIndex, -1);
    failing = FAIL_NOTHING;
    hr = SHGetStockIconInfo(SIID_CLUSTEREDDRIVE, SHGSI_SYSICONINDEX, &info);
    ok_hex(hr, S_OK);
    ok(info.iSysImageIndex >= 0, "System image index %d\n", info.iSysImageIndex);

    for (i = 0; i < ARRAYSIZE(tests); i++)
    {
        icon_size = tests[i].resize ? list_width + 8 : 0;
        failing = tests[i].failure;
        failures = 0;
        live_count = 0;
        info.cbSize = sizeof(info);
        info.hIcon = (HICON)(ULONG_PTR)0x55;
        hr = SHGetStockIconInfo(SIID_SETTINGS, SHGSI_ICON | tests[i].flags, &info);
        failing = FAIL_NOTHING;
        ok(failures != 0, "Test %u: the failing function was not called\n", i);
        ok(FAILED(hr), "Test %u: got %#lx\n", i, hr);
        ok(info.hIcon == NULL, "Test %u: got icon %p\n", i, info.hIcon);
        ok(live_count == 0, "Test %u: %u icons leaked\n", i, live_count);

        live_count = 0;
        info.cbSize = sizeof(info);
        hr = SHGetStockIconInfo(SIID_SETTINGS, SHGSI_ICON | tests[i].flags, &info);
        ok(hr == S_OK, "Test %u: got %#lx after the failure\n", i, hr);
        ok(live_count == 1 && live_icons[0] == info.hIcon, "Test %u: %u icons are left\n", i, live_count);
        if (FAILED(hr))
            continue;
        result = info.hIcon;
        if (read_icon(result, &icon))
        {
            if (tests[i].resize)
                ok(icon.width == icon_size && icon.height == icon_size, "Test %u: got %ldx%ld, expected %d\n",
                   i, icon.width, icon.height, icon_size);
            if (tests[i].flags && get_stock(SIID_SETTINGS, 0, &info, &plain))
            {
                ok(!same_pixels(&icon, &plain), "Test %u: got the plain icon after the failure\n", i);
                free_pixels(&plain);
            }
            free_pixels(&icon);
        }
        else
            ok(FALSE, "Test %u: cannot read the icon\n", i);
        DestroyIcon(result);
    }
    icon_size = 0;
    remove_hooks(failure_hooks, ARRAYSIZE(failure_hooks));
}

static void test_classic(void)
{
    static const struct { SHSTOCKICONID id; BOOL classic; } icons[] =
    {
        { SIID_FOLDER, TRUE },
        { SIID_KEY, FALSE },
    };
    PIXELS themed, classic;
    SHSTOCKICONINFO info;
    UINT i;

    if (!set_hooks(theme_hooks, ARRAYSIZE(theme_hooks)))
        return;
    for (i = 0; i < ARRAYSIZE(icons); i++)
    {
        theme_active = TRUE;
        if (!get_stock(icons[i].id, SHGSI_LARGEICON, &info, &themed))
            continue;
        theme_active = FALSE;
        if (get_stock(icons[i].id, SHGSI_LARGEICON, &info, &classic))
        {
            ok(visible_pixels(&classic) != 0, "%d: the classic icon is blank\n", icons[i].id);
            ok(same_pixels(&themed, &classic) == !icons[i].classic, "%d: the classic icon is %s\n",
               icons[i].id, icons[i].classic ? "the themed one" : "another one");
            free_pixels(&classic);
        }
        free_pixels(&themed);
    }
    remove_hooks(theme_hooks, ARRAYSIZE(theme_hooks));
}

static void test_limits(void)
{
    SHSTOCKICONINFO info;
    INT id;

    ok_int(SIID_MAX_ICONS, 181);
    for (id = 0; id < SIID_MAX_ICONS; id++)
    {
        if (is_documented(id))
            continue;
        info.cbSize = sizeof(info);
        ok(SHGetStockIconInfo(id, SHGSI_ICONLOCATION, &info) == S_OK, "%d: failed\n", id);
    }
    info.cbSize = sizeof(info);
    ok_hex(SHGetStockIconInfo(SIID_MAX_ICONS, SHGSI_ICONLOCATION, &info), E_INVALIDARG);
    ok_hex(SHGetStockIconInfo(SIID_INVALID, SHGSI_ICONLOCATION, &info), E_INVALIDARG);
}

START_TEST(StockIconInfo)
{
    CoInitialize(NULL);
    test_failures();
    test_ids();
    test_messages();
    test_files();
    test_distinct();
    test_folder_parts();
    test_sizes();
    test_modifiers(SIID_FOLDER, SHGSI_LARGEICON);
    test_modifiers(SIID_FOLDER, SHGSI_SMALLICON);
    test_modifiers(SIID_WARNING, SHGSI_LARGEICON);
    test_classic();
    test_limits();
    CoUninitialize();
}
