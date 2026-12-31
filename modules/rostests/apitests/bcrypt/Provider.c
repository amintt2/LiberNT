/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Open algorithm providers, generate random numbers and read the FIPS mode
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <winreg.h>
#include <bcrypt.h>
#include "CngVectors.h"

static void TestOpen(void)
{
    static const struct { PCWSTR Name; PCWSTR Provider; ULONG Flags; NTSTATUS Status; } Cases[] =
    {
        { L"NoSuchAlgorithm", NULL, 0, STATUS_NOT_FOUND },
        { BCRYPT_SHA256_ALGORITHM, L"No Such Provider", 0, STATUS_NOT_FOUND },
        { BCRYPT_SHA256_ALGORITHM, MS_PRIMITIVE_PROVIDER, 0, STATUS_SUCCESS },
        { BCRYPT_AES_ALGORITHM, NULL, BCRYPT_ALG_HANDLE_HMAC_FLAG, STATUS_NOT_SUPPORTED },
        { BCRYPT_RSA_ALGORITHM, NULL, BCRYPT_HASH_REUSABLE_FLAG, STATUS_NOT_SUPPORTED },
        { BCRYPT_SHA256_ALGORITHM, NULL, 0x8000, STATUS_NOT_SUPPORTED },
    };
    BCRYPT_ALG_HANDLE Algorithm;
    NTSTATUS Status;
    ULONG Index;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        Algorithm = NULL;
        Status = BCryptOpenAlgorithmProvider(&Algorithm, Cases[Index].Name, Cases[Index].Provider,
                                             Cases[Index].Flags);
        ok(Status == Cases[Index].Status, "Case %lu: 0x%08lx, expected 0x%08lx\n", Index, Status,
           Cases[Index].Status);
        ok(!Algorithm == !!Cases[Index].Status, "Case %lu: handle %p\n", Index, Algorithm);
        if (Algorithm)
            BCryptCloseAlgorithmProvider(Algorithm, 0);
    }
}

