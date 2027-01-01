/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Deciding whether an OCSP answer can be believed
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <string.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "ocspcheck.h"

static BOOL
HasCriticalExtension(DWORD Count, const CERT_EXTENSION *Extensions)
{
    DWORD i;

    for (i = 0; i < Count; i++)
    {
        if (Extensions[i].fCritical)
            return TRUE;
    }
    return FALSE;
}

static BOOL
ResponderExtensionsAreKnown(const CERT_INFO *Info)
{
    static const char *const Known[] = { szOID_KEY_USAGE, szOID_ENHANCED_KEY_USAGE, szOID_BASIC_CONSTRAINTS2 };
    DWORD i, j;

    for (i = 0; i < Info->cExtension; i++)
    {
        for (j = 0; j < ARRAYSIZE(Known) && strcmp(Info->rgExtension[i].pszObjId, Known[j]); j++)
            ;
        if (j == ARRAYSIZE(Known) && Info->rgExtension[i].fCritical)
            return FALSE;
    }
    return TRUE;
}

static BOOL
ResponderMaySign(CERT_INFO *Info)
{
    BYTE Bits[2];

    SetLastError(ERROR_INVALID_DATA);
    if (CertGetIntendedKeyUsage(X509_ASN_ENCODING, Info, Bits, sizeof(Bits)))
        return (Bits[0] & CERT_DIGITAL_SIGNATURE_KEY_USAGE) != 0;
    return GetLastError() == ERROR_SUCCESS;
}

static BOOL
ResponderHasOcspUsage(const CERT_INFO *Info)
{
    const CERT_EXTENSION *Extension = CertFindExtension(szOID_ENHANCED_KEY_USAGE, Info->cExtension, Info->rgExtension);
    CERT_ENHKEY_USAGE *Usage;
    DWORD Size, i;
    BOOL Found = FALSE;

    if (!Extension || !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ENHANCED_KEY_USAGE, Extension->Value.pbData,
                                           Extension->Value.cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &Usage, &Size))
        return FALSE;
    for (i = 0; !Found && i < Usage->cUsageIdentifier; i++)
        Found = !strcmp(Usage->rgpszUsageIdentifier[i], szOID_PKIX_KP_OCSP_SIGNING);
    LocalFree(Usage);
    return Found;
}

/* TODO: a responder certificate without id-pkix-ocsp-nocheck is refused, because its own revocation is not checked */
static BOOL
ResponderIsTrusted(PCCERT_CONTEXT Responder, const CERT_INFO *Issuer)
{
    CERT_INFO *Info = Responder->pCertInfo;

    return CertCompareCertificateName(X509_ASN_ENCODING, &Info->Issuer, (CERT_NAME_BLOB *)&Issuer->Subject) &&
           !CertVerifyTimeValidity(NULL, Info) &&
           CertFindExtension(szOID_PKIX_OCSP_NOCHECK, Info->cExtension, Info->rgExtension) &&
           ResponderExtensionsAreKnown(Info) && ResponderMaySign(Info) && ResponderHasOcspUsage(Info) &&
           CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, (void *)Responder,
                                             CRYPT_VERIFY_CERT_SIGN_ISSUER_PUBKEY, (void *)&Issuer->SubjectPublicKeyInfo,
                                             0, NULL);
}

static BOOL
IsSignedWith(CRYPT_DATA_BLOB *Signed, const CERT_PUBLIC_KEY_INFO *Key)
{
    return CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_BLOB, Signed,
                                             CRYPT_VERIFY_CERT_SIGN_ISSUER_PUBKEY, (void *)Key, 0, NULL);
}

static BOOL
IsNamedResponder(const OCSP_BASIC_RESPONSE_INFO *Info, const CERT_INFO *Signer)
{
    BYTE Hash[20];
    DWORD Size = sizeof(Hash);

    if (Info->dwResponderIdChoice == OCSP_BASIC_BY_NAME_RESPONDER_ID)
        return CertCompareCertificateName(X509_ASN_ENCODING, (CERT_NAME_BLOB *)&Info->ByNameResponderId,
                                          (CERT_NAME_BLOB *)&Signer->Subject);
    return Info->dwResponderIdChoice == OCSP_BASIC_BY_KEY_RESPONDER_ID && Info->ByKeyResponderId.cbData == sizeof(Hash) &&
           CryptHashCertificate(0, CALG_SHA1, 0, Signer->SubjectPublicKeyInfo.PublicKey.pbData,
                                Signer->SubjectPublicKeyInfo.PublicKey.cbData, Hash, &Size) &&
           !memcmp(Info->ByKeyResponderId.pbData, Hash, sizeof(Hash));
}

