/*
 * PROJECT:     LiberNT Cabinet library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Xpress compression, as described in [MS-XCA]
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "xpress.h"

#define MIN_MATCH 3
#define PLAIN_WINDOW 8192
#define HUFF_WINDOW 65535
#define SYMBOLS 512
#define END_SYMBOL 256
#define TABLE_SIZE 256
#define MAX_CODE 15

typedef struct _MATCHER
{
    XPRESS_WORK *Work;
    const BYTE *In;
    SIZE_T Size;
    SIZE_T Window;
    DWORD Chain;
} MATCHER;

static WORD
Get16(const BYTE *Data)
{
    return Data[0] | Data[1] << 8;
}

static DWORD
Get32(const BYTE *Data)
{
    return Get16(Data) | (DWORD)Get16(Data + 2) << 16;
}

static void
Put16(BYTE *Data, DWORD Value)
{
    Data[0] = (BYTE)Value;
    Data[1] = (BYTE)(Value >> 8);
}

static void
Put32(BYTE *Data, DWORD Value)
{
    Put16(Data, Value);
    Put16(Data + 2, Value >> 16);
}

static void
StartMatcher(MATCHER *Matcher, XPRESS_WORK *Work, DWORD Level, const BYTE *In, SIZE_T Size, SIZE_T Window)
{
    memset(Work->Head, 0, sizeof(Work->Head));
    Matcher->Work = Work;
    Matcher->In = In;
    Matcher->Size = Size;
    Matcher->Window = Window;
    Matcher->Chain = Level ? 128 : 16;
}

static DWORD
Hash(const BYTE *Data)
{
    return ((Data[0] | Data[1] << 8 | (DWORD)Data[2] << 16) * 0x9E3779B1u) >> 17;
}

/* Positions are stored plus one, so that zero means none */
static void
Insert(MATCHER *Matcher, SIZE_T Position)
{
    DWORD *Head;

    if (Matcher->Size - Position < MIN_MATCH)
        return;

    Head = &Matcher->Work->Head[Hash(Matcher->In + Position)];
    Matcher->Work->Previous[Position & 0xFFFF] = *Head;
    *Head = (DWORD)Position + 1;
}

static SIZE_T
FindMatch(MATCHER *Matcher, SIZE_T Position, SIZE_T Limit, SIZE_T *Distance)
{
    const BYTE *In = Matcher->In;
    SIZE_T Best = 0, Length, Candidate, Last = Position;
    DWORD Next, Tries;

    if (Limit < MIN_MATCH)
        return 0;

    Next = Matcher->Work->Head[Hash(In + Position)];
    for (Tries = Matcher->Chain; Next && Tries; Tries--)
    {
        Candidate = Next - 1;
        if (Candidate >= Last || Position - Candidate > Matcher->Window)
            break;

        if (In[Candidate + Best] == In[Position + Best])
        {
            for (Length = 0; Length < Limit && In[Candidate + Length] == In[Position + Length]; Length++);
            if (Length > Best)
            {
                Best = Length;
                *Distance = Position - Candidate;
                if (Best == Limit)
                    break;
            }
        }
        Last = Candidate;
        Next = Matcher->Work->Previous[Candidate & 0xFFFF];
    }
    return Best >= MIN_MATCH ? Best : 0;
}

SIZE_T
XpressBound(SIZE_T Size)
{
    return Size + (Size / 32 + 1) * 4;
}

