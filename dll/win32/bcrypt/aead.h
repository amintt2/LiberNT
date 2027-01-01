/*
 * PROJECT:     LiberNT bcrypt
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Encrypt and decrypt with authentication: AES-GCM, AES-CCM and ChaCha20-Poly1305
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef enum _AEAD_MODE
{
    AeadGcm,
    AeadCcm,
    AeadChaCha20Poly1305
} AEAD_MODE;

typedef struct _AEAD_REQUEST
{
    AEAD_MODE Mode;
    BOOL Encrypt;
    const VOID *Key;
    ULONG KeySize;
    const UCHAR *Input;
    ULONG InputSize;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO *Info;
    UCHAR *Iv;
    ULONG IvSize;
    UCHAR *Output;
    ULONG OutputSize;
} AEAD_REQUEST;

NTSTATUS AeadProcess(const AEAD_REQUEST *Request);
