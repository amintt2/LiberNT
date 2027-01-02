/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that the ASN.1 decoders stay inside short, empty and repeated values
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <ntstatus.h>
#include <wincrypt.h>

#define ALGORITHM 0x30, 0x05, 0x06, 0x03, 0x2a, 0x03, 0x04

/*
 * Self-signed P-256 CA whose key usage is a bit string without bits (03 01 00). Made with the Python package
 * cryptography: key from the SHA-256 of "usage", serial number 7, valid 2026 to 2046, deterministic signature
 */
static const BYTE UsageCert[] =
{
    0x30, 0x82, 0x01, 0x6e, 0x30, 0x82, 0x01, 0x15, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x07,
    0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30, 0x2f, 0x31, 0x16,
    0x30, 0x14, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x0d, 0x4c, 0x69, 0x62, 0x65, 0x72, 0x4e, 0x54,
    0x20, 0x54, 0x65, 0x73, 0x74, 0x73, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c,
    0x0c, 0x43, 0x6f, 0x6d, 0x70, 0x61, 0x74, 0x20, 0x55, 0x73, 0x61, 0x67, 0x65, 0x30, 0x1e, 0x17,
    0x0d, 0x32, 0x36, 0x30, 0x31, 0x30, 0x31, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x5a, 0x17, 0x0d,
    0x34, 0x36, 0x30, 0x31, 0x30, 0x31, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x5a, 0x30, 0x2f, 0x31,
    0x16, 0x30, 0x14, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x0d, 0x4c, 0x69, 0x62, 0x65, 0x72, 0x4e,
    0x54, 0x20, 0x54, 0x65, 0x73, 0x74, 0x73, 0x31, 0x15, 0x30, 0x13, 0x06, 0x03, 0x55, 0x04, 0x03,
    0x0c, 0x0c, 0x43, 0x6f, 0x6d, 0x70, 0x61, 0x74, 0x20, 0x55, 0x73, 0x61, 0x67, 0x65, 0x30, 0x59,
    0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48,
    0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0xe6, 0xf8, 0x51, 0x33, 0xf7, 0x1b, 0x6f,
    0xfc, 0xaa, 0xcd, 0x62, 0x4e, 0x85, 0x90, 0x66, 0x8f, 0x80, 0x7e, 0x98, 0xd3, 0x82, 0x84, 0xd1,
    0x44, 0x64, 0xfb, 0xb8, 0x42, 0x22, 0x2e, 0xeb, 0x14, 0x5c, 0xa2, 0x8a, 0x47, 0x8c, 0x4d, 0x0f,
    0x88, 0x48, 0x30, 0xa3, 0x5c, 0x86, 0x59, 0x27, 0x31, 0x98, 0x6f, 0x03, 0xc7, 0xa3, 0x42, 0x20,
    0x7a, 0x18, 0x16, 0x5c, 0x31, 0xf1, 0x0e, 0x62, 0x71, 0xa3, 0x22, 0x30, 0x20, 0x30, 0x0f, 0x06,
    0x03, 0x55, 0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01, 0x01, 0xff, 0x30, 0x0d,
    0x06, 0x03, 0x55, 0x1d, 0x0f, 0x01, 0x01, 0xff, 0x04, 0x03, 0x03, 0x01, 0x00, 0x30, 0x0a, 0x06,
    0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x47, 0x00, 0x30, 0x44, 0x02, 0x20,
    0x52, 0xd2, 0xd3, 0x70, 0x38, 0xcd, 0x74, 0x84, 0xe4, 0x83, 0x53, 0x15, 0xba, 0xbe, 0x65, 0x6c,
    0xac, 0xaa, 0x3e, 0x62, 0x22, 0xe4, 0xea, 0x63, 0xa3, 0x1f, 0xd5, 0x82, 0xc4, 0x53, 0xca, 0x50,
    0x02, 0x20, 0x57, 0x70, 0x98, 0x2b, 0xd0, 0x66, 0xf2, 0x14, 0xfa, 0xe2, 0x9a, 0xa8, 0x02, 0x4f,
    0x73, 0x8d, 0xe6, 0x68, 0xff, 0xdf, 0xc5, 0xe0, 0x49, 0x94, 0x15, 0xc1, 0x1a, 0x0f, 0xe4, 0xae,
    0x1d, 0x63,
};

