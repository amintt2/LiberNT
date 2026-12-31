/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check trust list searches, CertVerifyCTLUsage, and the ways to add CRLs and trust lists to a store
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include "CompatCerts.h"

#define ENCODING (X509_ASN_ENCODING | PKCS_7_ASN_ENCODING)

typedef BOOL (WINAPI *PFN_ADD_LINK)(HCERTSTORE, const void *, DWORD, const void **);

static HCERTSTORE
NewStore(void)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);

    ok(Store != NULL, "CertOpenStore failed with %#lx\n", GetLastError());
    return Store;
}

static void
AddCtl(HCERTSTORE Store, const BYTE *Encoded, DWORD Size, BOOL Damage)
{
    BYTE Copy[1024];

    memcpy(Copy, Encoded, min(Size, sizeof(Copy)));
    if (Damage)
        Copy[Size - 1] ^= 1;
    ok(CertAddEncodedCTLToStore(Store, ENCODING, Copy, Size, CERT_STORE_ADD_ALWAYS, NULL), "Adding a list failed with %#lx\n",
       GetLastError());
}

static void
CheckFind(PCSTR Name, HCERTSTORE Store, DWORD Flags, DWORD Type, const void *Para, const BYTE *Expected, DWORD Size)
{
    PCCTL_CONTEXT Ctl;

    SetLastError(0xdeadbeef);
    Ctl = CertFindCTLInStore(Store, ENCODING, Flags, Type, Para, NULL);
    ok((Ctl != NULL) == (Expected != NULL), "%s: list %p, error %#lx\n", Name, Ctl, GetLastError());
    if (Ctl && Expected)
        ok(Ctl->cbCtlEncoded == Size && !memcmp(Ctl->pbCtlEncoded, Expected, Size), "%s: wrong list\n", Name);
    if (!Ctl && !Expected)
        ok(GetLastError() == CRYPT_E_NOT_FOUND, "%s: error %#lx\n", Name, GetLastError());
    if (Ctl)
    {
        Ctl = CertFindCTLInStore(Store, ENCODING, Flags, Type, Para, Ctl);
        ok(!Ctl, "%s: a second list was found\n", Name);
        CertFreeCTLContext(Ctl);
    }
}

