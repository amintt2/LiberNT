/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Tests private key formats, elliptic curve keys and stored properties of the key storage provider
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <winerror.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <ncrypt.h>

#include "PrivateKeys.h"

static const DWORD ExportAll = NCRYPT_ALLOW_EXPORT_FLAG | NCRYPT_ALLOW_PLAINTEXT_EXPORT_FLAG;

static const struct
{
    const WCHAR *Name;
    const WCHAR *Ecdsa;
    const WCHAR *Ecdh;
    const BYTE *Der;
    DWORD DerSize;
    const BYTE *PublicPoint;
    DWORD KeySize;
    DWORD Bits;
} Curves[] =
{
    { L"P-256", BCRYPT_ECDSA_P256_ALGORITHM, BCRYPT_ECDH_P256_ALGORITHM, P256Der, sizeof(P256Der), P256Public, 32, 256 },
    { L"P-384", BCRYPT_ECDSA_P384_ALGORITHM, BCRYPT_ECDH_P384_ALGORITHM, P384Der, sizeof(P384Der), P384Public, 48, 384 },
    { L"P-521", BCRYPT_ECDSA_P521_ALGORITHM, BCRYPT_ECDH_P521_ALGORITHM, P521Der, sizeof(P521Der), P521Public, 66, 521 },
};

static DWORD
GetDword(
    _In_ NCRYPT_HANDLE Handle,
    _In_ const WCHAR *Name)
{
    DWORD Value = 0xdeadbeef, Result = 0;

    NCryptGetProperty(Handle, Name, (BYTE *)&Value, sizeof(Value), &Result, 0);
    return Value;
}

static BOOL
HasString(
    _In_ NCRYPT_HANDLE Handle,
    _In_ const WCHAR *Name,
    _In_ const WCHAR *Expected)
{
    WCHAR Value[64] = L"";
    DWORD Result = 0;

    return !NCryptGetProperty(Handle, Name, (BYTE *)Value, sizeof(Value), &Result, 0) && !wcscmp(Value, Expected);
}

static SECURITY_STATUS
Import(
    _In_ NCRYPT_PROV_HANDLE Provider,
    _In_ const BYTE *Data,
    _In_ DWORD Size,
    _In_opt_ const WCHAR *Password,
    _In_opt_ const WCHAR *Name,
    _Out_ NCRYPT_KEY_HANDLE *Key)
{
    NCryptBuffer Buffers[2];
    NCryptBufferDesc Desc = { NCRYPTBUFFER_VERSION, 0, Buffers };

    if (Password)
    {
        Buffers[Desc.cBuffers].BufferType = NCRYPTBUFFER_PKCS_SECRET;
        Buffers[Desc.cBuffers].cbBuffer = (ULONG)((wcslen(Password) + 1) * sizeof(WCHAR));
        Buffers[Desc.cBuffers++].pvBuffer = (void *)Password;
    }
    if (Name)
    {
        Buffers[Desc.cBuffers].BufferType = NCRYPTBUFFER_PKCS_KEY_NAME;
        Buffers[Desc.cBuffers].cbBuffer = (ULONG)((wcslen(Name) + 1) * sizeof(WCHAR));
        Buffers[Desc.cBuffers++].pvBuffer = (void *)Name;
    }
    *Key = 0;
    return NCryptImportKey(Provider, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, Desc.cBuffers ? &Desc : NULL, Key, (BYTE *)Data,
                           Size, NCRYPT_SILENT_FLAG);
}

static BOOL
SignAndVerify(
    _In_ NCRYPT_KEY_HANDLE Signer,
    _In_ NCRYPT_KEY_HANDLE Verifier,
    _In_ DWORD ExpectedSize)
{
    BYTE Hash[32], Signature[256];
    DWORD Size = 0;

    memset(Hash, 0x31, sizeof(Hash));
    if (NCryptSignHash(Signer, NULL, Hash, sizeof(Hash), Signature, sizeof(Signature), &Size, 0) || Size != ExpectedSize)
        return FALSE;
    if (NCryptVerifySignature(Verifier, NULL, Hash, sizeof(Hash), Signature, Size, 0))
        return FALSE;
    Hash[5] ^= 1;
    return NCryptVerifySignature(Verifier, NULL, Hash, sizeof(Hash), Signature, Size, 0) == NTE_BAD_SIGNATURE;
}

