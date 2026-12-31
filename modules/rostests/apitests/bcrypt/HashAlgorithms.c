/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Hash and MAC algorithms with the vectors of FIPS 202 and RFC 4493, and multi-hash objects
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <stdio.h>
#include <ntstatus.h>
#include <bcrypt.h>
#include "CngVectors.h"

static NTSTATUS (WINAPI *CreateMultiHash)(BCRYPT_ALG_HANDLE, BCRYPT_HASH_HANDLE *, ULONG, PUCHAR, ULONG, PUCHAR, ULONG,
                                          ULONG);
static NTSTATUS (WINAPI *ProcessMultiOperations)(BCRYPT_HANDLE, BCRYPT_MULTI_OPERATION_TYPE, PVOID, ULONG, ULONG);

static void CheckHash(BCRYPT_ALG_HANDLE Algorithm, PCSTR Name, PCSTR Key, PCSTR Message, ULONG MessageSize,
                      PCSTR Expected)
{
    UCHAR Secret[64], Data[128], Digest[64], Wanted[64];
    BCRYPT_HASH_HANDLE Hash = NULL, Copy = NULL;
    ULONG Size = FromHex(Expected, Wanted), SecretSize = Key ? FromHex(Key, Secret) : 0, Pass;
    NTSTATUS Status;

    FromHex(Message, Data);
    memset(Digest, 0, sizeof(Digest));
    Status = BCryptHash(Algorithm, Key ? Secret : NULL, SecretSize, Data, MessageSize, Digest, Size);
    ok(Status == STATUS_SUCCESS && !memcmp(Digest, Wanted, Size), "%s: BCryptHash: 0x%08lx\n", Name, Status);

    Status = BCryptCreateHash(Algorithm, &Hash, NULL, 0, Key ? Secret : NULL, SecretSize, BCRYPT_HASH_REUSABLE_FLAG);
    ok(Status == STATUS_SUCCESS, "%s: BCryptCreateHash: 0x%08lx\n", Name, Status);
    if (Status)
        return;
    for (Pass = 0; Pass < 2; Pass++)
    {
        BCryptHashData(Hash, Data, MessageSize / 2, 0);
        if (!Pass)
        {
            Status = BCryptDuplicateHash(Hash, &Copy, NULL, 0, 0);
            ok(Status == STATUS_SUCCESS, "%s: BCryptDuplicateHash: 0x%08lx\n", Name, Status);
        }
        BCryptHashData(Hash, Data + MessageSize / 2, MessageSize - MessageSize / 2, 0);
        memset(Digest, 0, sizeof(Digest));
        Status = BCryptFinishHash(Hash, Digest, Size, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Digest, Wanted, Size), "%s, pass %lu: 0x%08lx\n", Name, Pass, Status);
    }
    BCryptDestroyHash(Hash);
    if (Copy)
    {
        BCryptHashData(Copy, Data + MessageSize / 2, MessageSize - MessageSize / 2, 0);
        memset(Digest, 0, sizeof(Digest));
        Status = BCryptFinishHash(Copy, Digest, Size, 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Digest, Wanted, Size), "%s: copy: 0x%08lx\n", Name, Status);
        BCryptDestroyHash(Copy);
    }
}

static void TestNamed(PCWSTR Name, ULONG Flags, ULONG_PTR Pseudo, PCSTR Key, PCSTR Message, ULONG MessageSize,
                      PCSTR Expected)
{
    BCRYPT_ALG_HANDLE Algorithm = NULL;
    char Text[64];
    NTSTATUS Status;

    sprintf(Text, "%S/%lu bytes", Name, MessageSize);
    CheckHash((BCRYPT_ALG_HANDLE)Pseudo, Text, Key, Message, MessageSize, Expected);
    Status = BCryptOpenAlgorithmProvider(&Algorithm, Name, NULL, Flags);
    ok(Status == STATUS_SUCCESS, "%s: open returned 0x%08lx\n", Text, Status);
    if (Status)
        return;
    CheckHash(Algorithm, Text, Key, Message, MessageSize, Expected);
    BCryptCloseAlgorithmProvider(Algorithm, 0);
}

static void TestCmacKeys(void)
{
    UCHAR Secret[33] = { 0 };
    BCRYPT_HASH_HANDLE Hash;
    ULONG Size;
    NTSTATUS Status;

    for (Size = 0; Size <= sizeof(Secret); Size++)
    {
        Hash = NULL;
        Status = BCryptCreateHash(BCRYPT_AES_CMAC_ALG_HANDLE, &Hash, NULL, 0, Secret, Size, 0);
        if (Size == 16 || Size == 24 || Size == 32)
            ok(Status == STATUS_SUCCESS, "%lu byte key: 0x%08lx\n", Size, Status);
        else
            ok(Status == STATUS_INVALID_PARAMETER && !Hash, "%lu byte key: 0x%08lx\n", Size, Status);
        if (Hash)
            BCryptDestroyHash(Hash);
    }
}

