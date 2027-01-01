/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test the time stamp functions with tokens made by OpenSSL
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <winuser.h>
#include <winsock2.h>
#include <wincrypt.h>
#include "TimeStamp.h"

#define TOKEN (Reply + REPLY_HEADER)
#define TOKEN_SIZE (sizeof(Reply) - REPLY_HEADER)

static const CHAR Message[] = "LiberNT time stamp test";
#define MESSAGE ((const BYTE *)Message)
#define MESSAGE_SIZE (sizeof(Message) - 1)

/* what openssl ts -query -text prints for the request, the numbers with the lowest byte first */
static BYTE Nonce[] = NONCE_BYTES;
static const BYTE Imprint[32] =
{
    0x1e, 0xae, 0xf6, 0xf9, 0x23, 0x63, 0x91, 0x27, 0xd4, 0xfb, 0x82, 0xa2, 0xc5, 0x08, 0xb6, 0x7e,
    0x23, 0x28, 0xad, 0x7c, 0xb8, 0xf5, 0xa5, 0x71, 0x17, 0x3d, 0xe7, 0xf1, 0x3d, 0x9f, 0x3d, 0xd0
};

static
VOID
CheckInfo(const CRYPT_TIMESTAMP_INFO *Info)
{
    const CRYPT_TIMESTAMP_ACCURACY *Accuracy = Info->pvAccuracy;
    SYSTEMTIME Time;

    ok(Info->dwVersion == 1, "version %lu\n", Info->dwVersion);
    ok(!strcmp(Info->pszTSAPolicyId, "1.2.3.4.5"), "policy %s\n", Info->pszTSAPolicyId);
    ok(!strcmp(Info->HashAlgorithm.pszObjId, szOID_NIST_sha256), "hash %s\n", Info->HashAlgorithm.pszObjId);
    ok(Info->HashedMessage.cbData == sizeof(Imprint) &&
       !memcmp(Info->HashedMessage.pbData, Imprint, sizeof(Imprint)), "wrong hash of the message\n");
    ok(Info->SerialNumber.cbData == 2 && Info->SerialNumber.pbData[0] == 0x13 && Info->SerialNumber.pbData[1] == 0x01,
       "wrong serial number of %lu bytes\n", Info->SerialNumber.cbData);
    ok(FileTimeToSystemTime(&Info->ftTime, &Time), "no time\n");
    ok(Time.wYear == STAMP_YEAR && Time.wMonth == STAMP_MONTH && Time.wDay == STAMP_DAY && Time.wHour == STAMP_HOUR &&
       Time.wMinute == STAMP_MINUTE && Time.wSecond == STAMP_SECOND, "time %u-%u-%u %u:%u:%u\n", Time.wYear,
       Time.wMonth, Time.wDay, Time.wHour, Time.wMinute, Time.wSecond);
    ok(Accuracy != NULL, "no accuracy\n");
    if (Accuracy)
        ok(Accuracy->dwSeconds == 1 && Accuracy->dwMillis == 500 && Accuracy->dwMicros == 100, "accuracy %lu %lu %lu\n",
           Accuracy->dwSeconds, Accuracy->dwMillis, Accuracy->dwMicros);
    ok(Info->fOrdering == TRUE, "ordering %d\n", Info->fOrdering);
    ok(Info->Nonce.cbData == sizeof(Nonce) && !memcmp(Info->Nonce.pbData, Nonce, sizeof(Nonce)), "wrong nonce\n");
    ok(Info->Tsa.cbData != 0, "no name of the authority\n");
    ok(Info->cExtension == 0, "%lu extensions\n", Info->cExtension);
}

