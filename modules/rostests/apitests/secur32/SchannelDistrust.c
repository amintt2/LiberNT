/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test that a Schannel client refuses a server certificate blocked in the Disallowed store
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <wincrypt.h>
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#include <strsafe.h>

#define TOKEN_SIZE 0x8000

static WCHAR Container[] = L"LiberNTSchannelDistrust";
static WCHAR Provider[] = MS_ENH_RSA_AES_PROV_W;

static PCCERT_CONTEXT
CreateServerCertificate(VOID)
{
    CRYPT_KEY_PROV_INFO KeyInfo = { Container, Provider, PROV_RSA_AES, 0, 0, NULL, AT_KEYEXCHANGE };
    CRYPT_ALGORITHM_IDENTIFIER Algorithm = { (LPSTR)szOID_RSA_SHA256RSA };
    PCCERT_CONTEXT Certificate = NULL;
    CERT_NAME_BLOB Name;
    BYTE NameData[64];
    HCRYPTPROV Prov;
    HCRYPTKEY Key;
    BOOL Ret;

    CryptAcquireContextW(&Prov, Container, Provider, PROV_RSA_AES, CRYPT_DELETEKEYSET);
    Ret = CryptAcquireContextW(&Prov, Container, Provider, PROV_RSA_AES, CRYPT_NEWKEYSET);
    ok(Ret, "CryptAcquireContext failed: %#lx\n", GetLastError());
    if (!Ret)
        return NULL;
    Ret = CryptGenKey(Prov, AT_KEYEXCHANGE, (2048 << 16) | CRYPT_EXPORTABLE, &Key);
    ok(Ret, "CryptGenKey failed: %#lx\n", GetLastError());
    if (Ret)
    {
        Name.cbData = sizeof(NameData);
        Name.pbData = NameData;
        Ret = CertStrToNameW(X509_ASN_ENCODING, L"CN=localhost", CERT_X500_NAME_STR, NULL, NameData, &Name.cbData,
                             NULL);
        ok(Ret, "CertStrToName failed: %#lx\n", GetLastError());
        Certificate = CertCreateSelfSignCertificate(Prov, &Name, 0, &KeyInfo, &Algorithm, NULL, NULL, NULL);
        ok(Certificate != NULL, "CertCreateSelfSignCertificate failed: %#lx\n", GetLastError());
        CryptDestroyKey(Key);
    }
    CryptReleaseContext(Prov, 0);
    return Certificate;
}

/* Only the calls of the client see the redirected HKEY_CURRENT_USER, the store of the user is never touched */
static SECURITY_STATUS
Connect(
    _In_ DWORD Protocol,
    _In_ DWORD CredentialFlags,
    _In_ ULONG ContextFlags,
    _In_ PCredHandle ServerCred,
    _In_ HKEY UserRoot)
{
    static BYTE Tokens[2][TOKEN_SIZE];
    SECURITY_STATUS Status[2] = { SEC_I_CONTINUE_NEEDED, SEC_I_CONTINUE_NEEDED };
    SCHANNEL_CRED Cred = { SCHANNEL_CRED_VERSION };
    BOOL Created[2] = { FALSE, FALSE };
    ULONG Pending = 0, Attributes, Side, Turn;
    CtxtHandle Client, Server;
    CredHandle ClientCred;

    Cred.grbitEnabledProtocols = Protocol;
    Cred.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | CredentialFlags;
    Status[0] = AcquireCredentialsHandleW(NULL, (SEC_WCHAR *)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, NULL, &Cred, NULL,
                                          NULL, &ClientCred, NULL);
    ok(Status[0] == SEC_E_OK, "client credentials: %#lx\n", Status[0]);
    if (Status[0] != SEC_E_OK)
        return Status[0];
    Status[0] = SEC_I_CONTINUE_NEEDED;

    for (Turn = 0; Turn < 10 && (Status[0] != SEC_E_OK || Status[1] != SEC_E_OK); Turn++)
    {
        SecBuffer In[2] = { { Pending, SECBUFFER_TOKEN, Tokens[!(Turn & 1)] }, { 0, SECBUFFER_EMPTY, NULL } };
        SecBuffer Out[1] = { { TOKEN_SIZE, SECBUFFER_TOKEN, Tokens[Turn & 1] } };
        SecBufferDesc InDesc = { SECBUFFER_VERSION, ARRAYSIZE(In), In };
        SecBufferDesc OutDesc = { SECBUFFER_VERSION, ARRAYSIZE(Out), Out };

        Side = Turn & 1;
        if (Side == 0)
        {
            RegOverridePredefKey(HKEY_CURRENT_USER, UserRoot);
            Status[0] = InitializeSecurityContextW(&ClientCred, Created[0] ? &Client : NULL, (SEC_WCHAR *)L"localhost",
                                                   ISC_REQ_CONFIDENTIALITY | ISC_REQ_STREAM | ContextFlags, 0, 0,
                                                   Created[0] ? &InDesc : NULL, 0, &Client, &OutDesc, &Attributes,
                                                   NULL);
            RegOverridePredefKey(HKEY_CURRENT_USER, NULL);
        }
        else
        {
            Status[1] = AcceptSecurityContext(ServerCred, Created[1] ? &Server : NULL, &InDesc,
                                              ASC_REQ_CONFIDENTIALITY | ASC_REQ_STREAM, 0, &Server, &OutDesc,
                                              &Attributes, NULL);
        }
        if (Status[Side] != SEC_E_OK && Status[Side] != SEC_I_CONTINUE_NEEDED)
        {
            if (Side == 0)
                ok(Out[0].cbBuffer == 0, "%lu bytes for the server after the refusal\n", Out[0].cbBuffer);
            break;
        }
        Created[Side] = TRUE;
        Pending = Out[0].cbBuffer;
    }
    if (Created[0])
        DeleteSecurityContext(&Client);
    if (Created[1])
        DeleteSecurityContext(&Server);
    FreeCredentialsHandle(&ClientCred);
    return Status[0];
}

