/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a certificate blocked in the Disallowed store makes every chain through it bad
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <winreg.h>
#include <wincrypt.h>
#include <wininet.h>
#include <wintrust.h>
#include <softpub.h>
#include <strsafe.h>
#include "CompatCerts.h"
#include "DisallowedLists.h"

#define MACHINE_STORE L"Machine\\Software\\Microsoft\\SystemCertificates\\Disallowed"
#define USER_STORE L"User\\Software\\Microsoft\\SystemCertificates\\Disallowed"
#define NONE (-1)

/* The stores of the user and of the machine are never touched: both roots are redirected to an own key */
static HKEY TestKey, UserRoot, MachineRoot;
static HCERTCHAINENGINE Engine;
static HCERTSTORE Issuers;

static void
Redirect(_In_ BOOL Enable)
{
    LSTATUS Status = RegOverridePredefKey(HKEY_CURRENT_USER, Enable ? UserRoot : NULL);

    ok(Status == ERROR_SUCCESS, "HKEY_CURRENT_USER: error %ld\n", Status);
    Status = RegOverridePredefKey(HKEY_LOCAL_MACHINE, Enable ? MachineRoot : NULL);
    ok(Status == ERROR_SUCCESS, "HKEY_LOCAL_MACHINE: error %ld\n", Status);
}

static PCCERT_CONTEXT
NewCertificate(_In_reads_bytes_(Size) const BYTE *Encoded, _In_ DWORD Size)
{
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);

    ok(Certificate != NULL, "CertCreateCertificateContext failed with %#lx\n", GetLastError());
    return Certificate;
}

static PCCERT_CHAIN_CONTEXT
GetChain(_In_reads_bytes_(Size) const BYTE *Encoded, _In_ DWORD Size)
{
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    FILETIME Time = { 0, 0x01dd0000 };
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    PCCERT_CONTEXT Certificate = NewCertificate(Encoded, Size);
    DWORD Error;
    BOOL Ret;

    Redirect(TRUE);
    SetLastError(0xdeadbeef);
    Ret = CertGetCertificateChain(Engine, Certificate, &Time, Issuers, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL,
                                  &Chain);
    Error = GetLastError();
    Redirect(FALSE);
    CertFreeCertificateContext(Certificate);
    SetLastError(Error);
    return Ret ? Chain : NULL;
}

static void
CheckPolicies(_In_ PCCERT_CHAIN_CONTEXT Chain, _In_ LONG Blocked)
{
    static const LPCSTR Policies[] = { CERT_CHAIN_POLICY_BASE, CERT_CHAIN_POLICY_AUTHENTICODE, CERT_CHAIN_POLICY_SSL };
    SSL_EXTRA_CERT_CHAIN_POLICY_PARA Ssl = { { sizeof(Ssl) } };
    CERT_CHAIN_POLICY_PARA Para = { sizeof(Para) };
    ULONG i, Ignore;

    Ssl.dwAuthType = AUTHTYPE_CLIENT;
    for (i = 0; i < ARRAYSIZE(Policies); i++)
    {
        for (Ignore = 0; Ignore < 2; Ignore++)
        {
            CERT_CHAIN_POLICY_STATUS Status = { sizeof(Status), 0xdeadbeef };
            BOOL Ret;

            Para.dwFlags = Ignore ? 0xffff : 0;
            Ssl.fdwChecks = Ignore ? SECURITY_FLAG_IGNORE_REVOCATION | SECURITY_FLAG_IGNORE_UNKNOWN_CA |
                                     SECURITY_FLAG_IGNORE_WRONG_USAGE | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                                     SECURITY_FLAG_IGNORE_CERT_DATE_INVALID : 0;
            Para.pvExtraPolicyPara = Policies[i] == CERT_CHAIN_POLICY_SSL ? &Ssl : NULL;
            Ret = CertVerifyCertificateChainPolicy(Policies[i], Chain, &Para, &Status);
            ok(Ret, "policy %lu failed with %#lx\n", i, GetLastError());
            ok(Status.dwError == (Blocked == NONE ? ERROR_SUCCESS : TRUST_E_EXPLICIT_DISTRUST),
               "policy %lu, ignore %lu: error %#lx\n", i, Ignore, Status.dwError);
            if (Blocked != NONE)
                ok(Status.lChainIndex == 0 && Status.lElementIndex == Blocked, "policy %lu: chain %ld, element %ld\n",
                   i, Status.lChainIndex, Status.lElementIndex);
        }
    }
}

