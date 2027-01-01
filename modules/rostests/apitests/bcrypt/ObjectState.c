/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Object buffers, the life of every kind of symmetric key and the state of a finished hash
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <ntstatus.h>
#include <bcrypt.h>

static UCHAR Secret[2048], Object[4096];

typedef NTSTATUS (*CREATE)(BCRYPT_HANDLE Source, BCRYPT_HANDLE *Result, PUCHAR Buffer, ULONG Size, ULONG KeySize);

static NTSTATUS CreateHash(BCRYPT_HANDLE Source, BCRYPT_HANDLE *Result, PUCHAR Buffer, ULONG Size, ULONG KeySize)
{
    return BCryptCreateHash(Source, Result, Buffer, Size, KeySize ? Secret : NULL, KeySize, 0);
}

static NTSTATUS DuplicateHash(BCRYPT_HANDLE Source, BCRYPT_HANDLE *Result, PUCHAR Buffer, ULONG Size, ULONG KeySize)
{
    return BCryptDuplicateHash(Source, Result, Buffer, Size, 0);
}

static NTSTATUS GenerateKey(BCRYPT_HANDLE Source, BCRYPT_HANDLE *Result, PUCHAR Buffer, ULONG Size, ULONG KeySize)
{
    return BCryptGenerateSymmetricKey(Source, Result, Buffer, Size, Secret, KeySize, 0);
}

/* Learn: STATUS_BUFFER_TOO_SMALL for a small object, and no object when the pointer is NULL and the size is zero */
static void CheckBuffers(PCWSTR Name, PCSTR Function, CREATE Create, BCRYPT_HANDLE Source, ULONG Length, ULONG KeySize,
                         NTSTATUS (WINAPI *Destroy)(BCRYPT_HANDLE))
{
    const struct { PUCHAR Buffer; ULONG Size; NTSTATUS Status; } Cases[] =
    {
        { NULL, 0, STATUS_SUCCESS }, { Object, Length, STATUS_SUCCESS }, { Object, sizeof(Object), STATUS_SUCCESS },
        { Object, Length - 1, STATUS_BUFFER_TOO_SMALL }, { Object, 1, STATUS_BUFFER_TOO_SMALL },
        { Object, 0, STATUS_BUFFER_TOO_SMALL },
    };
    BCRYPT_HANDLE Result;
    NTSTATUS Status;
    ULONG Index;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        Result = NULL;
        Status = Create(Source, &Result, Cases[Index].Buffer, Cases[Index].Size, KeySize);
        ok(Status == Cases[Index].Status, "%S: %s, object %p of %lu bytes, %lu needed: 0x%08lx\n", Name, Function,
           Cases[Index].Buffer, Cases[Index].Size, Length, Status);
        ok(!Result == !!Status, "%S: %s: handle %p with 0x%08lx\n", Name, Function, Result, Status);
        if (Result)
            Destroy(Result);
    }
}

static BCRYPT_ALG_HANDLE Open(PCWSTR Name, ULONG Flags, ULONG *Length)
{
    BCRYPT_ALG_HANDLE Algorithm = NULL;
    NTSTATUS Status;
    ULONG Size;

    Status = BCryptOpenAlgorithmProvider(&Algorithm, Name, NULL, Flags);
    ok(Status == STATUS_SUCCESS, "%S: open returned 0x%08lx\n", Name, Status);
    if (Status)
        return NULL;
    Status = BCryptGetProperty(Algorithm, BCRYPT_OBJECT_LENGTH, (PUCHAR)Length, sizeof(*Length), &Size, 0);
    ok(Status == STATUS_SUCCESS && *Length > 1 && *Length < sizeof(Object), "%S: object length %lu, 0x%08lx\n", Name,
       *Length, Status);
    if (!Status && *Length > 1 && *Length < sizeof(Object))
        return Algorithm;
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    return NULL;
}

