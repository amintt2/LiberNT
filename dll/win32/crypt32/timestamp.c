/*
 * PROJECT:     LiberNT CryptoAPI
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Time stamp requests, responses and tokens of RFC 3161
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <windef.h>
#include <winbase.h>
#include <winuser.h>
#include <wincrypt.h>
#include <winhttp.h>
#include "crypt32_private.h"

#define DER_BOOLEAN 0x01
#define DER_INTEGER 0x02
#define DER_BIT_STRING 0x03
#define DER_OCTET_STRING 0x04
#define DER_OBJECT_IDENTIFIER 0x06
#define DER_UTF8_STRING 0x0c
#define DER_GENERALIZED_TIME 0x18
#define DER_SEQUENCE 0x30
#define DER_CONTEXT(n) (0x80 | (n))
#define DER_CONTEXT_CONSTRUCTED(n) (0xa0 | (n))

#define INFO_TYPE MAKEINTRESOURCEA(TIMESTAMP_INFO)
#define OID_SIGNING_CERTIFICATE "1.2.840.113549.1.9.16.2.12"
#define OID_SIGNING_CERTIFICATE_V2 "1.2.840.113549.1.9.16.2.47"

/* a response is a few kilobytes; a server cannot make the caller read more than this */
#define MAX_RESPONSE (1024 * 1024)
#define DEFAULT_TIMEOUT 15000

typedef struct _DER
{
    const BYTE *Data;
    DWORD Size;
} DER;

/* a decoded structure and everything it points to; without a base it only counts */
typedef struct _ARENA
{
    BYTE *Base;
    SIZE_T Used;
} ARENA;

static BOOL
DerRead(DER *In, BYTE Tag, DER *Content)
{
    DWORD Length, Header = 2, Count, i;

    if (In->Size < 2 || In->Data[0] != Tag)
        return FALSE;
    Length = In->Data[1];
    if (Length & 0x80)
    {
        Count = Length & 0x7f;
        if (!Count || Count > sizeof(Length) || In->Size < 2 + Count)
            return FALSE;
        for (Length = 0, i = 0; i < Count; i++)
            Length = Length << 8 | In->Data[2 + i];
        Header += Count;
    }
    if (Length > In->Size - Header)
        return FALSE;
    Content->Data = In->Data + Header;
    Content->Size = Length;
    In->Data += Header + Length;
    In->Size -= Header + Length;
    return TRUE;
}

static BOOL
DerReadDword(DER *In, BYTE Tag, DWORD *Value)
{
    DER Number;
    DWORD i;

    if (!DerRead(In, Tag, &Number) || !Number.Size || (Number.Data[0] & 0x80) || Number.Size > 5 ||
        (Number.Size == 5 && Number.Data[0]))
        return FALSE;
    for (*Value = 0, i = 0; i < Number.Size; i++)
        *Value = *Value << 8 | Number.Data[i];
    return TRUE;
}

static void *
ArenaTake(ARENA *Arena, const void *Data, SIZE_T Size)
{
    BYTE *Result = Arena->Base ? Arena->Base + Arena->Used : NULL;

    Arena->Used += (Size + 7) & ~(SIZE_T)7;
    if (Result && Data)
        memcpy(Result, Data, Size);
    return Result;
}

static void
TakeBlob(ARENA *Arena, const DER *Value, CRYPT_DATA_BLOB *Blob)
{
    Blob->cbData = Value->Size;
    Blob->pbData = Value->Size ? ArenaTake(Arena, Value->Data, Value->Size) : NULL;
}

/* CryptoAPI keeps large integers with the least significant byte first */
static void
TakeInteger(ARENA *Arena, const DER *Value, CRYPT_INTEGER_BLOB *Blob)
{
    DWORD i;

    TakeBlob(Arena, Value, Blob);
    for (i = 0; Blob->pbData && i < Value->Size; i++)
        Blob->pbData[i] = Value->Data[Value->Size - 1 - i];
}

static BOOL
TakeObjectIdentifier(ARENA *Arena, DER *In, LPSTR *Result)
{
    const BYTE *Start = In->Data;
    LPSTR *Oid = NULL;
    DWORD Size;
    DER Value;
    BOOL Ret;

    if (!DerRead(In, DER_OBJECT_IDENTIFIER, &Value))
        return FALSE;
    Ret = CryptDecodeObjectEx(X509_ASN_ENCODING, X509_OBJECT_IDENTIFIER, Start, (DWORD)(In->Data - Start),
                              CRYPT_DECODE_ALLOC_FLAG, NULL, &Oid, &Size);
    if (Ret)
        *Result = ArenaTake(Arena, *Oid, strlen(*Oid) + 1);
    LocalFree(Oid);
    return Ret;
}

static BOOL
TakeAlgorithm(ARENA *Arena, DER *In, CRYPT_ALGORITHM_IDENTIFIER *Algorithm)
{
    DER Sequence;

    if (!DerRead(In, DER_SEQUENCE, &Sequence) || !TakeObjectIdentifier(Arena, &Sequence, &Algorithm->pszObjId))
        return FALSE;
    TakeBlob(Arena, &Sequence, &Algorithm->Parameters);
    return TRUE;
}

