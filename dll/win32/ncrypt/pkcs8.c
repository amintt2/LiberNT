/*
 * PROJECT:     LiberNT Cryptography
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     PKCS #8 private keys of the software key storage provider (RFC 5208, 5915, 7292, 8017, 8018)
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winbase.h"
#include "winnls.h"
#include "wincrypt.h"
#include "ncrypt.h"
#include "bcrypt.h"
#include "pkcs8.h"

#define DER_INTEGER    0x02
#define DER_BIT_STRING 0x03
#define DER_OCTETS     0x04
#define DER_NULL       0x05
#define DER_OID        0x06
#define DER_SEQUENCE   0x30
#define DER_SET        0x31
#define DER_CONTEXT(n) (0xa0 | (n))

#define PKCS12_KEY_ID 1
#define PKCS12_IV_ID  2

#define MAX_ITERATIONS  10000000
#define MAX_SALT        1024
#define DEFAULT_ROUNDS  2048
#define DEFAULT_SALT    8

struct der
{
    const BYTE *data;
    DWORD size;
};

struct writer
{
    BYTE *buffer;
    DWORD position; /* the writer goes from the end to the start */
    BOOL failed;
};

struct cipher
{
    BCRYPT_ALG_HANDLE algorithm;
    BYTE key[32];
    DWORD key_size;
    BYTE iv[16];
    DWORD iv_size;
};

static const BYTE oid_rsa[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
static const BYTE oid_ec[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01 };
static const BYTE oid_p256[] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07 };
static const BYTE oid_p384[] = { 0x2b, 0x81, 0x04, 0x00, 0x22 };
static const BYTE oid_p521[] = { 0x2b, 0x81, 0x04, 0x00, 0x23 };
static const BYTE oid_key_usage[] = { 0x55, 0x1d, 0x0f };
static const BYTE oid_pbe_3des[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01, 0x03 };
static const BYTE oid_pbes2[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d };
static const BYTE oid_pbkdf2[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c };
static const BYTE oid_hmac[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02 };          /* 7, 9, 10 or 11 follows */
static const BYTE oid_aes[] = { 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01 };     /* 2, 22 or 42 follows */
static const BYTE oid_3des_cbc[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x03, 0x07 };

static const struct curve
{
    const BYTE *oid;
    DWORD oid_size;
    DWORD key_size;
    ULONG ecdh_magic;
    ULONG ecdsa_magic;
}
curves[] =
{
    { oid_p256, sizeof(oid_p256), 32, BCRYPT_ECDH_PRIVATE_P256_MAGIC, BCRYPT_ECDSA_PRIVATE_P256_MAGIC },
    { oid_p384, sizeof(oid_p384), 48, BCRYPT_ECDH_PRIVATE_P384_MAGIC, BCRYPT_ECDSA_PRIVATE_P384_MAGIC },
    { oid_p521, sizeof(oid_p521), 66, BCRYPT_ECDH_PRIVATE_P521_MAGIC, BCRYPT_ECDSA_PRIVATE_P521_MAGIC },
};

static BOOL der_read(struct der *in, BYTE tag, struct der *content)
{
    DWORD length, header = 2, i;

    if (in->size < 2 || in->data[0] != tag)
        return FALSE;
    length = in->data[1];
    if (length & 0x80)
    {
        DWORD count = length & 0x7f;

        if (!count || count > sizeof(length) || in->size < 2 + count)
            return FALSE;
        for (length = 0, i = 0; i < count; i++)
            length = length << 8 | in->data[2 + i];
        header += count;
    }
    if (length > in->size - header)
        return FALSE;
    content->data = in->data + header;
    content->size = length;
    in->data += header + length;
    in->size -= header + length;
    return TRUE;
}

/* an unsigned integer without its leading zeros */
static BOOL der_read_unsigned(struct der *in, struct der *value)
{
    if (!der_read(in, DER_INTEGER, value) || !value->size || (value->data[0] & 0x80))
        return FALSE;
    while (value->size && !value->data[0])
    {
        value->data++;
        value->size--;
    }
    return TRUE;
}

