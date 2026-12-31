/*
 * PROJECT:     LiberNT bcrypt
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Derive keys from a secret with the functions of the CNG primitive provider
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "bcrypt.h"
#include "symcrypt.h"
#include "kdf.h"

#define KDF_TYPE_COUNT (KDF_HKDF_INFO + 1)
#define KDF_BIT(Type) (1UL << (Type))
#define KDF_CONCAT_REQUIRED (KDF_BIT(KDF_ALGORITHMID) | KDF_BIT(KDF_PARTYUINFO) | KDF_BIT(KDF_PARTYVINFO))
#define KDF_CONCAT_OPTIONAL (KDF_BIT(KDF_SUPPPUBINFO) | KDF_BIT(KDF_SUPPPRIVINFO))
#define KDF_CAPI_BLOCK_SIZE 64
#define KDF_DEFAULT_ITERATIONS 10000

typedef struct _KDF_PARAMETERS
{
    BCryptBuffer Buffers[KDF_TYPE_COUNT];
    ULONG Present;
} KDF_PARAMETERS;

typedef struct _KDF_HASH
{
    PCWSTR Name;
    const PCSYMCRYPT_HASH *Hash;
    const PCSYMCRYPT_MAC *Mac;
} KDF_HASH;

static const KDF_HASH KdfHashes[] =
{
    { BCRYPT_MD5_ALGORITHM, &SymCryptMd5Algorithm, &SymCryptHmacMd5Algorithm },
    { BCRYPT_SHA1_ALGORITHM, &SymCryptSha1Algorithm, &SymCryptHmacSha1Algorithm },
    { BCRYPT_SHA256_ALGORITHM, &SymCryptSha256Algorithm, &SymCryptHmacSha256Algorithm },
    { BCRYPT_SHA384_ALGORITHM, &SymCryptSha384Algorithm, &SymCryptHmacSha384Algorithm },
    { BCRYPT_SHA512_ALGORITHM, &SymCryptSha512Algorithm, &SymCryptHmacSha512Algorithm },
    { BCRYPT_SHA3_256_ALGORITHM, &SymCryptSha3_256Algorithm, &SymCryptHmacSha3_256Algorithm },
    { BCRYPT_SHA3_384_ALGORITHM, &SymCryptSha3_384Algorithm, &SymCryptHmacSha3_384Algorithm },
    { BCRYPT_SHA3_512_ALGORITHM, &SymCryptSha3_512Algorithm, &SymCryptHmacSha3_512Algorithm },
};

static const KDF_HASH *
KdfFindHash(PCWSTR Name)
{
    ULONG Index;

    for (Index = 0; Name && Index < ARRAYSIZE(KdfHashes); Index++)
    {
        if (!wcscmp(Name, KdfHashes[Index].Name))
            return &KdfHashes[Index];
    }
    return NULL;
}

PCSYMCRYPT_MAC
KdfFindMac(PCWSTR Name)
{
    const KDF_HASH *Hash = KdfFindHash(Name);

    return Hash ? *Hash->Mac : NULL;
}

static NTSTATUS
KdfReadParameters(const BCryptBufferDesc *List, ULONG Required, ULONG Optional, KDF_PARAMETERS *Parameters)
{
    ULONG Index;

    memset(Parameters, 0, sizeof(*Parameters));
    if (List && (List->ulVersion != BCRYPTBUFFER_VERSION || (List->cBuffers && !List->pBuffers)))
        return STATUS_INVALID_PARAMETER;
    for (Index = 0; List && Index < List->cBuffers; Index++)
    {
        const BCryptBuffer *Buffer = &List->pBuffers[Index];

        if (Buffer->BufferType >= KDF_TYPE_COUNT || !((Required | Optional) & KDF_BIT(Buffer->BufferType)) ||
            (Parameters->Present & KDF_BIT(Buffer->BufferType)) || (Buffer->cbBuffer && !Buffer->pvBuffer))
            return STATUS_INVALID_PARAMETER;
        Parameters->Present |= KDF_BIT(Buffer->BufferType);
        Parameters->Buffers[Buffer->BufferType] = *Buffer;
    }
    return (Parameters->Present & Required) == Required ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static BOOL
KdfHasGenericParameter(const BCryptBufferDesc *List)
{
    ULONG Index;

    for (Index = 0; List && List->pBuffers && Index < List->cBuffers; Index++)
    {
        if (List->pBuffers[Index].BufferType == KDF_GENERIC_PARAMETER)
            return TRUE;
    }
    return FALSE;
}

NTSTATUS
KdfJoin(const KDF_SECRET *Parts, ULONG Count, UCHAR **Data, ULONG *Size)
{
    ULONG Index, Offset = 0;

    *Size = 0;
    for (Index = 0; Index < Count; Index++)
    {
        if (Parts[Index].Size > MAXLONG - *Size)
            return STATUS_INVALID_PARAMETER;
        *Size += Parts[Index].Size;
    }
    *Data = malloc(*Size + 1);
    if (!*Data)
        return STATUS_NO_MEMORY;
    for (Index = 0; Index < Count; Index++)
    {
        if (Parts[Index].Size)
            memcpy(*Data + Offset, Parts[Index].Data, Parts[Index].Size);
        Offset += Parts[Index].Size;
    }
    return STATUS_SUCCESS;
}

NTSTATUS
KdfSurroundSecret(const BCryptBufferDesc *List, const KDF_SECRET *Secret, UCHAR **Data, ULONG *Size)
{
    ULONG Count = List ? List->cBuffers : 0, Used = 0, Index, Pass;
    KDF_SECRET *Parts;
    NTSTATUS Status;

    if (Count >= MAXLONG / sizeof(*Parts))
        return STATUS_INVALID_PARAMETER;
    Parts = malloc((Count + 1) * sizeof(*Parts));
    if (!Parts)
        return STATUS_NO_MEMORY;
    for (Pass = 0; Pass < 2; Pass++)
    {
        for (Index = 0; Index < Count; Index++)
        {
            const BCryptBuffer *Buffer = &List->pBuffers[Index];

            if (Buffer->BufferType != (Pass ? KDF_SECRET_APPEND : KDF_SECRET_PREPEND))
                continue;
            Parts[Used].Data = Buffer->pvBuffer;
            Parts[Used++].Size = Buffer->cbBuffer;
        }
        if (!Pass)
            Parts[Used++] = *Secret;
    }
    Status = KdfJoin(Parts, Used, Data, Size);
    free(Parts);
    return Status;
}

static NTSTATUS
KdfConvertError(SYMCRYPT_ERROR Error)
{
    if (!Error)
        return STATUS_SUCCESS;
    return Error == SYMCRYPT_MEMORY_ALLOCATION_FAILURE ? STATUS_NO_MEMORY : STATUS_INVALID_PARAMETER;
}

static NTSTATUS
KdfConcat(PCSYMCRYPT_HASH Hash, const KDF_SECRET *Secret, const KDF_PARAMETERS *Parameters, UCHAR *Output, ULONG Size)
{
    static const ULONG Order[] =
        { KDF_GENERIC_PARAMETER, KDF_ALGORITHMID, KDF_PARTYUINFO, KDF_PARTYVINFO, KDF_SUPPPUBINFO, KDF_SUPPPRIVINFO };
    KDF_SECRET Parts[ARRAYSIZE(Order)];
    ULONG Index, InfoSize;
    NTSTATUS Status;
    UCHAR *Info;

    for (Index = 0; Index < ARRAYSIZE(Order); Index++)
    {
        Parts[Index].Data = Parameters->Buffers[Order[Index]].pvBuffer;
        Parts[Index].Size = Parameters->Buffers[Order[Index]].cbBuffer;
    }
    Status = KdfJoin(Parts, ARRAYSIZE(Parts), &Info, &InfoSize);
    if (Status)
        return Status;
    Status = KdfConvertError(SymCryptSskdfHash(Hash, 0, Secret->Data, Secret->Size, Info, InfoSize, Output, Size));
    SymCryptWipe(Info, InfoSize);
    free(Info);
    return Status;
}

NTSTATUS
KdfDeriveConcat(PCSYMCRYPT_HASH Hash, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output, ULONG Size,
                ULONG *Result)
{
    KDF_PARAMETERS Parameters;
    NTSTATUS Status;

    if (Output && !Size)
        return STATUS_INVALID_PARAMETER;
    Status = KdfReadParameters(List, KDF_CONCAT_REQUIRED, KDF_CONCAT_OPTIONAL, &Parameters);
    if (!Status && Output)
        Status = KdfConcat(Hash, Secret, &Parameters, Output, Size);
    /* TODO: INFO_NEEDED: the size that Windows 11 returns without a buffer; the caller may choose any other size */
    if (!Status)
        *Result = Output ? Size : (ULONG)SymCryptHashResultSize(Hash);
    return Status;
}

