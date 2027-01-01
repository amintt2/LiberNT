/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Class mini-icons and device icons
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <initguid.h>
#include <devguid.h>
#include <setupapi.h>

#define BACK_COLOR RGB(255, 0, 255)

static DWORD
CountChanged(HDC Dc, const RECT *Area)
{
    DWORD Changed = 0;
    LONG x, y;

    for (y = Area->top; y < Area->bottom; y++)
        for (x = Area->left; x < Area->right; x++)
            Changed += GetPixel(Dc, x, y) != BACK_COLOR;
    return Changed;
}

static VOID
TestDraw(VOID)
{
    RECT All = { 0, 0, 64, 64 }, Target = { 10, 10, 50, 50 }, Right = { 50, 0, 64, 64 };
    HBRUSH Brush = CreateSolidBrush(BACK_COLOR);
    HDC Screen = GetDC(NULL), Dc = CreateCompatibleDC(Screen);
    HBITMAP Bitmap = CreateCompatibleBitmap(Screen, 64, 64);
    HGDIOBJ Old = SelectObject(Dc, Bitmap);
    DWORD Small, Large;
    INT Offset;

    FillRect(Dc, &All, Brush);
    Offset = SetupDiDrawMiniIcon(Dc, Target, 5, 0);
    ok(Offset >= GetSystemMetrics(SM_CXSMICON), "Offset %d, error 0x%lx\n", Offset, GetLastError());
    Small = CountChanged(Dc, &All);
    ok(Small > 0, "Nothing was drawn\n");
    ok(GetPixel(Dc, 5, 5) == BACK_COLOR && !CountChanged(Dc, &Right), "Drawn outside the rectangle\n");

    FillRect(Dc, &All, Brush);
    Offset = SetupDiDrawMiniIcon(Dc, Target, 5, DMI_USERECT);
    ok(Offset >= 40, "Stretched offset %d, error 0x%lx\n", Offset, GetLastError());
    Large = CountChanged(Dc, &All);
    ok(Large > Small, "Stretched icon has %lu pixels, the small one %lu\n", Large, Small);
    ok(!CountChanged(Dc, &Right), "Stretched outside the rectangle\n");

    ok(SetupDiDrawMiniIcon(NULL, Target, 5, 0) == 0, "Drawn without a device context\n");

    SelectObject(Dc, Old);
    DeleteObject(Bitmap);
    DeleteDC(Dc);
    ReleaseDC(NULL, Screen);
    DeleteObject(Brush);
}

static VOID
TestDeviceIcon(VOID)
{
    SP_DEVINFO_DATA Device = { sizeof(Device) };
    HICON Icon = NULL;
    ICONINFO Info;
    BITMAP Bitmap;
    HDEVINFO Set;
    BOOL Ret;

    Set = SetupDiCreateDeviceInfoList(NULL, NULL);
    ok(Set != INVALID_HANDLE_VALUE, "SetupDiCreateDeviceInfoList: 0x%lx\n", GetLastError());
    Ret = SetupDiCreateDeviceInfoW(Set, L"ROOT\\LNTMINIICON\\0000", &GUID_DEVCLASS_MOUSE, NULL, NULL, 0, &Device);
    ok(Ret, "SetupDiCreateDeviceInfoW: 0x%lx\n", GetLastError());
    if (Ret)
    {
        SetLastError(0xdeadbeef);
        Ret = SetupDiLoadDeviceIcon(Set, &Device, 48, 48, 1, &Icon);
        ok(!Ret, "Flags 1 accepted\n");
        Ret = SetupDiLoadDeviceIcon(Set, &Device, 48, 48, 0, &Icon);
        ok(Ret && Icon, "SetupDiLoadDeviceIcon: ret %d icon %p error 0x%lx\n", Ret, Icon, GetLastError());
        if (Ret && GetIconInfo(Icon, &Info))
        {
            ok(GetObjectW(Info.hbmMask, sizeof(Bitmap), &Bitmap) && Bitmap.bmWidth == 48, "Icon width %ld\n",
               Bitmap.bmWidth);
            DeleteObject(Info.hbmMask);
            DeleteObject(Info.hbmColor);
        }
        if (Icon)
            DestroyIcon(Icon);
    }
    SetLastError(0xdeadbeef);
    ok(!SetupDiLoadDeviceIcon(INVALID_HANDLE_VALUE, &Device, 16, 16, 0, &Icon) && GetLastError() == ERROR_INVALID_HANDLE,
       "Invalid set: error 0x%lx\n", GetLastError());
    SetupDiDestroyDeviceInfoList(Set);
}

START_TEST(MiniIcons)
{
    static const struct { const GUID *Class; INT Index; } Known[] =
    {
        { &GUID_DEVCLASS_COMPUTER, 0 }, { &GUID_DEVCLASS_DISPLAY, 2 }, { &GUID_DEVCLASS_NET, 3 },
        { &GUID_DEVCLASS_MOUSE, 5 }, { &GUID_DEVCLASS_KEYBOARD, 6 }, { &GUID_DEVCLASS_MEDIA, 8 },
        { &GUID_DEVCLASS_HDC, 9 }, { &GUID_DEVCLASS_PORTS, 10 }, { &GUID_DEVCLASS_PRINTER, 14 },
    };
    static const GUID NoClass = { 0x12345678, 0x1234, 0x1234, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    INT Index, Loaded;
    DWORD i;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Known); i++)
    {
        Index = Loaded = -1;
        Ret = SetupDiGetClassBitmapIndex(Known[i].Class, &Index);
        ok(Ret && Index == Known[i].Index, "%lu: ret %d index %d, expected %d\n", i, Ret, Index, Known[i].Index);
        Ret = SetupDiLoadClassIcon(Known[i].Class, NULL, &Loaded);
        ok(Ret && Loaded == Known[i].Index, "%lu: ret %d loaded index %d, expected %d\n", i, Ret, Loaded, Known[i].Index);
    }

    Index = -1;
    SetLastError(0xdeadbeef);
    Ret = SetupDiGetClassBitmapIndex(NULL, &Index);
    ok(!Ret && GetLastError() == ERROR_NO_DEVICE_ICON && Index == 18, "No class: ret %d error 0x%lx index %d\n", Ret,
       GetLastError(), Index);
    Index = -1;
    SetLastError(0xdeadbeef);
    Ret = SetupDiGetClassBitmapIndex(&NoClass, &Index);
    ok(!Ret && GetLastError() == ERROR_NO_DEVICE_ICON && Index == 18, "Unknown class: ret %d error 0x%lx index %d\n", Ret,
       GetLastError(), Index);

    TestDraw();
    TestDeviceIcon();
}
