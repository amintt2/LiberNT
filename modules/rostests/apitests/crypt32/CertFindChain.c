/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check CertFindChainInStore: filters, order, private keys and errors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CERT_CHAIN_FIND_BY_ISSUER_PARA_HAS_EXTRA_FIELDS
#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define NO_KEY (CERT_CHAIN_FIND_BY_ISSUER_NO_KEY_FLAG | CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG)

static const BYTE *Refused;
static DWORD RefusedSize;

static BOOL WINAPI
Filter(PCCERT_CONTEXT Cert, void *Argument)
{
    ++*(DWORD *)Argument;
    return Cert->cbCertEncoded != RefusedSize || memcmp(Cert->pbCertEncoded, Refused, RefusedSize);
}

static PCCERT_CONTEXT
Add(HCERTSTORE Store, const BYTE *Encoded, DWORD Size)
{
    PCCERT_CONTEXT Cert = NULL;

    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Encoded, Size, CERT_STORE_ADD_NEW, &Cert),
       "Adding a certificate failed with %#lx\n", GetLastError());
    return Cert;
}

static DWORD
Count(HCERTSTORE Store, DWORD Flags, const CERT_CHAIN_FIND_BY_ISSUER_PARA *Para)
{
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    DWORD Found = 0;

    while (Found < 100 && (Chain = CertFindChainInStore(Store, X509_ASN_ENCODING, Flags, CERT_CHAIN_FIND_BY_ISSUER, Para, Chain)))
        Found++;
    ok(!Chain, "Endless search\n");
    CertFreeCertificateChain(Chain);
    return Found;
}

static void
CheckOne(PCSTR Name, HCERTSTORE Store, DWORD Flags, const CERT_CHAIN_FIND_BY_ISSUER_PARA *Para, PCCERT_CONTEXT Expected,
         DWORD Elements)
{
    PCCERT_CHAIN_CONTEXT Chain;

    SetLastError(0xdeadbeef);
    Chain = CertFindChainInStore(Store, X509_ASN_ENCODING, Flags, CERT_CHAIN_FIND_BY_ISSUER, Para, NULL);
    ok((Chain != NULL) == (Expected != NULL), "%s: chain %p, error %#lx\n", Name, Chain, GetLastError());
    if (!Expected)
        ok(GetLastError() == CRYPT_E_NOT_FOUND, "%s: error %#lx\n", Name, GetLastError());
    if (!Chain)
        return;
    if (Expected)
    {
        ok(Chain->rgpChain[0]->rgpElement[0]->pCertContext == Expected, "%s: wrong certificate\n", Name);
        ok(Chain->rgpChain[0]->cElement == Elements, "%s: %lu elements\n", Name, Chain->rgpChain[0]->cElement);
        ok(Chain->TrustStatus.dwErrorStatus & CERT_TRUST_IS_UNTRUSTED_ROOT, "%s: unknown root is trusted, status %#lx\n", Name,
           Chain->TrustStatus.dwErrorStatus);
    }
    Chain = CertFindChainInStore(Store, X509_ASN_ENCODING, Flags, CERT_CHAIN_FIND_BY_ISSUER, Para, Chain);
    ok(!Chain, "%s: a second certificate was found\n", Name);
    CertFreeCertificateChain(Chain);
}

static void
CheckRejected(PCSTR Name, HCERTSTORE Store, DWORD Flags, DWORD Type, const void *Para)
{
    PCCERT_CHAIN_CONTEXT Chain;

    SetLastError(0xdeadbeef);
    Chain = CertFindChainInStore(Store, X509_ASN_ENCODING, Flags, Type, Para, NULL);
    ok(!Chain, "%s: found a chain\n", Name);
    ok(GetLastError() == (DWORD)E_INVALIDARG, "%s: error %#lx\n", Name, GetLastError());
    CertFreeCertificateChain(Chain);
}

