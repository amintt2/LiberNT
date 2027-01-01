/*
 * PROJECT:     LiberNT curl
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the LiberNT headers and libraries give curl, and the protocols curl.exe of Windows 11 leaves out
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define CURL_OS "Windows"

#define CURL_DISABLE_GOPHER 1
#define CURL_DISABLE_LDAP 1
#define CURL_DISABLE_LDAPS 1
#define CURL_DISABLE_RTSP 1

#define USE_SCHANNEL 1
#define USE_WINDOWS_SSPI 1
#define USE_WIN32_IDN 1
#define USE_IPV6 1
#define USE_UNIX_SOCKETS 1
#define USE_RESOLV_THREADED 1
#define CURL_HAVE_ZLIB 1

#define HAVE_CLOSESOCKET 1
#define HAVE_FCNTL_H 1
#define HAVE_FREEADDRINFO 1
#define HAVE_GETADDRINFO 1
#define HAVE_GETADDRINFO_THREADSAFE 1
#define HAVE_GETHOSTNAME 1
#define HAVE_GETPEERNAME 1
#define HAVE_GETSOCKNAME 1
#define HAVE_IOCTLSOCKET 1
#define HAVE_IOCTLSOCKET_FIONBIO 1
#define HAVE_IO_H 1
#define HAVE_LOCALE_H 1
#define HAVE_RECV 1
#define HAVE_SEND 1
#define HAVE_SETLOCALE 1
#define HAVE_SIGNAL 1
#define HAVE_SOCKADDR_IN6_SIN6_SCOPE_ID 1
#define HAVE_SOCKET 1
#define HAVE_STDBOOL_H 1
#define HAVE_BOOL_T 1
#define HAVE_STDDEF_H 1
#define HAVE_STDINT_H 1
#define HAVE_STRUCT_SOCKADDR_STORAGE 1
#define HAVE_STRUCT_TIMEVAL 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_UTIME_H 1
#define HAVE_UTIME 1
#define HAVE_ATOMIC 1
#define HAVE_STDATOMIC_H 1

#define SIZEOF_INT 4
#define SIZEOF_LONG 4
#define SIZEOF_OFF_T 4
#define SIZEOF_CURL_OFF_T 8
#define SIZEOF_TIME_T 8
#ifdef _WIN64
#define SIZEOF_SIZE_T 8
#define SIZEOF_CURL_SOCKET_T 8
#define SIZEOF_SSIZE_T 8
#define ssize_t __int64
#else
#define SIZEOF_SIZE_T 4
#define SIZEOF_CURL_SOCKET_T 4
#define SIZEOF_SSIZE_T 4
#define ssize_t int
#endif