static void
TestAlgorithms(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    static const struct
    {
        const WCHAR *Name;
        const WCHAR *Group;
        DWORD Bits;
        DWORD SignatureSize;
    } Tests[] =
    {
        { BCRYPT_ECDSA_P256_ALGORITHM, L"ECDSA", 256, 64 },
        { BCRYPT_ECDSA_P384_ALGORITHM, L"ECDSA", 384, 96 },
        { BCRYPT_ECDSA_P521_ALGORITHM, L"ECDSA", 521, 132 },
        { BCRYPT_ECDH_P256_ALGORITHM, L"ECDH", 256, 0 },
        { BCRYPT_ECDH_P384_ALGORITHM, L"ECDH", 384, 0 },
        { BCRYPT_ECDH_P521_ALGORITHM, L"ECDH", 521, 0 },
        { BCRYPT_DSA_ALGORITHM, L"DSA", 1024, 40 },
    };
    NCryptAlgorithmName *List = NULL;
    NCRYPT_KEY_HANDLE Key, Opened;
    SECURITY_STATUS Status;
    DWORD Count = 0, i, j;
    WCHAR Name[96];

    Status = NCryptEnumAlgorithms(Provider, 0, &Count, &List, 0);
    ok(Status == ERROR_SUCCESS, "enumeration: %#lx\n", Status);
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        ok(NCryptIsAlgSupported(Provider, Tests[i].Name, 0) == ERROR_SUCCESS, "%ls is not supported\n", Tests[i].Name);
        for (j = 0; j < Count && wcscmp(List[j].pszName, Tests[i].Name); j++)
            ;
        ok(j < Count, "%ls is not enumerated\n", Tests[i].Name);

        swprintf(Name, ARRAYSIZE(Name), L"LiberNT.PrivateKeys.%ls.%lu", Tests[i].Name, GetCurrentProcessId());
        Status = NCryptCreatePersistedKey(Provider, &Key, Tests[i].Name, Name, 0, NCRYPT_OVERWRITE_KEY_FLAG);
        ok(Status == ERROR_SUCCESS, "%ls: create: %#lx\n", Tests[i].Name, Status);
        if (Status)
            continue;
        Status = NCryptFinalizeKey(Key, 0);
        ok(Status == ERROR_SUCCESS, "%ls: finalize: %#lx\n", Tests[i].Name, Status);
        Status = NCryptOpenKey(Provider, &Opened, Name, 0, 0);
        ok(Status == ERROR_SUCCESS, "%ls: open: %#lx\n", Tests[i].Name, Status);
        if (Status == ERROR_SUCCESS)
        {
            ok(HasString(Opened, NCRYPT_ALGORITHM_PROPERTY, Tests[i].Name), "%ls: other algorithm after opening\n",
               Tests[i].Name);
            ok(HasString(Opened, NCRYPT_ALGORITHM_GROUP_PROPERTY, Tests[i].Group), "%ls: other group after opening\n",
               Tests[i].Name);
            ok(GetDword(Opened, NCRYPT_LENGTH_PROPERTY) == Tests[i].Bits, "%ls: length %lu\n", Tests[i].Name,
               GetDword(Opened, NCRYPT_LENGTH_PROPERTY));
            if (Tests[i].SignatureSize && wcscmp(Tests[i].Name, BCRYPT_DSA_ALGORITHM))
                ok(SignAndVerify(Opened, Key, Tests[i].SignatureSize), "%ls: the opened key is another key\n",
                   Tests[i].Name);
            NCryptFreeObject(Opened);
        }
        ok(NCryptDeleteKey(Key, 0) == ERROR_SUCCESS, "%ls: delete failed\n", Tests[i].Name);
    }
    NCryptFreeBuffer(List);
    ok(NCryptIsAlgSupported(Provider, BCRYPT_SHA256_ALGORITHM, 0) == NTE_NOT_SUPPORTED, "SHA256 is supported\n");
}