static BOOL
TakeExtensions(ARENA *Arena, DER In, DWORD *Count, PCERT_EXTENSION *Extensions)
{
    DER Counter = In, Extension, Critical, Value;
    CERT_EXTENSION Entry;
    DWORD i;

    for (*Count = 0; Counter.Size; (*Count)++)
        if (!DerRead(&Counter, DER_SEQUENCE, &Extension))
            return FALSE;
    *Extensions = ArenaTake(Arena, NULL, *Count * sizeof(Entry));
    for (i = 0; i < *Count; i++)
    {
        memset(&Entry, 0, sizeof(Entry));
        if (!DerRead(&In, DER_SEQUENCE, &Extension) || !TakeObjectIdentifier(Arena, &Extension, &Entry.pszObjId))
            return FALSE;
        if (DerRead(&Extension, DER_BOOLEAN, &Critical))
            Entry.fCritical = Critical.Size && Critical.Data[0];
        if (!DerRead(&Extension, DER_OCTET_STRING, &Value) || Extension.Size)
            return FALSE;
        TakeBlob(Arena, &Value, &Entry.Value);
        if (*Extensions)
            (*Extensions)[i] = Entry;
    }
    return TRUE;
}

/* TSTInfo, RFC 3161 section 2.4.2 */
static BOOL
DecodeInfo(DER In, ARENA *Arena)
{
    CRYPT_TIMESTAMP_ACCURACY Accuracy = { 0 };
    CRYPT_TIMESTAMP_INFO Info = { 0 }, *Result;
    DER Sequence, Imprint, Value;
    const BYTE *Time;
    DWORD Size;

    Result = ArenaTake(Arena, NULL, sizeof(*Result));
    if (!DerRead(&In, DER_SEQUENCE, &Sequence) || In.Size ||
        !DerReadDword(&Sequence, DER_INTEGER, &Info.dwVersion) ||
        !TakeObjectIdentifier(Arena, &Sequence, &Info.pszTSAPolicyId) || !DerRead(&Sequence, DER_SEQUENCE, &Imprint) ||
        !TakeAlgorithm(Arena, &Imprint, &Info.HashAlgorithm) || !DerRead(&Imprint, DER_OCTET_STRING, &Value) ||
        Imprint.Size)
        return FALSE;
    TakeBlob(Arena, &Value, &Info.HashedMessage);
    if (!DerRead(&Sequence, DER_INTEGER, &Value) || !Value.Size)
        return FALSE;
    TakeInteger(Arena, &Value, &Info.SerialNumber);
    Time = Sequence.Data;
    Size = sizeof(Info.ftTime);
    if (!DerRead(&Sequence, DER_GENERALIZED_TIME, &Value) ||
        !CryptDecodeObjectEx(X509_ASN_ENCODING, X509_CHOICE_OF_TIME, Time, (DWORD)(Sequence.Data - Time), 0, NULL,
                             &Info.ftTime, &Size))
        return FALSE;
    if (DerRead(&Sequence, DER_SEQUENCE, &Value))
    {
        if (Value.Size && Value.Data[0] == DER_INTEGER && !DerReadDword(&Value, DER_INTEGER, &Accuracy.dwSeconds))
            return FALSE;
        if (Value.Size && Value.Data[0] == DER_CONTEXT(0) && !DerReadDword(&Value, DER_CONTEXT(0), &Accuracy.dwMillis))
            return FALSE;
        if (Value.Size && Value.Data[0] == DER_CONTEXT(1) && !DerReadDword(&Value, DER_CONTEXT(1), &Accuracy.dwMicros))
            return FALSE;
        if (Value.Size)
            return FALSE;
        Info.pvAccuracy = ArenaTake(Arena, &Accuracy, sizeof(Accuracy));
    }
    if (DerRead(&Sequence, DER_BOOLEAN, &Value))
        Info.fOrdering = Value.Size && Value.Data[0];
    if (DerRead(&Sequence, DER_INTEGER, &Value))
        TakeInteger(Arena, &Value, &Info.Nonce);
    if (DerRead(&Sequence, DER_CONTEXT_CONSTRUCTED(0), &Value))
        TakeBlob(Arena, &Value, &Info.Tsa);
    if (DerRead(&Sequence, DER_CONTEXT_CONSTRUCTED(1), &Value) &&
        !TakeExtensions(Arena, Value, &Info.cExtension, &Info.rgExtension))
        return FALSE;
    if (Sequence.Size)
        return FALSE;
    if (Result)
        *Result = Info;
    return TRUE;
}

