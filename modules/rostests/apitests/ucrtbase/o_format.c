/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the formatted I/O and standard stream functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>
#include "o_state.h"

/* No public source describes these functions, so their expectations are not verified: the __stdio_common functions. */

#define FILE_NAME "o_format.tmp"
#define OPTIONS _CRT_INTERNAL_PRINTF_STANDARD_ROUNDING
#define SCAN_OPTIONS 0

#undef getchar
#undef putchar
#undef getwchar
#undef putwchar

typedef int (__cdecl *VSPRINTF)(unsigned __int64, char *, size_t, const char *, _locale_t, va_list);
typedef int (__cdecl *VSWPRINTF)(unsigned __int64, wchar_t *, size_t, const wchar_t *, _locale_t, va_list);
typedef int (__cdecl *VSNPRINTF_S)(unsigned __int64, char *, size_t, size_t, const char *, _locale_t, va_list);
typedef int (__cdecl *VSNWPRINTF_S)(unsigned __int64, wchar_t *, size_t, size_t, const wchar_t *, _locale_t, va_list);
typedef int (__cdecl *VFPRINTF)(unsigned __int64, FILE *, const char *, _locale_t, va_list);
typedef int (__cdecl *VFWPRINTF)(unsigned __int64, FILE *, const wchar_t *, _locale_t, va_list);
typedef int (__cdecl *VSSCANF)(unsigned __int64, const char *, size_t, const char *, _locale_t, va_list);
typedef int (__cdecl *VSWSCANF)(unsigned __int64, const wchar_t *, size_t, const wchar_t *, _locale_t, va_list);

typedef char *(__cdecl *GETS)(char *);
typedef char *(__cdecl *GETS_S)(char *, size_t);
typedef wchar_t *(__cdecl *WGETS)(wchar_t *);
typedef wchar_t *(__cdecl *WGETS_S)(wchar_t *, size_t);

#define CALL_VA(Function, Type, Parameters, Last, Call) \
    static int Function Parameters \
    { \
        va_list Arguments; \
        int Result; \
        va_start(Arguments, Last); \
        Result = Call; \
        va_end(Arguments); \
        return Result; \
    }

CALL_VA(PrintS, VSPRINTF, (VSPRINTF pfn, char *Buffer, size_t Size, const char *Format, ...), Format, pfn(OPTIONS, Buffer, Size, Format, NULL, Arguments))
CALL_VA(PrintLegacy, VSPRINTF, (VSPRINTF pfn, char *Buffer, size_t Size, const char *Format, ...), Format, pfn(0, Buffer, Size, Format, NULL, Arguments))
CALL_VA(PrintStandard, VSPRINTF, (VSPRINTF pfn, char *Buffer, size_t Size, const char *Format, ...), Format, pfn(OPTIONS | _CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR, Buffer, Size, Format, NULL, Arguments))
CALL_VA(PrintW, VSWPRINTF, (VSWPRINTF pfn, wchar_t *Buffer, size_t Size, const wchar_t *Format, ...), Format, pfn(OPTIONS, Buffer, Size, Format, NULL, Arguments))
CALL_VA(PrintNS, VSNPRINTF_S, (VSNPRINTF_S pfn, char *Buffer, size_t Size, size_t Count, const char *Format, ...), Format, pfn(OPTIONS, Buffer, Size, Count, Format, NULL, Arguments))
CALL_VA(PrintNW, VSNWPRINTF_S, (VSNWPRINTF_S pfn, wchar_t *Buffer, size_t Size, size_t Count, const wchar_t *Format, ...), Format, pfn(OPTIONS, Buffer, Size, Count, Format, NULL, Arguments))
CALL_VA(PrintF, VFPRINTF, (VFPRINTF pfn, FILE *File, const char *Format, ...), Format, pfn(OPTIONS, File, Format, NULL, Arguments))
CALL_VA(PrintFW, VFWPRINTF, (VFWPRINTF pfn, FILE *File, const wchar_t *Format, ...), Format, pfn(OPTIONS, File, Format, NULL, Arguments))
CALL_VA(ScanS, VSSCANF, (VSSCANF pfn, const char *Text, const char *Format, ...), Format, pfn(SCAN_OPTIONS, Text, (size_t)-1, Format, NULL, Arguments))
CALL_VA(ScanW, VSWSCANF, (VSWSCANF pfn, const wchar_t *Text, const wchar_t *Format, ...), Format, pfn(SCAN_OPTIONS, Text, (size_t)-1, Format, NULL, Arguments))
CALL_VA(ScanF, VFPRINTF, (VFPRINTF pfn, FILE *File, const char *Format, ...), Format, pfn(SCAN_OPTIONS, File, Format, NULL, Arguments))
CALL_VA(ScanFW, VFWPRINTF, (VFWPRINTF pfn, FILE *File, const wchar_t *Format, ...), Format, pfn(SCAN_OPTIONS, File, Format, NULL, Arguments))