NTSTATUS
KdfExpandCapi(PCSYMCRYPT_HASH Hash, const UCHAR *Digest, BOOL Expand, UCHAR *Output, ULONG Size)
{
    ULONG DigestSize = (ULONG)SymCryptHashResultSize(Hash), Index, Half;
    UCHAR Block[KDF_CAPI_BLOCK_SIZE], Result[2 * SYMCRYPT_HASH_MAX_RESULT_SIZE];

    if (!Size || Size > 2 * DigestSize)
        return STATUS_INVALID_PARAMETER;
    if (!Expand && Size <= DigestSize)
    {
        memcpy(Output, Digest, Size);
        return STATUS_SUCCESS;
    }
    for (Half = 0; Half < 2; Half++)
    {
        memset(Block, Half ? 0x5c : 0x36, sizeof(Block));
        for (Index = 0; Index < DigestSize; Index++)
            Block[Index] ^= Digest[Index];
        SymCryptHash(Hash, Block, sizeof(Block), Result + Half * DigestSize, DigestSize);
    }
    memcpy(Output, Result, Size);
    SymCryptWipeKnownSize(Block, sizeof(Block));
    SymCryptWipeKnownSize(Result, sizeof(Result));
    return STATUS_SUCCESS;
}

static NTSTATUS
KdfDeriveCapi(PCSYMCRYPT_HASH Hash, const KDF_SECRET *Secret, UCHAR *Output, ULONG Size, ULONG Flags)
{
    BOOL Sha2 = Hash == SymCryptSha256Algorithm || Hash == SymCryptSha384Algorithm || Hash == SymCryptSha512Algorithm;
    UCHAR Digest[SYMCRYPT_HASH_MAX_RESULT_SIZE];
    NTSTATUS Status;

    /* TODO: INFO_NEEDED: whether BCRYPT_CAPI_AES_FLAG expands a SHA-2 hash, which CryptDeriveKey does not do */
    if (Sha2 && (Flags & BCRYPT_CAPI_AES_FLAG) && Size <= SymCryptHashResultSize(Hash))
        return STATUS_NOT_SUPPORTED;
    SymCryptHash(Hash, Secret->Data, Secret->Size, Digest, SymCryptHashResultSize(Hash));
    Status = KdfExpandCapi(Hash, Digest, (Flags & BCRYPT_CAPI_AES_FLAG) != 0, Output, Size);
    SymCryptWipeKnownSize(Digest, sizeof(Digest));
    return Status;
}

