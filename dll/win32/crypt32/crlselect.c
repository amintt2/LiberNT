/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choosing the CRL that answers for a certificate
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <string.h>
#include <wchar.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crlselect.h"

static BOOL
IssuerMaySignCrls(PCCERT_CONTEXT Issuer)
{
    BYTE Usage[2];

    SetLastError(ERROR_INVALID_DATA);
    if (CertGetIntendedKeyUsage(X509_ASN_ENCODING, Issuer->pCertInfo, Usage, sizeof(Usage)))
        return (Usage[0] & CERT_CRL_SIGN_KEY_USAGE) != 0;
    return GetLastError() == ERROR_SUCCESS;
}

BOOL
CrlIsSignedBy(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Issuer)
{
    return CertCompareCertificateName(X509_ASN_ENCODING, &Crl->pCrlInfo->Issuer, &Issuer->pCertInfo->Subject) &&
           IssuerMaySignCrls(Issuer) &&
           CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_CRL, (void *)Crl,
                                             CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (void *)Issuer, 0, NULL);
}

/* RFC 5280, 4.2.1.1: the key, or the issuer and serial number of the certificate, of the authority that signed */
static BOOL
CrlNamesAuthority(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Issuer)
{
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_AUTHORITY_KEY_IDENTIFIER2, Crl->pCrlInfo->cExtension, Crl->pCrlInfo->rgExtension);
    CERT_AUTHORITY_KEY_ID2_INFO *Info;
    BYTE KeyId[64];
    DWORD Size, i;
    BOOL Names = TRUE;

    if (!Extension)
        return TRUE;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_AUTHORITY_KEY_ID2, Extension->Value.pbData, Extension->Value.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &Info, &Size))
        return FALSE;
    if (Info->KeyId.cbData)
    {
        Size = sizeof(KeyId);
        Names = CertGetCertificateContextProperty(Issuer, CERT_KEY_IDENTIFIER_PROP_ID, KeyId, &Size) &&
                Size == Info->KeyId.cbData && !memcmp(KeyId, Info->KeyId.pbData, Size);
    }
    if (Names && Info->AuthorityCertIssuer.cAltEntry)
    {
        Names = FALSE;
        for (i = 0; !Names && i < Info->AuthorityCertIssuer.cAltEntry; i++)
        {
            CERT_ALT_NAME_ENTRY *Entry = &Info->AuthorityCertIssuer.rgAltEntry[i];

            Names = Entry->dwAltNameChoice == CERT_ALT_NAME_DIRECTORY_NAME &&
                    CertCompareCertificateName(X509_ASN_ENCODING, &Entry->DirectoryName, &Issuer->pCertInfo->Issuer) &&
                    CertCompareIntegerBlob(&Info->AuthorityCertSerialNumber, &Issuer->pCertInfo->SerialNumber);
        }
    }
    LocalFree(Info);
    return Names;
}

static BOOL
CrlExtensionsAreKnown(const CRL_INFO *Info)
{
    DWORD i, j;

    if (CertFindExtension(szOID_DELTA_CRL_INDICATOR, Info->cExtension, Info->rgExtension))
        return FALSE;
    for (i = 0; i < Info->cExtension; i++)
    {
        if (Info->rgExtension[i].fCritical && strcmp(Info->rgExtension[i].pszObjId, szOID_ISSUING_DIST_POINT))
            return FALSE;
    }
    for (i = 0; i < Info->cCRLEntry; i++)
    {
        for (j = 0; j < Info->rgCRLEntry[i].cExtension; j++)
        {
            if (Info->rgCRLEntry[i].rgExtension[j].fCritical)
                return FALSE;
        }
    }
    return TRUE;
}

static BOOL
CrlCoversKind(const CRL_ISSUING_DIST_POINT *Point, PCCERT_CONTEXT Subject)
{
    CERT_BASIC_CONSTRAINTS2_INFO Constraints = { FALSE };
    DWORD Size = sizeof(Constraints);
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_BASIC_CONSTRAINTS2, Subject->pCertInfo->cExtension, Subject->pCertInfo->rgExtension);

    if (Extension && !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_BASIC_CONSTRAINTS2, Extension->Value.pbData,
                                          Extension->Value.cbData, 0, NULL, &Constraints, &Size))
        return FALSE;
    return Constraints.fCA ? !Point->fOnlyContainsUserCerts : !Point->fOnlyContainsCACerts;
}

static BOOL
PointNamesMatch(const CERT_ALT_NAME_INFO *First, const CERT_ALT_NAME_INFO *Second)
{
    DWORD i, j;

    for (i = 0; i < First->cAltEntry; i++)
    {
        for (j = 0; j < Second->cAltEntry; j++)
        {
            const CERT_ALT_NAME_ENTRY *One = &First->rgAltEntry[i], *Two = &Second->rgAltEntry[j];

            if (One->dwAltNameChoice != Two->dwAltNameChoice)
                continue;
            if (One->dwAltNameChoice == CERT_ALT_NAME_URL && !wcscmp(One->pwszURL, Two->pwszURL))
                return TRUE;
            if (One->dwAltNameChoice == CERT_ALT_NAME_DIRECTORY_NAME &&
                CertCompareCertificateName(X509_ASN_ENCODING, (CERT_NAME_BLOB *)&One->DirectoryName,
                                           (CERT_NAME_BLOB *)&Two->DirectoryName))
                return TRUE;
        }
    }
    return FALSE;
}