static PBYTE GuardedPages;
static DWORD PageSize;

/* The byte after the data cannot be read */
static const BYTE *
PlaceAtEnd(const BYTE *Data, DWORD Size)
{
    memcpy(GuardedPages + PageSize - Size, Data, Size);
    return GuardedPages + PageSize - Size;
}

static BOOL
Decode(PCSTR Type, const BYTE *Data, DWORD Size, DWORD Flags, PVOID *Decoded)
{
    DWORD Length = 0;

    *Decoded = NULL;
    SetLastError(0xdeadbeef);
    return CryptDecodeObjectEx(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, Type, PlaceAtEnd(Data, Size), Size,
                               Flags | CRYPT_DECODE_ALLOC_FLAG, NULL, Decoded, &Length);
}

#define ANY_COUNT MAXDWORD

/* ITU-T X.690, 8.6.2, wants a first byte with the number of unused bits; Windows takes a string without it as empty.
   8.6.2.3 wants that number to be zero in an empty string; Windows 11 takes one with seven unused bits as well */
static void
CheckBitStrings(void)
{
    static const struct
    {
        BYTE Data[4];
        DWORD Size;
        BOOL Valid;
        DWORD Count;
        BYTE Last;
        BOOL Todo;
    } Tests[] = {
        { { 3, 0 }, 2, TRUE, 0 },
        { { 3, 0x81, 0 }, 3, TRUE, 0 },
        { { 3, 1, 0 }, 3, TRUE, 0 },
        { { 3, 2, 0, 0xff }, 4, TRUE, 1, 0xff },
        { { 3, 2, 7, 0xff }, 4, TRUE, 1, 0x80 },
        { { 3, 1, 7 }, 3, TRUE, ANY_COUNT, 0, TRUE },
        { { 3, 2, 8, 0xff }, 4, FALSE },
        { { 3, 2, 0x20, 0xff }, 4, FALSE },
    };
    static const DWORD Flags[] = { 0, CRYPT_DECODE_NOCOPY_FLAG };
    CRYPT_BIT_BLOB *Bits;
    DWORD i, j;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        for (j = 0; j < ARRAYSIZE(Flags); j++)
        {
            Ret = Decode(X509_BITS, Tests[i].Data, Tests[i].Size, Flags[j], (PVOID *)&Bits);
            todo_if(is_reactos() && Tests[i].Todo)
            ok(Ret == Tests[i].Valid, "Bit string %lu, flags %lx: returned %d, error %#lx\n", i, Flags[j], Ret,
               GetLastError());
            if (!Ret)
                ok(GetLastError() == CRYPT_E_ASN1_CORRUPT, "Bit string %lu, flags %lx: error %#lx\n", i, Flags[j],
                   GetLastError());
            if (Ret && Tests[i].Valid && Tests[i].Count != ANY_COUNT)
                ok(Bits->cbData == Tests[i].Count && (Flags[j] || !Bits->cbData || Bits->pbData[0] == Tests[i].Last),
                   "Bit string %lu, flags %lx: %lu bytes\n", i, Flags[j], Bits->cbData);
            LocalFree(Bits);
        }
    }
}

