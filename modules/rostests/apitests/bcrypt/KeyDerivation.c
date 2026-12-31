/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Key derivation with the vectors of RFC 5869, RFC 7518, RFC 7914, SP 800-108 and the TLS PRF
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <wincrypt.h>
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
    BCRYPT_KEY_HANDLE Copy;
    NTSTATUS Status;

    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptKeyDerivation(Key, &List, Output, Size, &Result, Flags);
    ok(Status == STATUS_SUCCESS && Result == Size, "%s: status 0x%08lx, size %lu\n", Name, Status, Result);
    ok(!memcmp(Output, Wanted, Size), "%s: wrong key\n", Name);
    ok(Output[Size] == 0xcc, "%s: wrote after the key\n", Name);

    Status = BCryptDuplicateKey(Key, &Copy, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "%s: duplicate returned 0x%08lx\n", Name, Status);
    if (Status)
        return;
    memset(Output, 0, sizeof(Output));
    Status = BCryptKeyDerivation(Copy, &List, Output, Size, &Result, Flags);
    ok(Status == STATUS_SUCCESS && !memcmp(Output, Wanted, Size), "%s: copy: 0x%08lx\n", Name, Status);
    Status = BCryptDestroyKey(Copy);
    ok(Status == STATUS_SUCCESS, "%s: destroy returned 0x%08lx\n", Name, Status);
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
        One = 1;
        List.cBuffers = 2;
        Refuse(Key, "PBKDF2 without a salt", 16, 0);
        AddHex(KDF_SALT, "");
        Derive(Key, "PBKDF2, empty salt", 0, PBKDF2_EMPTY_SALT_OUTPUT);
        List.cBuffers = 2;
        AddHex(KDF_GENERIC_PARAMETER, "");
        Derive(Key, "PBKDF2, empty generic salt", 0, PBKDF2_EMPTY_SALT_OUTPUT);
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

static void TestCapiAlgIds(void)
{
    static const struct { ULONG_PTR Target; PCWSTR Hash; ULONG Size; PCSTR Expected; } Cases[] =
    {
        { CALG_AES_128, BCRYPT_SHA1_ALGORITHM, 16, CAPI_SHA1_AES256 },
        { CALG_AES_192, BCRYPT_SHA1_ALGORITHM, 24, CAPI_SHA1_AES256 },
        { CALG_AES_256, BCRYPT_SHA1_ALGORITHM, 32, CAPI_SHA1_AES256 },
        { CALG_AES, BCRYPT_SHA1_ALGORITHM, 16, CAPI_SHA1_AES256 },
        { CALG_3DES, BCRYPT_SHA1_ALGORITHM, 24, CAPI_SHA1_AES256 },
        { CALG_DES, BCRYPT_SHA1_ALGORITHM, 8, CAPI_SHA1_PLAIN },
        { CALG_RC2, BCRYPT_SHA1_ALGORITHM, 16, CAPI_SHA1_PLAIN },
        { CALG_RC4, BCRYPT_SHA1_ALGORITHM, 16, CAPI_SHA1_PLAIN },
        { CALG_AES_192, BCRYPT_SHA256_ALGORITHM, 24, CAPI_SHA256_AES256 },
        { CALG_SHA1, BCRYPT_SHA1_ALGORITHM, 16, NULL },
        { CALG_RSA_KEYX, BCRYPT_SHA1_ALGORITHM, 16, NULL },
        { CALG_CYLINK_MEK, BCRYPT_SHA1_ALGORITHM, 16, NULL },
    };
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_HASH_HANDLE Hash;
    UCHAR Output[64], Wanted[64];
    NTSTATUS Status;
    ULONG Index;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        BCryptOpenAlgorithmProvider(&Algorithm, Cases[Index].Hash, NULL, 0);
        BCryptCreateHash(Algorithm, &Hash, NULL, 0, NULL, 0, 0);
        BCryptHashData(Hash, (PUCHAR)"password", 8, 0);
        memset(Output, 0xcc, sizeof(Output));
        Status = STATUS_UNSUCCESSFUL;
        _SEH2_TRY
        {
            Status = BCryptDeriveKeyCapi(Hash, (BCRYPT_ALG_HANDLE)Cases[Index].Target, Output, Cases[Index].Size, 0);
        }
        _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
        {
            ok(FALSE, "ALG_ID 0x%Ix: exception 0x%08lx\n", Cases[Index].Target, _SEH2_GetExceptionCode());
        }
        _SEH2_END;
        if (Cases[Index].Expected)
        {
            FromHex(Cases[Index].Expected, Wanted);
            ok(Status == STATUS_SUCCESS && !memcmp(Output, Wanted, Cases[Index].Size), "ALG_ID 0x%Ix: 0x%08lx\n",
               Cases[Index].Target, Status);
        }
        else
        {
            ok(Status == STATUS_INVALID_HANDLE && Output[0] == 0xcc, "ALG_ID 0x%Ix: 0x%08lx\n", Cases[Index].Target,
               Status);
        }
        BCryptDestroyHash(Hash);
        BCryptCloseAlgorithmProvider(Algorithm, 0);
    }

    BCryptCreateHash(BCRYPT_SHA1_ALG_HANDLE, &Hash, NULL, 0, NULL, 0, 0);
    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptDeriveKeyCapi(Hash, NULL, Output, 16, 1);
    ok(Status != STATUS_SUCCESS && Output[0] == 0xcc, "Reserved flags: 0x%08lx\n", Status);
    BCryptDestroyHash(Hash);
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

