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
#include <shlobj.h>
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
    { "/named", DATA(NamedOcsp) },
    { "/borrowed", DATA(BorrowedOcsp) },
    { "/misnamed", DATA(MisnamedOcsp) },
    { "/swapped", DATA(SwappedOcsp) },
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
    { "OCSP, responder of the issuer, by name", DATA(NamedCert), ERROR_SUCCESS },
    { "OCSP, key of the issuer named, signed by its responder", DATA(BorrowedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, name of the issuer, signed by its responder", DATA(MisnamedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, key of a responder named, signed by the issuer", DATA(SwappedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder without the usage", DATA(NoUsageCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder without the no-check extension", DATA(UncheckedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder of another CA", DATA(StrangerCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder with a forged issuer", DATA(ForgedCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, responder after its period", DATA(ExpiredCert), CRYPT_E_REVOCATION_OFFLINE },
    { "OCSP, answer for another certificate", DATA(OtherCert), CRYPT_E_REVOCATION_OFFLINE },
};

static volatile LONG Drip;

/* A byte every 200 ms: each step is fast, the whole answer never comes. Gives up so that old code ends, too late. */
static void
Send(SOCKET Socket, const char *Data, int Size)
{
    const ULONGLONG Start = GetTickCount64();

    if (!Drip)
    {
        send(Socket, Data, Size, 0);
        return;
    }
    for (; Size && Drip && GetTickCount64() - Start < 15000; Size--, Data++)
    {
        if (send(Socket, Data, 1, 0) != 1)
            break;
        Sleep(200);
    }
}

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
    /* RFC 6960, A.1: this responder only knows POST */
    if (!Path || i == ARRAYSIZE(Answers) || (!strcmp(Answers[i].Path, "/named") && strncmp(Buffer, "POST", 4)))
    {
        send(Socket, NotFound, sizeof(NotFound) - 1, 0);
        return;
    }
    StringCbPrintfA(Buffer, sizeof(Buffer), "HTTP/1.1 200 OK\r\nContent-Length: %lu\r\nConnection: close\r\n\r\n", Answers[i].Size);
    if (Drip == 2)
        send(Socket, Buffer, (int)strlen(Buffer), 0);
    else
        Send(Socket, Buffer, (int)strlen(Buffer));
    Send(Socket, (const char *)Answers[i].Data, Answers[i].Size);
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

/* Learn, CERT_REVOCATION_PARA: dwUrlRetrievalTimeout is for the retrieval, not for each of its steps */
static void
CheckSlowServer(PCCERT_CONTEXT Issuer)
{
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, DirectCert, sizeof(DirectCert));
    LONG Mode;

    /* 1: slow from the first byte of the head, 2: only the answer is slow */
    for (Mode = 1; Mode <= 2; Mode++)
    {
        CERT_REVOCATION_PARA Para = { sizeof(Para) };
        CERT_REVOCATION_STATUS Status = { sizeof(Status) };
        ULONGLONG Time;
        BOOL Result;

        Para.pIssuerCert = Issuer;
        Para.dwUrlRetrievalTimeout = 1000;
        InterlockedExchange(&Drip, Mode);
        Time = GetTickCount64();
        Result = CertVerifyRevocation(X509_ASN_ENCODING, CERT_CONTEXT_REVOCATION_TYPE, 1, (void **)&Certificate, 0, &Para, &Status);
        Time = GetTickCount64() - Time;
        InterlockedExchange(&Drip, 0);
        ok(!Result && Status.dwError == CRYPT_E_REVOCATION_OFFLINE, "Mode %ld: result %d, error %#lx\n", Mode, Result,
           Status.dwError);
        ok(Time < 8000, "Mode %ld: 1000 ms were allowed, it took %lu\n", Mode, (DWORD)Time);
    }
    CertFreeCertificateContext(Certificate);
}

static DWORD
Verify(PCCERT_CONTEXT Certificate, PCCERT_CONTEXT Issuer, HCERTSTORE Store, DWORD Flags)
{
    CERT_REVOCATION_PARA Para = { sizeof(Para) };
    CERT_REVOCATION_STATUS Status = { sizeof(Status) };

    Para.pIssuerCert = Issuer;
    Para.hCrlStore = Store;
    Para.dwUrlRetrievalTimeout = 10000;
    if (CertVerifyRevocation(X509_ASN_ENCODING, CERT_CONTEXT_REVOCATION_TYPE, 1, (void **)&Certificate, Flags, &Para, &Status))
        return ERROR_SUCCESS;
    return Status.dwError;
}

/* Learn, CertVerifyRevocation: only OCSP with this flag, and the error for a certificate without an OCSP address */
static void
CheckOcspOnly(PCCERT_CONTEXT Issuer)
{
    static const struct
    {
        const char *Name;
        const BYTE *Data;
        DWORD Size;
        DWORD Any;
        DWORD OnlyOcsp;
        DWORD NoFailover;
    } Tests[] =
    {
        { "good OCSP answer", DATA(DirectCert), ERROR_SUCCESS, ERROR_SUCCESS, ERROR_SUCCESS },
        { "bad OCSP answer and a good CRL", DATA(BothCert), ERROR_SUCCESS, CRYPT_E_REVOCATION_OFFLINE,
          CRYPT_E_REVOCATION_OFFLINE },
        { "CRL only", DATA(GoodCert), ERROR_SUCCESS, CRYPT_E_NOT_IN_REVOCATION_DATABASE, ERROR_SUCCESS },
    };
    DWORD i, Pass, Error;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, Tests[i].Data, Tests[i].Size);

        for (Pass = 1; Pass <= 2; Pass++)
        {
            Error = Verify(Certificate, Issuer, NULL, CERT_VERIFY_REV_SERVER_OCSP_FLAG);
            ok(Error == Tests[i].OnlyOcsp, "%s, pass %lu: only OCSP: %#lx, expected %#lx\n", Tests[i].Name, Pass, Error,
               Tests[i].OnlyOcsp);
            Error = Verify(Certificate, Issuer, NULL, CERT_VERIFY_REV_NO_OCSP_FAILOVER_TO_CRL_FLAG);
            ok(Error == Tests[i].NoFailover, "%s, pass %lu: no failover: %#lx, expected %#lx\n", Tests[i].Name, Pass, Error,
               Tests[i].NoFailover);
            Error = Verify(Certificate, Issuer, NULL, 0);
            ok(Error == Tests[i].Any, "%s, pass %lu: any: %#lx, expected %#lx\n", Tests[i].Name, Pass, Error, Tests[i].Any);
        }
        CertFreeCertificateContext(Certificate);
    }
}

static PCCERT_CHAIN_CONTEXT
BuildChain(PCCERT_CONTEXT Issuer, const BYTE *Data, DWORD Size)
{
    const PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, Data, Size);
    const HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CHAIN_CONTEXT Chain = NULL;

    CertAddCertificateContextToStore(Store, Issuer, CERT_STORE_ADD_ALWAYS, NULL);
    CertGetCertificateChain(NULL, Certificate, NULL, Store, &Para, 0, NULL, &Chain);
    CertCloseStore(Store, 0);
    CertFreeCertificateContext(Certificate);
    return Chain;
}

