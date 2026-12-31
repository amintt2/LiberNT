/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Key derivation with the vectors of RFC 5869, RFC 7518, RFC 7914, SP 800-108 and the TLS PRF
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <bcrypt.h>
#include "CngVectors.h"

static BCryptBuffer Buffers[8];
static UCHAR Values[8][128];
static BCryptBufferDesc List = { BCRYPTBUFFER_VERSION, 0, Buffers };

static void AddHex(ULONG Type, PCSTR Text)
{
    ULONG Index = List.cBuffers++;

    Buffers[Index].BufferType = Type;
    Buffers[Index].pvBuffer = Values[Index];
    Buffers[Index].cbBuffer = FromHex(Text, Values[Index]);
}

static void AddHash(PCWSTR Name)
{
    ULONG Index = List.cBuffers++;

    Buffers[Index].BufferType = KDF_HASH_ALGORITHM;
    Buffers[Index].pvBuffer = (PVOID)Name;
    Buffers[Index].cbBuffer = (ULONG)(wcslen(Name) + 1) * sizeof(WCHAR);
}

static BCRYPT_KEY_HANDLE MakeKey(PCWSTR Name, ULONG_PTR Pseudo, PCSTR Secret)
{
    BCRYPT_ALG_HANDLE Algorithm = NULL;
    BCRYPT_KEY_HANDLE Key = NULL;
    UCHAR Bytes[128];
    NTSTATUS Status;

    Status = BCryptOpenAlgorithmProvider(&Algorithm, Name, NULL, 0);
    ok(Status == STATUS_SUCCESS, "%S: open returned 0x%08lx\n", Name, Status);
    if (!Status)
        BCryptCloseAlgorithmProvider(Algorithm, 0);
    Status = BCryptGenerateSymmetricKey((BCRYPT_ALG_HANDLE)Pseudo, &Key, NULL, 0, Bytes, FromHex(Secret, Bytes), 0);
    ok(Status == STATUS_SUCCESS, "%S: key returned 0x%08lx\n", Name, Status);
    return Status ? NULL : Key;
}

static void Derive(BCRYPT_KEY_HANDLE Key, PCSTR Name, ULONG Flags, PCSTR Expected)
{
    UCHAR Output[129], Wanted[128];
    ULONG Size = FromHex(Expected, Wanted), Result = 0;
    NTSTATUS Status;

    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptKeyDerivation(Key, &List, Output, Size, &Result, Flags);
    ok(Status == STATUS_SUCCESS && Result == Size, "%s: status 0x%08lx, size %lu\n", Name, Status, Result);
    ok(!memcmp(Output, Wanted, Size), "%s: wrong key\n", Name);
    ok(Output[Size] == 0xcc, "%s: wrote after the key\n", Name);
}

static void Refuse(BCRYPT_KEY_HANDLE Key, PCSTR Name, ULONG Size, ULONG Flags)
{
    static UCHAR Output[0x4000];
    ULONG Result = 0;
    NTSTATUS Status;

    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptKeyDerivation(Key, &List, Output, Size, &Result, Flags);
    ok(Status == STATUS_INVALID_PARAMETER, "%s: status 0x%08lx\n", Name, Status);
    ok(Output[0] == 0xcc, "%s: wrote a key\n", Name);
}

