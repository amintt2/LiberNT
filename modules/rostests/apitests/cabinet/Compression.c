/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Compression API: examples of [MS-XCA], round trips and errors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>
#include <windef.h>
#include <winbase.h>
#include <compressapi.h>

#define BIG 200000

static const BYTE PlainAlphabet[] = { 0x3f, 0x00, 0x00, 0x00 };
static const BYTE PlainRepeat[] = { 0xff, 0xff, 0xff, 0x1f, 0x61, 0x62, 0x63, 0x17, 0x00, 0x0f, 0xff, 0x26, 0x01 };
static const BYTE HuffAlphabet[] = { 0xd8, 0x52, 0x3e, 0xd7, 0x94, 0x11, 0x5b, 0xe9, 0x19, 0x5f, 0xf9, 0xd6, 0x7c, 0xdf, 0x8d, 0x04, 0x00, 0x00, 0x00, 0x00 };
static const BYTE HuffRepeat[] = { 0xa8, 0xdc, 0x00, 0x00, 0xff, 0x26, 0x01 };

static BYTE Input[BIG], Packed[2 * BIG], Output[BIG + 1];
static LONG Blocks;

static void * __cdecl
CountedAllocate(void *Context, SIZE_T Size)
{
    ok(Context == &Blocks, "Got context %p\n", Context);
    Blocks++;
    return HeapAlloc(GetProcessHeap(), 0, Size);
}

static void __cdecl
CountedFree(void *Context, void *Memory)
{
    ok(Context == &Blocks, "Got context %p\n", Context);
    Blocks--;
    HeapFree(GetProcessHeap(), 0, Memory);
}

static void
CheckExample(DWORD Algorithm, const BYTE *Data, SIZE_T DataSize, const BYTE *Expected, SIZE_T ExpectedSize)
{
    COMPRESSOR_HANDLE Compressor = NULL;
    DECOMPRESSOR_HANDLE Decompressor = NULL;
    SIZE_T Size = 0;
    BOOL Result;

    Result = CreateCompressor(Algorithm | COMPRESS_RAW, NULL, &Compressor);
    ok(Result, "Algorithm %lu: error %lu\n", Algorithm, GetLastError());
    Result = CreateDecompressor(Algorithm | COMPRESS_RAW, NULL, &Decompressor);
    ok(Result, "Algorithm %lu: error %lu\n", Algorithm, GetLastError());
    if (!Compressor || !Decompressor)
        return;

    Result = Compress(Compressor, Data, DataSize, Packed, sizeof(Packed), &Size);
    ok(Result, "Algorithm %lu: error %lu\n", Algorithm, GetLastError());
    ok(Size == ExpectedSize, "Algorithm %lu: %Iu bytes, expected %Iu\n", Algorithm, Size, ExpectedSize);
    ok(Size == ExpectedSize && !memcmp(Packed, Expected, Size), "Algorithm %lu: wrong data\n", Algorithm);

    memset(Output, 0xcc, sizeof(Output));
    Result = Decompress(Decompressor, Expected, ExpectedSize, Output, DataSize, &Size);
    ok(Result, "Algorithm %lu: error %lu\n", Algorithm, GetLastError());
    ok(Size == DataSize, "Algorithm %lu: %Iu bytes\n", Algorithm, Size);
    ok(!memcmp(Output, Data, DataSize), "Algorithm %lu: wrong text\n", Algorithm);
    ok(Output[DataSize] == 0xcc, "Algorithm %lu: wrote past the end\n", Algorithm);

    SetLastError(0xdead);
    Result = Decompress(Decompressor, Expected, ExpectedSize / 2, Output, DataSize, &Size);
    ok(!Result && GetLastError() == ERROR_BAD_COMPRESSION_BUFFER, "Algorithm %lu: %d, error %lu\n",
       Algorithm, Result, GetLastError());

    CloseCompressor(Compressor);
    CloseDecompressor(Decompressor);
}

