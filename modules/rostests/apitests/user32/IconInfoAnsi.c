/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for GetIconInfoExA
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <winnls.h>
#include <tempfile.h>

typedef BOOL (WINAPI *GET_ICON_INFO_A)(HICON, ICONINFOEXA *);

static void TestIcon(GET_ICON_INFO_A pGetIconInfoExA)
{
    static const BYTE And[32 * 4], Xor[32 * 4];
    ICONINFOEXA Info;
    ICONINFOEXW Wide;
    HICON Icon;
    HCURSOR Cursor;
    char Module[MAX_PATH];

    /* A created icon has no module and no resource */
    Icon = CreateIcon(NULL, 32, 32, 1, 1, And, Xor);
    ok(Icon != NULL, "CreateIcon failed\n");
    FillMemory(&Info, sizeof(Info), 0xcc);
    Info.cbSize = sizeof(Info);
    ok(pGetIconInfoExA(Icon, &Info), "Error %lu\n", GetLastError());
    ok(Info.fIcon == TRUE, "fIcon %d\n", Info.fIcon);
    ok(Info.xHotspot == 16 && Info.yHotspot == 16, "Hot spot %lu,%lu\n", Info.xHotspot, Info.yHotspot);
    ok(Info.hbmMask != NULL && Info.hbmColor == NULL, "Bitmaps %p %p\n", Info.hbmMask, Info.hbmColor);
    ok(Info.wResID == 0 && !Info.szModName[0] && !Info.szResName[0], "Resource %u '%s' '%s'\n", Info.wResID, Info.szModName, Info.szResName);
    DeleteObject(Info.hbmMask);
    DestroyIcon(Icon);

    /* A system cursor comes from a numbered resource */
    Cursor = LoadCursorW(NULL, (LPCWSTR)IDC_CROSS);
    ok(Cursor != NULL, "LoadCursor failed\n");
    Info.cbSize = sizeof(Info);
    Wide.cbSize = sizeof(Wide);
    ok(pGetIconInfoExA(Cursor, &Info), "Error %lu\n", GetLastError());
    ok(GetIconInfoExW(Cursor, &Wide), "Error %lu\n", GetLastError());
    ok(Info.fIcon == FALSE, "fIcon %d\n", Info.fIcon);
    ok(Info.xHotspot == Wide.xHotspot && Info.yHotspot == Wide.yHotspot, "Hot spot %lu,%lu\n", Info.xHotspot, Info.yHotspot);
    ok(Info.wResID == Wide.wResID, "Resource %u, not %u\n", Info.wResID, Wide.wResID);
    WideCharToMultiByte(CP_ACP, 0, Wide.szModName, -1, Module, sizeof(Module), NULL, NULL);
    ok(!strcmp(Info.szModName, Module), "Module '%s', not '%s'\n", Info.szModName, Module);
    DeleteObject(Info.hbmMask);
    DeleteObject(Info.hbmColor);
    DeleteObject(Wide.hbmMask);
    DeleteObject(Wide.hbmColor);

    Info.cbSize = sizeof(Info) - 1;
    SetLastError(0xdeadbeef);
    ok(!pGetIconInfoExA(Cursor, &Info), "A wrong size was accepted\n");
    ok(GetLastError() == ERROR_INVALID_PARAMETER, "Error %lu\n", GetLastError());
    Info.cbSize = sizeof(Info);
    SetLastError(0xdeadbeef);
    ok(!pGetIconInfoExA((HICON)0xdead, &Info), "A wrong handle was accepted\n");
    ok(GetLastError() == ERROR_INVALID_CURSOR_HANDLE, "Error %lu\n", GetLastError());
}

#pragma pack(push, 2)
typedef struct _ICON_GROUP
{
    WORD Reserved, Type, Count;
    BYTE Width, Height, Colors, Unused;
    WORD Planes, BitCount;
    DWORD Size;
    WORD Id;
} ICON_GROUP;
#pragma pack(pop)

typedef struct _ICON_IMAGE
{
    BITMAPINFOHEADER Header;
    RGBQUAD Colors[2];
    BYTE Xor[32 * 4], And[32 * 4];
} ICON_IMAGE;

