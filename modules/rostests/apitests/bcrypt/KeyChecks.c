/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Refuse malformed keys, padding and requests
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <winreg.h>
#include <bcrypt.h>
#include "CngVectors.h"

static BCRYPT_KEY_HANDLE MakeKey(PCWSTR Name, PCWSTR Mode, PCSTR Text)
{
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_KEY_HANDLE Key = NULL;
    UCHAR Secret[64];
    NTSTATUS Status;

    BCryptOpenAlgorithmProvider(&Algorithm, Name, NULL, 0);
    if (Mode)
        BCryptSetProperty(Algorithm, BCRYPT_CHAINING_MODE, (PUCHAR)Mode, (ULONG)(wcslen(Mode) + 1) * sizeof(WCHAR),
                          0);
    Status = BCryptGenerateSymmetricKey(Algorithm, &Key, NULL, 0, Secret, FromHex(Text, Secret), 0);
    ok(Status == STATUS_SUCCESS, "%S key: 0x%08lx\n", Name, Status);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    return Key;
}

static void TestWrap(void)
{
    static const struct { PCSTR Kek; PCSTR Key; PCSTR Blob; } Cases[] =
    {
        { WRAP_128_KEK, WRAP_128_KEY, WRAP_128_BLOB },
        { WRAP_192_KEK, WRAP_192_KEY, WRAP_192_BLOB },
        { WRAP_256_KEK, WRAP_256_KEY, WRAP_256_BLOB },
    };
    UCHAR Blob[64], Output[64], Expected[64];
    BCRYPT_KEY_HANDLE Kek, Key, Wrong;
    BCRYPT_ALG_HANDLE Algorithm;
    ULONG Index, Size, Result;
    NTSTATUS Status;

    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_AES_ALGORITHM, NULL, 0);
    for (Index = 0; Index < _countof(Cases); Index++)
    {
        Kek = MakeKey(BCRYPT_AES_ALGORITHM, NULL, Cases[Index].Kek);
        Size = FromHex(Cases[Index].Blob, Blob);
        Key = NULL;
        Status = BCryptImportKey(Algorithm, Kek, BCRYPT_AES_WRAP_KEY_BLOB, &Key, NULL, 0, Blob, Size, 0);
        ok(Status == STATUS_SUCCESS, "Case %lu: 0x%08lx\n", Index, Status);
        if (!Status)
        {
            Status = BCryptExportKey(Key, NULL, BCRYPT_KEY_DATA_BLOB, Output, sizeof(Output), &Result, 0);
            FromHex(Cases[Index].Key, Expected);
            ok(Status == STATUS_SUCCESS && Result == Size - 8 + sizeof(BCRYPT_KEY_DATA_BLOB_HEADER) &&
               !memcmp(Output + sizeof(BCRYPT_KEY_DATA_BLOB_HEADER), Expected, Size - 8),
               "Case %lu: wrong key, 0x%08lx, size %lu\n", Index, Status, Result);
            Status = BCryptExportKey(Key, Kek, BCRYPT_AES_WRAP_KEY_BLOB, Output, sizeof(Output), &Result, 0);
            ok(Status == STATUS_SUCCESS && Result == Size && !memcmp(Output, Blob, Size),
               "Case %lu: wrong blob, 0x%08lx, size %lu\n", Index, Status, Result);
            BCryptDestroyKey(Key);
        }
        Key = NULL;
        Blob[Size - 1] ^= 1;
        Status = BCryptImportKey(Algorithm, Kek, BCRYPT_AES_WRAP_KEY_BLOB, &Key, NULL, 0, Blob, Size, 0);
        ok(Status != STATUS_SUCCESS && !Key, "Case %lu: a changed blob was accepted\n", Index);
        Blob[Size - 1] ^= 1;
        BCryptDestroyKey(Kek);
    }

    Wrong = MakeKey(BCRYPT_3DES_ALGORITHM, NULL, WRAP_192_KEK);
    Key = NULL;
    Status = BCryptImportKey(Algorithm, Wrong, BCRYPT_AES_WRAP_KEY_BLOB, &Key, NULL, 0, Blob, Size, 0);
    ok(Status != STATUS_SUCCESS && !Key, "A 3DES key unwrapped an AES key\n");
    Status = BCryptImportKey(Algorithm, Wrong, BCRYPT_AES_WRAP_KEY_BLOB, &Key, NULL, 0, Blob,
                             FromHex(WRAP_192_BLOB, Blob), 0);
    ok(Status != STATUS_SUCCESS && !Key, "A 3DES key unwrapped its AES twin\n");
    BCryptDestroyKey(Wrong);

    Kek = MakeKey(BCRYPT_AES_ALGORITHM, NULL, WRAP_128_KEK);
    Key = MakeKey(BCRYPT_RC2_ALGORITHM, NULL, "0102030405");
    Status = BCryptExportKey(Key, Kek, BCRYPT_AES_WRAP_KEY_BLOB, Output, sizeof(Output), &Result, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "A 5 byte key was wrapped: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);
    BCryptDestroyKey(Kek);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void TestPadding(void)
{
    static const struct { PCWSTR Name; PCWSTR Mode; PCSTR Key; ULONG Block; } Keys[] =
    {
        { BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_CBC, GCM_KEY, 16 },
        { BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_ECB, GCM_KEY, 16 },
        { BCRYPT_3DES_ALGORITHM, BCRYPT_CHAIN_MODE_CBC, WRAP_192_KEK, 8 },
        { BCRYPT_3DES_ALGORITHM, BCRYPT_CHAIN_MODE_ECB, WRAP_192_KEK, 8 },
    };
    static const struct { UCHAR Previous; UCHAR Last; BOOL Good; } Ends[] =
    {
        { 0x55, 0x01, TRUE }, { 0x02, 0x02, TRUE }, { 0x00, 0x00, FALSE }, { 0x01, 0x02, FALSE },
        { 0x11, 0x11, FALSE }, { 0xff, 0xff, FALSE }, { 0x80, 0x80, FALSE },
    };
    UCHAR Iv[16], Block[32], Cipher[32], Output[33];
    BCRYPT_KEY_HANDLE Key;
    ULONG Index, End, Size, Length;
    PUCHAR Vector;
    NTSTATUS Status;

    for (Index = 0; Index < _countof(Keys); Index++)
    {
        Key = MakeKey(Keys[Index].Name, Keys[Index].Mode, Keys[Index].Key);
        Vector = wcscmp(Keys[Index].Mode, BCRYPT_CHAIN_MODE_ECB) ? Iv : NULL;
        Length = Vector ? Keys[Index].Block : 0;
        for (End = 0; End < _countof(Ends); End++)
        {
            memset(Block, 0x55, sizeof(Block));
            Block[2 * Keys[Index].Block - 2] = Ends[End].Previous;
            Block[2 * Keys[Index].Block - 1] = Ends[End].Last;
            memset(Iv, 0, sizeof(Iv));
            Status = BCryptEncrypt(Key, Block, 2 * Keys[Index].Block, NULL, Vector, Length, Cipher, sizeof(Cipher),
                                   &Size, 0);
            ok(Status == STATUS_SUCCESS, "Key %lu: encrypt: 0x%08lx\n", Index, Status);
            memset(Iv, 0, sizeof(Iv));
            Status = BCryptDecrypt(Key, Cipher, 2 * Keys[Index].Block, NULL, Vector, Length, Output, 32, &Size,
                                   BCRYPT_BLOCK_PADDING);
            if (Ends[End].Good)
                ok(Status == STATUS_SUCCESS && Size == 2 * Keys[Index].Block - Ends[End].Last,
                   "Key %lu, end %lu: 0x%08lx, size %lu\n", Index, End, Status, Size);
            else
                ok(Status != STATUS_SUCCESS, "Key %lu, end %lu: bad padding was accepted\n", Index, End);
        }
        BCryptDestroyKey(Key);
    }
}

static void TestKeyProperties(void)
{
    UCHAR Data[16] = { 0 }, Before[16], After[16];
    BCRYPT_KEY_HANDLE Key;
    BCRYPT_ALG_HANDLE Algorithm;
    ULONG Size, Length = 1;
    NTSTATUS Status;

    Key = MakeKey(BCRYPT_AES_ALGORITHM, BCRYPT_CHAIN_MODE_ECB, GCM_KEY);
    BCryptEncrypt(Key, Data, 16, NULL, NULL, 0, Before, 16, &Size, 0);
    Status = BCryptSetProperty(Key, BCRYPT_KEY_LENGTH, (PUCHAR)&Length, sizeof(Length), 0);
    ok(Status != STATUS_SUCCESS, "The length of an AES key was changed\n");
    Length = 0;
    BCryptSetProperty(Key, BCRYPT_KEY_LENGTH, (PUCHAR)&Length, sizeof(Length), 0);
    memset(After, 0, sizeof(After));
    Status = BCryptEncrypt(Key, Data, 16, NULL, NULL, 0, After, 16, &Size, 0);
    ok(Status == STATUS_SUCCESS && !memcmp(Before, After, 16), "The AES key changed: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);

    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_RSA_ALGORITHM, NULL, 0);
    Status = BCryptGenerateKeyPair(Algorithm, &Key, 1024, 0);
    ok(Status == STATUS_SUCCESS, "RSA key: 0x%08lx\n", Status);
    Status = BCryptSetProperty(Key, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                               sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
    ok(Status != STATUS_SUCCESS, "An RSA key took a chaining mode\n");
    BCryptDestroyKey(Key);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void TestEccBlobs(void)
{
    struct { BCRYPT_ECCKEY_BLOB Header; UCHAR Data[64]; } Blob = { { BCRYPT_ECDH_PUBLIC_P256_MAGIC, 32 } };
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    FromHex(JWA_BOB_X JWA_BOB_Y, Blob.Data);
    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_ECDH_P256_ALGORITHM, NULL, 0);
    Blob.Data[63] ^= 1;
    Status = BCryptImportKeyPair(Algorithm, NULL, BCRYPT_ECCPUBLIC_BLOB, &Key, (PUCHAR)&Blob, sizeof(Blob), 0);
    ok(Status != STATUS_SUCCESS && !Key, "A point off the curve was accepted\n");
    Blob.Data[63] ^= 1;
    memset(Blob.Data, 0xff, 32);
    Status = BCryptImportKeyPair(Algorithm, NULL, BCRYPT_ECCPUBLIC_BLOB, &Key, (PUCHAR)&Blob, sizeof(Blob), 0);
    ok(Status != STATUS_SUCCESS && !Key, "A coordinate above the prime was accepted\n");
    BCryptCloseAlgorithmProvider(Algorithm, 0);

    FromHex(JWA_BOB_X JWA_BOB_Y, Blob.Data);
    BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_ECDH_ALGORITHM, NULL, 0);
    BCryptSetProperty(Algorithm, BCRYPT_ECC_CURVE_NAME, (PUCHAR)BCRYPT_ECC_CURVE_SECP256R1,
                      sizeof(BCRYPT_ECC_CURVE_SECP256R1), 0);
    Blob.Header.dwMagic = 0x12345678;
    Status = BCryptImportKeyPair(Algorithm, NULL, BCRYPT_ECCPUBLIC_BLOB, &Key, (PUCHAR)&Blob, sizeof(Blob), 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "An unknown magic value: 0x%08lx\n", Status);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void RsaPrimeSizes(void)
{
    struct { BCRYPT_RSAKEY_BLOB Header; UCHAR Data[131]; } Blob =
        { { BCRYPT_RSAPRIVATE_MAGIC, 1024, 3, 128, 0x80000000, 0x80000000 }, { 1, 0, 1 } };
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    memset(Blob.Data + 3, 0xff, 128);
    Status = BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, NULL, BCRYPT_RSAPRIVATE_BLOB, &Key, (PUCHAR)&Blob,
                                 sizeof(Blob.Header) + 131, 0);
    ok(Status != STATUS_SUCCESS && !Key, "Prime sizes that wrap around were accepted\n");
}

static void RsaShortExponent(void)
{
    BCRYPT_KEY_HANDLE Key = NULL;
    BCRYPT_RSAKEY_BLOB *Blob;
    NTSTATUS Status;
    PUCHAR Pages;
    ULONG Old;

    Pages = VirtualAlloc(NULL, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    VirtualProtect(Pages + 0x1000, 0x1000, PAGE_NOACCESS, &Old);
    Blob = (BCRYPT_RSAKEY_BLOB *)(Pages + 0x1000 - sizeof(*Blob));
    Blob->Magic = BCRYPT_RSAPUBLIC_MAGIC;
    Blob->BitLength = 1024;
    Blob->cbPublicExp = 8;
    Blob->cbModulus = 128;
    Status = BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, NULL, BCRYPT_RSAPUBLIC_BLOB, &Key, (PUCHAR)Blob,
                                 sizeof(*Blob), 0);
    ok(Status != STATUS_SUCCESS && !Key, "A blob without its exponent was accepted\n");
}

static void KeyDataSize(void)
{
    struct { BCRYPT_KEY_DATA_BLOB_HEADER Header; UCHAR Data[16]; } Blob =
        { { BCRYPT_KEY_DATA_BLOB_MAGIC, BCRYPT_KEY_DATA_BLOB_VERSION1, 0xfffffff8 } };
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    Status = BCryptImportKey(BCRYPT_AES_CBC_ALG_HANDLE, NULL, BCRYPT_KEY_DATA_BLOB, &Key, NULL, 0, (PUCHAR)&Blob,
                             sizeof(Blob), 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "A key size that wraps around: 0x%08lx\n", Status);
}

static void DhKeySize(void)
{
    struct { BCRYPT_DH_KEY_BLOB Header; UCHAR Data[128]; } Blob = { { BCRYPT_DH_PRIVATE_MAGIC, 0x40000020 } };
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    Status = BCryptImportKeyPair(BCRYPT_DH_ALG_HANDLE, NULL, BCRYPT_DH_PRIVATE_BLOB, &Key, (PUCHAR)&Blob,
                                 sizeof(Blob), 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "A DH size that wraps around: 0x%08lx\n", Status);
}

static void DsaKeySize(void)
{
    struct { BCRYPT_DSA_KEY_BLOB Header; UCHAR Data[4]; } Blob = { { BCRYPT_DSA_PUBLIC_MAGIC, 0x55555556 } };
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    Status = BCryptImportKeyPair(BCRYPT_DSA_ALG_HANDLE, NULL, BCRYPT_DSA_PUBLIC_BLOB, &Key, (PUCHAR)&Blob,
                                 sizeof(Blob.Header) + 2, 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "A DSA size that wraps around: 0x%08lx\n", Status);
}

static void ProductOfKeySize(void)
{
    struct { BCRYPT_DSA_KEY_BLOB Header; UCHAR Data[4]; } Dsa = { { BCRYPT_DSA_PUBLIC_MAGIC, 0x80000000 } };
    struct { BCRYPT_DH_KEY_BLOB Header; UCHAR Data[4]; } Dh = { { BCRYPT_DH_PUBLIC_MAGIC, 0x80000000 } };
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    Status = BCryptImportKeyPair(BCRYPT_DSA_ALG_HANDLE, NULL, BCRYPT_DSA_PUBLIC_BLOB, &Key, (PUCHAR)&Dsa,
                                 sizeof(Dsa.Header) + 0x80000000, 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "DSA: three times the size wraps around: 0x%08lx\n", Status);
    Status = BCryptImportKeyPair(BCRYPT_DH_ALG_HANDLE, NULL, BCRYPT_DH_PUBLIC_BLOB, &Key, (PUCHAR)&Dh,
                                 sizeof(Dh.Header) + 0x80000000, 0);
    ok(Status == STATUS_INVALID_PARAMETER && !Key, "DH: three times the size wraps around: 0x%08lx\n", Status);
}

static void LabelSizeWraps(void)
{
    BCryptBuffer Buffers[2] = { { 0xffffffff, KDF_TLS_PRF_LABEL, "x" }, { 64, KDF_TLS_PRF_SEED } };
    BCryptBufferDesc List = { BCRYPTBUFFER_VERSION, 2, Buffers };
    BCRYPT_SECRET_HANDLE Secret = NULL;
    BCRYPT_KEY_HANDLE Key = NULL;
    UCHAR Output[48], Seed[64] = { 0 };
    NTSTATUS Status;
    ULONG Size;

    Buffers[1].pvBuffer = Seed;
    BCryptGenerateKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, &Key, 256, 0);
    BCryptFinalizeKeyPair(Key, 0);
    Status = BCryptSecretAgreement(Key, Key, &Secret, 0);
    ok(Status == STATUS_SUCCESS, "Agreement: 0x%08lx\n", Status);
    Status = BCryptDeriveKey(Secret, BCRYPT_KDF_TLS_PRF, &List, Output, sizeof(Output), &Size, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "A label size that wraps around: 0x%08lx\n", Status);
    BCryptDestroySecret(Secret);
    BCryptDestroyKey(Key);
}