static void
Test_Examples(void)
{
    static const BYTE AlphabetTable[][2] = { { 48, 0x50 }, { 59, 0x45 }, { 60, 0x44 }, { 61, 0x04 }, { 128, 0x04 } };
    BYTE Alphabet[26], Repeat[300], Expected[300];
    ULONG i;

    for (i = 0; i < 26; i++)
        Alphabet[i] = (BYTE)('a' + i);
    for (i = 0; i < 300; i++)
        Repeat[i] = (BYTE)('a' + i % 3);

    memcpy(Expected, PlainAlphabet, 4);
    memcpy(Expected + 4, Alphabet, 26);
    CheckExample(COMPRESS_ALGORITHM_XPRESS, Alphabet, 26, Expected, 30);
    CheckExample(COMPRESS_ALGORITHM_XPRESS, Repeat, 300, PlainRepeat, sizeof(PlainRepeat));

    memset(Expected, 0, 256);
    memset(Expected + 49, 0x55, 10);
    for (i = 0; i < RTL_NUMBER_OF(AlphabetTable); i++)
        Expected[AlphabetTable[i][0]] = AlphabetTable[i][1];
    memcpy(Expected + 256, HuffAlphabet, sizeof(HuffAlphabet));
    CheckExample(COMPRESS_ALGORITHM_XPRESS_HUFF, Alphabet, 26, Expected, 256 + sizeof(HuffAlphabet));

    memset(Expected, 0, 256);
    Expected[48] = 0x30;
    Expected[49] = 0x23;
    Expected[128] = 0x02;
    Expected[143] = 0x20;
    memcpy(Expected + 256, HuffRepeat, sizeof(HuffRepeat));
    CheckExample(COMPRESS_ALGORITHM_XPRESS_HUFF, Repeat, 300, Expected, 256 + sizeof(HuffRepeat));
}

static void
Fill(ULONG Pattern)
{
    ULONG i, Bit, Seed = 12345;

    for (i = 0; i < BIG; i++)
    {
        Seed = Seed * 1103515245 + 12345;
        switch (Pattern)
        {
            case 0: Input[i] = 0; break;
            case 1: Input[i] = (BYTE)(Seed >> 16); break;
            case 2: Input[i] = (BYTE)("the quick brown fox "[i % 20] + ((Seed >> 16) % 50 == 0)); break;
            /* Very uneven counts of symbols need codes of the largest length */
            default:
                BitScanForward(&Bit, Seed >> 8 | 0x800000);
                Input[i] = (BYTE)Bit;
                break;
        }
    }
}