static
VOID
CheckFailure(const BYTE *Token, DWORD Size, const BYTE *Data, DWORD DataSize, DWORD Error, const char *What)
{
    PCRYPT_TIMESTAMP_CONTEXT Context = (PVOID)0x1234;
    PCCERT_CONTEXT Signer = (PVOID)0x1234;
    BOOL Ret;

    SetLastError(0xdeadbeef);
    Ret = CryptVerifyTimeStampSignature(Token, Size, Data, DataSize, NULL, &Context, &Signer, NULL);
    ok(!Ret, "%s: accepted\n", What);
    if (Error)
        ok(GetLastError() == Error, "%s: error 0x%lx\n", What, GetLastError());
    ok(Context == NULL, "%s: context %p\n", What, Context);
    ok(Signer == NULL, "%s: signer %p\n", What, Signer);
}

static
VOID
TestVerify(VOID)
{
    PCRYPT_TIMESTAMP_CONTEXT Context = NULL;
    PCCERT_CONTEXT Signer = NULL;
    HCERTSTORE Store = NULL;
    BYTE Changed[TOKEN_SIZE];
    ULONG i, Accepted = 0;
    CHAR Name[64];
    BOOL Ret;

    Ret = CryptVerifyTimeStampSignature(TOKEN, TOKEN_SIZE, MESSAGE, MESSAGE_SIZE, NULL, &Context, &Signer, &Store);
    ok(Ret, "CryptVerifyTimeStampSignature failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok(Context->cbEncoded == TOKEN_SIZE && !memcmp(Context->pbEncoded, TOKEN, TOKEN_SIZE), "wrong token\n");
        CheckInfo(Context->pTimeStamp);
        CertGetNameStringA(Signer, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, Name, sizeof(Name));
        ok(!strcmp(Name, "LiberNT test time stamping"), "signer %s\n", Name);
        CertFreeCertificateContext(Signer);
        Signer = CertEnumCertificatesInStore(Store, NULL);
        ok(Signer != NULL, "no certificate in the store\n");
        if (Signer)
            CertFreeCertificateContext(Signer);
        CertCloseStore(Store, 0);
        CryptMemFree(Context);
    }

    /* without data only the signature counts */
    Context = NULL;
    Ret = CryptVerifyTimeStampSignature(TOKEN, TOKEN_SIZE, NULL, 0, NULL, &Context, NULL, NULL);
    ok(Ret, "CryptVerifyTimeStampSignature failed with 0x%lx\n", GetLastError());
    CryptMemFree(Context);

    CheckFailure(TOKEN, TOKEN_SIZE, MESSAGE, MESSAGE_SIZE - 1, 0, "other data");
    CheckFailure(NoAttributeToken, sizeof(NoAttributeToken), MESSAGE, MESSAGE_SIZE, 0, "no signing certificate");
    CheckFailure(NoUsageToken, sizeof(NoUsageToken), MESSAGE, MESSAGE_SIZE, 0, "certificate for code signing");
    CheckFailure(Reply, sizeof(Reply), MESSAGE, MESSAGE_SIZE, 0, "a whole reply");
    CheckFailure(TOKEN, TOKEN_SIZE - 1, MESSAGE, MESSAGE_SIZE, 0, "a cut token");

    /* the last bytes are the signature: a change of any of them must be seen */
    for (i = 1; i <= 256; i += 17)
    {
        memcpy(Changed, TOKEN, TOKEN_SIZE);
        Changed[TOKEN_SIZE - i] ^= 1;
        Context = NULL;
        if (CryptVerifyTimeStampSignature(Changed, TOKEN_SIZE, MESSAGE, MESSAGE_SIZE, NULL, &Context, NULL, NULL))
        {
            Accepted++;
            CryptMemFree(Context);
        }
    }
    ok(Accepted == 0, "%lu changed signatures accepted\n", Accepted);

    /* another time in the signed content */
    memcpy(Changed, TOKEN, TOKEN_SIZE);
    for (i = 0; i + 15 < TOKEN_SIZE && memcmp(Changed + i, STAMP_TEXT, 14); i++)
        ;
    ok(i + 15 < TOKEN_SIZE, "no time in the token\n");
    if (i + 15 < TOKEN_SIZE)
    {
        Changed[i + 13] ^= 1;
        CheckFailure(Changed, TOKEN_SIZE, MESSAGE, MESSAGE_SIZE, 0, "another time");
        CheckFailure(Changed, TOKEN_SIZE, NULL, 0, 0, "another time, no data");
    }
}

