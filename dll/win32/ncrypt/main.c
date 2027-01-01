/*
 * New cryptographic library (ncrypt.dll)
 *
 * Copyright 2016 Alex Henrie
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include <stdarg.h>
#include <stdlib.h>
#include <assert.h>

#include "ntstatus.h"
#ifdef __LIBERNT__
#define WIN32_NO_STATUS
#endif
#include "windef.h"
#include "winbase.h"
#ifdef __LIBERNT__
#include "wincrypt.h"
#endif
#include "ncrypt.h"
#include "bcrypt.h"
#include "ncrypt_internal.h"
#ifdef __LIBERNT__
#include "keystore.h"
#include "pkcs8.h"
#endif
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(ncrypt);

static SECURITY_STATUS map_ntstatus(NTSTATUS status)
{
    switch (status)
    {
    case STATUS_INVALID_HANDLE:    return NTE_INVALID_HANDLE;
    case STATUS_INVALID_SIGNATURE: return NTE_BAD_SIGNATURE;
    case STATUS_SUCCESS:           return ERROR_SUCCESS;
    case STATUS_INVALID_PARAMETER: return NTE_INVALID_PARAMETER;
    case STATUS_NO_MEMORY:         return NTE_NO_MEMORY;
    case STATUS_NOT_SUPPORTED:     return NTE_NOT_SUPPORTED;
    case NTE_BAD_DATA:             return NTE_BAD_DATA;
    case NTE_BUFFER_TOO_SMALL:     return NTE_BUFFER_TOO_SMALL;
    case STATUS_BUFFER_TOO_SMALL:  return NTE_BUFFER_TOO_SMALL;
    default:
        FIXME("unhandled status %#lx\n", status);
        return NTE_INTERNAL_ERROR;
    }
}

static struct object *allocate_object(enum object_type type)
{
    struct object *ret;
    if (!(ret = calloc(1, sizeof(*ret)))) return NULL;
#ifdef __LIBERNT__
    ret->magic = NCRYPT_OBJECT_MAGIC;
#endif
    ret->type = type;
    ret->refs = 1;
    return ret;
}

static void provider_addref(NCRYPT_PROV_HANDLE handle)
{
    struct object *object = (struct object *)handle;
    InterlockedIncrement(&object->refs);
}

#ifdef __LIBERNT__
static struct object_property *find_object_property(struct object *object, const WCHAR *name, BOOL custom)
{
    unsigned int i;
    for (i = 0; i < object->num_properties; i++)
    {
        struct object_property *property = &object->properties[i];
        if (property->key && property->custom == custom && !lstrcmpW(property->key, name)) return property;
    }
    return NULL;
}

static struct object_property *get_object_property(struct object *object, const WCHAR *name)
{
    return find_object_property(object, name, FALSE);
}
#else
static struct object_property *get_object_property(struct object *object, const WCHAR *name)
{
    unsigned int i;
    for (i = 0; i < object->num_properties; i++)
    {
        struct object_property *property = &object->properties[i];
        if (!lstrcmpW(property->key, name)) return property;
    }
    return NULL;
}
#endif

struct object_property *add_object_property(struct object *object, const WCHAR *name)
{
    struct object_property *property;

    if (!object->num_properties)
    {
        if (!(object->properties = malloc(sizeof(*property))))
        {
            ERR("Error allocating memory.\n");
            return NULL;
        }
        property = &object->properties[object->num_properties++];
    }
    else
    {
        struct object_property *tmp;
        if (!(tmp = realloc(object->properties, sizeof(*property) * (object->num_properties + 1))))
        {
            ERR("Error allocating memory.\n");
            return NULL;
        }
        object->properties = tmp;
        property = &object->properties[object->num_properties++];
    }

    memset(property, 0, sizeof(*property));
    if (!(property->key = wcsdup(name)))
    {
        ERR("Error allocating memory.\n");
        return NULL;
    }

    return property;
}

#ifdef __LIBERNT__
SECURITY_STATUS store_object_property(struct object *object, const WCHAR *name, const BYTE *value, DWORD value_size,
                                      BOOL custom)
{
    struct object_property *property = find_object_property(object, name, custom);
    void *tmp;

    if (!property)
    {
        if (!(property = add_object_property(object, name))) return NTE_NO_MEMORY;
        property->custom = custom;
    }
    assert(property->custom == custom);

    if (!(tmp = realloc(property->value, value_size ? value_size : 1)))
    {
        ERR("Error allocating memory.\n");
        return NTE_NO_MEMORY;
    }

    property->value = tmp;
    property->value_size = value_size;
    memcpy(property->value, value, value_size);

    return ERROR_SUCCESS;
}

static SECURITY_STATUS set_object_property(struct object *object, const WCHAR *name, BYTE *value, DWORD value_size)
{
    return store_object_property(object, name, value, value_size, FALSE);
}
#else
static SECURITY_STATUS set_object_property(struct object *object, const WCHAR *name, BYTE *value, DWORD value_size)
{
    struct object_property *property = get_object_property(object, name);
    void *tmp;

    if (!property && !(property = add_object_property(object, name))) return NTE_NO_MEMORY;

    property->value_size = value_size;
    if (!(tmp = realloc(property->value, value_size)))
    {
        ERR("Error allocating memory.\n");
        free(property->key);
        property->key = NULL;
        return NTE_NO_MEMORY;
    }

    property->value = tmp;
    memcpy(property->value, value, value_size);

    return ERROR_SUCCESS;
}
#endif

#ifdef __LIBERNT__
static const struct symmetric_algorithm
{
    enum algid algid;
    const WCHAR *name;
    BCRYPT_ALG_HANDLE cbc;
    DWORD length;
    DWORD min_length;
    DWORD increment;
    DWORD block_length;
}
symmetric_algorithms[] =
{
    { AES,      BCRYPT_AES_ALGORITHM,      BCRYPT_AES_CBC_ALG_HANDLE,      256, 128, 64, 16 },
    { RC2,      BCRYPT_RC2_ALGORITHM,      BCRYPT_RC2_CBC_ALG_HANDLE,      128, 16,  8,  8 },
    { TDES,     BCRYPT_3DES_ALGORITHM,     BCRYPT_3DES_CBC_ALG_HANDLE,     192, 192, 0,  8 },
    { DES,      BCRYPT_DES_ALGORITHM,      BCRYPT_DES_CBC_ALG_HANDLE,      64,  64,  0,  8 },
    { DESX,     BCRYPT_DESX_ALGORITHM,     BCRYPT_DESX_CBC_ALG_HANDLE,     192, 192, 0,  8 },
    { TDES_112, BCRYPT_3DES_112_ALGORITHM, BCRYPT_3DES_112_CBC_ALG_HANDLE, 128, 128, 0,  8 },
};

static const WCHAR *const kdf_algorithms[] =
{
    BCRYPT_SP800108_CTR_HMAC_ALGORITHM, BCRYPT_SP80056A_CONCAT_ALGORITHM, BCRYPT_PBKDF2_ALGORITHM,
    BCRYPT_CAPI_KDF_ALGORITHM, BCRYPT_TLS1_1_KDF_ALGORITHM, BCRYPT_TLS1_2_KDF_ALGORITHM, BCRYPT_HKDF_ALGORITHM,
};

static const WCHAR *kdf_from_name(const WCHAR *name)
{
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(kdf_algorithms); i++)
        if (!lstrcmpiW(kdf_algorithms[i], name)) return kdf_algorithms[i];
    return NULL;
}

static const struct symmetric_algorithm *symmetric_from_algid(enum algid algid)
{
    unsigned int i;

    for (i = 0; i < sizeof(symmetric_algorithms) / sizeof(symmetric_algorithms[0]); i++)
        if (symmetric_algorithms[i].algid == algid) return &symmetric_algorithms[i];
    return NULL;
}

static const struct symmetric_algorithm *symmetric_from_name(const WCHAR *name)
{
    unsigned int i;

    for (i = 0; name && i < sizeof(symmetric_algorithms) / sizeof(symmetric_algorithms[0]); i++)
        if (!lstrcmpiW(symmetric_algorithms[i].name, name)) return &symmetric_algorithms[i];
    return NULL;
}
#endif

#ifdef __LIBERNT__
static const struct asymmetric_algorithm
{
    enum algid algid;
    const WCHAR *name;
    const WCHAR *group;
    BCRYPT_ALG_HANDLE handle;
    DWORD class;
    DWORD operations;
    NCRYPT_SUPPORTED_LENGTHS lengths;
    const WCHAR *private_blob;
    ULONG public_magic;
    ULONG private_magic;
} asymmetric_algorithms[] =
{
    { RSA, NCRYPT_RSA_ALGORITHM, NCRYPT_RSA_ALGORITHM_GROUP, BCRYPT_RSA_ALG_HANDLE,
      BCRYPT_ASYMMETRIC_ENCRYPTION_INTERFACE, NCRYPT_ASYMMETRIC_ENCRYPTION_OPERATION | NCRYPT_SIGNATURE_OPERATION,
      { 512, 16384, 8, 1024 }, BCRYPT_RSAFULLPRIVATE_BLOB, BCRYPT_RSAPUBLIC_MAGIC, BCRYPT_RSAFULLPRIVATE_MAGIC },
    /* bcrypt generates FIPS 186-2 domain parameters, which end at 1024 bits */
    { DSA, BCRYPT_DSA_ALGORITHM, BCRYPT_DSA_ALGORITHM, BCRYPT_DSA_ALG_HANDLE,
      BCRYPT_SIGNATURE_INTERFACE, NCRYPT_SIGNATURE_OPERATION,
      { 512, 1024, 64, 1024 }, BCRYPT_DSA_PRIVATE_BLOB, BCRYPT_DSA_PUBLIC_MAGIC, BCRYPT_DSA_PRIVATE_MAGIC },
    { DH, BCRYPT_DH_ALGORITHM, BCRYPT_DH_ALGORITHM, BCRYPT_DH_ALG_HANDLE,
      BCRYPT_SECRET_AGREEMENT_INTERFACE, NCRYPT_SECRET_AGREEMENT_OPERATION,
      { 512, 4096, 64, 1024 }, BCRYPT_DH_PRIVATE_BLOB, BCRYPT_DH_PUBLIC_MAGIC, BCRYPT_DH_PRIVATE_MAGIC },
#define EC_ALGORITHM(type, bits, interface, operation) \
    { type##_P##bits, BCRYPT_##type##_P##bits##_ALGORITHM, NCRYPT_##type##_ALGORITHM_GROUP, \
      BCRYPT_##type##_P##bits##_ALG_HANDLE, interface, operation, { bits, bits, 0, bits }, BCRYPT_ECCPRIVATE_BLOB, \
      BCRYPT_##type##_PUBLIC_P##bits##_MAGIC, BCRYPT_##type##_PRIVATE_P##bits##_MAGIC }
    EC_ALGORITHM(ECDSA, 256, BCRYPT_SIGNATURE_INTERFACE, NCRYPT_SIGNATURE_OPERATION),
    EC_ALGORITHM(ECDSA, 384, BCRYPT_SIGNATURE_INTERFACE, NCRYPT_SIGNATURE_OPERATION),
    EC_ALGORITHM(ECDSA, 521, BCRYPT_SIGNATURE_INTERFACE, NCRYPT_SIGNATURE_OPERATION),
    EC_ALGORITHM(ECDH, 256, BCRYPT_SECRET_AGREEMENT_INTERFACE, NCRYPT_SECRET_AGREEMENT_OPERATION),
    EC_ALGORITHM(ECDH, 384, BCRYPT_SECRET_AGREEMENT_INTERFACE, NCRYPT_SECRET_AGREEMENT_OPERATION),
    EC_ALGORITHM(ECDH, 521, BCRYPT_SECRET_AGREEMENT_INTERFACE, NCRYPT_SECRET_AGREEMENT_OPERATION),
#undef EC_ALGORITHM
};

static const struct asymmetric_algorithm *asymmetric_from_algid(enum algid algid)
{
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(asymmetric_algorithms); i++)
        if (asymmetric_algorithms[i].algid == algid) return &asymmetric_algorithms[i];
    return NULL;
}

static const struct asymmetric_algorithm *asymmetric_from_name(const WCHAR *name)
{
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(asymmetric_algorithms); i++)
        if (!lstrcmpiW(asymmetric_algorithms[i].name, name)) return &asymmetric_algorithms[i];
    return NULL;
}

