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

typedef struct _ENCODED
{
    const BYTE *Data;
    DWORD Size;
} ENCODED;

#define ENCODE(Item) { Item, sizeof(Item) }

static void
CheckCrls(PCSTR Name, const ENCODED *Certs, const ENCODED *Crls, DWORD Count, DWORD Expected)
{
    DWORD Order, i, Flags;

    for (Order = 0; Order < Count; Order++)
    {
        HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
        PCCERT_CONTEXT Issuer = CertCreateCertificateContext(X509_ASN_ENCODING, Certs[1].Data, Certs[1].Size), Subject = NULL;

        ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Certs[0].Data, Certs[0].Size, CERT_STORE_ADD_NEW, &Subject),
           "%s: adding the subject failed with %#lx\n", Name, GetLastError());
        for (i = 0; i < Count; i++)
        {
            const ENCODED *Crl = &Crls[(Order + i) % Count];

            ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, Crl->Data, Crl->Size, CERT_STORE_ADD_ALWAYS, NULL),
               "%s: adding CRL %lu failed with %#lx\n", Name, i, GetLastError());
        }
        Flags = CERT_STORE_REVOCATION_FLAG;
        ok(CertVerifySubjectCertificateContext(Subject, Issuer, &Flags), "%s: failed with %#lx\n", Name, GetLastError());
        ok(Flags == Expected, "%s, order %lu: flags %#lx, expected %#lx\n", Name, Order, Flags, Expected);
        CertFreeCertificateContext(Subject);
        CertFreeCertificateContext(Issuer);
        CertCloseStore(Store, 0);
    }
}

static void
CheckCrlChoice(void)
{
    static const ENCODED Server[] = { ENCODE(ServerCert), ENCODE(RootCert) }, Authority[] = { ENCODE(IssuerCert), ENCODE(RootCert) };
    static const ENCODED Point[] = { ENCODE(PointCert), ENCODE(RootCert) }, Only[] = { ENCODE(OnlyCert), ENCODE(OnlyCert) };
    static const ENCODED OldNew[] = { ENCODE(OldCrl), ENCODE(NewCrl) }, Stale[] = { ENCODE(StaleCrl) };
    static const ENCODED StaleOld[] = { ENCODE(StaleCrl), ENCODE(OldCrl) }, Delta[] = { ENCODE(DeltaCrl) };
    static const ENCODED OldDelta[] = { ENCODE(OldCrl), ENCODE(DeltaCrl) }, Unknown[] = { ENCODE(UnknownCrl) };
    static const ENCODED User[] = { ENCODE(UserCrl) }, Part[] = { ENCODE(PartCrl) }, Indirect[] = { ENCODE(IndirectCrl) };
    static const ENCODED Reason[] = { ENCODE(ReasonCrl) }, OnlyCrls[] = { ENCODE(OnlyCrl) };
    static const ENCODED Client[] = { ENCODE(ClientCert), ENCODE(IssuerCert) }, Issued[] = { ENCODE(CleanCrl), ENCODE(KeyedCrl) };
    static const ENCODED Strange[] = { ENCODE(CleanCrl), ENCODE(StrangeCrl) };

    /* RFC 5280, 5.2, 5.3 and 6.3.3: which CRL covers a certificate, and that unknown critical extensions rule a CRL out */
    CheckCrls("older and newer CRL", Server, OldNew, 2, CERT_STORE_REVOCATION_FLAG);
    /* RFC 5280, 4.2.1.1: the newer one names the authority by the issuer and serial number of its certificate */
    CheckCrls("older CRL of an intermediate", Client, Issued, 1, 0);
    CheckCrls("older and newer CRL of an intermediate", Client, Issued, 2, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("newer CRL of an intermediate that names another key", Client, Strange, 2, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("expired CRL only", Server, Stale, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("expired and current CRL", Server, StaleOld, 2, 0);
    CheckCrls("delta CRL only", Server, Delta, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("revoked by a newer delta CRL", Server, OldDelta, 2, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("unknown critical extension", Server, Unknown, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("CRL of end certificates", Server, User, 1, 0);
    CheckCrls("CRL of end certificates for an authority", Authority, User, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("CRL of the distribution point", Point, Part, 1, 0);
    CheckCrls("CRL of another distribution point", Server, Part, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("indirect CRL", Server, Indirect, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("CRL of some reasons", Server, Reason, 1, CERT_STORE_REVOCATION_FLAG);
    CheckCrls("issuer that may not sign CRLs", Only, OnlyCrls, 1, CERT_STORE_REVOCATION_FLAG | CERT_STORE_NO_CRL_FLAG);
}

static void
CheckNoIssuer(void)
{
    static const DWORD Tests[] = { CERT_STORE_SIGNATURE_FLAG, CERT_STORE_REVOCATION_FLAG };
    PCCERT_CONTEXT Subject = CertCreateCertificateContext(X509_ASN_ENCODING, ServerCert, sizeof(ServerCert));
    DWORD Flags = CERT_STORE_TIME_VALIDITY_FLAG, i;

    ok(CertVerifySubjectCertificateContext(Subject, NULL, &Flags) && !Flags, "Time only: flags %#lx\n", Flags);
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Flags = Tests[i];
        SetLastError(0xdeadbeef);
        ok(!CertVerifySubjectCertificateContext(Subject, NULL, &Flags), "Flags %#lx: no issuer was accepted\n", Tests[i]);
        ok(GetLastError() == (DWORD)E_INVALIDARG, "Flags %#lx: error %#lx\n", Tests[i], GetLastError());
        ok(Flags == Tests[i], "Flags %#lx became %#lx\n", Tests[i], Flags);
    }
    CertFreeCertificateContext(Subject);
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
    CheckCrlChoice();
    CheckNoIssuer();
}
