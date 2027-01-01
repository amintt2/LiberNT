/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests certificates and CRLs whose two signature algorithm fields differ
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

static void
CheckSignature(DWORD Type, const void *Subject, PCCERT_CONTEXT Root, BOOL Valid)
{
    const BOOL Result = CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, Type, (void *)Subject,
                                                          CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (void *)Root, 0, NULL);

    ok(Result == Valid, "Subject type %lu: result %d, error %#lx\n", Type, Result, GetLastError());
}

/* RFC 5280, 4.1.1.2 and 5.1.1.2: the field outside MUST contain the same algorithm identifier as the field inside */
START_TEST(SignatureAlgorithm)
{
    PCCERT_CONTEXT Root = CertCreateCertificateContext(X509_ASN_ENCODING, RootCert, sizeof(RootCert));
    PCCERT_CONTEXT Server = CertCreateCertificateContext(X509_ASN_ENCODING, ServerCert, sizeof(ServerCert));
    PCCERT_CONTEXT Mismatch = CertCreateCertificateContext(X509_ASN_ENCODING, MismatchCert, sizeof(MismatchCert));
    PCCRL_CONTEXT Crl = CertCreateCRLContext(X509_ASN_ENCODING, NewCrl, sizeof(NewCrl));
    PCCRL_CONTEXT CrlMismatch = CertCreateCRLContext(X509_ASN_ENCODING, MismatchCrl, sizeof(MismatchCrl));
    CERT_CHAIN_ENGINE_CONFIG Config = { sizeof(Config) };
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CHAIN_CONTEXT Chain;
    PCCERT_CONTEXT Issuer;
    HCERTCHAINENGINE Engine;
    HCERTSTORE Store;
    DWORD Flags = CERT_STORE_REVOCATION_FLAG;

    if (!Root || !Server || !Mismatch || !Crl || !CrlMismatch)
    {
        ok(FALSE, "A test object was not decoded, error %#lx\n", GetLastError());
        return;
    }
    CheckSignature(CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, Server, Root, TRUE);
    CheckSignature(CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT, Mismatch, Root, FALSE);
    CheckSignature(CRYPT_VERIFY_CERT_SIGN_SUBJECT_CRL, Crl, Root, TRUE);
    CheckSignature(CRYPT_VERIFY_CERT_SIGN_SUBJECT_CRL, CrlMismatch, Root, FALSE);

    Config.hExclusiveRoot = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
    CertAddCertificateContextToStore(Config.hExclusiveRoot, Root, CERT_STORE_ADD_ALWAYS, NULL);
    ok(CertCreateCertificateChainEngine(&Config, &Engine), "No engine, error %#lx\n", GetLastError());
    if (CertGetCertificateChain(Engine, Mismatch, NULL, NULL, &Para, 0, NULL, &Chain))
    {
        ok(Chain->TrustStatus.dwErrorStatus & CERT_TRUST_IS_NOT_SIGNATURE_VALID, "Chain status %#lx\n",
           Chain->TrustStatus.dwErrorStatus);
        CertFreeCertificateChain(Chain);
    }
    else
        ok(FALSE, "No chain, error %#lx\n", GetLastError());
    CertFreeCertificateChainEngine(Engine);

    Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, NULL);
    CertAddCRLContextToStore(Store, CrlMismatch, CERT_STORE_ADD_ALWAYS, NULL);
    CertAddCertificateContextToStore(Store, Root, CERT_STORE_ADD_ALWAYS, &Issuer);
    ok(CertVerifySubjectCertificateContext(Server, Issuer, &Flags), "Failed, error %#lx\n", GetLastError());
    ok(Flags == (CERT_STORE_REVOCATION_FLAG | CERT_STORE_NO_CRL_FLAG), "Flags %#lx\n", Flags);
    CertFreeCertificateContext(Issuer);
    CertCloseStore(Store, 0);
    CertCloseStore(Config.hExclusiveRoot, 0);
    CertFreeCRLContext(CrlMismatch);
    CertFreeCRLContext(Crl);
    CertFreeCertificateContext(Mismatch);
    CertFreeCertificateContext(Server);
    CertFreeCertificateContext(Root);
}