/* The documentation names no size for HKDF and SP 800-56A, so only success and a usable size are checked */
static void QuerySecret(BCRYPT_SECRET_HANDLE Secret, PCWSTR Kdf)
{
    UCHAR Output[128];
    ULONG Size = 0, Result = 0;
    NTSTATUS Status;

    Status = BCryptDeriveKey(Secret, Kdf, &List, NULL, 0, &Size, 0);
    ok(Status == STATUS_SUCCESS && Size && Size <= sizeof(Output), "%S: size query: 0x%08lx, %lu bytes\n", Kdf, Status,
       Size);
    if (Status || Size > sizeof(Output))
        return;
    Status = BCryptDeriveKey(Secret, Kdf, &List, Output, Size, &Result, 0);
    ok(Status == STATUS_SUCCESS && Result == Size, "%S: queried size: 0x%08lx, %lu bytes\n", Kdf, Status, Result);
}

/* RFC 7518 has the secret in big endian; the raw secret is little endian, and a short buffer gets its start */
static void TestRawSecret(BCRYPT_SECRET_HANDLE Secret)
{
    static const ULONG Sizes[] = { 32, 31, 16, 1, 40 };
    UCHAR BigEndian[32], Output[41];
    ULONG Index, Byte, Wrong, Size, Result;
    NTSTATUS Status;

    FromHex(JWA_SECRET, BigEndian);
    for (Index = 0; Index < _countof(Sizes); Index++)
    {
        memset(Output, 0xcc, sizeof(Output));
        Size = min(Sizes[Index], sizeof(BigEndian));
        Result = 0;
        Status = BCryptDeriveKey(Secret, BCRYPT_KDF_RAW_SECRET, NULL, Output, Sizes[Index], &Result, 0);
        ok(Status == STATUS_SUCCESS && Result == Size, "Raw secret, %lu bytes: 0x%08lx, %lu\n", Sizes[Index], Status,
           Result);
        for (Byte = 0, Wrong = 0; Byte < Size; Byte++)
            Wrong += Output[Byte] != BigEndian[sizeof(BigEndian) - 1 - Byte];
        ok(!Wrong, "Raw secret, %lu bytes: %lu are wrong\n", Sizes[Index], Wrong);
        ok(Output[Size] == 0xcc, "Raw secret, %lu bytes: wrote after the secret\n", Sizes[Index]);
    }
}

