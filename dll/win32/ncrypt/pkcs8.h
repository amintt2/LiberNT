/*
 * PROJECT:     LiberNT Cryptography
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     PKCS #8 private keys of the software key storage provider
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com>
 */

#ifndef NCRYPT_PKCS8_H
#define NCRYPT_PKCS8_H

/* every returned buffer comes from malloc and holds a secret: wipe it before free */
SECURITY_STATUS pkcs8_decode(const BYTE *data, DWORD size, BYTE **blob, DWORD *blob_size);
SECURITY_STATUS pkcs8_encode(const BYTE *blob, DWORD blob_size, BYTE **data, DWORD *size);
SECURITY_STATUS pkcs8_decrypt(const BYTE *data, DWORD size, const WCHAR *password, DWORD length, BYTE **plain,
                              DWORD *plain_size);
SECURITY_STATUS pkcs8_encrypt(const BYTE *plain, DWORD plain_size, const WCHAR *password, DWORD length,
                              const char *oid, const CRYPT_PKCS12_PBE_PARAMS *params, BYTE **data, DWORD *size);

#endif
