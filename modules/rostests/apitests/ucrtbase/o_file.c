/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for the file and path functions of ucrtbase and their _o_ exports
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "o_exports.h"
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <stdio.h>
#include <sys/locking.h>
#include <sys/stat.h>
#include <sys/utime.h>
#include <time.h>
#include <wchar.h>
#include "o_state.h"

/* No public source describes these functions, so their expectations are not verified: _sopen_dispatch, _wsopen_dispatch. */

/* 2001-09-09 01:46:40 UTC, an even second for file systems with a coarse time */
#define BILLION 1000000000
#define FILE_NAME "o_file.tmp"

static wchar_t Directory[MAX_PATH];
static char NarrowFile[MAX_PATH];

/* The name of the file in the ANSI code page, which can take more room than the wide one */
static BOOL GetNarrowFile(void)
{
    DWORD Length = GetCurrentDirectoryA(MAX_PATH, NarrowFile);

    if (!Length || Length + 1 + sizeof(FILE_NAME) > MAX_PATH)
        return FALSE;
    _snprintf(NarrowFile + Length, MAX_PATH - Length, "%s%s", Length > 3 ? "\\" : "", FILE_NAME);
    return TRUE;
}

/* A new file with 6 bytes, opened for reading and writing */
static int Open6(void)
{
    int Descriptor = _open(FILE_NAME, _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);

    ok(Descriptor >= 0, "Cannot create the file\n");
    _write(Descriptor, "abcdef", 6);
    _lseek(Descriptor, 0, SEEK_SET);
    return Descriptor;
}

#define WITH_FILE(...) \
    do \
    { \
        int File = Open6(); \
        __VA_ARGS__; \
        _close(File); \
    } while (0)