BOOL
XpressCompress(XPRESS_WORK *Work, DWORD Level, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize, SIZE_T *Written)
{
    SIZE_T Position = 0, Output = 4, FlagOutput = 0, HalfByte = 0, Length, Distance, Rest;
    DWORD Flags = 0, FlagCount = 0;
    MATCHER Matcher;

    if (OutSize < 4)
        return FALSE;

    StartMatcher(&Matcher, Work, Level, In, InSize, PLAIN_WINDOW);
    while (Position < InSize)
    {
        /* The longest item is a match of 2 + 1 + 1 + 2 + 4 bytes */
        if (OutSize - Output < 10)
        {
            Length = 0;
            if (OutSize == Output)
                return FALSE;
        }
        else
        {
            Length = FindMatch(&Matcher, Position, InSize - Position, &Distance);
        }

        if (!Length)
        {
            Out[Output++] = In[Position];
            Insert(&Matcher, Position++);
            Flags <<= 1;
        }
        else
        {
            Rest = Length - MIN_MATCH;
            Put16(Out + Output, (DWORD)(Distance - 1) << 3 | (DWORD)min(Rest, 7));
            Output += 2;
            if (Rest >= 7)
            {
                Rest -= 7;
                if (!HalfByte)
                {
                    HalfByte = Output;
                    Out[Output++] = (BYTE)min(Rest, 15);
                }
                else
                {
                    Out[HalfByte] |= min(Rest, 15) << 4;
                    HalfByte = 0;
                }
                if (Rest >= 15)
                {
                    Rest -= 15;
                    Out[Output++] = (BYTE)min(Rest, 255);
                    if (Rest >= 255)
                    {
                        Rest += 7 + 15;
                        Put16(Out + Output, Rest < 0x10000 ? (DWORD)Rest : 0);
                        Output += 2;
                        if (Rest >= 0x10000)
                        {
                            Put32(Out + Output, (DWORD)Rest);
                            Output += 4;
                        }
                    }
                }
            }
            Flags = Flags << 1 | 1;
            while (Length--)
                Insert(&Matcher, Position++);
        }

        if (++FlagCount == 32)
        {
            if (OutSize - Output < 4)
                return FALSE;
            Put32(Out + FlagOutput, Flags);
            FlagCount = 0;
            FlagOutput = Output;
            Output += 4;
        }
    }

    Flags = FlagCount ? Flags << (32 - FlagCount) | ((1u << (32 - FlagCount)) - 1) : ~0u;
    Put32(Out + FlagOutput, Flags);
    *Written = Output;
    return TRUE;
}

static BOOL
CopyMatch(BYTE *Out, SIZE_T OutSize, SIZE_T *Output, SIZE_T Distance, SIZE_T Length)
{
    BYTE *To = Out + *Output;

    if (Distance > *Output || Length > OutSize - *Output)
        return FALSE;

    *Output += Length;
    while (Length--)
    {
        *To = *(To - Distance);
        To++;
    }
    return TRUE;
}

BOOL
XpressDecompress(const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize)
{
    SIZE_T Input = 0, Output = 0, HalfByte = 0, Length, Distance;
    DWORD Flags = 0, FlagCount = 0;

    for (;;)
    {
        if (!FlagCount)
        {
            if (InSize - Input < 4)
                return Output == OutSize && Input == InSize;
            Flags = Get32(In + Input);
            Input += 4;
            FlagCount = 32;
        }
        FlagCount--;

        if (Input == InSize)
            return Output == OutSize;

        if (!(Flags >> FlagCount & 1))
        {
            if (Output == OutSize)
                return FALSE;
            Out[Output++] = In[Input++];
            continue;
        }

        if (InSize - Input < 2)
            return FALSE;
        Length = Get16(In + Input);
        Input += 2;
        Distance = (Length >> 3) + 1;
        Length &= 7;
        if (Length == 7)
        {
            if (!HalfByte)
            {
                if (Input == InSize)
                    return FALSE;
                HalfByte = Input;
                Length = In[Input++] & 15;
            }
            else
            {
                Length = In[HalfByte] >> 4;
                HalfByte = 0;
            }
            if (Length == 15)
            {
                if (Input == InSize)
                    return FALSE;
                Length = In[Input++];
                if (Length == 255)
                {
                    if (InSize - Input < 2)
                        return FALSE;
                    Length = Get16(In + Input);
                    Input += 2;
                    if (!Length)
                    {
                        if (InSize - Input < 4)
                            return FALSE;
                        Length = Get32(In + Input);
                        Input += 4;
                    }
                    if (Length < 15 + 7)
                        return FALSE;
                    Length -= 15 + 7;
                }
                Length += 15;
            }
            Length += 7;
        }
        if (Length > OutSize || !CopyMatch(Out, OutSize, &Output, Distance, Length + MIN_MATCH))
            return FALSE;
    }
}