static BOOL der_read_dword(struct der *in, DWORD *value)
{
    struct der number;
    DWORD i;

    if (!der_read_unsigned(in, &number) || number.size > sizeof(*value))
        return FALSE;
    for (*value = 0, i = 0; i < number.size; i++)
        *value = *value << 8 | number.data[i];
    return TRUE;
}

static BOOL der_equal(const struct der *value, const BYTE *expected, DWORD size)
{
    return value->size == size && !memcmp(value->data, expected, size);
}

static BOOL der_starts(const struct der *value, const BYTE *expected, DWORD size)
{
    return value->size == size + 1 && !memcmp(value->data, expected, size);
}

static void free_secret(void *data, SIZE_T size)
{
    if (data)
        SecureZeroMemory(data, size);
    free(data);
}

static SECURITY_STATUS map_status(NTSTATUS status)
{
    switch (status)
    {
        case STATUS_SUCCESS:
            return ERROR_SUCCESS;
        case STATUS_NO_MEMORY:
            return NTE_NO_MEMORY;
        case STATUS_NOT_SUPPORTED:
            return NTE_NOT_SUPPORTED;
        default:
            return NTE_INTERNAL_ERROR;
    }
}

static BYTE *put_right(BYTE *output, DWORD size, const struct der *value)
{
    memset(output, 0, size - value->size);
    memcpy(output + size - value->size, value->data, value->size);
    return output + size;
}

static SECURITY_STATUS decode_rsa(struct der key, BYTE **blob, DWORD *blob_size)
{
    struct der sequence, modulus, exponent, private_exponent, prime1, prime2, exponent1, exponent2, coefficient;
    BCRYPT_RSAKEY_BLOB *header;
    DWORD version, top, half, i;
    BYTE *output;

    if (!der_read(&key, DER_SEQUENCE, &sequence) || key.size || !der_read_dword(&sequence, &version) ||
        !der_read_unsigned(&sequence, &modulus) || !der_read_unsigned(&sequence, &exponent) ||
        !der_read_unsigned(&sequence, &private_exponent) || !der_read_unsigned(&sequence, &prime1) ||
        !der_read_unsigned(&sequence, &prime2) || !der_read_unsigned(&sequence, &exponent1) ||
        !der_read_unsigned(&sequence, &exponent2) || !der_read_unsigned(&sequence, &coefficient))
        return NTE_BAD_DATA;
    /* version 1 has more than two primes */
    if (version)
        return NTE_NOT_SUPPORTED;
    if (sequence.size || !modulus.size || !exponent.size || !prime1.size || !prime2.size)
        return NTE_BAD_DATA;
    half = max(prime1.size, prime2.size);
    if (modulus.size > 16384 / 8 || exponent.size > sizeof(ULONGLONG) || half > modulus.size)
        return NTE_BAD_DATA;
    *blob_size = sizeof(*header) + exponent.size + modulus.size + half * 2;
    if (!(*blob = malloc(*blob_size)))
        return NTE_NO_MEMORY;
    for (top = modulus.data[0], i = 0; top; top >>= 1)
        i++;
    header = (BCRYPT_RSAKEY_BLOB *)*blob;
    header->Magic = BCRYPT_RSAPRIVATE_MAGIC;
    header->BitLength = (modulus.size - 1) * 8 + i;
    header->cbPublicExp = exponent.size;
    header->cbModulus = modulus.size;
    header->cbPrime1 = half;
    header->cbPrime2 = half;
    output = put_right((BYTE *)(header + 1), exponent.size, &exponent);
    output = put_right(output, modulus.size, &modulus);
    output = put_right(output, half, &prime1);
    put_right(output, half, &prime2);
    return ERROR_SUCCESS;
}

