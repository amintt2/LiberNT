/*
 * PROJECT:     LiberNT Unix tools
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Included before every busybox source: the types a recent mingw-w64 has and the UCRT headers lack
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#ifndef RC_INVOKED

#define _OFF_T_DEFINED
typedef long _off_t;
typedef long long off_t;
typedef long long off64_t;
typedef unsigned short mode_t;
typedef unsigned int useconds_t;

#include <_mingw.h>
#undef __MINGW64_VERSION_MAJOR
#define __MINGW64_VERSION_MAJOR 12

#define pollfd _winsock_pollfd
#define inet_pton _winsock_inet_pton
#include <winsock2.h>
#include <ws2tcpip.h>
#undef pollfd
#undef inet_pton
#include <windows.h>
#include <winioctl.h>
#include <ntsecapi.h>
#define _NTDEF_
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#ifndef SSIZE_MAX
#define SSIZE_MAX INTPTR_MAX
#endif

#define O_ACCMODE (_O_RDONLY | _O_WRONLY | _O_RDWR)

#define S_IFIFO _S_IFIFO
#define S_IFBLK 0x3000
#define S_IRUSR _S_IREAD
#define S_IWUSR _S_IWRITE
#define S_IXUSR _S_IEXEC
#define S_IRWXU (S_IRUSR | S_IWUSR | S_IXUSR)
#define S_ISDIR(_mode) (((_mode) & _S_IFMT) == _S_IFDIR)
#define S_ISFIFO(_mode) (((_mode) & _S_IFMT) == _S_IFIFO)
#define S_ISCHR(_mode) (((_mode) & _S_IFMT) == _S_IFCHR)
#define S_ISBLK(_mode) (((_mode) & _S_IFMT) == S_IFBLK)
#define S_ISREG(_mode) (((_mode) & _S_IFMT) == _S_IFREG)

#define atexit _crt_atexit
#define alloca_is_bad_you_should_never_use_it __builtin_alloca
#define getopt_long_only getopt_long
#define strtok_r strtok_s
#define strcasecmp _stricmp
#define strncasecmp _strnicmp

static __inline void *mempcpy(void *_target, const void *_source, size_t _size)
{
    return (char *)memcpy(_target, _source, _size) + _size;
}

typedef struct _REPARSE_DATA_BUFFER
{
    ULONG ReparseTag;
    USHORT ReparseDataLength;
    USHORT Reserved;
    union
    {
        struct
        {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            ULONG Flags;
            WCHAR PathBuffer[1];
        } SymbolicLinkReparseBuffer;
        struct
        {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            WCHAR PathBuffer[1];
        } MountPointReparseBuffer;
        struct
        {
            UCHAR DataBuffer[1];
        } GenericReparseBuffer;
    };
} REPARSE_DATA_BUFFER, *PREPARSE_DATA_BUFFER;

#ifndef REPARSE_DATA_BUFFER_HEADER_SIZE
#define REPARSE_DATA_BUFFER_HEADER_SIZE FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer)
#endif

#ifndef NT_SUCCESS
#define NT_SUCCESS(_status) ((NTSTATUS)(_status) >= 0)
#endif

#ifndef FSCTL_SET_ZERO_DATA
#define FSCTL_SET_ZERO_DATA CTL_CODE(FILE_DEVICE_FILE_SYSTEM, 50, METHOD_BUFFERED, FILE_WRITE_DATA)
typedef struct _FILE_ZERO_DATA_INFORMATION
{
    LARGE_INTEGER FileOffset;
    LARGE_INTEGER BeyondFinalZero;
} FILE_ZERO_DATA_INFORMATION, *PFILE_ZERO_DATA_INFORMATION;
#endif

static __inline int usleep(useconds_t _microseconds)
{
    Sleep((_microseconds + 999) / 1000);
    return 0;
}

static __inline int vasprintf(char **_text, const char *_format, va_list _arguments)
{
    va_list _copy;
    int _length;

    *_text = NULL;
    va_copy(_copy, _arguments);
    _length = _vscprintf(_format, _copy);
    va_end(_copy);
    if (_length < 0 || !(*_text = malloc((size_t)_length + 1)))
        return -1;
    return vsnprintf(*_text, (size_t)_length + 1, _format, _arguments);
}

#endif
