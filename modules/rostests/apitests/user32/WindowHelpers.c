/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for small window, menu and drawing functions of user32
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wingdi.h>
#include <winuser.h>
#include <winnls.h>

#define FAILS(Call, Error) \
    do { SetLastError(0); ok(!(Call), "%s succeeded\n", #Call); ok(GetLastError() == (Error), "%s: error %lu\n", #Call, GetLastError()); } while (0)

static HWND Window;

static BOOL CALLBACK OnProperty(HWND Owner, LPCSTR Name, HANDLE Data)
{
    ok(Owner == Window && Data == (HANDLE)0x77 && !strcmp(Name, "WindowHelpers"), "%s: %p\n", Name, Data);
    return 5;
}

static BOOL CALLBACK OnPropertyEx(HWND Owner, LPSTR Name, HANDLE Data, ULONG_PTR Parameter)
{
    ok(Owner == Window && Data == (HANDLE)0x77 && !strcmp(Name, "WindowHelpers"), "%s: %p\n", Name, Data);
    return (BOOL)Parameter;
}

static HWND AddChild(LPCWSTR Class, LPCWSTR Text, DWORD Style, int x, int Id)
{
    return CreateWindowW(Class, Text, WS_CHILD | Style, x, 10, 40, 20, Window, (HMENU)(ULONG_PTR)Id, NULL, NULL);
}

static void TestWindows(void)
{
    HWND Radio[3], Hidden, Disabled;
    WCHAR Text[32];
    POINT Point = { 60, 15 };
    int i;

    for (i = 0; i < 3; i++) Radio[i] = AddChild(L"button", L"r", WS_VISIBLE | BS_RADIOBUTTON, 10 + 50 * i, 100 + i);
    ok(CheckRadioButton(Window, 100, 102, 101), "error %lu\n", GetLastError());
    ok(!SendMessageW(Radio[0], BM_GETCHECK, 0, 0) && SendMessageW(Radio[1], BM_GETCHECK, 0, 0) && !SendMessageW(Radio[2], BM_GETCHECK, 0, 0), "another button\n");
    ok(CheckRadioButton(Window, 100, 102, 102), "error %lu\n", GetLastError());
    ok(!SendMessageW(Radio[0], BM_GETCHECK, 0, 0) && !SendMessageW(Radio[1], BM_GETCHECK, 0, 0) && SendMessageW(Radio[2], BM_GETCHECK, 0, 0), "another button\n");

    ok(ChildWindowFromPoint(Window, Point) == Radio[1], "another child\n");
    ok(ChildWindowFromPointEx(Window, Point, CWP_ALL) == Radio[1], "another child\n");
    Hidden = AddChild(L"static", L"h", 0, 160, 110);
    Disabled = AddChild(L"static", L"d", WS_VISIBLE | WS_DISABLED, 210, 111);
    Point.x = 170;
    ok(ChildWindowFromPoint(Window, Point) == Hidden, "the hidden child was skipped\n");
    ok(ChildWindowFromPointEx(Window, Point, CWP_SKIPINVISIBLE) == Window, "the hidden child was found\n");
    Point.x = 220;
    ok(ChildWindowFromPointEx(Window, Point, CWP_SKIPDISABLED) == Window, "the disabled child was found\n");
    ok(ChildWindowFromPointEx(Window, Point, CWP_SKIPINVISIBLE) == Disabled, "the disabled child was skipped\n");
    Point.x = -5;
    ok(ChildWindowFromPoint(Window, Point) == NULL, "a child outside of the window\n");

    ok(SetDlgItemTextA(Window, 111, "ansi text"), "error %lu\n", GetLastError());
    GetWindowTextW(Disabled, Text, 32);
    ok_wstr(Text, L"ansi text");
    ok_int(GetWindowTextLengthA(Disabled), 9);
    ok(!SetDlgItemTextA(Window, 999, "x"), "a missing item: succeeded\n");

    ok_int(GetWindowContextHelpId(Window), 0);
    ok(SetWindowContextHelpId(Window, 4321), "error %lu\n", GetLastError());
    ok_int(GetWindowContextHelpId(Window), 4321);
    FAILS(SetWindowContextHelpId((HWND)0x1235, 1), ERROR_INVALID_WINDOW_HANDLE);

    /* -1 without a property, else what the callback returned last */
    ok_int(EnumPropsA(Window, OnProperty), -1);
    SetPropW(Window, L"WindowHelpers", (HANDLE)0x77);
    ok_int(EnumPropsA(Window, OnProperty), 5);
    ok_int(EnumPropsExA(Window, OnPropertyEx, 9), 9);
    RemovePropW(Window, L"WindowHelpers");

    ok(GetClassWord(Window, GCW_ATOM) >= 0xc000, "no atom\n");

    /* The previous value is returned */
    SetMessageExtraInfo(0x55);
    ok_hex(SetMessageExtraInfo(0x66), 0x55);
    ok_hex(GetMessageExtraInfo(), 0x66);
}

static void TestMenus(void)
{
    HMENU Menu = CreateMenu(), Sub = CreatePopupMenu();
    LASTINPUTINFO Input = { sizeof(Input) };
    MENUITEMINFOW Info = { sizeof(Info), MIIM_CHECKMARKS };
    HBITMAP Bitmap = CreateBitmap(8, 8, 1, 1, NULL);
    LONG Size = GetMenuCheckMarkDimensions();

    ok(LOWORD(Size) == GetSystemMetrics(SM_CXMENUCHECK) && HIWORD(Size) == GetSystemMetrics(SM_CYMENUCHECK), "%d x %d\n", LOWORD(Size), HIWORD(Size));
    ok_int(GetMenuContextHelpId(Menu), 0);
    ok(SetMenuContextHelpId(Menu, 765), "error %lu\n", GetLastError());
    ok_int(GetMenuContextHelpId(Menu), 765);
    FAILS(SetMenuContextHelpId((HMENU)0x1235, 1), ERROR_INVALID_MENU_HANDLE);

    AppendMenuW(Sub, MF_STRING, 10, L"a");
    ok(SetMenuItemBitmaps(Sub, 10, MF_BYCOMMAND, NULL, Bitmap), "error %lu\n", GetLastError());
    ok(GetMenuItemInfoW(Sub, 10, FALSE, &Info), "error %lu\n", GetLastError());
    ok(Info.hbmpChecked == Bitmap && !Info.hbmpUnchecked, "%p, %p\n", Info.hbmpChecked, Info.hbmpUnchecked);
    ok(!SetMenuItemBitmaps(Sub, 99, MF_BYCOMMAND, NULL, Bitmap), "a missing item was changed\n");
    ok(ChangeMenuW(Sub, 0, L"b", 11, MF_APPEND | MF_STRING), "error %lu\n", GetLastError());
    ok_int(GetMenuItemCount(Sub), 2);
    ok(ChangeMenuA(Sub, 10, NULL, 0, MF_DELETE | MF_BYCOMMAND), "error %lu\n", GetLastError());
    ok_int(GetMenuItemID(Sub, 0), 11);
    DestroyMenu(Sub);
    DestroyMenu(Menu);
    DeleteObject(Bitmap);

    ok(GetLastInputInfo(&Input), "error %lu\n", GetLastError());
    ok((LONG)(GetTickCount() - Input.dwTime) >= 0, "the last input is in the future\n");
    Input.cbSize = 4;
    ok(!GetLastInputInfo(&Input), "a wrong size was accepted\n");
}

/* Uses the clipboard only when it is empty and leaves it empty */
static void TestClipboard(void)
{
    UINT Formats[] = { CF_BITMAP, CF_UNICODETEXT };
    HGLOBAL Memory;

    if (!OpenClipboard(Window))
    {
        skip("The clipboard is in use\n");
        return;
    }
    if (CountClipboardFormats())
    {
        skip("The clipboard has data of the user\n");
        CloseClipboard();
        return;
    }
    /* 0: the clipboard is empty, -1: it has none of the formats */
    ok_int(GetPriorityClipboardFormat(Formats, 2), 0);
    EmptyClipboard();
    Memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 4);
    ok(SetClipboardData(CF_UNICODETEXT, Memory) != NULL, "error %lu\n", GetLastError());
    ok_int(GetPriorityClipboardFormat(Formats, 2), CF_UNICODETEXT);
    ok_int(GetPriorityClipboardFormat(Formats, 1), -1);
    EmptyClipboard();
    CloseClipboard();
}

/* Pixels that are not white between two columns */
static int CountDots(HDC Dc, int Left, int Right)
{
    int x, y, Count = 0;

    for (y = 0; y < 20; y++)
        for (x = Left; x < Right; x++) Count += GetPixel(Dc, x, y) != RGB(255, 255, 255);
    return Count;
}

static void TestDrawing(void)
{
    HDC Dc = CreateCompatibleDC(NULL);
    BITMAPINFO Info = { { sizeof(BITMAPINFOHEADER), 100, -20, 1, 32 } };
    void *Bits;
    HBITMAP Bitmap = CreateDIBSection(Dc, &Info, DIB_RGB_COLORS, &Bits, NULL, 0), Old = SelectObject(Dc, Bitmap);
    HBRUSH Brush = CreateSolidBrush(RGB(255, 0, 0));
    RECT Rect = { 2, 2, 12, 12 };
    INT Stop = 50;
    SIZE Letter;
    LONG Size;

    /* A frame of one pixel; the right and lower edge are outside of the rectangle */
    PatBlt(Dc, 0, 0, 100, 20, WHITENESS);
    ok(FrameRect(Dc, &Rect, Brush), "error %lu\n", GetLastError());
    ok_hex(GetPixel(Dc, 2, 2), RGB(255, 0, 0));
    ok_hex(GetPixel(Dc, 11, 11), RGB(255, 0, 0));
    ok_hex(GetPixel(Dc, 3, 3), RGB(255, 255, 255));
    ok_hex(GetPixel(Dc, 12, 12), RGB(255, 255, 255));

    /* Drawn with XOR: the second call removes it */
    PatBlt(Dc, 0, 0, 100, 20, WHITENESS);
    ok(DrawFocusRect(Dc, &Rect), "error %lu\n", GetLastError());
    ok(GetPixel(Dc, 2, 2) != GetPixel(Dc, 3, 2), "no dots\n");
    ok(DrawFocusRect(Dc, &Rect), "error %lu\n", GetLastError());
    ok_hex(GetPixel(Dc, 2, 2), RGB(255, 255, 255));
    ok_hex(GetPixel(Dc, 3, 2), RGB(255, 255, 255));

    GetTextExtentPoint32W(Dc, L"b", 1, &Letter);
    Size = GetTabbedTextExtentW(Dc, L"a\tb", 3, 1, &Stop);
    ok_int(LOWORD(Size), 50 + Letter.cx);
    ok_int(HIWORD(Size), Letter.cy);
    /* The second letter starts at the tab stop */
    ok_int(TabbedTextOutW(Dc, 0, 0, L"a\tb", 3, 1, &Stop, 0), Size);
    ok(CountDots(Dc, 0, 20) && !CountDots(Dc, 25, 45) && CountDots(Dc, 50, 50 + Letter.cx), "the text is not there\n");
    PatBlt(Dc, 0, 0, 100, 20, WHITENESS);
    ok_int(TabbedTextOutA(Dc, 0, 0, "a\tb", 3, 1, &Stop, 0), Size);
    ok(CountDots(Dc, 0, 20) && !CountDots(Dc, 25, 45) && CountDots(Dc, 50, 50 + Letter.cx), "the text is not there\n");

    SelectObject(Dc, Old);
    DeleteObject(Bitmap);
    DeleteObject(Brush);
    DeleteDC(Dc);
}

START_TEST(WindowHelpers)
{
    WNDCLASSW Class = { 0 };

    Class.lpfnWndProc = DefWindowProcW;
    Class.lpszClassName = L"WindowHelpers class";
    RegisterClassW(&Class);
    Window = CreateWindowW(Class.lpszClassName, NULL, WS_POPUP, 0, 0, 300, 100, NULL, NULL, NULL, NULL);
    TestWindows();
    TestMenus();
    TestClipboard();
    TestDrawing();
    DestroyWindow(Window);
}