/* TimeStampResp, RFC 3161 section 2.4.2 */
static BOOL
DecodeResponse(DER In, ARENA *Arena)
{
    CRYPT_TIMESTAMP_RESPONSE Response = { 0 }, *Result;
    DER Sequence, Status, Text, Counter, Value;
    DWORD i, Length;
    WCHAR *String;

    Result = ArenaTake(Arena, NULL, sizeof(*Result));
    if (!DerRead(&In, DER_SEQUENCE, &Sequence) || In.Size || !DerRead(&Sequence, DER_SEQUENCE, &Status) ||
        !DerReadDword(&Status, DER_INTEGER, &Response.dwStatus))
        return FALSE;
    if (DerRead(&Status, DER_SEQUENCE, &Text))
    {
        for (Counter = Text; Counter.Size; Response.cFreeText++)
            if (!DerRead(&Counter, DER_UTF8_STRING, &Value))
                return FALSE;
        Response.rgFreeText = ArenaTake(Arena, NULL, Response.cFreeText * sizeof(LPWSTR));
        for (i = 0; i < Response.cFreeText; i++)
        {
            DerRead(&Text, DER_UTF8_STRING, &Value);
            Length = Value.Size ? MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)Value.Data, Value.Size, NULL, 0) : 0;
            String = ArenaTake(Arena, NULL, (Length + 1) * sizeof(WCHAR));
            if (!String)
                continue;
            if (Length)
                MultiByteToWideChar(CP_UTF8, 0, (LPCSTR)Value.Data, Value.Size, String, Length);
            String[Length] = 0;
            Response.rgFreeText[i] = String;
        }
    }
    if (DerRead(&Status, DER_BIT_STRING, &Value))
    {
        if (!Value.Size || Value.Data[0] > 7)
            return FALSE;
        Response.FailureInfo.cUnusedBits = Value.Data[0];
        Response.FailureInfo.cbData = Value.Size - 1;
        Response.FailureInfo.pbData = Value.Size > 1 ? ArenaTake(Arena, Value.Data + 1, Value.Size - 1) : NULL;
    }
    if (Status.Size)
        return FALSE;
    Value = Sequence;
    if (Sequence.Size && (!DerRead(&Sequence, DER_SEQUENCE, &Text) || Sequence.Size))
        return FALSE;
    TakeBlob(Arena, &Value, &Response.ContentInfo);
    if (Result)
        *Result = Response;
    return TRUE;
}

BOOL WINAPI
CryptDecodeTimestamp(DWORD Encoding, LPCSTR Type, const BYTE *Data, DWORD Size, DWORD Flags,
                     PCRYPT_DECODE_PARA Parameters, void *Output, DWORD *OutputSize)
{
    BOOL (*Decode)(DER, ARENA *) = LOWORD(Type) == TIMESTAMP_INFO ? DecodeInfo : DecodeResponse;
    DER In = { Data, Size };
    ARENA Arena = { 0 };
    void *Buffer = Output;

    if (!Decode(In, &Arena) || Arena.Used > MAXLONG)
    {
        SetLastError(CRYPT_E_ASN1_CORRUPT);
        return FALSE;
    }
    if (!(Flags & CRYPT_DECODE_ALLOC_FLAG))
    {
        if (!Output || *OutputSize < Arena.Used)
        {
            *OutputSize = (DWORD)Arena.Used;
            if (Output)
                SetLastError(ERROR_MORE_DATA);
            return !Output;
        }
    }
    else
    {
        Buffer = Parameters && Parameters->pfnAlloc ? Parameters->pfnAlloc(Arena.Used) : LocalAlloc(LPTR, Arena.Used);
        if (!Buffer)
        {
            SetLastError(ERROR_OUTOFMEMORY);
            return FALSE;
        }
        *(void **)Output = Buffer;
    }
    *OutputSize = (DWORD)Arena.Used;
    memset(Buffer, 0, Arena.Used);
    Arena.Base = Buffer;
    Arena.Used = 0;
    return Decode(In, &Arena);
}

/* the element's header and content; a NULL output only counts, and the size only grows */
static void
DerWrite(BYTE *Output, DWORD *Position, BYTE Tag, const void *Data, DWORD Size)
{
    DWORD Length = 0;
    BYTE *Header = Output ? Output + *Position + 1 : NULL;

    CRYPT_EncodeLen(Size, NULL, &Length);
    if (Output)
    {
        Output[*Position] = Tag;
        CRYPT_EncodeLen(Size, Header, &Length);
        if (Data)
            memcpy(Header + Length, Data, Size);
    }
    *Position += 1 + Length + (Data ? Size : 0);
}

static void
DerWriteInteger(BYTE *Output, DWORD *Position, const CRYPT_INTEGER_BLOB *Value)
{
    DWORD Size = Value->cbData, i;
    BOOL Pad;

    while (Size > 1 && !Value->pbData[Size - 1])
        Size--;
    /* the nonce is an unsigned number here: a set top bit needs a zero in front */
    Pad = !Size || (Value->pbData[Size - 1] & 0x80);
    DerWrite(Output, Position, DER_INTEGER, NULL, Size + Pad);
    if (Output)
    {
        if (Pad)
            Output[*Position] = 0;
        for (i = 0; i < Size; i++)
            Output[*Position + Pad + i] = Value->pbData[Size - 1 - i];
    }
    *Position += Size + Pad;
}

