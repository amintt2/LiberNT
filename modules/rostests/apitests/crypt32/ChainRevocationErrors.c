/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests that every answer of a revocation provider reaches the right place of the chain
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define UNKNOWN (CERT_TRUST_REVOCATION_STATUS_UNKNOWN | CERT_TRUST_IS_OFFLINE_REVOCATION)
#define SILENT 0xffffffff

static DWORD ClientAnswer, IssuerAnswer;

__declspec(dllexport) BOOL WINAPI
CertDllVerifyRevocation(DWORD Encoding, DWORD Type, DWORD Count, void *Contexts[], DWORD Flags, CERT_REVOCATION_PARA *Para,
                        CERT_REVOCATION_STATUS *Status)
{
    PCCERT_CONTEXT Certificate = Contexts[0];
    DWORD Answer = CRYPT_E_NO_REVOCATION_CHECK;

    if (Certificate->cbCertEncoded == sizeof(ClientCert) && !memcmp(Certificate->pbCertEncoded, ClientCert, sizeof(ClientCert)))
        Answer = ClientAnswer;
    else if (Certificate->cbCertEncoded == sizeof(IssuerCert) &&
             !memcmp(Certificate->pbCertEncoded, IssuerCert, sizeof(IssuerCert)))
        Answer = IssuerAnswer;
    if (Answer == SILENT)
    {
        SetLastError(ERROR_SUCCESS);
        return FALSE;
    }
    Status->dwIndex = 0;
    Status->dwError = Answer;
    SetLastError(Answer);
    return !Answer;
}

static void
CheckChain(HCERTCHAINENGINE Engine, HCERTSTORE Store, PCCERT_CONTEXT Client, const char *Name, DWORD Flags, DWORD ClientError,
           DWORD IssuerError, DWORD RootError)
{
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CHAIN_CONTEXT Chain;
    CERT_CHAIN_ELEMENT **Elements;

    if (!CertGetCertificateChain(Engine, Client, NULL, Store, &Para, Flags, NULL, &Chain))
    {
        ok(FALSE, "%s: no chain, error %#lx\n", Name, GetLastError());
        return;
    }
    ok(Chain->cChain == 1 && Chain->rgpChain[0]->cElement == 3, "%s: the chain is not complete\n", Name);
    if (Chain->cChain == 1 && Chain->rgpChain[0]->cElement == 3)
    {
        Elements = Chain->rgpChain[0]->rgpElement;
        ok(Elements[0]->TrustStatus.dwErrorStatus == ClientError, "%s: end certificate %#lx, expected %#lx\n", Name,
           Elements[0]->TrustStatus.dwErrorStatus, ClientError);
        ok(Elements[1]->TrustStatus.dwErrorStatus == IssuerError, "%s: intermediate %#lx, expected %#lx\n", Name,
           Elements[1]->TrustStatus.dwErrorStatus, IssuerError);
        ok(Elements[2]->TrustStatus.dwErrorStatus == RootError, "%s: root %#lx, expected %#lx\n", Name,
           Elements[2]->TrustStatus.dwErrorStatus, RootError);
        ok(Chain->rgpChain[0]->TrustStatus.dwErrorStatus == (ClientError | IssuerError | RootError), "%s: simple chain %#lx\n",
           Name, Chain->rgpChain[0]->TrustStatus.dwErrorStatus);
    }
    ok(Chain->TrustStatus.dwErrorStatus == (ClientError | IssuerError | RootError), "%s: chain %#lx, expected %#lx\n", Name,
       Chain->TrustStatus.dwErrorStatus, ClientError | IssuerError | RootError);
    CertFreeCertificateChain(Chain);
}

