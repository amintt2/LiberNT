/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for GetThemeBitmap and GetThemeStream
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windows.h>
#include <uxtheme.h>
#include <vssym32.h>

START_TEST(GetThemeBitmap)
{
    static const struct
    {
        PCWSTR Class;
        int Part, State;
    } Parts[] =
    {
        {L"BUTTON", BP_PUSHBUTTON, PBS_NORMAL},
        {L"BUTTON", BP_CHECKBOX, CBS_CHECKEDNORMAL},
        {L"WINDOW", WP_CLOSEBUTTON, CBS_NORMAL},
        {L"SCROLLBAR", SBP_ARROWBTN, ABS_UPNORMAL},
    };
    HBITMAP Bitmap, Copy, Second;
    BITMAP Info, CopyInfo;
    HTHEME Theme;
    HRESULT hr;
    void *Stream;
    DWORD Size;
    ULONG i;

    hr = GetThemeBitmap(NULL, BP_PUSHBUTTON, PBS_NORMAL, TMT_DIBDATA, GBF_DIRECT, &Bitmap);
    ok(hr == E_HANDLE, "Got 0x%08lx\n", hr);
    hr = GetThemeStream(NULL, BP_PUSHBUTTON, PBS_NORMAL, TMT_STREAM, &Stream, &Size, NULL);
    ok(hr == E_HANDLE, "Got 0x%08lx\n", hr);

    for (i = 0; i < ARRAYSIZE(Parts); i++)
    {
        int Background = BT_BORDERFILL;

        Theme = OpenThemeData(NULL, Parts[i].Class);
        if (Theme == NULL)
        {
            skip("No theme for %ls\n", Parts[i].Class);
            continue;
        }

        hr = GetThemeBitmap(Theme, Parts[i].Part, Parts[i].State, TMT_HBITMAP, GBF_DIRECT, &Bitmap);
        ok(FAILED(hr), "%ls: got 0x%08lx\n", Parts[i].Class, hr);

        GetThemeEnumValue(Theme, Parts[i].Part, Parts[i].State, TMT_BGTYPE, &Background);
        Bitmap = Copy = NULL;
        hr = GetThemeBitmap(Theme, Parts[i].Part, Parts[i].State, TMT_DIBDATA, GBF_DIRECT, &Bitmap);
        if (Background != BT_IMAGEFILE)
        {
            ok(FAILED(hr), "%ls: got 0x%08lx\n", Parts[i].Class, hr);
            ok(Bitmap == NULL, "%ls: got bitmap %p\n", Parts[i].Class, Bitmap);
            CloseThemeData(Theme);
            continue;
        }
        ok(hr == S_OK, "%ls: got 0x%08lx\n", Parts[i].Class, hr);
        ok(GetObjectW(Bitmap, sizeof(Info), &Info) == sizeof(Info), "%ls: %p is no bitmap\n", Parts[i].Class, Bitmap);

        hr = GetThemeBitmap(Theme, Parts[i].Part, Parts[i].State, 0, GBF_DIRECT, &Second);
        ok(hr == S_OK, "%ls: got 0x%08lx\n", Parts[i].Class, hr);
        ok(Second == Bitmap, "%ls: got %p and %p\n", Parts[i].Class, Second, Bitmap);

        hr = GetThemeBitmap(Theme, Parts[i].Part, Parts[i].State, TMT_DIBDATA, GBF_COPY, &Copy);
        ok(hr == S_OK, "%ls: got 0x%08lx\n", Parts[i].Class, hr);
        ok(Copy != NULL && Copy != Bitmap, "%ls: got copy %p of %p\n", Parts[i].Class, Copy, Bitmap);
        ok(GetObjectW(Copy, sizeof(CopyInfo), &CopyInfo) == sizeof(CopyInfo), "%ls: no copy\n", Parts[i].Class);
        ok(CopyInfo.bmWidth == Info.bmWidth && CopyInfo.bmHeight == Info.bmHeight, "%ls: copy is %ldx%ld, not %ldx%ld\n",
           Parts[i].Class, CopyInfo.bmWidth, CopyInfo.bmHeight, Info.bmWidth, Info.bmHeight);
        ok(DeleteObject(Copy), "%ls: the copy cannot be deleted\n", Parts[i].Class);
        ok(GetObjectW(Bitmap, sizeof(Info), &Info) == sizeof(Info), "%ls: the theme lost %p\n", Parts[i].Class, Bitmap);
        CloseThemeData(Theme);
    }
}
