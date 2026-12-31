/*
 * PROJECT:     LiberNT Setup API
 * LICENSE:     LGPL-2.1-or-later (https://spdx.org/licenses/LGPL-2.1-or-later)
 * PURPOSE:     Class mini-icons and device icons
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "setupapi_private.h"
#include <devguid.h>
#include <devpkey.h>

#define UNKNOWN_MINI_ICON 18
#define MINI_ICON_GAP 2

static const struct
{
    const GUID *Class;
    INT Index;
} MiniIcons[] =
{
    { &GUID_DEVCLASS_COMPUTER, 0 },
    { &GUID_DEVCLASS_SYSTEM, 0 },
    { &GUID_DEVCLASS_DISPLAY, 2 },
    { &GUID_DEVCLASS_MONITOR, 2 },
    { &GUID_DEVCLASS_NET, 3 },
    { &GUID_DEVCLASS_MOUSE, 5 },
    { &GUID_DEVCLASS_KEYBOARD, 6 },
    { &GUID_DEVCLASS_MEDIA, 8 },
    { &GUID_DEVCLASS_FDC, 9 },
    { &GUID_DEVCLASS_HDC, 9 },
    { &GUID_DEVCLASS_PORTS, 10 },
    { &GUID_DEVCLASS_PRINTER, 14 },
    { &GUID_DEVCLASS_NETTRANS, 15 },
    { &GUID_DEVCLASS_NETCLIENT, 16 },
    { &GUID_DEVCLASS_NETSERVICE, 17 },
    { &GUID_DEVCLASS_UNKNOWN, UNKNOWN_MINI_ICON },
};

BOOL
SETUP_FindMiniIcon(
    IN CONST GUID *ClassGuid OPTIONAL,
    OUT PINT Index)
{
    DWORD i;

    for (i = 0; ClassGuid && i < ARRAYSIZE(MiniIcons); i++)
    {
        if (IsEqualGUID(ClassGuid, MiniIcons[i].Class))
        {
            *Index = MiniIcons[i].Index;
            return TRUE;
        }
    }
    *Index = UNKNOWN_MINI_ICON;
    return FALSE;
}

/***********************************************************************
 *              SetupDiGetClassBitmapIndex (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiGetClassBitmapIndex(
    IN CONST GUID *ClassGuid OPTIONAL,
    OUT PINT MiniIconIndex)
{
    TRACE("%s %p\n", debugstr_guid(ClassGuid), MiniIconIndex);

    if (!MiniIconIndex)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!SETUP_FindMiniIcon(ClassGuid, MiniIconIndex))
    {
        SetLastError(ERROR_NO_DEVICE_ICON);
        return FALSE;
    }
    return TRUE;
}

/***********************************************************************
 *              SetupDiDrawMiniIcon (SETUPAPI.@)
 */
INT WINAPI
SetupDiDrawMiniIcon(
    IN HDC hdc,
    IN RECT rc,
    IN INT MiniIconIndex,
    IN DWORD Flags)
{
    const GUID *Class = NULL;
    INT Width = GetSystemMetrics(SM_CXSMICON), Height = GetSystemMetrics(SM_CYSMICON), Top;
    HBRUSH Background = NULL;
    HICON Icon;
    DWORD i;
    BOOL ret;

    TRACE("%p %s %d %lx\n", hdc, wine_dbgstr_rect(&rc), MiniIconIndex, Flags);

    for (i = 0; i < ARRAYSIZE(MiniIcons) && !Class; i++)
    {
        if (MiniIcons[i].Index == MiniIconIndex)
            Class = MiniIcons[i].Class;
    }

    Top = rc.top + (rc.bottom - rc.top - Height) / 2;
    if (Flags & DMI_USERECT)
    {
        Width = rc.right - rc.left;
        Height = rc.bottom - rc.top;
        Top = rc.top;
    }
    if (Width <= 0 || Height <= 0)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    Icon = SETUP_LoadClassIconSize(Class, Width, Height);
    if (!Icon)
        return 0;
    if (!(Flags & DMI_MASK))
        Background = GetSysColorBrush((Flags & DMI_BKCOLOR) ? HIWORD(Flags) : COLOR_WINDOW);
    ret = DrawIconEx(hdc, rc.left, Top, Icon, Width, Height, 0, Background, (Flags & DMI_MASK) ? DI_MASK : DI_NORMAL);
    DestroyIcon(Icon);

    /* TODO: INFO_NEEDED: the gap Windows 11 leaves between the mini-icon and the text */
    return ret ? Width + MINI_ICON_GAP : 0;
}