static void
CheckChain(_In_reads_bytes_(Size) const BYTE *Encoded, _In_ DWORD Size, _In_ DWORD Length, _In_ LONG Blocked)
{
    PCCERT_CHAIN_CONTEXT Chain = GetChain(Encoded, Size);
    DWORD Expected = Blocked == NONE ? 0 : CERT_TRUST_IS_EXPLICIT_DISTRUST, i;
    const CERT_SIMPLE_CHAIN *Simple;

    ok(Chain != NULL, "CertGetCertificateChain failed with %#lx\n", GetLastError());
    if (!Chain)
        return;
    Simple = Chain->rgpChain[0];
    ok(Chain->TrustStatus.dwErrorStatus == Expected, "chain: %#lx\n", Chain->TrustStatus.dwErrorStatus);
    ok(Simple->TrustStatus.dwErrorStatus == Expected, "simple chain: %#lx\n", Simple->TrustStatus.dwErrorStatus);
    ok(Simple->cElement == Length, "%lu elements\n", Simple->cElement);
    for (i = 0; i < Simple->cElement; i++)
        ok(Simple->rgpElement[i]->TrustStatus.dwErrorStatus == ((LONG)i == Blocked ? Expected : 0),
           "element %lu: %#lx\n", i, Simple->rgpElement[i]->TrustStatus.dwErrorStatus);
    CheckPolicies(Chain, Blocked);
    CertFreeCertificateChain(Chain);
}

/* Client: ClientCert, IssuerCert, RootCert. Server: ServerCert, RootCert */
static void
CheckChains(_In_ LONG ClientBlocked, _In_ LONG ServerBlocked)
{
    winetest_push_context("client");
    CheckChain(ClientCert, sizeof(ClientCert), 3, ClientBlocked);
    winetest_pop_context();
    winetest_push_context("server");
    CheckChain(ServerCert, sizeof(ServerCert), 2, ServerBlocked);
    winetest_pop_context();
}

static HCERTSTORE
OpenBlocked(_In_ PCWSTR Path)
{
    HCERTSTORE Store = NULL;
    HKEY Key;
    LSTATUS Status = RegCreateKeyExW(TestKey, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &Key, NULL);

    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        Store = CertOpenStore(CERT_STORE_PROV_REG, 0, 0, 0, Key);
        ok(Store != NULL, "CertOpenStore failed with %#lx\n", GetLastError());
        RegCloseKey(Key);
    }
    return Store;
}

static void
BlockCertificate(_In_ PCWSTR Path, _In_reads_bytes_(Size) const BYTE *Encoded, _In_ DWORD Size, _In_ DWORD Property,
                 _In_opt_ const CRYPT_DATA_BLOB *Value)
{
    PCCERT_CONTEXT Certificate = NewCertificate(Encoded, Size);
    HCERTSTORE Store = OpenBlocked(Path);

    if (Property)
        ok(CertSetCertificateContextProperty(Certificate, Property, 0, Value), "property %lu: %#lx\n", Property,
           GetLastError());
    ok(CertAddCertificateContextToStore(Store, Certificate, CERT_STORE_ADD_ALWAYS, NULL), "add: %#lx\n",
       GetLastError());
    ok(CertCloseStore(Store, 0), "close: %#lx\n", GetLastError());
    CertFreeCertificateContext(Certificate);
}

static void
BlockList(_In_reads_bytes_(Size) const BYTE *Encoded, _In_ DWORD Size)
{
    HCERTSTORE Store = OpenBlocked(USER_STORE);

    ok(CertAddEncodedCTLToStore(Store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, Encoded, Size, CERT_STORE_ADD_ALWAYS,
                                NULL), "add: %#lx\n", GetLastError());
    ok(CertCloseStore(Store, 0), "close: %#lx\n", GetLastError());
}

static void
Unblock(_In_ PCWSTR Path)
{
    LSTATUS Status = RegDeleteTreeW(TestKey, Path);

    ok(Status == ERROR_SUCCESS, "RegDeleteTree failed with %ld\n", Status);
}