/* Learn, CertOpenServerOcspResponse and CertGetServerOcspResponseContext */
static void
CheckServerOcsp(PCCERT_CONTEXT Issuer)
{
    static const struct
    {
        const char *Name;
        const BYTE *Data;
        DWORD Size;
        DWORD Flags;
        const BYTE *Answer;
        DWORD AnswerSize;
        DWORD OpenError;
    } Tests[] =
    {
        { "good answer", DATA(DirectCert), 0, DATA(DirectOcsp), ERROR_SUCCESS },
        { "good answer, asynchronous", DATA(DirectCert), CERT_SERVER_OCSP_RESPONSE_ASYNC_FLAG, DATA(DirectOcsp), ERROR_SUCCESS },
        { "responder of the issuer, POST only", DATA(NamedCert), 0, DATA(NamedOcsp), ERROR_SUCCESS },
        { "damaged signature", DATA(DamagedCert), 0, NULL, 0, ERROR_SUCCESS },
        { "responder of another CA", DATA(StrangerCert), 0, NULL, 0, ERROR_SUCCESS },
        { "answer after its period", DATA(OldCert), 0, NULL, 0, ERROR_SUCCESS },
        { "revoked, after its period", DATA(OldRevokedCert), 0, NULL, 0, ERROR_SUCCESS },
        { "answer for another certificate", DATA(OtherCert), 0, NULL, 0, ERROR_SUCCESS },
        { "no OCSP address", DATA(GoodCert), 0, NULL, 0, CRYPT_E_NOT_IN_REVOCATION_DATABASE },
        { "unknown flag", DATA(DirectCert), 2, NULL, 0, ERROR_INVALID_PARAMETER },
    };
    DWORD i, Try;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        const PCCERT_CHAIN_CONTEXT Chain = BuildChain(Issuer, Tests[i].Data, Tests[i].Size);
        PCCERT_SERVER_OCSP_RESPONSE_CONTEXT Context = NULL;
        HCERT_SERVER_OCSP_RESPONSE Handle;
        DWORD Error;

        if (!Chain || Chain->rgpChain[0]->cElement != 2)
        {
            ok(FALSE, "%s: no chain of two certificates\n", Tests[i].Name);
            continue;
        }
        SetLastError(0xdeadbeef);
        Handle = CertOpenServerOcspResponse(Chain, Tests[i].Flags, NULL);
        Error = GetLastError();
        CertFreeCertificateChain(Chain);
        ok(!Handle == !!Tests[i].OpenError, "%s: handle %p, error %#lx\n", Tests[i].Name, Handle, Error);
        if (!Handle)
        {
            ok(Error == Tests[i].OpenError, "%s: error %#lx, expected %#lx\n", Tests[i].Name, Error, Tests[i].OpenError);
            continue;
        }
        CertAddRefServerOcspResponse(Handle);
        CertCloseServerOcspResponse(Handle, 0);
        for (Try = 0; Try < 100; Try++)
        {
            SetLastError(0xdeadbeef);
            Context = CertGetServerOcspResponseContext(Handle, 0, NULL);
            Error = GetLastError();
            if (Context || !(Tests[i].Flags & CERT_SERVER_OCSP_RESPONSE_ASYNC_FLAG))
                break;
            Sleep(100);
        }
        ok(!Context == !Tests[i].Answer, "%s: context %p, error %#lx\n", Tests[i].Name, Context, Error);
        if (!Context)
            ok(Error == CRYPT_E_REVOCATION_OFFLINE, "%s: error %#lx\n", Tests[i].Name, Error);
        CertCloseServerOcspResponse(Handle, 0);
        if (Context)
        {
            /* The answer stays valid after its handle */
            CertAddRefServerOcspResponseContext(Context);
            CertFreeServerOcspResponseContext(Context);
            ok(Context->cbSize == sizeof(*Context), "%s: cbSize %lu\n", Tests[i].Name, Context->cbSize);
            ok(Context->cbEncodedOcspResponse == Tests[i].AnswerSize &&
               !memcmp(Context->pbEncodedOcspResponse, Tests[i].Answer, Tests[i].AnswerSize), "%s: another answer\n",
               Tests[i].Name);
            CertFreeServerOcspResponseContext(Context);
        }
    }
}