static void TestDescriptors(void)
{
    BOTH(_read, "_read", "_o__read", WITH_FILE(
        char Buffer[8] = "zzzzzzz";
        ok_int(pfn(File, Buffer, 4), 4);
        ok_a(Buffer, "abcdzzz");
        ok_int(pfn(File, Buffer, 4), 2);
        ok_int(pfn(File, Buffer, 4), 0);
        errno = 0;
        ok_int(pfn(-1, Buffer, 4), -1);
        ok_int(errno, EBADF)));
    BOTH(_write, "_write", "_o__write", WITH_FILE(
        ok_int(pfn(File, "xy", 2), 2);
        ok_int(_tell(File), 2);
        ok_int(_filelength(File), 6);
        errno = 0;
        ok_int(pfn(-1, "x", 1), -1);
        ok_int(errno, EBADF)));
    BOTH(_lseek, "_lseek", "_o__lseek", WITH_FILE(
        ok_int(pfn(File, 2, SEEK_SET), 2);
        ok_int(pfn(File, 1, SEEK_CUR), 3);
        ok_int(pfn(File, -1, SEEK_END), 5);
        ok_int(pfn(File, 4, SEEK_END), 10);
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL);
        errno = 0;
        ok_int(pfn(-1, 0, SEEK_SET), -1);
        ok_int(errno, EBADF)));
    BOTH(_lseeki64, "_lseeki64", "_o__lseeki64", WITH_FILE(
        ok_int(pfn(File, 2, SEEK_SET), 2);
        ok_int(pfn(File, 1, SEEK_CUR), 3);
        ok_int(pfn(File, -1, SEEK_END), 5);
        ok_int(pfn(File, 4, SEEK_END), 10);
        errno = 0;
        ok_int(pfn(File, 0, 9), -1);
        ok_int(errno, EINVAL);
        errno = 0;
        ok_int(pfn(-1, 0, SEEK_SET), -1);
        ok_int(errno, EBADF)));
    BOTH(_tell, "_tell", "_o__tell", WITH_FILE(
        ok_int(pfn(File), 0);
        _lseek(File, 5, SEEK_SET);
        ok_int(pfn(File), 5);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_telli64, "_telli64", "_o__telli64", WITH_FILE(
        ok_int(pfn(File), 0);
        _lseek(File, 5, SEEK_SET);
        ok_int(pfn(File), 5);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_eof, "_eof", "_o__eof", WITH_FILE(
        ok_int(pfn(File), 0);
        _lseek(File, 0, SEEK_END);
        ok_int(pfn(File), 1);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_filelength, "_filelength", "_o__filelength", WITH_FILE(
        ok_int(pfn(File), 6);
        _chsize(File, 9);
        ok_int(pfn(File), 9);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_filelengthi64, "_filelengthi64", "_o__filelengthi64", WITH_FILE(
        ok_int(pfn(File), 6);
        _chsize(File, 9);
        ok_int(pfn(File), 9);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_chsize, "_chsize", "_o__chsize", WITH_FILE(
        char Buffer[2];
        ok_int(pfn(File, 3), 0);
        ok_int(_filelength(File), 3);
        ok_int(pfn(File, 8), 0);
        ok_int(_filelength(File), 8);
        _lseek(File, 6, SEEK_SET);
        _read(File, Buffer, 1);
        ok_int(Buffer[0], 0);
        errno = 0;
        ok_int(pfn(-1, 0), -1);
        ok_int(errno, EBADF)));
    BOTH(_chsize_s, "_chsize_s", "_o__chsize_s", WITH_FILE(
        ok_int(pfn(File, 3), 0);
        ok_int(_filelength(File), 3);
        ok_int(pfn(File, -1), EINVAL);
        ok_int(_filelength(File), 3);
        ok_int(pfn(-1, 0), EBADF)));
    BOTH(_close, "_close", "_o__close",
        int File = Open6();
        ok_int(pfn(File), 0);
        ok_int(_get_osfhandle(File), -1);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF));
    BOTH(_commit, "_commit", "_o__commit", WITH_FILE(
        ok_int(pfn(File), 0);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_dup, "_dup", "_o__dup", WITH_FILE(
        int Copy = pfn(File);
        ok(Copy >= 0 && Copy != File, "%s: %d\n", Name, Copy);
        _lseek(File, 3, SEEK_SET);
        ok_int(_tell(Copy), 3);
        _close(Copy);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_dup2, "_dup2", "_o__dup2", WITH_FILE(
        int Copy = _dup(File);
        _close(Copy);
        ok_int(pfn(File, Copy), 0);
        _lseek(File, 3, SEEK_SET);
        ok_int(_tell(Copy), 3);
        _close(Copy);
        errno = 0;
        ok_int(pfn(-1, 5), -1);
        ok_int(errno, EBADF)));
    BOTH(_get_osfhandle, "_get_osfhandle", "_o__get_osfhandle", WITH_FILE(
        ok_int(GetFileSize((HANDLE)pfn(File), NULL), 6);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EBADF)));
    BOTH(_open_osfhandle, "_open_osfhandle", "_o__open_osfhandle",
        HANDLE Handle;
        int File;
        _close(Open6());
        Handle = CreateFileA(FILE_NAME, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        File = pfn((intptr_t)Handle, _O_RDONLY);
        ok(File >= 0, "%s: %d\n", Name, File);
        ok_int(_get_osfhandle(File), (intptr_t)Handle);
        ok_int(_filelength(File), 6);
        _close(File));
    BOTH(_isatty, "_isatty", "_o__isatty", WITH_FILE(
        ok_int(pfn(File), 0);
        errno = 0;
        ok_int(pfn(-1), 0);
        ok_int(errno, EBADF)));
    BOTH(_setmode, "_setmode", "_o__setmode", WITH_FILE(
        ok_int(pfn(File, _O_TEXT), _O_BINARY);
        ok_int(pfn(File, _O_BINARY), _O_TEXT);
        errno = 0;
        ok_int(pfn(File, 0), -1);
        ok_int(errno, EINVAL)));
    BOTH(_locking, "_locking", "_o__locking", WITH_FILE(
        int Other = _open(FILE_NAME, _O_RDWR | _O_BINARY);
        char Buffer[2];
        ok_int(pfn(File, _LK_NBLCK, 3), 0);
        errno = 0;
        ok_int(_read(Other, Buffer, 1), -1);
        ok_int(errno, EACCES);
        errno = 0;
        ok_int(pfn(Other, _LK_NBLCK, 1), -1);
        ok_int(errno, EACCES);
        ok_int(pfn(File, _LK_UNLCK, 3), 0);
        ok_int(_read(Other, Buffer, 1), 1);
        _close(Other);
        errno = 0;
        ok_int(pfn(File, _LK_NBLCK, -1), -1);
        ok_int(errno, EINVAL)));
    BOTH(_pipe, "_pipe", "_o__pipe",
        int Ends[2];
        char Buffer[4] = "";
        ok_int(pfn(Ends, 256, _O_BINARY), 0);
        ok_int(_write(Ends[1], "abc", 3), 3);
        ok_int(_read(Ends[0], Buffer, 3), 3);
        ok_a(Buffer, "abc");
        _close(Ends[1]);
        ok_int(_read(Ends[0], Buffer, 3), 0);
        _close(Ends[0]);
        errno = 0;
        ok_int(pfn(NULL, 256, _O_BINARY), -1);
        ok_int(errno, EINVAL));
    BOTH(_umask, "_umask", "_o__umask",
        int Old = pfn(_S_IWRITE);
        int File;
        ok_int(pfn(_S_IWRITE), _S_IWRITE);
        _unlink(FILE_NAME);
        File = _creat(FILE_NAME, _S_IREAD | _S_IWRITE);
        _close(File);
        ok(GetFileAttributesA(FILE_NAME) & FILE_ATTRIBUTE_READONLY, "%s: the mask has no effect\n", Name);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_NORMAL);
        pfn(Old));
    BOTH(_umask_s, "_umask_s", "_o__umask_s",
        int Old = 9, Current = 9;
        ok_int(pfn(_S_IWRITE, &Old), 0);
        ok_int(pfn(Old, &Current), 0);
        ok_int(Current, _S_IWRITE);
        ok_int(pfn(0, NULL), EINVAL));
}

static void TestInformation(void)
{
    BOTH(_fstat32, "_fstat32", "_o__fstat32", WITH_FILE(
        struct _stat32 Data;
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        ok_int(pfn(File, &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        errno = 0;
        ok_int(pfn(-1, &Data), -1);
        ok_int(errno, EBADF)));
    BOTH(_stat32, "_stat32", "_o__stat32",
        struct _stat32 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn("o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn("o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wstat32, "_wstat32", "_o__wstat32",
        struct _stat32 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn(L"o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(L".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn(L"o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_fstat32i64, "_fstat32i64", "_o__fstat32i64", WITH_FILE(
        struct _stat32i64 Data;
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        ok_int(pfn(File, &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        errno = 0;
        ok_int(pfn(-1, &Data), -1);
        ok_int(errno, EBADF)));
    BOTH(_stat32i64, "_stat32i64", "_o__stat32i64",
        struct _stat32i64 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn("o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn("o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wstat32i64, "_wstat32i64", "_o__wstat32i64",
        struct _stat32i64 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn(L"o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(L".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn(L"o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_fstat64, "_fstat64", "_o__fstat64", WITH_FILE(
        struct __stat64 Data;
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        ok_int(pfn(File, &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        errno = 0;
        ok_int(pfn(-1, &Data), -1);
        ok_int(errno, EBADF)));
    BOTH(_stat64, "_stat64", "_o__stat64",
        struct __stat64 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn("o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn("o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wstat64, "_wstat64", "_o__wstat64",
        struct __stat64 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn(L"o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(L".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn(L"o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_fstat64i32, "_fstat64i32", "_o__fstat64i32", WITH_FILE(
        struct _stat64i32 Data;
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        ok_int(pfn(File, &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        errno = 0;
        ok_int(pfn(-1, &Data), -1);
        ok_int(errno, EBADF)));
    BOTH(_stat64i32, "_stat64i32", "_o__stat64i32",
        struct _stat64i32 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn("o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn("o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wstat64i32, "_wstat64i32", "_o__wstat64i32",
        struct _stat64i32 Data;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        ok_int(pfn(L"o_file.tmp", &Data), 0);
        ok_int(Data.st_size, 6);
        ok_int(Data.st_mtime, BILLION);
        ok_int(Data.st_mode & (_S_IFREG | _S_IFDIR | _S_IWRITE), _S_IFREG | _S_IWRITE);
        ok_int(Data.st_nlink, 1);
        ok_int(pfn(L".", &Data), 0);
        ok(Data.st_mode & _S_IFDIR, "%s: not a directory\n", Name);
        errno = 0;
        ok_int(pfn(L"o_missing", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_futime32, "_futime32", "_o__futime32", WITH_FILE(
        struct __utimbuf32 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        ok_int(pfn(File, &Times), 0);
        _fstat64(File, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        ok_int(Data.st_atime, BILLION);
        errno = 0;
        ok_int(pfn(-1, &Times), -1);
        ok_int(errno, EBADF)));
    BOTH(_utime32, "_utime32", "_o__utime32",
        struct __utimbuf32 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        _close(Open6());
        ok_int(pfn("o_file.tmp", &Times), 0);
        _stat64(FILE_NAME, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        errno = 0;
        ok_int(pfn("o_missing", &Times), -1);
        ok_int(errno, ENOENT));
    BOTH(_wutime32, "_wutime32", "_o__wutime32",
        struct __utimbuf32 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", &Times), 0);
        _stat64(FILE_NAME, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        errno = 0;
        ok_int(pfn(L"o_missing", &Times), -1);
        ok_int(errno, ENOENT));
    BOTH(_futime64, "_futime64", "_o__futime64", WITH_FILE(
        struct __utimbuf64 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        ok_int(pfn(File, &Times), 0);
        _fstat64(File, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        ok_int(Data.st_atime, BILLION);
        errno = 0;
        ok_int(pfn(-1, &Times), -1);
        ok_int(errno, EBADF)));
    BOTH(_utime64, "_utime64", "_o__utime64",
        struct __utimbuf64 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        _close(Open6());
        ok_int(pfn("o_file.tmp", &Times), 0);
        _stat64(FILE_NAME, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        errno = 0;
        ok_int(pfn("o_missing", &Times), -1);
        ok_int(errno, ENOENT));
    BOTH(_wutime64, "_wutime64", "_o__wutime64",
        struct __utimbuf64 Times = { BILLION, BILLION - 1000 };
        struct __stat64 Data;
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", &Times), 0);
        _stat64(FILE_NAME, &Data);
        ok_int(Data.st_mtime, BILLION - 1000);
        errno = 0;
        ok_int(pfn(L"o_missing", &Times), -1);
        ok_int(errno, ENOENT));
    BOTH(_findfirst32, "_findfirst32", "_o__findfirst32",
        struct _finddata32_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn("o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_a(Data.name, "o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn("o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_findnext32, "_findnext32", "_o__findnext32",
        struct _finddata32_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _findfirst32("o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !strcmp(Data.name, "o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_a(Data.name, Second ? "o_file.tmp" : "o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_findfirst32i64, "_findfirst32i64", "_o__findfirst32i64",
        struct _finddata32i64_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn("o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_a(Data.name, "o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn("o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_findnext32i64, "_findnext32i64", "_o__findnext32i64",
        struct _finddata32i64_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _findfirst32i64("o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !strcmp(Data.name, "o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_a(Data.name, Second ? "o_file.tmp" : "o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_findfirst64, "_findfirst64", "_o__findfirst64",
        struct __finddata64_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn("o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_a(Data.name, "o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn("o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_findnext64, "_findnext64", "_o__findnext64",
        struct __finddata64_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _findfirst64("o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !strcmp(Data.name, "o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_a(Data.name, Second ? "o_file.tmp" : "o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_findfirst64i32, "_findfirst64i32", "_o__findfirst64i32",
        struct _finddata64i32_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn("o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_a(Data.name, "o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn("o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_findnext64i32, "_findnext64i32", "_o__findnext64i32",
        struct _finddata64i32_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _findfirst64i32("o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !strcmp(Data.name, "o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_a(Data.name, Second ? "o_file.tmp" : "o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_wfindfirst32, "_wfindfirst32", "_o__wfindfirst32",
        struct _wfinddata32_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn(L"o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_w(Data.name, L"o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn(L"o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wfindnext32, "_wfindnext32", "_o__wfindnext32",
        struct _wfinddata32_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _wfindfirst32(L"o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !wcscmp(Data.name, L"o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_w(Data.name, Second ? L"o_file.tmp" : L"o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_wfindfirst32i64, "_wfindfirst32i64", "_o__wfindfirst32i64",
        struct _wfinddata32i64_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn(L"o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_w(Data.name, L"o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn(L"o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wfindnext32i64, "_wfindnext32i64", "_o__wfindnext32i64",
        struct _wfinddata32i64_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _wfindfirst32i64(L"o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !wcscmp(Data.name, L"o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_w(Data.name, Second ? L"o_file.tmp" : L"o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_wfindfirst64, "_wfindfirst64", "_o__wfindfirst64",
        struct _wfinddata64_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn(L"o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_w(Data.name, L"o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn(L"o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wfindnext64, "_wfindnext64", "_o__wfindnext64",
        struct _wfinddata64_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _wfindfirst64(L"o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !wcscmp(Data.name, L"o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_w(Data.name, Second ? L"o_file.tmp" : L"o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_wfindfirst64i32, "_wfindfirst64i32", "_o__wfindfirst64i32",
        struct _wfinddata64i32_t Data;
        intptr_t Find;
        int File = Open6();
        struct __utimbuf64 Times = { BILLION, BILLION };
        _futime64(File, &Times);
        _close(File);
        Find = pfn(L"o_fil?.tmp", &Data);
        ok(Find != -1, "%s: not found\n", Name);
        ok_w(Data.name, L"o_file.tmp");
        ok_int(Data.size, 6);
        ok_int(Data.time_write, BILLION);
        ok_int(_findclose(Find), 0);
        errno = 0;
        ok_int(pfn(L"o_missing*", &Data), -1);
        ok_int(errno, ENOENT));
    BOTH(_wfindnext64i32, "_wfindnext64i32", "_o__wfindnext64i32",
        struct _wfinddata64i32_t Data;
        intptr_t Find;
        BOOL Second;
        _close(Open6());
        CopyFileA(FILE_NAME, "o_filf.tmp", FALSE);
        Find = _wfindfirst64i32(L"o_fil?.tmp", &Data);
        /* The order of the two names is not documented */
        Second = !wcscmp(Data.name, L"o_filf.tmp");
        ok_int(pfn(Find, &Data), 0);
        ok_w(Data.name, Second ? L"o_file.tmp" : L"o_filf.tmp");
        ok_int(Data.size, 6);
        errno = 0;
        ok_int(pfn(Find, &Data), -1);
        ok_int(errno, ENOENT);
        _findclose(Find);
        DeleteFileA("o_filf.tmp"));
    BOTH(_findclose, "_findclose", "_o__findclose",
        struct _finddata32_t Data;
        _close(Open6());
        ok_int(pfn(_findfirst32(FILE_NAME, &Data)), 0);
        errno = 0;
        ok_int(pfn(-1), -1);
        ok_int(errno, EINVAL));
}

static void TestNames(void)
{
    BOTH(_access, "_access", "_o__access",
        _close(Open6());
        ok_int(pfn("o_file.tmp", 0), 0);
        ok_int(pfn("o_file.tmp", 6), 0);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_READONLY);
        errno = 0;
        ok_int(pfn("o_file.tmp", 2), -1);
        ok_int(errno, EACCES);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_NORMAL);
        errno = 0;
        ok_int(pfn("o_missing", 0), -1);
        ok_int(errno, ENOENT));
    BOTH(_access_s, "_access_s", "_o__access_s",
        _close(Open6());
        ok_int(pfn("o_file.tmp", 6), 0);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_READONLY);
        ok_int(pfn("o_file.tmp", 2), EACCES);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_NORMAL);
        ok_int(pfn("o_missing", 0), ENOENT);
        ok_int(pfn("o_file.tmp", 9), EINVAL));
    BOTH(_chmod, "_chmod", "_o__chmod",
        _close(Open6());
        ok_int(pfn("o_file.tmp", _S_IREAD), 0);
        ok(GetFileAttributesA(FILE_NAME) & FILE_ATTRIBUTE_READONLY, "%s: not read-only\n", Name);
        ok_int(pfn("o_file.tmp", _S_IREAD | _S_IWRITE), 0);
        ok(!(GetFileAttributesA(FILE_NAME) & FILE_ATTRIBUTE_READONLY), "%s: read-only\n", Name);
        errno = 0;
        ok_int(pfn("o_missing", _S_IREAD), -1);
        ok_int(errno, ENOENT));
    BOTH(_creat, "_creat", "_o__creat",
        int File;
        _close(Open6());
        File = pfn("o_file.tmp", _S_IREAD | _S_IWRITE);
        ok(File >= 0, "%s: %d\n", Name, File);
        ok_int(_filelength(File), 0);
        _close(File);
        errno = 0;
        ok_int(pfn("o_missing\\x", _S_IWRITE), -1);
        ok_int(errno, ENOENT));
    BOTH(_sopen, "_sopen", "_o__sopen",
        int File;
        _close(Open6());
        File = pfn("o_file.tmp", _O_RDWR, _SH_DENYRW);
        ok_int(_filelength(File), 6);
        ok_int(_open(FILE_NAME, _O_RDONLY), -1);
        _close(File);
        errno = 0;
        ok_int(pfn("o_missing", _O_RDONLY, _SH_DENYNO), -1);
        ok_int(errno, ENOENT);
        errno = 0;
        ok_int(pfn("o_file.tmp", _O_CREAT | _O_EXCL | _O_RDWR, _SH_DENYNO, _S_IWRITE), -1);
        ok_int(errno, EEXIST));
    BOTH(_sopen_s, "_sopen_s", "_o__sopen_s",
        int File = 9;
        _close(Open6());
        ok_int(pfn(&File, "o_file.tmp", _O_RDWR, _SH_DENYRW, 0), 0);
        ok_int(_filelength(File), 6);
        ok_int(_open(FILE_NAME, _O_RDONLY), -1);
        _close(File);
        ok_int(pfn(&File, "o_missing", _O_RDONLY, _SH_DENYNO, 0), ENOENT);
        ok_int(File, -1);
        ok_int(pfn(NULL, "o_file.tmp", _O_RDONLY, _SH_DENYNO, 0), EINVAL));
    BOTH(_sopen_dispatch, "_sopen_dispatch", "_o__sopen_dispatch",
        int File = 9;
        _close(Open6());
        ok_int(pfn("o_file.tmp", _O_RDWR, _SH_DENYRW, 0, &File, 1), 0);
        ok_int(_filelength(File), 6);
        _close(File);
        ok_int(pfn("o_missing", _O_RDONLY, _SH_DENYNO, 0, &File, 1), ENOENT);
        ok_int(File, -1));
    BOTH(_unlink, "_unlink", "_o__unlink",
        _close(Open6());
        ok_int(pfn("o_file.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn("o_file.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(remove, "remove", "_o_remove",
        _close(Open6());
        ok_int(pfn("o_file.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn("o_file.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(rename, "rename", "_o_rename",
        _close(Open6());
        DeleteFileA("o_new.tmp");
        ok_int(pfn("o_file.tmp", "o_new.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        _close(Open6());
        errno = 0;
        ok_int(pfn("o_file.tmp", "o_new.tmp"), -1);
        ok_int(errno, EEXIST);
        DeleteFileA("o_new.tmp");
        errno = 0;
        ok_int(pfn("o_missing", "o_new.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(_mkdir, "_mkdir", "_o__mkdir",
        RemoveDirectoryA("o_dir");
        ok_int(pfn("o_dir"), 0);
        ok(GetFileAttributesA("o_dir") & FILE_ATTRIBUTE_DIRECTORY, "%s: no directory\n", Name);
        errno = 0;
        ok_int(pfn("o_dir"), -1);
        ok_int(errno, EEXIST);
        RemoveDirectoryA("o_dir");
        errno = 0;
        ok_int(pfn("o_missing\\x"), -1);
        ok_int(errno, ENOENT));
    BOTH(_rmdir, "_rmdir", "_o__rmdir",
        CreateDirectoryA("o_dir", NULL);
        ok_int(pfn("o_dir"), 0);
        ok_int(GetFileAttributesA("o_dir"), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn("o_dir"), -1);
        ok_int(errno, ENOENT));
    BOTH(_chdir, "_chdir", "_o__chdir",
        char Buffer[MAX_PATH];
        CreateDirectoryA("o_dir", NULL);
        ok_int(pfn("o_dir"), 0);
        GetCurrentDirectoryA(MAX_PATH, Buffer);
        ok(strstr(Buffer, "o_dir") != NULL, "%s: wrong directory\n", Name);
        SetCurrentDirectoryW(Directory);
        RemoveDirectoryA("o_dir");
        errno = 0;
        ok_int(pfn("o_missing"), -1);
        ok_int(errno, ENOENT));
    BOTH(_getcwd, "_getcwd", "_o__getcwd",
        char Buffer[MAX_PATH], Expected[MAX_PATH];
        GetCurrentDirectoryA(MAX_PATH, Expected);
        ok_ptr_eq(pfn(Buffer, MAX_PATH), Buffer);
        ok_a(Buffer, Expected);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, 2), NULL);
        ok_int(errno, ERANGE));
    BOTH(_getdcwd, "_getdcwd", "_o__getdcwd",
        char Buffer[MAX_PATH], Expected[MAX_PATH];
        GetCurrentDirectoryA(MAX_PATH, Expected);
        ok_ptr_eq(pfn(0, Buffer, MAX_PATH), Buffer);
        ok_a(Buffer, Expected);
        ok_ptr_eq(pfn(_getdrive(), Buffer, MAX_PATH), Buffer);
        ok_a(Buffer, Expected));
    BOTH(_fullpath, "_fullpath", "_o__fullpath",
        char Buffer[MAX_PATH];
        ok_ptr_eq(pfn(Buffer, "C:\\a\\.\\b\\..\\c.txt", MAX_PATH), Buffer);
        ok_a(Buffer, "C:\\a\\c.txt");
        errno = 0;
        ok_ptr_eq(pfn(Buffer, "C:\\abc", 3), NULL);
        ok_int(errno, ERANGE));
    BOTH(_makepath, "_makepath", "_o__makepath",
        char Buffer[_MAX_PATH];
        pfn(Buffer, "c", "\\dir\\sub", "name.ex", "txt");
        ok_a(Buffer, "c:\\dir\\sub\\name.ex.txt");
        pfn(Buffer, NULL, NULL, "name", NULL);
        ok_a(Buffer, "name"));
    BOTH(_makepath_s, "_makepath_s", "_o__makepath_s",
        char Buffer[_MAX_PATH];
        ok_int(pfn(Buffer, _MAX_PATH, "c:", "\\dir\\sub\\", "name.ex", ".txt"), 0);
        ok_a(Buffer, "c:\\dir\\sub\\name.ex.txt");
        ok_int(pfn(Buffer, 8, "c:", "\\dir\\", "name", NULL), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 8, "c", NULL, NULL, NULL), EINVAL));
    BOTH(_splitpath, "_splitpath", "_o__splitpath",
        char Drive[_MAX_DRIVE], Dir[_MAX_DIR], File[_MAX_FNAME], Ext[_MAX_EXT];
        pfn("c:\\dir\\sub\\name.ex.txt", Drive, Dir, File, Ext);
        ok_a(Drive, "c:");
        ok_a(Dir, "\\dir\\sub\\");
        ok_a(File, "name.ex");
        ok_a(Ext, ".txt");
        pfn("x", Drive, Dir, File, Ext);
        ok_a(Drive, "");
        ok_a(File, "x"));
    BOTH(_splitpath_s, "_splitpath_s", "_o__splitpath_s",
        char Drive[_MAX_DRIVE], Dir[_MAX_DIR], File[_MAX_FNAME], Ext[_MAX_EXT];
        ok_int(pfn("c:\\dir\\sub\\name.ex.txt", Drive, _MAX_DRIVE, Dir, _MAX_DIR, File, _MAX_FNAME, Ext, _MAX_EXT), 0);
        ok_a(Drive, "c:");
        ok_a(Dir, "\\dir\\sub\\");
        ok_a(File, "name.ex");
        ok_a(Ext, ".txt");
        ok_int(pfn("c:\\dir\\sub\\name.ex.txt", Drive, _MAX_DRIVE, Dir, 4, File, _MAX_FNAME, Ext, _MAX_EXT), ERANGE);
        ok_int(Dir[0], 0);
        ok_int(pfn("c:\\dir\\sub\\name.ex.txt", NULL, 3, NULL, 0, NULL, 0, NULL, 0), EINVAL));
    BOTH(_mktemp, "_mktemp", "_o__mktemp",
        char Path[] = "oXXXXXX";
        ok_ptr_eq(pfn(Path), Path);
        ok_int(Path[0], 'o');
        ok_int(Path[1], 'a');
        ok(strlen(Path) == 7 && !strchr(Path, 'X'), "%s: wrong name\n", Name);
        char Bad[] = "oXX";
        ok_ptr_eq(pfn(Bad), NULL));
    BOTH(_mktemp_s, "_mktemp_s", "_o__mktemp_s",
        char Path[] = "oXXXXXX";
        ok_int(pfn(Path, 8), 0);
        ok_int(Path[0], 'o');
        ok_int(Path[1], 'a');
        char Bad[] = "oXX";
        ok_int(pfn(Bad, 4), EINVAL);
        ok_int(Bad[0], 0));
    BOTH(_searchenv, "_searchenv", "_o__searchenv",
        char Buffer[_MAX_PATH];
        _close(Open6());
        pfn("o_file.tmp", "O_PATH", Buffer);
        ok_a(Buffer, NarrowFile);
        pfn("o_missing", "O_PATH", Buffer);
        ok_int(Buffer[0], 0));
    BOTH(_searchenv_s, "_searchenv_s", "_o__searchenv_s",
        char Buffer[_MAX_PATH];
        _close(Open6());
        ok_int(pfn("o_file.tmp", "O_PATH", Buffer, _MAX_PATH), 0);
        ok_a(Buffer, NarrowFile);
        ok_int(pfn("o_missing", "O_PATH", Buffer, _MAX_PATH), ENOENT);
        ok_int(Buffer[0], 0);
        ok_int(pfn("o_file.tmp", "O_PATH", NULL, 9), EINVAL));
    BOTH(_waccess, "_waccess", "_o__waccess",
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", 0), 0);
        ok_int(pfn(L"o_file.tmp", 6), 0);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_READONLY);
        errno = 0;
        ok_int(pfn(L"o_file.tmp", 2), -1);
        ok_int(errno, EACCES);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_NORMAL);
        errno = 0;
        ok_int(pfn(L"o_missing", 0), -1);
        ok_int(errno, ENOENT));
    BOTH(_waccess_s, "_waccess_s", "_o__waccess_s",
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", 6), 0);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_READONLY);
        ok_int(pfn(L"o_file.tmp", 2), EACCES);
        SetFileAttributesA(FILE_NAME, FILE_ATTRIBUTE_NORMAL);
        ok_int(pfn(L"o_missing", 0), ENOENT);
        ok_int(pfn(L"o_file.tmp", 9), EINVAL));
    BOTH(_wchmod, "_wchmod", "_o__wchmod",
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", _S_IREAD), 0);
        ok(GetFileAttributesA(FILE_NAME) & FILE_ATTRIBUTE_READONLY, "%s: not read-only\n", Name);
        ok_int(pfn(L"o_file.tmp", _S_IREAD | _S_IWRITE), 0);
        ok(!(GetFileAttributesA(FILE_NAME) & FILE_ATTRIBUTE_READONLY), "%s: read-only\n", Name);
        errno = 0;
        ok_int(pfn(L"o_missing", _S_IREAD), -1);
        ok_int(errno, ENOENT));
    BOTH(_wcreat, "_wcreat", "_o__wcreat",
        int File;
        _close(Open6());
        File = pfn(L"o_file.tmp", _S_IREAD | _S_IWRITE);
        ok(File >= 0, "%s: %d\n", Name, File);
        ok_int(_filelength(File), 0);
        _close(File);
        errno = 0;
        ok_int(pfn(L"o_missing\\x", _S_IWRITE), -1);
        ok_int(errno, ENOENT));
    BOTH(_wsopen_s, "_wsopen_s", "_o__wsopen_s",
        int File = 9;
        _close(Open6());
        ok_int(pfn(&File, L"o_file.tmp", _O_RDWR, _SH_DENYRW, 0), 0);
        ok_int(_filelength(File), 6);
        ok_int(_open(FILE_NAME, _O_RDONLY), -1);
        _close(File);
        ok_int(pfn(&File, L"o_missing", _O_RDONLY, _SH_DENYNO, 0), ENOENT);
        ok_int(File, -1);
        ok_int(pfn(NULL, L"o_file.tmp", _O_RDONLY, _SH_DENYNO, 0), EINVAL));
    BOTH(_wsopen_dispatch, "_wsopen_dispatch", "_o__wsopen_dispatch",
        int File = 9;
        _close(Open6());
        ok_int(pfn(L"o_file.tmp", _O_RDWR, _SH_DENYRW, 0, &File, 1), 0);
        ok_int(_filelength(File), 6);
        _close(File);
        ok_int(pfn(L"o_missing", _O_RDONLY, _SH_DENYNO, 0, &File, 1), ENOENT);
        ok_int(File, -1));
    BOTH(_wunlink, "_wunlink", "_o__wunlink",
        _close(Open6());
        ok_int(pfn(L"o_file.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn(L"o_file.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wremove, "_wremove", "_o__wremove",
        _close(Open6());
        ok_int(pfn(L"o_file.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn(L"o_file.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wrename, "_wrename", "_o__wrename",
        _close(Open6());
        DeleteFileA("o_new.tmp");
        ok_int(pfn(L"o_file.tmp", L"o_new.tmp"), 0);
        ok_int(GetFileAttributesA(FILE_NAME), INVALID_FILE_ATTRIBUTES);
        _close(Open6());
        errno = 0;
        ok_int(pfn(L"o_file.tmp", L"o_new.tmp"), -1);
        ok_int(errno, EEXIST);
        DeleteFileA("o_new.tmp");
        errno = 0;
        ok_int(pfn(L"o_missing", L"o_new.tmp"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wmkdir, "_wmkdir", "_o__wmkdir",
        RemoveDirectoryA("o_dir");
        ok_int(pfn(L"o_dir"), 0);
        ok(GetFileAttributesA("o_dir") & FILE_ATTRIBUTE_DIRECTORY, "%s: no directory\n", Name);
        errno = 0;
        ok_int(pfn(L"o_dir"), -1);
        ok_int(errno, EEXIST);
        RemoveDirectoryA("o_dir");
        errno = 0;
        ok_int(pfn(L"o_missing\\x"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wrmdir, "_wrmdir", "_o__wrmdir",
        CreateDirectoryA("o_dir", NULL);
        ok_int(pfn(L"o_dir"), 0);
        ok_int(GetFileAttributesA("o_dir"), INVALID_FILE_ATTRIBUTES);
        errno = 0;
        ok_int(pfn(L"o_dir"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wchdir, "_wchdir", "_o__wchdir",
        wchar_t Buffer[MAX_PATH];
        CreateDirectoryA("o_dir", NULL);
        ok_int(pfn(L"o_dir"), 0);
        GetCurrentDirectoryW(MAX_PATH, Buffer);
        ok(wcsstr(Buffer, L"o_dir") != NULL, "%s: wrong directory\n", Name);
        SetCurrentDirectoryW(Directory);
        RemoveDirectoryA("o_dir");
        errno = 0;
        ok_int(pfn(L"o_missing"), -1);
        ok_int(errno, ENOENT));
    BOTH(_wgetcwd, "_wgetcwd", "_o__wgetcwd",
        wchar_t Buffer[MAX_PATH], Expected[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, Expected);
        ok_ptr_eq(pfn(Buffer, MAX_PATH), Buffer);
        ok_w(Buffer, Expected);
        errno = 0;
        ok_ptr_eq(pfn(Buffer, 2), NULL);
        ok_int(errno, ERANGE));
    BOTH(_wgetdcwd, "_wgetdcwd", "_o__wgetdcwd",
        wchar_t Buffer[MAX_PATH], Expected[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, Expected);
        ok_ptr_eq(pfn(0, Buffer, MAX_PATH), Buffer);
        ok_w(Buffer, Expected);
        ok_ptr_eq(pfn(_getdrive(), Buffer, MAX_PATH), Buffer);
        ok_w(Buffer, Expected));
    BOTH(_wfullpath, "_wfullpath", "_o__wfullpath",
        wchar_t Buffer[MAX_PATH];
        ok_ptr_eq(pfn(Buffer, L"C:\\a\\.\\b\\..\\c.txt", MAX_PATH), Buffer);
        ok_w(Buffer, L"C:\\a\\c.txt");
        errno = 0;
        ok_ptr_eq(pfn(Buffer, L"C:\\abc", 3), NULL);
        ok_int(errno, ERANGE));
    BOTH(_wmakepath, "_wmakepath", "_o__wmakepath",
        wchar_t Buffer[_MAX_PATH];
        pfn(Buffer, L"c", L"\\dir\\sub", L"name.ex", L"txt");
        ok_w(Buffer, L"c:\\dir\\sub\\name.ex.txt");
        pfn(Buffer, NULL, NULL, L"name", NULL);
        ok_w(Buffer, L"name"));
    BOTH(_wmakepath_s, "_wmakepath_s", "_o__wmakepath_s",
        wchar_t Buffer[_MAX_PATH];
        ok_int(pfn(Buffer, _MAX_PATH, L"c:", L"\\dir\\sub\\", L"name.ex", L".txt"), 0);
        ok_w(Buffer, L"c:\\dir\\sub\\name.ex.txt");
        ok_int(pfn(Buffer, 8, L"c:", L"\\dir\\", L"name", NULL), ERANGE);
        ok_int(Buffer[0], 0);
        ok_int(pfn(NULL, 8, L"c", NULL, NULL, NULL), EINVAL));
    BOTH(_wsplitpath, "_wsplitpath", "_o__wsplitpath",
        wchar_t Drive[_MAX_DRIVE], Dir[_MAX_DIR], File[_MAX_FNAME], Ext[_MAX_EXT];
        pfn(L"c:\\dir\\sub\\name.ex.txt", Drive, Dir, File, Ext);
        ok_w(Drive, L"c:");
        ok_w(Dir, L"\\dir\\sub\\");
        ok_w(File, L"name.ex");
        ok_w(Ext, L".txt");
        pfn(L"x", Drive, Dir, File, Ext);
        ok_w(Drive, L"");
        ok_w(File, L"x"));
    BOTH(_wsplitpath_s, "_wsplitpath_s", "_o__wsplitpath_s",
        wchar_t Drive[_MAX_DRIVE], Dir[_MAX_DIR], File[_MAX_FNAME], Ext[_MAX_EXT];
        ok_int(pfn(L"c:\\dir\\sub\\name.ex.txt", Drive, _MAX_DRIVE, Dir, _MAX_DIR, File, _MAX_FNAME, Ext, _MAX_EXT), 0);
        ok_w(Drive, L"c:");
        ok_w(Dir, L"\\dir\\sub\\");
        ok_w(File, L"name.ex");
        ok_w(Ext, L".txt");
        ok_int(pfn(L"c:\\dir\\sub\\name.ex.txt", Drive, _MAX_DRIVE, Dir, 4, File, _MAX_FNAME, Ext, _MAX_EXT), ERANGE);
        ok_int(Dir[0], 0);
        ok_int(pfn(L"c:\\dir\\sub\\name.ex.txt", NULL, 3, NULL, 0, NULL, 0, NULL, 0), EINVAL));
    BOTH(_wmktemp, "_wmktemp", "_o__wmktemp",
        wchar_t Path[] = L"oXXXXXX";
        ok_ptr_eq(pfn(Path), Path);
        ok_int(Path[0], 'o');
        ok_int(Path[1], 'a');
        ok(wcslen(Path) == 7 && !wcschr(Path, L'X'), "%s: wrong name\n", Name);
        wchar_t Bad[] = L"oXX";
        ok_ptr_eq(pfn(Bad), NULL));
    BOTH(_wmktemp_s, "_wmktemp_s", "_o__wmktemp_s",
        wchar_t Path[] = L"oXXXXXX";
        ok_int(pfn(Path, 8), 0);
        ok_int(Path[0], 'o');
        ok_int(Path[1], 'a');
        wchar_t Bad[] = L"oXX";
        ok_int(pfn(Bad, 4), EINVAL);
        ok_int(Bad[0], 0));
    BOTH(_wsearchenv, "_wsearchenv", "_o__wsearchenv",
        wchar_t Buffer[_MAX_PATH], Expected[_MAX_PATH];
        _close(Open6());
        GetCurrentDirectoryW(MAX_PATH, Expected);
        if (wcslen(Expected) > 3) wcscat(Expected, L"\\");
        wcscat(Expected, L"o_file.tmp");
        pfn(L"o_file.tmp", L"O_PATH", Buffer);
        ok_w(Buffer, Expected);
        pfn(L"o_missing", L"O_PATH", Buffer);
        ok_int(Buffer[0], 0));
    BOTH(_wsearchenv_s, "_wsearchenv_s", "_o__wsearchenv_s",
        wchar_t Buffer[_MAX_PATH], Expected[_MAX_PATH];
        _close(Open6());
        GetCurrentDirectoryW(MAX_PATH, Expected);
        if (wcslen(Expected) > 3) wcscat(Expected, L"\\");
        wcscat(Expected, L"o_file.tmp");
        ok_int(pfn(L"o_file.tmp", L"O_PATH", Buffer, _MAX_PATH), 0);
        ok_w(Buffer, Expected);
        ok_int(pfn(L"o_missing", L"O_PATH", Buffer, _MAX_PATH), ENOENT);
        ok_int(Buffer[0], 0);
        ok_int(pfn(L"o_file.tmp", L"O_PATH", NULL, 9), EINVAL));
    BOTH(_getdrive, "_getdrive", "_o__getdrive",
        wchar_t Current[MAX_PATH];
        GetCurrentDirectoryW(MAX_PATH, Current);
        ok_int(pfn(), (Current[0] | 0x20) - 'a' + 1));
    BOTH(_getdrives, "_getdrives", "_o__getdrives",
        ok_int(pfn(), GetLogicalDrives()));
    BOTH(_chdrive, "_chdrive", "_o__chdrive",
        ok_int(pfn(_getdrive()), 0);
        errno = 0;
        ok_int(pfn(99), -1);
        ok_int(errno, EACCES));
    BOTH(_getdiskfree, "_getdiskfree", "_o__getdiskfree",
        struct _diskfree_t Data = { 0 };
        ULARGE_INTEGER Total;
        ok_int(pfn(0, &Data), 0);
        GetDiskFreeSpaceExW(NULL, NULL, &Total, NULL);
        ok_int((unsigned __int64)Data.total_clusters * Data.sectors_per_cluster * Data.bytes_per_sector, Total.QuadPart);
        ok(Data.avail_clusters <= Data.total_clusters, "%s: more free than there is\n", Name);
        ok_int(pfn(99, &Data), ERROR_INVALID_PARAMETER));
}

START_TEST(o_file)
{
    _invalid_parameter_handler Previous;
    TEST_DIRECTORY Test;
    wchar_t *Variable;

    if (!EnterDirectory(&Test))
        return;
    Previous = _set_invalid_parameter_handler(IgnoreInvalidParameter);
    Variable = SaveVariable(L"O_PATH");
    GetCurrentDirectoryW(MAX_PATH, Directory);
    _wputenv_s(L"O_PATH", Directory);
    TestDescriptors();
    TestInformation();
    if (GetNarrowFile())
        TestNames();
    else
        skip("The ANSI name of the directory is too long\n");
    RestoreVariable(L"O_PATH", Variable);
    LeaveDirectory(&Test);
    _set_invalid_parameter_handler(Previous);
}