static void
TestCurveKeys(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    BYTE Blob[512], Der[1024];
    BCRYPT_ECCKEY_BLOB *Header = (BCRYPT_ECCKEY_BLOB *)Blob;
    NCRYPT_KEY_HANDLE Key, Copy;
    SECURITY_STATUS Status;
    DWORD i, Size, DerSize;

    for (i = 0; i < ARRAYSIZE(Curves); i++)
    {
        /* the encoded key has no public point: the provider computes it */
        Status = Import(Provider, Curves[i].Der, Curves[i].DerSize, NULL, NULL, &Key);
        ok(Status == ERROR_SUCCESS, "%ls: import: %#lx\n", Curves[i].Name, Status);
        if (Status)
            continue;
        ok(HasString(Key, NCRYPT_ALGORITHM_PROPERTY, Curves[i].Ecdh), "%ls: a key without usage is not ECDH\n",
           Curves[i].Name);
        Size = 0;
        Status = NCryptExportKey(Key, 0, BCRYPT_ECCPUBLIC_BLOB, NULL, Blob, sizeof(Blob), &Size, 0);
        ok(Status == ERROR_SUCCESS && Size == sizeof(*Header) + Curves[i].KeySize * 2 &&
           !memcmp(Header + 1, Curves[i].PublicPoint, Curves[i].KeySize * 2),
           "%ls: wrong public point: %#lx size %lu\n", Curves[i].Name, Status, Size);
        ok(SignAndVerify(Key, Key, Curves[i].KeySize * 2), "%ls: the ECDH key does not sign\n", Curves[i].Name);

        Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, Der, sizeof(Der), &DerSize, 0);
        ok(Status == NTE_NOT_SUPPORTED, "%ls: export without the policy: %#lx\n", Curves[i].Name, Status);
        NCryptFreeObject(Key);

        /* an ECDSA key comes back as an ECDSA key */
        Status = NCryptCreatePersistedKey(Provider, &Key, Curves[i].Ecdsa, NULL, 0, 0);
        if (Status)
            continue;
        NCryptSetProperty(Key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&ExportAll, sizeof(ExportAll), 0);
        NCryptFinalizeKey(Key, 0);
        DerSize = 0;
        Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, NULL, 0, &DerSize, 0);
        ok(Status == ERROR_SUCCESS && DerSize, "%ls: export size: %#lx\n", Curves[i].Name, Status);
        Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, Der, DerSize - 1, &Size, 0);
        ok(Status == NTE_BUFFER_TOO_SMALL && Size == DerSize, "%ls: small buffer: %#lx\n", Curves[i].Name, Status);
        Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, Der, sizeof(Der), &Size, 0);
        ok(Status == ERROR_SUCCESS && Size == DerSize, "%ls: export: %#lx\n", Curves[i].Name, Status);
        Status = Import(Provider, Der, DerSize, NULL, NULL, &Copy);
        ok(Status == ERROR_SUCCESS, "%ls: import of the export: %#lx\n", Curves[i].Name, Status);
        if (Status == ERROR_SUCCESS)
        {
            ok(HasString(Copy, NCRYPT_ALGORITHM_PROPERTY, Curves[i].Ecdsa), "%ls: the copy is not ECDSA\n",
               Curves[i].Name);
            ok(SignAndVerify(Copy, Key, Curves[i].KeySize * 2), "%ls: the copy is another key\n", Curves[i].Name);
            NCryptFreeObject(Copy);
        }
        NCryptFreeObject(Key);
    }
}

static void
TestRsaKey(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    BCRYPT_OAEP_PADDING_INFO Oaep = { BCRYPT_SHA256_ALGORITHM, NULL, 0 };
    BYTE Der[1024], Cipher[256], Plain[256];
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;
    DWORD Size = 0, PlainSize = 0;

    Status = Import(Provider, RsaDer, sizeof(RsaDer), NULL, NULL, &Key);
    ok(Status == ERROR_SUCCESS, "RSA import: %#lx\n", Status);
    if (Status)
        return;
    ok(GetDword(Key, NCRYPT_LENGTH_PROPERTY) == 1024 && GetDword(Key, NCRYPT_BLOCK_LENGTH_PROPERTY) == 128,
       "RSA length %lu\n", GetDword(Key, NCRYPT_LENGTH_PROPERTY));
    NCryptSetProperty(Key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&ExportAll, sizeof(ExportAll), 0);
    Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, Der, sizeof(Der), &Size, 0);
    ok(Status == ERROR_SUCCESS && Size == sizeof(RsaDer) && !memcmp(Der, RsaDer, sizeof(RsaDer)),
       "RSA export differs from the import: %#lx size %lu\n", Status, Size);

    Status = NCryptEncrypt(Key, (BYTE *)"LiberNT", 7, &Oaep, Cipher, sizeof(Cipher), &Size, NCRYPT_PAD_OAEP_FLAG);
    ok(Status == ERROR_SUCCESS && Size == 128, "OAEP encrypt: %#lx size %lu\n", Status, Size);
    Status = NCryptDecrypt(Key, Cipher, Size, &Oaep, Plain, sizeof(Plain), &PlainSize, NCRYPT_PAD_OAEP_FLAG);
    ok(Status == ERROR_SUCCESS && PlainSize == 7 && !memcmp(Plain, "LiberNT", 7), "OAEP decrypt: %#lx\n", Status);
    NCryptFreeObject(Key);

    Status = NCryptCreatePersistedKey(Provider, &Key, BCRYPT_RSA_ALGORITHM, NULL, 0, 0);
    if (Status)
        return;
    Size = 2048;
    NCryptSetProperty(Key, NCRYPT_LENGTH_PROPERTY, (BYTE *)&Size, sizeof(Size), 0);
    NCryptFinalizeKey(Key, 0);
    ok(GetDword(Key, NCRYPT_BLOCK_LENGTH_PROPERTY) == 256, "block length of a 2048-bit key: %lu\n",
       GetDword(Key, NCRYPT_BLOCK_LENGTH_PROPERTY));
    NCryptFreeObject(Key);
}