static NTSTATUS
KdfDerivePbkdf2(PCSYMCRYPT_MAC Mac, const KDF_SECRET *Secret, const KDF_PARAMETERS *Parameters, UCHAR *Output,
                ULONG Size)
{
    const BCryptBuffer *Count = &Parameters->Buffers[KDF_ITERATION_COUNT], *Salt = &Parameters->Buffers[KDF_SALT];
    ULONGLONG Iterations = KDF_DEFAULT_ITERATIONS;

    if (Parameters->Present & KDF_BIT(KDF_GENERIC_PARAMETER))
        Salt = &Parameters->Buffers[KDF_GENERIC_PARAMETER];
    if (Parameters->Present & KDF_BIT(KDF_ITERATION_COUNT))
    {
        if (Count->cbBuffer != sizeof(Iterations))
            return STATUS_INVALID_PARAMETER;
        memcpy(&Iterations, Count->pvBuffer, sizeof(Iterations));
        if (!Iterations)
            return STATUS_INVALID_PARAMETER;
    }
    return KdfConvertError(SymCryptPbkdf2(Mac, Secret->Data, Secret->Size, Salt->pvBuffer, Salt->cbBuffer, Iterations,
                                          Output, Size));
}

NTSTATUS
KdfDerive(KDF_TYPE Type, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output, ULONG Size, ULONG Flags)
{
    ULONG Required = KDF_BIT(KDF_HASH_ALGORITHM), Optional = 0;
    BOOL Generic = KdfHasGenericParameter(List);
    const BCryptBuffer *Buffers;
    KDF_PARAMETERS Parameters;
    const KDF_HASH *Hash;
    NTSTATUS Status;

    if (!Output || !Size || (Flags && (Type != KdfCapi || Flags != BCRYPT_CAPI_AES_FLAG)))
        return STATUS_INVALID_PARAMETER;
    if (Type == KdfPbkdf2)
        Required |= Generic ? KDF_BIT(KDF_GENERIC_PARAMETER) : KDF_BIT(KDF_SALT);
    else if (Type == KdfSp800108)
        Required |= Generic ? KDF_BIT(KDF_GENERIC_PARAMETER) : KDF_BIT(KDF_LABEL) | KDF_BIT(KDF_CONTEXT);
    else if (Type == KdfSp80056a)
        Required |= Generic ? KDF_BIT(KDF_GENERIC_PARAMETER) : KDF_CONCAT_REQUIRED;
    else if (Type == KdfTls11)
        Required = KDF_BIT(KDF_TLS_PRF_LABEL) | KDF_BIT(KDF_TLS_PRF_SEED);
    else if (Type == KdfTls12)
        Required |= KDF_BIT(KDF_TLS_PRF_LABEL) | KDF_BIT(KDF_TLS_PRF_SEED);
    if (Type == KdfPbkdf2)
        Optional = KDF_BIT(KDF_ITERATION_COUNT);
    else if (Type == KdfSp80056a && !Generic)
        Optional = KDF_CONCAT_OPTIONAL;

    Status = KdfReadParameters(List, Required, Optional, &Parameters);
    if (Status)
        return Status;
    Buffers = Parameters.Buffers;
    if (Type == KdfTls11)
        return KdfConvertError(SymCryptTlsPrf1_1(Secret->Data, Secret->Size, Buffers[KDF_TLS_PRF_LABEL].pvBuffer,
                                                 Buffers[KDF_TLS_PRF_LABEL].cbBuffer,
                                                 Buffers[KDF_TLS_PRF_SEED].pvBuffer,
                                                 Buffers[KDF_TLS_PRF_SEED].cbBuffer, Output, Size));

    Hash = KdfFindHash(Buffers[KDF_HASH_ALGORITHM].pvBuffer);
    if (!Hash)
        return STATUS_NOT_SUPPORTED;
    switch (Type)
    {
        case KdfCapi:
            return KdfDeriveCapi(*Hash->Hash, Secret, Output, Size, Flags);
        case KdfPbkdf2:
            return KdfDerivePbkdf2(*Hash->Mac, Secret, &Parameters, Output, Size);
        case KdfSp80056a:
            return KdfConcat(*Hash->Hash, Secret, &Parameters, Output, Size);
        case KdfSp800108:
            if (Generic)
                return KdfConvertError(SymCryptSp800_108(*Hash->Mac, Secret->Data, Secret->Size, NULL, (SIZE_T)-1,
                                                         Buffers[KDF_GENERIC_PARAMETER].pvBuffer,
                                                         Buffers[KDF_GENERIC_PARAMETER].cbBuffer, Output, Size));
            return KdfConvertError(SymCryptSp800_108(*Hash->Mac, Secret->Data, Secret->Size,
                                                     Buffers[KDF_LABEL].pvBuffer, Buffers[KDF_LABEL].cbBuffer,
                                                     Buffers[KDF_CONTEXT].pvBuffer, Buffers[KDF_CONTEXT].cbBuffer,
                                                     Output, Size));
        default:
            return KdfConvertError(SymCryptTlsPrf1_2(*Hash->Mac, Secret->Data, Secret->Size,
                                                     Buffers[KDF_TLS_PRF_LABEL].pvBuffer,
                                                     Buffers[KDF_TLS_PRF_LABEL].cbBuffer,
                                                     Buffers[KDF_TLS_PRF_SEED].pvBuffer,
                                                     Buffers[KDF_TLS_PRF_SEED].cbBuffer, Output, Size));
    }
}