/* the X.509 key usage bits in the attributes of a PKCS #8 key, 0 without them */
static BYTE read_key_usage(struct der info)
{
    struct der attributes, attribute, oid, values, bits;

    if (!der_read(&info, DER_CONTEXT(0), &attributes))
        return 0;
    while (der_read(&attributes, DER_SEQUENCE, &attribute))
    {
        if (der_read(&attribute, DER_OID, &oid) && der_equal(&oid, oid_key_usage, sizeof(oid_key_usage)) &&
            der_read(&attribute, DER_SET, &values) && der_read(&values, DER_BIT_STRING, &bits) && bits.size >= 2)
            return bits.data[1];
    }
    return 0;
}

static SECURITY_STATUS decode_ec(struct der parameters, struct der key, BYTE usage, BYTE **blob, DWORD *blob_size)
{
    struct der sequence, oid, secret, optional, point = { NULL, 0 };
    const struct curve *curve = NULL;
    BCRYPT_ECCKEY_BLOB *header;
    DWORD version, i;
    BYTE *output;

    if (!der_read(&parameters, DER_OID, &oid))
        return NTE_NOT_SUPPORTED;
    for (i = 0; i < ARRAYSIZE(curves); i++)
        if (der_equal(&oid, curves[i].oid, curves[i].oid_size))
            curve = &curves[i];
    if (!curve)
        return NTE_NOT_SUPPORTED;
    if (!der_read(&key, DER_SEQUENCE, &sequence) || key.size || !der_read_dword(&sequence, &version) || version != 1 ||
        !der_read(&sequence, DER_OCTETS, &secret))
        return NTE_BAD_DATA;
    if (der_read(&sequence, DER_CONTEXT(0), &optional) &&
        (!der_read(&optional, DER_OID, &oid) || !der_equal(&oid, curve->oid, curve->oid_size)))
        return NTE_BAD_DATA;
    if (der_read(&sequence, DER_CONTEXT(1), &optional) &&
        (!der_read(&optional, DER_BIT_STRING, &point) || point.size != 2 + curve->key_size * 2 || point.data[0] ||
         point.data[1] != 4))
        return NTE_BAD_DATA;
    while (secret.size > curve->key_size && !secret.data[0])
    {
        secret.data++;
        secret.size--;
    }
    if (sequence.size || !secret.size || secret.size > curve->key_size)
        return NTE_BAD_DATA;
    *blob_size = sizeof(*header) + curve->key_size * 3;
    if (!(*blob = calloc(1, *blob_size)))
        return NTE_NO_MEMORY;
    header = (BCRYPT_ECCKEY_BLOB *)*blob;
    /* only the key usage tells the two uses of a curve apart; a key without it is taken as an ECDH key */
    header->dwMagic = usage & CERT_DIGITAL_SIGNATURE_KEY_USAGE ? curve->ecdsa_magic : curve->ecdh_magic;
    header->cbKey = curve->key_size;
    output = (BYTE *)(header + 1);
    /* a missing public point stays zero: bcrypt computes it */
    if (point.size)
        memcpy(output, point.data + 2, curve->key_size * 2);
    put_right(output + curve->key_size * 2, curve->key_size, &secret);
    return ERROR_SUCCESS;
}

SECURITY_STATUS pkcs8_decode(const BYTE *data, DWORD size, BYTE **blob, DWORD *blob_size)
{
    struct der in = { data, size }, info, algorithm, oid, key;
    DWORD version;

    *blob = NULL;
    *blob_size = 0;
    if (!der_read(&in, DER_SEQUENCE, &info) || in.size || !der_read_dword(&info, &version) || version > 1 ||
        !der_read(&info, DER_SEQUENCE, &algorithm) || !der_read(&algorithm, DER_OID, &oid) ||
        !der_read(&info, DER_OCTETS, &key))
        return NTE_BAD_DATA;
    if (der_equal(&oid, oid_rsa, sizeof(oid_rsa)))
        return decode_rsa(key, blob, blob_size);
    if (der_equal(&oid, oid_ec, sizeof(oid_ec)))
        return decode_ec(algorithm, key, read_key_usage(info), blob, blob_size);
    return NTE_NOT_SUPPORTED;
}

static void der_write(struct writer *out, const void *data, DWORD size)
{
    if (out->failed || size > out->position)
    {
        out->failed = TRUE;
        return;
    }
    out->position -= size;
    if (size)
        memcpy(out->buffer + out->position, data, size);
}

