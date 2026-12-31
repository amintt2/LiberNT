/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     See COPYING in the top-level directory
 * PURPOSE:     Test list for bcrypt.dll
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#define STANDALONE
#include <apitest.h>

extern void func_Aead(void);
extern void func_Configuration(void);
extern void func_Curve25519(void);
extern void func_DeriveKey(void);
extern void func_HashAlgorithms(void);
extern void func_ImportBounds(void);
extern void func_KeyChecks(void);
extern void func_KeyDerivation(void);
extern void func_KeyExport(void);
extern void func_LegacyBlob(void);
extern void func_ObjectState(void);
extern void func_Provider(void);
extern void func_ResolveProviders(void);
extern void func_RsaPadding(void);

const struct test winetest_testlist[] =
{
    { "Aead", func_Aead },
    { "Configuration", func_Configuration },
    { "Curve25519", func_Curve25519 },
    { "DeriveKey", func_DeriveKey },
    { "HashAlgorithms", func_HashAlgorithms },
    { "ImportBounds", func_ImportBounds },
    { "KeyChecks", func_KeyChecks },
    { "KeyDerivation", func_KeyDerivation },
    { "KeyExport", func_KeyExport },
    { "LegacyBlob", func_LegacyBlob },
    { "ObjectState", func_ObjectState },
    { "Provider", func_Provider },
    { "ResolveProviders", func_ResolveProviders },
    { "RsaPadding", func_RsaPadding },
    { 0, 0 }
};
