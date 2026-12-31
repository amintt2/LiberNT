/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the SASL functions of secur32
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#define SECURITY_WIN32
#include <security.h>

static
VOID
TestProfiles(VOID)
{
    /* RFC 2743 section 3.1: the first bytes of a token of SPNEGO, of Kerberos and of another mechanism */
    BYTE Spnego[] = { 0x60, 0x08, 0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x02 };
    BYTE Other[] = { 0x60, 0x08, 0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x7f };
    BYTE LongLength[] = { 0x60, 0xff, 0x06, 0x06, 0x2b, 0x06, 0x01, 0x05, 0x05, 0x02 };
    SecBuffer Buffer = { sizeof(Spnego), SECBUFFER_TOKEN, Spnego };
    SecBufferDesc Input = { SECBUFFER_VERSION, 1, &Buffer };
    PSecPkgInfoW Info = NULL;
    PSecPkgInfoA InfoA = NULL;
    LPWSTR List = NULL, Name;
    LPSTR ListA = NULL;
    ULONG Count = 0, CountA = 0, Seen = 0;
    BOOL Found = FALSE;
    SECURITY_STATUS Status;

    Status = SaslEnumerateProfilesW(&List, &Count);
    ok(Status == SEC_E_OK && List, "SaslEnumerateProfilesW returned 0x%lx\n", Status);
    for (Name = List; Name && *Name; Name += wcslen(Name) + 1, Seen++)
        if (!wcscmp(Name, L"GSS-SPNEGO"))
            Found = TRUE;
    ok(Found && Seen == Count, "found %d, %lu names, count %lu\n", Found, Seen, Count);
    FreeContextBuffer(List);
    Status = SaslEnumerateProfilesA(&ListA, &CountA);
    ok(Status == SEC_E_OK && CountA == Count, "SaslEnumerateProfilesA returned 0x%lx, count %lu\n", Status, CountA);
    FreeContextBuffer(ListA);

    Status = SaslGetProfilePackageW((LPWSTR)L"GSS-SPNEGO", &Info);
    ok(Status == SEC_E_OK, "SaslGetProfilePackageW returned 0x%lx\n", Status);
    if (Status == SEC_E_OK)
    {
        ok(!wcscmp(Info->Name, L"Negotiate"), "package %ls\n", Info->Name);
        FreeContextBuffer(Info);
    }
    Status = SaslGetProfilePackageA((LPSTR)"GSS-SPNEGO", &InfoA);
    ok(Status == SEC_E_OK, "SaslGetProfilePackageA returned 0x%lx\n", Status);
    if (Status == SEC_E_OK)
    {
        ok(!strcmp(InfoA->Name, "Negotiate"), "package %s\n", InfoA->Name);
        FreeContextBuffer(InfoA);
    }
    Status = SaslGetProfilePackageW((LPWSTR)L"NO-SUCH-PROFILE", &Info);
    ok(Status == SEC_E_SECPKG_NOT_FOUND, "SaslGetProfilePackageW returned 0x%lx\n", Status);

    Status = SaslIdentifyPackageW(&Input, &Info);
    ok(Status == SEC_E_OK, "SaslIdentifyPackageW returned 0x%lx\n", Status);
    if (Status == SEC_E_OK)
    {
        ok(!wcscmp(Info->Name, L"Negotiate"), "package %ls\n", Info->Name);
        FreeContextBuffer(Info);
    }
    Buffer.pvBuffer = Other;
    ok(SaslIdentifyPackageW(&Input, &Info) != SEC_E_OK, "an unknown mechanism is identified\n");
    Buffer.pvBuffer = LongLength;
    ok(SaslIdentifyPackageW(&Input, &Info) != SEC_E_OK, "a wrong length is accepted\n");
    Buffer.pvBuffer = Spnego;
    Buffer.cbBuffer = 1;
    ok(SaslIdentifyPackageW(&Input, &Info) != SEC_E_OK, "one byte is identified\n");
}

