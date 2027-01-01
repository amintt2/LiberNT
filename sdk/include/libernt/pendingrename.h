/*
 * PROJECT:     LiberNT pending rename library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     File operations for the next start
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _PENDING_RENAME
{
    PCUNICODE_STRING Existing;  /* NT path */
    PCUNICODE_STRING New;       /* NT path, or NULL to delete the file */
    BOOLEAN Replace;
} PENDING_RENAME, *PPENDING_RENAME;

/* Adds all operations behind those that are there already, in this order, or none of them */
NTSTATUS
AddPendingRenames(
    _In_reads_(Count) const PENDING_RENAME *Renames,
    _In_ ULONG Count);
