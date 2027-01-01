/*
 * PROJECT:     LiberNT crypt32
 * LICENSE:     See COPYING in the top-level directory
 * PURPOSE:     PKCS #8 key export and import, async parameter handles, CTL subject lookup and OID function enumeration
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdlib.h>
#include <windef.h>
#include <winbase.h>
#include <winreg.h>
#include <wincrypt.h>
#include <wine/debug.h>
#include <crypt32_private.h>

WINE_DEFAULT_DEBUG_CHANNEL(crypt);


BOOL WINAPI CryptExportPKCS8(HCRYPTPROV hCryptProv, DWORD dwKeySpec, LPSTR pszPrivateKeyObjId, DWORD dwFlags,
                             void *pvAuxInfo, BYTE *pbPrivateKeyBlob, DWORD *pcbPrivateKeyBlob)
{
    CRYPT_PRIVATE_KEY_INFO info;
    HCRYPTKEY key = 0;
    BYTE *blob = NULL, *rsa = NULL;
    DWORD blobSize = 0, rsaSize = 0;
    BOOL ret = FALSE;

    TRACE("%Ix %lu %s %#lx %p %p %p\n", hCryptProv, dwKeySpec, debugstr_a(pszPrivateKeyObjId), dwFlags, pvAuxInfo,
          pbPrivateKeyBlob, pcbPrivateKeyBlob);

    if (!hCryptProv || !pszPrivateKeyObjId || !pcbPrivateKeyBlob || pvAuxInfo)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (strcmp(pszPrivateKeyObjId, szOID_RSA_RSA))
    {
        SetLastError(ERROR_UNSUPPORTED_TYPE);
        return FALSE;
    }

    if (!CryptGetUserKey(hCryptProv, dwKeySpec, &key)) return FALSE;
    if (CryptExportKey(key, 0, PRIVATEKEYBLOB, 0, NULL, &blobSize) &&
        (blob = CryptMemAlloc(blobSize)) &&
        CryptExportKey(key, 0, PRIVATEKEYBLOB, 0, blob, &blobSize) &&
        CryptEncodeObjectEx(X509_ASN_ENCODING, PKCS_RSA_PRIVATE_KEY, blob, CRYPT_ENCODE_ALLOC_FLAG, NULL, &rsa, &rsaSize))
    {
        BYTE usageBits = dwKeySpec == AT_SIGNATURE ? CERT_DIGITAL_SIGNATURE_KEY_USAGE : CERT_DATA_ENCIPHERMENT_KEY_USAGE;
        CRYPT_BIT_BLOB usage = { 1, &usageBits, 0 };
        CRYPT_ATTR_BLOB usageValue = { 0, NULL };
        CRYPT_ATTRIBUTE attribute = { (LPSTR)szOID_KEY_USAGE, 1, &usageValue };
        CRYPT_ATTRIBUTES attributes = { 1, &attribute };

        if (CryptEncodeObjectEx(X509_ASN_ENCODING, X509_BITS, &usage, CRYPT_ENCODE_ALLOC_FLAG, NULL,
                                &usageValue.pbData, &usageValue.cbData))
        {
            memset(&info, 0, sizeof(info));
            info.Version = 0;
            info.Algorithm.pszObjId = szOID_RSA_RSA;
            info.PrivateKey.cbData = rsaSize;
            info.PrivateKey.pbData = rsa;
            info.pAttributes = &attributes;
            ret = CryptEncodeObject(X509_ASN_ENCODING, PKCS_PRIVATE_KEY_INFO, &info, pbPrivateKeyBlob, pcbPrivateKeyBlob);
            LocalFree(usageValue.pbData);
        }
        LocalFree(rsa);
    }
    if (blob)
    {
        SecureZeroMemory(blob, blobSize);
        CryptMemFree(blob);
    }
    CryptDestroyKey(key);
    return ret;
}

/* EncryptedPrivateKeyInfo, RFC 5208 section 6: the algorithm and the encrypted key, which the caller decrypts */
static BYTE *decrypt_pkcs8(const CRYPT_PKCS8_IMPORT_PARAMS *params, DWORD *plainSize)
{
    CRYPT_SEQUENCE_OF_ANY *sequence = NULL;
    CRYPT_ALGORITHM_IDENTIFIER *algorithm = NULL;
    CRYPT_DATA_BLOB *encrypted = NULL;
    BYTE *plain = NULL;
    DWORD size;

    *plainSize = 0;
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_SEQUENCE_OF_ANY, params->PrivateKey.pbData,
                             params->PrivateKey.cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &sequence, &size))
        return NULL;
    if (sequence->cValue != 2)
        SetLastError(CRYPT_E_ASN1_CORRUPT);
    else if (CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ALGORITHM_IDENTIFIER, sequence->rgValue[0].pbData,
                                 sequence->rgValue[0].cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &algorithm, &size) &&
             CryptDecodeObjectEx(X509_ASN_ENCODING, X509_OCTET_STRING, sequence->rgValue[1].pbData,
                                 sequence->rgValue[1].cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &encrypted, &size) &&
             params->pDecryptPrivateKeyFunc(*algorithm, *encrypted, NULL, plainSize, params->pVoidDecryptFunc) &&
             (plain = CryptMemAlloc(*plainSize)))
    {
        size = *plainSize;
        if (!params->pDecryptPrivateKeyFunc(*algorithm, *encrypted, plain, plainSize, params->pVoidDecryptFunc) ||
            *plainSize > size)
        {
            SecureZeroMemory(plain, size);
            CryptMemFree(plain);
            plain = NULL;
        }
    }
    LocalFree(encrypted);
    LocalFree(algorithm);
    LocalFree(sequence);
    return plain;
}

