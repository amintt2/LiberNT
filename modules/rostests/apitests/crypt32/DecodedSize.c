/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the size of decoded structures, whose data takes blocks of eight bytes with 32 bits too
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>

static const BYTE Certificate[] = { 0x30, 12, 0x30, 0, 0x30, 5, 6, 3, 0x2a, 3, 4, 3, 1, 0 };
static const BYTE PublicKey[] = { 0x30, 10, 0x30, 5, 6, 3, 0x2a, 3, 4, 3, 1, 0 };
static const BYTE ToBeSigned[] =
{
    0x30, 58, 2, 1, 1, 0x30, 5, 6, 3, 0x2a, 3, 4, 0x30, 0,
    0x30, 30, 0x17, 13, '2', '6', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
    0x17, 13, '2', '6', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
    0x30, 0, 0x30, 10, 0x30, 5, 6, 3, 0x2a, 3, 4, 3, 1, 0
};

/* The sizes that Windows 11 returns */
static const struct
{
    LPCSTR Type;
    const BYTE *Data;
    DWORD DataSize;
    DWORD Size32;
    DWORD Size64;
} Tests[] =
{
    { X509_CERT, Certificate, sizeof(Certificate), 48, 80 },
    { X509_PUBLIC_KEY_INFO, PublicKey, sizeof(PublicKey), 32, 56 },
    { X509_CERT_TO_BE_SIGNED, ToBeSigned, sizeof(ToBeSigned), 152, 248 },
};

START_TEST(DecodedSize)
{
    union
    {
        ULONGLONG Align;
        CERT_SIGNED_CONTENT_INFO Certificate;
        CERT_PUBLIC_KEY_INFO PublicKey;
        CERT_INFO Info;
        BYTE Bytes[512];
    } Decoded;
    DWORD i, Size, Expected;
    BOOL Ret;

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        Expected = sizeof(void *) == 8 ? Tests[i].Size64 : Tests[i].Size32;

        Size = 0;
        Ret = CryptDecodeObject(X509_ASN_ENCODING, Tests[i].Type, Tests[i].Data, Tests[i].DataSize, 0, NULL, &Size);
        ok(Ret, "Test %lu: no size, error %#lx\n", i, GetLastError());
        ok(Size == Expected, "Test %lu: size %lu, expected %lu\n", i, Size, Expected);

        memset(&Decoded, 0xcc, sizeof(Decoded));
        Size = sizeof(Decoded);
        Ret = CryptDecodeObject(X509_ASN_ENCODING, Tests[i].Type, Tests[i].Data, Tests[i].DataSize, 0, &Decoded, &Size);
        ok(Ret, "Test %lu: not decoded, error %#lx\n", i, GetLastError());
        ok(Size == Expected, "Test %lu: %lu bytes used, expected %lu\n", i, Size, Expected);
        ok(Decoded.Bytes[Expected] == 0xcc, "Test %lu: written past the size\n", i);
        if (!Ret)
            continue;

        if (Tests[i].Type == X509_CERT)
        {
            ok(Decoded.Certificate.ToBeSigned.cbData == 2, "Got %lu bytes\n", Decoded.Certificate.ToBeSigned.cbData);
            ok(!memcmp(Decoded.Certificate.ToBeSigned.pbData, Certificate + 2, 2), "Wrong content\n");
            ok_str(Decoded.Certificate.SignatureAlgorithm.pszObjId, "1.2.3.4");
        }
        else if (Tests[i].Type == X509_PUBLIC_KEY_INFO)
        {
            ok_str(Decoded.PublicKey.Algorithm.pszObjId, "1.2.3.4");
        }
        else
        {
            ok(Decoded.Info.SerialNumber.cbData == 1 && Decoded.Info.SerialNumber.pbData[0] == 1, "Wrong serial number\n");
            ok_str(Decoded.Info.SignatureAlgorithm.pszObjId, "1.2.3.4");
            ok(Decoded.Info.Issuer.cbData == 2 && !memcmp(Decoded.Info.Issuer.pbData, ToBeSigned + 12, 2), "Wrong issuer\n");
            ok(Decoded.Info.Subject.cbData == 2 && !memcmp(Decoded.Info.Subject.pbData, ToBeSigned + 12, 2), "Wrong subject\n");
            ok_str(Decoded.Info.SubjectPublicKeyInfo.Algorithm.pszObjId, "1.2.3.4");
        }
    }
}