static HICON
LoadIconSpecifier(
    IN PWSTR Specifier,
    IN UINT Width,
    IN UINT Height)
{
    WCHAR Path[MAX_PATH];
    PWSTR Comma, End;
    HICON Icon = NULL;
    LONG Index = 0;
    UINT Count;
    DWORD Length;

    if (*Specifier == L'@')
        Specifier++;
    Comma = wcsrchr(Specifier, L',');
    if (Comma)
    {
        Index = wcstol(Comma + 1, &End, 10);
        if (End == Comma + 1 || *End)
            Index = 0;
        else
            *Comma = UNICODE_NULL;
    }

    Length = ExpandEnvironmentStringsW(Specifier, Path, ARRAYSIZE(Path));
    if (!Length || Length > ARRAYSIZE(Path))
        return NULL;
    Count = PrivateExtractIconsW(Path, Index, Width, Height, &Icon, NULL, 1, LR_DEFAULTCOLOR);
    return Count == 0 || Count == (UINT)-1 ? NULL : Icon;
}

static HICON
LoadPackageIcon(
    IN HDEVINFO DeviceInfoSet,
    IN PSP_DEVINFO_DATA DeviceInfoData,
    IN UINT Width,
    IN UINT Height)
{
    DEVPROPTYPE Type;
    PWSTR List;
    DWORD Size = 0;
    HICON Icon = NULL;

    if (SetupDiGetDevicePropertyW(DeviceInfoSet, DeviceInfoData, &DEVPKEY_DrvPkg_Icon, &Type, NULL, 0, &Size, 0) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || Type != DEVPROP_TYPE_STRING_LIST)
    {
        return NULL;
    }
    List = MyMalloc(Size + sizeof(WCHAR));
    if (!List)
        return NULL;
    if (SetupDiGetDevicePropertyW(DeviceInfoSet, DeviceInfoData, &DEVPKEY_DrvPkg_Icon, &Type, (PBYTE)List, Size, NULL, 0) &&
        Type == DEVPROP_TYPE_STRING_LIST)
    {
        List[Size / sizeof(WCHAR)] = UNICODE_NULL;
        if (*List)
            Icon = LoadIconSpecifier(List, Width, Height);
    }
    MyFree(List);
    return Icon;
}

/***********************************************************************
 *              SetupDiLoadDeviceIcon (SETUPAPI.@)
 */
BOOL WINAPI
SetupDiLoadDeviceIcon(
    IN HDEVINFO DeviceInfoSet,
    IN PSP_DEVINFO_DATA DeviceInfoData,
    IN UINT cxIcon,
    IN UINT cyIcon,
    IN DWORD Flags,
    OUT HICON *hIcon)
{
    struct DeviceInfoSet *Set = (struct DeviceInfoSet *)DeviceInfoSet;
    struct DeviceInfo *Device;

    TRACE("%p %p %u %u %lx %p\n", DeviceInfoSet, DeviceInfoData, cxIcon, cyIcon, Flags, hIcon);

    if (!Set || DeviceInfoSet == INVALID_HANDLE_VALUE || Set->magic != SETUP_DEVICE_INFO_SET_MAGIC)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (!DeviceInfoData || DeviceInfoData->cbSize != sizeof(*DeviceInfoData) || !DeviceInfoData->Reserved || !hIcon)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (Flags)
    {
        SetLastError(ERROR_INVALID_FLAGS);
        return FALSE;
    }
    Device = (struct DeviceInfo *)DeviceInfoData->Reserved;
    if (Device->set != Set)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    *hIcon = LoadPackageIcon(DeviceInfoSet, DeviceInfoData, cxIcon, cyIcon);
    if (!*hIcon)
        *hIcon = SETUP_LoadClassIconSize(&Device->ClassGuid, cxIcon, cyIcon);
    return *hIcon != NULL;
}
