
#define STANDALONE
#include <apitest.h>

extern void func_AlgorithmIdentifier(void);
extern void func_CertCompareKey(void);
extern void func_CertControlStore(void);
extern void func_CertEnumSystemStoreLocation(void);
extern void func_CertFind(void);
extern void func_CertFindChain(void);
extern void func_CertKeySpec(void);
extern void func_CmsEnvelope(void);
extern void func_CertSystemStores(void);
extern void func_CertImplicitProperties(void);
extern void func_CertNameString(void);
extern void func_CertUpdateStore(void);
extern void func_CertVerifySubject(void);
extern void func_ChainEngineRoots(void);
extern void func_ChainNameConstraints(void);
extern void func_ChainNotBefore(void);
extern void func_ChainPolicy(void);
extern void func_ChainRevocation(void);
extern void func_ChainRevocationErrors(void);
extern void func_ChainServerName(void);
extern void func_ChainStrongSign(void);
extern void func_Countersign(void);
extern void func_CryptBinaryToStringHex(void);
extern void func_CryptProtectMemory(void);
extern void func_CryptStringToBinary(void);
extern void func_CryptStringToBinaryHex(void);
extern void func_CryptStringToBinaryHexDump(void);
extern void func_CtlAndLinks(void);
extern void func_CutItems(void);
extern void func_DecodedSize(void);
extern void func_DerLength(void);
extern void func_Disallowed(void);
extern void func_EncryptionOids(void);
extern void func_FileStoreOpen(void);
extern void func_FindOIDInfo(void);
extern void func_GeneralizedTime(void);
extern void func_NameToStr(void);
extern void func_ObjectIdentifier(void);
extern void func_OtherName(void);
extern void func_PfxKeySpec(void);
extern void func_RevocationDate(void);
extern void func_RevocationTimeout(void);
extern void func_RootProgram(void);
extern void func_StoredKeySign(void);
extern void func_StrToName(void);
extern void func_SystemStoreCa(void);
extern void func_SerializedStore(void);
extern void func_SignatureAlgorithm(void);
extern void func_SystemStoreService(void);
extern void func_TimeStamp(void);
extern void func_SystemStoreLowIntegrity(void);
extern void func_SystemStoreLowIntegrityChild(void);
extern void func_SystemStoreMissing(void);
extern void func_SystemStoreReadOnly(void);

extern void func_MalformedValues(void);
extern void func_KeyIdentifier(void);
extern void func_MessageKeys(void);
const struct test winetest_testlist[] =
{
    { "AlgorithmIdentifier", func_AlgorithmIdentifier },
    { "CertCompareKey", func_CertCompareKey },
    { "CertControlStore", func_CertControlStore },
    { "CertEnumSystemStoreLocation", func_CertEnumSystemStoreLocation },
    { "CertFind", func_CertFind },
    { "CertFindChain", func_CertFindChain },
    { "CertKeySpec", func_CertKeySpec },
    { "CmsEnvelope", func_CmsEnvelope },
    { "CertSystemStores", func_CertSystemStores },
    { "CertImplicitProperties", func_CertImplicitProperties },
    { "CertNameString", func_CertNameString },
    { "CertUpdateStore", func_CertUpdateStore },
    { "CertVerifySubject", func_CertVerifySubject },
    { "ChainEngineRoots", func_ChainEngineRoots },
    { "ChainNameConstraints", func_ChainNameConstraints },
    { "ChainNotBefore", func_ChainNotBefore },
    { "ChainPolicy", func_ChainPolicy },
    { "ChainRevocation", func_ChainRevocation },
    { "ChainRevocationErrors", func_ChainRevocationErrors },
    { "ChainServerName", func_ChainServerName },
    { "ChainStrongSign", func_ChainStrongSign },
    { "Countersign", func_Countersign },
    { "CryptBinaryToStringHex", func_CryptBinaryToStringHex },
    { "CryptProtectMemory", func_CryptProtectMemory },
    { "CryptStringToBinary", func_CryptStringToBinary },
    { "CryptStringToBinaryHex", func_CryptStringToBinaryHex },
    { "CryptStringToBinaryHexDump", func_CryptStringToBinaryHexDump },
    { "CtlAndLinks", func_CtlAndLinks },
    { "CutItems", func_CutItems },
    { "DecodedSize", func_DecodedSize },
    { "DerLength", func_DerLength },
    { "Disallowed", func_Disallowed },
    { "EncryptionOids", func_EncryptionOids },
    { "FileStoreOpen", func_FileStoreOpen },
    { "FindOIDInfo", func_FindOIDInfo },
    { "GeneralizedTime", func_GeneralizedTime },
    { "KeyIdentifier", func_KeyIdentifier },
    { "NameToStr", func_NameToStr },
    { "ObjectIdentifier", func_ObjectIdentifier },
    { "OtherName", func_OtherName },
    { "PfxKeySpec", func_PfxKeySpec },
    { "RevocationDate", func_RevocationDate },
    { "RevocationTimeout", func_RevocationTimeout },
    { "RootProgram", func_RootProgram },
    { "StoredKeySign", func_StoredKeySign },
    { "StrToName", func_StrToName },
    { "SystemStoreCa", func_SystemStoreCa },
    { "SerializedStore", func_SerializedStore },
    { "SignatureAlgorithm", func_SignatureAlgorithm },
    { "SystemStoreService", func_SystemStoreService },
    { "SystemStoreLowIntegrity", func_SystemStoreLowIntegrity },
    { "SystemStoreLowIntegrityChild", func_SystemStoreLowIntegrityChild },
    { "SystemStoreMissing", func_SystemStoreMissing },
    { "SystemStoreReadOnly", func_SystemStoreReadOnly },

    { "MalformedValues", func_MalformedValues },
    { "TimeStamp", func_TimeStamp },
    { "MessageKeys", func_MessageKeys },
    { 0, 0 }
};
