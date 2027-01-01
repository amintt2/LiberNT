/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Test key identifiers, async handles, encrypted PKCS #8 keys and the PFX password check
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <apitest.h>
#include <winuser.h>
#include <wincrypt.h>
#include "KeyIdentifier.h"

#define USER_PROPERTY (CERT_FIRST_USER_PROP_ID + 5)

static BYTE IdentifierData[] = { 0x4c, 0x4e, 0x54, 0x00, 0xff, 0x10, 0x20, 0x30, 0x40, 0x50 };
static const CRYPT_HASH_BLOB Identifier = { sizeof(IdentifierData), IdentifierData };

typedef struct _FOUND
{
    ULONG Calls;
    ULONG Properties;
    BOOL Provider;
    BOOL User;
} FOUND;

static
BOOL
WINAPI
CountProperty(const CRYPT_HASH_BLOB *KeyIdentifier, DWORD Flags, PVOID Reserved, PVOID Argument, DWORD Count,
              DWORD *Ids, PVOID *Data, DWORD *Sizes)
{
    FOUND *Found = Argument;
    DWORD i;

    if (KeyIdentifier->cbData != Identifier.cbData ||
        memcmp(KeyIdentifier->pbData, Identifier.pbData, Identifier.cbData))
        return TRUE;
    Found->Calls++;
    Found->Properties += Count;
    for (i = 0; i < Count; i++)
    {
        if (Ids[i] == CERT_KEY_PROV_INFO_PROP_ID)
            Found->Provider = !wcscmp(((CRYPT_KEY_PROV_INFO *)Data[i])->pwszContainerName, L"container");
        if (Ids[i] == USER_PROPERTY)
            Found->User = Sizes[i] == 3 && !memcmp(Data[i], "abc", 3);
    }
    return TRUE;
}