/* Windows 11 takes the same empty bit strings as the signature and the key of a certificate */
static void
CheckEmptySignature(void)
{
    static const struct
    {
        BYTE Bits[4];
        BYTE Size;
        BOOL Valid;
        BOOL Todo;
    } Tests[] = {
        { { 3, 0 }, 2, TRUE },
        { { 3, 0x81, 0 }, 3, TRUE },
        { { 3, 1, 0 }, 3, TRUE },
        { { 3, 1, 7 }, 3, TRUE, TRUE },
        { { 3, 2, 8, 0xff }, 4, FALSE },
        { { 3, 2, 0x20, 0xff }, 4, FALSE },
        { { 3, 2, 0, 0xff }, 4, TRUE },
    };
    static const DWORD Flags[] = { 0, CRYPT_DECODE_NOCOPY_FLAG, CRYPT_DECODE_NO_SIGNATURE_BYTE_REVERSAL_FLAG };
    BYTE Signed[] = { 0x30, 0, 0x30, 0x00, ALGORITHM, 0, 0, 0, 0 };
    BYTE Key[] = { 0x30, 0, ALGORITHM, 0, 0, 0, 0 };
    PVOID Decoded;
    DWORD i, j;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Signed[1] = sizeof(Signed) - 6 + Tests[i].Size;
        memcpy(Signed + sizeof(Signed) - 4, Tests[i].Bits, 4);
        Key[1] = sizeof(Key) - 6 + Tests[i].Size;
        memcpy(Key + sizeof(Key) - 4, Tests[i].Bits, 4);
        for (j = 0; j < ARRAYSIZE(Flags); j++)
        {
            Ret = Decode(X509_CERT, Signed, sizeof(Signed) - 4 + Tests[i].Size, Flags[j], &Decoded);
            todo_if(is_reactos() && Tests[i].Todo)
            ok(Ret == Tests[i].Valid && (Ret || GetLastError() == CRYPT_E_ASN1_CORRUPT),
               "Signature %lu, flags %lx: returned %d, error %#lx\n", i, Flags[j], Ret, GetLastError());
            LocalFree(Decoded);
            Ret = Decode(X509_PUBLIC_KEY_INFO, Key, sizeof(Key) - 4 + Tests[i].Size, Flags[j], &Decoded);
            todo_if(is_reactos() && Tests[i].Todo)
            ok(Ret == Tests[i].Valid && (Ret || GetLastError() == CRYPT_E_ASN1_CORRUPT),
               "Key %lu, flags %lx: returned %d, error %#lx\n", i, Flags[j], Ret, GetLastError());
            LocalFree(Decoded);
        }
    }
}

/* UsageCert with an empty signature (03 01 00) is a certificate, but nobody signed it */
static void
CheckUnsignedCertificate(void)
{
    enum { SignatureSize = 2 + 0x47, Size = sizeof(UsageCert) - SignatureSize + 3 };
    PCCERT_CONTEXT Signed = CertCreateCertificateContext(X509_ASN_ENCODING, UsageCert, sizeof(UsageCert)), Unsigned;
    BYTE Data[Size];
    BOOL Ret;

    memcpy(Data, UsageCert, Size);
    Data[2] = (BYTE)((Size - 4) >> 8);
    Data[3] = (BYTE)(Size - 4);
    Data[Size - 3] = 3;
    Data[Size - 2] = 1;
    Data[Size - 1] = 0;
    Unsigned = CertCreateCertificateContext(X509_ASN_ENCODING, Data, Size);
    ok(Signed && Unsigned, "No certificate, error %#lx\n", GetLastError());
    if (Signed && Unsigned)
    {
        Ret = CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT,
                                                (PVOID)Signed, CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (PVOID)Signed, 0, NULL);
        ok(Ret, "The signature is wrong, error %#lx\n", GetLastError());
        Ret = CryptVerifyCertificateSignatureEx(0, X509_ASN_ENCODING, CRYPT_VERIFY_CERT_SIGN_SUBJECT_CERT,
                                                (PVOID)Unsigned, CRYPT_VERIFY_CERT_SIGN_ISSUER_CERT, (PVOID)Signed, 0, NULL);
        ok(!Ret, "An empty signature is right\n");
    }
    CertFreeCertificateContext(Signed);
    CertFreeCertificateContext(Unsigned);
}

static void
CheckEmptyKeyUsage(void)
{
    PCCERT_CONTEXT Certificate = CertCreateCertificateContext(X509_ASN_ENCODING, UsageCert, sizeof(UsageCert));
    CERT_CHAIN_PARA Para = { sizeof(Para) };
    PCCERT_CHAIN_CONTEXT Chain = NULL;
    BOOL Ret;

    ok(Certificate != NULL, "No certificate, error %#lx\n", GetLastError());
    Ret = CertGetCertificateChain(NULL, Certificate, NULL, NULL, &Para, CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL, NULL,
                                  &Chain);
    ok(Ret && Chain, "CertGetCertificateChain failed with %#lx\n", GetLastError());
    if (Chain)
    {
        ok(Chain->TrustStatus.dwErrorStatus & CERT_TRUST_IS_UNTRUSTED_ROOT, "Status %#lx\n",
           Chain->TrustStatus.dwErrorStatus);
        CertFreeCertificateChain(Chain);
    }
    CertFreeCertificateContext(Certificate);
}