static const struct asymmetric_algorithm *asymmetric_from_magic(ULONG magic)
{
    unsigned int i;

    if (magic == BCRYPT_RSAPRIVATE_MAGIC) magic = BCRYPT_RSAFULLPRIVATE_MAGIC;
    for (i = 0; i < ARRAYSIZE(asymmetric_algorithms); i++)
        if (asymmetric_algorithms[i].public_magic == magic || asymmetric_algorithms[i].private_magic == magic)
            return &asymmetric_algorithms[i];
    return NULL;
}

static BOOL is_agreement_key(const struct object *object)
{
    const struct asymmetric_algorithm *asymmetric = asymmetric_from_algid(object->key.algid);

    return asymmetric && asymmetric->operations == NCRYPT_SECRET_AGREEMENT_OPERATION;
}

static void set_length_properties(struct object *object, DWORD bits)
{
    DWORD bytes = (bits + 7) / 8;

    set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&bits, sizeof(bits));
    set_object_property(object, BCRYPT_PUBLIC_KEY_LENGTH, (BYTE *)&bits, sizeof(bits));
    if (object->key.algid == RSA)
        set_object_property(object, NCRYPT_BLOCK_LENGTH_PROPERTY, (BYTE *)&bytes, sizeof(bytes));
    if (is_agreement_key(object)) return;
    if (object->key.algid == DSA) bytes = 40;
    else if (object->key.algid != RSA) bytes *= 2;
    set_object_property(object, BCRYPT_SIGNATURE_LENGTH, (BYTE *)&bytes, sizeof(bytes));
}
#endif

