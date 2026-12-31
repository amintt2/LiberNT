/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check that a DER length is compared with the bytes that really follow it
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>

/* The octet string decoder compares the length once more; these two rely on the common length check alone */
static void
CheckMissingBytes(void)
{
    static const struct
    {
        BYTE Encoded[8];
        DWORD Size;
        DWORD Header;
        DWORD Missing;
    } Tests[] = {
        { { 0, 0x03, 0, 1, 2 }, 5, 2, 0 },
        { { 0, 0x03, 0, 1, 2 }, 4, 2, 1 },
        { { 0, 0x04, 0, 1, 2 }, 4, 2, 2 },
        { { 0, 0x81, 0x03, 0, 1, 2 }, 6, 3, 0 },
        { { 0, 0x81, 0x03, 0, 1, 2 }, 5, 3, 1 },
        { { 0, 0x81, 0x04, 0, 1, 2 }, 5, 3, 2 },
        { { 0, 0x82, 0x00, 0x03, 0, 1, 2 }, 7, 4, 0 },
        { { 0, 0x82, 0x00, 0x03, 0, 1, 2 }, 6, 4, 1 },
        { { 0, 0x82, 0x00, 0x04, 0, 1, 2 }, 6, 4, 2 },
        { { 0, 0x82, 0x00, 0x05, 0, 1, 2 }, 6, 4, 3 },
    };
    static const struct
    {
        PCSTR Name;
        PCSTR Type;
        BYTE Tag;
    } Types[] = { { "integer", X509_MULTI_BYTE_INTEGER, 0x02 }, { "bit string", X509_BITS, 0x03 } };
    BYTE Encoded[8], Decoded[64];
    DWORD i, j, Size;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Types) * ARRAYSIZE(Tests); i++)
    {
        j = i % ARRAYSIZE(Tests);
        memcpy(Encoded, Tests[j].Encoded, sizeof(Encoded));
        Encoded[0] = Types[i / ARRAYSIZE(Tests)].Tag;
        Size = sizeof(Decoded);
        SetLastError(0xdeadbeef);
        Ret = CryptDecodeObject(X509_ASN_ENCODING, Types[i / ARRAYSIZE(Tests)].Type, Encoded, Tests[j].Size, 0, Decoded, &Size);
        ok(Ret == !Tests[j].Missing, "%s, %lu length bytes, %lu bytes missing: returned %d\n", Types[i / ARRAYSIZE(Tests)].Name,
           Tests[j].Header - 1, Tests[j].Missing, Ret);
        if (Tests[j].Missing)
            ok(GetLastError() == CRYPT_E_ASN1_EOD, "%s, %lu length bytes, %lu bytes missing: error %#lx\n",
               Types[i / ARRAYSIZE(Tests)].Name, Tests[j].Header - 1, Tests[j].Missing, GetLastError());
    }
}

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
    CheckMissingBytes();
}
