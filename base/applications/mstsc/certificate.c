/*
 * PROJECT:     LiberNT Remote Desktop Client
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Validation of the certificate of the remote computer
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <wincrypt.h>
#include <wininet.h>
#include <strsafe.h>

#include "certificate.h"

#define REMOTE_DESKTOP_AUTHENTICATION "1.3.6.1.4.1.311.54.1.2"

#define POLICY_KEY L"Software\\Policies\\Microsoft\\Windows NT\\Terminal Services"
#define AUTHENTICATION_REQUIRED 1

static BOOL
GetServerKeyPath(
    _In_ PCWSTR Server,
    _Out_writes_(Count) PWSTR Path,
    _In_ SIZE_T Count)
{
    return *Server && !wcschr(Server, L'\\') &&
           SUCCEEDED(StringCchPrintfW(Path, Count, L"Software\\Microsoft\\Terminal Server Client\\Servers\\%s", Server));
}

/* Every problem that is found is ignored in the next round, so that the user hears about all of them */
DWORD
GetCertificateProblems(
    _In_ PCCERT_CONTEXT Certificate,
    _In_ PCWSTR Server)
{
    static const struct
    {
        DWORD Error;
        DWORD Problem;
        DWORD Ignore;
    } Known[] =
    {
        { CERT_E_UNTRUSTEDROOT, CERTIFICATE_UNKNOWN_ISSUER, SECURITY_FLAG_IGNORE_UNKNOWN_CA },
        { CERT_E_CN_NO_MATCH, CERTIFICATE_OTHER_NAME, SECURITY_FLAG_IGNORE_CERT_CN_INVALID },
        { CERT_E_EXPIRED, CERTIFICATE_OUT_OF_DATE, SECURITY_FLAG_IGNORE_CERT_DATE_INVALID },
        { CERT_E_WRONG_USAGE, CERTIFICATE_OTHER_USAGE, SECURITY_FLAG_IGNORE_WRONG_USAGE },
    };
    LPSTR Usages[] = { (LPSTR)szOID_PKIX_KP_SERVER_AUTH, (LPSTR)REMOTE_DESKTOP_AUTHENTICATION };
    CERT_CHAIN_PARA ChainPara = { sizeof(ChainPara) };
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA SslPara = { { sizeof(SslPara) } };
    CERT_CHAIN_POLICY_PARA PolicyPara = { sizeof(PolicyPara) };
    PCCERT_CHAIN_CONTEXT Chain;
    DWORD Problems = 0;
    ULONG i;

    ChainPara.RequestedUsage.dwType = USAGE_MATCH_TYPE_OR;
    ChainPara.RequestedUsage.Usage.cUsageIdentifier = ARRAYSIZE(Usages);
    ChainPara.RequestedUsage.Usage.rgpszUsageIdentifier = Usages;
    if (!CertGetCertificateChain(NULL, Certificate, NULL, Certificate->hCertStore, &ChainPara, 0, NULL, &Chain))
        return CERTIFICATE_REFUSED;

    SslPara.dwAuthType = AUTHTYPE_SERVER;
    SslPara.pwszServerName = (PWSTR)Server;
    PolicyPara.pvExtraPolicyPara = &SslPara;
    for (;;)
    {
        CERT_CHAIN_POLICY_STATUS Status = { sizeof(Status) };

        if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, Chain, &PolicyPara, &Status))
        {
            Problems = CERTIFICATE_REFUSED;
            break;
        }
        if (Status.dwError == ERROR_SUCCESS)
            break;
        for (i = 0; i < ARRAYSIZE(Known) && Known[i].Error != Status.dwError; i++);
        if (i == ARRAYSIZE(Known) || (Problems & Known[i].Problem))
        {
            Problems = CERTIFICATE_REFUSED;
            break;
        }
        Problems |= Known[i].Problem;
        SslPara.fdwChecks |= Known[i].Ignore;
    }
    CertFreeCertificateChain(Chain);
    return Problems;
}

BOOL
GetCertificateFingerprint(
    _In_ PCCERT_CONTEXT Certificate,
    _Out_writes_(FINGERPRINT_SIZE) BYTE Fingerprint[FINGERPRINT_SIZE])
{
    DWORD Size = FINGERPRINT_SIZE;

    return CryptHashCertificate(0, CALG_SHA_256, 0, Certificate->pbCertEncoded, Certificate->cbCertEncoded, Fingerprint,
                                &Size) && Size == FINGERPRINT_SIZE;
}

