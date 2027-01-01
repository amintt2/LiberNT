#define STANDALONE
#include <apitest.h>

extern void func_Claims(void);
extern void func_CustomProperty(void);
extern void func_KeyDerivation(void);
extern void func_KeySecurity(void);
extern void func_KeyStorage(void);
extern void func_LegacyCiphers(void);
extern void func_PrivateKeys(void);
extern void func_ProtectSecret(void);
extern void func_ProtectStream(void);
extern void func_SecretAgreement(void);
extern void func_KeyStorageChild(void);
extern void func_StorageProviders(void);

const struct test winetest_testlist[] =
{
    { "Claims", func_Claims },
    { "CustomProperty", func_CustomProperty },
    { "KeyDerivation", func_KeyDerivation },
    { "KeySecurity", func_KeySecurity },
    { "KeyStorage", func_KeyStorage },
    { "KeyStorageChild", func_KeyStorageChild },
    { "LegacyCiphers", func_LegacyCiphers },
    { "PrivateKeys", func_PrivateKeys },
    { "ProtectSecret", func_ProtectSecret },
    { "ProtectStream", func_ProtectStream },
    { "SecretAgreement", func_SecretAgreement },
    { "StorageProviders", func_StorageProviders },

    { 0, 0 }
};
