/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check strong signature, issuance policy and exclusive trust requests of a certificate chain
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS
#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define WEAK (CERT_TRUST_HAS_WEAK_SIGNATURE | CERT_TRUST_IS_NOT_SIGNATURE_VALID)

typedef BOOL (WINAPI *PFN_CERT_IS_STRONG_HASH_TO_SIGN)(const CERT_STRONG_SIGN_PARA *, LPCWSTR, PCCERT_CONTEXT);

static WCHAR HashPairs[] = L"ECDSA/SHA256;RSA/SHA256;RSA/SHA512";
static WCHAR KeyLengths[] = L"ECDSA/256;RSA/2048";
static WCHAR LongKeys[] = L"ECDSA/384;RSA/4096";
static CERT_STRONG_SIGN_SERIALIZED_INFO Serialized = { 0, HashPairs, KeyLengths };
static CERT_STRONG_SIGN_SERIALIZED_INFO SerializedLong = { 0, HashPairs, LongKeys };
static CERT_STRONG_SIGN_PARA Sign = { sizeof(Sign), CERT_STRONG_SIGN_OID_INFO_CHOICE };
static CERT_STRONG_SIGN_PARA Key = { sizeof(Key), CERT_STRONG_SIGN_OID_INFO_CHOICE };
static CERT_STRONG_SIGN_PARA List = { sizeof(List), CERT_STRONG_SIGN_SERIALIZED_INFO_CHOICE };
static CERT_STRONG_SIGN_PARA LongList = { sizeof(LongList), CERT_STRONG_SIGN_SERIALIZED_INFO_CHOICE };
static CERT_STRONG_SIGN_PARA Bad = { sizeof(Bad), 3 };

static void
CheckHash(PCSTR Name, const CERT_STRONG_SIGN_PARA *Para, PCWSTR Hash, const BYTE *Encoded, DWORD Size, DWORD Expected)
{
    PFN_CERT_IS_STRONG_HASH_TO_SIGN IsStrong =
        (PFN_CERT_IS_STRONG_HASH_TO_SIGN)GetProcAddress(GetModuleHandleW(L"crypt32.dll"), "CertIsStrongHashToSign");
    PCCERT_CONTEXT Cert = Encoded ? CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size) : NULL;
    BOOL Ret;

    ok(IsStrong != NULL, "%s: CertIsStrongHashToSign is missing\n", Name);
    if (IsStrong)
    {
        SetLastError(0xdeadbeef);
        Ret = IsStrong(Para, Hash, Cert);
        ok(Ret == !Expected, "%s: returned %d\n", Name, Ret);
        if (Expected)
            ok(GetLastError() == Expected, "%s: error %#lx, expected %#lx\n", Name, GetLastError(), Expected);
    }
    CertFreeCertificateContext(Cert);
}

static BOOL StatusIsTodo;

static void
CheckChainFlags(PCSTR Name, HCERTCHAINENGINE Engine, HCERTSTORE Store, const BYTE *Encoded, DWORD Size,
                CERT_CHAIN_PARA *Para, DWORD Flags, DWORD Expected)
{
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, Encoded, Size);
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    SYSTEMTIME Time = { 2030, 1, 0, 1 };
    FILETIME FileTime;

    ok(Cert != NULL, "%s: no certificate\n", Name);
    if (!Cert)
        return;
    SystemTimeToFileTime(&Time, &FileTime);
    ok(CertGetCertificateChain(Engine, Cert, &FileTime, Store, Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL | Flags, NULL, &Chain),
       "%s: failed with %#lx\n", Name, GetLastError());
    if (Chain)
    {
        todo_if(StatusIsTodo)
            ok(Chain->TrustStatus.dwErrorStatus == Expected, "%s: status %#lx, expected %#lx\n", Name,
               Chain->TrustStatus.dwErrorStatus, Expected);
        CertFreeCertificateChain(Chain);
    }
    CertFreeCertificateContext(Cert);
}

static void
CheckChain(PCSTR Name, HCERTCHAINENGINE Engine, HCERTSTORE Store, const BYTE *Encoded, DWORD Size,
           CERT_CHAIN_PARA *Para, DWORD Expected)
{
    CheckChainFlags(Name, Engine, Store, Encoded, Size, Para, 0, Expected);
}