static
VOID
FillRequest(CRYPT_TIMESTAMP_REQUEST *Request)
{
    static BYTE Null[] = { 0x05, 0x00 };

    memset(Request, 0, sizeof(*Request));
    Request->dwVersion = TIMESTAMP_VERSION;
    Request->HashAlgorithm.pszObjId = (LPSTR)szOID_NIST_sha256;
    Request->HashAlgorithm.Parameters.cbData = sizeof(Null);
    Request->HashAlgorithm.Parameters.pbData = Null;
    Request->HashedMessage.cbData = sizeof(Imprint);
    Request->HashedMessage.pbData = (PBYTE)Imprint;
    Request->pszTSAPolicyId = (LPSTR)"1.2.3.4.5";
    Request->Nonce.cbData = sizeof(Nonce);
    Request->Nonce.pbData = Nonce;
    Request->fCertReq = TRUE;
}

static
VOID
TestCoding(VOID)
{
    CRYPT_TIMESTAMP_RESPONSE *Response = NULL;
    CRYPT_TIMESTAMP_REQUEST Request;
    BYTE *Encoded = NULL, Buffer[sizeof(Query)];
    DWORD Size = 0;
    BOOL Ret;

    FillRequest(&Request);
    Ret = CryptEncodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_REQUEST), &Request, CRYPT_ENCODE_ALLOC_FLAG,
                              NULL, &Encoded, &Size);
    ok(Ret, "CryptEncodeObjectEx failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok(Size == sizeof(Query) && !memcmp(Encoded, Query, Size), "not the request of OpenSSL, %lu bytes\n", Size);
        LocalFree(Encoded);
    }
    Size = 0;
    Ret = CryptEncodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_REQUEST), &Request, 0, NULL, NULL, &Size);
    ok(Ret && Size == sizeof(Query), "size %lu, error 0x%lx\n", Size, GetLastError());
    Size = sizeof(Query) - 1;
    Ret = CryptEncodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_REQUEST), &Request, 0, NULL, Buffer, &Size);
    ok(!Ret && GetLastError() == ERROR_MORE_DATA && Size == sizeof(Query), "size %lu, error 0x%lx\n", Size,
       GetLastError());

    Ret = CryptDecodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_RESPONSE), Reply, sizeof(Reply),
                              CRYPT_DECODE_ALLOC_FLAG, NULL, &Response, &Size);
    ok(Ret, "CryptDecodeObjectEx failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok(Response->dwStatus == TIMESTAMP_STATUS_GRANTED, "status %lu\n", Response->dwStatus);
        ok(Response->ContentInfo.cbData == TOKEN_SIZE && !memcmp(Response->ContentInfo.pbData, TOKEN, TOKEN_SIZE),
           "wrong token of %lu bytes\n", Response->ContentInfo.cbData);
        LocalFree(Response);
    }

    Response = NULL;
    Ret = CryptDecodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_RESPONSE), Rejection, sizeof(Rejection),
                              CRYPT_DECODE_ALLOC_FLAG, NULL, &Response, &Size);
    ok(Ret, "CryptDecodeObjectEx failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok(Response->dwStatus == TIMESTAMP_STATUS_REJECTED, "status %lu\n", Response->dwStatus);
        ok(Response->cFreeText == 1 && !wcscmp(Response->rgFreeText[0], L"no"), "%lu texts\n", Response->cFreeText);
        ok(Response->FailureInfo.cbData == 1 && Response->FailureInfo.cUnusedBits == 5 &&
           Response->FailureInfo.pbData[0] == 0x20, "wrong failure\n");
        ok(Response->ContentInfo.cbData == 0, "a token of %lu bytes\n", Response->ContentInfo.cbData);
        LocalFree(Response);
    }
    Ret = CryptDecodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_RESPONSE), Reply, sizeof(Reply) - 1,
                              CRYPT_DECODE_ALLOC_FLAG, NULL, &Response, &Size);
    ok(!Ret, "a cut reply is decoded\n");
}