static void
AddDays(FILETIME *Time, LONG Days)
{
    ULARGE_INTEGER Value;

    Value.LowPart = Time->dwLowDateTime;
    Value.HighPart = Time->dwHighDateTime;
    Value.QuadPart += Days * 864000000000LL;
    Time->dwLowDateTime = Value.LowPart;
    Time->dwHighDateTime = Value.HighPart;
}

/* The file in which cryptnet stores "not revoked" */
static BOOL
PlantResult(REFKNOWNFOLDERID Folder, const char *Signature, const FILETIME *Until, const FILETIME *Written,
            PCCERT_CONTEXT Certificate, PCCERT_CONTEXT Issuer, PWSTR Path, DWORD Count)
{
    const DWORD SignatureSize = (DWORD)strlen(Signature) + 1;
    BYTE Input[2048], Hash[20], Content[64 + sizeof(FILETIME) + sizeof(DWORD)] = { 0 };
    DWORD Size = sizeof(Hash), Length, i;
    HANDLE File;
    PWSTR Base;
    BOOL Result;

    Length = Certificate->cbCertEncoded + sizeof(DWORD) + Issuer->cbCertEncoded;
    if (Length > sizeof(Input) || FAILED(SHGetKnownFolderPath(Folder, 0, NULL, &Base)))
        return FALSE;
    memcpy(Input, Certificate->pbCertEncoded, Certificate->cbCertEncoded);
    memcpy(Input + Certificate->cbCertEncoded, &Issuer->cbCertEncoded, sizeof(DWORD));
    memcpy(Input + Certificate->cbCertEncoded + sizeof(DWORD), Issuer->pbCertEncoded, Issuer->cbCertEncoded);
    StringCchPrintfW(Path, Count, L"%s\\Microsoft\\CryptnetUrlCache\\Content\\", Base);
    CoTaskMemFree(Base);
    SHCreateDirectoryExW(NULL, Path, NULL);
    if (!CryptHashCertificate(0, CALG_SHA1, 0, Input, Length, Hash, &Size))
        return FALSE;
    for (i = 0; i < sizeof(Hash); i++)
        StringCchPrintfW(Path + wcslen(Path), Count - wcslen(Path), L"%02x", Hash[i]);
    memcpy(Content, Signature, SignatureSize);
    memcpy(Content + SignatureSize, Until, sizeof(*Until));
    File = CreateFileW(Path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (File == INVALID_HANDLE_VALUE)
        return FALSE;
    Result = WriteFile(File, Content, SignatureSize + sizeof(*Until) + sizeof(DWORD), &Size, NULL) &&
             (!Written || SetFileTime(File, NULL, NULL, Written));
    CloseHandle(File);
    return Result;
}

static void
CheckOldResults(PCCERT_CONTEXT Issuer)
{
    static const KNOWNFOLDERID *const Folders[] = { &FOLDERID_LocalAppDataLow, &FOLDERID_LocalAppData };
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, BadCert, sizeof(BadCert));
    static const SYSTEMTIME End = { 2046, 1, 0, 1 };
    WCHAR Path[MAX_PATH];
    FILETIME Until;
    DWORD i, Error;

    SystemTimeToFileTime(&End, &Until);
    for (i = 0; i < ARRAYSIZE(Folders); i++)
    {
        ok(PlantResult(Folders[i], "Wine cached revocation", &Until, NULL, Certificate, Issuer, Path, ARRAYSIZE(Path)),
           "Folder %lu: no file, error %lu\n", i, GetLastError());
        Error = Verify(Certificate, Issuer, NULL, 0);
        ok(Error == CRYPT_E_REVOCATION_OFFLINE, "Folder %lu: an old result was used: %#lx\n", i, Error);
        DeleteFileW(Path);
    }
    CertFreeCertificateContext(Certificate);
}

