/*
 * PROJECT:     LiberNT bcrypt
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Encrypt and decrypt with authentication: AES-GCM, AES-CCM and ChaCha20-Poly1305
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "bcrypt.h"
#include "symcrypt.h"
#include "aead.h"

#define AEAD_KNOWN_FLAGS (BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG | BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG)

static SYMCRYPT_ERROR
AeadCheckSizes(const AEAD_REQUEST *Request, UINT64 AuthDataSize, UINT64 DataSize)
{
    const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;

    switch (Request->Mode)
    {
        case AeadGcm:
            return SymCryptGcmValidateParameters(SymCryptAesBlockCipher, Info->cbNonce, AuthDataSize, DataSize,
                                                 Info->cbTag);
        case AeadCcm:
            return SymCryptCcmValidateParameters(SymCryptAesBlockCipher, Info->cbNonce, (SIZE_T)AuthDataSize, DataSize,
                                                 Info->cbTag);
        default:
            return Info->cbNonce == 12 && Info->cbTag == 16 ? SYMCRYPT_NO_ERROR : SYMCRYPT_INVALID_ARGUMENT;
    }
}

static NTSTATUS
AeadGcmResume(SYMCRYPT_GCM_STATE *State, const AEAD_REQUEST *Request)
{
    const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;

    if (!Info->pbMacContext || Info->cbMacContext < sizeof(State->ghashState) || !Request->Iv ||
        Request->IvSize < sizeof(State->counterBlock))
        return STATUS_INVALID_PARAMETER;
    if (!(Info->dwFlags & BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG))
        return STATUS_SUCCESS;
    if (Info->cbData % SYMCRYPT_GCM_BLOCK_SIZE)
        return STATUS_INVALID_PARAMETER;
    if (Info->cbAuthData && (Info->cbData || Info->cbAAD % SYMCRYPT_GCM_BLOCK_SIZE))
        return STATUS_INVALID_PARAMETER;
    memcpy(&State->ghashState, Info->pbMacContext, sizeof(State->ghashState));
    memcpy(State->counterBlock, Request->Iv, sizeof(State->counterBlock));
    State->cbAuthData = Info->cbAAD;
    State->cbData = Info->cbData;
    return STATUS_SUCCESS;
}

static void
AeadGcmSuspend(const SYMCRYPT_GCM_STATE *State, const AEAD_REQUEST *Request)
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;

    memcpy(Info->pbMacContext, &State->ghashState, sizeof(State->ghashState));
    memcpy(Request->Iv, State->counterBlock, sizeof(State->counterBlock));
    Info->cbAAD = (ULONG)State->cbAuthData;
    Info->cbData = State->cbData;
    Info->dwFlags |= BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG;
}

static NTSTATUS
AeadGcmRun(SYMCRYPT_GCM_STATE *State, const AEAD_REQUEST *Request)
{
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;
    BOOL Last = !(Info->dwFlags & BCRYPT_AUTH_MODE_CHAIN_CALLS_FLAG);
    NTSTATUS Status = STATUS_SUCCESS;

    SymCryptGcmInit(State, Request->Key, Info->pbNonce, Info->cbNonce);
    if (Info->dwFlags)
        Status = AeadGcmResume(State, Request);
    if (Status)
        return Status;
    if (!Last && Request->InputSize % SYMCRYPT_GCM_BLOCK_SIZE)
        return STATUS_INVALID_BUFFER_SIZE;
    if (State->cbAuthData + Info->cbAuthData > MAXDWORD || State->cbData + Request->InputSize < State->cbData ||
        AeadCheckSizes(Request, State->cbAuthData + Info->cbAuthData, State->cbData + Request->InputSize))
        return STATUS_INVALID_PARAMETER;

    if (Info->cbAuthData)
        SymCryptGcmAuthPart(State, Info->pbAuthData, Info->cbAuthData);
    if (Request->Encrypt)
        SymCryptGcmEncryptPart(State, Request->Input, Request->Output, Request->InputSize);
    else
        SymCryptGcmDecryptPart(State, Request->Input, Request->Output, Request->InputSize);
    if (!Last)
    {
        AeadGcmSuspend(State, Request);
        return STATUS_SUCCESS;
    }

    Info->dwFlags &= ~BCRYPT_AUTH_MODE_IN_PROGRESS_FLAG;
    if (Request->Encrypt)
        SymCryptGcmEncryptFinal(State, Info->pbTag, Info->cbTag);
    else if (SymCryptGcmDecryptFinal(State, Info->pbTag, Info->cbTag))
        return STATUS_AUTH_TAG_MISMATCH;
    return STATUS_SUCCESS;
}

static NTSTATUS
AeadGcmProcess(const AEAD_REQUEST *Request)
{
    SYMCRYPT_GCM_STATE State;
    NTSTATUS Status;

    Status = AeadGcmRun(&State, Request);
    SymCryptWipeKnownSize(&State, sizeof(State));
    return Status;
}

static NTSTATUS
AeadCcmProcess(const AEAD_REQUEST *Request)
{
    const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;

    if (Request->Encrypt)
    {
        SymCryptCcmEncrypt(SymCryptAesBlockCipher, Request->Key, Info->pbNonce, Info->cbNonce, Info->pbAuthData,
                           Info->cbAuthData, Request->Input, Request->Output, Request->InputSize, Info->pbTag,
                           Info->cbTag);
        return STATUS_SUCCESS;
    }
    return SymCryptCcmDecrypt(SymCryptAesBlockCipher, Request->Key, Info->pbNonce, Info->cbNonce, Info->pbAuthData,
                              Info->cbAuthData, Request->Input, Request->Output, Request->InputSize, Info->pbTag,
                              Info->cbTag) ? STATUS_AUTH_TAG_MISMATCH : STATUS_SUCCESS;
}

static NTSTATUS
AeadChaChaProcess(const AEAD_REQUEST *Request)
{
    const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;
    SYMCRYPT_ERROR Error;

    if (Request->Encrypt)
        Error = SymCryptChaCha20Poly1305Encrypt(Request->Key, Request->KeySize, Info->pbNonce, Info->cbNonce,
                                                Info->pbAuthData, Info->cbAuthData, Request->Input, Request->Output,
                                                Request->InputSize, Info->pbTag, Info->cbTag);
    else
        Error = SymCryptChaCha20Poly1305Decrypt(Request->Key, Request->KeySize, Info->pbNonce, Info->cbNonce,
                                                Info->pbAuthData, Info->cbAuthData, Request->Input, Request->Output,
                                                Request->InputSize, Info->pbTag, Info->cbTag);
    if (Error == SYMCRYPT_AUTHENTICATION_FAILURE)
        return STATUS_AUTH_TAG_MISMATCH;
    return Error ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}

NTSTATUS
AeadProcess(const AEAD_REQUEST *Request)
{
    const BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info = Request->Info;
    NTSTATUS Status;

    if (!Info || Info->cbSize != sizeof(*Info) || Info->dwInfoVersion != BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO_VERSION)
        return STATUS_INVALID_PARAMETER;
    if (!Info->pbNonce || !Info->cbNonce || !Info->pbTag || (Info->cbAuthData && !Info->pbAuthData) ||
        (Info->dwFlags & ~AEAD_KNOWN_FLAGS) || AeadCheckSizes(Request, Info->cbAuthData, Request->InputSize))
        return STATUS_INVALID_PARAMETER;
    /* TODO: INFO_NEEDED: whether Windows 11 chains calls for CCM and ChaCha20-Poly1305 */
    if (Info->dwFlags && Request->Mode != AeadGcm)
        return STATUS_NOT_SUPPORTED;

    if (!Request->Output && (Request->Input || Request->InputSize))
        return STATUS_SUCCESS;
    if (Request->OutputSize < Request->InputSize)
        return STATUS_BUFFER_TOO_SMALL;
    if (Request->InputSize && !Request->Input)
        return STATUS_INVALID_PARAMETER;

    if (Request->Mode == AeadGcm)
        Status = AeadGcmProcess(Request);
    else if (Request->Mode == AeadCcm)
        Status = AeadCcmProcess(Request);
    else
        Status = AeadChaChaProcess(Request);
    if (Status == STATUS_AUTH_TAG_MISMATCH && Request->InputSize)
        SymCryptWipe(Request->Output, Request->InputSize);
    return Status;
}
