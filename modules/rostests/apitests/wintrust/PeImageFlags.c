/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the flags of a signed PE image that hold few bits, no bits or no content at all
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include <wintrust.h>

typedef BOOL (WINAPI *PFN_DECODE)(DWORD, LPCSTR, const BYTE *, DWORD, DWORD, void *, DWORD *);

/*
 * ITU-T X.690, 8.6.2, wants a first byte with the number of unused bits in every bit string.
 * Windows 11 also takes a string, or a part of a split string, without it and finds no bits there.
 */
START_TEST(PeImageFlags)
{
    static const struct
    {
        BYTE Data[14];
        DWORD Size;
        DWORD Count;
        DWORD Unused;
        BYTE Expected[2];
    } Tests[] = {
        { { 0x30, 4, 3, 2, 0, 0xa0 }, 6, 1, 0, { 0xa0 } },
        { { 0x30, 3, 3, 1, 0 }, 5, 0, 0 },
        { { 0x30, 3, 3, 1, 7 }, 5, 0, 0 },
        { { 0x30, 2, 3, 0 }, 4, 0, 0 },
        { { 0x30, 0 }, 2, 0, 0 },
        { { 0x30, 2, 0x23, 0 }, 4, 0, 0 },
        { { 0x30, 4, 0x23, 2, 3, 0 }, 6, 0, 0 },
        { { 0x30, 8, 0x23, 6, 3, 2, 0, 0xff, 3, 0 }, 10, 1, 0, { 0xff } },
        { { 0x30, 10, 0x23, 8, 3, 2, 0, 1, 3, 2, 0, 2 }, 12, 2, 0, { 1, 2 } },
        { { 0x30, 11, 0x23, 9, 3, 1, 0, 3, 2, 2, 0xff, 3, 0 }, 13, 1, 2, { 0xfc } },
        { { 0x30, 12, 0x23, 10, 3, 1, 0, 3, 2, 2, 0xff, 3, 1, 0 }, 14, 1, 2, { 0xfc } },
    };
    static const BYTE EightUnused[] = { 0x30, 4, 3, 2, 8, 0xff };
    const PFN_DECODE Decode = (PFN_DECODE)GetProcAddress(LoadLibraryW(L"wintrust.dll"), "WVTAsn1SpcPeImageDataDecode");
    union
    {
        SPC_PE_IMAGE_DATA Image;
        BYTE Bytes[256];
    } Decoded;
    const CRYPT_BIT_BLOB *Flags = &Decoded.Image.Flags;
    DWORD i, Size, Needed, Queried;
    BOOL Ret;

    if (!Decode)
    {
        skip("WVTAsn1SpcPeImageDataDecode is not exported\n");
        return;
    }
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        /* Windows 11 rounds the bits up to eight bytes on amd64. It was not measured with 32 bits. */
#ifdef _WIN64
        Needed = sizeof(Decoded.Image) + (Tests[i].Count ? 8 : 0);
#else
        Needed = sizeof(Decoded.Image) + Tests[i].Count;
#endif
        Size = 0;
        SetLastError(0xdeadbeef);
        Ret = Decode(X509_ASN_ENCODING, NULL, Tests[i].Data, Tests[i].Size, 0, NULL, &Size);
        ok(Ret, "Flags %lu: no size, error %#lx\n", i, GetLastError());
#ifdef _WIN64
        ok(Size == Needed, "Flags %lu: size %lu, expected %lu\n", i, Size, Needed);
#else
        ok(Size >= Needed, "Flags %lu: size %lu, expected at least %lu\n", i, Size, Needed);
#endif
        Queried = Size;

        memset(&Decoded, 0xcc, sizeof(Decoded));
        Size = sizeof(Decoded);
        SetLastError(0xdeadbeef);
        Ret = Decode(X509_ASN_ENCODING, NULL, Tests[i].Data, Tests[i].Size, 0, &Decoded, &Size);
        ok(Ret, "Flags %lu: not decoded, error %#lx\n", i, GetLastError());
        if (!Ret)
            continue;
        ok(Size == Queried, "Flags %lu: %lu bytes used, %lu asked for\n", i, Size, Queried);
        ok(Flags->cbData == Tests[i].Count, "Flags %lu: %lu bytes\n", i, Flags->cbData);
        ok(Flags->cUnusedBits == Tests[i].Unused, "Flags %lu: %lu unused bits\n", i, Flags->cUnusedBits);
        if (Tests[i].Count && Flags->cbData == Tests[i].Count)
            ok(!memcmp(Flags->pbData, Tests[i].Expected, Tests[i].Count), "Flags %lu: wrong bits, first byte %#x\n", i, Flags->pbData[0]);
    }

    /* A failure sets the size to zero, with and without a buffer */
    Size = 0;
    SetLastError(0xdeadbeef);
    Ret = Decode(X509_ASN_ENCODING, NULL, EightUnused, sizeof(EightUnused), 0, NULL, &Size);
    ok(!Ret && GetLastError() == CRYPT_E_ASN1_CORRUPT, "Query: returned %d, error %#lx\n", Ret, GetLastError());
    ok(Size == 0, "Query: size %lu\n", Size);
    Size = sizeof(Decoded);
    SetLastError(0xdeadbeef);
    Ret = Decode(X509_ASN_ENCODING, NULL, EightUnused, sizeof(EightUnused), 0, &Decoded, &Size);
    ok(!Ret && GetLastError() == CRYPT_E_ASN1_CORRUPT, "Buffer: returned %d, error %#lx\n", Ret, GetLastError());
    ok(Size == 0, "Buffer: size %lu\n", Size);
}