static void TestBlockLength(void)
{
    static const struct { PCWSTR Name; ULONG Length; } Cases[] =
    {
        { BCRYPT_MD5_ALGORITHM, 64 }, { BCRYPT_SHA1_ALGORITHM, 64 }, { BCRYPT_SHA256_ALGORITHM, 64 },
        { BCRYPT_SHA384_ALGORITHM, 128 }, { BCRYPT_SHA512_ALGORITHM, 128 }, { BCRYPT_SHA3_256_ALGORITHM, 136 },
        { BCRYPT_SHA3_384_ALGORITHM, 104 }, { BCRYPT_SHA3_512_ALGORITHM, 72 },
    };
    BCRYPT_ALG_HANDLE Algorithm;
    ULONG Index, Length, Size;
    NTSTATUS Status;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        if (BCryptOpenAlgorithmProvider(&Algorithm, Cases[Index].Name, NULL, 0))
            continue;
        Length = 0;
        Status = BCryptGetProperty(Algorithm, BCRYPT_HASH_BLOCK_LENGTH, (PUCHAR)&Length, sizeof(Length), &Size, 0);
        ok(Status == STATUS_SUCCESS && Length == Cases[Index].Length, "%S: 0x%08lx, block of %lu bytes\n",
           Cases[Index].Name, Status, Length);
        BCryptCloseAlgorithmProvider(Algorithm, 0);
    }
}

static void TestMultiHashHandles(void)
{
    static const struct { PCWSTR Name; ULONG Flags; ULONG_PTR Pseudo; ULONG KeySize; BOOL Accepted; } Cases[] =
    {
        { BCRYPT_SHA256_ALGORITHM, 0, (ULONG_PTR)BCRYPT_SHA256_ALG_HANDLE, 0, TRUE },
        { BCRYPT_SHA512_ALGORITHM, 0, (ULONG_PTR)BCRYPT_SHA512_ALG_HANDLE, 0, TRUE },
        { BCRYPT_SHA256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, (ULONG_PTR)BCRYPT_HMAC_SHA256_ALG_HANDLE, 16, TRUE },
        { BCRYPT_MD4_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, (ULONG_PTR)BCRYPT_HMAC_MD4_ALG_HANDLE, 16, FALSE },
        { BCRYPT_MD2_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, (ULONG_PTR)BCRYPT_HMAC_MD2_ALG_HANDLE, 16, FALSE },
        { NULL, 0, (ULONG_PTR)BCRYPT_AES_CBC_ALG_HANDLE, 0, FALSE },
        { NULL, 0, (ULONG_PTR)BCRYPT_RNG_ALG_HANDLE, 0, FALSE },
    };
    BCRYPT_ALG_HANDLE Algorithm;
    BCRYPT_HASH_HANDLE Hash;
    UCHAR Key[16] = { 0 }, Digest[64], Expected[64];
    BCRYPT_MULTI_HASH_OPERATION Operation = { 1, BCRYPT_HASH_OPERATION_FINISH_HASH, Digest };
    NTSTATUS Status;
    ULONG Index, Pass, Size;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        for (Pass = 0; Pass < (Cases[Index].Name ? 2 : 1); Pass++)
        {
            Hash = NULL;
            Algorithm = (BCRYPT_ALG_HANDLE)Cases[Index].Pseudo;
            if (Pass && BCryptOpenAlgorithmProvider(&Algorithm, Cases[Index].Name, NULL,
                                                    Cases[Index].Flags | BCRYPT_MULTI_FLAG))
                continue;
            Status = CreateMultiHash(Algorithm, &Hash, 2, NULL, 0, Cases[Index].KeySize ? Key : NULL,
                                     Cases[Index].KeySize, 0);
            ok((!Status) == Cases[Index].Accepted && !Hash == !Cases[Index].Accepted, "Case %lu, pass %lu: 0x%08lx\n",
               Index, Pass, Status);
            if (!Status)
            {
                BCryptGetProperty(Algorithm, BCRYPT_HASH_LENGTH, (PUCHAR)&Operation.cbBuffer, sizeof(ULONG), &Size, 0);
                BCryptHash(Algorithm, Cases[Index].KeySize ? Key : NULL, Cases[Index].KeySize, Key, 0, Expected,
                           Operation.cbBuffer);
                Status = ProcessMultiOperations(Hash, BCRYPT_OPERATION_TYPE_HASH, &Operation, sizeof(Operation), 0);
                ok(Status == STATUS_SUCCESS && !memcmp(Digest, Expected, Operation.cbBuffer),
                   "Case %lu, pass %lu: wrong result, 0x%08lx\n", Index, Pass, Status);
                BCryptDestroyHash(Hash);
            }
            if (Pass)
                BCryptCloseAlgorithmProvider(Algorithm, 0);
        }
    }
}

