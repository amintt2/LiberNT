/*
 * PROJECT:     LiberNT bcrypt
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Derive keys from a secret with the functions of the CNG primitive provider
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef enum _KDF_TYPE
{
    KdfCapi,
    KdfPbkdf2,
    KdfSp800108,
    KdfSp80056a,
    KdfTls11,
    KdfTls12,
    KdfHkdf
} KDF_TYPE;

typedef struct _KDF_SECRET
{
    const UCHAR *Data;
    ULONG Size;
} KDF_SECRET;

typedef struct _HKDF_STATE
{
    PCSYMCRYPT_MAC Mac;
    BOOL Finalized;
    BOOL SecretIsPrk;
    UCHAR Prk[SYMCRYPT_MAC_MAX_RESULT_SIZE];
} HKDF_STATE;

PCSYMCRYPT_MAC KdfFindMac(PCWSTR Name);
NTSTATUS KdfDerive(KDF_TYPE Type, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output, ULONG Size,
                   ULONG Flags);
NTSTATUS KdfDeriveConcat(PCSYMCRYPT_HASH Hash, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output,
                         ULONG Size, ULONG *Result);
NTSTATUS KdfExpandCapi(PCSYMCRYPT_HASH Hash, const UCHAR *Digest, BOOL Expand, UCHAR *Output, ULONG Size);
NTSTATUS KdfJoin(const KDF_SECRET *Parts, ULONG Count, UCHAR **Data, ULONG *Size);
NTSTATUS KdfSurroundSecret(const BCryptBufferDesc *List, const KDF_SECRET *Secret, UCHAR **Data, ULONG *Size);
NTSTATUS HkdfSetProperty(HKDF_STATE *State, const KDF_SECRET *Secret, PCWSTR Property, const UCHAR *Value, ULONG Size);
NTSTATUS HkdfDerive(const HKDF_STATE *State, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output,
                    ULONG Size, ULONG *Result);
