/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The built-in wallpaper follows the light or dark mode, any other background stays
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <string>

typedef wchar_t WCHAR;
typedef const wchar_t *LPCWSTR;
typedef void *HWND;
typedef int BOOL;
typedef unsigned int UINT;
#define TRUE 1
#define MAX_PATH 260
#define CSTR_EQUAL 2
#define _countof(a) (sizeof(a) / sizeof((a)[0]))

static std::wstring Current, Set, Missing;
static bool Slideshow;

static std::wstring CurrentWallpaper() { return Current; }
static bool SlideshowActive() { return Slideshow; }
static void SetWallpaper(HWND, const std::wstring &path) { Set = path; }
static BOOL PathFileExistsW(LPCWSTR path) { return Missing != path; }

static UINT GetWindowsDirectoryW(WCHAR *path, UINT size)
{
    std::wcsncpy(path, L"C:\\Windows", size);
    return 10;
}

static int CompareStringOrdinal(LPCWSTR a, int na, LPCWSTR b, int nb, BOOL)
{
    for (int i = 0; i < na && i < nb; i++)
    {
        if (std::towupper(a[i]) != std::towupper(b[i]))
            return a[i] < b[i] ? 1 : 3;
    }
    return na == nb ? CSTR_EQUAL : na < nb ? 1 : 3;
}

#include "wallpapermode.h"

static int Failures;

static void Check(int line, LPCWSTR from, bool dark, LPCWSTR expected)
{
    Current = from;
    Set.clear();
    MatchWallpaperToMode(dark);
    if (Set != expected)
    {
        std::printf("line %d: got '%ls', expected '%ls'\n", line, Set.c_str(), expected);
        Failures++;
    }
}
#define CHECK(from, dark, expected) Check(__LINE__, from, dark, expected)

int main()
{
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Veil Dark.jpg", false, L"C:\\Windows\\Web\\Wallpaper\\Veil Light.jpg");
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Veil Light.jpg", true, L"C:\\Windows\\Web\\Wallpaper\\Veil Dark.jpg");
    CHECK(L"c:\\windows\\web\\wallpaper\\1080p\\dunes dark.JPG", false, L"c:\\windows\\web\\wallpaper\\1080p\\dunes Light.jpg");
    /* already right, not one of a pair, or not ours */
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Veil Dark.jpg", true, L"");
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Blades.jpg", false, L"");
    CHECK(L"C:\\Users\\me\\Pictures\\Veil Dark.jpg", false, L"");
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\ Dark.jpg", false, L"");
    CHECK(L"", false, L"");
    Missing = L"C:\\Windows\\Web\\Wallpaper\\Veil Light.jpg";
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Veil Dark.jpg", false, L"");
    Missing.clear();
    Slideshow = true;
    CHECK(L"C:\\Windows\\Web\\Wallpaper\\Veil Dark.jpg", false, L"");
    return Failures != 0;
}