START_TEST(CertFindChain)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CERT_CHAIN_FIND_BY_ISSUER_PARA Para = { sizeof(Para) };
    CRYPT_KEY_PROV_INFO Key = { NULL };
    PCCERT_CONTEXT Root, Issuer, Client, Server;
    DWORD Calls = 0, ChainIndex = 77, ElementIndex = 77, OldSize;
    WCHAR Container[] = L"compat-no-such-container";
    CERT_NAME_BLOB Issuers[2];

    ok(Store != NULL, "CertOpenStore failed with %#lx\n", GetLastError());
    if (!Store)
        return;
    Root = Add(Store, RootCert, sizeof(RootCert));
    Issuer = Add(Store, IssuerCert, sizeof(IssuerCert));
    Client = Add(Store, ClientCert, sizeof(ClientCert));
    Server = Add(Store, ServerCert, sizeof(ServerCert));
    if (!Root || !Issuer || !Client || !Server)
        goto Done;

    /* Learn, CertFindChainInStore and CERT_CHAIN_FIND_BY_ISSUER_PARA */
    ok(Count(Store, NO_KEY, &Para) == 4, "Not every certificate was found\n");
    ok(Count(Store, NO_KEY, NULL) == 0, "A search without parameters found something\n");
    CheckOne("no private key", Store, CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG, &Para, NULL, 0);

    Issuers[0] = Issuer->pCertInfo->Subject;
    Para.cIssuer = 1;
    Para.rgIssuer = Issuers;
    Para.pdwIssuerChainIndex = &ChainIndex;
    Para.pdwIssuerElementIndex = &ElementIndex;
    CheckOne("issuer", Store, NO_KEY, &Para, Client, 3);
    ok(ChainIndex == 0 && ElementIndex == 1, "Issuer at %lu, %lu\n", ChainIndex, ElementIndex);
    Issuers[0] = Root->pCertInfo->Subject;
    ok(Count(Store, NO_KEY, &Para) == 4, "An issuer higher in the chain was not matched\n");
    Issuers[0] = Client->pCertInfo->Subject;
    CheckOne("nobody's issuer", Store, NO_KEY, &Para, NULL, 0);
    Issuers[1] = Issuer->pCertInfo->Subject;
    Para.cIssuer = 2;
    CheckOne("second issuer", Store, NO_KEY, &Para, Client, 3);
    Issuers[1].cbData--;
    CheckOne("truncated issuer", Store, NO_KEY, &Para, NULL, 0);
    Para.cIssuer = 0;

    OldSize = Para.cbSize;
    Para.cbSize = FIELD_OFFSET(CERT_CHAIN_FIND_BY_ISSUER_PARA, pdwIssuerChainIndex);
    Para.pszUsageIdentifier = szOID_PKIX_KP_EMAIL_PROTECTION;
    ok(Count(Store, NO_KEY, &Para) == 2, "Certificates without usages were not found\n");
    Refused = RootCert;
    RefusedSize = sizeof(RootCert);
    Para.pfnFindCallback = Filter;
    Para.pvFindArg = &Calls;
    CheckOne("usage and callback", Store, NO_KEY, &Para, Issuer, 2);
    ok(Calls == 2, "%lu calls\n", Calls);
    Para.pfnFindCallback = NULL;
    Para.pszUsageIdentifier = NULL;
    Para.cbSize = OldSize;

    Key.pwszContainerName = Container;
    Key.dwProvType = PROV_RSA_FULL;
    Key.dwKeySpec = AT_SIGNATURE;
    ok(CertSetCertificateContextProperty(Server, CERT_KEY_PROV_INFO_PROP_ID, 0, &Key), "Setting the key failed with %#lx\n",
       GetLastError());
    CheckOne("private key", Store, CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG, &Para, Server, 2);
    Para.dwKeySpec = AT_SIGNATURE;
    CheckOne("key specification", Store, CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG, &Para, Server, 2);
    Para.dwKeySpec = AT_KEYEXCHANGE;
    CheckOne("other key specification", Store, CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG, &Para, NULL, 0);
    Para.dwKeySpec = 0;
    Para.dwAcquirePrivateKeyFlags = CRYPT_ACQUIRE_SILENT_FLAG;
    CheckOne("key that cannot be compared", Store,
             CERT_CHAIN_FIND_BY_ISSUER_CACHE_ONLY_URL_FLAG | CERT_CHAIN_FIND_BY_ISSUER_COMPARE_KEY_FLAG, &Para, NULL, 0);

    CheckRejected("unknown type", Store, NO_KEY, 2, &Para);
    CheckRejected("unknown flag", Store, NO_KEY | 0x100, CERT_CHAIN_FIND_BY_ISSUER, &Para);
    CheckRejected("no parameters", Store, NO_KEY, CERT_CHAIN_FIND_BY_ISSUER, NULL);
    Para.cbSize = sizeof(DWORD);
    CheckRejected("short parameters", Store, NO_KEY, CERT_CHAIN_FIND_BY_ISSUER, &Para);

Done:
    CertFreeCertificateContext(Root);
    CertFreeCertificateContext(Issuer);
    CertFreeCertificateContext(Client);
    CertFreeCertificateContext(Server);
    CertCloseStore(Store, 0);
}
