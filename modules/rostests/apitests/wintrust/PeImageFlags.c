/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Check the flags of a signed PE image that hold no bits or no content at all
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <wincrypt.h>
#include <wintrust.h>

typedef BOOL (WINAPI *PFN_DECODE)(DWORD, LPCSTR, const BYTE *, DWORD, DWORD, void *, DWORD *);

/* ITU-T X.690, 8.6.2: the first byte of a bit string counts the unused bits and is always there */
START_TEST(PeImageFlags)
{
    static const struct
    {
        BYTE Data[8];
        DWORD Size;
        BOOL Valid;
        DWORD Count;
    } Tests[] = {
        { { 0x30, 4, 3, 2, 0, 0xa0 }, 6, TRUE, 1 },
        { { 0x30, 3, 3, 1, 0 }, 5, TRUE, 0 },
        { { 0x30, 2, 3, 0 }, 4, FALSE },
    };
    const PFN_DECODE Decode = (PFN_DECODE)GetProcAddress(LoadLibraryW(L"wintrust.dll"), "WVTAsn1SpcPeImageDataDecode");
    union
    {
        SPC_PE_IMAGE_DATA Image;
        BYTE Bytes[256];
    } Decoded;
    DWORD i, Size;
    BOOL Ret;

    if (!Decode)
    {
        skip("WVTAsn1SpcPeImageDataDecode is not exported\n");
        return;
    }
    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        memset(&Decoded, 0, sizeof(Decoded));
        Size = sizeof(Decoded);
        SetLastError(0xdeadbeef);
        Ret = Decode(X509_ASN_ENCODING, NULL, Tests[i].Data, Tests[i].Size, 0, &Decoded, &Size);
        ok(Ret == Tests[i].Valid, "Flags %lu: returned %d, error %#lx\n", i, Ret, GetLastError());
        if (Ret)
            ok(Decoded.Image.Flags.cbData == Tests[i].Count, "Flags %lu: %lu bytes\n", i, Decoded.Image.Flags.cbData);
    }
}