typedef struct _BIT_WRITER
{
    BYTE *Out;
    SIZE_T Size;
    SIZE_T First;
    SIZE_T Second;
    SIZE_T Next;
    DWORD Word;
    DWORD Free;
    BOOL Full;
} BIT_WRITER;

static void
WriteBits(BIT_WRITER *Writer, DWORD Count, DWORD Value)
{
    if (Writer->Free >= Count)
    {
        Writer->Free -= Count;
        Writer->Word = Writer->Word << Count | Value;
        return;
    }

    Put16(Writer->Out + Writer->First, Writer->Word << Writer->Free | Value >> (Count - Writer->Free));
    Writer->First = Writer->Second;
    Writer->Second = Writer->Next;
    if (Writer->Size - Writer->Next < 2)
    {
        Writer->Full = TRUE;
        Writer->Second = Writer->First;
    }
    else
    {
        Writer->Next += 2;
    }
    Writer->Free += 16 - Count;
    Writer->Word = Value;
}

static void
WriteBytes(BIT_WRITER *Writer, DWORD Count, DWORD Value)
{
    if (Writer->Size - Writer->Next < Count)
    {
        Writer->Full = TRUE;
        return;
    }
    while (Count--)
    {
        Writer->Out[Writer->Next++] = (BYTE)Value;
        Value >>= 8;
    }
}

static DWORD
HighBit(DWORD Value)
{
    DWORD Bit;

    BitScanReverse(&Bit, Value);
    return Bit;
}

/* Code lengths of at most MAX_CODE bits, rare symbols count more until they fit */
static void
MakeLengths(DWORD *Count, BYTE *Lengths)
{
    DWORD Weight[2 * SYMBOLS], Symbol[SYMBOLS];
    WORD Parent[2 * SYMBOLS];
    BYTE Depth[2 * SYMBOLS];
    DWORD Leaves, Node, Leaf, Inner, Longest, Pick, Side, i, j, Value;

    for (;;)
    {
        for (i = Leaves = 0; i < SYMBOLS; i++)
        {
            if (!Count[i])
                continue;
            for (j = Leaves++; j && Count[Symbol[j - 1]] > Count[i]; j--)
                Symbol[j] = Symbol[j - 1];
            Symbol[j] = i;
        }
        for (i = 0; i < Leaves; i++)
            Weight[i] = Count[Symbol[i]];

        Leaf = 0;
        Inner = Leaves;
        for (Node = Leaves; Node < 2 * Leaves - 1; Node++)
        {
            Weight[Node] = 0;
            for (Side = 0; Side < 2; Side++)
            {
                Pick = Leaf < Leaves && (Inner == Node || Weight[Leaf] <= Weight[Inner]) ? Leaf++ : Inner++;
                Weight[Node] += Weight[Pick];
                Parent[Pick] = (WORD)Node;
            }
        }

        Longest = 0;
        Depth[2 * Leaves - 2] = 0;
        for (i = 2 * Leaves - 2; i--;)
        {
            Value = Depth[Parent[i]] + 1;
            Depth[i] = (BYTE)Value;
            Longest = max(Longest, Value);
        }
        if (Longest <= MAX_CODE)
            break;

        for (i = 0; i < SYMBOLS; i++)
            Count[i] = (Count[i] + 1) / 2;
    }

    memset(Lengths, 0, SYMBOLS);
    for (i = 0; i < Leaves; i++)
        Lengths[Symbol[i]] = Depth[i];
}