/* The status after the end is the one of the Wine test for BCryptHashData after BCryptDeriveKeyCapi */
static void TestHash(PCWSTR Name, ULONG Flags, ULONG KeySize)
{
    UCHAR First[64], Second[64], Digest[64];
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_HASH_HANDLE Hash = NULL;
    ULONG Length, HashSize = 0, Size;
    NTSTATUS Status;

    Algorithm = Open(Name, Flags, &Length);
    if (!Algorithm)
        return;
    CheckBuffers(Name, "BCryptCreateHash", CreateHash, Algorithm, Length, KeySize, BCryptDestroyHash);
    BCryptGetProperty(Algorithm, BCRYPT_HASH_LENGTH, (PUCHAR)&HashSize, sizeof(HashSize), &Size, 0);
    Status = CreateHash(Algorithm, &Hash, NULL, 0, KeySize);
    ok(Status == STATUS_SUCCESS && HashSize && HashSize <= sizeof(First), "%S: 0x%08lx, %lu bytes\n", Name, Status,
       HashSize);
    if (Status || !HashSize || HashSize > sizeof(First))
        goto Done;
    CheckBuffers(Name, "BCryptDuplicateHash", DuplicateHash, Hash, Length, 0, BCryptDestroyHash);

    Status = BCryptHashData(Hash, Secret, 5, 0);
    ok(Status == STATUS_SUCCESS, "%S: data: 0x%08lx\n", Name, Status);
    Status = BCryptFinishHash(Hash, First, HashSize - 1, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "%S: short result: 0x%08lx\n", Name, Status);
    Status = BCryptFinishHash(Hash, First, HashSize, 0);
    ok(Status == STATUS_SUCCESS, "%S: finish after a short result: 0x%08lx\n", Name, Status);
    Status = BCryptHashData(Hash, Secret, 5, 0);
    ok(Status == STATUS_INVALID_HANDLE, "%S: data after the end: 0x%08lx\n", Name, Status);
    memset(Digest, 0xcc, sizeof(Digest));
    memset(Second, 0xcc, sizeof(Second));
    Status = BCryptFinishHash(Hash, Digest, HashSize, 0);
    ok(Status == STATUS_INVALID_HANDLE, "%S: second finish: 0x%08lx\n", Name, Status);
    ok(!memcmp(Digest, Second, sizeof(Digest)), "%S: the second finish wrote a result\n", Name);
    BCryptDestroyHash(Hash);

    Hash = NULL;
    Status = BCryptCreateHash(Algorithm, &Hash, NULL, 0, KeySize ? Secret : NULL, KeySize, BCRYPT_HASH_REUSABLE_FLAG);
    ok(Status == STATUS_SUCCESS, "%S: reusable: 0x%08lx\n", Name, Status);
    if (Status)
        goto Done;
    for (Size = 0; Size < 3; Size++)
    {
        Status = BCryptHashData(Hash, Secret, 5, 0);
        ok(Status == STATUS_SUCCESS, "%S: reusable, pass %lu: 0x%08lx\n", Name, Size, Status);
        Status = BCryptFinishHash(Hash, Digest, HashSize, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Digest, First, HashSize), "%S: reusable, pass %lu: 0x%08lx\n", Name,
           Size, Status);
    }
Done:
    if (Hash)
        BCryptDestroyHash(Hash);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void EncryptBlock(PCWSTR Name, BCRYPT_KEY_HANDLE Key, PUCHAR Output)
{
    UCHAR Iv[16] = { 0 }, Input[16] = { 0 }, Tag[16];
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Info;
    BOOL Aead = !wcscmp(Name, BCRYPT_CHACHA20_POLY1305_ALGORITHM);
    NTSTATUS Status;
    ULONG Size;

    BCRYPT_INIT_AUTH_MODE_INFO(Info);
    Info.pbNonce = Iv;
    Info.cbNonce = 12;
    Info.pbTag = Tag;
    Info.cbTag = sizeof(Tag);
    memset(Output, 0, sizeof(Input));
    Status = BCryptEncrypt(Key, Input, sizeof(Input), Aead ? &Info : NULL, NULL, 0, Output, sizeof(Input), &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == sizeof(Input), "%S: encryption: 0x%08lx\n", Name, Status);
}