static void TestHkdf(void)
{
    BCRYPT_KEY_HANDLE Key;
    UCHAR Salt[64];
    NTSTATUS Status;

    List.cBuffers = 0;
    AddHex(KDF_HKDF_INFO, HKDF_INFO);
    Key = MakeKey(BCRYPT_HKDF_ALGORITHM, (ULONG_PTR)BCRYPT_HKDF_ALG_HANDLE, HKDF_IKM);
    if (!Key)
        return;
    ok(BCryptKeyDerivation(Key, &List, Salt, 16, &(ULONG){ 0 }, 0) != STATUS_SUCCESS, "HKDF without a hash\n");
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_SALT_AND_FINALIZE, Salt, FromHex(HKDF_SALT, Salt), 0);
    ok(Status != STATUS_SUCCESS, "The salt was accepted without a hash\n");
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)L"NoHash", sizeof(L"NoHash"), 0);
    ok(Status != STATUS_SUCCESS, "An unknown hash was accepted\n");
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)BCRYPT_SHA256_ALGORITHM,
                               sizeof(BCRYPT_SHA256_ALGORITHM), 0);
    ok(Status == STATUS_SUCCESS, "Hash: 0x%08lx\n", Status);
    ok(BCryptKeyDerivation(Key, &List, Salt, 16, &(ULONG){ 0 }, 0) != STATUS_SUCCESS, "HKDF before the end\n");
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_SALT_AND_FINALIZE, Salt, FromHex(HKDF_SALT, Salt), 0);
    ok(Status == STATUS_SUCCESS, "Salt: 0x%08lx\n", Status);
    Derive(Key, "RFC 5869 case 1", 0, HKDF_OUTPUT);
    Derive(Key, "RFC 5869 case 1 again", 0, HKDF_OUTPUT);
    Refuse(Key, "HKDF, more than 255 blocks", 255 * 32 + 1, 0);
    Refuse(Key, "HKDF, unknown flag", 16, 0x8000);
    List.cBuffers = 0;
    AddHex(KDF_SALT, HKDF_SALT);
    Refuse(Key, "HKDF, salt in the list", 16, 0);
    BCryptDestroyKey(Key);

    Key = MakeKey(BCRYPT_HKDF_ALGORITHM, (ULONG_PTR)BCRYPT_HKDF_ALG_HANDLE, HKDF_IKM);
    BCryptSetProperty(Key, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)BCRYPT_SHA256_ALGORITHM,
                      sizeof(BCRYPT_SHA256_ALGORITHM), 0);
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_SALT_AND_FINALIZE, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "No salt: 0x%08lx\n", Status);
    List.cBuffers = 0;
    Derive(Key, "RFC 5869 case 3", 0, HKDF_NO_SALT_OUTPUT);
    BCryptDestroyKey(Key);

    Key = MakeKey(BCRYPT_HKDF_ALGORITHM, (ULONG_PTR)BCRYPT_HKDF_ALG_HANDLE, HKDF_PRK);
    BCryptSetProperty(Key, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)BCRYPT_SHA256_ALGORITHM,
                      sizeof(BCRYPT_SHA256_ALGORITHM), 0);
    Status = BCryptSetProperty(Key, BCRYPT_HKDF_PRK_AND_FINALIZE, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "PRK: 0x%08lx\n", Status);
    AddHex(KDF_HKDF_INFO, HKDF_INFO);
    Derive(Key, "RFC 5869 case 1 from the PRK", 0, HKDF_OUTPUT);
    BCryptDestroyKey(Key);
}

static void TestSp800(void)
{
    BCRYPT_KEY_HANDLE Key;

    Key = MakeKey(BCRYPT_SP800108_CTR_HMAC_ALGORITHM, (ULONG_PTR)BCRYPT_SP800108_CTR_HMAC_ALG_HANDLE, SP800_108_KEY);
    if (Key)
    {
        List.cBuffers = 0;
        AddHex(KDF_LABEL, SP800_108_LABEL);
        AddHex(KDF_CONTEXT, SP800_108_CONTEXT);
        Refuse(Key, "SP 800-108 without a hash", 16, 0);
        AddHash(BCRYPT_SHA256_ALGORITHM);
        Derive(Key, "SP 800-108", 0, SP800_108_OUTPUT);
        Refuse(Key, "SP 800-108, CAPI flag", 16, BCRYPT_CAPI_AES_FLAG);
        Refuse(Key, "SP 800-108, no output", 0, 0);
        List.cBuffers = 0;
        AddHex(KDF_GENERIC_PARAMETER, SP800_108_LABEL "00" SP800_108_CONTEXT);
        AddHash(BCRYPT_SHA256_ALGORITHM);
        Derive(Key, "SP 800-108 from one parameter", 0, SP800_108_OUTPUT);
        BCryptDestroyKey(Key);
    }

    Key = MakeKey(BCRYPT_SP80056A_CONCAT_ALGORITHM, (ULONG_PTR)BCRYPT_SP80056A_CONCAT_ALG_HANDLE, JWA_SECRET);
    if (Key)
    {
        List.cBuffers = 0;
        AddHash(BCRYPT_SHA256_ALGORITHM);
        AddHex(KDF_SUPPPUBINFO, JWA_PUBLIC);
        AddHex(KDF_PARTYVINFO, JWA_PARTY_V);
        AddHex(KDF_PARTYUINFO, JWA_PARTY_U);
        Refuse(Key, "SP 800-56A without an algorithm", 16, 0);
        AddHex(KDF_ALGORITHMID, JWA_ALGORITHM);
        Derive(Key, "RFC 7518 appendix C", 0, JWA_OUTPUT);
        List.cBuffers = 0;
        AddHash(BCRYPT_SHA256_ALGORITHM);
        AddHex(KDF_GENERIC_PARAMETER, JWA_ALGORITHM JWA_PARTY_U JWA_PARTY_V JWA_PUBLIC);
        Derive(Key, "RFC 7518 appendix C from one parameter", 0, JWA_OUTPUT);
        BCryptDestroyKey(Key);
    }
}