static void
TestEncryptedKeys(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    static const struct
    {
        const char *Name;
        const BYTE *Data;
        DWORD Size;
    } Tests[] =
    {
        { "PBE-SHA1-3DES", P256Pbe3Des, sizeof(P256Pbe3Des) },
        { "PBES2 SHA-256 AES-256", P256Pbes2Aes, sizeof(P256Pbes2Aes) },
        { "PBES2 SHA-1 3DES", P256Pbes2Des, sizeof(P256Pbes2Des) },
    };
    struct
    {
        CRYPT_PKCS12_PBE_PARAMS Params;
        BYTE Salt[8];
    } Pbe = { { 3000, 8 }, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    NCryptBuffer Buffers[3];
    NCryptBufferDesc Desc = { NCRYPTBUFFER_VERSION, ARRAYSIZE(Buffers), Buffers };
    DWORD i, Size, Policy = NCRYPT_ALLOW_EXPORT_FLAG;
    BYTE Blob[256], Der[512];
    NCRYPT_KEY_HANDLE Key, Copy;
    SECURITY_STATUS Status;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Status = Import(Provider, Tests[i].Data, Tests[i].Size, L"LiberNT", NULL, &Key);
        ok(Status == ERROR_SUCCESS, "%s: import: %#lx\n", Tests[i].Name, Status);
        if (Status == ERROR_SUCCESS)
        {
            Status = NCryptExportKey(Key, 0, BCRYPT_ECCPUBLIC_BLOB, NULL, Blob, sizeof(Blob), &Size, 0);
            ok(Status == ERROR_SUCCESS && !memcmp(Blob + sizeof(BCRYPT_ECCKEY_BLOB), P256Public, 64), "%s: wrong key\n",
               Tests[i].Name);
            NCryptFreeObject(Key);
        }
        Status = Import(Provider, Tests[i].Data, Tests[i].Size, L"libernt", NULL, &Key);
        ok(Status != ERROR_SUCCESS && !Key, "%s: a wrong password imports\n", Tests[i].Name);
        Status = Import(Provider, Tests[i].Data, Tests[i].Size, NULL, NULL, &Key);
        ok(Status != ERROR_SUCCESS && !Key, "%s: no password imports\n", Tests[i].Name);
    }

    Status = Import(Provider, P256Der, sizeof(P256Der), NULL, NULL, &Key);
    if (Status)
        return;
    NCryptSetProperty(Key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&Policy, sizeof(Policy), 0);
    Buffers[0].BufferType = NCRYPTBUFFER_PKCS_ALG_OID;
    Buffers[0].cbBuffer = sizeof(szOID_PKCS_12_pbeWithSHA1And3KeyTripleDES);
    Buffers[0].pvBuffer = (void *)szOID_PKCS_12_pbeWithSHA1And3KeyTripleDES;
    Buffers[1].BufferType = NCRYPTBUFFER_PKCS_ALG_PARAM;
    Buffers[1].cbBuffer = sizeof(Pbe);
    Buffers[1].pvBuffer = &Pbe;
    Buffers[2].BufferType = NCRYPTBUFFER_PKCS_SECRET;
    Buffers[2].cbBuffer = sizeof(L"secret");
    Buffers[2].pvBuffer = L"secret";
    Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, NULL, Der, sizeof(Der), &Size, 0);
    ok(Status == NTE_NOT_SUPPORTED, "plain export with the encrypted policy: %#lx\n", Status);
    Size = 0;
    Status = NCryptExportKey(Key, 0, NCRYPT_PKCS8_PRIVATE_KEY_BLOB, &Desc, Der, sizeof(Der), &Size, 0);
    ok(Status == ERROR_SUCCESS && Size, "encrypted export: %#lx\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        Status = Import(Provider, Der, Size, L"secret", NULL, &Copy);
        ok(Status == ERROR_SUCCESS, "import of the encrypted export: %#lx\n", Status);
        if (Status == ERROR_SUCCESS)
        {
            ok(SignAndVerify(Copy, Key, 64), "the encrypted export holds another key\n");
            NCryptFreeObject(Copy);
        }
    }
    NCryptFreeObject(Key);
}

