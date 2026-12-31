/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which CRLs and OCSP answers from the network decide on a certificate
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#define CERT_REVOCATION_PARA_HAS_EXTRA_FIELDS
#include <apitest.h>
#include <winsock2.h>
#include <wincrypt.h>
#include <wininet.h>
#include <strsafe.h>
#include "RevocationCerts.h"

typedef BOOL (WINAPI *PFN_RETRIEVE_OBJECT_BY_URL)(LPCWSTR, LPCSTR, DWORD, DWORD, LPVOID *, HCRYPTASYNC, PCRYPT_CREDENTIALS, LPVOID,
                                                  PCRYPT_RETRIEVE_AUX_INFO);

#define DATA(Name) Name, sizeof(Name)

static const struct
{
    const char *Path;
    const BYTE *Data;
    DWORD Size;
} Answers[] =
{
    { "/good.crl", DATA(GoodCrl) },
    { "/bad.crl", DATA(BadCrl) },
    { "/foreign.crl", DATA(ForeignCrl) },
    { "/fake.crl", DATA(FakeCrl) },
    { "/stale.crl", DATA(StaleCrl) },
    { "/direct", DATA(DirectOcsp) },
    { "/damaged", DATA(DamagedOcsp) },
    { "/revoked", DATA(RevokedOcsp) },
    { "/oldrevoked", DATA(OldRevokedOcsp) },
    { "/old/", DATA(OldOcsp) },
    { "/future", DATA(FutureOcsp) },
    { "/endless", DATA(EndlessOcsp) },
    { "/critical", DATA(CriticalOcsp) },
    { "/delegated", DATA(DelegatedOcsp) },
    { "/nousage", DATA(NoUsageOcsp) },
    { "/unchecked", DATA(UncheckedOcsp) },
    { "/stranger", DATA(StrangerOcsp) },
    { "/forged", DATA(ForgedOcsp) },
    { "/expired", DATA(ExpiredOcsp) },
    { "/other", DATA(OtherOcsp) },
};