static void CheckContent(const char *Name, const char *Expected)
{
    char Buffer[64] = "";
    FILE *File = fopen(FILE_NAME, "rb");

    ok(File != NULL, "%s: the file is not there\n", Name);
    if (File)
    {
        Buffer[fread(Buffer, 1, sizeof(Buffer) - 1, File)] = 0;
        fclose(File);
        ok(!strcmp(Buffer, Expected), "%s: the file holds \"%s\", expected \"%s\"\n", Name, Buffer, Expected);
    }
}

static void PutContent(const char *Content)
{
    FILE *File = fopen(FILE_NAME, "wb");

    if (File)
    {
        fwrite(Content, 1, strlen(Content), File);
        fclose(File);
    }
}

/* A wide character is written unchanged to a file in binary mode */
static void CheckWideContent(const char *Name, const wchar_t *Expected)
{
    wchar_t Buffer[64] = L"";
    FILE *File = fopen(FILE_NAME, "rb");

    ok(File != NULL, "%s: the file is not there\n", Name);
    if (File)
    {
        Buffer[fread(Buffer, sizeof(wchar_t), 63, File)] = 0;
        fclose(File);
        ok(!wcscmp(Buffer, Expected), "%s: the file holds \"%ls\", expected \"%ls\"\n", Name, Buffer, Expected);
    }
}

