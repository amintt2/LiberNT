/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test how the Remote Desktop client judges and remembers the certificate of a computer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <wincrypt.h>
#include <strsafe.h>
#include "../crypt32/CompatCerts.h"
#include "../../../../base/applications/mstsc/certificate.h"

#define CERTIFICATE(Name) Name, sizeof(Name)
#define ROOT_STORE L"Software\\Microsoft\\SystemCertificates\\Root"
#define BLOCKED_STORE L"Software\\Microsoft\\SystemCertificates\\Disallowed"

static HKEY UserRoot;

static void
AddToUserStore(
    _In_ PCWSTR Path,
    _In_reads_bytes_(Size) const BYTE *Encoded,
    _In_ DWORD Size)
{
    HCERTSTORE Store;
    HKEY Key;
    LSTATUS Status = RegCreateKeyExW(UserRoot, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, NULL);

    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    Store = CertOpenStore(CERT_STORE_PROV_REG, 0, 0, 0, Key);
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Encoded, Size, CERT_STORE_ADD_ALWAYS, NULL),
       "CertAddEncodedCertificateToStore failed with %#lx\n", GetLastError());
    ok(CertCloseStore(Store, 0), "CertCloseStore failed with %#lx\n", GetLastError());
    RegCloseKey(Key);
}

/* Only the client sees the redirected HKEY_CURRENT_USER, the keys of the user are never touched */
static void
CheckProblems(
    _In_ const char *Name,
    _In_reads_bytes_(Size) const BYTE *Encoded,
    _In_ DWORD Size,
    _In_ PCWSTR Server,
    _In_ DWORD Expected)
{
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);
    DWORD Problems;

    ok(Certificate != NULL, "CertCreateCertificateContext failed with %#lx\n", GetLastError());
    if (!Certificate)
        return;
    RegOverridePredefKey(HKEY_CURRENT_USER, UserRoot);
    Problems = GetCertificateProblems(Certificate, Server);
    RegOverridePredefKey(HKEY_CURRENT_USER, NULL);
    ok(Problems == Expected, "%s: problems %#lx, expected %#lx\n", Name, Problems, Expected);
    CertFreeCertificateContext(Certificate);
}

static void
TestProblems(void)
{
    AddToUserStore(ROOT_STORE, CERTIFICATE(RootCert));
    CheckProblems("good", CERTIFICATE(AddressCert), L"192.0.2.7", 0);
    CheckProblems("other computer", CERTIFICATE(AddressCert), L"192.0.2.8", CERTIFICATE_OTHER_NAME);
    CheckProblems("expired", CERTIFICATE(ExpiredCert), L"192.0.2.7", CERTIFICATE_OUT_OF_DATE | CERTIFICATE_OTHER_NAME);
    /* The issuer of this certificate is not there */
    CheckProblems("unknown issuer", CERTIFICATE(ClientCert), L"192.0.2.7",
                  CERTIFICATE_UNKNOWN_ISSUER | CERTIFICATE_OTHER_USAGE | CERTIFICATE_OTHER_NAME);
    AddToUserStore(BLOCKED_STORE, CERTIFICATE(AddressCert));
    CheckProblems("blocked", CERTIFICATE(AddressCert), L"192.0.2.7", CERTIFICATE_REFUSED);
    AddToUserStore(BLOCKED_STORE, CERTIFICATE(ClientCert));
    CheckProblems("blocked, unknown issuer", CERTIFICATE(ClientCert), L"192.0.2.7", CERTIFICATE_REFUSED);
}

static void
TestMemory(void)
{
    BYTE First[FINGERPRINT_SIZE], Second[FINGERPRINT_SIZE];
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, CERTIFICATE(AddressCert));
    WCHAR LongName[400];
    ULONG i;

    ok(Certificate && GetCertificateFingerprint(Certificate, First), "no fingerprint, error %#lx\n", GetLastError());
    CertFreeCertificateContext(Certificate);
    memcpy(Second, First, sizeof(Second));
    Second[FINGERPRINT_SIZE - 1] ^= 1;
    for (i = 0; i < ARRAYSIZE(LongName) - 1; i++)
        LongName[i] = L'a';
    LongName[i] = UNICODE_NULL;

    RegOverridePredefKey(HKEY_CURRENT_USER, UserRoot);
    ok(!IsCertificateRemembered(L"first", First), "remembered before the answer\n");
    ok(RememberCertificate(L"first", First), "not saved\n");
    ok(IsCertificateRemembered(L"first", First), "not remembered\n");
    ok(IsCertificateRemembered(L"FIRST", First), "not remembered in upper case\n");
    ok(!IsCertificateRemembered(L"first", Second), "another certificate of the computer is remembered\n");
    ok(!IsCertificateRemembered(L"second", First), "the certificate is remembered for another computer\n");
    ok(RememberCertificate(L"first", Second), "not saved again\n");
    ok(IsCertificateRemembered(L"first", Second) && !IsCertificateRemembered(L"first", First), "not replaced\n");
    ok(!RememberCertificate(L"", First) && !IsCertificateRemembered(L"", First), "saved without a name\n");
    ok(!RememberCertificate(L"first\\second", First), "saved below another computer\n");
    ok(!RememberCertificate(LongName, First), "saved with a cut name\n");
    RegOverridePredefKey(HKEY_CURRENT_USER, NULL);
}

START_TEST(CertificateCheck)
{
    WCHAR Path[64];
    LSTATUS Status;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNTCertificateCheckTest%lu", GetCurrentProcessId());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &UserRoot, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;

    TestProblems();
    TestMemory();

    RegDeleteTreeW(UserRoot, NULL);
    RegCloseKey(UserRoot);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}