static void
CheckSearches(PCCERT_CONTEXT Client, PCCERT_CONTEXT Signer)
{
    HCERTSTORE Store = NewStore();
    CTL_FIND_USAGE_PARA Usage = { sizeof(Usage) };
    CTL_FIND_SUBJECT_PARA Subject = { sizeof(Subject), NULL, CTL_CERT_SUBJECT_TYPE, (void *)Client };
    LPSTR First = (LPSTR)"2.999.10", Second = (LPSTR)"2.999.11", Other = (LPSTR)"2.999.13";

    AddCtl(Store, ClientCtl, sizeof(ClientCtl), FALSE);
    AddCtl(Store, ServerCtl, sizeof(ServerCtl), FALSE);

    /* Learn, CertFindCTLInStore, CTL_FIND_USAGE_PARA and CTL_FIND_SUBJECT_PARA */
    Usage.SubjectUsage.cUsageIdentifier = 1;
    Usage.SubjectUsage.rgpszUsageIdentifier = &Second;
    CheckFind("usage", Store, 0, CTL_FIND_USAGE, &Usage, ClientCtl, sizeof(ClientCtl));
    CheckFind("one of two usages, same usage", Store, CTL_FIND_SAME_USAGE_FLAG, CTL_FIND_USAGE, &Usage, NULL, 0);
    Usage.SubjectUsage.rgpszUsageIdentifier = &First;
    CheckFind("same usage", Store, CTL_FIND_SAME_USAGE_FLAG, CTL_FIND_USAGE, &Usage, ServerCtl, sizeof(ServerCtl));
    Usage.SubjectUsage.rgpszUsageIdentifier = &Other;
    CheckFind("unknown usage", Store, 0, CTL_FIND_USAGE, &Usage, NULL, 0);
    Usage.SubjectUsage.cUsageIdentifier = 0;
    Usage.ListIdentifier.cbData = 3;
    Usage.ListIdentifier.pbData = (BYTE *)"one";
    CheckFind("list identifier", Store, 0, CTL_FIND_USAGE, &Usage, ClientCtl, sizeof(ClientCtl));
    Usage.ListIdentifier.pbData = (BYTE *)"two";
    CheckFind("other list identifier", Store, 0, CTL_FIND_USAGE, &Usage, NULL, 0);
    Usage.ListIdentifier.cbData = CTL_FIND_NO_LIST_ID_CBDATA;
    CheckFind("no list identifier", Store, 0, CTL_FIND_USAGE, &Usage, ServerCtl, sizeof(ServerCtl));
    Usage.pSigner = Signer->pCertInfo;
    CheckFind("signer", Store, 0, CTL_FIND_USAGE, &Usage, ServerCtl, sizeof(ServerCtl));
    Usage.pSigner = Client->pCertInfo;
    CheckFind("other signer", Store, 0, CTL_FIND_USAGE, &Usage, NULL, 0);
    Usage.pSigner = CTL_FIND_NO_SIGNER_PTR;
    CheckFind("no signer", Store, 0, CTL_FIND_USAGE, &Usage, NULL, 0);

    CheckFind("subject", Store, 0, CTL_FIND_SUBJECT, &Subject, ClientCtl, sizeof(ClientCtl));
    Usage.pSigner = NULL;
    Subject.pUsagePara = &Usage;
    CheckFind("subject and usage", Store, 0, CTL_FIND_SUBJECT, &Subject, NULL, 0);
    Subject.pUsagePara = NULL;
    Subject.pvSubject = (void *)Signer;
    CheckFind("unlisted subject", Store, 0, CTL_FIND_SUBJECT, &Subject, NULL, 0);

    SetLastError(0xdeadbeef);
    ok(!CertFindCTLInStore(Store, ENCODING, 0, 77, NULL, NULL), "An unknown search found a list\n");
    ok(GetLastError() == (DWORD)E_INVALIDARG, "Unknown search: error %#lx\n", GetLastError());
    SetLastError(0xdeadbeef);
    ok(!CertFindCTLInStore(Store, ENCODING, 0, CTL_FIND_USAGE, NULL, NULL), "A search without parameters found a list\n");
    ok(GetLastError() == (DWORD)E_INVALIDARG, "No parameters: error %#lx\n", GetLastError());
    CertCloseStore(Store, 0);
}

static void
CheckUsage(PCSTR Name, HCERTSTORE Lists, HCERTSTORE Signers, PCSTR Identifier, PCCERT_CONTEXT Cert, DWORD Flags, DWORD Expected)
{
    CTL_VERIFY_USAGE_PARA Para = { sizeof(Para) };
    CTL_VERIFY_USAGE_STATUS Status = { sizeof(Status) };
    PCCTL_CONTEXT Ctl = NULL;
    PCCERT_CONTEXT Signer = NULL;
    CTL_USAGE Usage = { 1, (LPSTR *)&Identifier };
    BOOL Ret;

    Para.cCtlStore = 1;
    Para.rghCtlStore = &Lists;
    Para.cSignerStore = 1;
    Para.rghSignerStore = &Signers;
    Status.ppCtl = &Ctl;
    Status.ppSigner = &Signer;
    SetLastError(0xdeadbeef);
    Ret = CertVerifyCTLUsage(ENCODING, CTL_CERT_SUBJECT_TYPE, (void *)Cert, &Usage, Flags | CERT_VERIFY_TRUSTED_SIGNERS_FLAG, &Para,
                             &Status);
    ok(Ret == !Expected, "%s: returned %d, error %#lx\n", Name, Ret, GetLastError());
    ok(Status.dwError == Expected, "%s: status %#lx, expected %#lx\n", Name, Status.dwError, Expected);
    if (Expected)
        ok(GetLastError() == Expected, "%s: error %#lx, expected %#lx\n", Name, GetLastError(), Expected);
    ok((Ctl != NULL) == !Expected && (Signer != NULL) == !Expected, "%s: list %p, signer %p\n", Name, Ctl, Signer);
    CertFreeCTLContext(Ctl);
    CertFreeCertificateContext(Signer);
}

