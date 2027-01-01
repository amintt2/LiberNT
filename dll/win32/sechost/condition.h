/*
 * PROJECT:     LiberNT security host
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Conditions of access control entries in text and in binary form
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

struct sddl_domain_context;

BOOL
parse_sid(
    _Inout_ struct sddl_domain_context *context,
    _In_ const WCHAR *string,
    _Out_opt_ const WCHAR **end,
    _Out_opt_ SID *pisid,
    _Out_ DWORD *size);

VOID
print_string(
    _In_ const WCHAR *string,
    _In_ int cch,
    _Inout_opt_ WCHAR **pwptr,
    _Inout_opt_ ULONG *plen);

BOOL
print_sid(
    _In_ PSID psid,
    _Inout_opt_ WCHAR **pwptr,
    _Inout_opt_ ULONG *plen);

/* Reads a condition in parentheses; without a buffer only its size is returned */
BOOL
ParseCondition(
    _Inout_ struct sddl_domain_context *Context,
    _Inout_ PCWSTR *String,
    _Out_opt_ PBYTE Buffer,
    _Out_ PDWORD Size);

/* The colon after the letter of the next section, or the end; colons in parentheses and quotes do not count */
PCWSTR
FindSectionEnd(
    _In_ PCWSTR Text);

BOOL
PrintCondition(
    _In_reads_bytes_(Size) const BYTE *Data,
    _In_ DWORD Size,
    _Inout_opt_ PWSTR *Text,
    _Inout_opt_ PULONG Length);