static void
CheckElements(PCSTR Name, HCERTCHAINENGINE Engine, HCERTSTORE Store, CERT_CHAIN_PARA *Para, DWORD Flags, DWORD Leaf, DWORD Issuer)
{
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    const DWORD Expected[] = { Leaf, Issuer, 0 };
    CERT_CHAIN_POLICY_PARA PolicyPara = { sizeof(PolicyPara), CERT_CHAIN_POLICY_IGNORE_END_REV_UNKNOWN_FLAG };
    CERT_CHAIN_POLICY_STATUS PolicyStatus = { sizeof(PolicyStatus) };
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    SYSTEMTIME Time = { 2030, 1, 0, 1 };
    FILETIME FileTime;
    DWORD i;

    SystemTimeToFileTime(&Time, &FileTime);
    ok(CertGetCertificateChain(Engine, Cert, &FileTime, Store, Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL | Flags, NULL, &Chain),
       "%s: failed with %#lx\n", Name, GetLastError());
    if (Chain)
    {
        ok(Chain->rgpChain[0]->cElement == 3, "%s: %lu elements\n", Name, Chain->rgpChain[0]->cElement);
        for (i = 0; i < min(Chain->rgpChain[0]->cElement, 3); i++)
        {
            ok(Chain->rgpChain[0]->rgpElement[i]->TrustStatus.dwErrorStatus == Expected[i], "%s: element %lu has %#lx, expected %#lx\n",
               Name, i, Chain->rgpChain[0]->rgpElement[i]->TrustStatus.dwErrorStatus, Expected[i]);
        }
        ok(Chain->TrustStatus.dwErrorStatus == (Leaf | Issuer), "%s: status %#lx\n", Name, Chain->TrustStatus.dwErrorStatus);
        ok(CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_BASE, Chain, &PolicyPara, &PolicyStatus), "%s: no policy\n", Name);
        ok(!PolicyStatus.dwError == !Issuer, "%s: policy error %#lx\n", Name, PolicyStatus.dwError);
        CertFreeCertificateChain(Chain);
    }
    CertFreeCertificateContext(Cert);
}

static void
CheckRevocation(HCERTCHAINENGINE Engine, HCERTSTORE Store)
{
    const DWORD Unknown = CERT_TRUST_IS_OFFLINE_REVOCATION | CERT_TRUST_REVOCATION_STATUS_UNKNOWN;
    CERT_CHAIN_PARA Para = { sizeof(Para) };

    ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, LaterCrl, sizeof(LaterCrl), CERT_STORE_ADD_NEW, NULL),
       "Adding the CRL failed with %#lx\n", GetLastError());
    ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, IssuerCrl, sizeof(IssuerCrl), CERT_STORE_ADD_NEW, NULL),
       "Adding the CRL of the issuer failed with %#lx\n", GetLastError());
    CheckChainFlags("revocation", Engine, Store, ServerCert, sizeof(ServerCert), &Para, CERT_CHAIN_REVOCATION_CHECK_END_CERT, 0);
    /* A CRL whose signature was not rated must not count as a strong answer */
    Para.pStrongSignPara = &Sign;
    CheckChainFlags("strong, revocation", Engine, Store, ServerCert, sizeof(ServerCert), &Para,
                    CERT_CHAIN_REVOCATION_CHECK_END_CERT, Unknown);
    CheckElements("strong, end certificate", Engine, Store, &Para, CERT_CHAIN_REVOCATION_CHECK_END_CERT, Unknown, 0);
    CheckElements("strong, without the root", Engine, Store, &Para, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, Unknown, Unknown);
    CheckElements("strong, chain", Engine, Store, &Para, CERT_CHAIN_REVOCATION_CHECK_CHAIN, Unknown, Unknown);
    CheckElements("strong, no revocation", Engine, Store, &Para, 0, 0, 0);
    Para.pStrongSignPara = &List;
    CheckChainFlags("list without CRL check", Engine, Store, ServerCert, sizeof(ServerCert), &Para,
                    CERT_CHAIN_REVOCATION_CHECK_END_CERT, 0);
    CheckElements("list without CRL check, chain", Engine, Store, &Para, CERT_CHAIN_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT, 0, 0);
}