/* Expected values: RFC 5280 6.3.3, RFC 6960 3.2 and 4.2.2.2, RFC 5019 4; Learn, CERT_REVOCATION_STATUS */
static const struct
{
    const char *Name;
    const BYTE *Data;
    DWORD Size;
    DWORD Error;
} Cases[] =
{
    { "CRL", DATA(GoodCert), ERROR_SUCCESS },
    { "CRL that lists the certificate", DATA(ListedCert), CRYPT_E_REVOKED },
    { "CRL with a damaged signature", DATA(BadCert), CRYPT_E_REVOCATION_OFFLINE },
    { "CRL of another CA", DATA(ForeignCert), CRYPT_E_REVOCATION_OFFLINE },
    { "CRL with the name of the issuer and another key", DATA(FakeCert), CRYPT_E_REVOCATION_OFFLINE },
    { "CRL after its period", DATA(StaleCert), CRYPT_E_REVOCATION_OFFLINE },
    { "CRL after its period that lists the certificate", DATA(StaleListedCert), CRYPT_E_REVOKED },
    { "CRL at the second address", DATA(SecondCert), ERROR_SUCCESS },
    { "OCSP", DATA(DirectCert), ERROR_SUCCESS },
    { "OCSP, damaged signature", DATA(DamagedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, revoked", DATA(RevokedCert), CRYPT_E_REVOKED },
    { "OCSP, revoked, after its period", DATA(OldRevokedCert), CRYPT_E_REVOKED },
    { "OCSP, after its period", DATA(OldCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, before its period", DATA(FutureCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, no next update", DATA(EndlessCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, unknown critical extension", DATA(CriticalCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder of the issuer", DATA(DelegatedCert), ERROR_SUCCESS },
    { "OCSP, responder without the usage", DATA(NoUsageCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder without the no-check extension", DATA(UncheckedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder of another CA", DATA(StrangerCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder with a forged issuer", DATA(ForgedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder after its period", DATA(ExpiredCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, answer for another certificate", DATA(OtherCert), CRYPT_E_REVOCATION_OFFLINE },
};

static void
Answer(SOCKET Socket)
{
    static const char NotFound[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    char Buffer[4096], *Path;
    DWORD i;
    int Size = recv(Socket, Buffer, sizeof(Buffer) - 1, 0);

    if (Size <= 0)
        return;
    Buffer[Size] = 0;
    Path = strchr(Buffer, '/');
    for (i = 0; Path && i < ARRAYSIZE(Answers) && strncmp(Path, Answers[i].Path, strlen(Answers[i].Path)); i++)
        ;
    if (!Path || i == ARRAYSIZE(Answers))
    {
        send(Socket, NotFound, sizeof(NotFound) - 1, 0);
        return;
    }
    StringCbPrintfA(Buffer, sizeof(Buffer), "HTTP/1.1 200 OK\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n", Answers[i].Size);
    send(Socket, Buffer, (int)strlen(Buffer), 0);
    send(Socket, (const char *)Answers[i].Data, Answers[i].Size, 0);
}

static DWORD WINAPI
ServerThread(void *Context)
{
    SOCKET Listener = (SOCKET)Context, Socket;
    char Rest[512];

    while ((Socket = accept(Listener, NULL, NULL)) != INVALID_SOCKET)
    {
        Answer(Socket);
        shutdown(Socket, SD_SEND);
        while (recv(Socket, Rest, sizeof(Rest), 0) > 0)
            ;
        closesocket(Socket);
    }
    return 0;
}

static void
CheckCertificate(PCCERT_CONTEXT Issuer, DWORD Index)
{
    CERT_REVOCATION_PARA Para = { sizeof(Para) };
    CERT_REVOCATION_STATUS Status = { sizeof(Status) };
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, Cases[Index].Data, Cases[Index].Size);
    BOOL Result;
    DWORD Pass;

    if (!Certificate)
    {
        ok(FALSE, "%s: no certificate, error %#lx\n", Cases[Index].Name, GetLastError());
        return;
    }
    Para.pIssuerCert = Issuer;
    Para.dwUrlRetrievalTimeout = 10000;
    for (Pass = 1; Pass <= 2; Pass++)
    {
        Result = CertVerifyRevocation(X509_ASN_ENCODING, CERT_CONTEXT_REVOCATION_TYPE, 1, (void **)&Certificate, 0, &Para, &Status);
        ok(Result == !Cases[Index].Error, "%s, pass %lu: result %d\n", Cases[Index].Name, Pass, Result);
        ok(Status.dwError == Cases[Index].Error, "%s, pass %lu: error %#lx, expected %#lx\n", Cases[Index].Name, Pass,
           Status.dwError, Cases[Index].Error);
    }
    CertFreeCertificateContext(Certificate);
}

START_TEST(RevocationAnswers)
{
    struct sockaddr_in Address = { AF_INET };
    const HMODULE Library = LoadLibraryW(L"cryptnet.dll");
    const PFN_RETRIEVE_OBJECT_BY_URL Retrieve = (PFN_RETRIEVE_OBJECT_BY_URL)GetProcAddress(Library, "CryptRetrieveObjectByUrlW");
    PCCERT_CONTEXT Issuer;
    WSADATA Data;
    HANDLE Thread;
    SOCKET Listener;
    PVOID Object;
    DWORD i;

    WSAStartup(MAKEWORD(2, 2), &Data);
    Listener = socket(AF_INET, SOCK_STREAM, 0);
    Address.sin_port = htons(ANSWER_PORT);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(Listener, (struct sockaddr *)&Address, sizeof(Address)) || listen(Listener, 8))
    {
        skip("Cannot listen on 127.0.0.1 (%d)\n", WSAGetLastError());
        return;
    }
    Thread = CreateThread(NULL, 0, ServerThread, (void *)Listener, 0, NULL);
    Issuer = CertCreateCertificateContext(X509_ASN_ENCODING, RootCert, sizeof(RootCert));
    if (Retrieve && Retrieve(L"http://127.0.0.1:47833/good.crl", CONTEXT_OID_CRL, CRYPT_WIRE_ONLY_RETRIEVAL, 60000, &Object, NULL, NULL,
                             NULL, NULL))
    {
        CertFreeCRLContext(Object);
        for (i = 0; i < ARRAYSIZE(Cases); i++)
            CheckCertificate(Issuer, i);
    }
    else
        skip("No URL retrieval (%lu); Windows 11 retrieves none without a network connection\n", GetLastError());
    CertFreeCertificateContext(Issuer);
    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    WSACleanup();
    FreeLibrary(Library);
}
