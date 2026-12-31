/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choosing the CRL that answers for a certificate
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

BOOL CrlIsSignedBy(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Issuer);
BOOL CrlCoversCertificate(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Subject);
PCCRL_CONTEXT CrlFindNewest(HCERTSTORE Store, PCCERT_CONTEXT Subject, PCCERT_CONTEXT Issuer, BOOL Current, BOOL *Present);
