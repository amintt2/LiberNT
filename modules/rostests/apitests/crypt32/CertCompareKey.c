/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that CRYPT_ACQUIRE_COMPARE_KEY_FLAG refuses the private key of another certificate
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define CONTAINER L"LiberNT compare key test"

static void
CheckKey(PCSTR Name, const BYTE *Encoded, DWORD Size, DWORD Flags, DWORD Expected)
{
    CRYPT_KEY_PROV_INFO Info = { (LPWSTR)CONTAINER, NULL, PROV_RSA_AES, 0, 0, NULL, AT_KEYEXCHANGE };
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE Key = 0;
    BOOL Free = FALSE, Ret;
    DWORD KeySpec = 0;

    ok(Cert != NULL, "%s: no certificate\n", Name);
    if (!Cert)
        return;
    ok(CertSetCertificateContextProperty(Cert, CERT_KEY_PROV_INFO_PROP_ID, 0, &Info), "%s: error %#lx\n", Name, GetLastError());
    SetLastError(0xdeadbeef);
    Ret = CryptAcquireCertificatePrivateKey(Cert, Flags, NULL, &Key, &KeySpec, &Free);
    ok(Ret == !Expected, "%s: returned %d, error %#lx\n", Name, Ret, GetLastError());
    if (Expected)
        ok(GetLastError() == Expected, "%s: error %#lx, expected %#lx\n", Name, GetLastError(), Expected);
    if (Ret && Free)
        CryptReleaseContext(Key, 0);
    CertFreeCertificateContext(Cert);
}

START_TEST(CertCompareKey)
{
    HCRYPTPROV Provider = 0;
    HCRYPTKEY Key = 0;

    CryptAcquireContextW(&Provider, CONTAINER, NULL, PROV_RSA_AES, CRYPT_DELETEKEYSET);
    Provider = 0;
    ok(CryptAcquireContextW(&Provider, CONTAINER, NULL, PROV_RSA_AES, CRYPT_NEWKEYSET), "No container, error %#lx\n", GetLastError());
    if (!Provider)
        return;
    ok(CryptImportKey(Provider, SignerKey, sizeof(SignerKey), 0, 0, &Key), "No key, error %#lx\n", GetLastError());
    if (Key)
        CryptDestroyKey(Key);
    CryptReleaseContext(Provider, 0);

    /* Learn, CryptAcquireCertificatePrivateKey: CRYPT_ACQUIRE_COMPARE_KEY_FLAG and NTE_BAD_PUBLIC_KEY */
    CheckKey("own key", SignerCert, sizeof(SignerCert), CRYPT_ACQUIRE_COMPARE_KEY_FLAG, 0);
    CheckKey("key of another certificate", SmallKeyCert, sizeof(SmallKeyCert), CRYPT_ACQUIRE_COMPARE_KEY_FLAG, NTE_BAD_PUBLIC_KEY);
    CheckKey("key of another type", ServerCert, sizeof(ServerCert), CRYPT_ACQUIRE_COMPARE_KEY_FLAG, NTE_BAD_PUBLIC_KEY);
    CheckKey("not compared", SmallKeyCert, sizeof(SmallKeyCert), 0, 0);
    ok(CryptAcquireContextW(&Provider, CONTAINER, NULL, PROV_RSA_AES, CRYPT_DELETEKEYSET), "Error %#lx\n", GetLastError());
}