BOOL
IsCertificateRemembered(
    _In_ PCWSTR Server,
    _In_reads_(FINGERPRINT_SIZE) const BYTE Fingerprint[FINGERPRINT_SIZE])
{
    BYTE Saved[FINGERPRINT_SIZE];
    DWORD Size = sizeof(Saved);
    WCHAR Path[MAX_PATH + 64];

    return GetServerKeyPath(Server, Path, ARRAYSIZE(Path)) &&
           RegGetValueW(HKEY_CURRENT_USER, Path, L"CertHash", RRF_RT_REG_BINARY, NULL, Saved, &Size) == ERROR_SUCCESS &&
           Size == sizeof(Saved) && !memcmp(Saved, Fingerprint, sizeof(Saved));
}

BOOL
RememberCertificate(
    _In_ PCWSTR Server,
    _In_reads_(FINGERPRINT_SIZE) const BYTE Fingerprint[FINGERPRINT_SIZE])
{
    WCHAR Path[MAX_PATH + 64];

    return GetServerKeyPath(Server, Path, ARRAYSIZE(Path)) &&
           RegSetKeyValueW(HKEY_CURRENT_USER, Path, L"CertHash", REG_BINARY, Fingerprint,
                           FINGERPRINT_SIZE) == ERROR_SUCCESS;
}

static BOOL
IsAuthenticationRequired(void)
{
    DWORD Value, Size = sizeof(Value);

    return RegGetValueW(HKEY_LOCAL_MACHINE, POLICY_KEY, L"AuthenticationLevel", RRF_RT_REG_DWORD, NULL, &Value,
                        &Size) == ERROR_SUCCESS && Value == AUTHENTICATION_REQUIRED;
}

/* The policy comes before every answer of the user, also before a remembered one */
CERTIFICATE_ACCESS
GetCertificateAccess(
    _In_ PCWSTR Server,
    _In_ DWORD Problems,
    _In_reads_opt_(FINGERPRINT_SIZE) const BYTE *Fingerprint)
{
    if (!Problems)
        return CertificateAllowed;
    if (IsAuthenticationRequired())
        return CertificateForbidden;
    if ((Problems & CERTIFICATE_REFUSED) || !Fingerprint)
        return CertificateRefused;
    return IsCertificateRemembered(Server, Fingerprint) ? CertificateAllowed : CertificateAsk;
}

static BOOL
SetServerFlag(
    _In_ PCWSTR Server,
    _In_ PCWSTR Name)
{
    WCHAR Path[MAX_PATH + 64];
    DWORD Value = 1;

    return GetServerKeyPath(Server, Path, ARRAYSIZE(Path)) &&
           RegSetKeyValueW(HKEY_CURRENT_USER, Path, Name, REG_DWORD, &Value, sizeof(Value)) == ERROR_SUCCESS;
}

BOOL
RememberProtectedConnection(
    _In_ PCWSTR Server)
{
    WCHAR Path[MAX_PATH + 64];
    HKEY Key;

    if (!SetServerFlag(Server, L"ProtectedBefore") || !GetServerKeyPath(Server, Path, ARRAYSIZE(Path)))
        return FALSE;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, Path, 0, KEY_SET_VALUE, &Key) == ERROR_SUCCESS)
    {
        RegDeleteValueW(Key, L"AllowUnprotected");
        RegCloseKey(Key);
    }
    return TRUE;
}

BOOL
AllowUnprotectedConnection(
    _In_ PCWSTR Server)
{
    return GetUnprotectedAccess(Server) == UnprotectedAsk && SetServerFlag(Server, L"AllowUnprotected");
}

UNPROTECTED_ACCESS
GetUnprotectedAccess(
    _In_ PCWSTR Server)
{
    WCHAR Path[MAX_PATH + 64];
    DWORD Value, Size = sizeof(Value);

    if (IsAuthenticationRequired())
        return UnprotectedForbidden;
    if (!GetServerKeyPath(Server, Path, ARRAYSIZE(Path)))
        return UnprotectedAsk;
    /* A remembered certificate comes from a protected connection too. What cannot be read counts as a yes. */
    if (RegGetValueW(HKEY_CURRENT_USER, Path, L"ProtectedBefore", RRF_RT_ANY, NULL, NULL, NULL) != ERROR_FILE_NOT_FOUND ||
        RegGetValueW(HKEY_CURRENT_USER, Path, L"CertHash", RRF_RT_ANY, NULL, NULL, NULL) != ERROR_FILE_NOT_FOUND)
    {
        return UnprotectedDowngrade;
    }
    if (RegGetValueW(HKEY_CURRENT_USER, Path, L"AllowUnprotected", RRF_RT_REG_DWORD, NULL, &Value,
                     &Size) == ERROR_SUCCESS && Value == 1)
    {
        return UnprotectedAllowed;
    }
    return UnprotectedAsk;
}