/* closes the element whose content starts at the current position and ends at 'end' */
static void der_wrap(struct writer *out, BYTE tag, DWORD end)
{
    DWORD length = end - out->position, count = 0, value;
    BYTE header[6];

    if (length < 0x80)
    {
        header[4] = tag;
        header[5] = (BYTE)length;
        der_write(out, header + 4, 2);
        return;
    }
    for (value = length; value; value >>= 8)
        header[5 - count++] = (BYTE)value;
    header[5 - count] = (BYTE)(0x80 | count);
    der_write(out, header + 5 - count, count + 1);
    der_write(out, &tag, 1);
}

static void der_write_element(struct writer *out, BYTE tag, const void *data, DWORD size)
{
    DWORD end = out->position;

    der_write(out, data, size);
    der_wrap(out, tag, end);
}

static void der_write_unsigned(struct writer *out, const BYTE *data, DWORD size)
{
    static const BYTE zero;
    DWORD end = out->position;

    while (size > 1 && !data[0])
    {
        data++;
        size--;
    }
    der_write(out, data, size);
    if (!size || (data[0] & 0x80))
        der_write(out, &zero, 1);
    der_wrap(out, DER_INTEGER, end);
}

static void der_write_dword(struct writer *out, DWORD value)
{
    BYTE bytes[4] = { (BYTE)(value >> 24), (BYTE)(value >> 16), (BYTE)(value >> 8), (BYTE)value };

    der_write_unsigned(out, bytes, sizeof(bytes));
}

static SECURITY_STATUS writer_finish(struct writer *out, DWORD capacity, BYTE **data, DWORD *size)
{
    if (out->failed)
    {
        free_secret(out->buffer, capacity);
        return NTE_INTERNAL_ERROR;
    }
    *size = capacity - out->position;
    memmove(out->buffer, out->buffer + out->position, *size);
    SecureZeroMemory(out->buffer + *size, capacity - *size);
    *data = out->buffer;
    return ERROR_SUCCESS;
}

static BOOL encode_rsa(struct writer *out, const BYTE *blob, DWORD blob_size)
{
    const BCRYPT_RSAKEY_BLOB *header = (const BCRYPT_RSAKEY_BLOB *)blob;
    const BYTE *exponent, *modulus, *prime1, *prime2, *exponent1, *exponent2, *coefficient, *private_exponent;
    DWORD octets = out->position, end;

    if (blob_size < sizeof(*header) ||
        blob_size != sizeof(*header) + (ULONGLONG)header->cbPublicExp + header->cbModulus * 2ULL + header->cbPrime1 * 3ULL +
                     header->cbPrime2 * 2ULL)
        return FALSE;
    exponent = (const BYTE *)(header + 1);
    modulus = exponent + header->cbPublicExp;
    prime1 = modulus + header->cbModulus;
    prime2 = prime1 + header->cbPrime1;
    exponent1 = prime2 + header->cbPrime2;
    exponent2 = exponent1 + header->cbPrime1;
    coefficient = exponent2 + header->cbPrime2;
    private_exponent = coefficient + header->cbPrime1;

    end = out->position;
    der_write_unsigned(out, coefficient, header->cbPrime1);
    der_write_unsigned(out, exponent2, header->cbPrime2);
    der_write_unsigned(out, exponent1, header->cbPrime1);
    der_write_unsigned(out, prime2, header->cbPrime2);
    der_write_unsigned(out, prime1, header->cbPrime1);
    der_write_unsigned(out, private_exponent, header->cbModulus);
    der_write_unsigned(out, exponent, header->cbPublicExp);
    der_write_unsigned(out, modulus, header->cbModulus);
    der_write_dword(out, 0);
    der_wrap(out, DER_SEQUENCE, end);
    der_wrap(out, DER_OCTETS, octets);

    end = out->position;
    der_write_element(out, DER_NULL, NULL, 0);
    der_write_element(out, DER_OID, oid_rsa, sizeof(oid_rsa));
    der_wrap(out, DER_SEQUENCE, end);
    return TRUE;
}