static DWORD
WriteRequestBody(BYTE *Output, const CRYPT_TIMESTAMP_REQUEST *Request, const CRYPT_DATA_BLOB *Algorithm,
                 const CRYPT_DATA_BLOB *Policy, const CRYPT_DATA_BLOB *Extensions)
{
    static const BYTE True = 0xff;
    BYTE Version = (BYTE)Request->dwVersion;
    DWORD Position = 0, Imprint = Algorithm->cbData;

    DerWrite(Output, &Position, DER_INTEGER, &Version, 1);
    DerWrite(NULL, &Imprint, DER_OCTET_STRING, Request->HashedMessage.pbData, Request->HashedMessage.cbData);
    DerWrite(Output, &Position, DER_SEQUENCE, NULL, Imprint);
    if (Output)
        memcpy(Output + Position, Algorithm->pbData, Algorithm->cbData);
    Position += Algorithm->cbData;
    DerWrite(Output, &Position, DER_OCTET_STRING, Request->HashedMessage.pbData, Request->HashedMessage.cbData);
    if (Output && Policy->cbData)
        memcpy(Output + Position, Policy->pbData, Policy->cbData);
    Position += Policy->cbData;
    if (Request->Nonce.cbData)
        DerWriteInteger(Output, &Position, &Request->Nonce);
    if (Request->fCertReq)
        DerWrite(Output, &Position, DER_BOOLEAN, &True, 1);
    if (Extensions->cbData)
    {
        if (Output)
        {
            memcpy(Output + Position, Extensions->pbData, Extensions->cbData);
            Output[Position] = DER_CONTEXT_CONSTRUCTED(0);
        }
        Position += Extensions->cbData;
    }
    return Position;
}

/* TimeStampReq, RFC 3161 section 2.4.1 */
BOOL WINAPI
CryptEncodeTimestampRequest(DWORD Encoding, LPCSTR Type, const void *Input, DWORD Flags,
                            PCRYPT_ENCODE_PARA Parameters, BYTE *Output, DWORD *OutputSize)
{
    const CRYPT_TIMESTAMP_REQUEST *Request = Input;
    CRYPT_DATA_BLOB Algorithm = { 0 }, Policy = { 0 }, Extensions = { 0 };
    CERT_EXTENSIONS Info = { Request->cExtension, Request->rgExtension };
    DWORD Body, Total = 0;
    BYTE *Buffer = Output;
    BOOL Ret = FALSE;

    if (!Request->dwVersion || Request->dwVersion > 0x7f || Request->HashedMessage.cbData > 0xffff ||
        Request->Nonce.cbData > 0xffff)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, X509_ALGORITHM_IDENTIFIER, &Request->HashAlgorithm,
                             CRYPT_ENCODE_ALLOC_FLAG, NULL, &Algorithm.pbData, &Algorithm.cbData))
        goto Done;
    if (Request->pszTSAPolicyId &&
        !CryptEncodeObjectEx(X509_ASN_ENCODING, X509_OBJECT_IDENTIFIER, &Request->pszTSAPolicyId,
                             CRYPT_ENCODE_ALLOC_FLAG, NULL, &Policy.pbData, &Policy.cbData))
        goto Done;
    if (Request->cExtension && !CryptEncodeObjectEx(X509_ASN_ENCODING, X509_EXTENSIONS, &Info, CRYPT_ENCODE_ALLOC_FLAG,
                                                    NULL, &Extensions.pbData, &Extensions.cbData))
        goto Done;
    Body = WriteRequestBody(NULL, Request, &Algorithm, &Policy, &Extensions);
    DerWrite(NULL, &Total, DER_SEQUENCE, NULL, Body);
    if (Flags & CRYPT_ENCODE_ALLOC_FLAG)
    {
        Buffer = Parameters && Parameters->pfnAlloc ? Parameters->pfnAlloc(Total + Body) : LocalAlloc(0, Total + Body);
        if (!Buffer)
        {
            SetLastError(ERROR_OUTOFMEMORY);
            goto Done;
        }
        *(BYTE **)Output = Buffer;
    }
    else if (Output && *OutputSize < Total + Body)
    {
        *OutputSize = Total + Body;
        SetLastError(ERROR_MORE_DATA);
        goto Done;
    }
    *OutputSize = Total + Body;
    if (Buffer)
    {
        Total = 0;
        DerWrite(Buffer, &Total, DER_SEQUENCE, NULL, Body);
        WriteRequestBody(Buffer + Total, Request, &Algorithm, &Policy, &Extensions);
    }
    Ret = TRUE;
Done:
    LocalFree(Algorithm.pbData);
    LocalFree(Policy.pbData);
    LocalFree(Extensions.pbData);
    return Ret;
}

static BOOL
HashWithOid(LPCSTR Oid, const BYTE *Data, DWORD DataSize, BYTE *Hash, DWORD *HashSize)
{
    PCCRYPT_OID_INFO Info = CryptFindOIDInfo(CRYPT_OID_INFO_OID_KEY, (void *)Oid, CRYPT_HASH_ALG_OID_GROUP_ID);

    if (!Info || !Info->Algid)
    {
        SetLastError(NTE_BAD_ALGID);
        return FALSE;
    }
    return CryptHashCertificate(0, Info->Algid, 0, Data, DataSize, Hash, HashSize);
}