static void
Test_RoundTrip(void)
{
    static const DWORD Algorithms[] = { COMPRESS_ALGORITHM_MSZIP, COMPRESS_ALGORITHM_XPRESS, COMPRESS_ALGORITHM_XPRESS_HUFF };
    static const SIZE_T Sizes[] = { 1, 2, 3, 4, 31, 32, 33, 64, 1000, 32767, 32768, 32769, 65535, 65536, 65537, 131072, BIG };
    COMPRESS_ALLOCATION_ROUTINES Routines = { CountedAllocate, CountedFree, &Blocks };
    COMPRESSOR_HANDLE Compressor;
    DECOMPRESSOR_HANDLE Decompressor;
    SIZE_T Bound, PackedSize, Size;
    ULONG a, s, Pattern, Raw;
    DWORD Level;
    BOOL Result;

    for (a = 0; a < RTL_NUMBER_OF(Algorithms); a++)
    for (Raw = 0; Raw < 2; Raw++)
    {
        Compressor = NULL;
        Decompressor = NULL;
        Result = CreateCompressor(Algorithms[a] | (Raw ? COMPRESS_RAW : 0), &Routines, &Compressor);
        ok(Result, "Algorithm %lu: error %lu\n", Algorithms[a], GetLastError());
        Result = CreateDecompressor(Algorithms[a] | (Raw ? COMPRESS_RAW : 0), &Routines, &Decompressor);
        ok(Result, "Algorithm %lu: error %lu\n", Algorithms[a], GetLastError());
        if (!Compressor || !Decompressor)
            continue;
        ok(Blocks > 0, "The routines were not used\n");

        for (Pattern = 0; Pattern < 4; Pattern++)
        {
            Fill(Pattern);
            Level = Pattern & 1;
            if (Algorithms[a] != COMPRESS_ALGORITHM_MSZIP)
            {
                Result = SetCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_LEVEL, &Level, sizeof(Level));
                ok(Result, "Error %lu\n", GetLastError());
            }
            for (s = 0; s < RTL_NUMBER_OF(Sizes); s++)
            {
                if (Raw && Algorithms[a] == COMPRESS_ALGORITHM_MSZIP && Sizes[s] > 32768)
                    continue;

                Bound = 0;
                SetLastError(0xdead);
                Result = Compress(Compressor, Input, Sizes[s], NULL, 0, &Bound);
                ok(!Result && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Got %d, error %lu\n", Result, GetLastError());
                ok(Bound && Bound <= sizeof(Packed), "Got bound %Iu\n", Bound);

                PackedSize = 0;
                Result = Compress(Compressor, Input, Sizes[s], Packed, Bound, &PackedSize);
                ok(Result && PackedSize <= Bound, "Algorithm %lu, raw %lu, pattern %lu, size %Iu: error %lu, %Iu of %Iu\n",
                   Algorithms[a], Raw, Pattern, Sizes[s], GetLastError(), PackedSize, Bound);
                if (!Result)
                    continue;
                if (Pattern == 0 && Sizes[s] >= 1000)
                    ok(PackedSize < Sizes[s] / 2, "Algorithm %lu: %Iu zeros became %Iu bytes\n",
                       Algorithms[a], Sizes[s], PackedSize);

                memset(Output, 0xcc, sizeof(Output));
                Size = 0;
                Result = Decompress(Decompressor, Packed, PackedSize, Output, Sizes[s], &Size);
                ok(Result && Size == Sizes[s] && !memcmp(Input, Output, Size),
                   "Algorithm %lu, raw %lu, pattern %lu, size %Iu: error %lu, got %Iu\n",
                   Algorithms[a], Raw, Pattern, Sizes[s], GetLastError(), Size);
                ok(Output[Sizes[s]] == 0xcc, "Wrote past the end\n");
            }
        }
        ok(ResetCompressor(Compressor), "Error %lu\n", GetLastError());
        ok(ResetDecompressor(Decompressor), "Error %lu\n", GetLastError());
        ok(CloseCompressor(Compressor), "Error %lu\n", GetLastError());
        ok(CloseDecompressor(Decompressor), "Error %lu\n", GetLastError());
        ok(Blocks == 0, "%ld blocks are left\n", Blocks);
        Blocks = 0;
    }
}