/* 200 characters fit into szResName, their 400 or more bytes do not */
static void TestLongName(GET_ICON_INFO_A pGetIconInfoExA)
{
    static ICON_IMAGE Image = { { sizeof(BITMAPINFOHEADER), 32, 64, 1, 1 } };
    ICON_GROUP Group = { 0, 1, 1, 32, 32, 2, 0, 1, 1, sizeof(Image), 1 };
    WCHAR Name[201], Source[MAX_PATH], Folder[MAX_PATH], File[MAX_PATH];
    DWORD Before, After, Length;
    ICONINFOEXW Wide;
    ICONINFOEXA Info;
    HMODULE Module;
    HANDLE Update;
    HICON Icon;
    BOOL Ret;
    int i;

    if (WideCharToMultiByte(CP_ACP, 0, L"\x3042", 1, NULL, 0, NULL, NULL) < 2)
    {
        skip("The ANSI code page has no characters of two bytes\n");
        return;
    }
    for (i = 0; i < 200; i++) Name[i] = 0x3042;
    Name[200] = 0;
    Length = GetSystemDirectoryW(Source, MAX_PATH - 16);
    ok(Length && Length < MAX_PATH - 16, "The system directory has %lu characters, error %lu\n", Length, GetLastError());
    if (!Length || Length >= MAX_PATH - 16)
        return;
    lstrcatW(Source, L"\\version.dll");
    if (!CreateTestFolder(L"IconInfo", 16, Folder))
        return;
    lstrcpyW(File, Folder);
    lstrcatW(File, L"\\module.dll");
    Ret = CopyFileW(Source, File, TRUE);
    ok(Ret, "Error %lu\n", GetLastError());
    Update = Ret ? BeginUpdateResourceW(File, FALSE) : NULL;
    ok(Update != NULL, "Error %lu\n", GetLastError());
    if (!Update)
        goto Cleanup;
    ok(UpdateResourceW(Update, (LPCWSTR)RT_GROUP_ICON, Name, 0, &Group, sizeof(Group)), "Error %lu\n", GetLastError());
    ok(UpdateResourceW(Update, (LPCWSTR)RT_ICON, MAKEINTRESOURCEW(1), 0, &Image, sizeof(Image)), "Error %lu\n", GetLastError());
    ok(EndUpdateResourceW(Update, FALSE), "Error %lu\n", GetLastError());

    Module = LoadLibraryExW(File, NULL, DONT_RESOLVE_DLL_REFERENCES);
    ok(Module != NULL, "Error %lu\n", GetLastError());
    if (!Module)
        goto Cleanup;
    Icon = LoadIconW(Module, Name);
    ok(Icon != NULL, "Error %lu\n", GetLastError());
    Wide.cbSize = sizeof(Wide);
    ok(GetIconInfoExW(Icon, &Wide), "Error %lu\n", GetLastError());
    ok(!wcscmp(Wide.szResName, Name), "Another name with %Iu characters\n", wcslen(Wide.szResName));
    DeleteObject(Wide.hbmMask);
    DeleteObject(Wide.hbmColor);

    Before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (i = 0; i < 10; i++)
    {
        Info.cbSize = sizeof(Info);
        ok(!pGetIconInfoExA(Icon, &Info), "A name that does not fit was accepted\n");
    }
    After = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    ok(Before != 0 && After == Before, "%lu, then %lu GDI objects\n", Before, After);
    FreeLibrary(Module);

Cleanup:
    if (Ret)
        ok(DeleteFileW(File), "Error %lu\n", GetLastError());
    ok(RemoveDirectoryW(Folder), "Error %lu\n", GetLastError());
}

START_TEST(IconInfoAnsi)
{
    GET_ICON_INFO_A pGetIconInfoExA = (GET_ICON_INFO_A)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetIconInfoExA");

    ok(pGetIconInfoExA != NULL, "GetIconInfoExA is not exported\n");
    if (!pGetIconInfoExA)
        return;
    TestIcon(pGetIconInfoExA);
    TestLongName(pGetIconInfoExA);
}