static void TestRandom(void)
{
    UCHAR First[32] = { 0 }, Second[32] = { 0 };
    NTSTATUS Status;

    Status = BCryptGenRandom(BCRYPT_SHA256_ALG_HANDLE, First, sizeof(First), 0);
    ok(Status == STATUS_INVALID_HANDLE, "A hash as a generator: 0x%08lx\n", Status);
    Status = BCryptGenRandom(NULL, First, sizeof(First), BCRYPT_USE_SYSTEM_PREFERRED_RNG | 0x8000);
    ok(Status == STATUS_INVALID_PARAMETER, "Unknown flag: 0x%08lx\n", Status);
    /* Learn, BCryptGenRandom: hAlgorithm must be NULL with this flag. The status is not documented. */
    Status = BCryptGenRandom(BCRYPT_RNG_ALG_HANDLE, First, sizeof(First), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    ok(Status != STATUS_SUCCESS && !memcmp(First, Second, sizeof(First)),
       "A handle with the system generator: 0x%08lx\n", Status);
    Status = BCryptGenRandom(NULL, First, sizeof(First), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    ok(Status == STATUS_SUCCESS && memcmp(First, Second, sizeof(First)), "The system generator: 0x%08lx\n", Status);
    Status = BCryptGenRandom(BCRYPT_RNG_ALG_HANDLE, First, sizeof(First), BCRYPT_RNG_USE_ENTROPY_IN_BUFFER);
    ok(Status == STATUS_SUCCESS, "Entropy flag: 0x%08lx\n", Status);
    Status = BCryptGenRandom(BCRYPT_RNG_ALG_HANDLE, Second, sizeof(Second), 0);
    ok(Status == STATUS_SUCCESS && memcmp(First, Second, sizeof(First)), "Two numbers are equal: 0x%08lx\n", Status);
}

static void CheckSizeQuery(BCRYPT_HANDLE Object, PCSTR Name, PCWSTR Property)
{
    UCHAR Value[1024];
    ULONG Size = 0, Queried, Length;
    NTSTATUS Status = BCryptGetProperty(Object, Property, Value, sizeof(Value), &Size, 0), Query;

    for (Length = 0; Length <= sizeof(Value); Length += sizeof(Value))
    {
        Queried = 0xdeadbeef;
        Query = BCryptGetProperty(Object, Property, NULL, Length, &Queried, 0);
        ok(Query == Status, "%s, %S, size %lu: query 0x%08lx, value 0x%08lx\n", Name, Property, Length, Query, Status);
        ok(Status || Queried == Size, "%s, %S, size %lu: query %lu, value %lu bytes\n", Name, Property, Length, Queried,
           Size);
    }
    if (Status)
        return;
    Query = BCryptGetProperty(Object, Property, Value, Size - 1, &Queried, 0);
    ok(Query == STATUS_BUFFER_TOO_SMALL && Queried == Size, "%s, %S: short buffer: 0x%08lx, %lu bytes\n", Name, Property,
       Query, Queried);
}

static void TestSizeQueries(void)
{
    static const PCWSTR Properties[] =
    {
        BCRYPT_ALGORITHM_NAME, BCRYPT_AUTH_TAG_LENGTH, BCRYPT_BLOCK_LENGTH, BCRYPT_CHAINING_MODE, BCRYPT_DH_PARAMETERS,
        BCRYPT_HASH_BLOCK_LENGTH, BCRYPT_HASH_LENGTH, BCRYPT_KEY_LENGTHS, BCRYPT_KEY_STRENGTH,
        BCRYPT_MESSAGE_BLOCK_LENGTH, BCRYPT_MULTI_OBJECT_LENGTH, BCRYPT_OBJECT_LENGTH, BCRYPT_PADDING_SCHEMES,
        BCRYPT_SIGNATURE_LENGTH
    };
    BCRYPT_HANDLE Objects[16] =
    {
        BCRYPT_AES_CBC_ALG_HANDLE, BCRYPT_AES_GCM_ALG_HANDLE, BCRYPT_3DES_CBC_ALG_HANDLE, BCRYPT_RC4_ALG_HANDLE,
        BCRYPT_CHACHA20_POLY1305_ALG_HANDLE, BCRYPT_SHA256_ALG_HANDLE, BCRYPT_RSA_ALG_HANDLE, BCRYPT_DSA_ALG_HANDLE,
        BCRYPT_PBKDF2_ALG_HANDLE, BCRYPT_HKDF_ALG_HANDLE
    };
    static const PCSTR Names[] =
    {
        "AES-CBC", "AES-GCM", "3DES", "RC4", "ChaCha20", "SHA-256", "RSA", "DSA", "PBKDF2", "HKDF", "AES key",
        "3DES key", "RSA key", "DH key", "hash"
    };
    UCHAR Secret[24] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    ULONG Index, Property;

    BCryptGenerateSymmetricKey(BCRYPT_AES_CBC_ALG_HANDLE, &Objects[10], NULL, 0, Secret, 16, 0);
    BCryptGenerateSymmetricKey(BCRYPT_3DES_CBC_ALG_HANDLE, &Objects[11], NULL, 0, Secret, 24, 0);
    BCryptGenerateKeyPair(BCRYPT_RSA_ALG_HANDLE, &Objects[12], 1024, 0);
    BCryptFinalizeKeyPair(Objects[12], 0);
    BCryptGenerateKeyPair(BCRYPT_DH_ALG_HANDLE, &Objects[13], 1024, 0);
    BCryptFinalizeKeyPair(Objects[13], 0);
    BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &Objects[14], NULL, 0, NULL, 0, 0);
    for (Index = 0; Index < _countof(Names); Index++)
    {
        ok(Objects[Index] != NULL, "%s: no object\n", Names[Index]);
        for (Property = 0; Objects[Index] && Property < _countof(Properties); Property++)
            CheckSizeQuery(Objects[Index], Names[Index], Properties[Property]);
    }
    for (Index = 10; Index < 14; Index++)
        BCryptDestroyKey(Objects[Index]);
    BCryptDestroyHash(Objects[14]);
}

static void TestFips(void)
{
    BOOLEAN Enabled = FALSE;
    DWORD Old = 0, Size = sizeof(Old), Value;
    BOOL Existed;
    NTSTATUS Status;
    HKEY Key;

    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"System\\CurrentControlSet\\Control\\Lsa\\FIPSAlgorithmPolicy", 0, NULL,
                        0, KEY_READ | KEY_WRITE, NULL, &Key, NULL))
    {
        skip("The policy key cannot be opened\n");
        return;
    }
    Existed = !RegQueryValueExW(Key, L"Enabled", NULL, NULL, (PBYTE)&Old, &Size);
    for (Value = 0; Value < 2; Value++)
    {
        RegSetValueExW(Key, L"Enabled", 0, REG_DWORD, (PBYTE)&Value, sizeof(Value));
        Status = BCryptGetFipsAlgorithmMode(&Enabled);
        ok(Status == STATUS_SUCCESS && Enabled == Value, "Policy %lu: 0x%08lx, mode %u\n", Value, Status, Enabled);
    }
    if (Existed)
        RegSetValueExW(Key, L"Enabled", 0, REG_DWORD, (PBYTE)&Old, sizeof(Old));
    else
        RegDeleteValueW(Key, L"Enabled");
    RegCloseKey(Key);
}

START_TEST(Provider)
{
    TestOpen();
    TestRandom();
    TestFips();
    TestSizeQueries();
}