/* The server says "revoked" since 1 January 2026, and the store still holds an older "good" for the same certificate */
static void
CheckStoredResults(PCCERT_CONTEXT Issuer)
{
    static const struct
    {
        const char *Name;
        LONG Expires;
        LONG Written;
        LONG Used;
        DWORD Freshness;
        DWORD Error;
    } Tests[] =
    {
        { "valid result", 10, -1, 0, 0, ERROR_SUCCESS },
        { "result after its period", -1, -10, 0, 0, CRYPT_E_REVOKED },
        { "result after its period, earlier time asked", -1, -10, -5, 0, CRYPT_E_REVOKED },
        { "result younger than asked", 10, -1, 0, 2 * 86400, ERROR_SUCCESS },
        { "result older than asked", 10, -3, 0, 2 * 86400, CRYPT_E_REVOKED },
        { "result from the future, age asked", 10, 3, 0, 2 * 86400, CRYPT_E_REVOKED },
    };
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, RevokedCert, sizeof(RevokedCert));
    WCHAR Path[MAX_PATH];
    DWORD i;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        CERT_REVOCATION_PARA Para = { sizeof(Para) };
        CERT_REVOCATION_STATUS Status = { sizeof(Status) };
        FILETIME Expires, Written, Used;
        BOOL Result;

        GetSystemTimeAsFileTime(&Used);
        Expires = Written = Used;
        AddDays(&Expires, Tests[i].Expires);
        AddDays(&Written, Tests[i].Written);
        AddDays(&Used, Tests[i].Used);
        ok(PlantResult(&FOLDERID_LocalAppData, "LiberNT verified revocation 1", &Expires, &Written, Certificate, Issuer, Path,
                       ARRAYSIZE(Path)), "%s: no file, error %lu\n", Tests[i].Name, GetLastError());
        Para.pIssuerCert = Issuer;
        Para.dwUrlRetrievalTimeout = 10000;
        Para.pftTimeToUse = &Used;
        Para.fCheckFreshnessTime = Tests[i].Freshness != 0;
        Para.dwFreshnessTime = Tests[i].Freshness;
        Result = CertVerifyRevocation(X509_ASN_ENCODING, CERT_CONTEXT_REVOCATION_TYPE, 1, (void **)&Certificate, 0, &Para, &Status);
        ok(Result == !Tests[i].Error && (Result || Status.dwError == Tests[i].Error), "%s: result %d, error %#lx, expected %#lx\n",
           Tests[i].Name, Result, Status.dwError, Tests[i].Error);
        DeleteFileW(Path);
    }
    CertFreeCertificateContext(Certificate);
}