static void TestFormat(void)
{
    BOTH_TYPE(VSPRINTF, "__stdio_common_vsprintf", "_o___stdio_common_vsprintf",
        char Buffer[40];
        ok_int(PrintS(pfn, Buffer, 40, "%d|%05.1f|%-3x|%s", -7, 2.25, 0xab, "str"), 16);
        ok_a(Buffer, "-7|002.2|ab |str");
        /* Without the option an exact tie is rounded up, as before Windows 10 version 2004 */
        ok_int(PrintLegacy(pfn, Buffer, 40, "%.1f", 2.25), 3);
        ok_a(Buffer, "2.3");
        ok_int(PrintStandard(pfn, Buffer, 3, "%d", 1234), 4);
        ok_a(Buffer, "12");
        ok_int(PrintStandard(pfn, NULL, 0, "%d", 1234), 4));
    BOTH_TYPE(VSPRINTF, "__stdio_common_vsprintf_s", "_o___stdio_common_vsprintf_s",
        char Buffer[40];
        ok_int(PrintS(pfn, Buffer, 40, "%d|%05.1f|%-3x|%s", -7, 2.25, 0xab, "str"), 16);
        ok_a(Buffer, "-7|002.2|ab |str");
        errno = 0;
        ok_int(PrintS(pfn, Buffer, 3, "%d", 1234), -1);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(PrintS(pfn, NULL, 3, "%d", 1), -1));
    BOTH_TYPE(VSPRINTF, "__stdio_common_vsprintf_p", "_o___stdio_common_vsprintf_p",
        char Buffer[40];
        ok_int(PrintS(pfn, Buffer, 40, "%2$d %1$d", 1, 2), 3);
        ok_a(Buffer, "2 1");
        ok_int(PrintS(pfn, Buffer, 40, "%1$d%1$d", 5), 2);
        ok_a(Buffer, "55"));
    BOTH_TYPE(VSNPRINTF_S, "__stdio_common_vsnprintf_s", "_o___stdio_common_vsnprintf_s",
        char Buffer[40];
        ok_int(PrintNS(pfn, Buffer, 40, 40, "%d", 1234), 4);
        ok_a(Buffer, "1234");
        ok_int(PrintNS(pfn, Buffer, 4, _TRUNCATE, "%d", 1234), -1);
        ok_a(Buffer, "123");
        ok_int(PrintNS(pfn, Buffer, 40, 2, "%d", 1234), -1);
        ok_a(Buffer, "12");
        errno = 0;
        ok_int(PrintNS(pfn, Buffer, 3, 5, "%d", 1234), -1);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0));
    BOTH_TYPE(VFPRINTF, "__stdio_common_vfprintf", "_o___stdio_common_vfprintf",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintF(pfn, File, "%d %d", 2, 1), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintF(pfn, NULL, "x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VFPRINTF, "__stdio_common_vfprintf_s", "_o___stdio_common_vfprintf_s",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintF(pfn, File, "%d %d", 2, 1), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintF(pfn, NULL, "x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VFPRINTF, "__stdio_common_vfprintf_p", "_o___stdio_common_vfprintf_p",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintF(pfn, File, "%2$d %1$d", 1, 2), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintF(pfn, NULL, "x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VSSCANF, "__stdio_common_vsscanf", "_o___stdio_common_vsscanf",
        int a = 0, b = 0;
        char Word[8] = "";
        ok_int(ScanS(pfn, "12 ff word", "%d %x %7s", &a, &b, Word), 3);
        ok_int(a, 12);
        ok_int(b, 255);
        ok_a(Word, "word");
        ok_int(ScanS(pfn, "x", "%d", &a), 0);
        ok_int(ScanS(pfn, "", "%d", &a), EOF));
    BOTH_TYPE(VFPRINTF, "__stdio_common_vfscanf", "_o___stdio_common_vfscanf",
        int a = 0, b = 0;
        char Word[8] = "";
        FILE *File;
        PutContent("12 ff word");
        File = fopen(FILE_NAME, "r");
        ok_int(ScanF(pfn, File, "%d %x %7s", &a, &b, Word), 3);
        ok_int(a, 12);
        ok_int(b, 255);
        ok_a(Word, "word");
        ok_int(ScanF(pfn, File, "%d", &a), EOF);
        fclose(File));
    BOTH_TYPE(VSWPRINTF, "__stdio_common_vswprintf", "_o___stdio_common_vswprintf",
        wchar_t Buffer[40];
        ok_int(PrintW(pfn, Buffer, 40, L"%d|%05.1f|%-3x|%ls", -7, 2.25, 0xab, L"str"), 16);
        ok_w(Buffer, L"-7|002.2|ab |str");
        ok(PrintW(pfn, Buffer, 3, L"%d", 1234) < 0, "%s: no error\n", Name));
    BOTH_TYPE(VSWPRINTF, "__stdio_common_vswprintf_s", "_o___stdio_common_vswprintf_s",
        wchar_t Buffer[40];
        ok_int(PrintW(pfn, Buffer, 40, L"%d|%05.1f|%-3x|%ls", -7, 2.25, 0xab, L"str"), 16);
        ok_w(Buffer, L"-7|002.2|ab |str");
        errno = 0;
        ok_int(PrintW(pfn, Buffer, 3, L"%d", 1234), -1);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(PrintW(pfn, NULL, 3, L"%d", 1), -1));
    BOTH_TYPE(VSWPRINTF, "__stdio_common_vswprintf_p", "_o___stdio_common_vswprintf_p",
        wchar_t Buffer[40];
        ok_int(PrintW(pfn, Buffer, 40, L"%2$d %1$d", 1, 2), 3);
        ok_w(Buffer, L"2 1");
        ok_int(PrintW(pfn, Buffer, 40, L"%1$d%1$d", 5), 2);
        ok_w(Buffer, L"55"));
    BOTH_TYPE(VSNWPRINTF_S, "__stdio_common_vsnwprintf_s", "_o___stdio_common_vsnwprintf_s",
        wchar_t Buffer[40];
        ok_int(PrintNW(pfn, Buffer, 40, 40, L"%d", 1234), 4);
        ok_w(Buffer, L"1234");
        ok_int(PrintNW(pfn, Buffer, 4, _TRUNCATE, L"%d", 1234), -1);
        ok_w(Buffer, L"123");
        ok_int(PrintNW(pfn, Buffer, 40, 2, L"%d", 1234), -1);
        ok_w(Buffer, L"12");
        errno = 0;
        ok_int(PrintNW(pfn, Buffer, 3, 5, L"%d", 1234), -1);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0));
    BOTH_TYPE(VFWPRINTF, "__stdio_common_vfwprintf", "_o___stdio_common_vfwprintf",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintFW(pfn, File, L"%d %d", 2, 1), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintFW(pfn, NULL, L"x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VFWPRINTF, "__stdio_common_vfwprintf_s", "_o___stdio_common_vfwprintf_s",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintFW(pfn, File, L"%d %d", 2, 1), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintFW(pfn, NULL, L"x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VFWPRINTF, "__stdio_common_vfwprintf_p", "_o___stdio_common_vfwprintf_p",
        FILE *File = fopen(FILE_NAME, "w");
        ok_int(PrintFW(pfn, File, L"%2$d %1$d", 1, 2), 3);
        fclose(File);
        CheckContent(Name, "2 1");
        errno = 0;
        ok_int(PrintFW(pfn, NULL, L"x"), -1);
        ok_int(errno, EINVAL));
    BOTH_TYPE(VSWSCANF, "__stdio_common_vswscanf", "_o___stdio_common_vswscanf",
        int a = 0, b = 0;
        wchar_t Word[8] = L"";
        ok_int(ScanW(pfn, L"12 ff word", L"%d %x %7ls", &a, &b, Word), 3);
        ok_int(a, 12);
        ok_int(b, 255);
        ok_w(Word, L"word");
        ok_int(ScanW(pfn, L"x", L"%d", &a), 0);
        ok_int(ScanW(pfn, L"", L"%d", &a), EOF));
    BOTH_TYPE(VFWPRINTF, "__stdio_common_vfwscanf", "_o___stdio_common_vfwscanf",
        int a = 0, b = 0;
        wchar_t Word[8] = L"";
        FILE *File;
        PutContent("12 ff word");
        File = fopen(FILE_NAME, "r");
        ok_int(ScanFW(pfn, File, L"%d %x %7ls", &a, &b, Word), 3);
        ok_int(a, 12);
        ok_int(b, 255);
        ok_w(Word, L"word");
        ok_int(ScanFW(pfn, File, L"%d", &a), EOF);
        fclose(File));
}

/* No check may run while a standard stream leads to the file: the checks write to stdout */
static int Redirect(FILE *Stream, int Flags)
{
    int Saved, Descriptor;

    fflush(Stream);
    Saved = _dup(_fileno(Stream));
    Descriptor = _open(FILE_NAME, Flags | _O_BINARY, 0600);
    _dup2(Descriptor, _fileno(Stream));
    _close(Descriptor);
    return Saved;
}

static void Restore(FILE *Stream, int Saved)
{
    fflush(Stream);
    _dup2(Saved, _fileno(Stream));
    _close(Saved);
    clearerr(Stream);
}

#define OUTPUT(Stream, ...) \
    do \
    { \
        int Saved_ = Redirect(Stream, _O_WRONLY | _O_CREAT | _O_TRUNC); \
        __VA_ARGS__; \
        Restore(Stream, Saved_); \
    } while (0)

#define INPUT(Content, ...) \
    do \
    { \
        PutContent(Content); \
        ok(freopen(FILE_NAME, "r", stdin) != NULL, "%s: no input\n", Name); \
        __VA_ARGS__; \
    } while (0)

static void TestOutput(void)
{
    BOTH(putchar, "putchar", "_o_putchar",
        int First, Second;
        OUTPUT(stdout, First = pfn('a'); Second = pfn(0x100 + 'b'));
        ok_int(First, 'a');
        ok_int(Second, 'b');
        CheckContent(Name, "ab"));
    BOTH(_fputchar, "_fputchar", "_o__fputchar",
        int First, Second;
        OUTPUT(stdout, First = pfn('a'); Second = pfn(0x100 + 'b'));
        ok_int(First, 'a');
        ok_int(Second, 'b');
        CheckContent(Name, "ab"));
    BOTH(putwchar, "putwchar", "_o_putwchar",
        int First;
        OUTPUT(stdout, First = pfn(L'a'));
        ok_int(First, 'a');
        CheckWideContent(Name, L"a"));
    BOTH(_fputwchar, "_fputwchar", "_o__fputwchar",
        int First;
        OUTPUT(stdout, First = pfn(L'a'));
        ok_int(First, 'a');
        CheckWideContent(Name, L"a"));
    BOTH(puts, "puts", "_o_puts",
        int Result;
        OUTPUT(stdout, Result = pfn("abc"));
        ok(Result >= 0, "%s: failed\n", Name);
        CheckContent(Name, "abc\n"));
    BOTH(_putws, "_putws", "_o__putws",
        int Result;
        OUTPUT(stdout, Result = pfn(L"abc"));
        ok(Result >= 0, "%s: failed\n", Name);
        CheckWideContent(Name, L"abc\n"));
    {
        const char *Name = "perror";
        OUTPUT(stderr, errno = ENOENT; perror("pre"));
        CheckContent(Name, "pre: No such file or directory\n");
    }
    BOTH(_wperror, "_wperror", "_o__wperror",
        OUTPUT(stderr, errno = ENOENT; pfn(L"pre"));
        CheckContent(Name, "pre: No such file or directory\n");
        OUTPUT(stderr, errno = ENOENT; pfn(NULL));
        CheckContent(Name, "No such file or directory\n"));
}

static void TestInput(void)
{
    BOTH(getchar, "getchar", "_o_getchar",
        INPUT("ab", ok_int(pfn(), 'a'); ok_int(pfn(), 'b'); ok_int(pfn(), EOF)));
    BOTH(_fgetchar, "_fgetchar", "_o__fgetchar",
        INPUT("ab", ok_int(pfn(), 'a'); ok_int(pfn(), 'b'); ok_int(pfn(), EOF)));
    BOTH(getwchar, "getwchar", "_o_getwchar",
        INPUT("ab", ok_int(pfn(), 'a'); ok_int(pfn(), 'b'); ok_int(pfn(), WEOF)));
    BOTH(_fgetwchar, "_fgetwchar", "_o__fgetwchar",
        INPUT("ab", ok_int(pfn(), 'a'); ok_int(pfn(), 'b'); ok_int(pfn(), WEOF)));
    BOTH_TYPE(GETS, "gets", "_o_gets",
        char Buffer[8];
        INPUT("abc\n\nd", ok_ptr_eq(pfn(Buffer), Buffer); ok_a(Buffer, "abc"); pfn(Buffer); ok_a(Buffer, ""); pfn(Buffer); ok_a(Buffer, "d"); ok_ptr_eq(pfn(Buffer), NULL)));
    BOTH_TYPE(GETS_S, "gets_s", "_o_gets_s",
        char Buffer[8];
        INPUT("abc\nabcdefgh\n", ok_ptr_eq(pfn(Buffer, 4), Buffer); ok_a(Buffer, "abc"); errno = 0; ok_ptr_eq(pfn(Buffer, 8), NULL); ok_int(errno, ERANGE); ok_int(Buffer[0], 0)));
    BOTH_TYPE(WGETS, "_getws", "_o__getws",
        wchar_t Buffer[8];
        INPUT("abc\n\nd", ok_ptr_eq(pfn(Buffer), Buffer); ok_w(Buffer, L"abc"); pfn(Buffer); ok_w(Buffer, L""); pfn(Buffer); ok_w(Buffer, L"d"); ok_ptr_eq(pfn(Buffer), NULL)));
    BOTH_TYPE(WGETS_S, "_getws_s", "_o__getws_s",
        wchar_t Buffer[8];
        INPUT("abc\nabcdefgh\n", ok_ptr_eq(pfn(Buffer, 4), Buffer); ok_w(Buffer, L"abc"); errno = 0; ok_ptr_eq(pfn(Buffer, 8), NULL); ok_int(errno, ERANGE); ok_int(Buffer[0], 0)));
}

START_TEST(o_format)
{
    _invalid_parameter_handler Previous;
    TEST_DIRECTORY Test;
    int Input = _fileno(stdin) >= 0 ? _dup(_fileno(stdin)) : -1;

    if (!EnterDirectory(&Test))
        return;
    Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    TestFormat();
    TestOutput();
    TestInput();
    /* Closes the file and empties the buffer */
    ok(freopen("NUL", "r", stdin) != NULL, "No input\n");
    if (Input >= 0)
    {
        ok(_dup2(Input, _fileno(stdin)) == 0, "The input did not come back\n");
        _close(Input);
    }
    LeaveDirectory(&Test);
    _set_invalid_parameter_handler(Previous);
}