static void
TestCertificates(void)
{
    static const struct
    {
        const char *Name;
        PCWSTR Path;
        const BYTE *Encoded;
        DWORD Size;
        LONG Client, Server;
    } Tests[] =
    {
        { "user, leaf", USER_STORE, ClientCert, sizeof(ClientCert), 0, NONE },
        { "user, issuer", USER_STORE, IssuerCert, sizeof(IssuerCert), 1, NONE },
        { "user, root", USER_STORE, RootCert, sizeof(RootCert), 2, 1 },
        { "user, unrelated", USER_STORE, ExpiredCert, sizeof(ExpiredCert), NONE, NONE },
        { "machine, leaf", MACHINE_STORE, ServerCert, sizeof(ServerCert), NONE, 0 },
        { "machine, issuer", MACHINE_STORE, IssuerCert, sizeof(IssuerCert), 1, NONE },
        { "machine, root", MACHINE_STORE, RootCert, sizeof(RootCert), 2, 1 },
    };
    ULONG i;

    /* The same chain engine sees every change */
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        winetest_push_context("%s", Tests[i].Name);
        BlockCertificate(Tests[i].Path, Tests[i].Encoded, Tests[i].Size, 0, NULL);
        CheckChains(Tests[i].Client, Tests[i].Server);
        Unblock(Tests[i].Path);
        winetest_pop_context();
        winetest_push_context("%s, removed", Tests[i].Name);
        CheckChains(NONE, NONE);
        winetest_pop_context();
    }
}

static void
TestHashes(void)
{
    CRYPT_DATA_BLOB Signature = { sizeof(IssuerSignatureHash), (BYTE *)IssuerSignatureHash }, Key;
    PCCERT_CONTEXT Certificate;
    PCCERT_CHAIN_CONTEXT Chain;
    BYTE Hash[64], KeyHash[16];
    DWORD Size = sizeof(Hash);

    /* Expected value: SHA-256 of the signed part, calculated with Python hashlib */
    ok(CryptHashToBeSigned(0, X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert), Hash, &Size),
       "CryptHashToBeSigned: %#lx\n", GetLastError());
    ok(Size == sizeof(IssuerSignatureHash) && !memcmp(Hash, IssuerSignatureHash, sizeof(IssuerSignatureHash)),
       "wrong signature hash of %lu bytes\n", Size);

    winetest_push_context("signature hash");
    BlockCertificate(USER_STORE, ExpiredCert, sizeof(ExpiredCert), CERT_SIGNATURE_HASH_PROP_ID, &Signature);
    CheckChains(1, NONE);
    Unblock(USER_STORE);
    winetest_pop_context();

    Certificate = NewCertificate(IssuerCert, sizeof(IssuerCert));
    Key.cbData = sizeof(KeyHash);
    Key.pbData = KeyHash;
    ok(CertGetCertificateContextProperty(Certificate, CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID, KeyHash, &Key.cbData),
       "key hash: %#lx\n", GetLastError());
    CertFreeCertificateContext(Certificate);
    winetest_push_context("public key hash");
    BlockCertificate(USER_STORE, ExpiredCert, sizeof(ExpiredCert), CERT_SUBJECT_PUBLIC_KEY_MD5_HASH_PROP_ID, &Key);
    CheckChains(1, NONE);
    Unblock(USER_STORE);
    winetest_pop_context();

    winetest_push_context("list of signature hashes");
    BlockList(SignatureHashList, sizeof(SignatureHashList));
    CheckChains(1, NONE);
    Unblock(USER_STORE);
    winetest_pop_context();

    winetest_push_context("list of SHA-1 hashes");
    BlockList(Sha1List, sizeof(Sha1List));
    CheckChains(1, NONE);
    Unblock(USER_STORE);
    winetest_pop_context();

    winetest_push_context("list for another usage");
    BlockList(OtherUsageList, sizeof(OtherUsageList));
    CheckChains(NONE, NONE);
    Unblock(USER_STORE);
    winetest_pop_context();

    /* A list that cannot be checked must not count as empty */
    BlockList(UnknownHashList, sizeof(UnknownHashList));
    Chain = GetChain(ServerCert, sizeof(ServerCert));
    ok(!Chain, "a chain in spite of a list with an unknown hash algorithm\n");
    if (Chain)
        CertFreeCertificateChain(Chain);
    Unblock(USER_STORE);
    CheckChains(NONE, NONE);
}

