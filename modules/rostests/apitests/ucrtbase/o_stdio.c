/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the stream functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <wchar.h>
#include "o_state.h"

#undef getc
#undef putc

/* No public source describes these functions, so their expectations are not verified: __acrt_iob_func. */

#define FILE_NAME "o_stdio.tmp"
#define OTHER_NAME "o_stdio2.tmp"

typedef size_t (__cdecl *FREAD_NOLOCK_S)(void *, size_t, size_t, size_t, FILE *);

/* A new file with the content, at its start */
static FILE *Fill(const char *Content)
{
    FILE *File = fopen(FILE_NAME, "w+b");

    if (File)
    {
        fwrite(Content, 1, strlen(Content), File);
        rewind(File);
    }
    return File;
}

static void CheckContent(const char *Name, const char *FileName, const char *Expected)
{
    char Buffer[64] = "";
    FILE *File = fopen(FileName, "rb");

    ok(File != NULL, "%s: %s is not there\n", Name, FileName);
    if (File)
    {
        Buffer[fread(Buffer, 1, sizeof(Buffer) - 1, File)] = 0;
        fclose(File);
        ok(!strcmp(Buffer, Expected), "%s: the file holds \"%s\", expected \"%s\"\n", Name, Buffer, Expected);
    }
}

#define WITH_FILE(Content, ...) \
    do \
    { \
        FILE *File = Fill(Content); \
        ok(File != NULL, "%s: cannot create the file\n", Name); \
        if (File) \
        { \
            __VA_ARGS__; \
            fclose(File); \
        } \
    } while (0)