static DWORD ProviderCalls;

__declspec(dllexport) BOOL WINAPI
CertDllVerifyCTLUsage(DWORD Encoding, DWORD SubjectType, void *Subject, CTL_USAGE *Usage, DWORD Flags, CTL_VERIFY_USAGE_PARA *Para,
                      CTL_VERIFY_USAGE_STATUS *Status)
{
    ProviderCalls++;
    if (!strcmp(Usage->rgpszUsageIdentifier[0], "2.999.77"))
        return TRUE;
    Status->dwError = 0x12345678;
    Status->dwCtlEntryIndex = 9;
    return FALSE;
}

static void
CheckDefaultProvider(HCERTSTORE Lists, HCERTSTORE Signers, PCCERT_CONTEXT Server)
{
    CTL_VERIFY_USAGE_STATUS Status = { sizeof(Status) };
    LPSTR Identifier = (LPSTR)"2.999.77";
    CTL_USAGE Usage = { 1, &Identifier };
    WCHAR Path[MAX_PATH];

    /* Learn, CertVerifyCTLUsage: default functions are asked until one of them verifies the usage */
    GetModuleFileNameW(NULL, Path, ARRAYSIZE(Path));
    if (!CryptRegisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_CTL_USAGE_FUNC, CRYPT_REGISTER_FIRST_INDEX, Path))
    {
        skip("Registering a default provider failed with %#lx\n", GetLastError());
        return;
    }
    ok(CertVerifyCTLUsage(X509_ASN_ENCODING, CTL_CERT_SUBJECT_TYPE, (void *)Server, &Usage, 0, NULL, &Status),
       "The answer of the default provider was not used, error %#lx\n", GetLastError());
    ok(ProviderCalls == 1, "The default provider was called %lu times\n", ProviderCalls);
    Identifier = (LPSTR)"2.999.13";
    ok(!CertVerifyCTLUsage(X509_ASN_ENCODING, CTL_CERT_SUBJECT_TYPE, (void *)Server, &Usage, 0, NULL, &Status), "Trusted\n");
    ok(Status.dwError == CRYPT_E_NO_VERIFY_USAGE_CHECK && !Status.dwCtlEntryIndex, "Status %#lx, index %lu\n", Status.dwError,
       Status.dwCtlEntryIndex);
    ok(CryptUnregisterDefaultOIDFunction(X509_ASN_ENCODING, CRYPT_OID_VERIFY_CTL_USAGE_FUNC, Path), "Error %#lx\n", GetLastError());
}