static void TestTlsAndPbkdf2(void)
{
    static ULONGLONG One = 1;
    BCRYPT_KEY_HANDLE Key;

    Key = MakeKey(BCRYPT_TLS1_2_KDF_ALGORITHM, (ULONG_PTR)BCRYPT_TLS1_2_KDF_ALG_HANDLE, TLS_SECRET);
    if (Key)
    {
        List.cBuffers = 0;
        AddHex(KDF_TLS_PRF_LABEL, TLS_LABEL);
        AddHash(BCRYPT_SHA256_ALGORITHM);
        Refuse(Key, "TLS 1.2 without a seed", 16, 0);
        AddHex(KDF_TLS_PRF_SEED, TLS_SEED);
        Derive(Key, "TLS 1.2", 0, TLS1_2_OUTPUT);
        BCryptDestroyKey(Key);
    }
    Key = MakeKey(BCRYPT_TLS1_1_KDF_ALGORITHM, (ULONG_PTR)BCRYPT_TLS1_1_KDF_ALG_HANDLE, TLS_SECRET);
    if (Key)
    {
        List.cBuffers = 0;
        AddHex(KDF_TLS_PRF_LABEL, TLS_LABEL);
        AddHex(KDF_TLS_PRF_SEED, TLS_SEED);
        Derive(Key, "TLS 1.1", 0, TLS1_1_OUTPUT);
        BCryptDestroyKey(Key);
    }

    Key = MakeKey(BCRYPT_PBKDF2_ALGORITHM, (ULONG_PTR)BCRYPT_PBKDF2_ALG_HANDLE, "706173737764");
    if (Key)
    {
        List.cBuffers = 0;
        AddHash(BCRYPT_SHA256_ALGORITHM);
        AddHex(KDF_ITERATION_COUNT, "0000000000000000");
        Buffers[1].pvBuffer = &One;
        AddHex(KDF_GENERIC_PARAMETER, "73616c74");
        Derive(Key, "RFC 7914 PBKDF2, generic salt", 0, PBKDF2_OUTPUT);
        One = 0;
        Refuse(Key, "PBKDF2, no iteration", 16, 0);
        BCryptDestroyKey(Key);
    }
}

static void TestCapi(void)
{
    static const struct { PCWSTR Hash; PCWSTR Target; ULONG Flags; PCSTR Expected; } Cases[] =
    {
        { BCRYPT_SHA1_ALGORITHM, NULL, 0, CAPI_SHA1_PLAIN },
        { BCRYPT_SHA1_ALGORITHM, BCRYPT_AES_ALGORITHM, BCRYPT_CAPI_AES_FLAG, CAPI_SHA1_AES128 },
        { BCRYPT_SHA1_ALGORITHM, BCRYPT_AES_ALGORITHM, BCRYPT_CAPI_AES_FLAG, CAPI_SHA1_AES256 },
        { BCRYPT_SHA256_ALGORITHM, NULL, 0, CAPI_SHA256_AES256 },
    };
    BCRYPT_ALG_HANDLE Algorithm, Target;
    BCRYPT_HASH_HANDLE Hash;
    BCRYPT_KEY_HANDLE Key;
    UCHAR Output[64], Wanted[64];
    ULONG Index, Size;
    NTSTATUS Status;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        Size = FromHex(Cases[Index].Expected, Wanted);
        BCryptOpenAlgorithmProvider(&Algorithm, Cases[Index].Hash, NULL, 0);
        Target = NULL;
        if (Cases[Index].Target)
            BCryptOpenAlgorithmProvider(&Target, Cases[Index].Target, NULL, 0);
        BCryptCreateHash(Algorithm, &Hash, NULL, 0, NULL, 0, 0);
        BCryptHashData(Hash, (PUCHAR)"password", 8, 0);
        memset(Output, 0, sizeof(Output));
        Status = BCryptDeriveKeyCapi(Hash, Target, Output, Size, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Output, Wanted, Size), "CAPI case %lu: 0x%08lx\n", Index, Status);
        BCryptDestroyHash(Hash);
        if (Target)
            BCryptCloseAlgorithmProvider(Target, 0);
        BCryptCloseAlgorithmProvider(Algorithm, 0);
    }

    Key = MakeKey(BCRYPT_CAPI_KDF_ALGORITHM, (ULONG_PTR)BCRYPT_CAPI_KDF_ALG_HANDLE, "70617373776f7264");
    if (!Key)
        return;
    for (Index = 0; Index < _countof(Cases); Index++)
    {
        List.cBuffers = 0;
        AddHash(Cases[Index].Hash);
        Derive(Key, "CAPI_KDF", Cases[Index].Flags, Cases[Index].Expected);
    }
    Refuse(Key, "CAPI_KDF, more than two hashes", 65, 0);
    BCryptDestroyKey(Key);
}