static void
CheckTrustedPeople(HCERTSTORE Empty)
{
    CERT_CHAIN_ENGINE_CONFIG Config = { sizeof(Config) };
    HCERTSTORE System = CertOpenSystemStoreW(0, L"ROOT");
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CONTEXT Root = NULL;
    HCERTCHAINENGINE Engine = NULL;
    PCCERT_CHAIN_CONTEXT Chain = NULL;

    ok(System != NULL, "No root store, error %#lx\n", GetLastError());
    if (System)
        Root = CertEnumCertificatesInStore(System, NULL);
    if (!Root)
        skip("No system root\n");
    else
    {
        /* Learn, CERT_CHAIN_ENGINE_CONFIG: exclusive stores replace the system stores as trust anchors */
        Config.hExclusiveTrustedPeople = Empty;
        ok(CertCreateCertificateChainEngine(&Config, &Engine), "Error %#lx\n", GetLastError());
        if (Engine && CertGetCertificateChain(Engine, Root, NULL, NULL, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL, &Chain))
        {
            ok(Chain->TrustStatus.dwErrorStatus & CERT_TRUST_IS_UNTRUSTED_ROOT, "A system root is trusted, status %#lx\n",
               Chain->TrustStatus.dwErrorStatus);
            CertFreeCertificateChain(Chain);
        }
        if (Engine)
            CertFreeCertificateChainEngine(Engine);
        CertFreeCertificateContext(Root);
    }
    if (System)
        CertCloseStore(System, 0);
}

static void
CheckHashes(void)
{
    static struct
    {
        PCSTR Name;
        PWSTR Text;
        DWORD Expected;
    } Lengths[] = {
        { "good length", L"RSA/2048;ECDSA/256", 0 },
        { "no length", L"RSA/2048;ECDSA/", NTE_BAD_ALGID },
        { "no length before the next pair", L"ECDSA/;RSA/2048", NTE_BAD_ALGID },
        { "length that is no number", L"ECDSA/any", NTE_BAD_ALGID },
        { "length with text behind it", L"ECDSA/256bit", NTE_BAD_ALGID },
        { "negative length", L"ECDSA/-1", NTE_BAD_ALGID },
        { "length that wraps", L"ECDSA/4294967296", NTE_BAD_ALGID },
    };
    CERT_STRONG_SIGN_SERIALIZED_INFO Damaged = { 0, HashPairs };
    CERT_STRONG_SIGN_PARA DamagedList = { sizeof(DamagedList), CERT_STRONG_SIGN_SERIALIZED_INFO_CHOICE };
    DWORD i;

    DamagedList.pSerializedInfo = &Damaged;
    /* Learn, CERT_STRONG_SIGN_PARA (algorithms and key sizes of both identifiers) and CertIsStrongHashToSign (errors) */
    CheckHash("SHA256", &Sign, L"SHA256", NULL, 0, 0);
    CheckHash("SHA512", &Sign, L"SHA512", NULL, 0, 0);
    CheckHash("SHA1", &Sign, L"SHA1", NULL, 0, NTE_BAD_ALGID);
    CheckHash("MD5", &Sign, L"MD5", NULL, 0, NTE_BAD_ALGID);
    CheckHash("unknown hash", &Sign, L"SHA257", NULL, 0, NTE_BAD_ALGID);
    CheckHash("SHA1, key identifier", &Key, L"SHA1", NULL, 0, 0);
    CheckHash("MD5, key identifier", &Key, L"MD5", NULL, 0, NTE_BAD_ALGID);
    CheckHash("P-256", &Sign, L"SHA256", ServerCert, sizeof(ServerCert), 0);
    CheckHash("RSA 2048", &Sign, L"SHA256", SignerCert, sizeof(SignerCert), 0);
    CheckHash("RSA 1024", &Sign, L"SHA256", SmallKeyCert, sizeof(SmallKeyCert), NTE_BAD_ALGID);
    CheckHash("list", &List, L"SHA256", ServerCert, sizeof(ServerCert), 0);
    CheckHash("hash of another key in the list", &List, L"SHA512", ServerCert, sizeof(ServerCert), NTE_BAD_ALGID);
    CheckHash("list without a certificate", &List, L"SHA512", NULL, 0, 0);
    CheckHash("hash outside the list", &List, L"SHA1", NULL, 0, NTE_BAD_ALGID);
    CheckHash("key shorter than the list asks", &LongList, L"SHA256", SignerCert, sizeof(SignerCert), NTE_BAD_ALGID);
    CheckHash("no hash", &Sign, NULL, NULL, 0, E_INVALIDARG);
    CheckHash("no parameters", NULL, L"SHA256", NULL, 0, E_INVALIDARG);
    CheckHash("unknown choice", &Bad, L"SHA256", NULL, 0, E_INVALIDARG);
    for (i = 0; i < ARRAYSIZE(Lengths); i++)
    {
        Damaged.pwszCNGPubKeyMinBitLengths = Lengths[i].Text;
        CheckHash(Lengths[i].Name, &DamagedList, L"SHA256", ServerCert, sizeof(ServerCert), Lengths[i].Expected);
    }
    Damaged.pwszCNGPubKeyMinBitLengths = KeyLengths;
    Damaged.dwFlags = 0x80;
    CheckHash("unknown flag", &DamagedList, L"SHA256", NULL, 0, E_INVALIDARG);
}

