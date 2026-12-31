/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that CertVerifySubjectCertificateContext clears a flag only after the check it stands for
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define ALL_CHECKS (CERT_STORE_SIGNATURE_FLAG | CERT_STORE_TIME_VALIDITY_FLAG | CERT_STORE_REVOCATION_FLAG)

static void
CheckSubject(PCSTR Name, const BYTE *Encoded, DWORD Size, BOOL Damage, const BYTE *Crl, DWORD CrlSize, BOOL DamageCrl,
             DWORD Expected)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    PCCERT_CONTEXT Subject = NULL, Issuer = NULL;
    DWORD Flags = ALL_CHECKS;
    BYTE Copy[512], CrlCopy[512];
    BOOL Ret;

    ok(Store != NULL && Size <= sizeof(Copy) && CrlSize <= sizeof(CrlCopy), "%s: no store\n", Name);
    if (!Store || Size > sizeof(Copy) || CrlSize > sizeof(CrlCopy))
        return;
    memcpy(Copy, Encoded, Size);
    if (Damage)
        Copy[Size - 1] ^= 1;
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, RootCert, sizeof(RootCert), CERT_STORE_ADD_NEW, &Issuer),
       "%s: adding the root failed with %#lx\n", Name, GetLastError());
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Copy, Size, CERT_STORE_ADD_NEW, &Subject),
       "%s: adding the subject failed with %#lx\n", Name, GetLastError());
    if (Crl)
    {
        memcpy(CrlCopy, Crl, CrlSize);
        if (DamageCrl)
            CrlCopy[CrlSize - 1] ^= 1;
        ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, CrlCopy, CrlSize, CERT_STORE_ADD_NEW, NULL),
           "%s: adding the CRL failed with %#lx\n", Name, GetLastError());
    }
    if (Subject && Issuer)
    {
        Ret = CertVerifySubjectCertificateContext(Subject, Issuer, &Flags);
        ok(Ret, "%s: failed with %#lx\n", Name, GetLastError());
        ok(Flags == Expected, "%s: flags %#lx, expected %#lx\n", Name, Flags, Expected);
    }
    CertFreeCertificateContext(Subject);
    CertFreeCertificateContext(Issuer);
    CertCloseStore(Store, 0);
}

START_TEST(CertVerifySubject)
{
    const DWORD NoCrl = CERT_STORE_REVOCATION_FLAG | CERT_STORE_NO_CRL_FLAG;

    /* Learn, CertVerifySubjectCertificateContext: a check that succeeds clears its own flag, the others stay set */
    CheckSubject("good", ServerCert, sizeof(ServerCert), FALSE, OldCrl, sizeof(OldCrl), FALSE, 0);
    CheckSubject("bad signature", ServerCert, sizeof(ServerCert), TRUE, OldCrl, sizeof(OldCrl), FALSE, CERT_STORE_SIGNATURE_FLAG);
    CheckSubject("expired", ExpiredCert, sizeof(ExpiredCert), FALSE, OldCrl, sizeof(OldCrl), FALSE, CERT_STORE_TIME_VALIDITY_FLAG);
    CheckSubject("wrong issuer", ClientCert, sizeof(ClientCert), FALSE, NULL, 0, FALSE, CERT_STORE_SIGNATURE_FLAG | NoCrl);
    CheckSubject("revoked", ServerCert, sizeof(ServerCert), FALSE, NewCrl, sizeof(NewCrl), FALSE, CERT_STORE_REVOCATION_FLAG);
    CheckSubject("no CRL", ServerCert, sizeof(ServerCert), FALSE, NULL, 0, FALSE, NoCrl);
    CheckSubject("CRL with a bad signature", ServerCert, sizeof(ServerCert), FALSE, OldCrl, sizeof(OldCrl), TRUE, NoCrl);
}