BOOL WINAPI CryptImportPKCS8(CRYPT_PKCS8_IMPORT_PARAMS sPrivateKeyAndParams, DWORD dwFlags,
                             HCRYPTPROV *phCryptProv, void *pvAuxInfo)
{
    CRYPT_PRIVATE_KEY_INFO *info = NULL;
    BLOBHEADER *blob = NULL;
    HCRYPTPROV prov = 0;
    HCRYPTKEY key = 0;
    DWORD size = 0, blobSize = 0;
    BYTE *plain = NULL;
    DWORD plainSize = 0;
    BOOL ret = FALSE;

    TRACE("%p %lu %#lx %p %p\n", sPrivateKeyAndParams.PrivateKey.pbData, sPrivateKeyAndParams.PrivateKey.cbData,
          dwFlags, phCryptProv, pvAuxInfo);

    if (phCryptProv) *phCryptProv = 0;
    if (!sPrivateKeyAndParams.PrivateKey.pbData || !sPrivateKeyAndParams.PrivateKey.cbData || pvAuxInfo)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }

    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, PKCS_PRIVATE_KEY_INFO, sPrivateKeyAndParams.PrivateKey.pbData,
                             sPrivateKeyAndParams.PrivateKey.cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &info, &size))
    {
        if (!sPrivateKeyAndParams.pDecryptPrivateKeyFunc ||
            !(plain = decrypt_pkcs8(&sPrivateKeyAndParams, &plainSize)))
            return FALSE;
        if (!CryptDecodeObjectEx(X509_ASN_ENCODING, PKCS_PRIVATE_KEY_INFO, plain, plainSize, CRYPT_DECODE_ALLOC_FLAG,
                                 NULL, &info, &size))
            goto done;
    }
    if (!info->Algorithm.pszObjId || strcmp(info->Algorithm.pszObjId, szOID_RSA_RSA))
    {
        SetLastError(NTE_BAD_ALGID);
        goto done;
    }
    if (!CryptDecodeObjectEx(X509_ASN_ENCODING, PKCS_RSA_PRIVATE_KEY, info->PrivateKey.pbData, info->PrivateKey.cbData,
                             CRYPT_DECODE_ALLOC_FLAG, NULL, &blob, &blobSize))
        goto done;

    if (sPrivateKeyAndParams.pResolvehCryptProvFunc)
    {
        if (!sPrivateKeyAndParams.pResolvehCryptProvFunc(info, &prov, sPrivateKeyAndParams.pVoidResolveFunc))
            goto done;
    }
    else if (!CryptAcquireContextW(&prov, NULL, MS_ENHANCED_PROV_W, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT))
        goto done;

    ret = CryptImportKey(prov, (BYTE *)blob, blobSize, 0, dwFlags & (CRYPT_EXPORTABLE | CRYPT_USER_PROTECTED), &key);
    if (ret)
    {
        CryptDestroyKey(key);
        if (phCryptProv)
        {
            *phCryptProv = prov;
            prov = 0;
        }
    }

done:
    if (prov) CryptReleaseContext(prov, 0);
    if (blob)
    {
        SecureZeroMemory(blob, blobSize);
        LocalFree(blob);
    }
    if (plain)
    {
        SecureZeroMemory(plain, plainSize);
        CryptMemFree(plain);
    }
    if (info) SecureZeroMemory(info, size);
    LocalFree(info);
    return ret;
}