static void
TestUnreadable(_In_ BOOL EntryOnly)
{
    SECURITY_DESCRIPTOR Nobody, Everybody;
    PCCERT_CHAIN_CONTEXT Chain;
    LSTATUS Status;
    HKEY Key;
    ACL Acl;

    BlockCertificate(USER_STORE, IssuerCert, sizeof(IssuerCert), 0, NULL);
    InitializeAcl(&Acl, sizeof(Acl), ACL_REVISION);
    InitializeSecurityDescriptor(&Nobody, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&Nobody, TRUE, &Acl, FALSE);
    InitializeSecurityDescriptor(&Everybody, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(&Everybody, TRUE, NULL, FALSE);
    Status = RegOpenKeyExW(TestKey, USER_STORE L"\\Certificates", 0, KEY_ALL_ACCESS, &Key);
    if (Status == ERROR_SUCCESS && EntryOnly)
    {
        HKEY Parent = Key;
        WCHAR Name[64];
        DWORD Size = ARRAYSIZE(Name);

        Status = RegEnumKeyExW(Parent, 0, Name, &Size, NULL, NULL, NULL, NULL);
        ok(Status == ERROR_SUCCESS, "RegEnumKeyEx failed with %ld\n", Status);
        Status = RegOpenKeyExW(Parent, Name, 0, KEY_ALL_ACCESS, &Key);
        RegCloseKey(Parent);
    }
    ok(Status == ERROR_SUCCESS, "RegOpenKeyEx failed with %ld\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        Status = RegSetKeySecurity(Key, DACL_SECURITY_INFORMATION, &Nobody);
        ok(Status == ERROR_SUCCESS, "RegSetKeySecurity failed with %ld\n", Status);
        Chain = GetChain(ClientCert, sizeof(ClientCert));
        ok(!Chain && GetLastError() == ERROR_ACCESS_DENIED, "chain %p, error %#lx\n", Chain, GetLastError());
        if (Chain)
            CertFreeCertificateChain(Chain);
        Status = RegSetKeySecurity(Key, DACL_SECURITY_INFORMATION, &Everybody);
        ok(Status == ERROR_SUCCESS, "RegSetKeySecurity failed with %ld\n", Status);
        RegCloseKey(Key);
    }
    Unblock(USER_STORE);
}

/* WeakIssuerCert has the name and the key of IssuerCert */
static void
TestOtherPath(void)
{
    PCCERT_CONTEXT Other = NULL;
    PCCERT_CHAIN_CONTEXT Chain;

    CertAddEncodedCertificateToStore(Issuers, X509_ASN_ENCODING, WeakIssuerCert, sizeof(WeakIssuerCert),
                                     CERT_STORE_ADD_ALWAYS, &Other);
    BlockCertificate(USER_STORE, IssuerCert, sizeof(IssuerCert), 0, NULL);
    Chain = GetChain(ClientCert, sizeof(ClientCert));
    ok(Chain != NULL, "CertGetCertificateChain failed with %#lx\n", GetLastError());
    if (Chain)
    {
        PCCERT_CONTEXT Issuer = Chain->rgpChain[0]->rgpElement[1]->pCertContext;

        ok(!Chain->TrustStatus.dwErrorStatus, "chain around the blocked certificate: %#lx\n",
           Chain->TrustStatus.dwErrorStatus);
        ok(Issuer->cbCertEncoded == sizeof(WeakIssuerCert) &&
           !memcmp(Issuer->pbCertEncoded, WeakIssuerCert, sizeof(WeakIssuerCert)), "the blocked path was taken\n");
        CertFreeCertificateChain(Chain);
    }
    BlockCertificate(USER_STORE, WeakIssuerCert, sizeof(WeakIssuerCert), 0, NULL);
    CheckChain(ClientCert, sizeof(ClientCert), 3, 1);
    Unblock(USER_STORE);
    CertDeleteCertificateFromStore(Other);
}

static void
TestCallers(void)
{
    BOOL (WINAPI *Select)(LPCGUID, DWORD, PCCERT_SELECT_CHAIN_PARA, DWORD, PCCERT_SELECT_CRITERIA, HCERTSTORE, PDWORD,
                          PCCERT_CHAIN_CONTEXT **) = (PVOID)GetProcAddress(GetModuleHandleW(L"crypt32.dll"),
                                                                           "CertSelectCertificateChains");
    LONG (WINAPI *Verify)(HWND, GUID *, PVOID) = (PVOID)GetProcAddress(LoadLibraryW(L"wintrust.dll"), "WinVerifyTrust");
    GUID Action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    FILETIME Time = { 0, 0x01dd0000 };
    CERT_SELECT_CHAIN_PARA Para = { Engine, &Time, Issuers, NULL, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL };
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CRYPT_PROVIDER_FUNCTIONS Functions = { sizeof(Functions) };
    BOOL (WINAPI *Load)(GUID *, CRYPT_PROVIDER_FUNCTIONS *) = (PVOID)GetProcAddress(GetModuleHandleW(L"wintrust.dll"),
                                                                                    "WintrustLoadFunctionPointers");
    HCERTSTORE Chain = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    PCCERT_CONTEXT Certificate = NULL;
    ULONG Blocked, Trusted;

    /* The providers are registered in the real HKEY_LOCAL_MACHINE: load them before it is redirected */
    ok(Load(&Action, &Functions), "no trust provider, error %#lx\n", GetLastError());
    /* Without the root the chain would be partial and not end in an untrusted root */
    CertAddEncodedCertificateToStore(Chain, X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert), CERT_STORE_ADD_ALWAYS,
                                     NULL);
    CertAddEncodedCertificateToStore(Chain, X509_ASN_ENCODING, RootCert, sizeof(RootCert), CERT_STORE_ADD_ALWAYS,
                                     NULL);
    CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, ClientCert, sizeof(ClientCert), CERT_STORE_ADD_ALWAYS,
                                     &Certificate);
    for (Blocked = 0; Blocked < 2; Blocked++)
    {
        WINTRUST_CERT_INFO Info = { sizeof(Info), L"test", (PCERT_CONTEXT)Certificate, 1, &Chain };
        WINTRUST_DATA Data = { sizeof(Data) };
        LONG Ret;

        winetest_push_context("blocked %lu", Blocked);
        if (Blocked)
            BlockCertificate(USER_STORE, IssuerCert, sizeof(IssuerCert), 0, NULL);
        for (Trusted = 0; Select && Trusted < 2; Trusted++)
        {
            PCCERT_CHAIN_CONTEXT *Chains = NULL;
            DWORD Count = 0;

            Redirect(TRUE);
            Select(NULL, Trusted ? CERT_SELECT_TRUSTED_ROOT : 0, &Para, 0, NULL, Store, &Count, &Chains);
            Redirect(FALSE);
            ok(Count == !Blocked, "trusted root %lu: %lu chains selected\n", Trusted, Count);
            if (Count)
                CertFreeCertificateChain(Chains[0]);
        }
        if (!Select)
            skip("no CertSelectCertificateChains\n");

        Data.dwUIChoice = WTD_UI_NONE;
        Data.dwUnionChoice = WTD_CHOICE_CERT;
        Data.pCert = &Info;
        Data.dwStateAction = WTD_STATEACTION_VERIFY;
        Data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
        Redirect(TRUE);
        Ret = Verify(INVALID_HANDLE_VALUE, &Action, &Data);
        Redirect(FALSE);
        /* The test root is not trusted by the system, a blocked issuer is worse */
        ok(Ret == (Blocked ? TRUST_E_EXPLICIT_DISTRUST : CERT_E_UNTRUSTEDROOT), "WinVerifyTrust returned %#lx\n", Ret);
        Data.dwStateAction = WTD_STATEACTION_CLOSE;
        Verify(INVALID_HANDLE_VALUE, &Action, &Data);
        winetest_pop_context();
    }
    Unblock(USER_STORE);
    CertFreeCertificateContext(Certificate);
    CertCloseStore(Chain, 0);
    CertCloseStore(Store, 0);
}

