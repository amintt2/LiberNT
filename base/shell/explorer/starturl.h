/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tell an internet shortcut to a page or a game from one to a file
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* A character that fits no URL stands for all that are not ANSI */
static inline CHAR
StartUrlChar(const CHAR *Text, UINT Index, BOOL Wide)
{
    if (!Wide)
        return Text[Index];
    return Text[2 * Index + 1] ? '|' : Text[2 * Index];
}

static inline BOOL
StartUrlIsBlank(CHAR Char)
{
    return Char == ' ' || Char == '\t' || Char == '\v' || Char == '\f';
}

static inline CHAR
StartUrlLower(CHAR Char)
{
    return Char >= 'A' && Char <= 'Z' ? (CHAR)(Char + 'a' - 'A') : Char;
}

/* Name is in lower case */
static inline BOOL
StartUrlMatches(const CHAR *Text, UINT Start, UINT End, BOOL Wide, const CHAR *Name)
{
    while (*Name && Start < End && StartUrlLower(StartUrlChar(Text, Start, Wide)) == *Name)
    {
        Start++;
        Name++;
    }
    return !*Name;
}

static inline BOOL
StartUrlValueIsProgram(const CHAR *Text, UINT Start, UINT End, BOOL Wide)
{
    UINT Scheme, i;
    CHAR Char;

    while (StartUrlMatches(Text, Start, End, Wide, "url:"))
        Start += 4;
    for (Scheme = Start; Scheme < End; Scheme++)
    {
        Char = StartUrlLower(StartUrlChar(Text, Scheme, Wide));
        if (Char >= 'a' && Char <= 'z')
            continue;
        if (Scheme == Start || !((Char >= '0' && Char <= '9') || Char == '+' || Char == '-' || Char == '.'))
            break;
    }
    /* One letter is a drive */
    if (Scheme < Start + 2 || Scheme + 1 >= End || StartUrlChar(Text, Scheme, Wide) != ':')
        return FALSE;
    for (i = Start; i < End; i++)
    {
        Char = StartUrlChar(Text, i, Wide);
        if ((Char >= 0 && Char <= ' ') || Char == 0x7f || Char == '"' || Char == '<' || Char == '>' || Char == '\\' ||
            Char == '|' || StartUrlMatches(Text, i, End, Wide, "file:"))
        {
            return FALSE;
        }
    }
    return TRUE;
}

/* Reads the text as GetPrivateProfileString does, which trims blanks and one pair of quotes. A file with several URLs passes
   only if none of them is in doubt, so that it does not matter which one a reader takes */
static inline BOOL
StartUrlIsProgram(const CHAR *Text, UINT Length)
{
    BOOL Wide = Length >= 2 && (UCHAR)Text[0] == 0xff && (UCHAR)Text[1] == 0xfe, Section = FALSE, Program = FALSE;
    UINT Next = Wide ? 1 : 0, Start, End, Key, Value;
    CHAR Quote;

    if (Wide)
        Length /= 2;
    while (Next < Length)
    {
        for (Start = End = Next; End < Length; End++)
        {
            CHAR Char = StartUrlChar(Text, End, Wide);

            if (!Char)
                return FALSE;
            if (Char == '\r' || Char == '\n')
                break;
        }
        Next = End + 1;
        while (Start < End && StartUrlIsBlank(StartUrlChar(Text, Start, Wide)))
            Start++;
        while (Start < End && StartUrlIsBlank(StartUrlChar(Text, End - 1, Wide)))
            End--;
        if (Start < End && StartUrlChar(Text, Start, Wide) == '[')
        {
            Section = End - Start == 18 && StartUrlMatches(Text, Start, End, Wide, "[internetshortcut]");
            continue;
        }
        for (Value = Start; Value < End && StartUrlChar(Text, Value, Wide) != '='; Value++)
            ;
        for (Key = Value; Key > Start && StartUrlIsBlank(StartUrlChar(Text, Key - 1, Wide)); Key--)
            ;
        if (Value == End || Key - Start != 3 || !StartUrlMatches(Text, Start, Key, Wide, "url"))
            continue;
        Value++;
        while (Value < End && StartUrlIsBlank(StartUrlChar(Text, Value, Wide)))
            Value++;
        Quote = Value < End ? StartUrlChar(Text, Value, Wide) : 0;
        if ((Quote == '"' || Quote == '\'') && End - Value >= 2 && StartUrlChar(Text, End - 1, Wide) == Quote)
        {
            Value++;
            End--;
        }
        if (!StartUrlValueIsProgram(Text, Value, End, Wide))
            return FALSE;
        Program |= Section;
    }
    return Program;
}