/* a server for one request, which must be the one of OpenSSL when Compare is set */
typedef struct _SERVER
{
    SOCKET Listener;
    const BYTE *Answer;
    DWORD AnswerSize;
    DWORD HttpStatus;
    BOOL Compare;
} SERVER;

static
DWORD
WINAPI
ServerThread(PVOID Parameter)
{
    SERVER *Server = Parameter;
    CHAR Buffer[4096], Header[256], *Body = NULL;
    DWORD Timeout = 10000;
    INT Used = 0, Count;
    SOCKET Client = accept(Server->Listener, NULL, NULL);

    if (Client == INVALID_SOCKET)
        return 0;
    setsockopt(Client, SOL_SOCKET, SO_RCVTIMEO, (PCHAR)&Timeout, sizeof(Timeout));
    while (Used < (INT)sizeof(Buffer) - 1 && (Count = recv(Client, Buffer + Used, sizeof(Buffer) - 1 - Used, 0)) > 0)
    {
        Used += Count;
        Buffer[Used] = 0;
        if (!Body && (Body = strstr(Buffer, "\r\n\r\n")))
            Body += 4;
        if (Body && Buffer + Used - Body >= (INT)sizeof(Query))
            break;
    }
    ok(Body != NULL, "no request\n");
    if (Body)
    {
        ok(!strncmp(Buffer, "POST /stamp HTTP/1.1\r\n", 22), "request %.30s\n", Buffer);
        ok(strstr(Buffer, "application/timestamp-query") != NULL, "no type of content\n");
        if (Server->Compare)
            ok(Buffer + Used - Body == sizeof(Query) && !memcmp(Body, Query, sizeof(Query)), "wrong request\n");
    }
    Count = sprintf(Header, "HTTP/1.1 %lu Answer\r\nContent-Type: application/timestamp-reply\r\n"
                    "Content-Length: %lu\r\nConnection: close\r\n\r\n", Server->HttpStatus, Server->AnswerSize);
    send(Client, Header, Count, 0);
    send(Client, (PCCH)Server->Answer, Server->AnswerSize, 0);
    shutdown(Client, SD_SEND);
    while (recv(Client, Buffer, sizeof(Buffer), 0) > 0)
        ;
    closesocket(Client);
    return 0;
}

static
BOOL
Retrieve(SERVER *Server, DWORD Flags, BYTE *RequestNonce, const BYTE *Data, DWORD DataSize,
         PCRYPT_TIMESTAMP_CONTEXT *Context, PCCERT_CONTEXT *Signer)
{
    CRYPT_TIMESTAMP_PARA Para = { "1.2.3.4.5", TRUE, { sizeof(Nonce), RequestNonce } };
    struct sockaddr_in Address = { AF_INET };
    INT Length = sizeof(Address);
    HANDLE Thread;
    WCHAR Url[64];
    DWORD Error;
    BOOL Ret;

    Server->Listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    Address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (Server->Listener == INVALID_SOCKET ||
        bind(Server->Listener, (struct sockaddr *)&Address, sizeof(Address)) || listen(Server->Listener, 1) ||
        getsockname(Server->Listener, (struct sockaddr *)&Address, &Length))
    {
        ok(FALSE, "no server socket, error %d\n", WSAGetLastError());
        return FALSE;
    }
    swprintf(Url, ARRAYSIZE(Url), L"http://127.0.0.1:%u/stamp", ntohs(Address.sin_port));
    Thread = CreateThread(NULL, 0, ServerThread, Server, 0, NULL);
    *Context = NULL;
    *Signer = NULL;
    SetLastError(0xdeadbeef);
    Ret = CryptRetrieveTimeStamp(Url, Flags, 10000, szOID_NIST_sha256, &Para, Data, DataSize, Context, Signer, NULL);
    Error = GetLastError();
    /* ends the wait of the server when no request came */
    closesocket(Server->Listener);
    ok(WaitForSingleObject(Thread, 20000) == WAIT_OBJECT_0, "the server does not end\n");
    CloseHandle(Thread);
    SetLastError(Error);
    return Ret;
}