BOOL
OcspHasAddress(PCCERT_CONTEXT Certificate)
{
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_AUTHORITY_INFO_ACCESS, Certificate->pCertInfo->cExtension, Certificate->pCertInfo->rgExtension);
    CERT_AUTHORITY_INFO_ACCESS *Access;
    DWORD Size, i;
    BOOL Found = FALSE;

    if (!Extension || !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_AUTHORITY_INFO_ACCESS, Extension->Value.pbData,
                                           Extension->Value.cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &Access, &Size))
        return FALSE;
    for (i = 0; !Found && i < Access->cAccDescr; i++)
        Found = !strcmp(Access->rgAccDescr[i].pszAccessMethod, szOID_PKIX_OCSP) &&
                Access->rgAccDescr[i].AccessLocation.dwAltNameChoice == CERT_ALT_NAME_URL;
    LocalFree(Access);
    return Found;
}

/* RFC 6960, 3.2 and 4.2.2.2: the answer names its signer: the issuer, or a responder with a certificate of the issuer */
BOOL
OcspIsSignedFor(const OCSP_BASIC_SIGNED_RESPONSE_INFO *Response, const CERT_INFO *Issuer)
{
    CERT_SIGNED_CONTENT_INFO Content;
    OCSP_BASIC_RESPONSE_INFO *Info;
    CRYPT_DATA_BLOB Signed;
    BOOL Trusted;
    DWORD i, Size;

    Content.ToBeSigned = Response->ToBeSigned;
    Content.SignatureAlgorithm = Response->SignatureInfo.SignatureAlgorithm;
    Content.Signature = Response->SignatureInfo.Signature;
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, X509_CERT, &Content,
                             CRYPT_ENCODE_ALLOC_FLAG | CRYPT_ENCODE_NO_SIGNATURE_BYTE_REVERSAL_FLAG, NULL, &Signed.pbData,
                             &Signed.cbData))
        return FALSE;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, OCSP_BASIC_RESPONSE, Response->ToBeSigned.pbData, Response->ToBeSigned.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &Info, &Size))
    {
        LocalFree(Signed.pbData);
        return FALSE;
    }
    Trusted = IsNamedResponder(Info, Issuer) && IsSignedWith(&Signed, &Issuer->SubjectPublicKeyInfo);
    for (i = 0; !Trusted && i < Response->SignatureInfo.cCertEncoded; i++)
    {
        const CERT_BLOB *Encoded = &Response->SignatureInfo.rgCertEncoded[i];
        PCCERT_CONTEXT Responder = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded->pbData, Encoded->cbData);

        if (!Responder)
            continue;
        Trusted = IsNamedResponder(Info, Responder->pCertInfo) && ResponderIsTrusted(Responder, Issuer) &&
                  IsSignedWith(&Signed, &Responder->pCertInfo->SubjectPublicKeyInfo);
        CertFreeCertificateContext(Responder);
    }
    LocalFree(Info);
    LocalFree(Signed.pbData);
    return Trusted;
}

/* RFC 5019, 4: an answer without nextUpdate or outside its period is refused */
BOOL
OcspEntryIsCurrent(const OCSP_BASIC_RESPONSE_INFO *Info, const OCSP_BASIC_RESPONSE_ENTRY *Entry)
{
    FILETIME Now;

    GetSystemTimeAsFileTime(&Now);
    return CompareFileTime(&Entry->ThisUpdate, &Now) <= 0 && CompareFileTime(&Entry->NextUpdate, &Now) >= 0 &&
           !HasCriticalExtension(Info->cExtension, Info->rgExtension) &&
           !HasCriticalExtension(Entry->cExtension, Entry->rgExtension);
}