static BOOL
CrlCoversPoint(const CRL_ISSUING_DIST_POINT *Point, PCCERT_CONTEXT Subject)
{
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_CRL_DIST_POINTS, Subject->pCertInfo->cExtension, Subject->pCertInfo->rgExtension);
    CRL_DIST_POINTS_INFO *Points;
    DWORD Size, i;
    BOOL Covers = FALSE;

    if (Point->DistPointName.dwDistPointNameChoice == CRL_DIST_POINT_NO_NAME)
        return TRUE;
    if (Point->DistPointName.dwDistPointNameChoice != CRL_DIST_POINT_FULL_NAME || !Extension ||
        !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_CRL_DIST_POINTS, Extension->Value.pbData, Extension->Value.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &Points, &Size))
        return FALSE;
    for (i = 0; !Covers && i < Points->cDistPoint; i++)
    {
        Covers = !Points->rgDistPoint[i].CRLIssuer.cAltEntry && !Points->rgDistPoint[i].ReasonFlags.cbData &&
                 Points->rgDistPoint[i].DistPointName.dwDistPointNameChoice == CRL_DIST_POINT_FULL_NAME &&
                 PointNamesMatch(&Point->DistPointName.FullName, &Points->rgDistPoint[i].DistPointName.FullName);
    }
    LocalFree(Points);
    return Covers;
}

BOOL
CrlCoversCertificate(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Subject)
{
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_ISSUING_DIST_POINT, Crl->pCrlInfo->cExtension, Crl->pCrlInfo->rgExtension);
    CRL_ISSUING_DIST_POINT *Point;
    DWORD Size;
    BOOL Covers;

    if (!CertCompareCertificateName(X509_ASN_ENCODING, &Crl->pCrlInfo->Issuer, &Subject->pCertInfo->Issuer) ||
        !CrlExtensionsAreKnown(Crl->pCrlInfo))
        return FALSE;
    if (!Extension)
        return TRUE;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ISSUING_DIST_POINT, Extension->Value.pbData, Extension->Value.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &Point, &Size))
        return FALSE;
    Covers = !Point->fIndirectCRL && !Point->OnlySomeReasonFlags.cbData && CrlCoversKind(Point, Subject) &&
             CrlCoversPoint(Point, Subject);
    LocalFree(Point);
    return Covers;
}

static BOOL
CrlListsCertificate(PCCRL_CONTEXT Crl, PCCERT_CONTEXT Subject)
{
    CRL_ENTRY *Entry = NULL;

    return CertFindCertificateInCRL(Subject, Crl, 0, NULL, &Entry) && Entry;
}

static BOOL
CrlReplaces(PCCRL_CONTEXT Crl, PCCRL_CONTEXT Best, PCCERT_CONTEXT Subject)
{
    const LONG Order = Best ? CompareFileTime(&Crl->pCrlInfo->ThisUpdate, &Best->pCrlInfo->ThisUpdate) : 1;

    return Order > 0 || (!Order && CrlListsCertificate(Crl, Subject));
}

/* Returns nothing when a newer CRL that cannot be followed names the certificate */
PCCRL_CONTEXT
CrlFindNewest(HCERTSTORE Store, PCCERT_CONTEXT Subject, PCCERT_CONTEXT Issuer, BOOL Current, BOOL *Present)
{
    PCCRL_CONTEXT Crl = NULL, Best = NULL, Doubt = NULL;

    *Present = FALSE;
    while ((Crl = CertFindCRLInStore(Store, X509_ASN_ENCODING, 0, CRL_FIND_ISSUED_BY, Issuer, Crl)))
    {
        PCCRL_CONTEXT *Target = &Best;
        BOOL Named;

        if (!CrlIsSignedBy(Crl, Issuer))
            continue;
        Named = CrlNamesAuthority(Crl, Issuer);
        if (Named)
            *Present = TRUE;
        if (Current && CertVerifyCRLTimeValidity(NULL, Crl->pCrlInfo))
            continue;
        if (!Named || !CrlCoversCertificate(Crl, Subject))
        {
            if (!CrlListsCertificate(Crl, Subject))
                continue;
            Target = &Doubt;
        }
        if (!CrlReplaces(Crl, *Target, Subject))
            continue;
        CertFreeCRLContext(*Target);
        *Target = CertDuplicateCRLContext(Crl);
    }
    if (Best && Doubt && CrlReplaces(Doubt, Best, Subject))
    {
        CertFreeCRLContext(Best);
        Best = NULL;
    }
    CertFreeCRLContext(Doubt);
    return Best;
}