static void
CheckUsages(PCCERT_CONTEXT Client, PCCERT_CONTEXT Server, PCCERT_CONTEXT Signer)
{
    HCERTSTORE Lists = NewStore(), Damaged = NewStore(), Signers = NewStore(), Empty = NewStore();
    CTL_VERIFY_USAGE_STATUS Status = { sizeof(DWORD) };
    LPSTR Identifier = (LPSTR)"2.999.10";
    CTL_USAGE Usage = { 1, &Identifier };

    AddCtl(Lists, ClientCtl, sizeof(ClientCtl), FALSE);
    AddCtl(Lists, ServerCtl, sizeof(ServerCtl), FALSE);
    AddCtl(Lists, ExpiredCtl, sizeof(ExpiredCtl), FALSE);
    AddCtl(Damaged, ServerCtl, sizeof(ServerCtl), TRUE);
    AddCtl(Lists, TwoSignersCtl, sizeof(TwoSignersCtl), FALSE);
    ok(CertAddEncodedCertificateToStore(Signers, X509_ASN_ENCODING, SmallKeyCert, sizeof(SmallKeyCert), CERT_STORE_ADD_NEW, NULL),
       "Adding the first signer failed\n");
    ok(CertAddCertificateContextToStore(Signers, Signer, CERT_STORE_ADD_NEW, NULL), "Adding the signer failed\n");

    /* Learn, CertVerifyCTLUsage; the pages do not say which error an expired list or an unknown usage gives */
    CheckUsage("trusted", Lists, Signers, "2.999.10", Server, 0, 0);
    CheckUsage("list with one more usage", Lists, Signers, "2.999.10", Client, 0, CRYPT_E_NOT_IN_CTL);
    CheckUsage("list with one more usage, allowed", Lists, Signers, "2.999.10", Client, CERT_VERIFY_ALLOW_MORE_USAGE_FLAG, 0);
    CheckUsage("unlisted subject", Lists, Signers, "2.999.10", Signer, 0, CRYPT_E_NOT_IN_CTL);
    CheckUsage("unknown usage", Lists, Signers, "2.999.13", Server, 0, CRYPT_E_NO_VERIFY_USAGE_CHECK);
    CheckUsage("unknown signer", Lists, Empty, "2.999.10", Server, 0, CRYPT_E_NO_TRUSTED_SIGNER);
    CheckUsage("bad signature", Damaged, Signers, "2.999.10", Server, 0, CRYPT_E_NO_TRUSTED_SIGNER);
    CheckUsage("expired list", Lists, Signers, "2.999.12", Client, 0, CRYPT_E_VERIFY_USAGE_OFFLINE);
    CheckUsage("expired list, time not checked", Lists, Signers, "2.999.12", Client, CERT_VERIFY_NO_TIME_CHECK_FLAG, 0);
    /* Learn, CryptMsgGetAndVerifySigner: signers are tried until one is verified */
    CheckUsage("bad signature before a good one", Lists, Signers, "2.999.14", Server, 0, 0);
    CheckDefaultProvider(Lists, Signers, Server);

    SetLastError(0xdeadbeef);
    ok(!CertVerifyCTLUsage(ENCODING, CTL_CERT_SUBJECT_TYPE, (void *)Server, &Usage, 0, NULL, &Status), "A short status was accepted\n");
    ok(GetLastError() == (DWORD)E_INVALIDARG, "Short status: error %#lx\n", GetLastError());
    CertCloseStore(Lists, 0);
    CertCloseStore(Damaged, 0);
    CertCloseStore(Signers, 0);
    CertCloseStore(Empty, 0);
}

static void
CheckText(PCSTR Name, BOOL Crl, const void *Context, PCWSTR Expected)
{
    WCHAR Text[16] = L"";
    DWORD Size = sizeof(Text);
    BOOL Ret = Crl ? CertGetCRLContextProperty(Context, CERT_FRIENDLY_NAME_PROP_ID, Text, &Size)
                   : CertGetCTLContextProperty(Context, CERT_FRIENDLY_NAME_PROP_ID, Text, &Size);

    ok(Ret == (Expected != NULL), "%s: returned %d\n", Name, Ret);
    if (Ret && Expected)
        ok(!lstrcmpW(Text, Expected), "%s: '%ls', expected '%ls'\n", Name, Text, Expected);
}