static void
AddCert(HCERTSTORE Store, const BYTE *Encoded, DWORD Size)
{
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, Encoded, Size, CERT_STORE_ADD_ALWAYS, NULL),
       "Adding a certificate failed with %#lx\n", GetLastError());
}

static void
CheckPolicies(HCERTCHAINENGINE Engine)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    LPSTR Policy = (LPSTR)"2.999.1";

    AddCert(Store, MapCa, sizeof(MapCa));
    AddCert(Store, StopCa, sizeof(StopCa));
    AddCert(Store, OpenCa, sizeof(OpenCa));
    CheckChain("mapped, no policy asked", Engine, Store, MappedCert, sizeof(MappedCert), &Para, 0);
    CheckChain("inhibited, no policy asked", Engine, Store, StoppedCert, sizeof(StoppedCert), &Para, 0);
    Para.RequestedIssuancePolicy.Usage.cUsageIdentifier = 1;
    Para.RequestedIssuancePolicy.Usage.rgpszUsageIdentifier = &Policy;
    /* RFC 5280, 6.1.3 and 6.1.4 */
    CheckChain("policy that was mapped away", Engine, Store, MappedCert, sizeof(MappedCert), &Para, CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
    CheckChain("inhibited anyPolicy", Engine, Store, StoppedCert, sizeof(StoppedCert), &Para, CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
    CheckChain("anyPolicy above the policy", Engine, Store, OpenCert, sizeof(OpenCert), &Para, 0);
    /* RFC 5280 accepts this one; LiberNT does not follow mappings and must not guess */
    StatusIsTodo = TRUE;
    CheckChain("policy that was mapped to", Engine, Store, MappedToCert, sizeof(MappedToCert), &Para, 0);
    StatusIsTodo = FALSE;
    CertCloseStore(Store, 0);
}

static void
CheckAlternates(HCERTCHAINENGINE Engine, BOOL WeakFirst, BOOL AskPolicy)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    const DWORD Expected = AskPolicy ? CERT_TRUST_IS_NOT_VALID_FOR_USAGE : WEAK;
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    LPSTR Policy = (LPSTR)"2.999.1";
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    SYSTEMTIME Time = { 2030, 1, 0, 1 };
    FILETIME FileTime;

    if (WeakFirst)
        AddCert(Store, WeakIssuerCert, sizeof(WeakIssuerCert));
    AddCert(Store, IssuerCert, sizeof(IssuerCert));
    if (!WeakFirst)
        AddCert(Store, WeakIssuerCert, sizeof(WeakIssuerCert));
    if (AskPolicy)
    {
        Para.RequestedIssuancePolicy.Usage.cUsageIdentifier = 1;
        Para.RequestedIssuancePolicy.Usage.rgpszUsageIdentifier = &Policy;
    }
    else
        Para.pStrongSignPara = &Sign;
    SystemTimeToFileTime(&Time, &FileTime);
    ok(CertGetCertificateChain(Engine, Cert, &FileTime, Store, &Para,
                               CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL | CERT_CHAIN_RETURN_LOWER_QUALITY_CONTEXTS, NULL, &Chain),
       "Alternates %d %d: failed with %#lx\n", WeakFirst, AskPolicy, GetLastError());
    if (Chain)
    {
        ok(!Chain->TrustStatus.dwErrorStatus, "Alternates %d %d: the wrong chain was chosen, status %#lx\n", WeakFirst, AskPolicy,
           Chain->TrustStatus.dwErrorStatus);
        ok(Chain->cLowerQualityChainContext == 1, "Alternates %d %d: %lu other chains\n", WeakFirst, AskPolicy,
           Chain->cLowerQualityChainContext);
        if (Chain->cLowerQualityChainContext)
            ok(Chain->rgpLowerQualityChainContext[0]->TrustStatus.dwErrorStatus == Expected, "Alternates %d %d: other chain %#lx\n",
               WeakFirst, AskPolicy, Chain->rgpLowerQualityChainContext[0]->TrustStatus.dwErrorStatus);
        CertFreeCertificateChain(Chain);
    }
    CertFreeCertificateContext(Cert);
    CertCloseStore(Store, 0);
}

