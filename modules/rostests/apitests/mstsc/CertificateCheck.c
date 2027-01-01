/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test how the Remote Desktop client judges and remembers the protection of a computer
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

static BOOL
Restore(void)
{
    LSTATUS Machine = RegOverridePredefKey(HKEY_LOCAL_MACHINE, NULL);
    LSTATUS User = RegOverridePredefKey(HKEY_CURRENT_USER, NULL);

    ok(Machine == ERROR_SUCCESS && User == ERROR_SUCCESS, "not restored, status %ld and %ld\n", Machine, User);
    return Machine == ERROR_SUCCESS && User == ERROR_SUCCESS;
}

static LSTATUS
TryRedirect(
    _In_opt_ HKEY Machine)
{
    LSTATUS Status = RegOverridePredefKey(HKEY_CURRENT_USER, UserRoot);

    if (Status == ERROR_SUCCESS && Machine)
    {
        Status = RegOverridePredefKey(HKEY_LOCAL_MACHINE, Machine);
        if (Status != ERROR_SUCCESS)
            Restore();
    }
    return Status;
}

/* Without this nothing may be written, it would end up in the settings of the user or of the machine */
static BOOL
Redirect(
    _In_opt_ HKEY Machine)
{
    LSTATUS Status = TryRedirect(Machine);

    ok(Status == ERROR_SUCCESS, "RegOverridePredefKey failed with %ld\n", Status);
    return Status == ERROR_SUCCESS;
}