typedef struct _ASYNC_PARAMETER
{
    struct _ASYNC_PARAMETER *next;
    LPSTR oid;
    void *value;
    PFN_CRYPT_ASYNC_PARAM_FREE_FUNC free;
    char name[1];
} ASYNC_PARAMETER;

typedef struct _ASYNC_HANDLE
{
    SRWLOCK lock;
    ASYNC_PARAMETER *parameters;
} ASYNC_HANDLE;

/* the link to the parameter, or the link at the end of the list */
static ASYNC_PARAMETER **find_async_param(ASYNC_HANDLE *async, LPCSTR oid)
{
    ASYNC_PARAMETER **link = &async->parameters;

    while (*link && (*link)->oid != oid && (IS_INTOID(oid) || IS_INTOID((*link)->oid) || strcmp((*link)->oid, oid)))
        link = &(*link)->next;
    return link;
}

static void free_async_param(ASYNC_PARAMETER *param)
{
    if (param->free) param->free(param->oid, param->value);
    CryptMemFree(param);
}

BOOL WINAPI CryptCreateAsyncHandle(DWORD dwFlags, PHCRYPTASYNC phAsync)
{
    ASYNC_HANDLE *async;

    TRACE("(%#lx, %p)\n", dwFlags, phAsync);

    if (!phAsync || dwFlags)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    *phAsync = NULL;
    if (!(async = CryptMemAlloc(sizeof(*async)))) return FALSE;
    InitializeSRWLock(&async->lock);
    async->parameters = NULL;
    *phAsync = (HCRYPTASYNC)async;
    return TRUE;
}

BOOL WINAPI CryptSetAsyncParam(HCRYPTASYNC hAsync, LPSTR pszParamOid, LPVOID pvParam,
                               PFN_CRYPT_ASYNC_PARAM_FREE_FUNC pfnFree)
{
    ASYNC_HANDLE *async = (ASYNC_HANDLE *)hAsync;
    ASYNC_PARAMETER *param = NULL, *previous, **link;
    size_t length;

    TRACE("(%p, %s, %p, %p)\n", hAsync, debugstr_a(pszParamOid), pvParam, pfnFree);

    if (!async || !pszParamOid)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (pvParam)
    {
        length = IS_INTOID(pszParamOid) ? 0 : strlen(pszParamOid);
        if (!(param = CryptMemAlloc(sizeof(*param) + length))) return FALSE;
        param->oid = pszParamOid;
        if (!IS_INTOID(pszParamOid)) param->oid = memcpy(param->name, pszParamOid, length + 1);
        param->value = pvParam;
        param->free = pfnFree;
        param->next = NULL;
    }
    AcquireSRWLockExclusive(&async->lock);
    link = find_async_param(async, pszParamOid);
    previous = *link;
    if (param)
    {
        if (previous) param->next = previous->next;
        *link = param;
    }
    else if (previous)
        *link = previous->next;
    ReleaseSRWLockExclusive(&async->lock);
    /* the function of the caller runs without the lock: it may use the handle */
    if (previous) free_async_param(previous);
    return TRUE;
}

BOOL WINAPI CryptGetAsyncParam(HCRYPTASYNC hAsync, LPSTR pszParamOid, LPVOID *ppvParam,
                               PFN_CRYPT_ASYNC_PARAM_FREE_FUNC *ppfnFree)
{
    ASYNC_HANDLE *async = (ASYNC_HANDLE *)hAsync;
    ASYNC_PARAMETER *param;
    BOOL ret;

    TRACE("(%p, %s, %p, %p)\n", hAsync, debugstr_a(pszParamOid), ppvParam, ppfnFree);

    if (ppvParam) *ppvParam = NULL;
    if (ppfnFree) *ppfnFree = NULL;
    if (!async || !pszParamOid)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    AcquireSRWLockShared(&async->lock);
    param = *find_async_param(async, pszParamOid);
    ret = param != NULL;
    if (ret && ppvParam) *ppvParam = param->value;
    if (ret && ppfnFree) *ppfnFree = param->free;
    ReleaseSRWLockShared(&async->lock);
    if (!ret) SetLastError(E_INVALIDARG);
    return ret;
}

BOOL WINAPI CryptCloseAsyncHandle(HCRYPTASYNC hAsync)
{
    ASYNC_HANDLE *async = (ASYNC_HANDLE *)hAsync;
    ASYNC_PARAMETER *param;

    TRACE("(%p)\n", hAsync);

    if (!async) return TRUE;
    while ((param = async->parameters))
    {
        async->parameters = param->next;
        free_async_param(param);
    }
    CryptMemFree(async);
    return TRUE;
}