/* RFC 5280, 4.2.1.1 and 6.3.3: the newer CRL names the certificate of the authority by issuer and serial number */
static void
CheckIntermediateCrls(void)
{
    static const struct
    {
        const BYTE *Data;
        DWORD Size;
    } Crls[] = { { DATA(CleanCrl) }, { DATA(KeyedCrl) } };
    PCCERT_CONTEXT Issuer = CertCreateCertificateContext(X509_ASN_ENCODING, IssuerCert, sizeof(IssuerCert));
    PCCERT_CONTEXT Client = CertCreateCertificateContext(X509_ASN_ENCODING, ClientCert, sizeof(ClientCert));
    DWORD Order, i, Error;

    for (Order = 0; Order < 2; Order++)
    {
        HCERTSTORE Store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, NULL);

        for (i = 0; i < 2; i++)
            ok(CertAddEncodedCRLToStore(Store, X509_ASN_ENCODING, Crls[Order ^ i].Data, Crls[Order ^ i].Size,
                                        CERT_STORE_ADD_ALWAYS, NULL), "Adding a CRL failed with %#lx\n", GetLastError());
        Error = Verify(Client, Issuer, Store, 0);
        ok(Error == CRYPT_E_REVOKED, "Order %lu: older and newer CRL of an intermediate: %#lx\n", Order, Error);
        CertCloseStore(Store, 0);
    }
    CertFreeCertificateContext(Client);
    CertFreeCertificateContext(Issuer);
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
        /* before a good answer for the same certificate is stored */
        CheckSlowServer(Issuer);
        for (i = 0; i < ARRAYSIZE(Cases); i++)
            CheckCertificate(Issuer, i);
        CheckOcspOnly(Issuer);
        CheckServerOcsp(Issuer);
        CheckOldResults(Issuer);
        CheckStoredResults(Issuer);
    }
    else
        skip("No URL retrieval (%lu); Windows 11 retrieves none without a network connection\n", GetLastError());
    CheckIntermediateCrls();
    CertFreeCertificateContext(Issuer);
    closesocket(Listener);
    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
    WSACleanup();
    FreeLibrary(Library);
}