static void
TestDamagedKeys(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    BYTE Der[sizeof(RsaDer) + 1];
    NCRYPT_KEY_HANDLE Key;
    DWORD Size, Accepted = 0;

    /* every truncation fails, and so does a byte behind the end */
    for (Size = 1; Size < sizeof(RsaDer); Size++)
    {
        if (Import(Provider, RsaDer, Size, NULL, NULL, &Key) == ERROR_SUCCESS)
        {
            Accepted++;
            NCryptFreeObject(Key);
        }
    }
    ok(!Accepted, "%lu truncated keys were accepted\n", Accepted);
    memcpy(Der, RsaDer, sizeof(RsaDer));
    Der[sizeof(RsaDer)] = 0;
    ok(Import(Provider, Der, sizeof(Der), NULL, NULL, &Key) == NTE_BAD_DATA, "trailing data was accepted\n");
}

static void
TestCipherBlob(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    /* FIPS 197 appendix C.1 key; the expected block is AES-128 of the appendix's plain text */
    static const BYTE Expected[] =
    {
        0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a
    };
    struct
    {
        NCRYPT_KEY_BLOB_HEADER Header;
        WCHAR Name[4];
        BYTE Key[16];
    } Blob = { { sizeof(NCRYPT_KEY_BLOB_HEADER), NCRYPT_CIPHER_KEY_BLOB_MAGIC, 4 * sizeof(WCHAR), 16 }, L"AES" }, Copy;
    BYTE Plain[16], Output[16], Iv[16] = { 0 };
    NCRYPT_CIPHER_PADDING_INFO Info = { sizeof(Info), NCRYPT_CIPHER_NO_PADDING_FLAG, Iv, sizeof(Iv), NULL, 0 };
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;
    DWORD i, Size = 0;

    for (i = 0; i < 16; i++)
    {
        Blob.Key[i] = (BYTE)i;
        Plain[i] = (BYTE)(i * 0x11);
    }
    Status = NCryptImportKey(Provider, 0, NCRYPT_CIPHER_KEY_BLOB, NULL, &Key, (BYTE *)&Blob, sizeof(Blob), 0);
    ok(Status == ERROR_SUCCESS, "cipher blob import: %#lx\n", Status);
    if (Status == ERROR_SUCCESS)
    {
        ok(GetDword(Key, NCRYPT_LENGTH_PROPERTY) == 128, "length %lu\n", GetDword(Key, NCRYPT_LENGTH_PROPERTY));
        Status = NCryptEncrypt(Key, Plain, sizeof(Plain), &Info, Output, sizeof(Output), &Size, NCRYPT_PAD_CIPHER_FLAG);
        ok(Status == ERROR_SUCCESS && Size == 16 && !memcmp(Output, Expected, 16), "encrypt: %#lx\n", Status);
        Status = NCryptExportKey(Key, 0, NCRYPT_CIPHER_KEY_BLOB, NULL, (BYTE *)&Copy, sizeof(Copy), &Size, 0);
        ok(Status == NTE_NOT_SUPPORTED, "export without the policy: %#lx\n", Status);
        NCryptSetProperty(Key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&ExportAll, sizeof(ExportAll), 0);
        Status = NCryptExportKey(Key, 0, NCRYPT_CIPHER_KEY_BLOB, NULL, (BYTE *)&Copy, sizeof(Copy), &Size, 0);
        ok(Status == ERROR_SUCCESS && Size == sizeof(Blob) && !memcmp(&Copy, &Blob, sizeof(Blob)), "export: %#lx\n",
           Status);
        NCryptFreeObject(Key);
    }
    Blob.Header.cbKeyData = 0xfffffff0;
    Status = NCryptImportKey(Provider, 0, NCRYPT_CIPHER_KEY_BLOB, NULL, &Key, (BYTE *)&Blob, sizeof(Blob), 0);
    ok(Status != ERROR_SUCCESS, "a key longer than its blob was accepted\n");
}