static void
Test_Buffer(void)
{
    COMPRESSOR_HANDLE Compressor = NULL;
    DECOMPRESSOR_HANDLE Decompressor = NULL;
    SIZE_T PackedSize = 0, Size, i;
    BOOL Result;

    Fill(2);
    CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, NULL, &Compressor);
    CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, NULL, &Decompressor);
    Result = Compress(Compressor, Input, 70000, Packed, sizeof(Packed), &PackedSize);
    ok(Result, "Error %lu\n", GetLastError());
    ok(*(PDWORD)Packed == 0xc0e5510a, "Got %#lx\n", *(PDWORD)Packed);
    ok(*(PWORD)(Packed + 4) == 0x18, "Got %#x\n", *(PWORD)(Packed + 4));
    ok(Packed[7] == COMPRESS_ALGORITHM_XPRESS_HUFF, "Got %u\n", Packed[7]);
    ok(*(PULONGLONG)(Packed + 8) == 70000, "Got %I64u\n", *(PULONGLONG)(Packed + 8));
    trace("Checksum %#x, block size %I64u\n", Packed[6], *(PULONGLONG)(Packed + 16));

    Size = 0;
    SetLastError(0xdead);
    Result = Decompress(Decompressor, Packed, PackedSize, NULL, 0, &Size);
    ok(!Result && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Got %d, error %lu\n", Result, GetLastError());
    ok(Size == 70000, "Got %Iu\n", Size);

    Result = Decompress(Decompressor, Packed, PackedSize, Output, sizeof(Output), &Size);
    ok(Result && Size == 70000, "Got %d, %Iu bytes, error %lu\n", Result, Size, GetLastError());

    Size = 0;
    SetLastError(0xdead);
    Result = Decompress(Decompressor, Packed, 0, NULL, 70000, &Size);
    ok(!Result && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Got %d, error %lu\n", Result, GetLastError());
    ok(Size >= PackedSize, "Got %Iu\n", Size);

    SetLastError(0xdead);
    Result = Decompress(Decompressor, Packed, PackedSize - 1, Output, sizeof(Output), &Size);
    ok(!Result && GetLastError() == ERROR_BAD_COMPRESSION_BUFFER, "Got %d, error %lu\n", Result, GetLastError());

    /* Damaged data may give other text, but must never write outside of the buffer */
    memset(Output, 0xcc, sizeof(Output));
    for (i = 24; i < PackedSize; i += 7)
    {
        Packed[i] ^= 0x5a;
        Decompress(Decompressor, Packed, PackedSize, Output, 70000, &Size);
        Packed[i] ^= 0x5a;
    }
    ok(Output[70000] == 0xcc, "Wrote past the end\n");

    Packed[0] ^= 1;
    SetLastError(0xdead);
    Result = Decompress(Decompressor, Packed, PackedSize, Output, sizeof(Output), &Size);
    ok(!Result && GetLastError() == ERROR_BAD_COMPRESSION_BUFFER, "Got %d, error %lu\n", Result, GetLastError());

    CloseCompressor(Compressor);
    CloseDecompressor(Decompressor);
}

static void
Test_Errors(void)
{
    COMPRESSOR_HANDLE Compressor = NULL;
    DWORD Value;
    SIZE_T Size;
    BOOL Result;

    SetLastError(0xdead);
    Result = CreateCompressor(77, NULL, &Compressor);
    ok(!Result && GetLastError() == ERROR_NOT_SUPPORTED, "Got %d, error %lu\n", Result, GetLastError());
    SetLastError(0xdead);
    Result = Compress(NULL, Input, 1, Packed, sizeof(Packed), &Size);
    ok(!Result && GetLastError() == ERROR_INVALID_HANDLE, "Got %d, error %lu\n", Result, GetLastError());
    SetLastError(0xdead);
    Result = ResetDecompressor(NULL);
    ok(!Result && GetLastError() == ERROR_INVALID_HANDLE, "Got %d, error %lu\n", Result, GetLastError());

    CreateCompressor(COMPRESS_ALGORITHM_XPRESS, NULL, &Compressor);
    Value = 0xdead;
    Result = QueryCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_LEVEL, &Value, sizeof(Value));
    ok(Result && Value == 0, "Got %d, level %lu\n", Result, Value);
    Value = 1;
    Result = SetCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_LEVEL, &Value, sizeof(Value));
    ok(Result, "Error %lu\n", GetLastError());
    Value = 0xdead;
    Result = QueryCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_LEVEL, &Value, sizeof(Value));
    ok(Result && Value == 1, "Got %d, level %lu\n", Result, Value);
    SetLastError(0xdead);
    Result = QueryCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_LEVEL, &Value, 1);
    ok(!Result && GetLastError() == ERROR_INSUFFICIENT_BUFFER, "Got %d, error %lu\n", Result, GetLastError());
    SetLastError(0xdead);
    Result = QueryCompressorInformation(Compressor, COMPRESS_INFORMATION_CLASS_BLOCK_SIZE, &Value, sizeof(Value));
    ok(!Result && GetLastError() == ERROR_UNSUPPORTED_TYPE, "Got %d, error %lu\n", Result, GetLastError());
    CloseCompressor(Compressor);
}

START_TEST(Compression)
{
    Test_Examples();
    Test_RoundTrip();
    Test_Buffer();
    Test_Errors();
}