/* Without an initialization vector the first block starts from the zero vector of the key */
static void TestKey(PCWSTR Name, ULONG KeySize, BOOL Cipher)
{
    UCHAR First[16], Second[16];
    BCRYPT_KEY_HANDLE Key = NULL, Copy = NULL;
    BCRYPT_ALG_HANDLE Algorithm;
    ULONG Length, Strength = 0, Size;
    NTSTATUS Status;

    Algorithm = Open(Name, 0, &Length);
    if (!Algorithm)
        return;
    CheckBuffers(Name, "BCryptGenerateSymmetricKey", GenerateKey, Algorithm, Length, KeySize, BCryptDestroyKey);

    Status = GenerateKey(Algorithm, &Key, NULL, 0, KeySize);
    ok(Status == STATUS_SUCCESS, "%S, %lu bytes: 0x%08lx\n", Name, KeySize, Status);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    if (Status)
        return;
    Status = BCryptDuplicateKey(Key, &Copy, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "%S, %lu bytes: duplicate: 0x%08lx\n", Name, KeySize, Status);
    if (Cipher)
        EncryptBlock(Name, Key, First);
    Status = BCryptDestroyKey(Key);
    ok(Status == STATUS_SUCCESS, "%S, %lu bytes: destroy: 0x%08lx\n", Name, KeySize, Status);
    if (Copy)
    {
        Status = BCryptGetProperty(Copy, BCRYPT_KEY_STRENGTH, (PUCHAR)&Strength, sizeof(Strength), &Size, 0);
        ok(Status == STATUS_SUCCESS && Strength, "%S: strength %lu, 0x%08lx\n", Name, Strength, Status);
        if (Cipher)
        {
            EncryptBlock(Name, Copy, Second);
            ok(!memcmp(First, Second, sizeof(First)), "%S: the copy encrypts differently\n", Name);
        }
        Status = BCryptDestroyKey(Copy);
        ok(Status == STATUS_SUCCESS, "%S, %lu bytes: destroy the copy: 0x%08lx\n", Name, KeySize, Status);
    }
    ok(HeapValidate(GetProcessHeap(), 0, NULL), "%S, %lu bytes: the heap is damaged\n", Name, KeySize);
}

START_TEST(ObjectState)
{
    static const PCWSTR Hashes[] =
    {
        BCRYPT_MD2_ALGORITHM, BCRYPT_MD4_ALGORITHM, BCRYPT_MD5_ALGORITHM, BCRYPT_SHA1_ALGORITHM,
        BCRYPT_SHA256_ALGORITHM, BCRYPT_SHA384_ALGORITHM, BCRYPT_SHA512_ALGORITHM, BCRYPT_SHA3_256_ALGORITHM
    };
    static const struct { PCWSTR Name; ULONG KeySize; } Ciphers[] =
    {
        { BCRYPT_AES_ALGORITHM, 16 }, { BCRYPT_AES_ALGORITHM, 32 }, { BCRYPT_DES_ALGORITHM, 8 },
        { BCRYPT_DESX_ALGORITHM, 24 }, { BCRYPT_3DES_ALGORITHM, 24 }, { BCRYPT_3DES_112_ALGORITHM, 16 },
        { BCRYPT_RC2_ALGORITHM, 16 }, { BCRYPT_CHACHA20_POLY1305_ALGORITHM, 32 }
    };
    static const PCWSTR Derivations[] =
    {
        BCRYPT_PBKDF2_ALGORITHM, BCRYPT_HKDF_ALGORITHM, BCRYPT_CAPI_KDF_ALGORITHM, BCRYPT_SP800108_CTR_HMAC_ALGORITHM,
        BCRYPT_SP80056A_CONCAT_ALGORITHM, BCRYPT_TLS1_1_KDF_ALGORITHM, BCRYPT_TLS1_2_KDF_ALGORITHM
    };
    ULONG Index;

    for (Index = 0; Index < sizeof(Secret); Index++)
        Secret[Index] = (UCHAR)(Index * 7 + 1);
    for (Index = 0; Index < _countof(Hashes); Index++)
        TestHash(Hashes[Index], 0, 0);
    TestHash(BCRYPT_SHA256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, 16);
    TestHash(BCRYPT_AES_CMAC_ALGORITHM, 0, 16);
    for (Index = 0; Index < _countof(Ciphers); Index++)
        TestKey(Ciphers[Index].Name, Ciphers[Index].KeySize, TRUE);
    TestKey(BCRYPT_AES_GMAC_ALGORITHM, 16, FALSE);
    for (Index = 0; Index < _countof(Derivations); Index++)
    {
        TestKey(Derivations[Index], 16, FALSE);
        TestKey(Derivations[Index], sizeof(Secret), FALSE);
    }
}
