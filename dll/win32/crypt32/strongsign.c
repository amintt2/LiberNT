/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Strong signature requirements for hashes, keys and certificate chains
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CRYPT_OID_INFO_HAS_EXTRA_FIELDS
#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

#define STRONG_RSA_BITS 2047
#define STRONG_ECDSA_BITS 256
#define SERIALIZED_FLAGS (CERT_STRONG_SIGN_ENABLE_CRL_CHECK | CERT_STRONG_SIGN_ENABLE_OCSP_CHECK)

static BOOL
StrongSignIsSha2(PCWSTR Hash)
{
    return !_wcsicmp(Hash, BCRYPT_SHA256_ALGORITHM) || !_wcsicmp(Hash, BCRYPT_SHA384_ALGORITHM) ||
           !_wcsicmp(Hash, BCRYPT_SHA512_ALGORITHM);
}

static BOOL
StrongSignIsKeyIdentifier(const CERT_STRONG_SIGN_PARA *Para)
{
    return !strcmp(Para->pszOID, szOID_CERT_STRONG_KEY_OS_1);
}

/* Returns MAXDWORD, which no key satisfies, when the text up to the next pair is not a number */
DWORD
StrongSignReadBits(const WCHAR *Text)
{
    DWORD Bits = 0;

    if (!*Text || *Text == L';')
        return MAXDWORD;
    for (; *Text && *Text != L';'; Text++)
    {
        if (*Text < L'0' || *Text > L'9' || Bits > MAXWORD)
            return MAXDWORD;
        Bits = Bits * 10 + (*Text - L'0');
    }
    return Bits;
}

BOOL
StrongSignIsValid(const CERT_STRONG_SIGN_PARA *Para, DWORD Flags)
{
    if (!Para || Para->cbSize != sizeof(*Para) || !Para->pvInfo ||
        (Para->dwInfoChoice != CERT_STRONG_SIGN_SERIALIZED_INFO_CHOICE && Para->dwInfoChoice != CERT_STRONG_SIGN_OID_INFO_CHOICE) ||
        (Para->dwInfoChoice == CERT_STRONG_SIGN_SERIALIZED_INFO_CHOICE && (Para->pSerializedInfo->dwFlags & ~SERIALIZED_FLAGS)) ||
        (Flags & ~CERT_CHAIN_STRONG_SIGN_DISABLE_END_CHECK_FLAG))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (Para->dwInfoChoice == CERT_STRONG_SIGN_OID_INFO_CHOICE && strcmp(Para->pszOID, szOID_CERT_STRONG_SIGN_OS_1) &&
        !StrongSignIsKeyIdentifier(Para))
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
    return TRUE;
}

static BOOL
StrongSignAllowsHash(const CERT_STRONG_SIGN_PARA *Para, PCWSTR Hash, PCWSTR KeyName)
{
    static const PCWSTR KeyNames[] = { BCRYPT_RSA_ALGORITHM, CERT_STRONG_SIGN_ECDSA_ALGORITHM, BCRYPT_DSA_ALGORITHM };
    PCWSTR List;
    DWORD i;

    if (Para->dwInfoChoice == CERT_STRONG_SIGN_OID_INFO_CHOICE)
        return StrongSignIsSha2(Hash) || (StrongSignIsKeyIdentifier(Para) && !_wcsicmp(Hash, BCRYPT_SHA1_ALGORITHM));
    if (!(List = Para->pSerializedInfo->pwszCNGSignHashAlgids))
        return FALSE;
    if (KeyName)
        return CRYPT_FindStrongSignPair(List, KeyName, Hash) != NULL;
    for (i = 0; i < ARRAYSIZE(KeyNames); i++)
    {
        if (CRYPT_FindStrongSignPair(List, KeyNames[i], Hash))
            return TRUE;
    }
    return FALSE;
}

static BOOL
StrongSignAllowsKey(const CERT_STRONG_SIGN_PARA *Para, CERT_PUBLIC_KEY_INFO *Key)
{
    const PCWSTR KeyName = CRYPT_StrongSignKeyName(Key);
    const DWORD Bits = KeyName ? CertGetPublicKeyLength(X509_ASN_ENCODING, Key) : 0;
    PCWSTR Minimum;

    if (!Bits)
        return FALSE;
    if (Para->dwInfoChoice == CERT_STRONG_SIGN_OID_INFO_CHOICE)
        return Bits >= (wcscmp(KeyName, BCRYPT_RSA_ALGORITHM) ? STRONG_ECDSA_BITS : STRONG_RSA_BITS);
    if (!Para->pSerializedInfo->pwszCNGPubKeyMinBitLengths)
        return TRUE;
    Minimum = CRYPT_FindStrongSignPair(Para->pSerializedInfo->pwszCNGPubKeyMinBitLengths, KeyName, NULL);
    return Minimum && Bits >= StrongSignReadBits(Minimum);
}

