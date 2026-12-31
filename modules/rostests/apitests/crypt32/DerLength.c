/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a DER length is compared with the bytes that really follow it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>

START_TEST(DerLength)
{
    static const struct
    {
        PCSTR Name;
        BYTE Encoded[8];
        DWORD Size;
        DWORD Expected;
    } Tests[] = {
        { "short form", { 0x04, 0x02, 1, 2 }, 4, 0 },
        { "short form, one byte missing", { 0x04, 0x03, 1, 2 }, 4, CRYPT_E_ASN1_EOD },
        { "short form, two bytes missing", { 0x04, 0x04, 1, 2 }, 4, CRYPT_E_ASN1_EOD },
        { "long form", { 0x04, 0x81, 0x02, 1, 2 }, 5, 0 },
        { "long form, one byte missing", { 0x04, 0x81, 0x03, 1, 2 }, 5, CRYPT_E_ASN1_EOD },
        { "long form, two bytes missing", { 0x04, 0x81, 0x04, 1, 2 }, 5, CRYPT_E_ASN1_EOD },
        { "long form, three bytes missing", { 0x04, 0x81, 0x05, 1, 2 }, 5, CRYPT_E_ASN1_EOD },
        { "two length bytes, two bytes missing", { 0x04, 0x82, 0x00, 0x03, 1 }, 5, CRYPT_E_ASN1_EOD },
        { "largest length", { 0x04, 0x84, 0xff, 0xff, 0xff, 0xff, 1 }, 7, CRYPT_E_ASN1_EOD },
        { "length that wraps", { 0x04, 0x84, 0xff, 0xff, 0xff, 0xfe, 1 }, 7, CRYPT_E_ASN1_EOD },
    };
    DWORD i, Size;
    BOOL Ret;

    /* ITU-T X.690, 8.1.3; only the size is asked, so that nothing is read past the data */
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Size = 0;
        SetLastError(0xdeadbeef);
        Ret = CryptDecodeObject(X509_ASN_ENCODING, X509_OCTET_STRING, Tests[i].Encoded, Tests[i].Size, 0, NULL, &Size);
        ok(Ret == !Tests[i].Expected, "%s: returned %d, size %lu\n", Tests[i].Name, Ret, Size);
        if (Tests[i].Expected)
            ok(GetLastError() == Tests[i].Expected, "%s: error %#lx, expected %#lx\n", Tests[i].Name, GetLastError(),
               Tests[i].Expected);
    }
}