static BOOL encode_ec(struct writer *out, const BYTE *blob, DWORD blob_size)
{
    static const BYTE uncompressed[] = { 0, 4 };
    const BCRYPT_ECCKEY_BLOB *header = (const BCRYPT_ECCKEY_BLOB *)blob;
    const struct curve *curve = NULL;
    BYTE usage[] = { 7, CERT_DIGITAL_SIGNATURE_KEY_USAGE };
    DWORD octets, sequence, end, i;

    if (blob_size < sizeof(*header))
        return FALSE;
    for (i = 0; i < ARRAYSIZE(curves); i++)
        if (header->dwMagic == curves[i].ecdh_magic || header->dwMagic == curves[i].ecdsa_magic)
            curve = &curves[i];
    if (!curve || header->cbKey != curve->key_size || blob_size != sizeof(*header) + curve->key_size * 3)
        return FALSE;
    if (header->dwMagic == curve->ecdh_magic)
    {
        usage[0] = 3;
        usage[1] = CERT_KEY_AGREEMENT_KEY_USAGE;
    }

    end = out->position;
    der_write_element(out, DER_BIT_STRING, usage, sizeof(usage));
    der_wrap(out, DER_SET, end);
    der_write_element(out, DER_OID, oid_key_usage, sizeof(oid_key_usage));
    der_wrap(out, DER_SEQUENCE, end);
    der_wrap(out, DER_CONTEXT(0), end);

    octets = sequence = end = out->position;
    der_write(out, header + 1, curve->key_size * 2);
    der_write(out, uncompressed, sizeof(uncompressed));
    der_wrap(out, DER_BIT_STRING, end);
    der_wrap(out, DER_CONTEXT(1), end);
    der_write_element(out, DER_OCTETS, (const BYTE *)(header + 1) + curve->key_size * 2, curve->key_size);
    der_write_dword(out, 1);
    der_wrap(out, DER_SEQUENCE, sequence);
    der_wrap(out, DER_OCTETS, octets);

    end = out->position;
    der_write_element(out, DER_OID, curve->oid, curve->oid_size);
    der_write_element(out, DER_OID, oid_ec, sizeof(oid_ec));
    der_wrap(out, DER_SEQUENCE, end);
    return TRUE;
}

SECURITY_STATUS pkcs8_encode(const BYTE *blob, DWORD blob_size, BYTE **data, DWORD *size)
{
    DWORD capacity = blob_size + 256;
    struct writer out = { NULL, capacity, FALSE };
    ULONG magic;
    BOOL known;

    *data = NULL;
    *size = 0;
    if (blob_size < sizeof(magic) || !(out.buffer = malloc(capacity)))
        return NTE_NO_MEMORY;
    memcpy(&magic, blob, sizeof(magic));
    known = magic == BCRYPT_RSAFULLPRIVATE_MAGIC ? encode_rsa(&out, blob, blob_size) : encode_ec(&out, blob, blob_size);
    if (!known)
    {
        free_secret(out.buffer, capacity);
        return NTE_NOT_SUPPORTED;
    }
    der_write_dword(&out, 0);
    der_wrap(&out, DER_SEQUENCE, capacity);
    return writer_finish(&out, capacity, data, size);
}