static void *
MessageParameter(HCRYPTMSG Message, DWORD Type, DWORD *Size)
{
    void *Data;

    *Size = 0;
    if (!CryptMsgGetParam(Message, Type, 0, NULL, Size) || !(Data = CryptMemAlloc(*Size)))
        return NULL;
    if (CryptMsgGetParam(Message, Type, 0, Data, Size))
        return Data;
    CryptMemFree(Data);
    return NULL;
}

/* the signed attribute that names the signer's certificate, RFC 2634 section 5.4 and RFC 5035 section 3 */
static BOOL
CheckSigningCertificate(HCRYPTMSG Message, PCCERT_CONTEXT Signer)
{
    CRYPT_ATTRIBUTES *Attributes;
    DWORD Size, HashSize, i;
    DER Value, Sequence, Certificates, Certificate, Algorithm, Expected;
    ARENA Arena = { 0 };
    BYTE Hash[64], Storage[512];
    BOOL Ret = FALSE, Found = FALSE;
    LPSTR Oid;

    if (!(Attributes = MessageParameter(Message, CMSG_SIGNER_AUTH_ATTR_PARAM, &Size)))
    {
        SetLastError(CRYPT_E_ATTRIBUTES_MISSING);
        return FALSE;
    }
    for (i = 0; !Found && i < Attributes->cAttr; i++)
    {
        BOOL Second = !strcmp(Attributes->rgAttr[i].pszObjId, OID_SIGNING_CERTIFICATE_V2);

        if (!Attributes->rgAttr[i].cValue ||
            (!Second && strcmp(Attributes->rgAttr[i].pszObjId, OID_SIGNING_CERTIFICATE)))
            continue;
        Found = TRUE;
        Value.Data = Attributes->rgAttr[i].rgValue[0].pbData;
        Value.Size = Attributes->rgAttr[i].rgValue[0].cbData;
        /* the first certificate of the list is the signer's */
        if (!DerRead(&Value, DER_SEQUENCE, &Sequence) || !DerRead(&Sequence, DER_SEQUENCE, &Certificates) ||
            !DerRead(&Certificates, DER_SEQUENCE, &Certificate))
            break;
        Oid = Second ? (LPSTR)szOID_NIST_sha256 : (LPSTR)szOID_OIWSEC_sha1;
        if (Second && DerRead(&Certificate, DER_SEQUENCE, &Algorithm))
        {
            Arena.Base = Storage;
            if (Algorithm.Size > 64 || !TakeObjectIdentifier(&Arena, &Algorithm, &Oid))
                break;
        }
        HashSize = sizeof(Hash);
        if (DerRead(&Certificate, DER_OCTET_STRING, &Expected) &&
            HashWithOid(Oid, Signer->pbCertEncoded, Signer->cbCertEncoded, Hash, &HashSize) &&
            Expected.Size == HashSize && !memcmp(Expected.Data, Hash, HashSize))
            Ret = TRUE;
    }
    CryptMemFree(Attributes);
    if (!Ret)
        SetLastError(Found ? NTE_BAD_SIGNATURE : CRYPT_E_ATTRIBUTES_MISSING);
    return Ret;
}

/* RFC 3161 section 2.3: the certificate must be issued for time stamping */
static BOOL
CheckTimestampUsage(PCCERT_CONTEXT Signer)
{
    CERT_ENHKEY_USAGE *Usage;
    DWORD Size = 0, i;
    BOOL Ret = FALSE;

    if (CertGetEnhancedKeyUsage(Signer, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, NULL, &Size) &&
        (Usage = CryptMemAlloc(Size)))
    {
        if (CertGetEnhancedKeyUsage(Signer, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, Usage, &Size))
            for (i = 0; i < Usage->cUsageIdentifier; i++)
                if (!strcmp(Usage->rgpszUsageIdentifier[i], szOID_PKIX_KP_TIMESTAMP_SIGNING))
                    Ret = TRUE;
        CryptMemFree(Usage);
    }
    if (!Ret)
        SetLastError(CERT_E_WRONG_USAGE);
    return Ret;
}

/* decodes a token into one block: the context, the structure it points to and the token itself */
static PCRYPT_TIMESTAMP_CONTEXT
CreateContext(HCRYPTMSG Message, const BYTE *Token, DWORD TokenSize)
{
    CRYPT_TIMESTAMP_CONTEXT *Context = NULL;
    DWORD Size, InfoSize;
    BYTE *Content = MessageParameter(Message, CMSG_CONTENT_PARAM, &Size);
    DER In = { Content, Size }, Info = { Content, Size };
    SIZE_T Header = (sizeof(*Context) + 7) & ~(SIZE_T)7;

    if (!Content)
        return NULL;
    /* the content arrives with or without its OCTET STRING header */
    if (Size && Content[0] == DER_OCTET_STRING && (!DerRead(&In, DER_OCTET_STRING, &Info) || In.Size))
        SetLastError(CRYPT_E_ASN1_CORRUPT);
    else if (CryptDecodeTimestamp(X509_ASN_ENCODING, INFO_TYPE, Info.Data, Info.Size, 0, NULL, NULL, &InfoSize) &&
             (Context = CryptMemAlloc(Header + InfoSize + TokenSize)))
    {
        Context->pTimeStamp = (CRYPT_TIMESTAMP_INFO *)((BYTE *)Context + Header);
        Context->cbEncoded = TokenSize;
        Context->pbEncoded = (BYTE *)Context->pTimeStamp + InfoSize;
        memcpy(Context->pbEncoded, Token, TokenSize);
        if (!CryptDecodeTimestamp(X509_ASN_ENCODING, INFO_TYPE, Info.Data, Info.Size, 0, NULL, Context->pTimeStamp,
                                  &InfoSize))
        {
            CryptMemFree(Context);
            Context = NULL;
        }
    }
    CryptMemFree(Content);
    return Context;
}

