/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test for GetIconInfoExA and GetSystemDpiForProcess
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "precomp.h"
#include <winnls.h>

typedef BOOL (WINAPI *GET_ICON_INFO_A)(HICON, ICONINFOEXA *);
typedef UINT (WINAPI *GET_PROCESS_DPI)(HANDLE);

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

static void TestDpi(GET_PROCESS_DPI pGetSystemDpiForProcess)
{
    UINT Dpi = pGetSystemDpiForProcess(GetCurrentProcess()), Expected = USER_DEFAULT_SCREEN_DPI;

    /* The documentation gives 96 for an unaware process and the system DPI for any other one */
    if (GetAwarenessFromDpiAwarenessContext(GetDpiAwarenessContextForProcess(GetCurrentProcess())) != DPI_AWARENESS_UNAWARE)
        Expected = GetDpiForSystem();
    ok(Dpi == Expected, "DPI %u, not %u\n", Dpi, Expected);

    ok(SetProcessDPIAware(), "SetProcessDPIAware failed\n");
    Dpi = pGetSystemDpiForProcess(GetCurrentProcess());
    ok(Dpi == GetDpiForSystem(), "DPI %u, not %u\n", Dpi, GetDpiForSystem());
    ok(pGetSystemDpiForProcess((HANDLE)0xdead) == 0, "A wrong handle has a DPI\n");
}

START_TEST(IconInfoAnsi)
{
    HMODULE User = GetModuleHandleW(L"user32.dll");
    GET_ICON_INFO_A pGetIconInfoExA = (GET_ICON_INFO_A)GetProcAddress(User, "GetIconInfoExA");
    GET_PROCESS_DPI pGetSystemDpiForProcess = (GET_PROCESS_DPI)GetProcAddress(User, "GetSystemDpiForProcess");

    ok(pGetIconInfoExA != NULL, "GetIconInfoExA is not exported\n");
    if (pGetIconInfoExA)
        TestIcon(pGetIconInfoExA);
    ok(pGetSystemDpiForProcess != NULL, "GetSystemDpiForProcess is not exported\n");
    if (pGetSystemDpiForProcess)
        TestDpi(pGetSystemDpiForProcess);
}