static
VOID
TestProperties(VOID)
{
    BYTE ParameterData[] = { 1, 2, 3 }, Buffer[512];
    CRYPT_KEY_PROV_PARAM Parameter = { 7, ParameterData, sizeof(ParameterData), 9 };
    CRYPT_KEY_PROV_INFO Info = { (LPWSTR)L"container", (LPWSTR)L"provider", PROV_RSA_FULL, 0, 1, &Parameter,
                                 AT_SIGNATURE };
    CRYPT_KEY_PROV_INFO *Result = (PVOID)Buffer, *Allocated = NULL;
    CRYPT_DATA_BLOB Blob = { 3, (PBYTE)"abc" };
    FOUND Found = { 0 };
    DWORD Size = 0, Needed;
    BOOL Ret;

    CryptSetKeyIdentifierProperty(&Identifier, 0, CRYPT_KEYID_DELETE_FLAG, NULL, NULL, NULL);
    SetLastError(0xdeadbeef);
    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, NULL, &Size);
    ok(!Ret && GetLastError() == CRYPT_E_NOT_FOUND, "returned %d, error 0x%lx\n", Ret, GetLastError());

    Ret = CryptSetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, &Info);
    ok(Ret, "CryptSetKeyIdentifierProperty failed with 0x%lx\n", GetLastError());
    Ret = CryptSetKeyIdentifierProperty(&Identifier, USER_PROPERTY, CRYPT_KEYID_SET_NEW_FLAG, NULL, NULL, &Blob);
    ok(Ret, "CryptSetKeyIdentifierProperty failed with 0x%lx\n", GetLastError());
    SetLastError(0xdeadbeef);
    Ret = CryptSetKeyIdentifierProperty(&Identifier, USER_PROPERTY, CRYPT_KEYID_SET_NEW_FLAG, NULL, NULL, &Blob);
    ok(!Ret && GetLastError() == CRYPT_E_EXISTS, "returned %d, error 0x%lx\n", Ret, GetLastError());

    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, NULL, &Size);
    ok(Ret && Size > sizeof(Info) && Size <= sizeof(Buffer), "returned %d, size %lu\n", Ret, Size);
    Needed = Size;
    Size = Needed - 1;
    SetLastError(0xdeadbeef);
    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, Buffer, &Size);
    ok(!Ret && GetLastError() == ERROR_MORE_DATA && Size == Needed, "returned %d, error 0x%lx, size %lu\n", Ret,
       GetLastError(), Size);
    Size = sizeof(Buffer);
    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, Buffer, &Size);
    ok(Ret, "CryptGetKeyIdentifierProperty failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok((PBYTE)Result->pwszContainerName > Buffer && (PBYTE)Result->pwszContainerName < Buffer + Size,
           "the name is outside of the buffer\n");
        ok(!wcscmp(Result->pwszContainerName, L"container"), "container %ls\n", Result->pwszContainerName);
        ok(!wcscmp(Result->pwszProvName, L"provider"), "provider %ls\n", Result->pwszProvName);
        ok(Result->dwProvType == PROV_RSA_FULL && Result->dwKeySpec == AT_SIGNATURE, "type %lu, key %lu\n",
           Result->dwProvType, Result->dwKeySpec);
        ok(Result->cProvParam == 1 && Result->rgProvParam[0].dwParam == 7 && Result->rgProvParam[0].dwFlags == 9 &&
           Result->rgProvParam[0].cbData == 3 && !memcmp(Result->rgProvParam[0].pbData, ParameterData, 3),
           "wrong parameter\n");
    }
    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, CRYPT_KEYID_ALLOC_FLAG, NULL, NULL,
                                        &Allocated, &Size);
    ok(Ret && Allocated && !wcscmp(Allocated->pwszProvName, L"provider"), "returned %d\n", Ret);
    LocalFree(Allocated);

    Ret = CryptEnumKeyIdentifierProperties(NULL, 0, 0, NULL, NULL, &Found, CountProperty);
    ok(Ret, "CryptEnumKeyIdentifierProperties failed with 0x%lx\n", GetLastError());
    ok(Found.Calls == 1 && Found.Properties == 2 && Found.Provider && Found.User, "%lu calls, %lu properties\n",
       Found.Calls, Found.Properties);
    memset(&Found, 0, sizeof(Found));
    Ret = CryptEnumKeyIdentifierProperties(&Identifier, USER_PROPERTY, 0, NULL, NULL, &Found, CountProperty);
    ok(Ret && Found.Calls == 1 && Found.Properties == 1 && Found.User, "%lu calls, %lu properties\n", Found.Calls,
       Found.Properties);

    Ret = CryptSetKeyIdentifierProperty(&Identifier, USER_PROPERTY, 0, NULL, NULL, NULL);
    ok(Ret, "deleting the property failed with 0x%lx\n", GetLastError());
    Ret = CryptGetKeyIdentifierProperty(&Identifier, USER_PROPERTY, 0, NULL, NULL, NULL, &Size);
    ok(!Ret, "the property is still there\n");
    Ret = CryptSetKeyIdentifierProperty(&Identifier, 0, CRYPT_KEYID_DELETE_FLAG, NULL, NULL, NULL);
    ok(Ret, "deleting the identifier failed with 0x%lx\n", GetLastError());
    Ret = CryptGetKeyIdentifierProperty(&Identifier, CERT_KEY_PROV_INFO_PROP_ID, 0, NULL, NULL, NULL, &Size);
    ok(!Ret, "the identifier is still there\n");
}

static ULONG FreeCount;
static PVOID FreedValue;

static
VOID
WINAPI
FreeParameter(LPSTR Oid, PVOID Value)
{
    FreeCount++;
    FreedValue = Value;
}

static
VOID
TestAsync(VOID)
{
    PFN_CRYPT_ASYNC_PARAM_FREE_FUNC Free = NULL;
    CHAR Oid[] = "1.2.3", SameOid[] = "1.2.3";
    HCRYPTASYNC Async = NULL;
    PVOID Value = NULL;

    ok(CryptCreateAsyncHandle(0, &Async) && Async, "CryptCreateAsyncHandle failed with 0x%lx\n", GetLastError());
    if (!Async)
        return;
    ok(CryptSetAsyncParam(Async, Oid, &FreeCount, FreeParameter), "CryptSetAsyncParam failed\n");
    ok(CryptSetAsyncParam(Async, MAKEINTRESOURCEA(1), &FreedValue, FreeParameter), "CryptSetAsyncParam failed\n");
    ok(CryptGetAsyncParam(Async, SameOid, &Value, &Free) && Value == &FreeCount && Free == FreeParameter,
       "value %p, function %p\n", Value, Free);
    ok(CryptGetAsyncParam(Async, MAKEINTRESOURCEA(1), &Value, NULL) && Value == &FreedValue, "value %p\n", Value);
    ok(!CryptGetAsyncParam(Async, MAKEINTRESOURCEA(2), &Value, NULL) && !Value, "value %p\n", Value);
    ok(CryptSetAsyncParam(Async, SameOid, NULL, NULL), "removing the parameter failed\n");
    ok(FreeCount == 1 && FreedValue == &FreeCount, "%lu freed, last %p\n", FreeCount, FreedValue);
    ok(!CryptGetAsyncParam(Async, Oid, &Value, NULL), "the parameter is still there\n");
    ok(CryptCloseAsyncHandle(Async), "CryptCloseAsyncHandle failed\n");
    ok(FreeCount == 2, "%lu freed\n", FreeCount);
}