START_TEST(Disallowed)
{
    CERT_CHAIN_ENGINE_CONFIG Config = { sizeof(Config) };
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CHAIN_CONTEXT Chain;
    PCCERT_CONTEXT Certificate;
    WCHAR Path[64];
    LSTATUS Status;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNTDisallowedTest%lu", GetCurrentProcessId());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &TestKey, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    Status = RegCreateKeyExW(TestKey, L"User", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &UserRoot, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    Status = RegCreateKeyExW(TestKey, L"Machine", 0, NULL, 0, KEY_ALL_ACCESS, NULL, &MachineRoot, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);

    Issuers = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CertAddEncodedCertificateToStore(Issuers, X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert), CERT_STORE_ADD_ALWAYS,
                                     NULL);
    Config.hExclusiveRoot = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CertAddEncodedCertificateToStore(Config.hExclusiveRoot, X509_ASN_ENCODING, RootCert, sizeof(RootCert),
                                     CERT_STORE_ADD_ALWAYS, NULL);
    ok(CertCreateCertificateChainEngine(&Config, &Engine), "CertCreateCertificateChainEngine failed with %#lx\n",
       GetLastError());

    /* The default engine and the providers read the real registry once, before it is redirected */
    Certificate = NewCertificate(ClientCert, sizeof(ClientCert));
    if (CertGetCertificateChain(NULL, Certificate, NULL, Issuers, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL,
                                &Chain))
        CertFreeCertificateChain(Chain);
    CertFreeCertificateContext(Certificate);

    CheckChains(NONE, NONE);
    TestCertificates();
    TestHashes();
    TestUnreadable(FALSE);
    TestUnreadable(TRUE);
    TestOtherPath();
    TestCallers();

    CertFreeCertificateChainEngine(Engine);
    CertCloseStore(Config.hExclusiveRoot, 0);
    CertCloseStore(Issuers, 0);
    RegCloseKey(UserRoot);
    RegCloseKey(MachineRoot);
    RegDeleteTreeW(TestKey, NULL);
    RegCloseKey(TestKey);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}
