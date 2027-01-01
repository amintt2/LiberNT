/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Authenticated encryption with the vectors of the GCM specification, RFC 3610 and RFC 8439
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <bcrypt.h>
#include "CngVectors.h"

typedef struct _VECTOR
{
    PCWSTR Algorithm;
    PCWSTR Mode;
    PCSTR Key;
    PCSTR Nonce;
    PCSTR Plain;
    PCSTR Aad;
    PCSTR Cipher;
    PCSTR Tag;
    ULONG BadTagSize;
} VECTOR;

static const VECTOR Gcm = { BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_GCM, GCM_KEY, GCM_NONCE, GCM_PLAIN, GCM_AAD,
                            GCM_CIPHER, GCM_TAG, 11 };
static const VECTOR Ccm = { BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_CCM, CCM_KEY, CCM_NONCE, CCM_PLAIN, CCM_AAD,
                            CCM_CIPHER, CCM_TAG, 7 };
static const VECTOR ChaCha = { BCRYPT_CHACHA20_POLY1305_ALGORITHM, NULL, CHACHA_KEY, CHACHA_NONCE, CHACHA_PLAIN,
                               CHACHA_AAD, CHACHA_CIPHER, CHACHA_TAG, 12 };

static UCHAR Nonce[32], Plain[256], Aad[64], Cipher[256], Tag[16];
static ULONG PlainSize, AadSize, TagSize;

static BCRYPT_KEY_HANDLE OpenKey(const VECTOR *Vector, BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info)
{
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;
    UCHAR Secret[32];

    Status = BCryptOpenAlgorithmProvider(&Algorithm, Vector->Algorithm, NULL, 0);
    ok(Status == STATUS_SUCCESS, "%S: open returned 0x%08lx\n", Vector->Algorithm, Status);
    if (Vector->Mode)
    {
        Status = BCryptSetProperty(Algorithm, BCRYPT_CHAINING_MODE, (PUCHAR)Vector->Mode,
                                   (ULONG)(wcslen(Vector->Mode) + 1) * sizeof(WCHAR), 0);
        ok(Status == STATUS_SUCCESS, "%S: mode returned 0x%08lx\n", Vector->Mode, Status);
    }
    Status = BCryptGenerateSymmetricKey(Algorithm, &Key, NULL, 0, Secret, FromHex(Vector->Key, Secret), 0);
    ok(Status == STATUS_SUCCESS, "%S: key returned 0x%08lx\n", Vector->Algorithm, Status);
    BCryptCloseAlgorithmProvider(Algorithm, 0);

    BCRYPT_INIT_AUTH_MODE_INFO(*Info);
    Info->pbNonce = Nonce;
    Info->cbNonce = FromHex(Vector->Nonce, Nonce);
    PlainSize = FromHex(Vector->Plain, Plain);
    FromHex(Vector->Cipher, Cipher);
    AadSize = FromHex(Vector->Aad, Aad);
    TagSize = FromHex(Vector->Tag, Tag);
    Info->pbAuthData = Aad;
    Info->cbAuthData = AadSize;
    Info->cbTag = TagSize;
    return Status == STATUS_SUCCESS ? Key : NULL;
}

static BOOL IsFilled(const UCHAR *Buffer, ULONG Size, UCHAR Value)
{
    while (Size && Buffer[Size - 1] == Value)
        Size--;
    return !Size;
}

static void Reject(BCRYPT_KEY_HANDLE Key, PCWSTR Name, PCSTR Change, BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info,
                   PUCHAR Input)
{
    UCHAR Output[256];
    NTSTATUS Status;
    ULONG Size;

    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptDecrypt(Key, Input, PlainSize, Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_AUTH_TAG_MISMATCH, "%S, changed %s: status 0x%08lx\n", Name, Change, Status);
    ok(memcmp(Output, Plain, PlainSize) != 0, "%S, changed %s: the plain text was released\n", Name, Change);
}

