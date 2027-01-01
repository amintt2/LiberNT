/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test which certificates the final policy of cryptdlg.dll reports as not trusted
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <winreg.h>
#include <winuser.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <cryptdlg.h>
#include <strsafe.h>
#include "../crypt32/CompatCerts.h"

#define CERTIFICATE(Name) Name, sizeof(Name)
#define ROOT_STORE L"Software\\Microsoft\\SystemCertificates\\Root"
#define BLOCKED_STORE L"Software\\Microsoft\\SystemCertificates\\Disallowed"

static HRESULT (WINAPI *pCertTrustFinalPolicy)(CRYPT_PROVIDER_DATA *);
static HKEY UserRoot;
static HCERTSTORE Issuers;

static HCERTSTORE
NewMemoryStore(
    _In_reads_bytes_(Size) const BYTE *Encoded,
    _In_ DWORD Size)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);

    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Encoded, Size, CERT_STORE_ADD_ALWAYS, NULL),
       "CertAddEncodedCertificateToStore failed with %#lx\n", GetLastError());
    return Store;
}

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

/* Only the policy sees the redirected HKEY_CURRENT_USER, the stores of the user are never touched */
static DWORD
GetFinalError(
    _In_reads_bytes_(Size) const BYTE *Encoded,
    _In_ DWORD Size,
    _In_opt_ HCERTSTORE Roots)
{
    GUID Action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    CERT_VERIFY_CERTIFICATE_TRUST Trust = { sizeof(Trust) };
    CRYPT_PROVIDER_FUNCTIONS Functions = { sizeof(Functions) };
    CRYPT_PROVIDER_DATA Data = { sizeof(Data) };
    WINTRUST_BLOB_INFO Blob = { sizeof(Blob) };
    WINTRUST_DATA Request = { sizeof(Request) };
    HRESULT Result;

    ok(WintrustLoadFunctionPointers(&Action, &Functions), "no provider functions, error %#lx\n", GetLastError());
    Trust.pccert = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);
    ok(Trust.pccert != NULL, "CertCreateCertificateContext failed with %#lx\n", GetLastError());
    if (!Trust.pccert || !Functions.pfnAddSgnr2Chain || !Functions.pfnAddCert2Chain)
        return 0xdeadbeef;
    Trust.cStores = 1;
    Trust.rghstoreCAs = &Issuers;
    Trust.cRootStores = Roots ? 1 : 0;
    Trust.rghstoreRoots = &Roots;
    Blob.cbMemObject = sizeof(Trust);
    Blob.pbMemObject = (BYTE *)&Trust;
    Request.dwUIChoice = WTD_UI_NONE;
    Request.dwUnionChoice = WTD_CHOICE_BLOB;
    Request.pBlob = &Blob;
    Data.pWintrustData = &Request;
    Data.psPfns = &Functions;

    RegOverridePredefKey(HKEY_CURRENT_USER, UserRoot);
    Result = pCertTrustFinalPolicy(&Data);
    RegOverridePredefKey(HKEY_CURRENT_USER, NULL);
    ok(Result == S_OK, "CertTrustFinalPolicy returned %#lx\n", Result);
    CertFreeCertificateContext(Trust.pccert);
    return Data.dwFinalError;
}

static void
CheckError(
    _In_ const char *Name,
    _In_reads_bytes_(Size) const BYTE *Encoded,
    _In_ DWORD Size,
    _In_ DWORD Expected)
{
    DWORD Error = GetFinalError(Encoded, Size, NULL);

    ok(Error == Expected, "%s: error %#lx, expected %#lx\n", Name, Error, Expected);
}

static void
TestPolicy(void)
{
    PCCERT_CONTEXT Root = NULL;
    HCERTSTORE Roots;
    DWORD Error;

    /* Without its root the chain is partial (CERT_TRUST_IS_PARTIAL_CHAIN), with an untrusted one it is complete */
    CheckError("missing root", CERTIFICATE(ServerCert), CERT_E_CHAINING);
    ok(CertAddEncodedCertificateToStore(Issuers, X509_ASN_ENCODING, CERTIFICATE(RootCert), CERT_STORE_ADD_ALWAYS,
                                        &Root),
       "CertAddEncodedCertificateToStore failed with %#lx\n", GetLastError());
    CheckError("unknown root", CERTIFICATE(ServerCert), CERT_E_UNTRUSTEDROOT);
    CertDeleteCertificateFromStore(Root);
    Roots = NewMemoryStore(CERTIFICATE(RootCert));
    Error = GetFinalError(CERTIFICATE(ServerCert), Roots);
    ok(Error != ERROR_SUCCESS, "a root of the caller that the system does not trust was enough\n");

    AddToUserStore(ROOT_STORE, CERTIFICATE(RootCert));
    CheckError("trusted root", CERTIFICATE(ServerCert), ERROR_SUCCESS);
    CheckError("trusted root, issuer between", CERTIFICATE(ClientCert), ERROR_SUCCESS);
    CheckError("expired", CERTIFICATE(ExpiredCert), CERT_E_EXPIRED);
    Error = GetFinalError(CERTIFICATE(ServerCert), Roots);
    ok(Error == ERROR_SUCCESS, "trusted root given by the caller: error %#lx\n", Error);
    CertCloseStore(Roots, 0);

    AddToUserStore(BLOCKED_STORE, CERTIFICATE(ServerCert));
    CheckError("blocked", CERTIFICATE(ServerCert), TRUST_E_EXPLICIT_DISTRUST);
    CheckError("another one blocked", CERTIFICATE(ClientCert), ERROR_SUCCESS);
    AddToUserStore(BLOCKED_STORE, CERTIFICATE(IssuerCert));
    CheckError("blocked issuer", CERTIFICATE(ClientCert), TRUST_E_EXPLICIT_DISTRUST);
}

START_TEST(CertDialogPolicy)
{
    WCHAR Path[64];
    LSTATUS Status;

    pCertTrustFinalPolicy = (PVOID)GetProcAddress(LoadLibraryW(L"cryptdlg.dll"), "CertTrustFinalPolicy");
    if (!pCertTrustFinalPolicy)
    {
        skip("no CertTrustFinalPolicy\n");
        return;
    }
    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNTDialogPolicyTest%lu", GetCurrentProcessId());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &UserRoot, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    Issuers = NewMemoryStore(CERTIFICATE(IssuerCert));

    TestPolicy();

    CertCloseStore(Issuers, 0);
    RegDeleteTreeW(UserRoot, NULL);
    RegCloseKey(UserRoot);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}