/* The status for a wrong buffer size is not documented, so only failure is checked */
static void TestMultiHashBuffer(BCRYPT_ALG_HANDLE Algorithm, const BCRYPT_MULTI_OBJECT_LENGTH_STRUCT *Lengths)
{
    ULONG Needed = Lengths->cbPerObject + 2 * Lengths->cbPerElement;
    PUCHAR Object = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, Needed);
    const struct { PUCHAR Object; ULONG Size; ULONG Count; BOOL Accepted; } Cases[] =
    {
        { Object, 1, 2, FALSE }, { Object, 0, 2, FALSE }, { Object, Needed - 1, 2, FALSE }, { NULL, Needed, 2, FALSE },
        { Object, Needed, 3, FALSE }, { Object, Needed, 0x01000000, FALSE }, { Object, Needed, 2, TRUE },
    };
    BCRYPT_HASH_HANDLE Hash;
    NTSTATUS Status;
    ULONG Index;

    for (Index = 0; Index < _countof(Cases); Index++)
    {
        Hash = NULL;
        Status = CreateMultiHash(Algorithm, &Hash, Cases[Index].Count, Cases[Index].Object, Cases[Index].Size, NULL, 0,
                                 0);
        ok((!Status) == Cases[Index].Accepted && !Hash == !Cases[Index].Accepted, "Buffer %lu: 0x%08lx\n", Index, Status);
        if (!Status)
            BCryptDestroyHash(Hash);
    }
    HeapFree(GetProcessHeap(), 0, Object);
}