/* Expected values: Learn, CERT_TRUST_STATUS and CertVerifyRevocation */
static void
CheckAnswers(HCERTCHAINENGINE Engine, HCERTSTORE Store, PCCERT_CONTEXT Client)
{
    static const struct
    {
        const char *Name;
        DWORD ClientAnswer;
        DWORD IssuerAnswer;
        DWORD ClientError;
        DWORD IssuerError;
    } Cases[] =
    {
        { "both good", ERROR_SUCCESS, ERROR_SUCCESS, 0, 0 },
        { "end certificate revoked", CRYPT_E_REVOKED, ERROR_SUCCESS, CERT_TRUST_IS_REVOKED, 0 },
        { "intermediate revoked", ERROR_SUCCESS, CRYPT_E_REVOKED, 0, CERT_TRUST_IS_REVOKED },
        { "intermediate revoked, trust error", ERROR_SUCCESS, CERT_E_REVOKED, 0, CERT_TRUST_IS_REVOKED },
        { "intermediate offline", ERROR_SUCCESS, CRYPT_E_REVOCATION_OFFLINE, 0, UNKNOWN },
        { "end certificate offline, intermediate revoked", CRYPT_E_REVOCATION_OFFLINE, CRYPT_E_REVOKED, UNKNOWN,
          CERT_TRUST_IS_REVOKED },
        { "end certificate, bad signature", NTE_BAD_SIGNATURE, ERROR_SUCCESS, UNKNOWN, 0 },
        { "intermediate, no memory", ERROR_SUCCESS, ERROR_OUTOFMEMORY, 0, UNKNOWN },
        { "end certificate, no reason given", SILENT, ERROR_SUCCESS, CERT_TRUST_REVOCATION_STATUS_UNKNOWN, 0 },
        { "end certificate revoked, intermediate without a reason", CRYPT_E_REVOKED, SILENT, CERT_TRUST_IS_REVOKED,
          CERT_TRUST_REVOCATION_STATUS_UNKNOWN },
    };
    DWORD i;

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        ClientAnswer = Cases[i].ClientAnswer;
        IssuerAnswer = Cases[i].IssuerAnswer;
        CheckChain(Engine, Store, Client, Cases[i].Name, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, Cases[i].ClientError,
                   Cases[i].IssuerError, 0);
        CheckChain(Engine, Store, Client, Cases[i].Name, CERT_CHAIN_REVOCATION_CHECK_CHAIN, Cases[i].ClientError,
                   Cases[i].IssuerError, 0);
        CheckChain(Engine, Store, Client, Cases[i].Name, CERT_CHAIN_REVOCATION_CHECK_END_CERT, Cases[i].ClientError, 0, 0);
    }
}

static void
CheckNoProvider(HCERTCHAINENGINE Engine, HCERTSTORE Store, PCCERT_CONTEXT Client)
{
    CERT_REVOCATION_STATUS Status = { sizeof(Status), 7, 0, 7 };

    CheckChain(Engine, Store, Client, "no provider", CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, UNKNOWN, UNKNOWN, 0);
    ok(!CertVerifyRevocation(X509_ASN_ENCODING, CERT_CONTEXT_REVOCATION_TYPE, 1, (void **)&Client, 0, NULL, &Status),
       "A certificate passed without a provider\n");
    ok(Status.dwError == CRYPT_E_NO_REVOCATION_DLL && !Status.dwIndex && !Status.dwReason, "Status %#lx, index %lu, reason %lu\n",
       Status.dwError, Status.dwIndex, Status.dwReason);
}

START_TEST(ChainRevocationErrors)
{
    CERT_CHAIN_ENGINE_CONFIG Config = { sizeof(Config) };
    HCRYPTOIDFUNCSET Set = CryptInitOIDFunctionSet(CRYPT_OID_VERIFY_REVOCATION_FUNC, 0);
    WCHAR Saved[1024], Path[MAX_PATH], *Provider;
    DWORD Size = ARRAYSIZE(Saved);
    HCERTCHAINENGINE Engine;
    HCERTSTORE Store;
    PCCERT_CONTEXT Client;

    if (!CryptGetDefaultOIDDllList(Set, X509_ASN_ENCODING, Saved, &Size))
    {
        skip("The list of providers is not readable, error %#lx\n", GetLastError());
        return;
    }
    Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
    CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert), CERT_STORE_ADD_ALWAYS, NULL);
    Config.hExclusiveRoot = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
    CertAddEncodedCertificateToStore(Config.hExclusiveRoot, X509_ASN_ENCODING, RootCert, sizeof(RootCert), CERT_STORE_ADD_ALWAYS,
                                     NULL);
    Client = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    ok(CertCreateCertificateChainEngine(&Config, &Engine), "No engine, error %#lx\n", GetLastError());

    for (Provider = Saved; *Provider; Provider += wcslen(Provider) + 1)
        CryptUnregisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_REVOCATION_FUNC, Provider);
    CheckNoProvider(Engine, Store, Client);
    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    if (CryptRegisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_REVOCATION_FUNC, CRYPT_REGISTER_FIRST_INDEX, Path))
    {
        CheckAnswers(Engine, Store, Client);
        CryptUnregisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_REVOCATION_FUNC, Path);
    }
    else
        skip("Registering a provider failed with %#lx\n", GetLastError());
    for (Provider = Saved; *Provider; Provider += wcslen(Provider) + 1)
        ok(CryptRegisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_REVOCATION_FUNC, CRYPT_REGISTER_LAST_INDEX,
                                           Provider), "%ls was not restored, error %#lx\n", Provider, GetLastError());

    CertFreeCertificateChainEngine(Engine);
    CertFreeCertificateContext(Client);
    CertCloseStore(Config.hExclusiveRoot, 0);
    CertCloseStore(Store, 0);
}