static void TestVector(const VECTOR *Vector)
{
    PCWSTR Name = Vector->Mode ? Vector->Mode : Vector->Algorithm;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    UCHAR Output[256], NewTag[16] = { 0 };
    BCRYPT_KEY_HANDLE Key, Copy = NULL;
    NTSTATUS Status;
    ULONG Size;

    Key = OpenKey(Vector, &Info);
    if (!Key)
    {
        skip("No key for %S\n", Name);
        return;
    }

    Info.pbTag = NewTag;
    memset(Output, 0xcc, sizeof(Output));
    Size = 0;
    Status = BCryptEncrypt(Key, Plain, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == PlainSize, "%S: status 0x%08lx, size %lu\n", Name, Status, Size);
    ok(!memcmp(Output, Cipher, PlainSize), "%S: wrong cipher text\n", Name);
    ok(!memcmp(NewTag, Tag, TagSize), "%S: wrong tag\n", Name);
    ok(Output[PlainSize] == 0xcc, "%S: wrote after the cipher text\n", Name);

    Info.pbTag = Tag;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == PlainSize, "%S: status 0x%08lx, size %lu\n", Name, Status, Size);
    ok(!memcmp(Output, Plain, PlainSize), "%S: wrong plain text\n", Name);

    /* In place: Output has the plain text now */
    Info.pbTag = NewTag;
    memset(NewTag, 0, sizeof(NewTag));
    Status = BCryptEncrypt(Key, Output, PlainSize, &Info, NULL, 0, Output, PlainSize, &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == PlainSize, "%S: in place: 0x%08lx, size %lu\n", Name, Status, Size);
    ok(!memcmp(Output, Cipher, PlainSize) && !memcmp(NewTag, Tag, TagSize), "%S: in place: wrong result\n", Name);
    Status = BCryptDecrypt(Key, Output, PlainSize, &Info, NULL, 0, Output, PlainSize, &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == PlainSize, "%S: in place: 0x%08lx, size %lu\n", Name, Status, Size);
    ok(!memcmp(Output, Plain, PlainSize), "%S: in place: wrong plain text\n", Name);
    memcpy(Output, Cipher, PlainSize);
    NewTag[0] ^= 1;
    Status = BCryptDecrypt(Key, Output, PlainSize, &Info, NULL, 0, Output, PlainSize, &Size, 0);
    ok(Status == STATUS_AUTH_TAG_MISMATCH, "%S: in place, wrong tag: 0x%08lx\n", Name, Status);
    ok(memcmp(Output, Plain, PlainSize) != 0, "%S: in place, wrong tag: the plain text was released\n", Name);
    Info.pbTag = Tag;

    Status = BCryptDuplicateKey(Key, &Copy, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "%S: duplicate returned 0x%08lx\n", Name, Status);
    if (Copy)
    {
        memset(Output, 0, sizeof(Output));
        Status = BCryptDecrypt(Copy, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Output, Plain, PlainSize), "%S: copy: 0x%08lx\n", Name, Status);
        BCryptDestroyKey(Copy);
    }

    Tag[TagSize - 1] ^= 1;
    Reject(Key, Name, "tag", &Info, Cipher);
    Tag[TagSize - 1] ^= 1;
    Cipher[0] ^= 0x80;
    Reject(Key, Name, "cipher text", &Info, Cipher);
    Cipher[0] ^= 0x80;
    Aad[0] ^= 1;
    Reject(Key, Name, "authenticated data", &Info, Cipher);
    Aad[0] ^= 1;
    Nonce[0] ^= 1;
    Reject(Key, Name, "nonce", &Info, Cipher);
    Nonce[0] ^= 1;

    Info.cbTag = Vector->BadTagSize;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: tag size %lu: 0x%08lx\n", Name, Info.cbTag, Status);
    Info.cbTag = TagSize;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, NULL, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: no mode information: 0x%08lx\n", Name, Status);
    Info.cbNonce = 0;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: empty nonce: 0x%08lx\n", Name, Status);
    Info.cbNonce = (ULONG)strlen(Vector->Nonce) / 2;
    Info.cbSize = 1;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: wrong structure size: 0x%08lx\n", Name, Status);
    Info.cbSize = sizeof(Info);
    Info.dwFlags = 0x100;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: unknown flag: 0x%08lx\n", Name, Status);
    Info.dwFlags = 0;
    Status = BCryptDecrypt(Key, Cipher, PlainSize, &Info, NULL, 0, Output, PlainSize - 1, &Size, 0);
    ok(Status == STATUS_BUFFER_TOO_SMALL && Size == PlainSize, "%S: short output: 0x%08lx, size %lu\n", Name, Status,
       Size);

    BCryptDestroyKey(Key);
}