/* The "encryption" of the test: each byte is changed with 0x5a. */
static
BOOL
WINAPI
DecryptKey(CRYPT_ALGORITHM_IDENTIFIER Algorithm, CRYPT_DATA_BLOB Encrypted, PBYTE Plain, DWORD *Size, PVOID Argument)
{
    DWORD i;

    ok(!strcmp(Algorithm.pszObjId, "1.2.3.4"), "algorithm %s\n", Algorithm.pszObjId);
    if (*(PBOOL)Argument)
    {
        SetLastError(ERROR_INVALID_PASSWORD);
        return FALSE;
    }
    for (i = 0; Plain && i < Encrypted.cbData; i++)
        Plain[i] = Encrypted.pbData[i] ^ 0x5a;
    *Size = Encrypted.cbData;
    return TRUE;
}

static
BOOL
ExportPublic(HCRYPTPROV Provider, BYTE Blob[1024], DWORD *Size)
{
    HCRYPTKEY Key;
    BOOL Ret;

    if (!CryptGetUserKey(Provider, AT_KEYEXCHANGE, &Key))
        return FALSE;
    *Size = 1024;
    Ret = CryptExportKey(Key, 0, PUBLICKEYBLOB, 0, Blob, Size);
    CryptDestroyKey(Key);
    return Ret;
}

static
VOID
TestEncryptedKey(VOID)
{
    CRYPT_ALGORITHM_IDENTIFIER Algorithm = { (LPSTR)"1.2.3.4" };
    CRYPT_DATA_BLOB Encrypted = { 0 };
    CRYPT_DER_BLOB Parts[2] = { { 0 } };
    CRYPT_SEQUENCE_OF_ANY Sequence = { 2, Parts };
    CRYPT_PKCS8_IMPORT_PARAMS Import = { { 0 } };
    HCRYPTPROV Provider = 0, Imported = 0;
    BYTE Before[1024], After[1024];
    DWORD Size = 0, BeforeSize, AfterSize, i;
    HCRYPTKEY Key = 0;
    BOOL Refuse = FALSE, Ret;

    Ret = CryptAcquireContextW(&Provider, NULL, MS_ENHANCED_PROV_W, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT) &&
          CryptGenKey(Provider, AT_KEYEXCHANGE, 1024 << 16 | CRYPT_EXPORTABLE, &Key);
    ok(Ret, "no key, error 0x%lx\n", GetLastError());
    if (!Ret)
        return;
    CryptDestroyKey(Key);
    Ret = CryptExportPKCS8(Provider, AT_KEYEXCHANGE, (LPSTR)szOID_RSA_RSA, 0, NULL, NULL, &Encrypted.cbData);
    ok(Ret, "CryptExportPKCS8 failed with 0x%lx\n", GetLastError());
    Encrypted.pbData = LocalAlloc(LPTR, Encrypted.cbData);
    Ret = CryptExportPKCS8(Provider, AT_KEYEXCHANGE, (LPSTR)szOID_RSA_RSA, 0, NULL, Encrypted.pbData,
                           &Encrypted.cbData);
    ok(Ret, "CryptExportPKCS8 failed with 0x%lx\n", GetLastError());
    for (i = 0; i < Encrypted.cbData; i++)
        Encrypted.pbData[i] ^= 0x5a;
    Ret = CryptEncodeObjectEx(X509_ASN_ENCODING, X509_ALGORITHM_IDENTIFIER, &Algorithm, CRYPT_ENCODE_ALLOC_FLAG, NULL,
                              &Parts[0].pbData, &Parts[0].cbData) &&
          CryptEncodeObjectEx(X509_ASN_ENCODING, X509_OCTET_STRING, &Encrypted, CRYPT_ENCODE_ALLOC_FLAG, NULL,
                              &Parts[1].pbData, &Parts[1].cbData) &&
          CryptEncodeObjectEx(X509_ASN_ENCODING, X509_SEQUENCE_OF_ANY, &Sequence, CRYPT_ENCODE_ALLOC_FLAG, NULL,
                              &Import.PrivateKey.pbData, &Size);
    ok(Ret, "no encrypted key, error 0x%lx\n", GetLastError());
    Import.PrivateKey.cbData = Size;

    Ret = CryptImportPKCS8(Import, CRYPT_EXPORTABLE, &Imported, NULL);
    ok(!Ret, "an encrypted key is imported without a function\n");
    Import.pDecryptPrivateKeyFunc = DecryptKey;
    Import.pVoidDecryptFunc = &Refuse;
    Ret = CryptImportPKCS8(Import, CRYPT_EXPORTABLE, &Imported, NULL);
    ok(Ret, "CryptImportPKCS8 failed with 0x%lx\n", GetLastError());
    if (Ret)
    {
        ok(ExportPublic(Provider, Before, &BeforeSize) && ExportPublic(Imported, After, &AfterSize) &&
           BeforeSize == AfterSize && !memcmp(Before, After, BeforeSize), "another key is imported\n");
        CryptReleaseContext(Imported, 0);
    }
    Refuse = TRUE;
    SetLastError(0xdeadbeef);
    Ret = CryptImportPKCS8(Import, CRYPT_EXPORTABLE, &Imported, NULL);
    ok(!Ret && GetLastError() == ERROR_INVALID_PASSWORD, "returned %d, error 0x%lx\n", Ret, GetLastError());
    LocalFree(Import.PrivateKey.pbData);
    LocalFree(Parts[0].pbData);
    LocalFree(Parts[1].pbData);
    LocalFree(Encrypted.pbData);
    CryptReleaseContext(Provider, 0);
}