PCTL_ENTRY WINAPI CertFindSubjectInCTL(DWORD dwEncodingType, DWORD dwSubjectType, void *pvSubject,
                                       PCCTL_CONTEXT pCtlContext, DWORD dwFlags)
{
    CRYPT_DATA_BLOB identifier;
    BYTE hash[20];
    DWORD i;

    TRACE("%#lx %lu %p %p %#lx\n", dwEncodingType, dwSubjectType, pvSubject, pCtlContext, dwFlags);

    if (!pvSubject || !pCtlContext)
    {
        SetLastError(E_INVALIDARG);
        return NULL;
    }

    if (dwSubjectType == CTL_ANY_SUBJECT_TYPE)
    {
        const CTL_ANY_SUBJECT_INFO *any = pvSubject;
        const char *ctlAlg = pCtlContext->pCtlInfo->SubjectAlgorithm.pszObjId;

        if (any->SubjectAlgorithm.pszObjId && ctlAlg && strcmp(any->SubjectAlgorithm.pszObjId, ctlAlg))
        {
            SetLastError(CRYPT_E_NOT_FOUND);
            return NULL;
        }
        identifier = any->SubjectIdentifier;
    }
    else if (dwSubjectType == CTL_CERT_SUBJECT_TYPE)
    {
        PCCERT_CONTEXT cert = pvSubject;
        const char *ctlAlg = pCtlContext->pCtlInfo->SubjectAlgorithm.pszObjId;
        DWORD prop, size = sizeof(hash);

        if (!ctlAlg)
        {
            SetLastError(CRYPT_E_NOT_FOUND);
            return NULL;
        }
        switch (CertOIDToAlgId(ctlAlg))
        {
        case CALG_MD5: prop = CERT_MD5_HASH_PROP_ID; break;
        case CALG_SHA1: prop = CERT_SHA1_HASH_PROP_ID; break;
        default:
            SetLastError(NTE_BAD_ALGID);
            return NULL;
        }
        if (!CertGetCertificateContextProperty(cert, prop, hash, &size) || !size) return NULL;
        identifier.cbData = size;
        identifier.pbData = hash;
    }
    else
    {
        SetLastError(E_INVALIDARG);
        return NULL;
    }

    for (i = 0; i < pCtlContext->pCtlInfo->cCTLEntry; i++)
    {
        PCTL_ENTRY entry = &pCtlContext->pCtlInfo->rgCTLEntry[i];

        if (entry->SubjectIdentifier.cbData == identifier.cbData &&
            !memcmp(entry->SubjectIdentifier.pbData, identifier.pbData, identifier.cbData))
            return entry;
    }
    SetLastError(CRYPT_E_NOT_FOUND);
    return NULL;
}

#define OID_ROOT L"Software\\Microsoft\\Cryptography\\OID"

static BOOL enum_oid_values(HKEY oidKey, DWORD encoding, LPCSTR func, LPCSTR oid, void *arg, PFN_CRYPT_ENUM_OID_FUNC callback,
                            BOOL *stop)
{
    DWORD count = 0, maxName = 0, maxData = 0, i, nameLen, dataLen, type;
    DWORD *types = NULL, *sizes = NULL;
    LPWSTR *names = NULL;
    BYTE **datas = NULL;
    BOOL ret = TRUE;

    if (RegQueryInfoKeyW(oidKey, NULL, NULL, NULL, NULL, NULL, NULL, &count, &maxName, &maxData, NULL, NULL))
        return TRUE;
    if (count)
    {
        types = CryptMemAlloc(count * sizeof(DWORD));
        sizes = CryptMemAlloc(count * sizeof(DWORD));
        names = CryptMemAlloc(count * sizeof(LPWSTR));
        datas = CryptMemAlloc(count * sizeof(BYTE *));
        if (!types || !sizes || !names || !datas)
        {
            ret = FALSE;
            SetLastError(E_OUTOFMEMORY);
            goto done;
        }
        memset(names, 0, count * sizeof(LPWSTR));
        memset(datas, 0, count * sizeof(BYTE *));
        for (i = 0; i < count; i++)
        {
            names[i] = CryptMemAlloc((maxName + 1) * sizeof(WCHAR));
            datas[i] = CryptMemAlloc(maxData ? maxData : 1);
            if (!names[i] || !datas[i])
            {
                ret = FALSE;
                SetLastError(E_OUTOFMEMORY);
                goto done;
            }
            nameLen = maxName + 1;
            dataLen = maxData;
            if (RegEnumValueW(oidKey, i, names[i], &nameLen, NULL, &type, datas[i], &dataLen))
            {
                count = i;
                break;
            }
            types[i] = type;
            sizes[i] = dataLen;
        }
    }
    if (!callback(encoding, func, oid, count, types, (LPCWSTR const *)names, (const BYTE * const *)datas, sizes, arg))
        *stop = TRUE;

done:
    if (names) for (i = 0; i < count; i++) CryptMemFree(names[i]);
    if (datas) for (i = 0; i < count; i++) CryptMemFree(datas[i]);
    CryptMemFree(types);
    CryptMemFree(sizes);
    CryptMemFree(names);
    CryptMemFree(datas);
    return ret;
}

