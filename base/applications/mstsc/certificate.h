/*
 * PROJECT:     LiberNT Remote Desktop Client
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Validation of the certificate of the remote computer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define CERTIFICATE_UNKNOWN_ISSUER 0x01
#define CERTIFICATE_OTHER_NAME     0x02
#define CERTIFICATE_OUT_OF_DATE    0x04
#define CERTIFICATE_OTHER_USAGE    0x08
#define CERTIFICATE_REFUSED        0x10

#define FINGERPRINT_SIZE 32

typedef enum _CERTIFICATE_ACCESS
{
    CertificateAsk,
    CertificateAllowed,
    CertificateRefused,
    CertificateForbidden,
} CERTIFICATE_ACCESS;

typedef enum _UNPROTECTED_ACCESS
{
    UnprotectedAsk,
    UnprotectedAllowed,
    /* The computer had a protected connection before, somebody may have taken it away */
    UnprotectedDowngrade,
    UnprotectedForbidden,
} UNPROTECTED_ACCESS;

DWORD GetCertificateProblems(PCCERT_CONTEXT Certificate, PCWSTR Server);
BOOL GetCertificateFingerprint(PCCERT_CONTEXT Certificate, BYTE Fingerprint[FINGERPRINT_SIZE]);
BOOL IsCertificateRemembered(PCWSTR Server, const BYTE Fingerprint[FINGERPRINT_SIZE]);
BOOL RememberCertificate(PCWSTR Server, const BYTE Fingerprint[FINGERPRINT_SIZE]);
CERTIFICATE_ACCESS GetCertificateAccess(PCWSTR Server, DWORD Problems, const BYTE *Fingerprint);
BOOL RememberProtectedConnection(PCWSTR Server);
BOOL AllowUnprotectedConnection(PCWSTR Server);
UNPROTECTED_ACCESS GetUnprotectedAccess(PCWSTR Server);
BOOL ConfirmServerCertificate(PCCERT_CONTEXT Certificate, PCWSTR Server);
BOOL ConfirmUnprotectedConnection(PCWSTR Server, BOOL *Asked);