static
VOID
TestPassword(VOID)
{
    CRYPT_DATA_BLOB Blob = { sizeof(Pfx), (PBYTE)Pfx };
    BYTE Changed[sizeof(Pfx)];

    ok(PFXVerifyPassword(&Blob, L"secret", 0), "the right password is refused, error 0x%lx\n", GetLastError());
    ok(!PFXVerifyPassword(&Blob, L"Secret", 0), "a wrong password is accepted\n");
    ok(!PFXVerifyPassword(&Blob, L"", 0), "an empty password is accepted\n");
    ok(!PFXVerifyPassword(&Blob, NULL, 0), "no password is accepted\n");
    memcpy(Changed, Pfx, sizeof(Pfx));
    Changed[sizeof(Pfx) / 2] ^= 1;
    Blob.pbData = Changed;
    ok(!PFXVerifyPassword(&Blob, L"secret", 0), "a changed file is accepted\n");
}

static
VOID
TestIdentifierFromKey(VOID)
{
    BYTE Blob[sizeof(PUBLICKEYSTRUC) + sizeof(RSAPUBKEY) + sizeof(Modulus)], Hash[20];
    PUBLICKEYSTRUC *Header = (PVOID)Blob;
    RSAPUBKEY *Rsa = (PVOID)(Header + 1);
    DWORD Size = 0;
    BOOL Ret;

    memset(Header, 0, sizeof(*Header));
    Header->bType = PUBLICKEYBLOB;
    Header->bVersion = CUR_BLOB_VERSION;
    Header->aiKeyAlg = CALG_RSA_KEYX;
    Rsa->magic = 0x31415352;
    Rsa->bitlen = sizeof(Modulus) * 8;
    Rsa->pubexp = 65537;
    memcpy(Rsa + 1, Modulus, sizeof(Modulus));

    Ret = CryptCreateKeyIdentifierFromCSP(X509_ASN_ENCODING, NULL, Header, sizeof(Blob), 0, NULL, NULL, &Size);
    ok(Ret && Size == sizeof(Hash), "returned %d, size %lu\n", Ret, Size);
    Size = sizeof(Hash);
    Ret = CryptCreateKeyIdentifierFromCSP(X509_ASN_ENCODING, NULL, Header, sizeof(Blob), 0, NULL, Hash, &Size);
    ok(Ret && !memcmp(Hash, ModulusIdentifier, sizeof(Hash)), "returned %d, or a wrong identifier\n", Ret);
    Ret = CryptCreateKeyIdentifierFromCSP(X509_ASN_ENCODING, NULL, Header, sizeof(Blob) - 1, 0, NULL, Hash, &Size);
    ok(!Ret, "a cut key is accepted\n");
}

START_TEST(KeyIdentifier)
{
    TestProperties();
    TestAsync();
    TestEncryptedKey();
    TestPassword();
    TestIdentifierFromKey();
}