/* Reads only: the mark is visible through HKEY_CURRENT_USER exactly as long as the redirection is there */
static BOOL
TestRedirect(void)
{
    static const WCHAR Mark[] = L"LiberNTCertificateCheckMark";
    DWORD Value = 1;
    LSTATUS Status = RegSetValueExW(UserRoot, Mark, 0, REG_DWORD, (const BYTE *)&Value, sizeof(Value));
    BOOL Safe;

    ok(Status == ERROR_SUCCESS, "RegSetValueEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS || !Redirect(NULL))
        return FALSE;
    Status = RegGetValueW(HKEY_CURRENT_USER, NULL, Mark, RRF_RT_REG_DWORD, NULL, NULL, NULL);
    Safe = Restore() && Status == ERROR_SUCCESS;
    ok(Safe, "the redirection has no effect, status %ld\n", Status);
    if (!Safe)
        return FALSE;

    Status = TryRedirect((HKEY)(ULONG_PTR)0xdead0);
    ok(Status != ERROR_SUCCESS, "a wrong key was accepted\n");
    if (Status == ERROR_SUCCESS)
    {
        Restore();
        return FALSE;
    }
    Status = RegGetValueW(HKEY_CURRENT_USER, NULL, Mark, RRF_RT_REG_DWORD, NULL, NULL, NULL);
    ok(Status == ERROR_FILE_NOT_FOUND, "still redirected after a failure, status %ld\n", Status);
    return Status == ERROR_FILE_NOT_FOUND;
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
    if (Redirect(NULL))
    {
        Problems = GetCertificateProblems(Certificate, Server);
        Restore();
        ok(Problems == Expected, "%s: problems %#lx, expected %#lx\n", Name, Problems, Expected);
    }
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

    if (!Redirect(NULL))
        return;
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
    Restore();
}

static void
CheckAccess(
    _In_ int Line,
    _In_ PCWSTR Server,
    _In_ UNPROTECTED_ACCESS Expected)
{
    UNPROTECTED_ACCESS Access = GetUnprotectedAccess(Server);

    ok_(__FILE__, Line)(Access == Expected, "%ls: access %d, expected %d\n", Server, Access, Expected);
}

static void
CheckCertificate(
    _In_ int Line,
    _In_ PCWSTR Server,
    _In_ DWORD Problems,
    _In_opt_ const BYTE *Fingerprint,
    _In_ CERTIFICATE_ACCESS Expected)
{
    CERTIFICATE_ACCESS Access = GetCertificateAccess(Server, Problems, Fingerprint);

    ok_(__FILE__, Line)(Access == Expected, "%ls: access %d, expected %d\n", Server, Access, Expected);
}

static void
TestPolicy(void)
{
    static const WCHAR Policy[] = L"Software\\Policies\\Microsoft\\Windows NT\\Terminal Services";
    static const WCHAR Servers[] = L"Software\\Microsoft\\Terminal Server Client\\Servers\\";
    BYTE Fingerprint[FINGERPRINT_SIZE] = { 1 };
    WCHAR Path[128];
    DWORD Level;
    HKEY Machine;
    LSTATUS Status = RegCreateKeyExW(UserRoot, L"Machine", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Machine, NULL);

    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    if (!Redirect(Machine))
    {
        RegCloseKey(Machine);
        return;
    }

    CheckAccess(__LINE__, L"old", UnprotectedAsk);
    ok(AllowUnprotectedConnection(L"old"), "not saved\n");
    CheckAccess(__LINE__, L"OLD", UnprotectedAllowed);
    CheckAccess(__LINE__, L"other", UnprotectedAsk);

    /* One protected connection takes the remembered yes away for ever */
    ok(RememberProtectedConnection(L"old"), "not saved\n");
    CheckAccess(__LINE__, L"old", UnprotectedDowngrade);
    ok(!AllowUnprotectedConnection(L"old"), "a yes was saved for a downgrade\n");
    CheckAccess(__LINE__, L"old", UnprotectedDowngrade);
    StringCchPrintfW(Path, ARRAYSIZE(Path), L"%lsold", Servers);
    Status = RegGetValueW(HKEY_CURRENT_USER, Path, L"AllowUnprotected", RRF_RT_ANY, NULL, NULL, NULL);
    ok(Status == ERROR_FILE_NOT_FOUND, "the yes is still there, status %ld\n", Status);

    /* A yes that is there in spite of it does not count */
    Level = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"AllowUnprotected", REG_DWORD, &Level, sizeof(Level));
    CheckAccess(__LINE__, L"old", UnprotectedDowngrade);

    ok(RememberCertificate(L"certificate", Fingerprint), "not saved\n");
    CheckAccess(__LINE__, L"certificate", UnprotectedDowngrade);

    ok(!AllowUnprotectedConnection(L""), "saved without a name\n");
    CheckAccess(__LINE__, L"", UnprotectedAsk);

    /* "certificate" has a remembered fingerprint, "new" has none */
    CheckCertificate(__LINE__, L"certificate", CERTIFICATE_OTHER_NAME, Fingerprint, CertificateAllowed);
    ok(AllowUnprotectedConnection(L"allowed"), "not saved\n");
    for (Level = 0; Level < 4; Level++)
    {
        Status = RegSetKeyValueW(Machine, Policy, L"AuthenticationLevel", REG_DWORD, &Level, sizeof(Level));
        ok(Status == ERROR_SUCCESS, "RegSetKeyValue failed with %ld\n", Status);
        CheckCertificate(__LINE__, L"certificate", CERTIFICATE_OTHER_NAME, Fingerprint,
                         Level == 1 ? CertificateForbidden : CertificateAllowed);
        CheckCertificate(__LINE__, L"new", CERTIFICATE_OTHER_NAME, Fingerprint,
                         Level == 1 ? CertificateForbidden : CertificateAsk);
        CheckCertificate(__LINE__, L"certificate", CERTIFICATE_REFUSED, Fingerprint,
                         Level == 1 ? CertificateForbidden : CertificateRefused);
        CheckCertificate(__LINE__, L"certificate", CERTIFICATE_OTHER_NAME, NULL,
                         Level == 1 ? CertificateForbidden : CertificateRefused);
        CheckCertificate(__LINE__, L"new", 0, Fingerprint, CertificateAllowed);
        CheckAccess(__LINE__, L"new", Level == 1 ? UnprotectedForbidden : UnprotectedAsk);
        CheckAccess(__LINE__, L"allowed", Level == 1 ? UnprotectedForbidden : UnprotectedAllowed);
        CheckAccess(__LINE__, L"old", Level == 1 ? UnprotectedForbidden : UnprotectedDowngrade);
    }

    Restore();
    RegCloseKey(Machine);
}

START_TEST(CertificateCheck)
{
    WCHAR Path[96];
    DWORD Disposition;
    LSTATUS Status;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNTCertificateCheckTest%lu_%I64u", GetCurrentProcessId(),
                     GetTickCount64());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &UserRoot, &Disposition);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    /* A key that was there before belongs to somebody else */
    ok(Disposition == REG_CREATED_NEW_KEY, "%ls was there before\n", Path);
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(UserRoot);
        return;
    }

    if (TestRedirect())
    {
        TestProblems();
        TestMemory();
        TestPolicy();
    }

    RegDeleteTreeW(UserRoot, NULL);
    /* The path means the real key only when nothing is redirected any more */
    if (Restore())
        RegDeleteKeyW(HKEY_CURRENT_USER, Path);
    RegCloseKey(UserRoot);
}