static void TestAadOnly(const VECTOR *Vector, PCSTR ExpectedTag)
{
    PCWSTR Name = Vector->Mode ? Vector->Mode : Vector->Algorithm;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    UCHAR NewTag[16], Expected[16], Output[16], Empty = 0;
    BCRYPT_KEY_HANDLE Key;
    NTSTATUS Status;
    ULONG Size;

    Key = OpenKey(Vector, &Info);
    if (!Key)
        return;
    Info.pbTag = NewTag;
    memset(NewTag, 0xcc, sizeof(NewTag));
    Status = BCryptEncrypt(Key, NULL, 0, &Info, NULL, 0, NULL, 0, &Size, 0);
    ok(Status == STATUS_SUCCESS, "%S: no data: 0x%08lx\n", Name, Status);
    if (ExpectedTag)
    {
        FromHex(ExpectedTag, Expected);
        ok(!memcmp(NewTag, Expected, sizeof(Expected)), "%S: wrong tag for no data\n", Name);
    }
    memcpy(Expected, NewTag, sizeof(Expected));

    memset(NewTag, 0xcc, sizeof(NewTag));
    Status = BCryptEncrypt(Key, &Empty, 0, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_SUCCESS, "%S: empty data: 0x%08lx\n", Name, Status);
    ok(!memcmp(NewTag, Expected, sizeof(Expected)), "%S: no tag for empty data\n", Name);

    memcpy(NewTag, Expected, sizeof(NewTag));
    Status = BCryptDecrypt(Key, NULL, 0, &Info, NULL, 0, NULL, 0, &Size, 0);
    ok(Status == STATUS_SUCCESS, "%S: right tag: 0x%08lx\n", Name, Status);
    NewTag[0] ^= 1;
    Status = BCryptDecrypt(Key, NULL, 0, &Info, NULL, 0, NULL, 0, &Size, 0);
    ok(Status == STATUS_AUTH_TAG_MISMATCH, "%S: wrong tag without data: 0x%08lx\n", Name, Status);
    Status = BCryptDecrypt(Key, &Empty, 0, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_AUTH_TAG_MISMATCH, "%S: wrong tag with empty data: 0x%08lx\n", Name, Status);
    BCryptDestroyKey(Key);
}

static void StartChain(BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info, PUCHAR MacContext, PUCHAR ChainTag)
{
    Info->pbAuthData = Aad;
    Info->cbAuthData = AadSize;
    Info->pbMacContext = MacContext;
    Info->cbMacContext = 16;
    Info->pbTag = ChainTag;
    Info->cbTag = 16;
    Info->cbAAD = 0;
    Info->cbData = 0;
    Info->dwFlags = BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG;
}