static void
TestStoredProperties(
    _In_ NCRYPT_PROV_HANDLE Provider)
{
    static const WCHAR Custom[] = L"LiberNT.Property";
    NCRYPT_UI_POLICY Policy = { 1, 0, L"title", NULL, L"description" }, *Read;
    BYTE Value[] = { 1, 0, 2, 3, 0xff }, Buffer[256];
    WCHAR Name[64], Title[] = L"title";
    NCRYPT_KEY_HANDLE Key;
    SECURITY_STATUS Status;
    DWORD Size = 0;

    swprintf(Name, ARRAYSIZE(Name), L"LiberNT.PrivateKeys.Property.%lu", GetCurrentProcessId());
    Status = Import(Provider, P256Der, sizeof(P256Der), NULL, Name, &Key);
    ok(Status == ERROR_SUCCESS, "named import: %#lx\n", Status);
    if (Status)
        return;
    Status = NCryptSetProperty(Key, Custom, Value, sizeof(Value), NCRYPT_PERSIST_FLAG | NCRYPT_PERSIST_ONLY_FLAG);
    ok(Status == ERROR_SUCCESS, "custom property: %#lx\n", Status);
    Status = NCryptSetProperty(Key, NCRYPT_USE_CONTEXT_PROPERTY, (BYTE *)L"context", sizeof(L"context"),
                               NCRYPT_PERSIST_FLAG);
    ok(Status == ERROR_SUCCESS, "use context: %#lx\n", Status);

    /* the provider keeps its own copy of the strings */
    Policy.pszCreationTitle = Title;
    Status = NCryptSetProperty(Key, NCRYPT_UI_POLICY_PROPERTY, (BYTE *)&Policy, sizeof(Policy), 0);
    ok(Status == ERROR_SUCCESS, "UI policy: %#lx\n", Status);
    Title[0] = L'x';
    Status = NCryptGetProperty(Key, NCRYPT_UI_POLICY_PROPERTY, Buffer, sizeof(Buffer), &Size, 0);
    Read = (NCRYPT_UI_POLICY *)Buffer;
    ok(Status == ERROR_SUCCESS && !wcscmp(Read->pszCreationTitle, L"title") && !Read->pszFriendlyName &&
       !wcscmp(Read->pszDescription, L"description"), "UI policy read: %#lx\n", Status);
    NCryptFreeObject(Key);

    Status = NCryptOpenKey(Provider, &Key, Name, 0, 0);
    ok(Status == ERROR_SUCCESS, "open: %#lx\n", Status);
    if (Status)
        return;
    Size = 0;
    Status = NCryptGetProperty(Key, Custom, Buffer, sizeof(Buffer), &Size, NCRYPT_PERSIST_ONLY_FLAG);
    ok(Status == ERROR_SUCCESS && Size == sizeof(Value) && !memcmp(Buffer, Value, Size),
       "custom property after opening: %#lx size %lu\n", Status, Size);
    ok(HasString(Key, NCRYPT_USE_CONTEXT_PROPERTY, L"context"), "the use context was not stored\n");
    ok(SignAndVerify(Key, Key, 64), "the key was damaged by the property\n");
    Status = NCryptSetProperty(Key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&ExportAll, sizeof(ExportAll), 0);
    ok(Status != ERROR_SUCCESS, "a stored key became exportable\n");
    ok(NCryptDeleteKey(Key, 0) == ERROR_SUCCESS, "delete failed\n");
}

START_TEST(PrivateKeys)
{
    NCRYPT_PROV_HANDLE Provider;
    SECURITY_STATUS Status;

    Status = NCryptOpenStorageProvider(&Provider, MS_KEY_STORAGE_PROVIDER, 0);
    ok(Status == ERROR_SUCCESS, "no software key storage provider: %#lx\n", Status);
    if (Status)
        return;
    TestAlgorithms(Provider);
    TestCurveKeys(Provider);
    TestRsaKey(Provider);
    TestEncryptedKeys(Provider);
    TestDamagedKeys(Provider);
    TestCipherBlob(Provider);
    TestStoredProperties(Provider);
    NCryptFreeObject(Provider);
}