/* the key derivation of RFC 7292 appendix B.2 with SHA-1 */
static SECURITY_STATUS pkcs12_derive(BYTE id, const WCHAR *password, DWORD length, const BYTE *salt, DWORD salt_size,
                                     DWORD iterations, BYTE *output, DWORD output_size)
{
    DWORD salt_length = (salt_size + 63) / 64 * 64, password_size = (length + 1) * 2;
    DWORD password_length = (password_size + 63) / 64 * 64, total = 64 + salt_length + password_length;
    BYTE hash[20], block[64], *input;
    NTSTATUS status = STATUS_SUCCESS;
    DWORD i, j, carry, count;

    if (!(input = malloc(total)))
        return NTE_NO_MEMORY;
    memset(input, id, 64);
    for (i = 0; i < salt_length; i++)
        input[64 + i] = salt[i % salt_size];
    for (i = 0; i < password_length; i++)
    {
        WCHAR value = i % password_size / 2 < length ? password[i % password_size / 2] : 0;

        input[64 + salt_length + i] = i % 2 ? (BYTE)value : (BYTE)(value >> 8);
    }
    while (output_size)
    {
        status = BCryptHash(BCRYPT_SHA1_ALG_HANDLE, NULL, 0, input, total, hash, sizeof(hash));
        for (i = 1; !status && i < iterations; i++)
            status = BCryptHash(BCRYPT_SHA1_ALG_HANDLE, NULL, 0, hash, sizeof(hash), hash, sizeof(hash));
        if (status)
            break;
        count = min(output_size, sizeof(hash));
        memcpy(output, hash, count);
        output += count;
        output_size -= count;
        for (i = 0; i < sizeof(block); i++)
            block[i] = hash[i % sizeof(hash)];
        for (i = 64; i < total; i += 64)
        {
            for (carry = 1, j = 64; j--; carry >>= 8)
            {
                carry += input[i + j] + block[j];
                input[i + j] = (BYTE)carry;
            }
        }
    }
    free_secret(input, total);
    SecureZeroMemory(hash, sizeof(hash));
    SecureZeroMemory(block, sizeof(block));
    return map_status(status);
}

static SECURITY_STATUS pkcs12_cipher(const WCHAR *password, DWORD length, const BYTE *salt, DWORD salt_size,
                                     DWORD iterations, struct cipher *cipher)
{
    SECURITY_STATUS status;

    cipher->algorithm = BCRYPT_3DES_CBC_ALG_HANDLE;
    cipher->key_size = 24;
    cipher->iv_size = 8;
    status = pkcs12_derive(PKCS12_KEY_ID, password, length, salt, salt_size, iterations, cipher->key, cipher->key_size);
    if (!status)
        status = pkcs12_derive(PKCS12_IV_ID, password, length, salt, salt_size, iterations, cipher->iv, cipher->iv_size);
    return status;
}

static BOOL valid_kdf_input(const struct der *salt, DWORD iterations)
{
    return salt->size && salt->size <= MAX_SALT && iterations && iterations <= MAX_ITERATIONS;
}