static BOOL parse_encoding_key(LPCWSTR name, DWORD *encoding)
{
    static const WCHAR prefix[] = L"EncodingType ";
    WCHAR *end;

    if (_wcsnicmp(name, prefix, ARRAY_SIZE(prefix) - 1)) return FALSE;
    *encoding = wcstoul(name + ARRAY_SIZE(prefix) - 1, &end, 10);
    return end != name + ARRAY_SIZE(prefix) - 1 && !*end;
}

BOOL WINAPI CryptEnumOIDFunction(DWORD dwEncodingType, LPCSTR pszFuncName, LPCSTR pszOID, DWORD dwFlags,
                                 void *pvArg, PFN_CRYPT_ENUM_OID_FUNC pfnEnumOIDFunc)
{
    WCHAR encName[64], funcNameW[256], oidNameW[256];
    char funcName[256], oidName[256];
    HKEY root, encKey, funcKey, oidKey;
    DWORD e, f, o, len, encoding;
    BOOL ret = TRUE, stop = FALSE;

    TRACE("%#lx %s %s %#lx %p %p\n", dwEncodingType, debugstr_a(pszFuncName), debugstr_a(pszOID), dwFlags, pvArg,
          pfnEnumOIDFunc);

    if (!pfnEnumOIDFunc)
    {
        SetLastError(E_INVALIDARG);
        return FALSE;
    }
    if (IS_INTOID(pszOID))
    {
        if (pszOID) snprintf(oidName, sizeof(oidName), "#%u", (unsigned)(ULONG_PTR)pszOID);
    }
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, OID_ROOT, 0, KEY_READ, &root)) return TRUE;

    for (e = 0; ret && !stop; e++)
    {
        len = ARRAY_SIZE(encName);
        if (RegEnumKeyExW(root, e, encName, &len, NULL, NULL, NULL, NULL)) break;
        if (!parse_encoding_key(encName, &encoding)) continue;
        if (dwEncodingType != CRYPT_MATCH_ANY_ENCODING_TYPE &&
            GET_CERT_ENCODING_TYPE(encoding) != GET_CERT_ENCODING_TYPE(dwEncodingType) &&
            encoding != dwEncodingType)
            continue;
        if (RegOpenKeyExW(root, encName, 0, KEY_READ, &encKey)) continue;

        for (f = 0; ret && !stop; f++)
        {
            len = ARRAY_SIZE(funcNameW);
            if (RegEnumKeyExW(encKey, f, funcNameW, &len, NULL, NULL, NULL, NULL)) break;
            WideCharToMultiByte(CP_ACP, 0, funcNameW, -1, funcName, sizeof(funcName), NULL, NULL);
            if (pszFuncName && _stricmp(funcName, pszFuncName)) continue;
            if (RegOpenKeyExW(encKey, funcNameW, 0, KEY_READ, &funcKey)) continue;

            for (o = 0; ret && !stop; o++)
            {
                char current[256];

                len = ARRAY_SIZE(oidNameW);
                if (RegEnumKeyExW(funcKey, o, oidNameW, &len, NULL, NULL, NULL, NULL)) break;
                WideCharToMultiByte(CP_ACP, 0, oidNameW, -1, current, sizeof(current), NULL, NULL);
                if (pszOID && _stricmp(current, IS_INTOID(pszOID) ? oidName : pszOID)) continue;
                if (RegOpenKeyExW(funcKey, oidNameW, 0, KEY_READ, &oidKey)) continue;
                ret = enum_oid_values(oidKey, encoding, funcName, current, pvArg, pfnEnumOIDFunc, &stop);
                RegCloseKey(oidKey);
            }
            RegCloseKey(funcKey);
        }
        RegCloseKey(encKey);
    }
    RegCloseKey(root);
    return ret;
}