static void
TestProtocol(
    _In_ PCCERT_CONTEXT Certificate,
    _In_ DWORD ClientProtocol,
    _In_ DWORD ServerProtocol,
    _In_ HKEY UserRoot,
    _In_ HCERTSTORE Blocked)
{
    SCHANNEL_CRED Cred = { SCHANNEL_CRED_VERSION };
    PCCERT_CONTEXT Entry = NULL;
    CredHandle ServerCred;
    SECURITY_STATUS Status;

    Cred.grbitEnabledProtocols = ServerProtocol;
    Cred.cCreds = 1;
    Cred.paCred = &Certificate;
    Status = AcquireCredentialsHandleW(NULL, (SEC_WCHAR *)UNISP_NAME_W, SECPKG_CRED_INBOUND, NULL, &Cred, NULL, NULL,
                                       &ServerCred, NULL);
    if (Status != SEC_E_OK)
    {
        skip("server credentials: %#lx\n", Status);
        return;
    }
    Status = Connect(ClientProtocol, SCH_CRED_MANUAL_CRED_VALIDATION, 0, &ServerCred, UserRoot);
    ok(Status == SEC_E_OK, "not blocked, manual validation: %#lx\n", Status);
    /* Windows refuses the self-signed certificate, LiberNT does not check the root yet */
    Status = Connect(ClientProtocol, 0, 0, &ServerCred, UserRoot);
    ok(Status != TRUST_E_EXPLICIT_DISTRUST, "not blocked, automatic validation: %#lx\n", Status);

    ok(CertAddEncodedCertificateToStore(Blocked, X509_ASN_ENCODING, Certificate->pbCertEncoded,
                                        Certificate->cbCertEncoded, CERT_STORE_ADD_ALWAYS, &Entry), "add: %#lx\n", GetLastError());
    ok(CertControlStore(Blocked, CERT_STORE_CTRL_COMMIT_FORCE_FLAG, CERT_STORE_CTRL_COMMIT, NULL), "commit: %#lx\n",
       GetLastError());
    Status = Connect(ClientProtocol, 0, 0, &ServerCred, UserRoot);
    ok(Status == TRUST_E_EXPLICIT_DISTRUST, "blocked, automatic validation: %#lx\n", Status);
    Status = Connect(ClientProtocol, SCH_CRED_MANUAL_CRED_VALIDATION, 0, &ServerCred, UserRoot);
    ok(Status == SEC_E_OK, "blocked, manual validation of the credentials: %#lx\n", Status);
    Status = Connect(ClientProtocol, 0, ISC_REQ_MANUAL_CRED_VALIDATION, &ServerCred, UserRoot);
    ok(Status == SEC_E_OK, "blocked, manual validation of the context: %#lx\n", Status);

    if (Entry)
        CertDeleteCertificateFromStore(Entry);
    CertControlStore(Blocked, CERT_STORE_CTRL_COMMIT_FORCE_FLAG, CERT_STORE_CTRL_COMMIT, NULL);
    FreeCredentialsHandle(&ServerCred);
}

START_TEST(SchannelDistrust)
{
    HKEY UserRoot, Key = NULL;
    PCCERT_CONTEXT Certificate;
    HCERTSTORE Blocked;
    HCRYPTPROV Prov;
    WCHAR Path[64];
    LSTATUS Status;

    StringCchPrintfW(Path, ARRAYSIZE(Path), L"Software\\LiberNTDistrustTest%lu", GetCurrentProcessId());
    Status = RegCreateKeyExW(HKEY_CURRENT_USER, Path, 0, NULL, 0, KEY_ALL_ACCESS, NULL, &UserRoot, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    Status = RegCreateKeyExW(UserRoot, L"Software\\Microsoft\\SystemCertificates\\Disallowed", 0, NULL, 0,
                             KEY_ALL_ACCESS, NULL, &Key, NULL);
    ok(Status == ERROR_SUCCESS, "RegCreateKeyEx failed with %ld\n", Status);
    Blocked = CertOpenStore(CERT_STORE_PROV_REG, 0, 0, 0, Key);
    ok(Blocked != NULL, "CertOpenStore failed with %#lx\n", GetLastError());

    Certificate = CreateServerCertificate();
    if (Certificate && Blocked)
    {
        winetest_push_context("TLS 1.2");
        TestProtocol(Certificate, SP_PROT_TLS1_2_CLIENT, SP_PROT_TLS1_2_SERVER, UserRoot, Blocked);
        winetest_pop_context();
    }
    if (Certificate)
        CertFreeCertificateContext(Certificate);
    CryptAcquireContextW(&Prov, Container, Provider, PROV_RSA_AES, CRYPT_DELETEKEYSET);
    if (Blocked)
        CertCloseStore(Blocked, 0);
    RegCloseKey(Key);
    RegDeleteTreeW(UserRoot, NULL);
    RegCloseKey(UserRoot);
    RegDeleteKeyW(HKEY_CURRENT_USER, Path);
}