static HCRYPTMSG
OpenToken(const BYTE *Token, DWORD Size)
{
    HCRYPTMSG Message = CryptMsgOpenToDecode(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, 0, 0, NULL, NULL);
    DWORD Type = 0, Count = 0, Length = sizeof(DWORD);
    char *Inner = NULL;
    BOOL Ret;

    if (!Message)
        return NULL;
    Ret = CryptMsgUpdate(Message, Token, Size, TRUE) && CryptMsgGetParam(Message, CMSG_TYPE_PARAM, 0, &Type, &Length);
    if (Ret)
    {
        Length = sizeof(Count);
        Ret = Type == CMSG_SIGNED && CryptMsgGetParam(Message, CMSG_SIGNER_COUNT_PARAM, 0, &Count, &Length) &&
              Count == 1 && (Inner = MessageParameter(Message, CMSG_INNER_CONTENT_TYPE_PARAM, &Length)) &&
              !strcmp(Inner, szOID_TIMESTAMP_TOKEN);
        if (!Ret)
            SetLastError(CRYPT_E_INVALID_MSG_TYPE);
    }
    CryptMemFree(Inner);
    if (Ret)
        return Message;
    CryptMsgClose(Message);
    return NULL;
}

/* finds the signer; with Verify the signature, the usage and the certificate reference must hold as well */
static BOOL
FindSigner(HCRYPTMSG Message, HCERTSTORE Additional, BOOL Verify, PCCERT_CONTEXT *Signer)
{
    if (!CryptMsgGetAndVerifySigner(Message, Additional ? 1 : 0, Additional ? &Additional : NULL,
                                    Verify ? 0 : CMSG_SIGNER_ONLY_FLAG, Signer, NULL))
        return FALSE;
    if (!Verify || (CheckTimestampUsage(*Signer) && CheckSigningCertificate(Message, *Signer)))
        return TRUE;
    CertFreeCertificateContext(*Signer);
    *Signer = NULL;
    return FALSE;
}

/* The signature is checked here, the trust in the signer is not: that takes a chain, and is up to the caller. */
BOOL WINAPI
CryptVerifyTimeStampSignature(const BYTE *pbTSContentInfo, DWORD cbTSContentInfo, const BYTE *pbData, DWORD cbData,
                              HCERTSTORE hAdditionalStore, PCRYPT_TIMESTAMP_CONTEXT *ppTsContext,
                              PCCERT_CONTEXT *ppTsSigner, HCERTSTORE *phStore)
{
    CRYPT_TIMESTAMP_CONTEXT *Context = NULL;
    PCCERT_CONTEXT Signer = NULL;
    HCERTSTORE Store = NULL;
    HCRYPTMSG Message;
    BYTE Hash[64];
    DWORD HashSize = sizeof(Hash), Error;
    BOOL Ret = FALSE;

    if (ppTsContext)
        *ppTsContext = NULL;
    if (ppTsSigner)
        *ppTsSigner = NULL;
    if (phStore)
        *phStore = NULL;
    if (!pbTSContentInfo || !cbTSContentInfo || !ppTsContext || (!pbData && cbData))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (!(Message = OpenToken(pbTSContentInfo, cbTSContentInfo)))
        return FALSE;
    if (!(Context = CreateContext(Message, pbTSContentInfo, cbTSContentInfo)))
        goto Done;
    /* without data the caller compares the hash of the token itself */
    if (pbData)
    {
        if (!HashWithOid(Context->pTimeStamp->HashAlgorithm.pszObjId, pbData, cbData, Hash, &HashSize))
            goto Done;
        if (HashSize != Context->pTimeStamp->HashedMessage.cbData ||
            memcmp(Hash, Context->pTimeStamp->HashedMessage.pbData, HashSize))
        {
            SetLastError(CRYPT_E_HASH_VALUE);
            goto Done;
        }
    }
    if (!FindSigner(Message, hAdditionalStore, TRUE, &Signer))
        goto Done;
    if (phStore && !(Store = CertOpenStore(CERT_STORE_PROV_MSG, 0, 0, 0, Message)))
        goto Done;
    *ppTsContext = Context;
    Context = NULL;
    if (ppTsSigner)
    {
        *ppTsSigner = Signer;
        Signer = NULL;
    }
    if (phStore)
        *phStore = Store;
    Ret = TRUE;
Done:
    Error = GetLastError();
    if (Signer)
        CertFreeCertificateContext(Signer);
    CryptMemFree(Context);
    CryptMsgClose(Message);
    if (!Ret)
        SetLastError(Error);
    return Ret;
}

