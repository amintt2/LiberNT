/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     What the service that knows all file names and the programs that ask it say to each other
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <windows.h>
#include <libernt/search.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SEARCH_FILES_SERVICE L"LntIndex"
#define SEARCH_FILES_PIPE L"\\\\.\\pipe\\LiberNT.Search"
#define SEARCH_FILES_INSTANCES 9
#define SEARCH_FILES_VERSION 1
#define SEARCH_FILES_MAX 32
#define SEARCH_FILES_REPLY_BYTES 0x10000
/* Read and write, without the right to serve the pipe */
#define SEARCH_FILES_ACCESS 0x0012019B

/* A volume is still being read, so that names can be missing */
#define SEARCH_FILES_INCOMPLETE 0x01
/* The answer is full or the search took too long. It never says that names were refused */
#define SEARCH_FILES_MORE 0x02

typedef struct _SEARCH_FILES_REQUEST
{
    ULONG Version;
    ULONG Id;
    ULONG Limit;
    /* An empty text only brings the names up to date */
    WCHAR Text[SEARCH_QUERY_CHARS + 1];
} SEARCH_FILES_REQUEST;

/* Followed by Count entries, the best first */
typedef struct _SEARCH_FILES_REPLY
{
    ULONG Version;
    ULONG Id;
    ULONG Count;
    ULONG State;
} SEARCH_FILES_REPLY;

typedef struct _SEARCH_FILES_ENTRY
{
    USHORT Size;
    SHORT Score;
    ULONG Flags;
    WCHAR Path[ANYSIZE_ARRAY];
} SEARCH_FILES_ENTRY;

/* Fails if the other end is not the service. A user has two connections at most, and one that asks nothing for 10 seconds ends */
DWORD SearchFilesConnect(HANDLE *Pipe);
/* Buffer holds a reply of Size bytes. Every entry in it was checked and ends with a zero.
   Cancel is an event or NULL. The connection cannot be used after a failure */
DWORD SearchFilesAsk(HANDLE Pipe, const SEARCH_FILES_REQUEST *Request, SEARCH_FILES_REPLY *Buffer, DWORD Size, HANDLE Cancel, DWORD Timeout);
/* Connects for one question, and again if an earlier connection of this user was still ending */
DWORD SearchFilesQuery(const SEARCH_FILES_REQUEST *Request, SEARCH_FILES_REPLY *Buffer, DWORD Size, HANDLE Cancel, DWORD Timeout);
const SEARCH_FILES_ENTRY *SearchFilesEntry(const SEARCH_FILES_REPLY *Reply, const SEARCH_FILES_ENTRY *Previous);

#ifdef __cplusplus
}
#endif