NTSTATUS
HkdfSetProperty(HKDF_STATE *State, const KDF_SECRET *Secret, PCWSTR Property, const UCHAR *Value, ULONG Size)
{
    if (!wcscmp(Property, BCRYPT_HKDF_HASH_ALGORITHM))
    {
        PCSYMCRYPT_MAC Mac = KdfFindMac((PCWSTR)Value);

        if (State->Finalized)
            return STATUS_INVALID_HANDLE;
        if (!Mac)
            return Value ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
        State->Mac = Mac;
        return STATUS_SUCCESS;
    }
    if (wcscmp(Property, BCRYPT_HKDF_SALT_AND_FINALIZE) && wcscmp(Property, BCRYPT_HKDF_PRK_AND_FINALIZE))
        return STATUS_NOT_SUPPORTED;
    if (State->Finalized || !State->Mac)
        return STATUS_INVALID_HANDLE;
    if (Size && !Value)
        return STATUS_INVALID_PARAMETER;
    if (!wcscmp(Property, BCRYPT_HKDF_PRK_AND_FINALIZE))
    {
        if (Size)
            return STATUS_INVALID_PARAMETER;
        State->SecretIsPrk = TRUE;
    }
    else if (SymCryptHkdfExtractPrk(State->Mac, Secret->Data, Secret->Size, Value, Size, State->Prk,
                                    State->Mac->resultSize))
        return STATUS_INTERNAL_ERROR;
    State->Finalized = TRUE;
    return STATUS_SUCCESS;
}

