/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Certificate chain search in a store
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CERT_CHAIN_FIND_BY_ISSUER_PARA_HAS_EXTRA_FIELDS
#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

#define FIND_BY_ISSUER_FLAGS                                                                        \
    (CERT_CHAIN_FIND_BY_ISSUER_COMPARE_KEY_FLAG | CERT_CHAIN_FIND_BY_ISSUER_COMPLEX_CHAIN_FLAG |     \
     CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG | CERT_CHAIN_FIND_BY_ISSUER_LOCAL_MACHINE_FLAG |  \
     CERT_CHAIN_FIND_BY_ISSUER_NO_KEY_FLAG | CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_FLAG)

static BOOL
CertAllowsUsage(PCCERT_CONTEXT Context, PCSTR Identifier)
{
    CERT_ENHKEY_USAGE *Usage;
    DWORD Size = 0, i;
    BOOL Allowed;

    if (!CertGetEnhancedKeyUsage(Context, 0, NULL, &Size) || !(Usage = CryptMemAlloc(Size)))
        return FALSE;
    SetLastError(ERROR_SUCCESS);
    Allowed = CertGetEnhancedKeyUsage(Context, 0, Usage, &Size);
    if (Allowed && !Usage->cUsageIdentifier)
        Allowed = GetLastError() == CRYPT_E_NOT_FOUND;
    else if (Allowed)
    {
        for (i = 0; i < Usage->cUsageIdentifier && strcmp(Usage->rgpszUsageIdentifier[i], Identifier); i++)
            ;
        Allowed = i < Usage->cUsageIdentifier;
    }
    CryptMemFree(Usage);
    return Allowed;
}

static BOOL
CertPassesFilters(PCCERT_CONTEXT Context, const CERT_CHAIN_FIND_BY_ISSUER_PARA *Para)
{
    DWORD KeySpec, Size = sizeof(KeySpec);

    if (Para->dwKeySpec && (!CertGetCertificateContextProperty(Context, CERT_KEY_SPEC_PROP_ID, &KeySpec, &Size) ||
                            KeySpec != Para->dwKeySpec))
        return FALSE;
    if (Para->pszUsageIdentifier && !CertAllowsUsage(Context, Para->pszUsageIdentifier))
        return FALSE;
    return !Para->pfnFindCallback || Para->pfnFindCallback(Context, Para->pvFindArg);
}

static BOOL
ChainFindIssuer(PCCERT_CHAIN_CONTEXT Chain, DWORD Flags, const CERT_CHAIN_FIND_BY_ISSUER_PARA *Para)
{
    const DWORD Chains = (Flags & CERT_CHAIN_FIND_BY_ISSUER_COMPLEX_CHAIN_FLAG) ? Chain->cChain : min(Chain->cChain, 1);
    DWORD i, j, k;

    for (i = 0; i < Chains; i++)
    {
        for (j = 0; j < Chain->rgpChain[i]->cElement; j++)
        {
            CERT_INFO *Info = Chain->rgpChain[i]->rgpElement[j]->pCertContext->pCertInfo;

            for (k = 0; k < Para->cIssuer; k++)
            {
                if (!CertCompareCertificateName(X509_ASN_ENCODING, &Info->Issuer, &Para->rgIssuer[k]))
                    continue;
                if (Para->cbSize >= sizeof(*Para))
                {
                    if (Para->pdwIssuerChainIndex)
                        *Para->pdwIssuerChainIndex = i;
                    if (Para->pdwIssuerElementIndex)
                        *Para->pdwIssuerElementIndex = j + 1;
                }
                return TRUE;
            }
        }
    }
    return FALSE;
}

static BOOL
CertKeyMatches(PCCERT_CONTEXT Context, DWORD AcquireFlags)
{
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE Key;
    BOOL Free = FALSE;
    DWORD KeySpec;

    if (!CryptAcquireCertificatePrivateKey(Context, AcquireFlags | CRYPT_ACQUIRE_COMPARE_KEY_FLAG, NULL, &Key, &KeySpec, &Free))
        return FALSE;
    if (Free && KeySpec == CERT_NCRYPT_KEY_SPEC)
        NCryptFreeObject(Key);
    else if (Free)
        CryptReleaseContext(Key, 0);
    return TRUE;
}

PCCERT_CHAIN_CONTEXT WINAPI
CertFindChainInStore(HCERTSTORE Store, DWORD Encoding, DWORD Flags, DWORD Type, const void *Parameter,
                     PCCERT_CHAIN_CONTEXT Previous)
{
    const CERT_CHAIN_FIND_BY_ISSUER_PARA *Para = Parameter;
    const DWORD Search = (Flags & CERT_CHAIN_FIND_BY_ISSUER_NO_KEY_FLAG) ? CERT_FIND_ANY : CERT_FIND_HAS_PRIVATE_KEY;
    const HCERTCHAINENGINE Engine =
        (Flags & CERT_CHAIN_FIND_BY_ISSUER_LOCAL_MACHINE_FLAG) ? HCCE_LOCAL_MACHINE : HCCE_CURRENT_USER;
    const HCERTSTORE Additional = (Flags & CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_FLAG) ? NULL : Store;
    const DWORD ChainFlags =
        (Flags & CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG) ? CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL : 0;
    CERT_CHAIN_PARA ChainPara = { sizeof(ChainPara) };
    PCCERT_CHAIN_CONTEXT Chain;
    PCCERT_CONTEXT Context = NULL;

    if (Previous)
    {
        Context = CertDuplicateCertificateContext(Previous->rgpChain[0]->rgpElement[0]->pCertContext);
        CertFreeCertificateChain(Previous);
    }
    if (!Store || GET_CERT_ENCODING_TYPE(Encoding) != X509_ASN_ENCODING || Type != CERT_CHAIN_FIND_BY_ISSUER || !Para ||
        Para->cbSize < FIELD_OFFSET(CERT_CHAIN_FIND_BY_ISSUER_PARA, pdwIssuerChainIndex) ||
        (Para->cIssuer && !Para->rgIssuer) || (Flags & ~FIND_BY_ISSUER_FLAGS) ||
        (Context && Context->hCertStore != Store))
    {
        CertFreeCertificateContext(Context);
        SetLastError(E_INVALIDARG);
        return NULL;
    }

    while ((Context = CertFindCertificateInStore(Store, Encoding, 0, Search, NULL, Context)))
    {
        if (!CertPassesFilters(Context, Para) ||
            !CertGetCertificateChain(Engine, Context, NULL, Additional, &ChainPara, ChainFlags, NULL, &Chain))
            continue;
        if ((!Para->cIssuer || ChainFindIssuer(Chain, Flags, Para)) &&
            (!(Flags & CERT_CHAIN_FIND_BY_ISSUER_COMPARE_KEY_FLAG) || CertKeyMatches(Context, Para->dwAcquirePrivateKeyFlags)))
        {
            CertFreeCertificateContext(Context);
            return Chain;
        }
        CertFreeCertificateChain(Chain);
    }
    SetLastError(CRYPT_E_NOT_FOUND);
    return NULL;
}