static SECURITY_STATUS pbes2_cipher(struct der parameters, const WCHAR *password, DWORD length, struct cipher *cipher)
{
    struct der sequence, kdf, scheme, oid, kdf_parameters, salt, prf, iv;
    BCRYPT_ALG_HANDLE hash = BCRYPT_HMAC_SHA1_ALG_HANDLE;
    DWORD iterations, key_length;
    NTSTATUS status;
    BYTE *utf8;
    int count;

    if (!der_read(&parameters, DER_SEQUENCE, &sequence) || !der_read(&sequence, DER_SEQUENCE, &kdf) ||
        !der_read(&sequence, DER_SEQUENCE, &scheme) || !der_read(&kdf, DER_OID, &oid))
        return NTE_BAD_DATA;
    if (!der_equal(&oid, oid_pbkdf2, sizeof(oid_pbkdf2)))
        return NTE_NOT_SUPPORTED;
    if (!der_read(&scheme, DER_OID, &oid) || !der_read(&scheme, DER_OCTETS, &iv))
        return NTE_BAD_DATA;
    if (der_starts(&oid, oid_aes, sizeof(oid_aes)))
    {
        cipher->algorithm = BCRYPT_AES_CBC_ALG_HANDLE;
        cipher->iv_size = 16;
        switch (oid.data[sizeof(oid_aes)])
        {
            case 2:
                cipher->key_size = 16;
                break;
            case 22:
                cipher->key_size = 24;
                break;
            case 42:
                cipher->key_size = 32;
                break;
            default:
                return NTE_NOT_SUPPORTED;
        }
    }
    else if (der_equal(&oid, oid_3des_cbc, sizeof(oid_3des_cbc)))
    {
        cipher->algorithm = BCRYPT_3DES_CBC_ALG_HANDLE;
        cipher->iv_size = 8;
        cipher->key_size = 24;
    }
    else
    {
        return NTE_NOT_SUPPORTED;
    }
    if (iv.size != cipher->iv_size || !der_read(&kdf, DER_SEQUENCE, &kdf_parameters) ||
        !der_read(&kdf_parameters, DER_OCTETS, &salt) || !der_read_dword(&kdf_parameters, &iterations) ||
        !valid_kdf_input(&salt, iterations))
        return NTE_BAD_DATA;
    memcpy(cipher->iv, iv.data, iv.size);
    if (kdf_parameters.size && kdf_parameters.data[0] == DER_INTEGER &&
        (!der_read_dword(&kdf_parameters, &key_length) || key_length != cipher->key_size))
        return NTE_BAD_DATA;
    if (kdf_parameters.size)
    {
        if (!der_read(&kdf_parameters, DER_SEQUENCE, &prf) || !der_read(&prf, DER_OID, &oid))
            return NTE_BAD_DATA;
        if (!der_starts(&oid, oid_hmac, sizeof(oid_hmac)))
            return NTE_NOT_SUPPORTED;
        switch (oid.data[sizeof(oid_hmac)])
        {
            case 7:
                break;
            case 9:
                hash = BCRYPT_HMAC_SHA256_ALG_HANDLE;
                break;
            case 10:
                hash = BCRYPT_HMAC_SHA384_ALG_HANDLE;
                break;
            case 11:
                hash = BCRYPT_HMAC_SHA512_ALG_HANDLE;
                break;
            default:
                return NTE_NOT_SUPPORTED;
        }
    }

    count = length ? WideCharToMultiByte(CP_UTF8, 0, password, length, NULL, 0, NULL, NULL) : 0;
    if (length && !count)
        return NTE_INVALID_PARAMETER;
    if (!(utf8 = malloc(count + 1)))
        return NTE_NO_MEMORY;
    if (length)
        WideCharToMultiByte(CP_UTF8, 0, password, length, (char *)utf8, count, NULL, NULL);
    status = BCryptDeriveKeyPBKDF2(hash, utf8, count, (UCHAR *)salt.data, salt.size, iterations, cipher->key,
                                   cipher->key_size, 0);
    free_secret(utf8, count);
    return map_status(status);
}

static NTSTATUS run_cipher(struct cipher *cipher, BOOL encrypt, const BYTE *input, DWORD input_size, BYTE *output,
                           DWORD output_size, DWORD *result)
{
    BCRYPT_KEY_HANDLE key;
    NTSTATUS status;

    status = BCryptGenerateSymmetricKey(cipher->algorithm, &key, NULL, 0, cipher->key, cipher->key_size, 0);
    if (status)
        return status;
    if (encrypt)
        status = BCryptEncrypt(key, (UCHAR *)input, input_size, NULL, cipher->iv, cipher->iv_size, output, output_size,
                               result, BCRYPT_BLOCK_PADDING);
    else
        status = BCryptDecrypt(key, (UCHAR *)input, input_size, NULL, cipher->iv, cipher->iv_size, output, output_size,
                               result, BCRYPT_BLOCK_PADDING);
    BCryptDestroyKey(key);
    return status;
}