/* Values that end before their content; only the failure is documented */
static void
CheckShortValues(void)
{
    static const struct
    {
        PCSTR Name;
        PCSTR Type;
        BYTE Data[16];
        DWORD Size;
    } Tests[] = {
        { "generalized time", X509_CHOICE_OF_TIME, { 0x18, 0x0f, '2' }, 3 },
        { "UTC time", X509_CHOICE_OF_TIME, { 0x17, 0x0d, '2', '6' }, 4 },
        { "enumerated", X509_ENUMERATED, { 0x0a, 0x04, 0x01 }, 3 },
        { "content of a message", PKCS_CONTENT_INFO, { 0x30, 0x07, 0x06, 0x03, 0x2a, 0x03, 0x04, 0xa0, 0x80 }, 9 },
    };
    PVOID Decoded;
    DWORD i;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Ret = Decode(Tests[i].Type, Tests[i].Data, Tests[i].Size, 0, &Decoded);
        ok(!Ret, "%s: returned %d\n", Tests[i].Name, Ret);
        if (!Ret)
            ok(GetLastError() != ERROR_NOACCESS && GetLastError() != STATUS_ACCESS_VIOLATION, "%s: read past the end\n",
               Tests[i].Name);
        LocalFree(Decoded);
    }
}

typedef enum
{
    Good,
    Revoked,
    RevokedWithReason,
    RevokedEmpty,
} ENTRY_STATUS;

#define TIME(Year) 0x18, 0x0f, '2', '0', '0' + (Year) / 10, '0' + (Year) % 10, '0', '1', '0', '1', \
                   '0', '0', '0', '0', '0', '0', 'Z'

static PBYTE
AddBytes(PBYTE Next, const BYTE *Data, DWORD Size)
{
    memcpy(Next, Data, Size);
    return Next + Size;
}

/* RFC 6960, 4.2.1: SingleResponse; the hashes and the serial number repeat Value */
static PBYTE
AddEntry(PBYTE Next, BYTE Value, ENTRY_STATUS Status)
{
    static const struct
    {
        BYTE Data[24];
        DWORD Size;
    } States[] = {
        { { 0x80, 0 }, 2 },
        { { 0xa1, 0x11, TIME(26) }, 19 },
        { { 0xa1, 0x16, TIME(26), 0xa0, 0x03, 0x0a, 0x01, 0x01 }, 24 },
        { { 0xa1, 0 }, 2 },
    };
    const BYTE Id[] = { 0x30, 0x15, ALGORITHM, 0x04, 0x03, Value, Value, Value,
                        0x04, 0x03, Value, Value, Value, 0x02, 0x02, Value, Value };
    static const BYTE Dates[] = { TIME(26), 0xa0, 0x11, TIME(46) };

    *Next++ = 0x30;
    *Next++ = (BYTE)(sizeof(Id) + States[Status].Size + sizeof(Dates));
    Next = AddBytes(Next, Id, sizeof(Id));
    Next = AddBytes(Next, States[Status].Data, States[Status].Size);
    return AddBytes(Next, Dates, sizeof(Dates));
}

static BOOL
IsRepeated(const CRYPT_DATA_BLOB *Blob, DWORD Size, BYTE Value)
{
    DWORD i;

    for (i = 0; i < Blob->cbData && Blob->pbData[i] == Value; i++)
        ;
    return Blob->cbData == Size && i == Size;
}