static void TestGcmChain(void)
{
    static const ULONG Splits[] = { 0, 16, 32, 48 };
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    UCHAR MacContext[16], Iv[16], ChainTag[16], Output[256];
    BCRYPT_KEY_HANDLE Key;
    ULONG Index, Split, Size, First;
    NTSTATUS Status;

    Key = OpenKey(&Gcm, &Info);
    if (!Key)
        return;
    for (Index = 0; Index < _countof(Splits); Index++)
    {
        Split = Splits[Index];
        StartChain(&Info, MacContext, ChainTag);
        memset(Iv, 0, sizeof(Iv));
        memset(Output, 0xcc, sizeof(Output));
        memset(ChainTag, 0xcc, sizeof(ChainTag));
        Status = BCryptEncrypt(Key, Split ? Plain : NULL, Split, &Info, Iv, sizeof(Iv), Split ? Output : NULL, Split,
                               &First, 0);
        ok(Status == STATUS_SUCCESS && First == Split, "Split %lu: 0x%08lx, size %lu\n", Split, Status, First);
        ok(Info.dwFlags == (BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG | BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG),
           "Split %lu: flags 0x%lx\n", Split, Info.dwFlags);
        ok(Info.cbAAD == AadSize && Info.cbData == Split, "Split %lu: counts %lu, %lu\n", Split, Info.cbAAD,
           (ULONG)Info.cbData);
        ok(IsFilled(ChainTag, sizeof(ChainTag), 0xcc), "Split %lu: a tag was written too early\n", Split);
        Info.pbAuthData = NULL;
        Info.cbAuthData = 0;
        Status = BCryptEncrypt(Key, Plain + Split, PlainSize - Split, &Info, Iv, sizeof(Iv), NULL, 0, &Size, 0);
        ok(Status == STATUS_SUCCESS && Size == PlainSize - Split && Info.cbData == Split,
           "Split %lu: size query: 0x%08lx, size %lu, count %lu\n", Split, Status, Size, (ULONG)Info.cbData);
        Info.dwFlags &= ~BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG;
        Status = BCryptEncrypt(Key, Plain + Split, PlainSize - Split, &Info, Iv, sizeof(Iv), Output + Split,
                               PlainSize - Split, &Size, 0);
        ok(Status == STATUS_SUCCESS, "Split %lu: last call: 0x%08lx\n", Split, Status);
        ok(!memcmp(Output, Cipher, PlainSize), "Split %lu: wrong cipher text\n", Split);
        ok(!memcmp(ChainTag, Tag, sizeof(ChainTag)), "Split %lu: wrong tag\n", Split);
        ok(!(Info.dwFlags & BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG), "Split %lu: still in progress\n", Split);

        StartChain(&Info, MacContext, ChainTag);
        ChainTag[3] ^= 4;
        memset(Output, 0xcc, sizeof(Output));
        Status = BCryptDecrypt(Key, Split ? Cipher : NULL, Split, &Info, Iv, sizeof(Iv), Split ? Output : NULL, Split,
                               &First, 0);
        ok(Status == STATUS_SUCCESS, "Split %lu: decrypt: 0x%08lx\n", Split, Status);
        Info.pbAuthData = NULL;
        Info.cbAuthData = 0;
        Info.dwFlags &= ~BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG;
        Status = BCryptDecrypt(Key, Cipher + Split, PlainSize - Split, &Info, Iv, sizeof(Iv), Output + Split,
                               PlainSize - Split, &Size, 0);
        ok(Status == STATUS_AUTH_TAG_MISMATCH, "Split %lu: wrong tag at the end: 0x%08lx\n", Split, Status);
        ok(IsFilled(Output + Split, PlainSize - Split, 0), "Split %lu: the last call left plain text\n", Split);
        ok(!memcmp(Output, Plain, Split), "Split %lu: the last call changed the output of the first one\n", Split);
        ok(IsFilled(Output + PlainSize, sizeof(Output) - PlainSize, 0xcc), "Split %lu: wrote after the data\n", Split);

        StartChain(&Info, MacContext, ChainTag);
        ChainTag[3] ^= 4;
        BCryptDecrypt(Key, Split ? Cipher : NULL, Split, &Info, Iv, sizeof(Iv), Split ? Output : NULL, Split, &First,
                      0);
        Info.pbAuthData = NULL;
        Info.cbAuthData = 0;
        Info.dwFlags &= ~BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG;
        Status = BCryptDecrypt(Key, Cipher + Split, PlainSize - Split, &Info, Iv, sizeof(Iv), Output + Split,
                               PlainSize - Split, &Size, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Output, Plain, PlainSize), "Split %lu: decrypt: 0x%08lx\n", Split,
           Status);
    }

    StartChain(&Info, MacContext, ChainTag);
    Status = BCryptEncrypt(Key, Plain, 17, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    ok(Status != STATUS_SUCCESS, "A partial block inside a chain returned success\n");
    StartChain(&Info, NULL, ChainTag);
    Status = BCryptEncrypt(Key, Plain, 16, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "No MAC context: 0x%08lx\n", Status);
    StartChain(&Info, MacContext, ChainTag);
    Status = BCryptEncrypt(Key, Plain, 16, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "No IV: 0x%08lx\n", Status);
    StartChain(&Info, MacContext, ChainTag);
    Info.cbMacContext = 15;
    Status = BCryptEncrypt(Key, Plain, 16, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Short MAC context: 0x%08lx\n", Status);
    StartChain(&Info, MacContext, ChainTag);
    BCryptEncrypt(Key, Plain, 16, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    Status = BCryptEncrypt(Key, Plain, 16, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Authenticated data after the plain text: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);

    Key = OpenKey(&Ccm, &Info);
    if (!Key)
        return;
    StartChain(&Info, MacContext, ChainTag);
    Status = BCryptEncrypt(Key, Plain, 16, &Info, Iv, sizeof(Iv), Output, sizeof(Output), &Size, 0);
    ok(Status != STATUS_SUCCESS, "A CCM chain returned success\n");
    BCryptDestroyKey(Key);
}

static void TestProperties(void)
{
    BCRYPT_AUTH_TAG_LENGTHS_STRUCT Lengths = { 0 };
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_KEY_LENGTHS_STRUCT KeyLengths = { 0 };
    WCHAR Mode[64];
    NTSTATUS Status;
    ULONG Size;

    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_AES_ALGORITHM, NULL, 0);
    BCryptSetProperty(Algorithm, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CCM, sizeof(BCRYPT_CHAIN_MODE_CCM),
                      0);
    Status = BCryptGetProperty(Algorithm, BCRYPT_CHAINING_MODE, (PUCHAR)Mode, sizeof(Mode), &Size, 0);
    ok(Status == STATUS_SUCCESS && !wcscmp(Mode, BCRYPT_CHAIN_MODE_CCM), "CCM mode: 0x%08lx\n", Status);
    Status = BCryptGetProperty(Algorithm, BCRYPT_AUTH_TAG_LENGTH, (PUCHAR)&Lengths, sizeof(Lengths), &Size, 0);
    ok(Status == STATUS_SUCCESS && Lengths.dwMinLength == 4 && Lengths.dwMaxLength == 16 && Lengths.dwIncrement == 2,
       "CCM tags: 0x%08lx, %lu to %lu by %lu\n", Status, Lengths.dwMinLength, Lengths.dwMaxLength,
       Lengths.dwIncrement);
    BCryptCloseAlgorithmProvider(Algorithm, 0);

    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_CHACHA20_POLY1305_ALGORITHM, NULL, 0);
    Status = BCryptGetProperty(Algorithm, BCRYPT_AUTH_TAG_LENGTH, (PUCHAR)&Lengths, sizeof(Lengths), &Size, 0);
    ok(Status == STATUS_SUCCESS && Lengths.dwMinLength == 16 && Lengths.dwMaxLength == 16,
       "ChaCha20 tags: 0x%08lx, %lu to %lu\n", Status, Lengths.dwMinLength, Lengths.dwMaxLength);
    Status = BCryptGetProperty(Algorithm, BCRYPT_KEY_LENGTHS, (PUCHAR)&KeyLengths, sizeof(KeyLengths), &Size, 0);
    ok(Status == STATUS_SUCCESS && KeyLengths.dwMinLength == 256 && KeyLengths.dwMaxLength == 256,
       "ChaCha20 keys: 0x%08lx, %lu to %lu\n", Status, KeyLengths.dwMinLength, KeyLengths.dwMaxLength);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void TestGmacProvider(void)
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    VECTOR Gmac = Gcm;
    UCHAR NewTag[16] = { 0 }, Expected[16];
    BCRYPT_KEY_HANDLE Key;
    NTSTATUS Status;
    ULONG Size;

    Gmac.Algorithm = BCRYPT_AES_GMAC_ALGORITHM;
    Gmac.Mode = NULL;
    Key = OpenKey(&Gmac, &Info);
    if (!Key)
        return;
    Info.pbTag = NewTag;
    FromHex(GCM_AAD_ONLY_TAG, Expected);
    Status = BCryptEncrypt(Key, NULL, 0, &Info, NULL, 0, NULL, 0, &Size, 0);
    ok(Status == STATUS_SUCCESS && !memcmp(NewTag, Expected, sizeof(Expected)), "GMAC: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);
}

static void TestModeSwitch(void)
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    UCHAR Output[256], NewTag[16] = { 0 };
    BCRYPT_KEY_HANDLE Key;
    VECTOR Cbc = Gcm;
    NTSTATUS Status;
    ULONG Size;

    Cbc.Mode = BCRYPT_CHAIN_MODE_CBC;
    Key = OpenKey(&Cbc, &Info);
    if (!Key)
        return;
    Status = BCryptSetProperty(Key, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                               sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
    ok(Status == STATUS_SUCCESS, "Switch to GCM: 0x%08lx\n", Status);
    Info.pbTag = NewTag;
    Status = BCryptEncrypt(Key, Plain, PlainSize, &Info, NULL, 0, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_SUCCESS && !memcmp(Output, Cipher, PlainSize) && !memcmp(NewTag, Tag, sizeof(NewTag)),
       "GCM after a switch from CBC: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);
}

START_TEST(Aead)
{
    TestVector(&Gcm);
    TestVector(&Ccm);
    TestVector(&ChaCha);
    TestAadOnly(&Gcm, GCM_AAD_ONLY_TAG);
    TestAadOnly(&ChaCha, NULL);
    TestGcmChain();
    TestProperties();
    TestGmacProvider();
    TestModeSwitch();
}