static void TestRead(void)
{
    BOTH(fgetc, "fgetc", "_o_fgetc", WITH_FILE("a\xff",
        ok_int(pfn(File), 'a');
        ok_int(pfn(File), 0xff);
        ok_int(pfn(File), EOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(getc, "getc", "_o_getc", WITH_FILE("a\xff",
        ok_int(pfn(File), 'a');
        ok_int(pfn(File), 0xff);
        ok_int(pfn(File), EOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(_fgetc_nolock, "_fgetc_nolock", "_o__fgetc_nolock", WITH_FILE("a\xff",
        ok_int(pfn(File), 'a');
        ok_int(pfn(File), 0xff);
        ok_int(pfn(File), EOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(_getc_nolock, "_getc_nolock", "_o__getc_nolock", WITH_FILE("a\xff",
        ok_int(pfn(File), 'a');
        ok_int(pfn(File), 0xff);
        ok_int(pfn(File), EOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(fgetwc, "fgetwc", "_o_fgetwc", WITH_FILE("ab",
        ok_int(pfn(File), 0x6261);
        ok_int(pfn(File), WEOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(getwc, "getwc", "_o_getwc", WITH_FILE("ab",
        ok_int(pfn(File), 0x6261);
        ok_int(pfn(File), WEOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(_fgetwc_nolock, "_fgetwc_nolock", "_o__fgetwc_nolock", WITH_FILE("ab",
        ok_int(pfn(File), 0x6261);
        ok_int(pfn(File), WEOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(_getwc_nolock, "_getwc_nolock", "_o__getwc_nolock", WITH_FILE("ab",
        ok_int(pfn(File), 0x6261);
        ok_int(pfn(File), WEOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(fgets, "fgets", "_o_fgets", WITH_FILE("ab\ncdef",
        char Buffer[4];
        ok_ptr_eq(pfn(Buffer, 4, File), Buffer);
        ok_a(Buffer, "ab\n");
        pfn(Buffer, 4, File);
        ok_a(Buffer, "cde");
        pfn(Buffer, 4, File);
        ok_a(Buffer, "f");
        ok_ptr_eq(pfn(Buffer, 4, File), NULL)));
    BOTH(fgetws, "fgetws", "_o_fgetws",
        wchar_t Buffer[4];
        FILE *File = Fill("ab\ncdef");
        _setmode(_fileno(File), _O_TEXT);
        ok_ptr_eq(pfn(Buffer, 4, File), Buffer);
        ok_w(Buffer, L"ab\n");
        pfn(Buffer, 4, File);
        ok_w(Buffer, L"cde");
        pfn(Buffer, 4, File);
        ok_w(Buffer, L"f");
        ok_ptr_eq(pfn(Buffer, 4, File), NULL);
        fclose(File));
    BOTH(fread, "fread", "_o_fread", WITH_FILE("abcdefg",
        char Buffer[8] = "zzzzzzz";
        ok_int(pfn(Buffer, 2, 2, File), 2);
        ok_a(Buffer, "abcdzzz");
        ok_int(pfn(Buffer, 2, 3, File), 1);
        ok_int(feof(File) != 0, 1);
        ok_int(pfn(Buffer, 0, 3, File), 0)));
    BOTH(_fread_nolock, "_fread_nolock", "_o__fread_nolock", WITH_FILE("abcdefg",
        char Buffer[8] = "zzzzzzz";
        ok_int(pfn(Buffer, 2, 2, File), 2);
        ok_a(Buffer, "abcdzzz");
        ok_int(pfn(Buffer, 2, 3, File), 1);
        ok_int(feof(File) != 0, 1);
        ok_int(pfn(Buffer, 0, 3, File), 0)));
    BOTH_TYPE(FREAD_NOLOCK_S, "fread_s", "_o_fread_s", WITH_FILE("abcdefg",
        char Buffer[8] = "zzzzzzz";
        ok_int(pfn(Buffer, 8, 2, 2, File), 2);
        ok_a(Buffer, "abcdzzz");
        errno = 0;
        ok_int(pfn(Buffer, 2, 1, 3, File), 0);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0);
        errno = 0;
        ok_int(pfn(NULL, 8, 1, 1, File), 0);
        ok_int(errno, EINVAL)));
    BOTH_TYPE(FREAD_NOLOCK_S, "_fread_nolock_s", "_o__fread_nolock_s", WITH_FILE("abcdefg",
        char Buffer[8] = "zzzzzzz";
        ok_int(pfn(Buffer, 8, 2, 2, File), 2);
        ok_a(Buffer, "abcdzzz");
        errno = 0;
        ok_int(pfn(Buffer, 2, 1, 3, File), 0);
        ok_int(errno, ERANGE);
        ok_int(Buffer[0], 0);
        errno = 0;
        ok_int(pfn(NULL, 8, 1, 1, File), 0);
        ok_int(errno, EINVAL)));
    BOTH(_getw, "_getw", "_o__getw", WITH_FILE("\x01\x02\x03\x04\x05",
        ok_int(pfn(File), 0x04030201);
        ok_int(pfn(File), EOF);
        ok_int(feof(File) != 0, 1)));
    BOTH(ungetc, "ungetc", "_o_ungetc", WITH_FILE("ab",
        ok_int(fgetc(File), 'a');
        ok_int(pfn('x', File), 'x');
        ok_int(fgetc(File), 'x');
        ok_int(fgetc(File), 'b');
        ok_int(pfn(EOF, File), EOF)));
    BOTH(_ungetc_nolock, "_ungetc_nolock", "_o__ungetc_nolock", WITH_FILE("ab",
        ok_int(fgetc(File), 'a');
        ok_int(pfn('x', File), 'x');
        ok_int(fgetc(File), 'x');
        ok_int(fgetc(File), 'b');
        ok_int(pfn(EOF, File), EOF)));
    BOTH(ungetwc, "ungetwc", "_o_ungetwc", WITH_FILE("abcd",
        ok_int(fgetwc(File), 0x6261);
        ok_int(pfn(L'x', File), 'x');
        ok_int(fgetwc(File), 'x');
        ok_int(fgetwc(File), 0x6463);
        ok_int(pfn(WEOF, File), WEOF)));
    BOTH(_ungetwc_nolock, "_ungetwc_nolock", "_o__ungetwc_nolock", WITH_FILE("abcd",
        ok_int(fgetwc(File), 0x6261);
        ok_int(pfn(L'x', File), 'x');
        ok_int(fgetwc(File), 'x');
        ok_int(fgetwc(File), 0x6463);
        ok_int(pfn(WEOF, File), WEOF)));
}

static void TestWrite(void)
{
    BOTH(fputc, "fputc", "_o_fputc",
        FILE *File = Fill("");
        ok_int(pfn('a', File), 'a');
        ok_int(pfn(0x100 + 'b', File), 'b');
        fclose(File);
        CheckContent(Name, FILE_NAME, "ab"));
    BOTH(putc, "putc", "_o_putc",
        FILE *File = Fill("");
        ok_int(pfn('a', File), 'a');
        ok_int(pfn(0x100 + 'b', File), 'b');
        fclose(File);
        CheckContent(Name, FILE_NAME, "ab"));
    BOTH(_fputc_nolock, "_fputc_nolock", "_o__fputc_nolock",
        FILE *File = Fill("");
        ok_int(pfn('a', File), 'a');
        ok_int(pfn(0x100 + 'b', File), 'b');
        fclose(File);
        CheckContent(Name, FILE_NAME, "ab"));
    BOTH(_putc_nolock, "_putc_nolock", "_o__putc_nolock",
        FILE *File = Fill("");
        ok_int(pfn('a', File), 'a');
        ok_int(pfn(0x100 + 'b', File), 'b');
        fclose(File);
        CheckContent(Name, FILE_NAME, "ab"));
    BOTH(fputwc, "fputwc", "_o_fputwc",
        FILE *File = Fill("");
        ok_int(pfn(0x6261, File), 0x6261);
        ok_int(pfn(0x6463, File), 0x6463);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(putwc, "putwc", "_o_putwc",
        FILE *File = Fill("");
        ok_int(pfn(0x6261, File), 0x6261);
        ok_int(pfn(0x6463, File), 0x6463);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(_fputwc_nolock, "_fputwc_nolock", "_o__fputwc_nolock",
        FILE *File = Fill("");
        ok_int(pfn(0x6261, File), 0x6261);
        ok_int(pfn(0x6463, File), 0x6463);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(_putwc_nolock, "_putwc_nolock", "_o__putwc_nolock",
        FILE *File = Fill("");
        ok_int(pfn(0x6261, File), 0x6261);
        ok_int(pfn(0x6463, File), 0x6463);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(fputs, "fputs", "_o_fputs",
        FILE *File = Fill("");
        ok(pfn("abc", File) >= 0, "%s: failed\n", Name);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abc"));
    BOTH(fputws, "fputws", "_o_fputws",
        FILE *File = Fill("");
        ok(pfn(L"\x6261\x6463", File) >= 0, "%s: failed\n", Name);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(fwrite, "fwrite", "_o_fwrite",
        FILE *File = Fill("");
        ok_int(pfn("abcdef", 2, 2, File), 2);
        ok_int(pfn("abcdef", 0, 2, File), 0);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(_fwrite_nolock, "_fwrite_nolock", "_o__fwrite_nolock",
        FILE *File = Fill("");
        ok_int(pfn("abcdef", 2, 2, File), 2);
        ok_int(pfn("abcdef", 0, 2, File), 0);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(_putw, "_putw", "_o__putw",
        FILE *File = Fill("");
        ok_int(pfn(0x64636261, File), 0x64636261);
        fclose(File);
        CheckContent(Name, FILE_NAME, "abcd"));
    BOTH(fputc, "fputc", "_o_fputc",
        FILE *File;
        fclose(Fill("a"));
        File = fopen(FILE_NAME, "rb");
        ok_int(pfn('x', File), EOF);
        ok_int(ferror(File) != 0, 1);
        fclose(File));
    BOTH(fflush, "fflush", "_o_fflush",
        FILE *File = Fill("");
        fputs("abc", File);
        CheckContent(Name, FILE_NAME, "");
        ok_int(pfn(File), 0);
        CheckContent(Name, FILE_NAME, "abc");
        fclose(File));
    BOTH(_fflush_nolock, "_fflush_nolock", "_o__fflush_nolock",
        FILE *File = Fill("");
        fputs("abc", File);
        CheckContent(Name, FILE_NAME, "");
        ok_int(pfn(File), 0);
        CheckContent(Name, FILE_NAME, "abc");
        fclose(File));
    BOTH(_flushall, "_flushall", "_o__flushall",
        FILE *File = Fill("");
        fputs("abc", File);
        ok(pfn() >= 1, "%s: no stream\n", Name);
        CheckContent(Name, FILE_NAME, "abc");
        fclose(File));
    BOTH(setvbuf, "setvbuf", "_o_setvbuf",
        FILE *File = Fill("");
        char Buffer[64] = "";
        ok_int(pfn(File, Buffer, _IOFBF, 64), 0);
        fputs("abc", File);
        ok(!memcmp(Buffer, "abc", 3), "%s: the buffer is not used\n", Name);
        ok_int(pfn(File, NULL, _IONBF, 0), 0);
        fputs("d", File);
        CheckContent(Name, FILE_NAME, "abcd");
        errno = 0;
        ok_int(pfn(File, NULL, 99, 64), -1);
        ok_int(errno, EINVAL);
        fclose(File));
    BOTH(setbuf, "setbuf", "_o_setbuf",
        FILE *File = Fill("");
        static char Buffer[BUFSIZ];
        pfn(File, Buffer);
        fputs("abc", File);
        ok(!memcmp(Buffer, "abc", 3), "%s: the buffer is not used\n", Name);
        fclose(File);
        File = Fill("");
        pfn(File, NULL);
        fputs("abc", File);
        CheckContent(Name, FILE_NAME, "abc");
        fclose(File));
}

static void TestState(void)
{
    BOTH(fseek, "fseek", "_o_fseek", WITH_FILE("abcdef",
        ok_int(pfn(File, 2, SEEK_SET), 0);
        ok_int(fgetc(File), 'c');
        ok_int(pfn(File, 1, SEEK_CUR), 0);
        ok_int(fgetc(File), 'e');
        ok_int(pfn(File, -1, SEEK_END), 0);
        ok_int(fgetc(File), 'f');
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL)));
    BOTH(_fseek_nolock, "_fseek_nolock", "_o__fseek_nolock", WITH_FILE("abcdef",
        ok_int(pfn(File, 2, SEEK_SET), 0);
        ok_int(fgetc(File), 'c');
        ok_int(pfn(File, 1, SEEK_CUR), 0);
        ok_int(fgetc(File), 'e');
        ok_int(pfn(File, -1, SEEK_END), 0);
        ok_int(fgetc(File), 'f');
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL)));
    BOTH(_fseeki64, "_fseeki64", "_o__fseeki64", WITH_FILE("abcdef",
        ok_int(pfn(File, 2, SEEK_SET), 0);
        ok_int(fgetc(File), 'c');
        ok_int(pfn(File, 1, SEEK_CUR), 0);
        ok_int(fgetc(File), 'e');
        ok_int(pfn(File, -1, SEEK_END), 0);
        ok_int(fgetc(File), 'f');
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL)));
    BOTH(_fseeki64_nolock, "_fseeki64_nolock", "_o__fseeki64_nolock", WITH_FILE("abcdef",
        ok_int(pfn(File, 2, SEEK_SET), 0);
        ok_int(fgetc(File), 'c');
        ok_int(pfn(File, 1, SEEK_CUR), 0);
        ok_int(fgetc(File), 'e');
        ok_int(pfn(File, -1, SEEK_END), 0);
        ok_int(fgetc(File), 'f');
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL)));
    BOTH(ftell, "ftell", "_o_ftell", WITH_FILE("abcdef",
        ok_int(pfn(File), 0);
        fgetc(File);
        ok_int(pfn(File), 1);
        fseek(File, 0, SEEK_END);
        ok_int(pfn(File), 6)));
    BOTH(_ftell_nolock, "_ftell_nolock", "_o__ftell_nolock", WITH_FILE("abcdef",
        ok_int(pfn(File), 0);
        fgetc(File);
        ok_int(pfn(File), 1);
        fseek(File, 0, SEEK_END);
        ok_int(pfn(File), 6)));
    BOTH(_ftelli64, "_ftelli64", "_o__ftelli64", WITH_FILE("abcdef",
        ok_int(pfn(File), 0);
        fgetc(File);
        ok_int(pfn(File), 1);
        fseek(File, 0, SEEK_END);
        ok_int(pfn(File), 6)));
    BOTH(_ftelli64_nolock, "_ftelli64_nolock", "_o__ftelli64_nolock", WITH_FILE("abcdef",
        ok_int(pfn(File), 0);
        fgetc(File);
        ok_int(pfn(File), 1);
        fseek(File, 0, SEEK_END);
        ok_int(pfn(File), 6)));
    BOTH(fgetpos, "fgetpos", "_o_fgetpos", WITH_FILE("abc",
        fpos_t Position = 9;
        fgetc(File);
        ok_int(pfn(File, &Position), 0);
        ok_int(Position, 1);
        errno = 0;
        ok(pfn(File, NULL) != 0, "%s: no error\n", Name);
        ok_int(errno, EINVAL)));
    BOTH(fsetpos, "fsetpos", "_o_fsetpos", WITH_FILE("abc",
        fpos_t Position = 2;
        ok_int(pfn(File, &Position), 0);
        ok_int(fgetc(File), 'c');
        errno = 0;
        ok(pfn(File, NULL) != 0, "%s: no error\n", Name);
        ok_int(errno, EINVAL)));
    BOTH(rewind, "rewind", "_o_rewind", WITH_FILE("a",
        fgetc(File);
        fgetc(File);
        ok_int(feof(File) != 0, 1);
        pfn(File);
        ok_int(feof(File), 0);
        ok_int(fgetc(File), 'a')));
    BOTH(feof, "feof", "_o_feof", WITH_FILE("a",
        ok_int(pfn(File), 0);
        fgetc(File);
        ok_int(pfn(File), 0);
        fgetc(File);
        ok(pfn(File) != 0, "%s: not at the end\n", Name)));
    BOTH(ferror, "ferror", "_o_ferror",
        FILE *File;
        fclose(Fill("a"));
        File = fopen(FILE_NAME, "rb");
        ok_int(pfn(File), 0);
        fputc('x', File);
        ok(pfn(File) != 0, "%s: no error\n", Name);
        fclose(File));
    BOTH(clearerr, "clearerr", "_o_clearerr",
        FILE *File;
        fclose(Fill("a"));
        File = fopen(FILE_NAME, "rb");
        fputc('x', File);
        ok(ferror(File) != 0, "%s: no error to clear\n", Name);
        pfn(File);
        ok_int(ferror(File), 0);
        fclose(File));
    BOTH(clearerr_s, "clearerr_s", "_o_clearerr_s",
        FILE *File;
        fclose(Fill("a"));
        File = fopen(FILE_NAME, "rb");
        fputc('x', File);
        ok_int(pfn(File), 0);
        ok_int(ferror(File), 0);
        ok_int(pfn(NULL), EINVAL);
        fclose(File));
    BOTH(_fileno, "_fileno", "_o__fileno", WITH_FILE("a",
        ok(_filelength(pfn(File)) == 1, "%s: wrong descriptor\n", Name);
        errno = 0;
        ok_int(pfn(NULL), -1);
        ok_int(errno, EINVAL)));
    BOTH(_get_stream_buffer_pointers, "_get_stream_buffer_pointers", "_o__get_stream_buffer_pointers", WITH_FILE("abc",
        char **Base = NULL, **Pointer = NULL;
        int *Count = NULL;
        fgetc(File);
        ok_int(pfn(File, &Base, &Pointer, &Count), 0);
        ok(Base && Pointer && Count && *Pointer == *Base + 1 && **Pointer == 'b' && *Count == 2, "%s: wrong pointers\n", Name);
        ok_int(pfn(NULL, &Base, &Pointer, &Count), EINVAL)));
    BOTH(__acrt_iob_func, "__acrt_iob_func", "_o___acrt_iob_func",
        ok_ptr_eq(pfn(0), stdin);
        ok_ptr_eq(pfn(1), stdout);
        ok_ptr_eq(pfn(2), stderr));
}

static HANDLE Started;

static DWORD WINAPI ReadOne(void *File)
{
    SetEvent(Started);
    return fgetc(File);
}

static void TestLock(void)
{
    BOTH(_lock_file, "_lock_file", "_o__lock_file", WITH_FILE("ab",
        HANDLE Thread;
        DWORD Result = 0;
        pfn(File);
        Thread = CreateThread(NULL, 0, ReadOne, File, 0, NULL);
        /* Without the lock the thread has time to take the first character */
        ok_int(WaitForSingleObject(Started, 10000), WAIT_OBJECT_0);
        ok_int(WaitForSingleObject(Thread, 200), WAIT_TIMEOUT);
        ok_int(_fgetc_nolock(File), 'a');
        _unlock_file(File);
        ok_int(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
        GetExitCodeThread(Thread, &Result);
        ok_int(Result, 'b');
        CloseHandle(Thread)));
    BOTH(_unlock_file, "_unlock_file", "_o__unlock_file", WITH_FILE("ab",
        HANDLE Thread;
        DWORD Result = 0;
        _lock_file(File);
        pfn(File);
        Thread = CreateThread(NULL, 0, ReadOne, File, 0, NULL);
        ok_int(WaitForSingleObject(Thread, 10000), WAIT_OBJECT_0);
        GetExitCodeThread(Thread, &Result);
        ok_int(Result, 'a');
        CloseHandle(Thread)));
}

static void TestOpen(void)
{
    BOTH(fopen, "fopen", "_o_fopen",
        FILE *File;
        fclose(Fill("abc"));
        File = pfn("o_stdio.tmp", "rb");
        ok(File != NULL, "%s: no file\n", Name);
        ok_int(fgetc(File), 'a');
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn("missing\\x", "rb"), NULL);
        ok_int(errno, ENOENT);
        errno = 0;
        ok_ptr_eq(pfn("o_stdio.tmp", "q"), NULL);
        ok_int(errno, EINVAL));
    BOTH(fopen_s, "fopen_s", "_o_fopen_s",
        FILE *File = NULL;
        fclose(Fill("abc"));
        ok_int(pfn(&File, "o_stdio.tmp", "rb"), 0);
        ok_int(fgetc(File), 'a');
        fclose(File);
        ok_int(pfn(&File, "missing\\x", "rb"), ENOENT);
        ok_ptr_eq(File, NULL);
        ok_int(pfn(NULL, "o_stdio.tmp", "rb"), EINVAL));
    BOTH(_fsopen, "_fsopen", "_o__fsopen",
        FILE *File;
        fclose(Fill("abc"));
        File = pfn("o_stdio.tmp", "rb", _SH_DENYRW);
        ok(File != NULL, "%s: no file\n", Name);
        ok_ptr_eq(fopen(FILE_NAME, "rb"), NULL);
        fclose(File);
        File = pfn("o_stdio.tmp", "rb", _SH_DENYNO);
        ok(File != NULL, "%s: no file\n", Name);
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn("o_stdio.tmp", "rb", 0x99), NULL);
        ok_int(errno, EINVAL));
    BOTH(freopen, "freopen", "_o_freopen",
        FILE *File;
        fclose(Fill("abc"));
        File = fopen(OTHER_NAME, "w+b");
        ok_ptr_eq(pfn("o_stdio.tmp", "rb", File), File);
        ok_int(fgetc(File), 'a');
        errno = 0;
        ok_ptr_eq(pfn("missing\\x", "rb", File), NULL);
        ok_int(errno, ENOENT));
    BOTH(freopen_s, "freopen_s", "_o_freopen_s",
        FILE *File, *New = NULL;
        fclose(Fill("abc"));
        File = fopen(OTHER_NAME, "w+b");
        ok_int(pfn(&New, "o_stdio.tmp", "rb", File), 0);
        ok_ptr_eq(New, File);
        ok_int(fgetc(File), 'a');
        ok_int(pfn(&New, "missing\\x", "rb", File), ENOENT);
        ok_ptr_eq(New, NULL));
    BOTH(_fdopen, "_fdopen", "_o__fdopen",
        FILE *File;
        int Descriptor;
        fclose(Fill("abc"));
        Descriptor = _open(FILE_NAME, _O_RDONLY | _O_BINARY);
        File = pfn(Descriptor, "rb");
        ok(File != NULL, "%s: no stream\n", Name);
        ok_int(_fileno(File), Descriptor);
        ok_int(fgetc(File), 'a');
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn(-1, "rb"), NULL);
        ok_int(errno, EBADF));
    BOTH(tmpnam_s, "tmpnam_s", "_o_tmpnam_s",
        char First[L_tmpnam_s], Second[L_tmpnam_s];
        ok_int(pfn(First, L_tmpnam_s), 0);
        ok_int(pfn(Second, L_tmpnam_s), 0);
        ok(strcmp(First, Second) != 0, "%s: the same name twice\n", Name);
        ok_int(GetFileAttributesA(First), INVALID_FILE_ATTRIBUTES);
        ok_int(pfn(First, 1), ERANGE);
        ok_int(pfn(NULL, 9), EINVAL));
    BOTH(_wfopen, "_wfopen", "_o__wfopen",
        FILE *File;
        fclose(Fill("abc"));
        File = pfn(L"o_stdio.tmp", L"rb");
        ok(File != NULL, "%s: no file\n", Name);
        ok_int(fgetc(File), 'a');
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn(L"missing\\x", L"rb"), NULL);
        ok_int(errno, ENOENT);
        errno = 0;
        ok_ptr_eq(pfn(L"o_stdio.tmp", L"q"), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wfopen_s, "_wfopen_s", "_o__wfopen_s",
        FILE *File = NULL;
        fclose(Fill("abc"));
        ok_int(pfn(&File, L"o_stdio.tmp", L"rb"), 0);
        ok_int(fgetc(File), 'a');
        fclose(File);
        ok_int(pfn(&File, L"missing\\x", L"rb"), ENOENT);
        ok_ptr_eq(File, NULL);
        ok_int(pfn(NULL, L"o_stdio.tmp", L"rb"), EINVAL));
    BOTH(_wfsopen, "_wfsopen", "_o__wfsopen",
        FILE *File;
        fclose(Fill("abc"));
        File = pfn(L"o_stdio.tmp", L"rb", _SH_DENYRW);
        ok(File != NULL, "%s: no file\n", Name);
        ok_ptr_eq(fopen(FILE_NAME, "rb"), NULL);
        fclose(File);
        File = pfn(L"o_stdio.tmp", L"rb", _SH_DENYNO);
        ok(File != NULL, "%s: no file\n", Name);
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn(L"o_stdio.tmp", L"rb", 0x99), NULL);
        ok_int(errno, EINVAL));
    BOTH(_wfreopen, "_wfreopen", "_o__wfreopen",
        FILE *File;
        fclose(Fill("abc"));
        File = fopen(OTHER_NAME, "w+b");
        ok_ptr_eq(pfn(L"o_stdio.tmp", L"rb", File), File);
        ok_int(fgetc(File), 'a');
        errno = 0;
        ok_ptr_eq(pfn(L"missing\\x", L"rb", File), NULL);
        ok_int(errno, ENOENT));
    BOTH(_wfreopen_s, "_wfreopen_s", "_o__wfreopen_s",
        FILE *File, *New = NULL;
        fclose(Fill("abc"));
        File = fopen(OTHER_NAME, "w+b");
        ok_int(pfn(&New, L"o_stdio.tmp", L"rb", File), 0);
        ok_ptr_eq(New, File);
        ok_int(fgetc(File), 'a');
        ok_int(pfn(&New, L"missing\\x", L"rb", File), ENOENT);
        ok_ptr_eq(New, NULL));
    BOTH(_wfdopen, "_wfdopen", "_o__wfdopen",
        FILE *File;
        int Descriptor;
        fclose(Fill("abc"));
        Descriptor = _open(FILE_NAME, _O_RDONLY | _O_BINARY);
        File = pfn(Descriptor, L"rb");
        ok(File != NULL, "%s: no stream\n", Name);
        ok_int(_fileno(File), Descriptor);
        ok_int(fgetc(File), 'a');
        fclose(File);
        errno = 0;
        ok_ptr_eq(pfn(-1, L"rb"), NULL);
        ok_int(errno, EBADF));
    BOTH(_wtmpnam_s, "_wtmpnam_s", "_o__wtmpnam_s",
        wchar_t First[L_tmpnam_s], Second[L_tmpnam_s];
        ok_int(pfn(First, L_tmpnam_s), 0);
        ok_int(pfn(Second, L_tmpnam_s), 0);
        ok(wcscmp(First, Second) != 0, "%s: the same name twice\n", Name);
        ok_int(GetFileAttributesW(First), INVALID_FILE_ATTRIBUTES);
        ok_int(pfn(First, 1), ERANGE);
        ok_int(pfn(NULL, 9), EINVAL));
    BOTH(fclose, "fclose", "_o_fclose",
        FILE *File = Fill("");
        int Descriptor = _fileno(File);
        fputs("abc", File);
        ok_int(pfn(File), 0);
        CheckContent(Name, FILE_NAME, "abc");
        ok_int(_get_osfhandle(Descriptor), -1));
    BOTH(_fclose_nolock, "_fclose_nolock", "_o__fclose_nolock",
        FILE *File = Fill("");
        int Descriptor = _fileno(File);
        fputs("abc", File);
        ok_int(pfn(File), 0);
        CheckContent(Name, FILE_NAME, "abc");
        ok_int(_get_osfhandle(Descriptor), -1));
    BOTH(tmpfile_s, "tmpfile_s", "_o_tmpfile_s",
        FILE *File = NULL;
        ok_int(pfn(&File), 0);
        fputs("ab", File);
        rewind(File);
        ok_int(fgetc(File), 'a');
        fclose(File);
        ok_int(pfn(NULL), EINVAL));
    BOTH(_rmtmp, "_rmtmp", "_o__rmtmp",
        FILE *First = NULL, *Second = NULL;
        int Descriptor;
        _rmtmp();
        ok_int(tmpfile_s(&First), 0);
        ok_int(tmpfile_s(&Second), 0);
        Descriptor = _fileno(First);
        ok_int(pfn(), 2);
        ok_int(_get_osfhandle(Descriptor), -1);
        ok_int(pfn(), 0));
    BOTH(_fcloseall, "_fcloseall", "_o__fcloseall",
        FILE *First = Fill(""), *Second = fopen(OTHER_NAME, "wb");
        int Descriptor = _fileno(Second);
        fputs("abc", First);
        ok_int(pfn(), 2);
        CheckContent(Name, FILE_NAME, "abc");
        ok_int(_get_osfhandle(Descriptor), -1);
        ok_int(pfn(), 0));
}

START_TEST(o_stdio)
{
    _invalid_parameter_handler Previous;
    TEST_DIRECTORY Test;

    if (!EnterDirectory(&Test))
        return;
    Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    Started = CreateEventW(NULL, FALSE, FALSE, NULL);
    TestOpen();
    TestRead();
    TestWrite();
    TestState();
    TestLock();
    CloseHandle(Started);
    LeaveDirectory(&Test);
    _set_invalid_parameter_handler(Previous);
}