static
VOID
TestRetrieve(VOID)
{
    SERVER Good = { INVALID_SOCKET, Reply, sizeof(Reply), 200, TRUE };
    SERVER Other = { INVALID_SOCKET, Reply, sizeof(Reply), 200, FALSE };
    SERVER Rejecting = { INVALID_SOCKET, Rejection, sizeof(Rejection), 200, TRUE };
    SERVER Failing = { INVALID_SOCKET, Reply, sizeof(Reply), 500, TRUE };
    BYTE Changed[sizeof(Reply)], OtherNonce[sizeof(Nonce)];
    SERVER Forging = { INVALID_SOCKET, Changed, sizeof(Changed), 200, TRUE };
    PCRYPT_TIMESTAMP_CONTEXT Context;
    PCCERT_CONTEXT Signer;
    WSADATA Data;
    BOOL Ret;

    ok(WSAStartup(MAKEWORD(2, 2), &Data) == 0, "WSAStartup failed\n");

    Ret = Retrieve(&Good, TIMESTAMP_VERIFY_CONTEXT_SIGNATURE, Nonce, MESSAGE, MESSAGE_SIZE, &Context, &Signer);
    ok(Ret, "CryptRetrieveTimeStamp failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        CheckInfo(Context->pTimeStamp);
        ok(Signer != NULL, "no signer\n");
        CertFreeCertificateContext(Signer);
        CryptMemFree(Context);
    }
    Ret = Retrieve(&Good, TIMESTAMP_DONT_HASH_DATA | TIMESTAMP_NO_AUTH_RETRIEVAL, Nonce, Imprint, sizeof(Imprint),
                   &Context, &Signer);
    ok(Ret, "CryptRetrieveTimeStamp failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        CertFreeCertificateContext(Signer);
        CryptMemFree(Context);
    }

    /* an old reply to another request */
    memcpy(OtherNonce, Nonce, sizeof(Nonce));
    OtherNonce[0] ^= 1;
    Ret = Retrieve(&Other, 0, OtherNonce, MESSAGE, MESSAGE_SIZE, &Context, &Signer);
    ok(!Ret && !Context && !Signer, "a reply with another nonce is accepted\n");
    Ret = Retrieve(&Other, 0, Nonce, MESSAGE, MESSAGE_SIZE - 1, &Context, &Signer);
    ok(!Ret && !Context && !Signer, "a reply for other data is accepted\n");
    Ret = Retrieve(&Rejecting, 0, Nonce, MESSAGE, MESSAGE_SIZE, &Context, &Signer);
    ok(!Ret && !Context && !Signer, "a rejection is accepted\n");
    Ret = Retrieve(&Failing, 0, Nonce, MESSAGE, MESSAGE_SIZE, &Context, &Signer);
    ok(!Ret && !Context && !Signer, "the reply of a server error is accepted\n");

    memcpy(Changed, Reply, sizeof(Reply));
    Changed[sizeof(Changed) - 1] ^= 1;
    Ret = Retrieve(&Forging, TIMESTAMP_VERIFY_CONTEXT_SIGNATURE, Nonce, MESSAGE, MESSAGE_SIZE, &Context, &Signer);
    ok(!Ret && !Context && !Signer, "a wrong signature is accepted\n");
    WSACleanup();
}

START_TEST(TimeStamp)
{
    TestCoding();
    TestVerify();
    TestRetrieve();
}