NTSTATUS
HkdfDerive(const HKDF_STATE *State, const KDF_SECRET *Secret, const BCryptBufferDesc *List, UCHAR *Output, ULONG Size,
           ULONG *Result)
{
    SYMCRYPT_HKDF_EXPANDED_KEY Key;
    KDF_PARAMETERS Parameters;
    SYMCRYPT_ERROR Error;
    NTSTATUS Status;

    if (!State->Finalized)
        return STATUS_INVALID_HANDLE;
    if (Output && !Size)
        return STATUS_INVALID_PARAMETER;
    Status = KdfReadParameters(List, 0, KDF_BIT(KDF_HKDF_INFO), &Parameters);
    if (Status)
        return Status;
    *Result = Output ? Size : (ULONG)State->Mac->resultSize;
    if (!Output)
        return STATUS_SUCCESS;
    Error = SymCryptHkdfPrkExpandKey(&Key, State->Mac, State->SecretIsPrk ? Secret->Data : State->Prk,
                                     State->SecretIsPrk ? Secret->Size : State->Mac->resultSize);
    if (!Error)
        Error = SymCryptHkdfDerive(&Key, Parameters.Buffers[KDF_HKDF_INFO].pvBuffer,
                                   Parameters.Buffers[KDF_HKDF_INFO].cbBuffer, Output, Size);
    SymCryptWipeKnownSize(&Key, sizeof(Key));
    return KdfConvertError(Error);
}