static void AlgorithmAsHash(void)
{
    UCHAR Data[4] = { 0 };
    NTSTATUS Status;

    Status = BCryptHashData(BCRYPT_SHA256_ALG_HANDLE, Data, sizeof(Data), 0);
    ok(Status == STATUS_INVALID_HANDLE, "An algorithm as a hash: 0x%08lx\n", Status);
}

static void UnfinishedAgreement(void)
{
    BCRYPT_SECRET_HANDLE Secret = NULL;
    BCRYPT_KEY_HANDLE Key = NULL;
    NTSTATUS Status;

    Status = BCryptGenerateKeyPair(BCRYPT_ECDH_P256_ALG_HANDLE, &Key, 256, 0);
    ok(Status == STATUS_SUCCESS, "ECDH key: 0x%08lx\n", Status);
    Status = BCryptSecretAgreement(Key, Key, &Secret, 0);
    ok(Status == STATUS_INVALID_HANDLE && !Secret, "Agreement without BCryptFinalizeKeyPair: 0x%08lx\n", Status);
    BCryptDestroyKey(Key);
}

static void CapiWithoutHash(void)
{
    UCHAR Output[16];
    NTSTATUS Status;

    Status = BCryptDeriveKeyCapi(NULL, NULL, Output, sizeof(Output), 0);
    ok(Status == STATUS_INVALID_HANDLE, "No hash: 0x%08lx\n", Status);
}

static void (*const Cases[])(void) =
{
    RsaPrimeSizes, RsaShortExponent, KeyDataSize, DhKeySize, DsaKeySize, AlgorithmAsHash, UnfinishedAgreement,
    CapiWithoutHash, ProductOfKeySize, LabelSizeWraps
};

START_TEST(KeyChecks)
{
    char Path[MAX_PATH], CommandLine[MAX_PATH + 64], **Arguments;
    STARTUPINFOA Startup = { sizeof(Startup) };
    PROCESS_INFORMATION Process;
    UINT Index;

    if (winetest_get_mainargs(&Arguments) >= 3)
    {
        Index = atoi(Arguments[2]);
        if (Index < _countof(Cases))
            Cases[Index]();
        return;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    GetModuleFileNameA(NULL, Path, _countof(Path));
    for (Index = 0; Index < _countof(Cases); Index++)
    {
        sprintf(CommandLine, "\"%s\" KeyChecks %u", Path, Index);
        ok(CreateProcessA(NULL, CommandLine, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process),
           "Case %u: CreateProcessA failed with %lu\n", Index, GetLastError());
        winetest_wait_child_process(Process.hProcess);
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
    }
    TestWrap();
    TestPadding();
    TestKeyProperties();
    TestEccBlobs();
}