static BOOL
ReadReply(HINTERNET Request, DWORD Deadline, CRYPT_DATA_BLOB *Reply)
{
    DWORD Status = 0, Size = sizeof(Status), Capacity = 0;
    BYTE *Buffer;

    if (!WinHttpQueryHeaders(Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &Status, &Size,
                             NULL))
        return FALSE;
    if (Status != HTTP_STATUS_OK)
    {
        SetLastError(ERROR_WINHTTP_INVALID_SERVER_RESPONSE);
        return FALSE;
    }
    for (;;)
    {
        if (Reply->cbData == Capacity)
        {
            Capacity += 16384;
            if (Capacity > MAX_RESPONSE)
            {
                SetLastError(ERROR_FILE_TOO_LARGE);
                return FALSE;
            }
            if (!(Buffer = CryptMemRealloc(Reply->pbData, Capacity)))
                return FALSE;
            Reply->pbData = Buffer;
        }
        /* the time out covers the whole reply, not each part of it */
        if ((LONG)(GetTickCount() - Deadline) >= 0)
        {
            SetLastError(ERROR_WINHTTP_TIMEOUT);
            return FALSE;
        }
        if (!WinHttpReadData(Request, Reply->pbData + Reply->cbData, Capacity - Reply->cbData, &Size))
            return FALSE;
        if (!Size)
            return TRUE;
        Reply->cbData += Size;
    }
}