static void
CheckSizes(HCERTCHAINENGINE Engine, HCERTSTORE Store)
{
    CERT_CHAIN_PARA Para = { FIELD_OFFSET(CERT_CHAIN_PARA, pStrongSignPara) };
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    PCCERT_CHAIN_CONTEXT Chain = NULL;

    /* The members past cbSize must not be read */
    Para.pStrongSignPara = (PCCERT_STRONG_SIGN_PARA)(ULONG_PTR)1;
    Para.dwStrongSignFlags = 0xffffffff;
    CheckChain("size without strong signatures", Engine, Store, WeakCert, sizeof(WeakCert), &Para, 0);
    Para.cbSize = FIELD_OFFSET(CERT_CHAIN_PARA, RequestedIssuancePolicy);
    Para.RequestedIssuancePolicy.Usage.cUsageIdentifier = 1;
    Para.RequestedIssuancePolicy.Usage.rgpszUsageIdentifier = (LPSTR *)(ULONG_PTR)1;
    CheckChain("oldest size", Engine, Store, WeakCert, sizeof(WeakCert), &Para, 0);

    memset(&Para, 0, sizeof(Para));
    Para.cbSize = sizeof(Para);
    Para.pStrongSignPara = &Sign;
    Para.dwStrongSignFlags = 0x80;
    SetLastError(0xdeadbeef);
    ok(!CertGetCertificateChain(Engine, Cert, NULL, Store, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL, &Chain),
       "An unknown strong signature flag was accepted\n");
    ok(GetLastError() == (DWORD)E_INVALIDARG, "Error %#lx\n", GetLastError());
    if (Chain)
        CertFreeCertificateChain(Chain);
    CertFreeCertificateContext(Cert);
}

