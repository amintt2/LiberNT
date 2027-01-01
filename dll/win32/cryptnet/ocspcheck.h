/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Deciding whether an OCSP answer can be believed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

BOOL OcspHasAddress(PCCERT_CONTEXT Certificate);
BOOL OcspIsSignedFor(const OCSP_BASIC_SIGNED_RESPONSE_INFO *Response, const CERT_INFO *Issuer);
BOOL OcspEntryIsCurrent(const OCSP_BASIC_RESPONSE_INFO *Info, const OCSP_BASIC_RESPONSE_ENTRY *Entry);