static void
CheckOcspEntries(void)
{
    static const struct
    {
        DWORD Count;
        ENTRY_STATUS Status[3];
    } Tests[] = {
        { 1, { Good } },
        { 1, { Revoked } },
        { 1, { RevokedWithReason } },
        { 2, { Good, Good } },
        { 2, { Revoked, Good } },
        { 2, { Good, Revoked } },
        { 2, { RevokedWithReason, Good } },
        { 3, { Good, Revoked, Good } },
        { 3, { Revoked, Good, RevokedWithReason } },
        { 1, { RevokedEmpty } },
        { 2, { RevokedEmpty, Good } },
    };
    static const BYTE Head[] = { 0xa2, 0x05, 0x04, 0x03, 0xaa, 0xbb, 0xcc, TIME(26), 0x30, 0x82, 0, 0 };
    OCSP_BASIC_RESPONSE_INFO *Info;
    BYTE Data[512], *Next;
    DWORD i, j, Size;
    BOOL Ret, Valid;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Next = AddBytes(Data + 4, Head, sizeof(Head));
        Valid = TRUE;
        for (j = 0; j < Tests[i].Count; j++)
        {
            Next = AddEntry(Next, (BYTE)(0x11 * (j + 1)), Tests[i].Status[j]);
            Valid = Valid && Tests[i].Status[j] != RevokedEmpty;
        }
        Size = (DWORD)(Next - Data) - 4;
        Data[0] = 0x30;
        Data[1] = 0x82;
        Data[2] = (BYTE)(Size >> 8);
        Data[3] = (BYTE)Size;
        Size -= sizeof(Head);
        Data[4 + sizeof(Head) - 2] = (BYTE)(Size >> 8);
        Data[4 + sizeof(Head) - 1] = (BYTE)Size;

        Ret = Decode(OCSP_BASIC_RESPONSE, Data, (DWORD)(Next - Data), 0, (PVOID *)&Info);
        ok(Ret == Valid, "Answer %lu: returned %d, error %#lx\n", i, Ret, GetLastError());
        if (!Ret)
            continue;
        ok(Info->cResponseEntry == Tests[i].Count, "Answer %lu: %lu entries\n", i, Info->cResponseEntry);
        for (j = 0; j < Info->cResponseEntry && j < Tests[i].Count; j++)
        {
            const OCSP_BASIC_RESPONSE_ENTRY *Entry = &Info->rgResponseEntry[j];
            const OCSP_CERT_ID *Id = &Entry->CertId;
            const BYTE Value = (BYTE)(0x11 * (j + 1));

            ok(Id->HashAlgorithm.pszObjId && !strcmp(Id->HashAlgorithm.pszObjId, "1.2.3.4"),
               "Answer %lu, entry %lu: wrong algorithm\n", i, j);
            ok(IsRepeated(&Id->IssuerNameHash, 3, Value), "Answer %lu, entry %lu: wrong name hash\n", i, j);
            ok(IsRepeated(&Id->IssuerKeyHash, 3, Value), "Answer %lu, entry %lu: wrong key hash\n", i, j);
            ok(IsRepeated(&Id->SerialNumber, 2, Value), "Answer %lu, entry %lu: wrong serial number\n", i, j);
            ok(Entry->dwCertStatus ==
                   (Tests[i].Status[j] ? OCSP_BASIC_REVOKED_CERT_STATUS : OCSP_BASIC_GOOD_CERT_STATUS),
               "Answer %lu, entry %lu: status %lu\n", i, j, Entry->dwCertStatus);
            ok(!Entry->pRevokedInfo == !Tests[i].Status[j], "Answer %lu, entry %lu: revoked %p\n", i, j,
               Entry->pRevokedInfo);
            if (Entry->pRevokedInfo && Tests[i].Status[j])
            {
                ok(Entry->pRevokedInfo->RevocationDate.dwHighDateTime == Entry->ThisUpdate.dwHighDateTime,
                   "Answer %lu, entry %lu: wrong date\n", i, j);
                ok(Entry->pRevokedInfo->dwCrlReasonCode ==
                       (Tests[i].Status[j] == RevokedWithReason ? CRL_REASON_KEY_COMPROMISE : 0),
                   "Answer %lu, entry %lu: reason %lu\n", i, j, Entry->pRevokedInfo->dwCrlReasonCode);
            }
        }
        LocalFree(Info);
    }
}

START_TEST(MalformedValues)
{
    SYSTEM_INFO System;
    DWORD Old;

    GetSystemInfo(&System);
    PageSize = System.dwPageSize;
    GuardedPages = VirtualAlloc(NULL, 2 * PageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!GuardedPages || !VirtualProtect(GuardedPages + PageSize, PageSize, PAGE_NOACCESS, &Old))
    {
        skip("No guarded page, error %lu\n", GetLastError());
        return;
    }
    CheckShortValues();
    CheckOcspEntries();
    CheckEmptyKeyUsage();
    CheckBitStrings();
    CheckEmptySignature();
    CheckUnsignedCertificate();
    VirtualFree(GuardedPages, 0, MEM_RELEASE);
}