SECURITY_STATUS pkcs8_decrypt(const BYTE *data, DWORD size, const WCHAR *password, DWORD length, BYTE **plain,
                              DWORD *plain_size)
{
    struct der in = { data, size }, info, algorithm, oid, encrypted, parameters, salt;
    struct cipher cipher = { 0 };
    SECURITY_STATUS status;
    DWORD iterations;

    *plain = NULL;
    *plain_size = 0;
    if (length > NCRYPT_MAX_PROPERTY_DATA || !der_read(&in, DER_SEQUENCE, &info) || in.size ||
        !der_read(&info, DER_SEQUENCE, &algorithm) || !der_read(&algorithm, DER_OID, &oid) ||
        !der_read(&info, DER_OCTETS, &encrypted) || info.size || !encrypted.size)
        return NTE_BAD_DATA;
    if (der_equal(&oid, oid_pbe_3des, sizeof(oid_pbe_3des)))
    {
        if (!der_read(&algorithm, DER_SEQUENCE, &parameters) || !der_read(&parameters, DER_OCTETS, &salt) ||
            !der_read_dword(&parameters, &iterations) || !valid_kdf_input(&salt, iterations))
            return NTE_BAD_DATA;
        status = pkcs12_cipher(password, length, salt.data, salt.size, iterations, &cipher);
    }
    else if (der_equal(&oid, oid_pbes2, sizeof(oid_pbes2)))
    {
        status = pbes2_cipher(algorithm, password, length, &cipher);
    }
    else
    {
        status = NTE_NOT_SUPPORTED;
    }
    if (!status && encrypted.size % cipher.iv_size)
        status = NTE_BAD_DATA;
    if (!status && !(*plain = malloc(encrypted.size)))
        status = NTE_NO_MEMORY;
    /* a wrong password shows as wrong padding or, by chance, as data that does not decode */
    if (!status && run_cipher(&cipher, FALSE, encrypted.data, encrypted.size, *plain, encrypted.size, plain_size))
    {
        free_secret(*plain, encrypted.size);
        *plain = NULL;
        *plain_size = 0;
        status = NTE_BAD_DATA;
    }
    SecureZeroMemory(&cipher, sizeof(cipher));
    return status;
}

SECURITY_STATUS pkcs8_encrypt(const BYTE *plain, DWORD plain_size, const WCHAR *password, DWORD length,
                              const char *oid, const CRYPT_PKCS12_PBE_PARAMS *params, BYTE **data, DWORD *size)
{
    BYTE random_salt[DEFAULT_SALT];
    const BYTE *salt = random_salt;
    DWORD salt_size = sizeof(random_salt), iterations = DEFAULT_ROUNDS, padded = (plain_size / 8 + 1) * 8, capacity;
    DWORD end, inner, result;
    struct cipher cipher = { 0 };
    struct writer out = { 0 };
    SECURITY_STATUS status;
    BYTE *encrypted;

    *data = NULL;
    *size = 0;
    if (oid && strcmp(oid, szOID_PKCS_12_pbeWithSHA1And3KeyTripleDES))
        return NTE_NOT_SUPPORTED;
    if (params)
    {
        struct der given = { (const BYTE *)(params + 1), params->cbSalt };

        if (params->iIterations <= 0 || !valid_kdf_input(&given, params->iIterations))
            return NTE_INVALID_PARAMETER;
        salt = given.data;
        salt_size = given.size;
        iterations = params->iIterations;
    }
    else if (BCryptGenRandom(NULL, random_salt, sizeof(random_salt), BCRYPT_USE_SYSTEM_PREFERRED_RNG))
    {
        return NTE_INTERNAL_ERROR;
    }
    if (length > NCRYPT_MAX_PROPERTY_DATA)
        return NTE_INVALID_PARAMETER;
    if (!(encrypted = malloc(padded)))
        return NTE_NO_MEMORY;
    status = pkcs12_cipher(password, length, salt, salt_size, iterations, &cipher);
    if (!status)
        status = map_status(run_cipher(&cipher, TRUE, plain, plain_size, encrypted, padded, &result));
    SecureZeroMemory(&cipher, sizeof(cipher));
    capacity = padded + salt_size + 128;
    if (!status && !(out.buffer = malloc(capacity)))
        status = NTE_NO_MEMORY;
    if (!status)
    {
        out.position = capacity;
        der_write_element(&out, DER_OCTETS, encrypted, result);
        end = inner = out.position;
        der_write_dword(&out, iterations);
        der_write_element(&out, DER_OCTETS, salt, salt_size);
        der_wrap(&out, DER_SEQUENCE, inner);
        der_write_element(&out, DER_OID, oid_pbe_3des, sizeof(oid_pbe_3des));
        der_wrap(&out, DER_SEQUENCE, end);
        der_wrap(&out, DER_SEQUENCE, capacity);
        status = writer_finish(&out, capacity, data, size);
    }
    free(encrypted);
    return status;
}