static void
MakeCodes(const BYTE *Lengths, WORD *Codes)
{
    DWORD Length, Symbol, Code = 0;

    for (Length = 1; Length <= MAX_CODE; Length++)
    {
        for (Symbol = 0; Symbol < SYMBOLS; Symbol++)
        {
            if (Lengths[Symbol] == Length)
                Codes[Symbol] = (WORD)Code++;
        }
        Code <<= 1;
    }
}

SIZE_T
XpressHuffBound(SIZE_T Size)
{
    SIZE_T Blocks = Size / XPRESS_BLOCK + 1;

    return Size + Size / 8 + Size / 64 + Blocks * (TABLE_SIZE + 16);
}

BOOL
XpressHuffCompress(XPRESS_WORK *Work, DWORD Level, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize, SIZE_T *Written)
{
    DWORD Count[SYMBOLS], Tokens, Token, Symbol, High, i;
    SIZE_T Position = 0, Output = 0, BlockEnd, Length, Distance;
    BYTE Lengths[SYMBOLS];
    WORD Codes[SYMBOLS];
    BIT_WRITER Writer;
    MATCHER Matcher;

    StartMatcher(&Matcher, Work, Level, In, InSize, HUFF_WINDOW);
    while (Position < InSize)
    {
        if (OutSize - Output < TABLE_SIZE + 4)
            return FALSE;

        memset(Count, 0, sizeof(Count));
        Count[END_SYMBOL] = 1;
        Tokens = 0;
        BlockEnd = Position + min(InSize - Position, XPRESS_BLOCK);
        while (Position < BlockEnd)
        {
            Length = FindMatch(&Matcher, Position, BlockEnd - Position, &Distance);
            if (!Length)
            {
                Count[In[Position]]++;
                Work->Tokens[Tokens++] = In[Position];
                Insert(&Matcher, Position++);
                continue;
            }

            /* A match takes two tokens and stands for at least three bytes */
            Work->Tokens[Tokens++] = 0x80000000 | (DWORD)Distance;
            Work->Tokens[Tokens++] = (DWORD)(Length - MIN_MATCH);
            Count[256 + min(Length - MIN_MATCH, 15) + 16 * HighBit((DWORD)Distance)]++;
            while (Length--)
                Insert(&Matcher, Position++);
        }

        MakeLengths(Count, Lengths);
        MakeCodes(Lengths, Codes);
        for (i = 0; i < TABLE_SIZE; i++)
            Out[Output + i] = Lengths[2 * i] | Lengths[2 * i + 1] << 4;

        Writer.Out = Out;
        Writer.Size = OutSize;
        Writer.First = Output + TABLE_SIZE;
        Writer.Second = Writer.First + 2;
        Writer.Next = Writer.First + 4;
        Writer.Word = 0;
        Writer.Free = 16;
        Writer.Full = FALSE;
        for (i = 0; i < Tokens && !Writer.Full; i++)
        {
            Token = Work->Tokens[i];
            if (!(Token & 0x80000000))
            {
                WriteBits(&Writer, Lengths[Token], Codes[Token]);
                continue;
            }

            Token &= 0xFFFF;
            High = HighBit(Token);
            Length = Work->Tokens[++i];
            Symbol = 256 + (DWORD)min(Length, 15) + 16 * High;
            WriteBits(&Writer, Lengths[Symbol], Codes[Symbol]);
            if (Length >= 15)
            {
                WriteBytes(&Writer, 1, (DWORD)min(Length - 15, 255));
                if (Length - 15 >= 255)
                    WriteBytes(&Writer, 2, (DWORD)Length);
            }
            WriteBits(&Writer, High, Token - (1u << High));
        }

        /* A decoder leaves a full block before it reads another symbol, so only the last one gets the end */
        if (Position == InSize)
            WriteBits(&Writer, Lengths[END_SYMBOL], Codes[END_SYMBOL]);
        if (Writer.Full)
            return FALSE;
        Put16(Out + Writer.First, Writer.Word << Writer.Free);
        Put16(Out + Writer.Second, 0);
        Output = Writer.Next;
    }

    *Written = Output;
    return TRUE;
}

