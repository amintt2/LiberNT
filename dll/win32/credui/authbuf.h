/*
 * PROJECT:     LiberNT Credentials UI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Shared declarations for authentication buffers
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

PWSTR
AnsiToWide(
    _In_opt_ PCSTR Text);

VOID
FreeAuthStrings(
    _Inout_updates_(3) PWSTR *Strings);

BOOL
ReadAuthUserName(
    _In_ LPCVOID Buffer,
    _In_ ULONG Size,
    _Out_writes_(Chars) PWSTR UserName,
    _In_ ULONG Chars);

/* Packs for the prompt, WholeName leaves the domain in front of the user name */
BOOL
PackAuthStrings(
    _In_ DWORD Flags,
    _In_ BOOL WholeName,
    _In_ PCWSTR UserName,
    _In_ PWSTR Password,
    _Out_writes_bytes_opt_(*Size) PBYTE Buffer,
    _Inout_ DWORD *Size);