static BCRYPT_SECRET_HANDLE Agree(void)
{
    struct { BCRYPT_ECCKEY_BLOB Header; UCHAR Data[96]; } Private, Public;
    BCRYPT_KEY_HANDLE Alice = NULL, Bob = NULL;
    BCRYPT_SECRET_HANDLE Secret = NULL;
    BCRYPT_ALG_HANDLE Algorithm;
    NTSTATUS Status;

    Private.Header.dwMagic = BCRYPT_ECDH_PRIVATE_P256_MAGIC;
    Public.Header.dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC;
    Private.Header.cbKey = Public.Header.cbKey = 32;
    FromHex(JWA_ALICE_X JWA_ALICE_Y JWA_ALICE_D, Private.Data);
    FromHex(JWA_BOB_X JWA_BOB_Y, Public.Data);
    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_ECDH_P256_ALGORITHM, NULL, 0);
    Status = BCryptImportKeyPair(Algorithm, NULL, BCRYPT_ECCPRIVATE_BLOB, &Alice, (PUCHAR)&Private, sizeof(Private),
                                 0);
    ok(Status == STATUS_SUCCESS, "Private key: 0x%08lx\n", Status);
    Status = BCryptImportKeyPair(Algorithm, NULL, BCRYPT_ECCPUBLIC_BLOB, &Bob, (PUCHAR)&Public, sizeof(Public) - 32,
                                 0);
    ok(Status == STATUS_SUCCESS, "Public key: 0x%08lx\n", Status);
    Status = BCryptSecretAgreement(Alice, Bob, &Secret, 0);
    ok(Status == STATUS_SUCCESS, "Agreement: 0x%08lx\n", Status);
    BCryptDestroyKey(Alice);
    BCryptDestroyKey(Bob);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    return Status ? NULL : Secret;
}

static void DeriveSecret(BCRYPT_SECRET_HANDLE Secret, PCWSTR Kdf, PCSTR Expected)
{
    UCHAR Output[64], Wanted[64];
    ULONG Size = FromHex(Expected, Wanted), Result = 0;
    NTSTATUS Status;

    memset(Output, 0, sizeof(Output));
    Status = BCryptDeriveKey(Secret, Kdf, &List, Output, Size, &Result, 0);
    ok(Status == STATUS_SUCCESS && Result == Size, "%S: status 0x%08lx, size %lu\n", Kdf, Status, Result);
    ok(!memcmp(Output, Wanted, Size), "%S: wrong key\n", Kdf);
}

static void TestSecret(void)
{
    BCRYPT_SECRET_HANDLE Secret = Agree();
    UCHAR Salt[64];
    NTSTATUS Status;
    ULONG Size;

    if (!Secret)
        return;
    List.cBuffers = 0;
    AddHex(KDF_ALGORITHMID, JWA_ALGORITHM);
    AddHex(KDF_PARTYUINFO, JWA_PARTY_U);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_SP80056A_CONCAT, &List, Salt, 16, &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "SP 800-56A without party V: 0x%08lx\n", Status);
    AddHex(KDF_PARTYVINFO, JWA_PARTY_V);
    AddHex(KDF_SUPPPUBINFO, JWA_PUBLIC);
    DeriveSecret(Secret, BCRYPT_KDF_SP80056A_CONCAT, JWA_OUTPUT);

    List.cBuffers = 0;
    AddHash(BCRYPT_SHA256_ALGORITHM);
    AddHex(KDF_SECRET_APPEND, "01");
    AddHex(KDF_SECRET_PREPEND, "0405");
    AddHex(KDF_SECRET_APPEND, "101112");
    AddHex(KDF_SECRET_PREPEND, "20212223");
    DeriveSecret(Secret, BCRYPT_KDF_HASH, JWA_MULTIPLE_OUTPUT);

    List.cBuffers = 0;
    AddHex(KDF_HKDF_INFO, HKDF_INFO);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_HKDF, &List, Salt, 16, &Size, 0);
    ok(Status != STATUS_SUCCESS, "HKDF without a hash returned success\n");
    Status = BCryptSetProperty(Secret, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)BCRYPT_SHA256_ALGORITHM,
                               sizeof(BCRYPT_SHA256_ALGORITHM), 0);
    ok(Status == STATUS_SUCCESS, "Hash of the secret: 0x%08lx\n", Status);
    Status = BCryptSetProperty(Secret, BCRYPT_HKDF_SALT_AND_FINALIZE, Salt, FromHex(HKDF_SALT, Salt), 0);
    ok(Status == STATUS_SUCCESS, "Salt of the secret: 0x%08lx\n", Status);
    DeriveSecret(Secret, BCRYPT_KDF_HKDF, JWA_HKDF_OUTPUT);
    BCryptDestroySecret(Secret);
}

START_TEST(KeyDerivation)
{
    TestHkdf();
    TestSp800();
    TestTlsAndPbkdf2();
    TestCapi();
    TestSecret();
}
