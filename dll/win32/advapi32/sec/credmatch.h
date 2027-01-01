/*
 * PROJECT:     LiberNT Advanced API
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choose the domain credential that fits a target
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

const CREDENTIALW *
FindDomainCredential(
    _In_ const CREDENTIAL_TARGET_INFORMATIONW *Target,
    _In_ DWORD Type,
    _In_reads_(Count) PCREDENTIALW *Credentials,
    _In_ DWORD Count);

SIZE_T
PackCredentials(
    _In_reads_(Count) const CREDENTIALW **Credentials,
    _In_ DWORD Count,
    _Out_writes_bytes_opt_(Size) PCREDENTIALW *Buffer,
    _In_ SIZE_T Size);
