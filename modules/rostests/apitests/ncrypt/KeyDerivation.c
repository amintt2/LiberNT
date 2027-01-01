/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for NCryptKeyDerivation, NCryptNotifyChangeKey and NCryptTranslateHandle
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <stdio.h>
#include <wincrypt.h>
#include <ncrypt.h>
#include <bcrypt.h>

/* RFC 6070, PBKDF2 with HMAC-SHA1, password "password", salt "salt" */
static const struct
{
    ULONGLONG Iterations;
    BYTE Key[20];
} Vectors[] =
{
    { 1, { 0x0c, 0x60, 0xc8, 0x0f, 0x96, 0x1f, 0x0e, 0x71, 0xf3, 0xa9,
           0xb5, 0x24, 0xaf, 0x60, 0x12, 0x06, 0x2f, 0xe0, 0x37, 0xa6 } },
    { 4096, { 0x4b, 0x00, 0x79, 0x01, 0xb7, 0x65, 0x48, 0x9a, 0xbe, 0xad,
              0x49, 0xd9, 0x26, 0xf7, 0x21, 0xd0, 0x65, 0xa4, 0x29, 0xc1 } },
};

static
VOID
TestKeyDerivation(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    ULONGLONG Iterations = 1;
    BCryptBuffer Buffers[] =
    {
        { sizeof(BCRYPT_SHA1_ALGORITHM), KDF_HASH_ALGORITHM, (PVOID)BCRYPT_SHA1_ALGORITHM },
        { 4, KDF_SALT, (PVOID)"salt" },
        { sizeof(Iterations), KDF_ITERATION_COUNT, &Iterations },
    };
    BCryptBufferDesc Parameters = { BCRYPTBUFFER_VERSION, ARRAYSIZE(Buffers), Buffers };
    NCRYPT_KEY_HANDLE Key = 0, Rsa = 0;
    SECURITY_STATUS Status;
    BYTE Derived[20];
    DWORD Size;
    ULONG i;

    Status = NCryptCreatePersistedKey(Provider, &Key, NCRYPT_PBKDF2_ALGORITHM, NULL, 0, 0);
    ok(Status == ERROR_SUCCESS, "create: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;

    Status = NCryptFinalizeKey(Key, 0);
    ok(Status != ERROR_SUCCESS, "a key without a secret was finalized\n");
    Status = NCryptSetProperty(Key, NCRYPT_KDF_SECRET_VALUE, (PBYTE)"password", 8, 0);
    ok(Status == ERROR_SUCCESS, "secret: %lx\n", Status);
    Size = 0x5555;
    Status = NCryptKeyDerivation(Key, &Parameters, Derived, sizeof(Derived), &Size, 0);
    ok(Status != ERROR_SUCCESS, "a key was used before NCryptFinalizeKey\n");
    Status = NCryptFinalizeKey(Key, 0);
    ok(Status == ERROR_SUCCESS, "finalize: %lx\n", Status);
    Status = NCryptSetProperty(Key, NCRYPT_KDF_SECRET_VALUE, (PBYTE)"other", 5, 0);
    ok(Status != ERROR_SUCCESS, "the secret of a finished key was replaced\n");

    for (i = 0; i < ARRAYSIZE(Vectors); i++)
    {
        Iterations = Vectors[i].Iterations;
        Size = 0;
        memset(Derived, 0xcc, sizeof(Derived));
        Status = NCryptKeyDerivation(Key, &Parameters, Derived, sizeof(Derived), &Size, 0);
        ok(Status == ERROR_SUCCESS, "vector %lu: %lx\n", i, Status);
        ok(Size == sizeof(Derived), "vector %lu: %lu bytes\n", i, Size);
        ok(!memcmp(Derived, Vectors[i].Key, sizeof(Derived)), "vector %lu: wrong key\n", i);
    }

    Status = NCryptKeyDerivation(Key, NULL, Derived, sizeof(Derived), &Size, 0);
    ok(Status == NTE_INVALID_PARAMETER, "no parameters: %lx\n", Status);
    Status = NCryptKeyDerivation(0, &Parameters, Derived, sizeof(Derived), &Size, 0);
    ok(Status == NTE_INVALID_HANDLE, "no key: %lx\n", Status);
    Status = NCryptKeyDerivation(Provider, &Parameters, Derived, sizeof(Derived), &Size, 0);
    ok(Status == NTE_INVALID_HANDLE, "provider: %lx\n", Status);

    /* The secret never comes out */
    Status = NCryptGetProperty(Key, NCRYPT_KDF_SECRET_VALUE, NULL, 0, &Size, 0);
    ok(Status != ERROR_SUCCESS, "the secret can be read\n");
    Status = NCryptExportKey(Key, 0, BCRYPT_KEY_DATA_BLOB, NULL, NULL, 0, &Size, 0);
    ok(Status != ERROR_SUCCESS, "the secret can be exported\n");
    ok(NCryptFreeObject(Key) == ERROR_SUCCESS, "free failed\n");

    Status = NCryptCreatePersistedKey(Provider, &Rsa, NCRYPT_RSA_ALGORITHM, NULL, 0, 0);
    ok(Status == ERROR_SUCCESS, "RSA: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    ok(NCryptFinalizeKey(Rsa, 0) == ERROR_SUCCESS, "RSA: finalize failed\n");
    Status = NCryptKeyDerivation(Rsa, &Parameters, Derived, sizeof(Derived), &Size, 0);
    ok(Status != ERROR_SUCCESS, "an RSA key derived a key\n");
    NCryptFreeObject(Rsa);
}

static
VOID
TestNotify(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    HANDLE Event = NULL;
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;
    WCHAR Name[64];

    Status = NCryptNotifyChangeKey(0, &Event, NCRYPT_REGISTER_NOTIFY_FLAG);
    ok(Status == NTE_INVALID_HANDLE, "no provider: %lx\n", Status);
    Status = NCryptNotifyChangeKey(Provider, NULL, NCRYPT_REGISTER_NOTIFY_FLAG);
    ok(Status == NTE_INVALID_PARAMETER, "no handle: %lx\n", Status);
    Status = NCryptNotifyChangeKey(Provider, &Event, 0x1000);
    ok(Status == NTE_BAD_FLAGS, "bad flags: %lx\n", Status);

    Status = NCryptNotifyChangeKey(Provider, &Event, NCRYPT_REGISTER_NOTIFY_FLAG);
    ok(Status == ERROR_SUCCESS, "register: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    ok(WaitForSingleObject(Event, 0) == WAIT_TIMEOUT, "signaled without a change\n");

    swprintf(Name, ARRAYSIZE(Name), L"LiberNT.KeyDerivation.%lu", GetCurrentProcessId());
    Status = NCryptCreatePersistedKey(Provider, &Key, NCRYPT_ECDSA_P256_ALGORITHM, Name, 0, NCRYPT_OVERWRITE_KEY_FLAG);
    ok(Status == ERROR_SUCCESS, "create: %lx\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        ok(NCryptFinalizeKey(Key, 0) == ERROR_SUCCESS, "finalize failed\n");
        ok(WaitForSingleObject(Event, 5000) == WAIT_OBJECT_0, "a new key was not reported\n");
        ok(NCryptDeleteKey(Key, 0) == ERROR_SUCCESS, "delete failed\n");
    }
    Status = NCryptNotifyChangeKey(Provider, &Event, NCRYPT_UNREGISTER_NOTIFY_FLAG);
    ok(Status == ERROR_SUCCESS, "unregister: %lx\n", Status);
    ok(Event == INVALID_HANDLE_VALUE, "handle %p\n", Event);
}

static
VOID
TestTranslate(VOID)
{
    BCRYPT_PKCS1_PADDING_INFO Padding = { BCRYPT_SHA1_ALGORITHM };
    BYTE Digest[20], Signature[512], Reversed[512];
    NCRYPT_PROV_HANDLE Provider = 0;
    NCRYPT_KEY_HANDLE Key = 0;
    HCRYPTPROV Legacy = 0;
    HCRYPTKEY LegacyKey = 0;
    HCRYPTHASH Hash = 0;
    SECURITY_STATUS Status;
    DWORD Size, i;

    ok(CryptAcquireContextW(&Legacy, NULL, MS_ENH_RSA_AES_PROV_W, PROV_RSA_AES, CRYPT_VERIFYCONTEXT),
       "no provider: %lu\n", GetLastError());
    ok(CryptGenKey(Legacy, AT_SIGNATURE, (2048 << 16) | CRYPT_EXPORTABLE, &LegacyKey), "no key: %lu\n", GetLastError());
    if (!Legacy || !LegacyKey)
        return;

    Status = NCryptTranslateHandle(&Provider, &Key, Legacy, LegacyKey, 0, 1);
    ok(Status == NTE_BAD_FLAGS, "flags: %lx\n", Status);
    Status = NCryptTranslateHandle(&Provider, NULL, Legacy, LegacyKey, 0, 0);
    ok(Status == NTE_INVALID_PARAMETER, "no key: %lx\n", Status);
    Status = NCryptTranslateHandle(&Provider, &Key, Legacy, LegacyKey, 0, 0);
    ok(Status == ERROR_SUCCESS, "translate: %lx\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        ok(NCryptIsKeyHandle(Key), "no key handle\n");
        ok(Provider != 0, "no provider handle\n");

        /* What the old key signs, the new one verifies */
        ok(CryptCreateHash(Legacy, CALG_SHA1, 0, 0, &Hash), "no hash: %lu\n", GetLastError());
        ok(CryptHashData(Hash, (const BYTE *)"abc", 3, 0), "no data: %lu\n", GetLastError());
        Size = sizeof(Signature);
        ok(CryptSignHashW(Hash, AT_SIGNATURE, NULL, 0, Signature, &Size), "no signature: %lu\n", GetLastError());
        for (i = 0; i < Size && Size <= sizeof(Reversed); i++)
            Reversed[i] = Signature[Size - 1 - i];
        i = sizeof(Digest);
        ok(CryptGetHashParam(Hash, HP_HASHVAL, Digest, &i, 0), "no digest: %lu\n", GetLastError());
        Status = NCryptVerifySignature(Key, &Padding, Digest, sizeof(Digest), Reversed, Size, NCRYPT_PAD_PKCS1_FLAG);
        ok(Status == ERROR_SUCCESS, "verify: %lx\n", Status);
        Digest[0] ^= 1;
        Status = NCryptVerifySignature(Key, &Padding, Digest, sizeof(Digest), Reversed, Size, NCRYPT_PAD_PKCS1_FLAG);
        ok(Status == NTE_BAD_SIGNATURE, "verify a wrong digest: %lx\n", Status);
        CryptDestroyHash(Hash);
        NCryptFreeObject(Key);
        NCryptFreeObject(Provider);
    }
    CryptDestroyKey(LegacyKey);
    CryptReleaseContext(Legacy, 0);
}

START_TEST(KeyDerivation)
{
    NCRYPT_PROV_HANDLE Provider;
    SECURITY_STATUS Status;

    Status = NCryptOpenStorageProvider(&Provider, MS_KEY_STORAGE_PROVIDER, 0);
    ok(Status == ERROR_SUCCESS, "no provider: %lx\n", Status);
    if (Status != ERROR_SUCCESS)
        return;
    TestKeyDerivation(Provider);
    TestNotify(Provider);
    TestTranslate();
    NCryptFreeObject(Provider);
}
