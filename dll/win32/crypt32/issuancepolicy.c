/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Issuance policies requested for a certificate chain
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <wincrypt.h>
#include "crypt32_private.h"

static BOOL
CertAssertsPolicy(PCCERT_CONTEXT Context, PCSTR Identifier, BOOL AcceptAny)
{
    const CERT_EXTENSION *Extension =
        CertFindExtension(szOID_CERT_POLICIES, Context->pCertInfo->cExtension, Context->pCertInfo->rgExtension);
    CERT_POLICIES_INFO *Policies;
    DWORD Size, i;
    BOOL Found = FALSE;

    if (!Extension || !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_CERT_POLICIES, Extension->Value.pbData, Extension->Value.cbData,
                                           CRYPT_DECODE_ALLOC_FLAG, NULL, &Policies, &Size))
        return FALSE;
    for (i = 0; !Found && i < Policies->cPolicyInfo; i++)
    {
        Found = !strcmp(Policies->rgPolicyInfo[i].pszPolicyIdentifier, Identifier) ||
                (AcceptAny && !strcmp(Policies->rgPolicyInfo[i].pszPolicyIdentifier, szOID_ANY_CERT_POLICY));
    }
    LocalFree(Policies);
    return Found;
}

static BOOL
ChainHasExtension(const CERT_SIMPLE_CHAIN *Simple, PCSTR Identifier)
{
    DWORD i;

    for (i = 0; i < Simple->cElement; i++)
    {
        const CERT_INFO *Info = Simple->rgpElement[i]->pCertContext->pCertInfo;

        if (CertFindExtension(Identifier, Info->cExtension, Info->rgExtension))
            return TRUE;
    }
    return FALSE;
}

/* RFC 5280, 6.1: without mappings, each certificate must assert the policy; requireExplicitPolicy asks for no more than that */
static BOOL
ChainAssertsPolicy(const CERT_CHAIN_CONTEXT *Chain, PCSTR Identifier)
{
    const CERT_SIMPLE_CHAIN *Simple = Chain->rgpChain[0];
    const BOOL AcceptAny = !ChainHasExtension(Simple, szOID_INHIBIT_ANY_POLICY);
    DWORD i;

    /* FIXME: policy mappings are not followed, so no policy is accepted in a chain that has one */
    if (ChainHasExtension(Simple, szOID_POLICY_MAPPINGS) || ChainHasExtension(Simple, szOID_LEGACY_POLICY_MAPPINGS))
        return FALSE;
    for (i = 0; i < Simple->cElement; i++)
    {
        PCCERT_CONTEXT Context = Simple->rgpElement[i]->pCertContext;

        if (i && i == Simple->cElement - 1 && CRYPT_IsCertificateSelfSigned(Context))
            break;
        if (!CertAssertsPolicy(Context, Identifier, AcceptAny))
            return FALSE;
    }
    return TRUE;
}

void
ChainCheckIssuancePolicy(CERT_CHAIN_CONTEXT *Chain, const CERT_USAGE_MATCH *Request)
{
    const BOOL Any = Request->dwType == USAGE_MATCH_TYPE_OR;
    BOOL Valid = !Any;
    DWORD i;

    for (i = 0; i < Request->Usage.cUsageIdentifier && Valid != Any; i++)
        Valid = ChainAssertsPolicy(Chain, Request->Usage.rgpszUsageIdentifier[i]);
    if (!Request->Usage.cUsageIdentifier || Valid)
        return;
    Chain->rgpChain[0]->rgpElement[0]->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_NOT_VALID_FOR_USAGE;
    Chain->rgpChain[0]->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_NOT_VALID_FOR_USAGE;
    Chain->TrustStatus.dwErrorStatus |= CERT_TRUST_IS_NOT_VALID_FOR_USAGE;
}
