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

#define LSA_KEY L"System\\CurrentControlSet\\Control\\Lsa"

static void CheckFips(PCSTR Name, NTSTATUS Expected, BOOLEAN Mode)
{
    BOOLEAN Enabled = !Mode;
    NTSTATUS Status = BCryptGetFipsAlgorithmMode(&Enabled);

    ok(Status == Expected, "%s: 0x%08lx, expected 0x%08lx\n", Name, Status, Expected);
    ok(Status || Enabled == Mode, "%s: mode %u\n", Name, Enabled);
}

/* The policy of the machine is only read. The other values are in a private key that replaces HKEY_LOCAL_MACHINE. */
static void TestFips(void)
{
    DWORD Value = 0, Size = sizeof(Value), One = 1, Zero = 0;
    HKEY Root = NULL, Lsa = NULL, Policy = NULL;
    DWORD Disposition = 0;
    WCHAR RootName[80];
    LONG Error;

    Error = RegGetValueW(HKEY_LOCAL_MACHINE, LSA_KEY L"\\FIPSAlgorithmPolicy", L"Enabled", RRF_RT_REG_DWORD, NULL,
                         &Value, &Size);
    if (!Error)
        CheckFips("Machine policy", STATUS_SUCCESS, !!Value);
    else
        skip("The machine has no readable policy: %ld\n", Error);

    /* bcrypt of Windows need not read the policy with the functions that follow RegOverridePredefKey */
    if (!is_reactos())
        return;
    _snwprintf(RootName, _countof(RootName), L"Software\\LiberNT bcrypt_apitest %lu %lu", GetCurrentProcessId(),
               GetTickCount());
    Error = RegCreateKeyExW(HKEY_CURRENT_USER, RootName, 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &Root,
                            &Disposition);
    ok(Error == ERROR_SUCCESS, "Private key: %ld\n", Error);
    if (Error)
        return;
    ok(Disposition == REG_CREATED_NEW_KEY, "The private key was there before: %lu\n", Disposition);
    if (Disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(Root);
        return;
    }
    Error = RegCreateKeyExW(Root, LSA_KEY, 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL, &Lsa, NULL);
    if (!Error)
        Error = RegCreateKeyExW(Lsa, L"FIPSAlgorithmPolicy", 0, NULL, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, NULL,
                                &Policy, NULL);
    if (!Error)
        Error = RegOverridePredefKey(HKEY_LOCAL_MACHINE, Root);
    ok(Error == ERROR_SUCCESS, "Private policy: %ld\n", Error);
    if (!Error)
    {
        CheckFips("No policy", STATUS_SUCCESS, FALSE);
        RegSetValueExW(Lsa, L"FIPSAlgorithmPolicy", 0, REG_DWORD, (PBYTE)&One, sizeof(One));
        CheckFips("Old policy 1", STATUS_SUCCESS, TRUE);
        RegSetValueExW(Policy, L"Enabled", 0, REG_DWORD, (PBYTE)&Zero, sizeof(Zero));
        CheckFips("Policy 0, old policy 1", STATUS_SUCCESS, FALSE);
        RegSetValueExW(Policy, L"Enabled", 0, REG_DWORD, (PBYTE)&One, sizeof(One));
        CheckFips("Policy 1", STATUS_SUCCESS, TRUE);
        RegSetValueExW(Policy, L"Enabled", 0, REG_SZ, (PBYTE)L"1", sizeof(L"1"));
        CheckFips("Policy as text", STATUS_UNSUCCESSFUL, FALSE);
        Error = RegOverridePredefKey(HKEY_LOCAL_MACHINE, NULL);
        ok(Error == ERROR_SUCCESS, "HKEY_LOCAL_MACHINE was not given back: %ld\n", Error);
    }
    if (Policy)
        RegCloseKey(Policy);
    if (Lsa)
        RegCloseKey(Lsa);
    RegCloseKey(Root);
    Error = RegDeleteTreeW(HKEY_CURRENT_USER, RootName);
    ok(Error == ERROR_SUCCESS, "The private key was not deleted: %ld\n", Error);
}

/* Not declared in the public headers. Only calls that cannot register anything, so that a real PC stays as it is. */
static void TestRegister(void)
{
    typedef NTSTATUS (WINAPI *REGISTER_PROVIDER)(PCWSTR, ULONG, PVOID);
    REGISTER_PROVIDER Register = (REGISTER_PROVIDER)GetProcAddress(GetModuleHandleW(L"bcrypt.dll"),
                                                                   "BCryptRegisterProvider");
    WCHAR Name[64];
    ULONG_PTR Registration[8] = { 0 };
    PCRYPT_PROVIDER_REG Found = NULL;
    NTSTATUS Status;
    ULONG Size = 0;

    if (!Register)
    {
        skip("BCryptRegisterProvider is not exported\n");
        return;
    }
    swprintf(Name, _countof(Name), L"LiberNT Test Provider %lu", GetCurrentProcessId());
    Status = Register(NULL, 0, Registration);
    ok(Status == STATUS_INVALID_PARAMETER, "No name: 0x%08lx\n", Status);
    Status = Register(Name, 0, NULL);
    ok(Status == STATUS_INVALID_PARAMETER, "No registration: 0x%08lx\n", Status);
    Status = BCryptQueryProviderRegistration(Name, CRYPT_UM, 0, &Size, &Found);
    ok(Status != STATUS_SUCCESS, "A provider that nobody registered was found\n");
    if (Status == STATUS_SUCCESS)
        BCryptFreeBuffer(Found);
}

START_TEST(Provider)
{
    TestOpen();
    TestRegister();
    TestRandom();
    TestFips();
    TestSizeQueries();
}