static void TestMultiHash(void)
{
    static UCHAR Abc[] = "abc", Empty[1];
    UCHAR Digest[2][32], Expected[2][32];
    BCRYPT_MULTI_HASH_OPERATION Operations[4] =
    {
        { 0, BCRYPT_HASH_OPERATION_HASH_DATA, Abc, 3 },
        { 1, BCRYPT_HASH_OPERATION_HASH_DATA, Empty, 0 },
        { 0, BCRYPT_HASH_OPERATION_FINISH_HASH, Digest[0], 32 },
        { 1, BCRYPT_HASH_OPERATION_FINISH_HASH, Digest[1], 32 },
    };
    BCRYPT_MULTI_OBJECT_LENGTH_STRUCT Lengths = { 0 };
    BCRYPT_ALG_HANDLE Algorithm = NULL, Plain;
    BCRYPT_HASH_HANDLE Hash = NULL;
    ULONG Pass, Size;
    NTSTATUS Status;

    CreateMultiHash = (PVOID)GetProcAddress(GetModuleHandleW(L"bcrypt.dll"), "BCryptCreateMultiHash");
    ProcessMultiOperations = (PVOID)GetProcAddress(GetModuleHandleW(L"bcrypt.dll"), "BCryptProcessMultiOperations");
    ok(CreateMultiHash && ProcessMultiOperations, "The multi-hash functions are not exported\n");
    if (!CreateMultiHash || !ProcessMultiOperations)
        return;

    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, Abc, 3, Expected[0], 32);
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, NULL, 0, Abc, 0, Expected[1], 32);

    Status = BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_SHA256_ALGORITHM, NULL, BCRYPT_MULTI_FLAG);
    ok(Status == STATUS_SUCCESS, "Open with BCRYPT_MULTI_FLAG: 0x%08lx\n", Status);
    if (Status)
        return;
    Status = BCryptGetProperty(Algorithm, BCRYPT_MULTI_OBJECT_LENGTH, (PUCHAR)&Lengths, sizeof(Lengths), &Size, 0);
    ok(Status == STATUS_SUCCESS && Size == sizeof(Lengths) && Lengths.cbPerObject && Lengths.cbPerElement,
       "Object length: 0x%08lx\n", Status);
    TestMultiHashHandles();
    TestMultiHashBuffer(Algorithm, &Lengths);
    Status = CreateMultiHash(Algorithm, &Hash, 2, NULL, 0, NULL, 0, 0);
    ok(Status == STATUS_SUCCESS, "Create: 0x%08lx\n", Status);
    if (Status)
        return;
    for (Pass = 0; Pass < 2; Pass++)
    {
        memset(Digest, 0, sizeof(Digest));
        Status = ProcessMultiOperations(Hash, BCRYPT_OPERATION_TYPE_HASH, Operations, sizeof(Operations), 0);
        ok(Status == STATUS_SUCCESS && !memcmp(Digest, Expected, sizeof(Digest)), "Pass %lu: 0x%08lx\n", Pass,
           Status);
    }

    memset(Digest, 0xcc, sizeof(Digest));
    Operations[3].iHash = 2;
    Status = ProcessMultiOperations(Hash, BCRYPT_OPERATION_TYPE_HASH, Operations, sizeof(Operations), 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Index past the end: 0x%08lx\n", Status);
    Operations[3].iHash = 1;
    Operations[3].cbBuffer = 31;
    Status = ProcessMultiOperations(Hash, BCRYPT_OPERATION_TYPE_HASH, Operations, sizeof(Operations), 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Short result: 0x%08lx\n", Status);
    Operations[3].cbBuffer = 32;
    Status = ProcessMultiOperations(Hash, BCRYPT_OPERATION_TYPE_HASH, Operations, sizeof(Operations) - 1, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Part of an operation: 0x%08lx\n", Status);
    Status = ProcessMultiOperations(Hash, 2, Operations, sizeof(Operations), 0);
    ok(Status == STATUS_INVALID_PARAMETER, "Unknown operation type: 0x%08lx\n", Status);
    ok(Digest[0][0] == 0xcc && Digest[1][0] == 0xcc, "A refused request wrote a result\n");
    Status = BCryptHashData(Hash, Abc, 3, 0);
    ok(Status == STATUS_INVALID_HANDLE, "A multi-hash as a hash: 0x%08lx\n", Status);
    Status = BCryptDestroyHash(Hash);
    ok(Status == STATUS_SUCCESS, "Destroy: 0x%08lx\n", Status);

    Status = CreateMultiHash(Algorithm, &Hash, 0, NULL, 0, NULL, 0, 0);
    ok(Status == STATUS_INVALID_PARAMETER, "No element: 0x%08lx\n", Status);
    BCryptCloseAlgorithmProvider(Algorithm, 0);

    BCryptOpenAlgorithmProvider(&Plain, BCRYPT_SHA256_ALGORITHM, NULL, 0);
    Status = CreateMultiHash(Plain, &Hash, 2, NULL, 0, NULL, 0, 0);
    ok(Status != STATUS_SUCCESS, "A provider opened without BCRYPT_MULTI_FLAG was accepted\n");
    BCryptCloseAlgorithmProvider(Plain, 0);
}

START_TEST(HashAlgorithms)
{
    TestNamed(BCRYPT_SHA3_256_ALGORITHM, 0, BCRYPT_SHA3_256_ALG_HANDLE, NULL, "616263", 3, SHA3_256_ABC);
    TestNamed(BCRYPT_SHA3_384_ALGORITHM, 0, BCRYPT_SHA3_384_ALG_HANDLE, NULL, "616263", 3, SHA3_384_ABC);
    TestNamed(BCRYPT_SHA3_512_ALGORITHM, 0, BCRYPT_SHA3_512_ALG_HANDLE, NULL, "616263", 3, SHA3_512_ABC);
    TestNamed(BCRYPT_SHA3_256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, BCRYPT_HMAC_SHA3_256_ALG_HANDLE, HMAC_SHA3_KEY,
              HMAC_SHA3_MESSAGE, sizeof(HMAC_SHA3_MESSAGE) / 2, HMAC_SHA3_256_TAG);
    TestNamed(BCRYPT_SHA3_512_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG, BCRYPT_HMAC_SHA3_512_ALG_HANDLE, HMAC_SHA3_KEY,
              HMAC_SHA3_MESSAGE, sizeof(HMAC_SHA3_MESSAGE) / 2, HMAC_SHA3_512_TAG);
    TestNamed(BCRYPT_AES_CMAC_ALGORITHM, 0, (ULONG_PTR)BCRYPT_AES_CMAC_ALG_HANDLE, CMAC_KEY, CMAC_MESSAGE, 0,
              CMAC_TAG_0);
    TestNamed(BCRYPT_AES_CMAC_ALGORITHM, 0, (ULONG_PTR)BCRYPT_AES_CMAC_ALG_HANDLE, CMAC_KEY, CMAC_MESSAGE, 16,
              CMAC_TAG_16);
    TestNamed(BCRYPT_AES_CMAC_ALGORITHM, 0, (ULONG_PTR)BCRYPT_AES_CMAC_ALG_HANDLE, CMAC_KEY, CMAC_MESSAGE, 40,
              CMAC_TAG_40);
    TestCmacKeys();
    TestBlockLength();
    TestMultiHash();
}