static void
CheckAdding(BOOL Crl)
{
    PFN_ADD_LINK AddLink = (PFN_ADD_LINK)GetProcAddress(GetModuleHandleW(L"crypt32.dll"),
                                                        Crl ? "CertAddCRLLinkToStore" : "CertAddCTLLinkToStore");
    PFN_ADD_LINK AddCopy = Crl ? (PFN_ADD_LINK)CertAddCRLContextToStore : (PFN_ADD_LINK)CertAddCTLContextToStore;
    HCERTSTORE Store = NewStore(), Links = NewStore(), Collection;
    WCHAR Old[] = L"old", New[] = L"new";
    CRYPT_DATA_BLOB OldBlob = { sizeof(Old), (BYTE *)Old }, NewBlob = { sizeof(New), (BYTE *)New };
    const void *Context, *Stored = NULL, *Added = NULL, *Link = NULL;
    PCSTR Name = Crl ? "CRL" : "CTL";

    Context = Crl ? (const void *)CertCreateCRLContext(X509_ASN_ENCODING, OldCrl, sizeof(OldCrl))
                  : (const void *)CertCreateCTLContext(ENCODING, ServerCtl, sizeof(ServerCtl));
    ok(Context != NULL, "%s: creating the context failed with %#lx\n", Name, GetLastError());
    if (!Context)
        return;
#define SET(Item, Blob) (Crl ? CertSetCRLContextProperty(Item, CERT_FRIENDLY_NAME_PROP_ID, 0, Blob) \
                             : CertSetCTLContextProperty(Item, CERT_FRIENDLY_NAME_PROP_ID, 0, Blob))
#define FREE(Item) (Crl ? CertFreeCRLContext(Item) : CertFreeCTLContext(Item))
    SetLastError(0xdeadbeef);
    ok(!AddCopy(Store, Context, 77, NULL), "%s: an unknown disposition was accepted\n", Name);
    ok(GetLastError() == (DWORD)E_INVALIDARG, "%s: unknown disposition, error %#lx\n", Name, GetLastError());

    ok(AddCopy(Store, Context, CERT_STORE_ADD_NEW, &Stored), "%s: adding failed with %#lx\n", Name, GetLastError());
    ok(SET(Stored, &OldBlob), "%s: setting a property failed\n", Name);
    CheckText("the source of a copy", Crl, Context, NULL);
    ok(AddCopy(Store, Context, CERT_STORE_ADD_REPLACE_EXISTING_INHERIT_PROPERTIES, &Added), "%s: replacing failed with %#lx\n", Name,
       GetLastError());
    CheckText("inherited", Crl, Added, Old);
    CheckText("the source of a replacement", Crl, Context, NULL);
    FREE(Stored);

    ok(AddLink != NULL, "%s: the link function is missing\n", Name);
    if (AddLink)
    {
        ok(AddLink(Links, Added, CERT_STORE_ADD_NEW, &Link), "%s: linking failed with %#lx\n", Name, GetLastError());
        CheckText("link", Crl, Link, Old);
        ok(SET(Link, &NewBlob), "%s: setting a property of a link failed\n", Name);
        CheckText("original of a changed link", Crl, Added, New);
        SetLastError(0xdeadbeef);
        ok(!AddLink(Links, Added, CERT_STORE_ADD_NEW, NULL), "%s: a second link was added\n", Name);
        ok(GetLastError() == CRYPT_E_EXISTS, "%s: second link, error %#lx\n", Name, GetLastError());
        SetLastError(0xdeadbeef);
        ok(!AddLink(Links, Added, 77, NULL), "%s: an unknown disposition was accepted for a link\n", Name);
        ok(GetLastError() == (DWORD)E_INVALIDARG, "%s: unknown disposition of a link, error %#lx\n", Name, GetLastError());
        Collection = CertOpenStore(CERT_STORE_PROV_COLLECTION, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
        CertAddStoreToCollection(Collection, Store, CERT_PHYSICAL_STORE_ADD_ENABLE_FLAG, 0);
        SetLastError(0xdeadbeef);
        ok(!AddLink(Collection, Added, CERT_STORE_ADD_ALWAYS, NULL), "%s: a link was added to a collection\n", Name);
        ok(GetLastError() == (DWORD)E_INVALIDARG, "%s: link in a collection, error %#lx\n", Name, GetLastError());
        CertCloseStore(Collection, 0);
        FREE(Link);
        Link = NULL;
        ok(AddLink(Store, Added, CERT_STORE_ADD_ALWAYS, &Link), "%s: linking inside a store failed with %#lx\n", Name, GetLastError());
        FREE(Link);
    }
    FREE(Added);
    FREE(Context);
    ok(CertCloseStore(Links, CERT_CLOSE_STORE_CHECK_FLAG), "%s: the store of the links is still in use\n", Name);
    ok(CertCloseStore(Store, CERT_CLOSE_STORE_CHECK_FLAG), "%s: the store of the originals is still in use\n", Name);
}

