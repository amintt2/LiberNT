/*
 * PROJECT:     LiberNT File Name Index Service
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The volumes whose names are known, and the rights of who asks
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#include <libernt/searchfiles.h>

#define VOLUME_COUNT 26
#define FOLDER_LIMIT 256
#define PATH_CHARS 32768

typedef struct _FOUND_FILE
{
    PWSTR Path;
    int Score;
    unsigned Flags;
} FOUND_FILE;

BOOL VolumesStart(HANDLE StopEvent);
void VolumesStop(void);
/* Reads what changed since the last call. The handles stay open for the request only, so that a volume can be locked or
   ejected between two searches. Returns TRUE if a volume is still being read */
BOOL VolumesUpdate(HANDLE Handles[VOLUME_COUNT]);
/* Runs as the user who asks. Returns the number of files, which the caller frees with HeapFree. The search ends early when it
   takes too long or nobody waits at the pipe any more, and Ended says so */
ULONG VolumesFind(const HANDLE Handles[VOLUME_COUNT], const SEARCH_QUERY *Query, FOUND_FILE *Files, ULONG Limit, HANDLE Pipe, BOOL *Ended);

/* What one search on one volume found out about rights */
typedef struct _VOLUME_ACCESS
{
    HANDLE Volume;
    SEARCH_SEEN Seen;
    /* Folders that did not open. Many names can be in one of them */
    ULONG ClosedCount;
    ULONG ClosedNext;
    uint64_t Closed[64];
} VOLUME_ACCESS;

/* Whether the user of this thread may list every folder from the root down and still finds the next name of the path in it */
BOOL AccessMaySee(VOLUME_ACCESS *Access, PCWSTR Path, const uint64_t *Folders, SIZE_T Count);