static struct object *create_key_object(enum algid algid, NCRYPT_PROV_HANDLE provider)
{
#ifdef __LIBERNT__
    const struct asymmetric_algorithm *asymmetric = asymmetric_from_algid(algid);
#else
    NCRYPT_SUPPORTED_LENGTHS supported_lengths = {512, 16384, 8, 1024};
#endif
    struct object *object;
    DWORD dw_value;

#ifdef __LIBERNT__
    if (asymmetric)
    {
        if (!(object = allocate_object(KEY))) return NULL;

        object->key.algid = algid;
        set_object_property(object, NCRYPT_ALGORITHM_PROPERTY, (BYTE *)asymmetric->name,
                            (lstrlenW(asymmetric->name) + 1) * sizeof(WCHAR));
        set_object_property(object, NCRYPT_ALGORITHM_GROUP_PROPERTY, (BYTE *)asymmetric->group,
                            (lstrlenW(asymmetric->group) + 1) * sizeof(WCHAR));
        set_object_property(object, NCRYPT_LENGTHS_PROPERTY, (BYTE *)&asymmetric->lengths, sizeof(asymmetric->lengths));
        set_length_properties(object, asymmetric->lengths.dwDefaultLength);
    }
    else
#endif
    switch (algid)
    {
#ifndef __LIBERNT__
    case RSA:
        if (!(object = allocate_object(KEY))) return NULL;

        object->key.algid = RSA;
        set_object_property(object, NCRYPT_ALGORITHM_PROPERTY, (BYTE *)BCRYPT_RSA_ALGORITHM,
                            sizeof(BCRYPT_RSA_ALGORITHM));
        set_object_property(object, NCRYPT_ALGORITHM_GROUP_PROPERTY, (BYTE *)BCRYPT_RSA_ALGORITHM,
                            sizeof(BCRYPT_RSA_ALGORITHM));
        set_object_property(object, NCRYPT_LENGTHS_PROPERTY, (BYTE *)&supported_lengths,
                            sizeof(supported_lengths));
        dw_value = 128;
        set_object_property(object, NCRYPT_BLOCK_LENGTH_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
        dw_value = 128;
        set_object_property(object, BCRYPT_SIGNATURE_LENGTH, (BYTE *)&dw_value, sizeof(dw_value));
        break;

    case ECDSA_P256:
        if (!(object = allocate_object(KEY))) return NULL;

        object->key.algid = ECDSA_P256;
        break;
#endif

#ifdef __LIBERNT__
    case AES:
    case RC2:
    case TDES:
    case DES:
    case DESX:
    case TDES_112:
    {
        const struct symmetric_algorithm *symmetric = symmetric_from_algid(algid);
        NCRYPT_SUPPORTED_LENGTHS lengths;

        if (!(object = allocate_object(KEY))) return NULL;

        object->key.algid = algid;
        lengths.dwMinLength = symmetric->min_length;
        lengths.dwMaxLength = symmetric->length;
        lengths.dwIncrement = symmetric->increment;
        lengths.dwDefaultLength = symmetric->length;
        set_object_property(object, NCRYPT_ALGORITHM_PROPERTY, (BYTE *)symmetric->name,
                            (lstrlenW(symmetric->name) + 1) * sizeof(WCHAR));
        set_object_property(object, NCRYPT_ALGORITHM_GROUP_PROPERTY, (BYTE *)symmetric->name,
                            (lstrlenW(symmetric->name) + 1) * sizeof(WCHAR));
        set_object_property(object, NCRYPT_LENGTHS_PROPERTY, (BYTE *)&lengths, sizeof(lengths));
        dw_value = symmetric->length;
        set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
        dw_value = symmetric->block_length;
        set_object_property(object, NCRYPT_BLOCK_LENGTH_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
        break;
    }
    case KDF:
        if (!(object = allocate_object(KEY))) return NULL;
        object->key.algid = KDF;
        break;
#endif

    default:
        ERR("Invalid algid %#x\n", algid);
        return NULL;
    }

    dw_value = 0;
    set_object_property(object, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
    dw_value = NCRYPT_ALLOW_ALL_USAGES;
    set_object_property(object, NCRYPT_KEY_USAGE_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
    dw_value = 0;
    set_object_property(object, NCRYPT_KEY_TYPE_PROPERTY, (BYTE *)&dw_value, sizeof(dw_value));
    provider_addref(provider);
    set_object_property(object, NCRYPT_PROVIDER_HANDLE_PROPERTY, (BYTE *)&provider, sizeof(provider));
    return object;
}

#ifdef __LIBERNT__
static SECURITY_STATUS keystore_set_identity(struct object *object, const WCHAR *name, DWORD flags)
{
    WCHAR unique[128];
    DWORD type = flags & NCRYPT_MACHINE_KEY_FLAG;

    if (!(object->key.name = wcsdup(name))) return NTE_NO_MEMORY;
    object->key.flags = flags;
    set_object_property(object, NCRYPT_NAME_PROPERTY, (BYTE *)name, (lstrlenW(name) + 1) * sizeof(WCHAR));
    if (keystore_unique_name(name, unique, sizeof(unique) / sizeof(unique[0])))
        set_object_property(object, NCRYPT_UNIQUE_NAME_PROPERTY, (BYTE *)unique, (lstrlenW(unique) + 1) * sizeof(WCHAR));
    set_object_property(object, NCRYPT_KEY_TYPE_PROPERTY, (BYTE *)&type, sizeof(type));
    return ERROR_SUCCESS;
}

static DWORD dword_property(struct object *object, const WCHAR *name, DWORD fallback)
{
    struct object_property *property = get_object_property(object, name);

    return property && property->value_size == sizeof(DWORD) ? *(DWORD *)property->value : fallback;
}

static SECURITY_STATUS export_blob(BCRYPT_KEY_HANDLE key, const WCHAR *type, BYTE **blob, DWORD *blob_size)
{
    NTSTATUS status;
    ULONG size = 0;

    *blob = NULL;
    if ((status = BCryptExportKey(key, NULL, type, NULL, 0, &size, 0))) return map_ntstatus(status);
    if (!(*blob = malloc(size))) return NTE_NO_MEMORY;
    if ((status = BCryptExportKey(key, NULL, type, *blob, size, &size, 0)))
    {
        free(*blob);
        *blob = NULL;
        return map_ntstatus(status);
    }
    *blob_size = size;
    return ERROR_SUCCESS;
}

static void free_secret(void *data, DWORD size)
{
    if (data) SecureZeroMemory(data, size);
    free(data);
}

static SECURITY_STATUS keystore_save(struct object *object, BOOL overwrite)
{
    const struct symmetric_algorithm *symmetric = symmetric_from_algid(object->key.algid);
    const struct asymmetric_algorithm *asymmetric = asymmetric_from_algid(object->key.algid);
    struct keystore_record record = {0};
    SECURITY_STATUS ret;

    record.algorithm = (WCHAR *)(symmetric ? symmetric->name : asymmetric->name);
    record.length = dword_property(object, NCRYPT_LENGTH_PROPERTY, 0);
    record.export_policy = dword_property(object, NCRYPT_EXPORT_POLICY_PROPERTY, 0);
    record.key_usage = dword_property(object, NCRYPT_KEY_USAGE_PROPERTY, NCRYPT_ALLOW_ALL_USAGES);
    ret = export_blob(object->key.bcrypt_key, symmetric ? BCRYPT_KEY_DATA_BLOB : asymmetric->private_blob, &record.blob,
                      &record.blob_size);
    if (ret) return ret;
    if (!(ret = keystore_pack_properties(object, &record)))
        ret = keystore_write(object->key.name, !!(object->key.flags & NCRYPT_MACHINE_KEY_FLAG), overwrite, &record);
    free(record.properties);
    free_secret(record.blob, record.blob_size);
    return ret;
}

static BOOL is_public_blob(const WCHAR *type)
{
    static const WCHAR *const public_blobs[] =
    {
        BCRYPT_PUBLIC_KEY_BLOB, BCRYPT_RSAPUBLIC_BLOB, BCRYPT_ECCPUBLIC_BLOB, BCRYPT_DSA_PUBLIC_BLOB,
        BCRYPT_DH_PUBLIC_BLOB, LEGACY_RSAPUBLIC_BLOB, LEGACY_DSA_PUBLIC_BLOB, LEGACY_DSA_V2_PUBLIC_BLOB,
        LEGACY_DH_PUBLIC_BLOB,
    };
    unsigned int i;

    for (i = 0; i < ARRAYSIZE(public_blobs); i++)
        if (!lstrcmpW(type, public_blobs[i])) return TRUE;
    return FALSE;
}

static SECURITY_STATUS finalize_symmetric_key(struct object *object)
{
    const struct symmetric_algorithm *symmetric = symmetric_from_algid(object->key.algid);
    DWORD length = dword_property(object, NCRYPT_LENGTH_PROPERTY, symmetric->length);
    UCHAR secret[32];
    NTSTATUS status;

    if (object->key.finalized) return NTE_BAD_KEY_STATE;
    if (length < symmetric->min_length || length > symmetric->length || length % 8 ||
        (symmetric->increment && (length - symmetric->min_length) % symmetric->increment))
        return NTE_INVALID_PARAMETER;
    if ((status = BCryptGenRandom(NULL, secret, length / 8, BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
        return map_ntstatus(status);
    status = BCryptGenerateSymmetricKey(symmetric->cbc, &object->key.bcrypt_key, NULL, 0, secret, length / 8, 0);
    SecureZeroMemory(secret, sizeof(secret));
    return map_ntstatus(status);
}

static SECURITY_STATUS crypt_symmetric_key(struct object *object, BOOL encrypt, BYTE *input, DWORD insize,
                                           void *padding, BYTE *output, DWORD outsize, DWORD *result, DWORD flags)
{
    NCRYPT_CIPHER_PADDING_INFO *info = padding;
    UCHAR *iv = object->key.iv;
    ULONG iv_size = symmetric_from_algid(object->key.algid)->block_length, bcrypt_flags = 0;

    if (!object->key.finalized) return NTE_BAD_KEY_STATE;
    if (flags & ~(NCRYPT_PAD_CIPHER_FLAG | NCRYPT_SILENT_FLAG)) return NTE_BAD_FLAGS;
    if (info && (flags & NCRYPT_PAD_CIPHER_FLAG))
    {
        if (info->cbSize < sizeof(*info)) return NTE_INVALID_PARAMETER;
        iv = info->pbIV;
        iv_size = info->cbIV;
        if (info->dwFlags & NCRYPT_CIPHER_BLOCK_PADDING_FLAG) bcrypt_flags = BCRYPT_BLOCK_PADDING;
    }
    if (encrypt)
        return BCryptEncrypt(object->key.bcrypt_key, input, insize, NULL, iv, iv_size, output, outsize, result,
                             bcrypt_flags);
    return BCryptDecrypt(object->key.bcrypt_key, input, insize, NULL, iv, iv_size, output, outsize, result,
                         bcrypt_flags);
}
#endif

SECURITY_STATUS WINAPI NCryptCreatePersistedKey(NCRYPT_PROV_HANDLE provider, NCRYPT_KEY_HANDLE *key,
                                                const WCHAR *algid, const WCHAR *name, DWORD keyspec, DWORD flags)
{
    struct object *object;

    TRACE("(%#Ix, %p, %s, %s, %#lx, %#lx)\n", provider, key, wine_dbgstr_w(algid),
          wine_dbgstr_w(name), keyspec, flags);

    if (!provider) return NTE_INVALID_HANDLE;
    if (!algid) return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);
#ifdef __LIBERNT__
    if (name && !(flags & NCRYPT_OVERWRITE_KEY_FLAG) &&
        keystore_exists(name, !!(flags & NCRYPT_MACHINE_KEY_FLAG)) == ERROR_SUCCESS)
        return NTE_EXISTS;
#else
    if (name) FIXME("Persistent keys are not supported\n");
#endif

#ifdef __LIBERNT__
    if (asymmetric_from_name(algid))
    {
        const struct asymmetric_algorithm *asymmetric = asymmetric_from_name(algid);
        NTSTATUS status;

        if (!(object = create_key_object(asymmetric->algid, provider))) return NTE_NO_MEMORY;
        status = BCryptGenerateKeyPair(asymmetric->handle, &object->key.bcrypt_key, asymmetric->lengths.dwDefaultLength, 0);
        if (status != STATUS_SUCCESS)
        {
            NCryptFreeObject((NCRYPT_HANDLE)object);
            return map_ntstatus(status);
        }
    }
    else if (symmetric_from_name(algid))
    {
        if (!(object = create_key_object(symmetric_from_name(algid)->algid, provider))) return NTE_NO_MEMORY;
    }
    else if (kdf_from_name(algid))
    {
        const WCHAR *kdf = kdf_from_name(algid);

        /* TODO: key derivation keys in the key store */
        if (name) return NTE_NOT_SUPPORTED;
        if (!(object = create_key_object(KDF, provider))) return NTE_NO_MEMORY;
        set_object_property(object, NCRYPT_ALGORITHM_PROPERTY, (BYTE *)kdf, (lstrlenW(kdf) + 1) * sizeof(WCHAR));
        set_object_property(object, NCRYPT_ALGORITHM_GROUP_PROPERTY, (BYTE *)kdf, (lstrlenW(kdf) + 1) * sizeof(WCHAR));
    }
#else
    if (!lstrcmpiW(algid, BCRYPT_RSA_ALGORITHM))
    {
        NTSTATUS status;
        DWORD default_bitlen = 1024;

        if (!(object = create_key_object(RSA, provider)))
        {
            ERR("Error allocating memory\n");
            return NTE_NO_MEMORY;
        }

        status = BCryptGenerateKeyPair(BCRYPT_RSA_ALG_HANDLE, &object->key.bcrypt_key, default_bitlen, 0);
        if (status != STATUS_SUCCESS)
        {
            ERR("Error generating key pair %#lx\n", status);
            free(object);
            return map_ntstatus(status);
        }

        set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&default_bitlen, sizeof(default_bitlen));
        set_object_property(object, BCRYPT_PUBLIC_KEY_LENGTH, (BYTE *)&default_bitlen, sizeof(default_bitlen));
    }
    else if (!lstrcmpiW(algid, BCRYPT_ECDSA_P256_ALGORITHM))
    {
        NTSTATUS status;
        DWORD bitlen = 256;

        if (!(object = create_key_object(ECDSA_P256, provider)))
            return NTE_NO_MEMORY;

        status = BCryptGenerateKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, &object->key.bcrypt_key, bitlen, 0);
        if (status != STATUS_SUCCESS)
        {
            free(object);
            return map_ntstatus(status);
        }

        set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&bitlen, sizeof(bitlen));
        set_object_property(object, BCRYPT_PUBLIC_KEY_LENGTH, (BYTE *)&bitlen, sizeof(bitlen));
    }
#endif
    else
    {
        FIXME("Algorithm not handled %s\n", wine_dbgstr_w(algid));
        return NTE_NOT_SUPPORTED;
    }

#ifdef __LIBERNT__
    if (name && keystore_set_identity(object, name, flags))
    {
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return NTE_NO_MEMORY;
    }
#endif
    *key = (NCRYPT_KEY_HANDLE)object;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptDecrypt(NCRYPT_KEY_HANDLE key, BYTE *input, DWORD insize, void *padding,
                                     BYTE *output, DWORD outsize, DWORD *result, DWORD flags)
{
#ifdef __LIBERNT__
    struct object *key_object = (struct object *)key;

    TRACE("(%#Ix, %p, %lu, %p, %p, %lu, %p, %#lx)\n", key, input, insize, padding,
          output, outsize, result, flags);

    if (key_object && key_object->type == KEY && symmetric_from_algid(key_object->key.algid))
        return crypt_symmetric_key(key_object, FALSE, input, insize, padding, output, outsize, result, flags);
    if (flags & ~(NCRYPT_NO_PADDING_FLAG | NCRYPT_PAD_OAEP_FLAG | NCRYPT_PAD_PKCS1_FLAG | NCRYPT_SILENT_FLAG))
        return NTE_BAD_FLAGS;
    if (!key_object || key_object->type != KEY) return NTE_INVALID_HANDLE;
    if (!key_object->key.finalized) return NTE_BAD_KEY_STATE;
    return map_ntstatus(BCryptDecrypt(key_object->key.bcrypt_key, input, insize, padding, NULL, 0, output, outsize,
                                      result, flags & ~NCRYPT_SILENT_FLAG));
#else
    FIXME("(%#Ix, %p, %lu, %p, %p, %lu, %p, %#lx): stub\n", key, input, insize, padding,
          output, outsize, result, flags);
    return NTE_NOT_SUPPORTED;
#endif
}

SECURITY_STATUS WINAPI NCryptDeleteKey(NCRYPT_KEY_HANDLE key, DWORD flags)
{
#ifdef __LIBERNT__
    struct object *object = (struct object *)key;
    SECURITY_STATUS ret = ERROR_SUCCESS;

    TRACE("(%#Ix, %#lx)\n", key, flags);

    if (!object || object->type != KEY) return NTE_INVALID_HANDLE;
    if (object->key.name)
        ret = keystore_delete(object->key.name, !!(object->key.flags & NCRYPT_MACHINE_KEY_FLAG));
    if (ret == ERROR_SUCCESS) NCryptFreeObject(key);
    return ret;
#else
    FIXME("(%#Ix, %#lx): stub\n", key, flags);
    return NTE_NOT_SUPPORTED;
#endif
}

SECURITY_STATUS WINAPI NCryptEncrypt(NCRYPT_KEY_HANDLE key, BYTE *input, DWORD insize, void *padding,
                                     BYTE *output, DWORD outsize, DWORD *result, DWORD flags)
{
    struct object *key_object = (struct object *)key;

    TRACE("(%#Ix, %p, %lu, %p, %p, %lu, %p, %#lx)\n", key, input, insize, padding,
          output, outsize, result, flags);

#ifdef __LIBERNT__
    if (key_object && key_object->type == KEY && symmetric_from_algid(key_object->key.algid))
        return crypt_symmetric_key(key_object, TRUE, input, insize, padding, output, outsize, result, flags);
#endif
    if (flags & ~(NCRYPT_NO_PADDING_FLAG | NCRYPT_PAD_OAEP_FLAG
                | NCRYPT_PAD_PKCS1_FLAG | NCRYPT_SILENT_FLAG))
    {
        FIXME("Flags %lx not supported\n", flags);
        return NTE_BAD_FLAGS;
    }

#ifdef __LIBERNT__
    if (!key_object || key_object->type != KEY) return NTE_INVALID_HANDLE;
    if (!key_object->key.finalized) return NTE_BAD_KEY_STATE;
#else
    if (flags & NCRYPT_NO_PADDING_FLAG || flags & NCRYPT_PAD_OAEP_FLAG)
    {
        FIXME("No padding and oaep padding not supported\n");
        return NTE_NOT_SUPPORTED;
    }

    if (key_object->type != KEY) return NTE_INVALID_HANDLE;
#endif

#ifdef __LIBERNT__
    flags &= ~NCRYPT_SILENT_FLAG;
#endif
    return map_ntstatus(BCryptEncrypt(key_object->key.bcrypt_key, input, insize, padding,
                                      NULL, 0, output, outsize, result, flags));
}

SECURITY_STATUS WINAPI NCryptEnumAlgorithms(NCRYPT_PROV_HANDLE provider, DWORD alg_ops,
                                            DWORD *alg_count, NCryptAlgorithmName **alg_list, DWORD flags)
{
#ifdef __LIBERNT__
    struct
    {
        const WCHAR *name;
        DWORD class;
        DWORD operations;
    }
    algorithms[ARRAYSIZE(asymmetric_algorithms) + ARRAYSIZE(symmetric_algorithms)];
    NCryptAlgorithmName *names;
    DWORD count = 0, size = 0, i;
    WCHAR *strings;

    TRACE("(%#Ix, %#lx, %p, %p, %#lx)\n", provider, alg_ops, alg_count, alg_list, flags);

    if (!provider) return NTE_INVALID_HANDLE;
    if (!alg_count || !alg_list) return NTE_INVALID_PARAMETER;
    if (flags & ~NCRYPT_SILENT_FLAG) return NTE_BAD_FLAGS;
    for (i = 0; i < ARRAYSIZE(asymmetric_algorithms); i++)
    {
        algorithms[i].name = asymmetric_algorithms[i].name;
        algorithms[i].class = asymmetric_algorithms[i].class;
        algorithms[i].operations = asymmetric_algorithms[i].operations;
    }
    for (i = 0; i < ARRAYSIZE(symmetric_algorithms); i++)
    {
        algorithms[ARRAYSIZE(asymmetric_algorithms) + i].name = symmetric_algorithms[i].name;
        algorithms[ARRAYSIZE(asymmetric_algorithms) + i].class = BCRYPT_CIPHER_INTERFACE;
        algorithms[ARRAYSIZE(asymmetric_algorithms) + i].operations = NCRYPT_CIPHER_OPERATION;
    }
    for (i = 0; i < sizeof(algorithms) / sizeof(algorithms[0]); i++)
    {
        if (alg_ops && !(algorithms[i].operations & alg_ops)) continue;
        size += (lstrlenW(algorithms[i].name) + 1) * sizeof(WCHAR);
        count++;
    }
    if (!(names = malloc(count * sizeof(*names) + size))) return NTE_NO_MEMORY;
    strings = (WCHAR *)(names + count);
    count = 0;
    for (i = 0; i < sizeof(algorithms) / sizeof(algorithms[0]); i++)
    {
        if (alg_ops && !(algorithms[i].operations & alg_ops)) continue;
        names[count].pszName = strings;
        lstrcpyW(strings, algorithms[i].name);
        strings += lstrlenW(algorithms[i].name) + 1;
        names[count].dwClass = algorithms[i].class;
        names[count].dwAlgOperations = algorithms[i].operations;
        names[count].dwFlags = 0;
        count++;
    }
    *alg_count = count;
    *alg_list = names;
    return ERROR_SUCCESS;
#else
    FIXME("(%#Ix, %#lx, %p, %p, %#lx): stub\n", provider, alg_ops, alg_count, alg_list, flags);
    return NTE_NOT_SUPPORTED;
#endif
}

SECURITY_STATUS WINAPI NCryptEnumStorageProviders(DWORD *count, NCryptProviderName **list, DWORD flags)
{
    static const WCHAR *const providers[] =
    {
        MS_KEY_STORAGE_PROVIDER,
        MS_PLATFORM_KEY_STORAGE_PROVIDER,
        MS_SMART_CARD_KEY_STORAGE_PROVIDER,
    };
    const DWORD total = sizeof(providers) / sizeof(providers[0]);
    NCryptProviderName *names;
    DWORD size = 0, i;
    WCHAR *strings;

    TRACE("(%p, %p, %#lx)\n", count, list, flags);

    if (!count || !list) return NTE_INVALID_PARAMETER;
    if (flags & ~NCRYPT_SILENT_FLAG) return NTE_BAD_FLAGS;
    for (i = 0; i < total; i++)
        size += (lstrlenW(providers[i]) + 1) * sizeof(WCHAR);
    if (!(names = malloc(total * sizeof(*names) + size))) return NTE_NO_MEMORY;
    strings = (WCHAR *)(names + total);
    for (i = 0; i < total; i++)
    {
        names[i].pszName = strings;
        names[i].pszComment = NULL;
        lstrcpyW(strings, providers[i]);
        strings += lstrlenW(providers[i]) + 1;
    }
    *count = total;
    *list = names;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptEnumKeys(NCRYPT_PROV_HANDLE provider, const WCHAR *scope,
                                      NCryptKeyName **key_name, PVOID *enum_state, DWORD flags)
{
#ifdef __LIBERNT__
    TRACE("(%#Ix, %p, %p, %p, %#lx)\n", provider, scope, key_name, enum_state, flags);

    if (!provider) return NTE_INVALID_HANDLE;
    if (flags & ~(NCRYPT_MACHINE_KEY_FLAG | NCRYPT_SILENT_FLAG)) return NTE_BAD_FLAGS;
    return keystore_enum(!!(flags & NCRYPT_MACHINE_KEY_FLAG), enum_state, key_name);
#else
    FIXME("(%#Ix, %p, %p, %p, %#lx): stub\n", provider, scope, key_name, enum_state, flags);
    return NTE_NOT_SUPPORTED;
#endif
}

SECURITY_STATUS WINAPI NCryptFinalizeKey(NCRYPT_KEY_HANDLE handle, DWORD flags)
{
    struct object *object = (struct object *)handle;
    DWORD key_length;
    struct object_property *prop;
    NTSTATUS status;
#ifdef __LIBERNT__
    SECURITY_STATUS ret;
#endif

    TRACE("(%#Ix, %#lx)\n", handle, flags);

    if (!object || object->type != KEY) return NTE_INVALID_HANDLE;

#ifdef __LIBERNT__
    if (object->key.imported)
    {
        if (object->key.finalized) return NTE_INVALID_HANDLE;
        if (object->key.name && (ret = keystore_save(object, !!(object->key.flags & NCRYPT_OVERWRITE_KEY_FLAG)))) return ret;
        object->key.finalized = TRUE;
        return ERROR_SUCCESS;
    }
    if (object->key.algid == KDF) return NTE_BAD_KEY_STATE; /* it has no secret yet */
    if (symmetric_from_algid(object->key.algid))
    {
        if ((ret = finalize_symmetric_key(object))) return ret;
        if (object->key.name && (ret = keystore_save(object, !!(object->key.flags & NCRYPT_OVERWRITE_KEY_FLAG))))
        {
            BCryptDestroyKey(object->key.bcrypt_key);
            object->key.bcrypt_key = NULL;
            return ret;
        }
        object->key.finalized = TRUE;
        return ERROR_SUCCESS;
    }
#endif
    if (!(prop = get_object_property(object, NCRYPT_LENGTH_PROPERTY))) return NTE_INVALID_HANDLE;
#ifdef __LIBERNT__
    if (object->key.finalized) return NTE_INVALID_HANDLE;
    if (prop->value_size != sizeof(key_length)) return NTE_INVALID_PARAMETER;
#endif
    key_length = *(DWORD *)prop->value;
    status = BCryptSetProperty(object->key.bcrypt_key, BCRYPT_KEY_LENGTH, (UCHAR *)&key_length, sizeof(key_length), 0);
    if (status != STATUS_SUCCESS)
    {
        ERR("Error setting key length property\n");
        return map_ntstatus(status);
    }

    status = BCryptFinalizeKeyPair(object->key.bcrypt_key, 0);
    if (status != STATUS_SUCCESS)
    {
        ERR("Error finalizing key pair\n");
        return map_ntstatus(status);
    }

#ifdef __LIBERNT__
    /* the pair exists now: when saving fails, a second call only saves it again */
    object->key.imported = TRUE;
    if (object->key.name && (ret = keystore_save(object, !!(object->key.flags & NCRYPT_OVERWRITE_KEY_FLAG)))) return ret;
    object->key.finalized = TRUE;
#endif
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptFreeBuffer(PVOID buf)
{
#ifdef __LIBERNT__
    TRACE("(%p)\n", buf);
    free(buf);
    return ERROR_SUCCESS;
#else
    FIXME("(%p): stub\n", buf);
    return NTE_NOT_SUPPORTED;
#endif
}

static SECURITY_STATUS free_key_object(struct key *key)
{
#ifdef __LIBERNT__
    if (key->signing_key) BCryptDestroyKey(key->signing_key);
    key->signing_key = NULL;
    if (!key->bcrypt_key) return ERROR_SUCCESS;
#endif
    return map_ntstatus( BCryptDestroyKey(key->bcrypt_key) );
}

SECURITY_STATUS WINAPI NCryptFreeObject(NCRYPT_HANDLE handle)
{
    struct object *object = (struct object *)handle;
    SECURITY_STATUS ret = STATUS_SUCCESS;
    unsigned int i;

    TRACE("(%#Ix)\n", handle);

    if (!object)
    {
        WARN("invalid handle %#Ix\n", handle);
        return NTE_INVALID_HANDLE;
    }
#ifdef __LIBERNT__
    if (object->magic != NCRYPT_OBJECT_MAGIC)
    {
        WARN("invalid handle %#Ix\n", handle);
        return NTE_INVALID_HANDLE;
    }
#endif

    switch (object->type)
    {
    case KEY:
    {
        if ((ret = free_key_object(&object->key))) return ret;
#ifdef __LIBERNT__
        free(object->key.name);
#endif
        break;
    }
    case STORAGE_PROVIDER:
        if (InterlockedDecrement(&object->refs))
            return 0;
        break;
#ifdef __LIBERNT__
    case SECRET:
        if ((ret = map_ntstatus(BCryptDestroySecret(object->secret)))) return ret;
        break;
#endif

    default:
        WARN("invalid handle %#Ix\n", handle);
        return NTE_INVALID_HANDLE;
    }

    for (i = 0; i < object->num_properties; i++)
    {
#ifdef __LIBERNT__
        /* a custom property comes from the caller or the key file: its value is never a handle */
        if (!object->properties[i].custom && object->properties[i].value &&
            object->properties[i].value_size == sizeof(NCRYPT_HANDLE) && object->properties[i].key &&
            !wcscmp(object->properties[i].key, NCRYPT_PROVIDER_HANDLE_PROPERTY))
#else
        if (object->properties[i].key && !wcscmp(object->properties[i].key, NCRYPT_PROVIDER_HANDLE_PROPERTY))
#endif
            NCryptFreeObject(*(NCRYPT_HANDLE *)object->properties[i].value);

        free(object->properties[i].key);
        free(object->properties[i].value);
    }
    free(object->properties);
#ifdef __LIBERNT__
    object->magic = 0;
#endif
    free(object);
    return ret;
}

#ifdef __LIBERNT__
/* a stored policy holds its strings behind the structure and offsets in place of the pointers */
static SECURITY_STATUS store_ui_policy(struct object *object, const BYTE *input, DWORD insize)
{
    const NCRYPT_UI_POLICY *policy = (const NCRYPT_UI_POLICY *)input;
    const WCHAR *strings[3];
    NCRYPT_UI_POLICY *copy;
    SIZE_T sizes[3], size = sizeof(*copy), offset = sizeof(*copy);
    SECURITY_STATUS ret;
    unsigned int i;

    if (insize < sizeof(*policy)) return NTE_INVALID_PARAMETER;
    strings[0] = policy->pszCreationTitle;
    strings[1] = policy->pszFriendlyName;
    strings[2] = policy->pszDescription;
    for (i = 0; i < 3; i++)
    {
        sizes[i] = strings[i] ? (wcslen(strings[i]) + 1) * sizeof(WCHAR) : 0;
        size += sizes[i];
    }
    if (size > NCRYPT_MAX_PROPERTY_DATA) return NTE_INVALID_PARAMETER;
    if (!(copy = malloc(size))) return NTE_NO_MEMORY;
    *copy = *policy;
    for (i = 0; i < 3; i++)
    {
        const WCHAR *stored = strings[i] ? (const WCHAR *)offset : NULL;

        if (strings[i]) memcpy((BYTE *)copy + offset, strings[i], sizes[i]);
        if (i == 0) copy->pszCreationTitle = stored;
        else if (i == 1) copy->pszFriendlyName = stored;
        else copy->pszDescription = stored;
        offset += sizes[i];
    }
    ret = set_object_property(object, NCRYPT_UI_POLICY_PROPERTY, (BYTE *)copy, size);
    free(copy);
    return ret;
}

static void relocate_ui_policy(NCRYPT_UI_POLICY *policy)
{
    BYTE *base = (BYTE *)policy;

    if (policy->pszCreationTitle) policy->pszCreationTitle = (const WCHAR *)(base + (ULONG_PTR)policy->pszCreationTitle);
    if (policy->pszFriendlyName) policy->pszFriendlyName = (const WCHAR *)(base + (ULONG_PTR)policy->pszFriendlyName);
    if (policy->pszDescription) policy->pszDescription = (const WCHAR *)(base + (ULONG_PTR)policy->pszDescription);
}
#endif

SECURITY_STATUS WINAPI NCryptGetProperty(NCRYPT_HANDLE handle, const WCHAR *name, BYTE *output,
                                         DWORD outsize, DWORD *result, DWORD flags)
{
    struct object *object = (struct object *)handle;
    const struct object_property *property;

    TRACE("(%#Ix, %s, %p, %lu, %p, %#lx)\n", handle, wine_dbgstr_w(name), output, outsize, result, flags);
    if (flags & ~NCRYPT_PERSIST_ONLY_FLAG) FIXME("flags %#lx not supported\n", flags);

    if (!object) return NTE_INVALID_HANDLE;
#ifdef __LIBERNT__
    if (object->type == KEY && (flags & NCRYPT_PERSIST_ONLY_FLAG))
    {
        if (!name) return NTE_INVALID_PARAMETER;
        if (!(property = find_object_property(object, name, TRUE))) return NTE_NOT_FOUND;
    }
    else if (!(property = get_object_property(object, name)))
    {
        static const WCHAR *const unset_properties[] =
        {
            NCRYPT_UI_POLICY_PROPERTY,
            NCRYPT_WINDOW_HANDLE_PROPERTY,
            NCRYPT_USE_CONTEXT_PROPERTY,
            NCRYPT_LAST_MODIFIED_PROPERTY,
            NCRYPT_CERTIFICATE_PROPERTY,
        };
        unsigned int i;

        if (object->type != KEY || !name) return NTE_INVALID_PARAMETER;
        if (!lstrcmpW(name, NCRYPT_CHAINING_MODE_PROPERTY)) return NTE_NO_KEY;
        if (!lstrcmpW(name, NCRYPT_SECURITY_DESCR_PROPERTY) &&
            !(flags & (OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                       DACL_SECURITY_INFORMATION | SACL_SECURITY_INFORMATION)))
        {
            return NTE_BAD_FLAGS;
        }
        for (i = 0; i < sizeof(unset_properties) / sizeof(unset_properties[0]); i++)
        {
            if (!lstrcmpW(name, unset_properties[i])) return NTE_NOT_FOUND;
        }
        return NTE_NOT_SUPPORTED;
    }
#else
    if (!(property = get_object_property(object, name))) return NTE_INVALID_PARAMETER;
#endif

    *result = property->value_size;
    if (!output) return ERROR_SUCCESS;
    if (outsize < property->value_size) return NTE_BUFFER_TOO_SMALL;

    memcpy(output, property->value, property->value_size);
#ifdef __LIBERNT__
    if (property->custom) return ERROR_SUCCESS;
    if (!wcscmp(name, NCRYPT_UI_POLICY_PROPERTY)) relocate_ui_policy((NCRYPT_UI_POLICY *)output);
#endif
    if (!wcscmp(name, NCRYPT_PROVIDER_HANDLE_PROPERTY))
        provider_addref(*(NCRYPT_PROV_HANDLE*)property->value);
    return ERROR_SUCCESS;
}

#ifdef __LIBERNT__
struct key_parameters
{
    const WCHAR *name;
    const WCHAR *secret;
    DWORD secret_length;
    const char *pbe_oid;
    const CRYPT_PKCS12_PBE_PARAMS *pbe_params;
};

static BOOL wide_buffer(const NCryptBuffer *buffer, const WCHAR **value, DWORD *length)
{
    const WCHAR *string = buffer->pvBuffer;

    if (!string || buffer->cbBuffer < sizeof(WCHAR) || buffer->cbBuffer % sizeof(WCHAR)) return FALSE;
    *length = buffer->cbBuffer / sizeof(WCHAR);
    if (string[*length - 1]) return FALSE;
    (*length)--;
    *value = string;
    return TRUE;
}

static SECURITY_STATUS parse_key_parameters(const NCryptBufferDesc *params, BOOL pkcs8, BOOL export,
                                            struct key_parameters *parameters)
{
    DWORD length;
    ULONG i;

    memset(parameters, 0, sizeof(*parameters));
    for (i = 0; params && i < params->cBuffers; i++)
    {
        const NCryptBuffer *buffer = &params->pBuffers[i];

        switch (pkcs8 || buffer->BufferType == NCRYPTBUFFER_PKCS_KEY_NAME ? buffer->BufferType : ~0u)
        {
        case NCRYPTBUFFER_PKCS_KEY_NAME:
            if (export) return NTE_NOT_SUPPORTED;
            if (!wide_buffer(buffer, &parameters->name, &length) || !parameters->name[0]) return NTE_INVALID_PARAMETER;
            break;
        case NCRYPTBUFFER_PKCS_SECRET:
            if (!wide_buffer(buffer, &parameters->secret, &parameters->secret_length)) return NTE_INVALID_PARAMETER;
            break;
        case NCRYPTBUFFER_PKCS_ALG_OID:
            if (!export) return NTE_NOT_SUPPORTED;
            parameters->pbe_oid = buffer->pvBuffer;
            if (!parameters->pbe_oid || !buffer->cbBuffer || parameters->pbe_oid[buffer->cbBuffer - 1])
                return NTE_INVALID_PARAMETER;
            break;
        case NCRYPTBUFFER_PKCS_ALG_PARAM:
            if (!export) return NTE_NOT_SUPPORTED;
            parameters->pbe_params = buffer->pvBuffer;
            if (!parameters->pbe_params || buffer->cbBuffer < sizeof(*parameters->pbe_params) ||
                parameters->pbe_params->cbSalt > buffer->cbBuffer - sizeof(*parameters->pbe_params))
                return NTE_INVALID_PARAMETER;
            break;
        default:
            FIXME("Parameter type %lu not implemented\n", buffer->BufferType);
            return NTE_NOT_SUPPORTED;
        }
    }
    return ERROR_SUCCESS;
}

static SECURITY_STATUS import_cipher_blob(NCRYPT_PROV_HANDLE provider, const BYTE *data, DWORD size, struct object **ret)
{
    const NCRYPT_KEY_BLOB_HEADER *header = (const NCRYPT_KEY_BLOB_HEADER *)data;
    const struct symmetric_algorithm *symmetric;
    const WCHAR *name;
    struct object *object;
    NTSTATUS status;
    DWORD bits;

    if (size < sizeof(*header) || header->cbSize != sizeof(*header) || header->dwMagic != NCRYPT_CIPHER_KEY_BLOB_MAGIC ||
        header->cbAlgName < sizeof(WCHAR) || header->cbAlgName % sizeof(WCHAR) ||
        header->cbAlgName > size - sizeof(*header) || header->cbKeyData != size - sizeof(*header) - header->cbAlgName)
        return NTE_BAD_DATA;
    name = (const WCHAR *)(header + 1);
    if (name[header->cbAlgName / sizeof(WCHAR) - 1]) return NTE_BAD_DATA;
    if (!(symmetric = symmetric_from_name(name))) return NTE_NOT_SUPPORTED;
    if (header->cbKeyData > symmetric->length / 8 || header->cbKeyData < symmetric->min_length / 8) return NTE_BAD_DATA;
    bits = header->cbKeyData * 8;
    if (symmetric->increment && (bits - symmetric->min_length) % symmetric->increment) return NTE_BAD_DATA;
    if (!(object = create_key_object(symmetric->algid, provider))) return NTE_NO_MEMORY;
    status = BCryptGenerateSymmetricKey(symmetric->cbc, &object->key.bcrypt_key, NULL, 0,
                                        (UCHAR *)name + header->cbAlgName, header->cbKeyData, 0);
    if (status)
    {
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return map_ntstatus(status);
    }
    set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&bits, sizeof(bits));
    *ret = object;
    return ERROR_SUCCESS;
}

static SECURITY_STATUS import_key_blob(NCRYPT_PROV_HANDLE provider, const WCHAR *type, BYTE *data, DWORD size,
                                       struct object **ret)
{
    BOOL legacy = type && !lstrcmpW(type, LEGACY_RSAPRIVATE_BLOB);
    const struct asymmetric_algorithm *asymmetric;
    struct object *object;
    NTSTATUS status;
    DWORD bits;
    ULONG magic, result;

    if (type && !lstrcmpW(type, NCRYPT_CIPHER_KEY_BLOB)) return import_cipher_blob(provider, data, size, ret);
    if (size < sizeof(magic)) return NTE_INVALID_PARAMETER;
    memcpy(&magic, data, sizeof(magic));
    if (!(asymmetric = legacy ? asymmetric_from_algid(RSA) : asymmetric_from_magic(magic)))
    {
        FIXME("Unhandled key magic %#lx\n", magic);
        return NTE_INVALID_PARAMETER;
    }
    if (!(object = create_key_object(asymmetric->algid, provider))) return NTE_NO_MEMORY;
    status = BCryptImportKeyPair(asymmetric->handle, NULL, type, &object->key.bcrypt_key, data, size, 0);
    if (!status && legacy)
        status = BCryptGetProperty(object->key.bcrypt_key, BCRYPT_KEY_STRENGTH, (UCHAR *)&bits, sizeof(bits), &result, 0);
    if (status)
    {
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return map_ntstatus(status);
    }
    if (!legacy)
    {
        object->key.public_only = magic == asymmetric->public_magic;
        if (asymmetric->algid == RSA) bits = ((BCRYPT_RSAKEY_BLOB *)data)->BitLength;
        else if (asymmetric->algid == DSA) bits = ((BCRYPT_DSA_KEY_BLOB *)data)->cbKey * 8;
        else if (asymmetric->algid == DH) bits = ((BCRYPT_DH_KEY_BLOB *)data)->cbKey * 8;
        else bits = asymmetric->lengths.dwDefaultLength;
    }
    set_length_properties(object, bits);
    *ret = object;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptImportKey(NCRYPT_PROV_HANDLE provider, NCRYPT_KEY_HANDLE decrypt_key,
                                       const WCHAR *type, NCryptBufferDesc *params, NCRYPT_KEY_HANDLE *handle,
                                       BYTE *data, DWORD datasize, DWORD flags)
{
    BOOL pkcs8 = type && !lstrcmpW(type, NCRYPT_PKCS8_PRIVATE_KEY_BLOB);
    struct key_parameters parameters;
    struct object *object = NULL;
    BYTE *plain = NULL, *blob = NULL;
    DWORD plain_size = 0, blob_size = 0;
    SECURITY_STATUS ret;

    TRACE("(%#Ix, %#Ix, %s, %p, %p, %p, %lu, %#lx)\n", provider, decrypt_key, wine_dbgstr_w(type),
          params, handle, data, datasize, flags);

    if (decrypt_key)
    {
        FIXME("Key blob decryption not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if ((ret = parse_key_parameters(params, pkcs8, FALSE, &parameters))) return ret;
    if (flags & ~(NCRYPT_SILENT_FLAG | NCRYPT_MACHINE_KEY_FLAG | NCRYPT_OVERWRITE_KEY_FLAG | NCRYPT_DO_NOT_FINALIZE_FLAG))
    {
        WARN("Invalid flags %#lx\n", flags);
        return NTE_BAD_FLAGS;
    }
    if (!data || !handle) return NTE_INVALID_PARAMETER;
    if (parameters.name && !(flags & NCRYPT_OVERWRITE_KEY_FLAG) &&
        keystore_exists(parameters.name, !!(flags & NCRYPT_MACHINE_KEY_FLAG)) == ERROR_SUCCESS)
        return NTE_EXISTS;

    if (!pkcs8)
    {
        ret = import_key_blob(provider, type, data, datasize, &object);
    }
    else
    {
        if (parameters.secret &&
            !(ret = pkcs8_decrypt(data, datasize, parameters.secret, parameters.secret_length, &plain, &plain_size)))
            ret = pkcs8_decode(plain, plain_size, &blob, &blob_size);
        else if (!parameters.secret)
            ret = pkcs8_decode(data, datasize, &blob, &blob_size);
        if (!ret) ret = import_key_blob(provider, BCRYPT_PRIVATE_KEY_BLOB, blob, blob_size, &object);
        free_secret(plain, plain_size);
        free_secret(blob, blob_size);
    }
    if (ret) return ret;

    object->key.imported = TRUE;
    if (parameters.name)
        ret = keystore_set_identity(object, parameters.name, flags & (NCRYPT_MACHINE_KEY_FLAG | NCRYPT_OVERWRITE_KEY_FLAG));
    if (!ret && !(flags & NCRYPT_DO_NOT_FINALIZE_FLAG)) ret = NCryptFinalizeKey((NCRYPT_KEY_HANDLE)object, 0);
    if (ret)
    {
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return ret;
    }
    *handle = (NCRYPT_KEY_HANDLE)object;
    return ERROR_SUCCESS;
}

static SECURITY_STATUS export_pkcs8(struct object *object, const struct key_parameters *parameters, BYTE **data,
                                    DWORD *size)
{
    const struct asymmetric_algorithm *asymmetric = asymmetric_from_algid(object->key.algid);
    DWORD blob_size = 0, plain_size = 0;
    BYTE *blob = NULL, *plain = NULL;
    SECURITY_STATUS ret;

    if (!asymmetric) return NTE_NOT_SUPPORTED;
    if (!parameters->secret && (parameters->pbe_oid || parameters->pbe_params)) return NTE_INVALID_PARAMETER;
    ret = export_blob(object->key.bcrypt_key, asymmetric->private_blob, &blob, &blob_size);
    if (!ret) ret = pkcs8_encode(blob, blob_size, &plain, &plain_size);
    free_secret(blob, blob_size);
    if (ret || !parameters->secret)
    {
        *data = plain;
        *size = plain_size;
        return ret;
    }
    ret = pkcs8_encrypt(plain, plain_size, parameters->secret, parameters->secret_length, parameters->pbe_oid,
                        parameters->pbe_params, data, size);
    free_secret(plain, plain_size);
    return ret;
}

static SECURITY_STATUS export_cipher_blob(struct object *object, BYTE **data, DWORD *size)
{
    const struct symmetric_algorithm *symmetric = symmetric_from_algid(object->key.algid);
    BCRYPT_KEY_DATA_BLOB_HEADER *blob = NULL;
    NCRYPT_KEY_BLOB_HEADER *header;
    DWORD blob_size = 0, name_size;
    SECURITY_STATUS ret;

    if (!symmetric) return NTE_NOT_SUPPORTED;
    if (!object->key.finalized) return NTE_BAD_KEY_STATE;
    if ((ret = export_blob(object->key.bcrypt_key, BCRYPT_KEY_DATA_BLOB, (BYTE **)&blob, &blob_size))) return ret;
    name_size = (lstrlenW(symmetric->name) + 1) * sizeof(WCHAR);
    *size = sizeof(*header) + name_size + blob->cbKeyData;
    if ((header = malloc(*size)))
    {
        header->cbSize = sizeof(*header);
        header->dwMagic = NCRYPT_CIPHER_KEY_BLOB_MAGIC;
        header->cbAlgName = name_size;
        header->cbKeyData = blob->cbKeyData;
        memcpy(header + 1, symmetric->name, name_size);
        memcpy((BYTE *)(header + 1) + name_size, blob + 1, blob->cbKeyData);
    }
    free_secret(blob, blob_size);
    *data = (BYTE *)header;
    return header ? ERROR_SUCCESS : NTE_NO_MEMORY;
}

SECURITY_STATUS WINAPI NCryptExportKey(NCRYPT_KEY_HANDLE key, NCRYPT_KEY_HANDLE encrypt_key, const WCHAR *type,
                                       NCryptBufferDesc *params, BYTE *output, DWORD output_len, DWORD *ret_len,
                                       DWORD flags)
{
    struct object *object = (struct object *)key;
    struct key_parameters parameters;
    DWORD needed = NCRYPT_ALLOW_PLAINTEXT_EXPORT_FLAG, size = 0;
    SECURITY_STATUS ret;
    BYTE *data = NULL;
    BOOL pkcs8;

    TRACE("(%#Ix, %#Ix, %s, %p, %p, %lu, %p, %#lx)\n", key, encrypt_key, wine_dbgstr_w(type), params, output,
          output_len, ret_len, flags);

    if (encrypt_key)
    {
        FIXME("Key blob encryption not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if (!object || object->type != KEY) return NTE_INVALID_HANDLE;
    if (!type || !ret_len) return NTE_INVALID_PARAMETER;
    if (object->key.algid == KDF) return NTE_NOT_SUPPORTED;
    pkcs8 = !lstrcmpW(type, NCRYPT_PKCS8_PRIVATE_KEY_BLOB);
    if ((ret = parse_key_parameters(params, pkcs8, TRUE, &parameters))) return ret;
    if (pkcs8 && parameters.secret) needed |= NCRYPT_ALLOW_EXPORT_FLAG;
    if (!is_public_blob(type) && !(dword_property(object, NCRYPT_EXPORT_POLICY_PROPERTY, 0) & needed))
        return NTE_NOT_SUPPORTED;

    if (pkcs8) ret = export_pkcs8(object, &parameters, &data, &size);
    else if (!lstrcmpW(type, NCRYPT_CIPHER_KEY_BLOB)) ret = export_cipher_blob(object, &data, &size);
    else return map_ntstatus(BCryptExportKey(object->key.bcrypt_key, NULL, type, output, output_len, ret_len, 0));
    if (ret) return ret;
    *ret_len = size;
    if (output && output_len < size) ret = NTE_BUFFER_TOO_SMALL;
    else if (output) memcpy(output, data, size);
    free_secret(data, size);
    return ret;
}
#else
SECURITY_STATUS WINAPI NCryptImportKey(NCRYPT_PROV_HANDLE provider, NCRYPT_KEY_HANDLE decrypt_key,
                                       const WCHAR *type, NCryptBufferDesc *params, NCRYPT_KEY_HANDLE *handle,
                                       BYTE *data, DWORD datasize, DWORD flags)
{
    BCRYPT_KEY_BLOB *header = (BCRYPT_KEY_BLOB *)data;
    struct object *object;

    TRACE("(%#Ix, %#Ix, %s, %p, %p, %p, %lu, %#lx)\n", provider, decrypt_key, wine_dbgstr_w(type),
          params, handle, data, datasize, flags);

    if (decrypt_key)
    {
        FIXME("Key blob decryption not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if (params)
    {
        FIXME("Parameter information not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if (flags == NCRYPT_SILENT_FLAG)
    {
        FIXME("Silent flag not implemented\n");
    }
    else if (flags)
    {
        WARN("Invalid flags %#lx\n", flags);
        return NTE_BAD_FLAGS;
    }
    if (!header) return NTE_INVALID_PARAMETER;

    switch(header->Magic)
    {
    case BCRYPT_RSAFULLPRIVATE_MAGIC:
    case BCRYPT_RSAPRIVATE_MAGIC:
    case BCRYPT_RSAPUBLIC_MAGIC:
    {
        NTSTATUS status;
        BCRYPT_RSAKEY_BLOB *rsablob = (BCRYPT_RSAKEY_BLOB *)data;

        if (!(object = create_key_object(RSA, provider)))
        {
            ERR("Error allocating memory\n");
            return NTE_NO_MEMORY;
        }

        status = BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, NULL, type, &object->key.bcrypt_key, data, datasize, 0);
        if (status != STATUS_SUCCESS)
        {
            WARN("Error importing key pair %#lx\n", status);
            free(object);
            return map_ntstatus(status);
        }

        set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&rsablob->BitLength, sizeof(rsablob->BitLength));
        set_object_property(object, BCRYPT_PUBLIC_KEY_LENGTH, (BYTE *)&rsablob->BitLength, sizeof(rsablob->BitLength));
        break;
    }
    default:
        FIXME("Unhandled key magic %#lx\n", header->Magic);
        return NTE_INVALID_PARAMETER;
    }

    *handle = (NCRYPT_KEY_HANDLE)object;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptExportKey(NCRYPT_KEY_HANDLE key, NCRYPT_KEY_HANDLE encrypt_key, const WCHAR *type,
                                       NCryptBufferDesc *params, BYTE *output, DWORD output_len, DWORD *ret_len,
                                       DWORD flags)
{
    struct object *object = (struct object *)key;

    TRACE("(%#Ix, %#Ix, %s, %p, %p, %lu, %p, %#lx)\n", key, encrypt_key, wine_dbgstr_w(type), params, output,
          output_len, ret_len, flags);

    if (encrypt_key)
    {
        FIXME("Key blob encryption not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if (params)
    {
        FIXME("Parameter information not implemented\n");
        return NTE_NOT_SUPPORTED;
    }
    if (flags == NCRYPT_SILENT_FLAG)
    {
        FIXME("Silent flag not implemented\n");
    }

    return map_ntstatus(BCryptExportKey(object->key.bcrypt_key, NULL, type, output, output_len, ret_len, 0));
}
#endif

SECURITY_STATUS WINAPI NCryptIsAlgSupported(NCRYPT_PROV_HANDLE provider, const WCHAR *algid, DWORD flags)
{
#ifndef __LIBERNT__
    static const ULONG supported = BCRYPT_CIPHER_OPERATION |\
                                   BCRYPT_ASYMMETRIC_ENCRYPTION_OPERATION |\
                                   BCRYPT_SIGNATURE_OPERATION |\
                                   BCRYPT_SECRET_AGREEMENT_OPERATION;
    BCRYPT_ALGORITHM_IDENTIFIER *list;
    ULONG i, count;
    NTSTATUS status;
#endif

    TRACE("(%#Ix, %s, %#lx)\n", provider, wine_dbgstr_w(algid), flags);

    if (!provider) return NTE_INVALID_HANDLE;
    if (!algid) return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);
    if (flags == NCRYPT_SILENT_FLAG)
    {
        FIXME("Silent flag not implemented\n");
    }
    else if (flags)
    {
        WARN("Invalid flags %#lx\n", flags);
        return NTE_BAD_FLAGS;
    }
#ifdef __LIBERNT__
    if (!asymmetric_from_name(algid) && !symmetric_from_name(algid) && !kdf_from_name(algid)) return NTE_NOT_SUPPORTED;
    return ERROR_SUCCESS;
#else
    if (!lstrcmpiW(BCRYPT_RSA_SIGN_ALGORITHM, algid)) return NTE_NOT_SUPPORTED;

    status = BCryptEnumAlgorithms(supported, &count, &list, 0);
    if (status != STATUS_SUCCESS)
    {
        ERR("Error retrieving algorithm list %#lx\n", status);
        return map_ntstatus(status);
    }

    status = STATUS_NOT_SUPPORTED;
    for (i = 0; i < count; i++)
    {
        if (!lstrcmpiW(list[i].pszName, algid))
        {
            status = STATUS_SUCCESS;
            break;
        }
    }

    BCryptFreeBuffer(list);
    return map_ntstatus(status);
#endif
}

BOOL WINAPI NCryptIsKeyHandle(NCRYPT_KEY_HANDLE hKey)
{
#ifdef __LIBERNT__
    struct object *object = (struct object *)hKey;

    TRACE("(%#Ix)\n", hKey);
    return object && object->magic == NCRYPT_OBJECT_MAGIC && object->type == KEY;
#else
    FIXME("(%#Ix): stub\n", hKey);
    return FALSE;
#endif
}

SECURITY_STATUS WINAPI NCryptOpenKey(NCRYPT_PROV_HANDLE provider, NCRYPT_KEY_HANDLE *key,
                                     const WCHAR *name, DWORD keyspec, DWORD flags)
{
#ifdef __LIBERNT__
    const struct asymmetric_algorithm *asymmetric;
    const struct symmetric_algorithm *symmetric;
    struct keystore_record record;
    struct object *object;
    SECURITY_STATUS ret;
    NTSTATUS status;

    TRACE("(%#Ix, %p, %s, %#lx, %#lx)\n", provider, key, wine_dbgstr_w(name), keyspec, flags);

    if (!provider) return NTE_INVALID_HANDLE;
    if (!key || !name) return NTE_INVALID_PARAMETER;
    if (flags & ~(NCRYPT_MACHINE_KEY_FLAG | NCRYPT_SILENT_FLAG)) return NTE_BAD_FLAGS;
    *key = 0;
    if ((ret = keystore_read(name, !!(flags & NCRYPT_MACHINE_KEY_FLAG), &record))) return ret;
    symmetric = symmetric_from_name(record.algorithm);
    asymmetric = asymmetric_from_name(record.algorithm);
    /* older stores name every elliptic curve key ECDSA_P256; the blob says what it is */
    if (asymmetric && record.blob_size >= sizeof(ULONG)) asymmetric = asymmetric_from_magic(*(ULONG *)record.blob);
    if (!symmetric && !asymmetric)
    {
        keystore_free_record(&record);
        return NTE_BAD_KEYSET;
    }
    if (!(object = create_key_object(symmetric ? symmetric->algid : asymmetric->algid, provider)))
    {
        keystore_free_record(&record);
        return NTE_NO_MEMORY;
    }
    if (symmetric)
        status = BCryptImportKey(symmetric->cbc, NULL, BCRYPT_KEY_DATA_BLOB, &object->key.bcrypt_key, NULL, 0,
                                 record.blob, record.blob_size, 0);
    else
        status = BCryptImportKeyPair(asymmetric->handle, NULL, asymmetric->private_blob, &object->key.bcrypt_key,
                                     record.blob, record.blob_size, 0);
    ret = status ? map_ntstatus(status) : keystore_unpack_properties(&record, object);
    if (ret)
    {
        keystore_free_record(&record);
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return ret;
    }
    if (symmetric)
        set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&record.length, sizeof(record.length));
    else
        set_length_properties(object, record.length);
    set_object_property(object, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&record.export_policy,
                        sizeof(record.export_policy));
    set_object_property(object, NCRYPT_KEY_USAGE_PROPERTY, (BYTE *)&record.key_usage, sizeof(record.key_usage));
    keystore_free_record(&record);
    if (keystore_set_identity(object, name, flags & NCRYPT_MACHINE_KEY_FLAG))
    {
        NCryptFreeObject((NCRYPT_HANDLE)object);
        return NTE_NO_MEMORY;
    }
    object->key.finalized = TRUE;
    *key = (NCRYPT_KEY_HANDLE)object;
    return ERROR_SUCCESS;
#else
    FIXME("(%#Ix, %p, %s, %#lx, %#lx): stub\n", provider, key, wine_dbgstr_w(name), keyspec, flags);
    return NTE_NOT_SUPPORTED;
#endif
}

SECURITY_STATUS WINAPI NCryptOpenStorageProvider(NCRYPT_PROV_HANDLE *provider, const WCHAR *name, DWORD flags)
{
    struct object *object;
#ifdef __LIBERNT__
    const WCHAR *provider_name = MS_KEY_STORAGE_PROVIDER;
    DWORD impl = NCRYPT_IMPL_SOFTWARE_FLAG | 0x20;

    TRACE("(%p, %s, %#lx)\n", provider, wine_dbgstr_w(name), flags);

    if (!provider) return NTE_INVALID_PARAMETER;
    *provider = 0;
    if (name && !lstrcmpiW(name, MS_PLATFORM_KEY_STORAGE_PROVIDER)) return NTE_DEVICE_NOT_READY;
    if (name && !lstrcmpiW(name, MS_SMART_CARD_KEY_STORAGE_PROVIDER))
    {
        provider_name = MS_SMART_CARD_KEY_STORAGE_PROVIDER;
        impl = NCRYPT_IMPL_HARDWARE_FLAG | NCRYPT_IMPL_SOFTWARE_FLAG | NCRYPT_IMPL_REMOVABLE_FLAG;
    }
    else if (name && lstrcmpiW(name, MS_KEY_STORAGE_PROVIDER))
    {
        return (SECURITY_STATUS)STATUS_NOT_FOUND;
    }
#else
    FIXME("(%p, %s, %#lx): stub\n", provider, wine_dbgstr_w(name), flags);
#endif

    if (!(object = allocate_object(STORAGE_PROVIDER)))
    {
        ERR("Error allocating memory.\n");
        return NTE_NO_MEMORY;
    }
#ifdef __LIBERNT__
    set_object_property(object, NCRYPT_NAME_PROPERTY, (BYTE *)provider_name,
                        (lstrlenW(provider_name) + 1) * sizeof(WCHAR));
    set_object_property(object, NCRYPT_IMPL_TYPE_PROPERTY, (BYTE *)&impl, sizeof(impl));
#endif
    *provider = (NCRYPT_PROV_HANDLE)object;
    return ERROR_SUCCESS;
}

#ifdef __LIBERNT__
/* writes the changed properties of a key that is already in the store */
static SECURITY_STATUS keystore_update(struct object *object)
{
    SECURITY_STATUS ret;

    if (!object->key.name || !object->key.finalized) return ERROR_SUCCESS;
    if ((ret = keystore_exists(object->key.name, !!(object->key.flags & NCRYPT_MACHINE_KEY_FLAG)))) return ret;
    return keystore_save(object, TRUE);
}

static SECURITY_STATUS set_length(struct object *object, const BYTE *input, DWORD insize)
{
    const struct asymmetric_algorithm *asymmetric = asymmetric_from_algid(object->key.algid);
    DWORD bits;

    if (insize != sizeof(bits)) return NTE_INVALID_PARAMETER;
    memcpy(&bits, input, sizeof(bits));
    /* Windows accepts the call on a finished key, whose length cannot change any more */
    if (object->key.finalized || object->key.imported) return ERROR_SUCCESS;
    if (!asymmetric) return set_object_property(object, NCRYPT_LENGTH_PROPERTY, (BYTE *)&bits, sizeof(bits));
    if (bits < asymmetric->lengths.dwMinLength || bits > asymmetric->lengths.dwMaxLength ||
        (asymmetric->lengths.dwIncrement && bits % asymmetric->lengths.dwIncrement) ||
        (get_object_property(object, BCRYPT_DH_PARAMETERS) && bits != dword_property(object, NCRYPT_LENGTH_PROPERTY, 0)))
        return NTE_INVALID_PARAMETER;
    set_length_properties(object, bits);
    return ERROR_SUCCESS;
}

/* the secret goes straight into the bcrypt key and is never kept as a property */
static SECURITY_STATUS set_kdf_secret(struct object *object, BYTE *input, DWORD insize)
{
    const struct object_property *name = get_object_property(object, NCRYPT_ALGORITHM_PROPERTY);
    BCRYPT_KEY_HANDLE key;
    BCRYPT_ALG_HANDLE alg;
    NTSTATUS status;

    if (object->key.algid != KDF || !name) return NTE_NOT_SUPPORTED;
    if (object->key.finalized) return NTE_BAD_KEY_STATE;
    if (!input) return NTE_INVALID_PARAMETER;
    status = BCryptOpenAlgorithmProvider(&alg, name->value, NULL, 0);
    if (status == STATUS_NOT_FOUND || status == STATUS_NOT_IMPLEMENTED) return NTE_NOT_SUPPORTED;
    if (status) return map_ntstatus(status);
    status = BCryptGenerateSymmetricKey(alg, &key, NULL, 0, input, insize, 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (status) return map_ntstatus(status);
    if (object->key.bcrypt_key) BCryptDestroyKey(object->key.bcrypt_key);
    object->key.bcrypt_key = key;
    object->key.imported = TRUE;
    return ERROR_SUCCESS;
}

static SECURITY_STATUS set_dh_parameters(struct object *object, BYTE *input, DWORD insize)
{
    const BCRYPT_DH_PARAMETER_HEADER *header = (const BCRYPT_DH_PARAMETER_HEADER *)input;
    NTSTATUS status;
    DWORD bits;

    if (object->key.algid != DH) return NTE_NOT_SUPPORTED;
    if (object->key.finalized || object->key.imported) return NTE_BAD_KEY_STATE;
    if (get_object_property(object, BCRYPT_DH_PARAMETERS)) return NTE_BAD_KEY_STATE;
    if (insize < sizeof(*header) || header->cbKeyLength < 512 / 8 || header->cbKeyLength > 4096 / 8)
        return NTE_INVALID_PARAMETER;
    bits = header->cbKeyLength * 8;
    if ((status = BCryptSetProperty(object->key.bcrypt_key, BCRYPT_KEY_LENGTH, (UCHAR *)&bits, sizeof(bits), 0)) ||
        (status = BCryptSetProperty(object->key.bcrypt_key, BCRYPT_DH_PARAMETERS, input, insize, 0)))
        return map_ntstatus(status);
    set_length_properties(object, bits);
    return set_object_property(object, BCRYPT_DH_PARAMETERS, input, insize);
}

/* an ECDH key signs as the ECDSA key on the same curve: PKCS #8 without key usage always gives ECDH keys */
static SECURITY_STATUS get_signing_key(struct object *object, BCRYPT_KEY_HANDLE *key)
{
    const struct asymmetric_algorithm *asymmetric;
    BCRYPT_KEY_HANDLE signing_key;
    SECURITY_STATUS ret;
    BYTE *blob;
    DWORD size;

    *key = object->key.bcrypt_key;
    if (object->key.algid < ECDH_P256 || object->key.algid > ECDH_P521) return ERROR_SUCCESS;
    if (!object->key.signing_key)
    {
        ret = export_blob(object->key.bcrypt_key, object->key.public_only ? BCRYPT_ECCPUBLIC_BLOB : BCRYPT_ECCPRIVATE_BLOB,
                          &blob, &size);
        if (ret) return ret;
        asymmetric = asymmetric_from_algid(object->key.algid - ECDH_P256 + ECDSA_P256);
        *(ULONG *)blob = object->key.public_only ? asymmetric->public_magic : asymmetric->private_magic;
        ret = map_ntstatus(BCryptImportKeyPair(asymmetric->handle, NULL, object->key.public_only ? BCRYPT_ECCPUBLIC_BLOB :
                                               BCRYPT_ECCPRIVATE_BLOB, &signing_key, blob, size, 0));
        free_secret(blob, size);
        if (ret) return ret;
        if (InterlockedCompareExchangePointer(&object->key.signing_key, signing_key, NULL)) BCryptDestroyKey(signing_key);
    }
    *key = object->key.signing_key;
    return ERROR_SUCCESS;
}
#endif

SECURITY_STATUS WINAPI NCryptSetProperty(NCRYPT_HANDLE handle, const WCHAR *name, BYTE *input, DWORD insize, DWORD flags)
{
    struct object *object = (struct object *)handle;
#ifdef __LIBERNT__
    SECURITY_STATUS ret;
#endif

    TRACE("(%#Ix, %s, %p, %lu, %#lx)\n", handle, wine_dbgstr_w(name), input, insize, flags);
    if (flags & ~NCRYPT_PERSIST_ONLY_FLAG) FIXME("flags %#lx not supported\n", flags);

    if (!object) return NTE_INVALID_HANDLE;
#ifdef __LIBERNT__
    if (object->type == KEY && (flags & NCRYPT_PERSIST_ONLY_FLAG))
    {
        if (!name || (!input && insize) || insize > NCRYPT_MAX_PROPERTY_DATA) return NTE_INVALID_PARAMETER;
        if ((ret = store_object_property(object, name, input, insize, TRUE))) return ret;
        return keystore_update(object);
    }
    if (object->type == KEY)
    {
        static const WCHAR *const writable_properties[] =
        {
            NCRYPT_LENGTH_PROPERTY,
            NCRYPT_EXPORT_POLICY_PROPERTY,
            NCRYPT_KEY_USAGE_PROPERTY,
            NCRYPT_UI_POLICY_PROPERTY,
            NCRYPT_WINDOW_HANDLE_PROPERTY,
            NCRYPT_USE_CONTEXT_PROPERTY,
            NCRYPT_CERTIFICATE_PROPERTY,
            NCRYPT_PIN_PROPERTY,
            BCRYPT_DH_PARAMETERS,
            NCRYPT_KDF_SECRET_VALUE,
        };
        unsigned int i;

        if (!name || (!input && insize)) return NTE_INVALID_PARAMETER;
        if (object->key.algid == KDF && (!lstrcmpW(name, BCRYPT_HKDF_HASH_ALGORITHM) ||
            !lstrcmpW(name, BCRYPT_HKDF_SALT_AND_FINALIZE) || !lstrcmpW(name, BCRYPT_HKDF_PRK_AND_FINALIZE)))
        {
            if (!object->key.bcrypt_key) return NTE_BAD_KEY_STATE;
            return map_ntstatus(BCryptSetProperty(object->key.bcrypt_key, name, input, insize, 0));
        }
        for (i = 0; i < sizeof(writable_properties) / sizeof(writable_properties[0]); i++)
        {
            if (!lstrcmpW(name, writable_properties[i])) break;
        }
        /* also NCRYPT_SECURITY_DESCR_PROPERTY: the rights of a key file are fixed, success would be a lie */
        if (i == sizeof(writable_properties) / sizeof(writable_properties[0])) return NTE_NOT_SUPPORTED;
        if (!lstrcmpW(name, NCRYPT_KDF_SECRET_VALUE)) return set_kdf_secret(object, input, insize);
        if (!lstrcmpW(name, NCRYPT_LENGTH_PROPERTY))
            return object->key.algid == KDF ? NTE_NOT_SUPPORTED : set_length(object, input, insize);
        if (!lstrcmpW(name, NCRYPT_UI_POLICY_PROPERTY)) return store_ui_policy(object, input, insize);
        if (!lstrcmpW(name, BCRYPT_DH_PARAMETERS)) return set_dh_parameters(object, input, insize);
        if ((!lstrcmpW(name, NCRYPT_EXPORT_POLICY_PROPERTY) || !lstrcmpW(name, NCRYPT_KEY_USAGE_PROPERTY)) &&
            insize != sizeof(DWORD))
            return NTE_INVALID_PARAMETER;
        /* INFO_NEEDED: the error Windows gives; a stored key must not become exportable after the fact */
        if (!lstrcmpW(name, NCRYPT_EXPORT_POLICY_PROPERTY) && object->key.finalized && object->key.name &&
            (*(DWORD *)input & ~dword_property(object, NCRYPT_EXPORT_POLICY_PROPERTY, 0)))
            return NTE_NOT_SUPPORTED;
        if ((ret = set_object_property(object, name, input, insize))) return ret;
        if (!(flags & NCRYPT_PERSIST_FLAG)) return ERROR_SUCCESS;
        if (keystore_can_persist(name)) get_object_property(object, name)->persist = TRUE;
        return keystore_update(object);
    }
#endif
    if (name && !wcscmp(name, NCRYPT_PROVIDER_HANDLE_PROPERTY)) return NTE_NOT_SUPPORTED;
    return set_object_property(object, name, input, insize);
}

SECURITY_STATUS WINAPI NCryptSignHash(NCRYPT_KEY_HANDLE handle, void *padding, BYTE *value, DWORD value_len,
                                      BYTE *sig, DWORD sig_len, DWORD *ret_len, DWORD flags)
{
    struct object *object = (struct object *)handle;
#ifdef __LIBERNT__
    BCRYPT_KEY_HANDLE bcrypt_key;
    SECURITY_STATUS ret;
#endif

    TRACE("(%#Ix, %p, %p, %lu, %p, %lu, %#lx)\n", handle, padding, value, value_len, sig, sig_len, flags);
    if (flags & NCRYPT_SILENT_FLAG) FIXME("Silent flag not implemented\n");

    if (!object || object->type != KEY) return NTE_INVALID_HANDLE;

#ifdef __LIBERNT__
    if ((ret = get_signing_key(object, &bcrypt_key))) return ret;
    return map_ntstatus(BCryptSignHash(bcrypt_key, padding, value, value_len, sig, sig_len,
                                       ret_len, flags & ~NCRYPT_SILENT_FLAG));
#else
    return map_ntstatus(BCryptSignHash(object->key.bcrypt_key, padding, value, value_len, sig, sig_len,
                                       ret_len, flags & ~NCRYPT_SILENT_FLAG));
#endif
}

SECURITY_STATUS WINAPI NCryptVerifySignature(NCRYPT_KEY_HANDLE handle, void *padding, BYTE *hash, DWORD hash_size,
                                             BYTE *signature, DWORD signature_size, DWORD flags)
{
    struct object *key_object = (struct object *)handle;
#ifdef __LIBERNT__
    BCRYPT_KEY_HANDLE bcrypt_key;
    SECURITY_STATUS ret;
#endif

    TRACE("(%#Ix, %p, %p, %lu, %p, %lu, %#lx)\n", handle, padding, hash, hash_size, signature,
          signature_size, flags);

    if (!hash_size || !signature_size) return NTE_INVALID_PARAMETER;
    if (!hash || !signature) return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);
    if (!handle || key_object->type != KEY) return NTE_INVALID_HANDLE;

    if (key_object->key.algid < RSA)
    {
        FIXME("Symmetric keys not supported.\n");
        return NTE_NOT_SUPPORTED;
    }

#ifdef __LIBERNT__
    if ((flags & NCRYPT_PAD_PKCS1_FLAG) && padding && ((BCRYPT_PKCS1_PADDING_INFO *)padding)->pszAlgId)
    {
        BCRYPT_ALG_HANDLE alg;
        DWORD length = 0, size;

        if (BCryptOpenAlgorithmProvider(&alg, ((BCRYPT_PKCS1_PADDING_INFO *)padding)->pszAlgId, NULL, 0))
            return NTE_INVALID_PARAMETER;
        BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (UCHAR *)&length, sizeof(length), &size, 0);
        BCryptCloseAlgorithmProvider(alg, 0);
        if (length != hash_size) return NTE_INVALID_PARAMETER;
    }
    if ((ret = get_signing_key(key_object, &bcrypt_key))) return ret;
    return map_ntstatus(BCryptVerifySignature(bcrypt_key, padding, hash, hash_size, signature, signature_size,
                                              flags & ~NCRYPT_SILENT_FLAG));
#else
    return map_ntstatus(BCryptVerifySignature(key_object->key.bcrypt_key, padding, hash, hash_size, signature,
                                              signature_size, flags));
#endif
}

#ifdef __LIBERNT__
static SECURITY_STATUS check_claim_keys(NCRYPT_KEY_HANDLE subject, NCRYPT_KEY_HANDLE authority)
{
    struct object *subject_object = (struct object *)subject;
    struct object *authority_object = (struct object *)authority;

    if (!subject_object || subject_object->type != KEY) return NTE_INVALID_HANDLE;
    if (authority_object && authority_object->type != KEY) return NTE_INVALID_HANDLE;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptCreateClaim(NCRYPT_KEY_HANDLE subject, NCRYPT_KEY_HANDLE authority, DWORD type,
                                         NCryptBufferDesc *parameters, BYTE *claim, DWORD claim_size,
                                         DWORD *result, DWORD flags)
{
    SECURITY_STATUS status;

    TRACE("(%#Ix, %#Ix, %#lx, %p, %p, %lu, %p, %#lx)\n", subject, authority, type, parameters, claim,
          claim_size, result, flags);

    if (!subject && !authority) return NTE_INVALID_HANDLE;
    if (subject && (status = check_claim_keys(subject, authority))) return status;
    if (!subject && ((struct object *)authority)->type != KEY) return NTE_INVALID_HANDLE;
    if (!result) return NTE_INVALID_PARAMETER;
    *result = 0;
    return NTE_NOT_SUPPORTED;
}

SECURITY_STATUS WINAPI NCryptVerifyClaim(NCRYPT_KEY_HANDLE subject, NCRYPT_KEY_HANDLE authority, DWORD type,
                                         NCryptBufferDesc *parameters, BYTE *claim, DWORD claim_size,
                                         NCryptBufferDesc *output, DWORD flags)
{
    SECURITY_STATUS status;

    TRACE("(%#Ix, %#Ix, %#lx, %p, %p, %lu, %p, %#lx)\n", subject, authority, type, parameters, claim,
          claim_size, output, flags);

    if ((status = check_claim_keys(subject, authority))) return status;
    if (!output) return NTE_INVALID_PARAMETER;
    if (!claim || !claim_size) return NTE_INVALID_PARAMETER;
    /* FIXME: claim blobs are not parsed; every blob is rejected as Windows 11 rejects a malformed one */
    return HRESULT_FROM_NT(STATUS_INVALID_PARAMETER);
}
#endif

#ifdef __LIBERNT__
static struct object *key_from_handle(NCRYPT_KEY_HANDLE handle)
{
    struct object *object = (struct object *)handle;

    if (!object || object->magic != NCRYPT_OBJECT_MAGIC || object->type != KEY) return NULL;
    return object;
}

SECURITY_STATUS WINAPI NCryptSecretAgreement(NCRYPT_KEY_HANDLE private_key, NCRYPT_KEY_HANDLE public_key,
                                             NCRYPT_SECRET_HANDLE *secret, DWORD flags)
{
    struct object *private_object = key_from_handle(private_key);
    struct object *public_object = key_from_handle(public_key);
    struct object *object;
    BCRYPT_SECRET_HANDLE bcrypt_secret;
    NTSTATUS status;

    TRACE("(%#Ix, %#Ix, %p, %#lx)\n", private_key, public_key, secret, flags);

    if (!private_object || !public_object) return NTE_INVALID_HANDLE;
    if (flags & ~NCRYPT_SILENT_FLAG) return NTE_BAD_FLAGS;
    if (!is_agreement_key(private_object) || !is_agreement_key(public_object))
        return NTE_BAD_ALGID;
    if (private_object->key.public_only) return NTE_NO_KEY;

    status = BCryptSecretAgreement(private_object->key.bcrypt_key, public_object->key.bcrypt_key, &bcrypt_secret, 0);
    if (status != STATUS_SUCCESS) return map_ntstatus(status);
    if (!(object = allocate_object(SECRET)))
    {
        BCryptDestroySecret(bcrypt_secret);
        return NTE_NO_MEMORY;
    }
    object->secret = bcrypt_secret;
    *secret = (NCRYPT_SECRET_HANDLE)object;
    return ERROR_SUCCESS;
}

SECURITY_STATUS WINAPI NCryptDeriveKey(NCRYPT_SECRET_HANDLE secret, const WCHAR *kdf, NCryptBufferDesc *params,
                                       BYTE *output, DWORD output_len, DWORD *ret_len, ULONG flags)
{
    struct object *object = (struct object *)secret;

    TRACE("(%#Ix, %s, %p, %p, %lu, %p, %#lx)\n", secret, wine_dbgstr_w(kdf), params, output, output_len, ret_len,
          flags);

    if (!object || object->magic != NCRYPT_OBJECT_MAGIC || object->type != SECRET) return NTE_INVALID_HANDLE;
    if (!kdf || !ret_len) return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);
    return map_ntstatus(BCryptDeriveKey(object->secret, kdf, params, output, output_len, ret_len, 0));
}

SECURITY_STATUS WINAPI NCryptKeyDerivation(NCRYPT_KEY_HANDLE handle, NCryptBufferDesc *params, UCHAR *output,
                                           DWORD output_len, DWORD *ret_len, ULONG flags)
{
    struct object *object = key_from_handle(handle);
    NTSTATUS status;

    TRACE("(%#Ix, %p, %p, %lu, %p, %#lx)\n", handle, params, output, output_len, ret_len, flags);

    if (!object) return NTE_INVALID_HANDLE;
    if (!params || !output || !ret_len) return NTE_INVALID_PARAMETER;
    if (flags & ~(BCRYPT_CAPI_AES_FLAG | NCRYPT_SILENT_FLAG)) return NTE_BAD_FLAGS;
    if (object->key.algid != KDF) return NTE_NOT_SUPPORTED;
    if (!object->key.finalized) return NTE_BAD_KEY_STATE;
    status = BCryptKeyDerivation(object->key.bcrypt_key, params, output, output_len, ret_len,
                                 flags & ~NCRYPT_SILENT_FLAG);
    return status == STATUS_NOT_IMPLEMENTED ? NTE_NOT_SUPPORTED : map_ntstatus(status);
}

SECURITY_STATUS WINAPI NCryptNotifyChangeKey(NCRYPT_PROV_HANDLE provider, HANDLE *event, DWORD flags)
{
    struct object *object = (struct object *)provider;
    DWORD action = flags & (NCRYPT_REGISTER_NOTIFY_FLAG | NCRYPT_UNREGISTER_NOTIFY_FLAG);

    TRACE("(%#Ix, %p, %#lx)\n", provider, event, flags);

    if (!object || object->magic != NCRYPT_OBJECT_MAGIC || object->type != STORAGE_PROVIDER) return NTE_INVALID_HANDLE;
    if (!event) return NTE_INVALID_PARAMETER;
    if (action == NCRYPT_UNREGISTER_NOTIFY_FLAG && flags == action)
    {
        if (!*event || *event == INVALID_HANDLE_VALUE || !FindCloseChangeNotification(*event))
            return NTE_INVALID_PARAMETER;
        *event = INVALID_HANDLE_VALUE;
        return ERROR_SUCCESS;
    }
    if (action != NCRYPT_REGISTER_NOTIFY_FLAG || (flags & ~(action | NCRYPT_MACHINE_KEY_FLAG))) return NTE_BAD_FLAGS;
    *event = keystore_watch(!!(flags & NCRYPT_MACHINE_KEY_FLAG));
    return *event == INVALID_HANDLE_VALUE ? HRESULT_FROM_WIN32(GetLastError()) : ERROR_SUCCESS;
}

static SECURITY_STATUS legacy_key_spec(HCRYPTPROV prov, HCRYPTKEY key, DWORD *spec)
{
    HCRYPTKEY user_key;
    ALG_ID alg;
    DWORD size = sizeof(alg);

    if (key)
    {
        if (!CryptGetKeyParam(key, KP_ALGID, (BYTE *)&alg, &size, 0)) return HRESULT_FROM_WIN32(GetLastError());
        if (alg == CALG_RSA_KEYX) *spec = AT_KEYEXCHANGE;
        else if (alg == CALG_RSA_SIGN) *spec = AT_SIGNATURE;
        else return NTE_NOT_SUPPORTED;
        return ERROR_SUCCESS;
    }
    for (*spec = AT_KEYEXCHANGE; *spec <= AT_SIGNATURE; (*spec)++)
    {
        if (!CryptGetUserKey(prov, *spec, &user_key)) continue;
        CryptDestroyKey(user_key);
        return ERROR_SUCCESS;
    }
    return NTE_NO_KEY;
}

/* The key stores of CryptoAPI and of this provider are separate, so the key is copied: only a key that its provider
 * lets out can be translated */
SECURITY_STATUS WINAPI NCryptTranslateHandle(NCRYPT_PROV_HANDLE *provider, NCRYPT_KEY_HANDLE *key, HCRYPTPROV legacy_prov,
                                             HCRYPTKEY legacy_key, DWORD spec, DWORD flags)
{
    DWORD policy = NCRYPT_ALLOW_EXPORT_FLAG | NCRYPT_ALLOW_PLAINTEXT_EXPORT_FLAG, size = 0;
    NCRYPT_PROV_HANDLE new_provider = 0;
    NCRYPT_KEY_HANDLE new_key = 0;
    HCRYPTKEY user_key;
    SECURITY_STATUS ret;
    BYTE *blob = NULL;

    TRACE("(%p, %p, %#Ix, %#Ix, %#lx, %#lx)\n", provider, key, legacy_prov, legacy_key, spec, flags);

    if (flags) return NTE_BAD_FLAGS;
    if (!key || !legacy_prov || spec > AT_SIGNATURE) return NTE_INVALID_PARAMETER;
    *key = 0;
    if (provider) *provider = 0;
    if (!spec && (ret = legacy_key_spec(legacy_prov, legacy_key, &spec))) return ret;
    if (!CryptGetUserKey(legacy_prov, spec, &user_key)) return HRESULT_FROM_WIN32(GetLastError());

    if (!CryptExportKey(user_key, 0, PRIVATEKEYBLOB, 0, NULL, &size)) ret = HRESULT_FROM_WIN32(GetLastError());
    else if (!(blob = malloc(size))) ret = NTE_NO_MEMORY;
    else if (!CryptExportKey(user_key, 0, PRIVATEKEYBLOB, 0, blob, &size)) ret = HRESULT_FROM_WIN32(GetLastError());
    else if (size < sizeof(PUBLICKEYSTRUC) || (((PUBLICKEYSTRUC *)blob)->aiKeyAlg != CALG_RSA_KEYX &&
             ((PUBLICKEYSTRUC *)blob)->aiKeyAlg != CALG_RSA_SIGN)) ret = NTE_NOT_SUPPORTED;
    else ret = NCryptOpenStorageProvider(&new_provider, MS_KEY_STORAGE_PROVIDER, 0);
    CryptDestroyKey(user_key);
    if (!ret) ret = NCryptImportKey(new_provider, 0, LEGACY_RSAPRIVATE_BLOB, NULL, &new_key, blob, size, 0);
    if (!ret) ret = NCryptSetProperty(new_key, NCRYPT_EXPORT_POLICY_PROPERTY, (BYTE *)&policy, sizeof(policy), 0);
    free_secret(blob, size);
    if (!ret)
    {
        *key = new_key;
        if (provider)
        {
            *provider = new_provider;
            new_provider = 0;
        }
    }
    else if (new_key) NCryptFreeObject(new_key);
    if (new_provider) NCryptFreeObject(new_provider);
    return ret;
}
#endif