static void
CheckCertificateLink(void)
{
    HCERTSTORE Store = NewStore();
    PCCERT_CONTEXT Cert = NULL;

    ok(CertAddEncodedCertificateToStore(Store, X509_ASN_ENCODING, RootCert, sizeof(RootCert), CERT_STORE_ADD_NEW, &Cert), "No certificate\n");
    ok(CertAddCertificateLinkToStore(Store, Cert, CERT_STORE_ADD_ALWAYS, NULL), "Linking failed with %#lx\n", GetLastError());
    CertFreeCertificateContext(Cert);
    ok(CertCloseStore(Store, CERT_CLOSE_STORE_CHECK_FLAG), "The store is still in use\n");
}

static void
CheckFileProvider(void)
{
    WCHAR Path[MAX_PATH + 16];
    HANDLE File;
    HCERTSTORE Store;
    PCCERT_CONTEXT Cert;
    DWORD Written;

    GetTempPathW(MAX_PATH, Path);
    lstrcatW(Path, L"compat.cer");
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    ok(File != INVALID_HANDLE_VALUE, "Creating the file failed with %lu\n", GetLastError());
    WriteFile(File, RootCert, sizeof(RootCert), &Written, NULL);
    CloseHandle(File);

    /* Learn, CertOpenStore: sz_CERT_STORE_PROV_FILENAME_W takes the name of a file, like CERT_STORE_PROV_FILENAME_W */
    Store = CertOpenStore(sz_CERT_STORE_PROV_FILENAME_W, ENCODING, 0, CERT_STORE_READONLY_FLAG, Path);
    ok(Store != NULL, "Opening a file by provider name failed with %#lx\n", GetLastError());
    if (Store)
    {
        Cert = CertEnumCertificatesInStore(Store, NULL);
        ok(Cert && Cert->cbCertEncoded == sizeof(RootCert), "The certificate of the file was not found\n");
        CertFreeCertificateContext(Cert);
        CertCloseStore(Store, 0);
    }
    DeleteFileW(Path);
}

static void
CheckCrlFind(void)
{
    HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    PCCRL_CONTEXT Crl;

    ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, OldCrl, sizeof(OldCrl), CERT_STORE_ADD_NEW, NULL),
       "Adding the CRL failed with %#lx\n", GetLastError());
    SetLastError(0xdeadbeef);
    Crl = CertFindCRLInStore(Store, X509_ASN_ENCODING, 0, 99, NULL, NULL);
    ok(!Crl && GetLastError() == (DWORD)E_INVALIDARG, "Unknown find type: %p, error %#lx\n", Crl, GetLastError());
    if (Crl)
        CertFreeCRLContext(Crl);
    CertCloseStore(Store, 0);
}

START_TEST(CtlAndLinks)
{
    PCCERT_CONTEXT Client = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    PCCERT_CONTEXT Server = CertCreateCertificateContext(X509_ASN_ENCODING, ServerCert, sizeof(ServerCert));
    PCCERT_CONTEXT Signer = CertCreateCertificateContext(X509_ASN_ENCODING, SignerCert, sizeof(SignerCert));

    ok(Client && Server && Signer, "Creating the certificates failed with %#lx\n", GetLastError());
    if (Client && Server && Signer)
    {
        CheckSearches(Client, Signer);
        CheckUsages(Client, Server, Signer);
    }
    CheckAdding(TRUE);
    CheckAdding(FALSE);
    CheckCertificateLink();
    CheckFileProvider();
    CheckCrlFind();
    CertFreeCertificateContext(Client);
    CertFreeCertificateContext(Server);
    CertFreeCertificateContext(Signer);
}