static BOOL
SendRequest(LPCWSTR Url, DWORD Flags, DWORD Timeout, const CRYPT_DATA_BLOB *Query, CRYPT_DATA_BLOB *Reply)
{
    static const WCHAR Headers[] = L"Content-Type: application/timestamp-query\r\n"
                                   L"Accept: application/timestamp-reply\r\n";
    URL_COMPONENTS Parts = { sizeof(Parts) };
    HINTERNET Session = NULL, Connection = NULL, Request = NULL;
    DWORD Length = lstrlenW(Url) + 1, Deadline, Disabled = WINHTTP_DISABLE_AUTHENTICATION, Error;
    WCHAR *Host, *Path;
    BOOL Ret = FALSE;

    if (!Timeout)
        Timeout = DEFAULT_TIMEOUT;
    Timeout = min(Timeout, MAXLONG);
    Deadline = GetTickCount() + Timeout;
    if (!(Host = CryptMemAlloc(Length * 2 * sizeof(WCHAR))))
        return FALSE;
    Path = Host + Length;
    Parts.lpszHostName = Host;
    Parts.dwHostNameLength = Length;
    Parts.lpszUrlPath = Path;
    Parts.dwUrlPathLength = Length;
    if (!WinHttpCrackUrl(Url, 0, 0, &Parts))
        goto Done;
    Session = WinHttpOpen(L"Microsoft-CryptoAPI/10.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                          WINHTTP_NO_PROXY_BYPASS, 0);
    if (!Session || !WinHttpSetTimeouts(Session, Timeout, Timeout, Timeout, Timeout))
        goto Done;
    if (!(Connection = WinHttpConnect(Session, Host, Parts.nPort, 0)))
        goto Done;
    Request = WinHttpOpenRequest(Connection, L"POST", Path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 Parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!Request)
        goto Done;
    if ((Flags & TIMESTAMP_NO_AUTH_RETRIEVAL) &&
        !WinHttpSetOption(Request, WINHTTP_OPTION_DISABLE_FEATURE, &Disabled, sizeof(Disabled)))
        goto Done;
    Ret = WinHttpSendRequest(Request, Headers, (DWORD)-1, Query->pbData, Query->cbData, Query->cbData, 0) &&
          WinHttpReceiveResponse(Request, NULL) && ReadReply(Request, Deadline, Reply);
Done:
    Error = GetLastError();
    if (Request)
        WinHttpCloseHandle(Request);
    if (Connection)
        WinHttpCloseHandle(Connection);
    if (Session)
        WinHttpCloseHandle(Session);
    CryptMemFree(Host);
    if (!Ret)
        SetLastError(Error);
    return Ret;
}

static BOOL
SameNonce(const CRYPT_INTEGER_BLOB *First, const CRYPT_INTEGER_BLOB *Second)
{
    DWORD FirstSize = First->cbData, SecondSize = Second->cbData;

    while (FirstSize && !First->pbData[FirstSize - 1])
        FirstSize--;
    while (SecondSize && !Second->pbData[SecondSize - 1])
        SecondSize--;
    return !First->cbData == !Second->cbData && FirstSize == SecondSize &&
           !memcmp(First->pbData, Second->pbData, FirstSize);
}

/* what RFC 3161 section 2.2 asks the requester to compare */
static BOOL
MatchesRequest(const CRYPT_TIMESTAMP_INFO *Info, const CRYPT_TIMESTAMP_REQUEST *Request)
{
    return !strcmp(Info->HashAlgorithm.pszObjId, Request->HashAlgorithm.pszObjId) &&
           Info->HashedMessage.cbData == Request->HashedMessage.cbData &&
           !memcmp(Info->HashedMessage.pbData, Request->HashedMessage.pbData, Info->HashedMessage.cbData) &&
           (!Request->Nonce.cbData || SameNonce(&Info->Nonce, &Request->Nonce)) &&
           (!Request->pszTSAPolicyId || !strcmp(Info->pszTSAPolicyId, Request->pszTSAPolicyId));
}

BOOL WINAPI
CryptRetrieveTimeStamp(LPCWSTR wszUrl, DWORD dwRetrievalFlags, DWORD dwTimeout, LPCSTR pszHashId,
                       const CRYPT_TIMESTAMP_PARA *pPara, const BYTE *pbData, DWORD cbData,
                       PCRYPT_TIMESTAMP_CONTEXT *ppTsContext, PCCERT_CONTEXT *ppTsSigner, HCERTSTORE *phStore)
{
    BYTE NullParameters[] = { 5, 0 }, Hash[64];
    CRYPT_TIMESTAMP_REQUEST Request = { TIMESTAMP_VERSION };
    CRYPT_TIMESTAMP_RESPONSE *Response = NULL;
    CRYPT_TIMESTAMP_CONTEXT *Context = NULL;
    CRYPT_DATA_BLOB Query = { 0 }, Reply = { 0 };
    PCCERT_CONTEXT Signer = NULL;
    HCERTSTORE Store = NULL;
    HCRYPTMSG Message = NULL;
    DWORD Size = sizeof(Hash), Error;
    BOOL Ret = FALSE;

    if (ppTsContext)
        *ppTsContext = NULL;
    if (ppTsSigner)
        *ppTsSigner = NULL;
    if (phStore)
        *phStore = NULL;
    if (!wszUrl || !pszHashId || !pbData || !ppTsContext)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (dwRetrievalFlags &
        ~(TIMESTAMP_DONT_HASH_DATA | TIMESTAMP_VERIFY_CONTEXT_SIGNATURE | TIMESTAMP_NO_AUTH_RETRIEVAL))
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    /* the hash also tells how long the caller's own hash must be */
    if (!HashWithOid(pszHashId, pbData, cbData, Hash, &Size))
        return FALSE;
    Request.HashedMessage.pbData = Hash;
    Request.HashedMessage.cbData = Size;
    if (dwRetrievalFlags & TIMESTAMP_DONT_HASH_DATA)
    {
        if (cbData != Size)
        {
            SetLastError(NTE_BAD_HASH);
            return FALSE;
        }
        Request.HashedMessage.pbData = (BYTE *)pbData;
    }
    Request.HashAlgorithm.pszObjId = (LPSTR)pszHashId;
    Request.HashAlgorithm.Parameters.cbData = sizeof(NullParameters);
    Request.HashAlgorithm.Parameters.pbData = NullParameters;
    if (pPara)
    {
        Request.pszTSAPolicyId = (LPSTR)pPara->pszTSAPolicyId;
        Request.fCertReq = pPara->fRequestCerts;
        Request.Nonce = pPara->Nonce;
        Request.cExtension = pPara->cExtension;
        Request.rgExtension = pPara->rgExtension;
    }

    if (!CryptEncodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_REQUEST), &Request, CRYPT_ENCODE_ALLOC_FLAG,
                             NULL, &Query.pbData, &Query.cbData) ||
        !SendRequest(wszUrl, dwRetrievalFlags, dwTimeout, &Query, &Reply) ||
        !CryptDecodeObjectEx(X509_ASN_ENCODING, MAKEINTRESOURCEA(TIMESTAMP_RESPONSE), Reply.pbData, Reply.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &Response, &Size))
        goto Done;
    if (Response->dwStatus > TIMESTAMP_STATUS_GRANTED_WITH_MODS || !Response->ContentInfo.cbData)
    {
        SetLastError(TRUST_E_TIME_STAMP);
        goto Done;
    }
    if (!(Message = OpenToken(Response->ContentInfo.pbData, Response->ContentInfo.cbData)) ||
        !(Context = CreateContext(Message, Response->ContentInfo.pbData, Response->ContentInfo.cbData)))
        goto Done;
    if (!MatchesRequest(Context->pTimeStamp, &Request))
    {
        SetLastError(TRUST_E_TIME_STAMP);
        goto Done;
    }
    /* without the certificates in the token there may be no signer to return */
    if (!FindSigner(Message, NULL, !!(dwRetrievalFlags & TIMESTAMP_VERIFY_CONTEXT_SIGNATURE), &Signer) &&
        (dwRetrievalFlags & TIMESTAMP_VERIFY_CONTEXT_SIGNATURE))
        goto Done;
    if (phStore && !(Store = CertOpenStore(CERT_STORE_PROV_MSG, 0, 0, 0, Message)))
        goto Done;
    *ppTsContext = Context;
    Context = NULL;
    if (ppTsSigner)
    {
        *ppTsSigner = Signer;
        Signer = NULL;
    }
    if (phStore)
        *phStore = Store;
    Ret = TRUE;
Done:
    Error = GetLastError();
    if (Signer)
        CertFreeCertificateContext(Signer);
    if (Message)
        CryptMsgClose(Message);
    CryptMemFree(Context);
    CryptMemFree(Reply.pbData);
    LocalFree(Query.pbData);
    LocalFree(Response);
    if (!Ret)
        SetLastError(Error);
    return Ret;
}