static
VOID
TestContexts(VOID)
{
    CredHandle Client, Server;
    CtxtHandle ClientContext, ServerContext;
    BYTE ClientToken[4096], ServerToken[4096];
    SecBuffer Out = { sizeof(ClientToken), SECBUFFER_TOKEN, ClientToken };
    SecBuffer In = { 0, SECBUFFER_TOKEN, ServerToken };
    SecBufferDesc OutDesc = { SECBUFFER_VERSION, 1, &Out }, InDesc = { SECBUFFER_VERSION, 1, &In };
    BOOL HaveClient = FALSE, HaveServer = FALSE;
    SECURITY_STATUS Status, ServerStatus = SEC_I_CONTINUE_NEEDED;
    TimeStamp Expiry;
    ULONG Attributes, Round;

    Status = AcquireCredentialsHandleW(NULL, (LPWSTR)L"Negotiate", SECPKG_CRED_OUTBOUND, NULL, NULL, NULL, NULL,
                                       &Client, &Expiry);
    ok(Status == SEC_E_OK, "AcquireCredentialsHandleW returned 0x%lx\n", Status);
    if (Status != SEC_E_OK)
        return;
    Status = AcquireCredentialsHandleW(NULL, (LPWSTR)L"Negotiate", SECPKG_CRED_INBOUND, NULL, NULL, NULL, NULL, &Server,
                                       &Expiry);
    ok(Status == SEC_E_OK, "AcquireCredentialsHandleW returned 0x%lx\n", Status);
    if (Status != SEC_E_OK)
    {
        FreeCredentialsHandle(&Client);
        return;
    }

    for (Round = 0; Round < 5; Round++)
    {
        Out.cbBuffer = sizeof(ClientToken);
        Out.pvBuffer = ClientToken;
        In.pvBuffer = ServerToken;
        Status = SaslInitializeSecurityContextW(&Client, HaveClient ? &ClientContext : NULL, NULL,
                                                ISC_REQ_CONNECTION, 0, SECURITY_NETWORK_DREP,
                                                HaveClient ? &InDesc : NULL, 0, &ClientContext, &OutDesc, &Attributes,
                                                &Expiry);
        ok(Status == SEC_E_OK || Status == SEC_I_CONTINUE_NEEDED, "round %lu: client 0x%lx\n", Round, Status);
        if (Status != SEC_E_OK && Status != SEC_I_CONTINUE_NEEDED)
            break;
        HaveClient = TRUE;
        if (ServerStatus == SEC_E_OK)
            break;
        In.cbBuffer = Out.cbBuffer;
        In.pvBuffer = ClientToken;
        Out.cbBuffer = sizeof(ServerToken);
        Out.pvBuffer = ServerToken;
        ServerStatus = SaslAcceptSecurityContext(&Server, HaveServer ? &ServerContext : NULL, &InDesc,
                                                 ASC_REQ_CONNECTION, SECURITY_NETWORK_DREP, &ServerContext, &OutDesc,
                                                 &Attributes, &Expiry);
        ok(ServerStatus == SEC_E_OK || ServerStatus == SEC_I_CONTINUE_NEEDED, "round %lu: server 0x%lx\n", Round,
           ServerStatus);
        if (ServerStatus != SEC_E_OK && ServerStatus != SEC_I_CONTINUE_NEEDED)
            break;
        HaveServer = TRUE;
        In.cbBuffer = Out.cbBuffer;
        if (Status == SEC_E_OK && ServerStatus == SEC_E_OK)
            break;
    }
    ok(Status == SEC_E_OK && ServerStatus == SEC_E_OK, "client 0x%lx, server 0x%lx\n", Status, ServerStatus);
    if (HaveClient)
        DeleteSecurityContext(&ClientContext);
    if (HaveServer)
        DeleteSecurityContext(&ServerContext);
    FreeCredentialsHandle(&Client);
    FreeCredentialsHandle(&Server);
}

START_TEST(Sasl)
{
    TestProfiles();
    TestContexts();
}