/* Learn, BCryptDeriveKeyPBKDF2: dwFlags is reserved and must be zero */
static void TestPbkdf2Flags(void)
{
    UCHAR Output[64], Wanted[64];
    ULONG Flags, Size = FromHex(PBKDF2_OUTPUT, Wanted);
    NTSTATUS Status;

    memset(Output, 0xcc, sizeof(Output));
    Status = BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, (PUCHAR)"passwd", 6, (PUCHAR)"salt", 4, 1, Output,
                                   Size, 0);
    ok(Status == STATUS_SUCCESS && !memcmp(Output, Wanted, Size), "RFC 7914: 0x%08lx\n", Status);
    for (Flags = 1; Flags; Flags <<= 1)
    {
        memset(Output, 0xcc, sizeof(Output));
        Status = BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, (PUCHAR)"passwd", 6, (PUCHAR)"salt", 4, 1, Output,
                                       Size, Flags);
        ok(Status == STATUS_INVALID_PARAMETER && Output[0] == 0xcc, "Flags %#lx: 0x%08lx\n", Flags, Status);
    }
}

static void TestSecret(void)
{
    BCRYPT_SECRET_HANDLE Secret = Agree();
    UCHAR Salt[64];
    NTSTATUS Status;
    ULONG Size;

    if (!Secret)
        return;
    TestRawSecret(Secret);
    List.cBuffers = 0;
    AddHex(KDF_ALGORITHMID, JWA_ALGORITHM);
    AddHex(KDF_PARTYUINFO, JWA_PARTY_U);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_SP80056A_CONCAT, &List, Salt, 16, &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "SP 800-56A without party V: 0x%08lx\n", Status);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_SP80056A_CONCAT, &List, NULL, 0, &Size, 0);
    ok(Status != STATUS_SUCCESS, "SP 800-56A size query without party V returned success\n");
    AddHex(KDF_PARTYVINFO, JWA_PARTY_V);
    AddHex(KDF_SUPPPUBINFO, JWA_PUBLIC);
    DeriveSecret(Secret, BCRYPT_KDF_SP80056A_CONCAT, JWA_OUTPUT);
    QuerySecret(Secret, BCRYPT_KDF_SP80056A_CONCAT);

    List.cBuffers = 0;
    AddHash(BCRYPT_SHA256_ALGORITHM);
    AddHex(KDF_SECRET_APPEND, "01");
    AddHex(KDF_SECRET_PREPEND, "0405");
    AddHex(KDF_SECRET_APPEND, "101112");
    AddHex(KDF_SECRET_PREPEND, "20212223");
    DeriveSecret(Secret, BCRYPT_KDF_HASH, JWA_MULTIPLE_OUTPUT);
    QuerySecret(Secret, BCRYPT_KDF_HASH);

    List.cBuffers = 0;
    AddHex(KDF_HKDF_INFO, HKDF_INFO);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_HKDF, &List, Salt, 16, &Size, 0);
    ok(Status != STATUS_SUCCESS, "HKDF without a hash returned success\n");
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_HKDF, &List, NULL, 0, &Size, 0);
    ok(Status != STATUS_SUCCESS, "HKDF size query without a hash returned success\n");
    Status = BCryptSetProperty(Secret, BCRYPT_HKDF_HASH_ALGORITHM, (PUCHAR)BCRYPT_SHA256_ALGORITHM,
                               sizeof(BCRYPT_SHA256_ALGORITHM), 0);
    ok(Status == STATUS_SUCCESS, "Hash of the secret: 0x%08lx\n", Status);
    Status = BCryptSetProperty(Secret, BCRYPT_HKDF_SALT_AND_FINALIZE, Salt, FromHex(HKDF_SALT, Salt), 0);
    ok(Status == STATUS_SUCCESS, "Salt of the secret: 0x%08lx\n", Status);
    DeriveSecret(Secret, BCRYPT_KDF_HKDF, JWA_HKDF_OUTPUT);
    QuerySecret(Secret, BCRYPT_KDF_HKDF);
    BCryptDestroySecret(Secret);
}

START_TEST(KeyDerivation)
{
    TestHkdf();
    TestSp800();
    TestTlsAndPbkdf2();
    TestCapi();
    TestCapiAlgIds();
    TestSecret();
    TestPbkdf2Flags();
}