BOOL WINAPI
CertIsStrongHashToSign(PCCERT_STRONG_SIGN_PARA Para, LPCWSTR Hash, PCCERT_CONTEXT SigningCert)
{
    CERT_PUBLIC_KEY_INFO *Key = SigningCert ? &SigningCert->pCertInfo->SubjectPublicKeyInfo : NULL;
    const PCWSTR KeyName = Key ? CRYPT_StrongSignKeyName(Key) : NULL;

    if (!Hash)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (!StrongSignIsValid(Para, 0))
        return FALSE;
    if ((Key && (!KeyName || !StrongSignAllowsKey(Para, Key))) || !StrongSignAllowsHash(Para, Hash, KeyName))
    {
        SetLastError(NTE_BAD_ALGID);
        return FALSE;
    }
    return TRUE;
}

static BOOL
StrongSignAllowsSignature(const CERT_STRONG_SIGN_PARA *Para, PCCERT_CONTEXT Subject, PCCERT_CONTEXT Issuer)
{
    const CRYPT_OID_INFO *Info = CryptFindOIDInfo(CRYPT_OID_INFO_OID_KEY, Subject->pCertInfo->SignatureAlgorithm.pszObjId,
                                                  CRYPT_SIGN_ALG_OID_GROUP_ID);
    CERT_PUBLIC_KEY_INFO *Key;

    /* TODO: RSASSA-PSS names its hash in the signature parameters and counts as weak */
    if (!Info || !Info->pwszCNGAlgid)
        return FALSE;
    if (!Issuer && !CRYPT_IsCertificateSelfSigned(Subject))
        return StrongSignAllowsHash(Para, Info->pwszCNGAlgid, NULL);
    Key = Issuer ? &Issuer->pCertInfo->SubjectPublicKeyInfo : &Subject->pCertInfo->SubjectPublicKeyInfo;
    return StrongSignAllowsKey(Para, Key) && StrongSignAllowsHash(Para, Info->pwszCNGAlgid, CRYPT_StrongSignKeyName(Key));
}

static BOOL
StrongSignCoversRevocation(const CERT_STRONG_SIGN_PARA *Para)
{
    return Para->dwInfoChoice == CERT_STRONG_SIGN_OID_INFO_CHOICE ||
           (Para->pSerializedInfo->dwFlags & SERIALIZED_FLAGS);
}

void
StrongSignCheckChain(CERT_CHAIN_CONTEXT *Chain, const CERT_STRONG_SIGN_PARA *Para, DWORD Flags)
{
    const DWORD Weak = CERT_TRUST_HAS_WEAK_SIGNATURE | CERT_TRUST_IS_NOT_SIGNATURE_VALID;
    DWORD i, j;

    for (i = 0; i < Chain->cChain; i++)
    {
        CERT_SIMPLE_CHAIN *Simple = Chain->rgpChain[i];

        for (j = 0; j < Simple->cElement; j++)
        {
            PCCERT_CONTEXT Subject = Simple->rgpElement[j]->pCertContext;
            PCCERT_CONTEXT Issuer = j + 1 < Simple->cElement ? Simple->rgpElement[j + 1]->pCertContext : NULL;
            BOOL Strong = StrongSignAllowsSignature(Para, Subject, Issuer);

            if (!i && !j && !(Flags & CERT_CHAIN_STRONG_SIGN_DISABLE_END_CHECK_FLAG))
                Strong = Strong && StrongSignAllowsKey(Para, &Subject->pCertInfo->SubjectPublicKeyInfo);
            if (Strong)
                continue;
            Simple->rgpElement[j]->TrustStatus.dwErrorStatus |= Weak;
            Simple->TrustStatus.dwErrorStatus |= Weak;
            Chain->TrustStatus.dwErrorStatus |= Weak;
        }
    }
}

static BOOL
RevocationWasAsked(const CERT_CHAIN_CONTEXT *Chain, DWORD i, DWORD j, DWORD Flags)
{
    const CERT_SIMPLE_CHAIN *Simple = Chain->rgpChain[i];

    if (Flags & CERT_CHAIN_REVOCATION_CHECK_END_CERT)
        return !i && !j;
    if (!(Flags & (CERT_CHAIN_REVOCATION_CHECK_CHAIN | CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT)))
        return FALSE;
    return j + 1 < Simple->cElement || !CRYPT_IsCertificateSelfSigned(Simple->rgpElement[j]->pCertContext);
}

void
StrongSignCheckRevocation(CERT_CHAIN_CONTEXT *Chain, const CERT_STRONG_SIGN_PARA *Para, DWORD Flags)
{
    const DWORD Unknown = CERT_TRUST_IS_OFFLINE_REVOCATION | CERT_TRUST_REVOCATION_STATUS_UNKNOWN;
    DWORD i, j;

    if (!StrongSignCoversRevocation(Para))
        return;
    /* FIXME: the signatures of CRLs and OCSP responses are not rated, so their answers count as offline */
    for (i = 0; i < Chain->cChain; i++)
    {
        for (j = 0; j < Chain->rgpChain[i]->cElement; j++)
        {
            CERT_TRUST_STATUS *Status = &Chain->rgpChain[i]->rgpElement[j]->TrustStatus;

            if (!RevocationWasAsked(Chain, i, j, Flags) || (Status->dwErrorStatus & CERT_TRUST_IS_REVOKED))
                continue;
            Status->dwErrorStatus |= Unknown;
            Chain->rgpChain[i]->TrustStatus.dwErrorStatus |= Unknown;
            Chain->TrustStatus.dwErrorStatus |= Unknown;
        }
    }
}
