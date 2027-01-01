/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that CRYPT_ACQUIRE_COMPARE_KEY_FLAG refuses the private key of another certificate
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include <ncrypt.h>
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

static BOOL
CreateCngKey(void)
{
    static WCHAR Name[] = CONTAINER;
    NCryptBuffer Buffer = { sizeof(Name), NCRYPTBUFFER_PKCS_KEY_NAME, Name };
    NCryptBufferDesc Parameters = { NCRYPTBUFFER_VERSION, 1, &Buffer };
    NCRYPT_PROV_HANDLE Provider = 0;
    NCRYPT_KEY_HANDLE Key = 0;
    SECURITY_STATUS Status = NCryptOpenStorageProvider(&Provider, MS_KEY_STORAGE_PROVIDER, 0);

    if (!Status)
        Status = NCryptImportKey(Provider, 0, LEGACY_RSAPRIVATE_BLOB, &Parameters, &Key, (BYTE *)SignerKey, sizeof(SignerKey),
                                 NCRYPT_OVERWRITE_KEY_FLAG);
    ok(!Status, "Storing the CNG key failed with %#lx\n", Status);
    NCryptFreeObject(Key);
    NCryptFreeObject(Provider);
    return !Status;
}

static void
DeleteCngKey(void)
{
    NCRYPT_PROV_HANDLE Provider = 0;
    NCRYPT_KEY_HANDLE Key = 0;

    if (!NCryptOpenStorageProvider(&Provider, MS_KEY_STORAGE_PROVIDER, 0) && !NCryptOpenKey(Provider, &Key, CONTAINER, 0, 0))
        ok(!NCryptDeleteKey(Key, 0), "Deleting the CNG key failed\n");
    NCryptFreeObject(Provider);
}

/* The certificate has no key of its own, so the one with the same issuer and serial number in the personal store gives the key */
static void
CheckStoredKey(PCSTR Name, const BYTE *Encoded, DWORD Size, BOOL Cng, DWORD Flags, DWORD Expected)
{
    CRYPT_KEY_PROV_INFO Info = { (LPWSTR)CONTAINER, NULL, PROV_RSA_AES, 0, 0, NULL, AT_KEYEXCHANGE };
    HCERTSTORE Store = CertOpenSystemStoreW(0, L"MY");
    PCCERT_CONTEXT Stored = NULL, Cert = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);
    HCRYPTPROV_OR_NCRYPT_KEY_HANDLE Key = 0;
    BOOL Free = FALSE, Ret;
    DWORD KeySpec = 0;

    if (Cng)
    {
        Info.pwszProvName = (LPWSTR)MS_KEY_STORAGE_PROVIDER;
        Info.dwProvType = 0;
        Info.dwKeySpec = 0;
        Flags |= CRYPT_ACQUIRE_ALLOW_NCRYPT_KEY_FLAG;
    }
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, SignerCert, sizeof(SignerCert), CERT_STORE_ADD_REPLACE_EXISTING,
                                        &Stored), "%s: storing the certificate failed with %#lx\n", Name, GetLastError());
    if (Stored && Cert)
    {
        ok(CertSetCertificateContextProperty(Stored, CERT_KEY_PROV_INFO_PROP_ID, 0, &Info), "%s: error %#lx\n", Name, GetLastError());
        ok(CertControlStore(Store, CERT_STORE_CTRL_COMMIT_FORCE_FLAG, CERT_STORE_CTRL_COMMIT, NULL), "%s: error %#lx\n", Name,
           GetLastError());
        SetLastError(0xdeadbeef);
        Ret = CryptAcquireCertificatePrivateKey(Cert, Flags | CRYPT_ACQUIRE_USE_PROV_INFO_FLAG, NULL, &Key, &KeySpec, &Free);
        ok(Ret == !Expected, "%s: returned %d, error %#lx\n", Name, Ret, GetLastError());
        if (Expected)
            ok(GetLastError() == Expected, "%s: error %#lx, expected %#lx\n", Name, GetLastError(), Expected);
        if (Ret)
            ok((KeySpec == CERT_NCRYPT_KEY_SPEC) == Cng, "%s: key specification %#lx\n", Name, KeySpec);
        if (Ret && Free && KeySpec == CERT_NCRYPT_KEY_SPEC)
            NCryptFreeObject(Key);
        else if (Ret && Free)
            CryptReleaseContext(Key, 0);
    }
    if (Stored)
        ok(CertDeleteCertificateFromStore(Stored), "%s: deleting the certificate failed with %#lx\n", Name, GetLastError());
    CertFreeCertificateContext(Cert);
    CertCloseStore(Store, 0);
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
    CheckStoredKey("stored key", SignerCert, sizeof(SignerCert), FALSE, CRYPT_ACQUIRE_COMPARE_KEY_FLAG, 0);
    CheckStoredKey("stored key of a twin", TwinCert, sizeof(TwinCert), FALSE, CRYPT_ACQUIRE_COMPARE_KEY_FLAG, NTE_BAD_PUBLIC_KEY);
    CheckStoredKey("stored key of a twin, not compared", TwinCert, sizeof(TwinCert), FALSE, 0, 0);
    if (CreateCngKey())
    {
        CheckStoredKey("stored CNG key", SignerCert, sizeof(SignerCert), TRUE, CRYPT_ACQUIRE_COMPARE_KEY_FLAG, 0);
        CheckStoredKey("stored CNG key of a twin", TwinCert, sizeof(TwinCert), TRUE, CRYPT_ACQUIRE_COMPARE_KEY_FLAG, NTE_BAD_PUBLIC_KEY);
        DeleteCngKey();
    }
    ok(CryptAcquireContextW(&Provider, CONTAINER, NULL, PROV_RSA_AES, CRYPT_DELETEKEYSET), "Error %#lx\n", GetLastError());
}