typedef struct _BIT_READER
{
    const BYTE *In;
    SIZE_T Size;
    SIZE_T Next;
    DWORD Bits;
    LONG Extra;
    BOOL Empty;
} BIT_READER;

static DWORD
ReadBytes(BIT_READER *Reader, DWORD Count)
{
    DWORD Value = 0, i;

    if (Reader->Size - Reader->Next < Count)
    {
        Reader->Empty = TRUE;
        return 0;
    }
    for (i = 0; i < Count; i++)
        Value |= (DWORD)Reader->In[Reader->Next++] << (8 * i);
    return Value;
}

static void
SkipBits(BIT_READER *Reader, DWORD Count)
{
    Reader->Bits <<= Count;
    Reader->Extra -= Count;
    if (Reader->Extra < 0)
    {
        Reader->Bits |= ReadBytes(Reader, 2) << -Reader->Extra;
        Reader->Extra += 16;
    }
}

static BOOL
MakeTable(const BYTE *In, WORD *Table)
{
    DWORD Length, Symbol, Entry = 0, Entries;

    for (Length = 1; Length <= MAX_CODE; Length++)
    {
        for (Symbol = 0; Symbol < SYMBOLS; Symbol++)
        {
            if ((In[Symbol / 2] >> (Symbol & 1) * 4 & 15) != Length)
                continue;
            Entries = 1u << (MAX_CODE - Length);
            if (Entries > (1u << MAX_CODE) - Entry)
                return FALSE;
            while (Entries--)
                Table[Entry++] = (WORD)(Symbol | (Length & 15) << 9);
        }
    }
    return Entry == 1u << MAX_CODE;
}

BOOL
XpressHuffDecompress(XPRESS_WORK *Work, const BYTE *In, SIZE_T InSize, BYTE *Out, SIZE_T OutSize)
{
    SIZE_T Output = 0, BlockEnd, Length, Distance;
    BIT_READER Reader = { In, InSize };
    DWORD Symbol, High;

    while (Output < OutSize)
    {
        if (Reader.Size - Reader.Next < TABLE_SIZE + 4 || !MakeTable(In + Reader.Next, Work->Table))
            return FALSE;
        Reader.Next += TABLE_SIZE;
        Reader.Bits = ReadBytes(&Reader, 2) << 16;
        Reader.Bits |= ReadBytes(&Reader, 2);
        Reader.Extra = 16;

        BlockEnd = Output + min(OutSize - Output, XPRESS_BLOCK);
        while (Output < BlockEnd)
        {
            Symbol = Work->Table[Reader.Bits >> (32 - MAX_CODE)];
            SkipBits(&Reader, Symbol >> 9);
            Symbol &= SYMBOLS - 1;
            if (Symbol < 256)
            {
                if (Reader.Empty)
                    return FALSE;
                Out[Output++] = (BYTE)Symbol;
                continue;
            }

            Length = Symbol & 15;
            High = (Symbol - 256) >> 4;
            if (Length == 15)
            {
                Length = ReadBytes(&Reader, 1);
                if (Length == 255)
                {
                    Length = ReadBytes(&Reader, 2);
                    if (!Length)
                        Length = ReadBytes(&Reader, 4);
                    if (Length < 15)
                        return FALSE;
                    Length -= 15;
                }
                Length += 15;
            }
            Distance = 1u << High;
            if (High)
                Distance += Reader.Bits >> (32 - High);
            SkipBits(&Reader, High);
            if (Reader.Empty || Length > OutSize || !CopyMatch(Out, OutSize, &Output, Distance, Length + MIN_MATCH))
                return FALSE;
        }
    }
    return TRUE;
}
