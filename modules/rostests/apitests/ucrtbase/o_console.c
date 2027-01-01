/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the console functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <conio.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include <wincon.h>
#include <winuser.h>
#include "o_state.h"

/* No public source describes these functions, so their expectations are not verified: the __conio_common functions. */

typedef int (__cdecl *VCPRINTF)(unsigned __int64, const char *, _locale_t, va_list);
typedef int (__cdecl *VCWPRINTF)(unsigned __int64, const wchar_t *, _locale_t, va_list);
typedef int (__cdecl *GETCH)(void);
typedef wint_t (__cdecl *GETWCH)(void);
typedef int (__cdecl *PUTCH)(int);
typedef wint_t (__cdecl *PUTWCH)(wchar_t);
typedef wint_t (__cdecl *UNGETWCH)(wint_t);
typedef char *(__cdecl *CGETS)(char *);
typedef wchar_t *(__cdecl *CGETWS)(wchar_t *);

static HANDLE Input, Output;

static int Print(VCPRINTF pfn, unsigned __int64 Options, const char *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = pfn(Options, Format, NULL, Arguments);
    va_end(Arguments);
    return Result;
}

static int PrintWide(VCWPRINTF pfn, unsigned __int64 Options, const wchar_t *Format, ...)
{
    va_list Arguments;
    int Result;

    va_start(Arguments, Format);
    Result = pfn(Options, Format, NULL, Arguments);
    va_end(Arguments);
    return Result;
}

static void Home(void)
{
    COORD Zero = { 0, 0 };
    DWORD Count;

    FillConsoleOutputCharacterW(Output, L' ', 200, Zero, &Count);
    SetConsoleCursorPosition(Output, Zero);
}

/* The text at the top left corner of the screen */
static void CheckScreen(const char *Name, const wchar_t *Expected)
{
    wchar_t Text[20] = L"";
    COORD Zero = { 0, 0 };
    DWORD Count = 0;
    size_t Length = wcslen(Expected);

    ReadConsoleOutputCharacterW(Output, Text, 19, Zero, &Count);
    ok(Count == 19 && !wcsncmp(Text, Expected, Length) && Text[Length] == L' ', "%s: the screen shows \"%ls\", expected \"%ls\"\n", Name, Text, Expected);
}

static void Type(const wchar_t *Text)
{
    INPUT_RECORD Record = { KEY_EVENT };
    DWORD Count;

    FlushConsoleInputBuffer(Input);
    for (; *Text; Text++)
    {
        SHORT Key = VkKeyScanW(*Text);

        Record.Event.KeyEvent.bKeyDown = TRUE;
        Record.Event.KeyEvent.wRepeatCount = 1;
        Record.Event.KeyEvent.wVirtualKeyCode = LOBYTE(Key);
        Record.Event.KeyEvent.wVirtualScanCode = (WORD)MapVirtualKeyW(LOBYTE(Key), MAPVK_VK_TO_VSC);
        Record.Event.KeyEvent.uChar.UnicodeChar = *Text;
        WriteConsoleInputW(Input, &Record, 1, &Count);
        Record.Event.KeyEvent.bKeyDown = FALSE;
        WriteConsoleInputW(Input, &Record, 1, &Count);
    }
}

/* _cgets leaves the line feed of the line it read */
static void EndLine(void)
{
    wchar_t Rest[2];
    size_t Size;

    Type(L"\r");
    _cgetws_s(Rest, 2, &Size);
}