static void
CheckChains(HCERTCHAINENGINE Engine, HCERTSTORE Store)
{
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    LPSTR Policy = (LPSTR)"2.999.1", Two[] = { (LPSTR)"2.999.1", (LPSTR)"2.999.2" };
    PCCERT_CONTEXT Cert = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    PCCERT_CHAIN_CONTEXT Chain = NULL;

    /* Learn, CERT_CHAIN_PARA remarks */
    CheckChain("no request", Engine, Store, WeakCert, sizeof(WeakCert), &Para, 0);
    Para.pStrongSignPara = &Sign;
    CheckChain("strong", Engine, Store, ClientCert, sizeof(ClientCert), &Para, 0);
    CheckChain("SHA-1 signature", Engine, Store, WeakCert, sizeof(WeakCert), &Para, WEAK);
    CheckChain("small end key", Engine, Store, SmallKeyCert, sizeof(SmallKeyCert), &Para, WEAK);
    Para.dwStrongSignFlags = CERT_CHAIN_STRONG_SIGN_DISABLE_END_CHECK_FLAG;
    CheckChain("small end key, not checked", Engine, Store, SmallKeyCert, sizeof(SmallKeyCert), &Para, 0);
    Para.dwStrongSignFlags = 0;
    Para.pStrongSignPara = &Key;
    CheckChain("SHA-1 signature, key identifier", Engine, Store, WeakCert, sizeof(WeakCert), &Para, 0);
    Para.pStrongSignPara = &LongList;
    CheckChain("P-256 where P-384 is asked", Engine, Store, ClientCert, sizeof(ClientCert), &Para, WEAK);
    Para.pStrongSignPara = &Bad;
    SetLastError(0xdeadbeef);
    ok(!CertGetCertificateChain(Engine, Cert, NULL, Store, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL, &Chain),
       "An unknown strong signature choice was accepted\n");
    ok(GetLastError() == (DWORD)E_INVALIDARG, "Error %#lx\n", GetLastError());
    if (Chain)
        CertFreeCertificateChain(Chain);
    Para.pStrongSignPara = NULL;

    /* RFC 5280, 6.1: a policy is valid when every certificate below the trust anchor asserts it */
    Para.RequestedIssuancePolicy.Usage.cUsageIdentifier = 1;
    Para.RequestedIssuancePolicy.Usage.rgpszUsageIdentifier = &Policy;
    CheckChain("policy", Engine, Store, ClientCert, sizeof(ClientCert), &Para, 0);
    CheckChain("no policy", Engine, Store, ServerCert, sizeof(ServerCert), &Para, CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
    CheckChain("policy in the CA only", Engine, Store, WeakCert, sizeof(WeakCert), &Para, CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
    Para.RequestedIssuancePolicy.Usage.cUsageIdentifier = 2;
    Para.RequestedIssuancePolicy.Usage.rgpszUsageIdentifier = Two;
    CheckChain("both policies", Engine, Store, ClientCert, sizeof(ClientCert), &Para, CERT_TRUST_IS_NOT_VALID_FOR_USAGE);
    Para.RequestedIssuancePolicy.dwType = USAGE_MATCH_TYPE_OR;
    CheckChain("either policy", Engine, Store, ClientCert, sizeof(ClientCert), &Para, 0);
    CertFreeCertificateContext(Cert);
}

START_TEST(ChainStrongSign)
{
    CERT_CHAIN_ENGINE_CONFIG Config = { sizeof(Config) };
    HCERTSTORE Roots = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    HCERTCHAINENGINE Engine = NULL;

    Sign.pszOID = (LPSTR)szOID_CERT_STRONG_SIGN_OS_1;
    Key.pszOID = (LPSTR)szOID_CERT_STRONG_KEY_OS_1;
    List.pSerializedInfo = &Serialized;
    LongList.pSerializedInfo = &SerializedLong;
    Bad.pSerializedInfo = &Serialized;
    CheckHashes();

    ok(Roots && Store, "CertOpenStore failed with %#lx\n", GetLastError());
    if (!Roots || !Store)
        return;
    ok(CertAddEncodedCertificateToStore(Roots, X509_ASN_ENCODING, RootCert, sizeof(RootCert), CERT_STORE_ADD_NEW, NULL),
       "Adding the root failed with %#lx\n", GetLastError());
    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert), CERT_STORE_ADD_NEW, NULL),
       "Adding the issuer failed with %#lx\n", GetLastError());
    Config.hExclusiveRoot = Roots;
    ok(CertCreateCertificateChainEngine(&Config, &Engine), "Creating the engine failed with %#lx\n", GetLastError());
    if (Engine)
    {
        CheckChains(Engine, Store);
        CheckRevocation(Engine, Store);
        CheckPolicies(Engine);
        CheckSizes(Engine, Store);
        CheckAlternates(Engine, FALSE, FALSE);
        CheckAlternates(Engine, TRUE, FALSE);
        CheckAlternates(Engine, FALSE, TRUE);
        CheckAlternates(Engine, TRUE, TRUE);
        CertFreeCertificateChainEngine(Engine);
    }
    CertCloseStore(Store, 0);
    CertCloseStore(Roots, 0);

    Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CheckTrustedPeople(Store);
    CertCloseStore(Store, 0);
}
