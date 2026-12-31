/*
 * PROJECT:     LiberNT NetAPI DLL
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Copy DFS information into one buffer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

BOOL
DfsIsKnownLevel(
    _In_ DWORD Level);

NET_API_STATUS
DfsPackInfo(
    _In_ DWORD Level,
    _In_opt_ const void *Source,
    _In_ DWORD Count,
    _Outptr_result_maybenull_ LPBYTE *Buffer);

VOID
DfsFreeInfo(
    _In_ DWORD Level,
    _In_opt_ PVOID Source,
    _In_ DWORD Count);