static void TestConsole(void)
{
    BOTH_TYPE(PUTCH, "_putch", "_o__putch",
        Home();
        ok_int(pfn('a'), 'a');
        ok_int(pfn('b'), 'b');
        CheckScreen(Name, L"ab"));
    BOTH_TYPE(GETCH, "_getch", "_o__getch",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L""));
    BOTH_TYPE(GETCH, "_getche", "_o__getche",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L"xy"));
    BOTH_TYPE(PUTCH, "_ungetch", "_o__ungetch",
        FlushConsoleInputBuffer(Input);
        ok_int(pfn('q'), 'q');
        ok_int(pfn(EOF), EOF);
        ok_int(_getch(), 'q'));
    BOTH_TYPE(PUTCH, "_putch_nolock", "_o__putch_nolock",
        Home();
        ok_int(pfn('a'), 'a');
        ok_int(pfn('b'), 'b');
        CheckScreen(Name, L"ab"));
    BOTH_TYPE(GETCH, "_getch_nolock", "_o__getch_nolock",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L""));
    BOTH_TYPE(GETCH, "_getche_nolock", "_o__getche_nolock",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L"xy"));
    BOTH_TYPE(PUTCH, "_ungetch_nolock", "_o__ungetch_nolock",
        FlushConsoleInputBuffer(Input);
        ok_int(pfn('q'), 'q');
        ok_int(pfn(EOF), EOF);
        ok_int(_getch(), 'q'));
    BOTH(_cputs, "_cputs", "_o__cputs",
        Home();
        ok_int(pfn("abc"), 0);
        CheckScreen(Name, L"abc");
        errno = 0;
        ok_int(pfn(NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCPRINTF, "__conio_common_vcprintf", "_o___conio_common_vcprintf",
        Home();
        ok_int(Print(pfn, 0, "%d %s", 7, "x"), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(Print(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCPRINTF, "__conio_common_vcprintf_s", "_o___conio_common_vcprintf_s",
        Home();
        ok_int(Print(pfn, 0, "%d %s", 7, "x"), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(Print(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCPRINTF, "__conio_common_vcprintf_p", "_o___conio_common_vcprintf_p",
        Home();
        ok_int(Print(pfn, 0, "%2$d %1$s", "x", 7), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(Print(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCPRINTF, "__conio_common_vcscanf", "_o___conio_common_vcscanf",
        int Value = 0;
        Type(L"42 ");
        ok_int(Print(pfn, 0, "%d", &Value), 1);
        ok_int(Value, 42);
        ok_int(_getch(), ' '));
    BOTH_TYPE(CGETS, "_cgets", "_o__cgets",
        char Buffer[12] = { 9 };
        Type(L"abc\r");
        ok_ptr_eq(pfn(Buffer), Buffer + 2);
        ok_int(Buffer[1], 3);
        ok_a(Buffer + 2, "abc");
        EndLine());
    BOTH(_cgets_s, "_cgets_s", "_o__cgets_s",
        char Buffer[12];
        size_t Size = 0;
        Type(L"abc\r");
        ok_int(pfn(Buffer, 12, &Size), 0);
        ok_int(Size, 3);
        ok_a(Buffer, "abc");
        EndLine();
        ok_int(pfn(NULL, 12, &Size), EINVAL));
    BOTH_TYPE(PUTWCH, "_putwch", "_o__putwch",
        Home();
        ok_int(pfn(L'a'), 'a');
        ok_int(pfn(L'b'), 'b');
        CheckScreen(Name, L"ab"));
    BOTH_TYPE(GETWCH, "_getwch", "_o__getwch",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L""));
    BOTH_TYPE(GETWCH, "_getwche", "_o__getwche",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L"xy"));
    BOTH_TYPE(UNGETWCH, "_ungetwch", "_o__ungetwch",
        FlushConsoleInputBuffer(Input);
        ok_int(pfn(L'q'), 'q');
        ok_int(pfn(L'r'), WEOF);
        ok_int(_getwch(), 'q'));
    BOTH_TYPE(PUTWCH, "_putwch_nolock", "_o__putwch_nolock",
        Home();
        ok_int(pfn(L'a'), 'a');
        ok_int(pfn(L'b'), 'b');
        CheckScreen(Name, L"ab"));
    BOTH_TYPE(GETWCH, "_getwch_nolock", "_o__getwch_nolock",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L""));
    BOTH_TYPE(GETWCH, "_getwche_nolock", "_o__getwche_nolock",
        Home();
        Type(L"xy");
        ok_int(pfn(), 'x');
        ok_int(pfn(), 'y');
        CheckScreen(Name, L"xy"));
    BOTH_TYPE(UNGETWCH, "_ungetwch_nolock", "_o__ungetwch_nolock",
        FlushConsoleInputBuffer(Input);
        ok_int(pfn(L'q'), 'q');
        ok_int(pfn(L'r'), WEOF);
        ok_int(_getwch(), 'q'));
    BOTH(_cputws, "_cputws", "_o__cputws",
        Home();
        ok_int(pfn(L"abc"), 0);
        CheckScreen(Name, L"abc");
        errno = 0;
        ok_int(pfn(NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCWPRINTF, "__conio_common_vcwprintf", "_o___conio_common_vcwprintf",
        Home();
        ok_int(PrintWide(pfn, 0, L"%d %s", 7, L"x"), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(PrintWide(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCWPRINTF, "__conio_common_vcwprintf_s", "_o___conio_common_vcwprintf_s",
        Home();
        ok_int(PrintWide(pfn, 0, L"%d %s", 7, L"x"), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(PrintWide(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCWPRINTF, "__conio_common_vcwprintf_p", "_o___conio_common_vcwprintf_p",
        Home();
        ok_int(PrintWide(pfn, 0, L"%2$d %1$s", L"x", 7), 3);
        CheckScreen(Name, L"7 x");
        errno = 0;
        ok_int(PrintWide(pfn, 0, NULL), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VCWPRINTF, "__conio_common_vcwscanf", "_o___conio_common_vcwscanf",
        int Value = 0;
        Type(L"42 ");
        ok_int(PrintWide(pfn, 0, L"%d", &Value), 1);
        ok_int(Value, 42));
    BOTH_TYPE(CGETWS, "_cgetws", "_o__cgetws",
        wchar_t Buffer[12] = { 9 };
        Type(L"abc\r");
        ok_ptr_eq(pfn(Buffer), Buffer + 2);
        ok_int(Buffer[1], 3);
        ok_w(Buffer + 2, L"abc"));
    BOTH(_cgetws_s, "_cgetws_s", "_o__cgetws_s",
        wchar_t Buffer[12];
        size_t Size = 0;
        Type(L"abc\r");
        ok_int(pfn(Buffer, 12, &Size), 0);
        ok_int(Size, 3);
        ok_w(Buffer, L"abc");
        ok_int(pfn(NULL, 12, &Size), EINVAL));
    BOTH_TYPE(GETCH, "_kbhit", "_o__kbhit",
        FlushConsoleInputBuffer(Input);
        ok_int(pfn(), 0);
        Type(L"x");
        ok(pfn() != 0, "%s: no key\n", Name);
        ok_int(_getch(), 'x');
        ok_int(pfn(), 0));
}

START_TEST(o_console)
{
    _invalid_parameter_handler Previous;
    CONSOLE_SCREEN_BUFFER_INFO Info;
    char **Arguments;

    /* A process with its own console: the one of the test may belong to somebody */
    if (winetest_get_mainargs(&Arguments) < 3)
    {
        RunInChild("o_console", CREATE_NEW_CONSOLE, 60);
        return;
    }
    Input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    Output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    ok(Input != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(Output, &Info), "Cannot open the console\n");
    if (Input != INVALID_HANDLE_VALUE && Output != INVALID_HANDLE_VALUE)
    {
        Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
        TestConsole();
        _set_invalid_parameter_handler(Previous);
    }
    CloseHandle(Input);
    CloseHandle(Output);
}
