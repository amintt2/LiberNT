/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Decides which folders an uninstalled program may have left behind
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

/* Names compare as the file system compares them, in every alphabet */
static inline WCHAR
LeftoverFold(WCHAR Char)
{
    return RtlUpcaseUnicodeChar(Char);
}

static inline UINT
LeftoverLength(PCWSTR Path)
{
    UINT Length = 0;

    while (Path[Length])
        Length++;
    while (Length && Path[Length - 1] == L'\\')
        Length--;
    return Length;
}

/* Path is Folder or lies below it */
static inline BOOL
LeftoverInside(PCWSTR Path, PCWSTR Folder)
{
    UINT Length = LeftoverLength(Folder), i;

    if (!Length)
        return FALSE;
    for (i = 0; i < Length; i++)
    {
        if (!Path[i] || LeftoverFold(Path[i]) != LeftoverFold(Folder[i]))
            return FALSE;
    }
    return !Path[Length] || Path[Length] == L'\\';
}

static inline BOOL
LeftoverSame(PCWSTR First, PCWSTR Second)
{
    return LeftoverInside(First, Second) && LeftoverInside(Second, First);
}

/* A name that is exactly one folder: never a path, a pattern, a device or a name that the system trims */
static inline BOOL
LeftoverPartValid(PCWSTR Name)
{
    static const WCHAR Refused[] = L"\\/:*?\"<>|";
    UINT Length, i;

    for (Length = 0; Name[Length]; Length++)
    {
        if (Name[Length] < L' ')
            return FALSE;
        for (i = 0; Refused[i]; i++)
        {
            if (Name[Length] == Refused[i])
                return FALSE;
        }
    }
    return Length && Name[0] != L' ' && Name[Length - 1] != L' ' && Name[Length - 1] != L'.';
}

static inline BOOL
LeftoverNameValid(PCWSTR Name)
{
    return LeftoverPartValid(Name) && Name[1];
}

/* A full path on a drive, made of valid names only */
static inline BOOL
LeftoverPathValid(PCWSTR Path)
{
    WCHAR Name[MAX_PATH];
    UINT Position = 3, Length;

    if (LeftoverFold(Path[0]) < L'A' || LeftoverFold(Path[0]) > L'Z' || Path[1] != L':' || Path[2] != L'\\' || !Path[3])
        return FALSE;
    for (;;)
    {
        for (Length = 0; Path[Position] && Path[Position] != L'\\'; Position++)
        {
            if (Length + 1 >= MAX_PATH)
                return FALSE;
            Name[Length++] = Path[Position];
        }
        Name[Length] = 0;
        if (!LeftoverPartValid(Name))
            return FALSE;
        if (!Path[Position])
            return TRUE;
        Position++;
        if (!Path[Position])
            return TRUE;
    }
}

/*
 * Shared folders and everything above them belong to more than one program, and nothing in a closed folder belongs
 * to a program. Used holds the files and folders of the programs that stay installed.
 */
static inline BOOL
LeftoverAllowed(PCWSTR Folder, const PCWSTR *Shared, UINT SharedCount, const PCWSTR *Closed, UINT ClosedCount,
                const PCWSTR *Used, UINT UsedCount)
{
    UINT i;

    if (!LeftoverPathValid(Folder))
        return FALSE;
    for (i = 0; i < SharedCount; i++)
    {
        if (LeftoverInside(Shared[i], Folder))
            return FALSE;
    }
    for (i = 0; i < ClosedCount; i++)
    {
        if (LeftoverInside(Folder, Closed[i]) || LeftoverInside(Closed[i], Folder))
            return FALSE;
    }
    for (i = 0; i < UsedCount; i++)
    {
        if (LeftoverInside(Used[i], Folder) || LeftoverInside(Folder, Used[i]))
            return FALSE;
    }
    return TRUE;
}

typedef enum
{
    LeftoverEnd,
    LeftoverFull,
    LeftoverRelative,
    LeftoverUnknown
} LEFTOVER_PART;

static inline BOOL
LeftoverIsLetter(WCHAR Char)
{
    return LeftoverFold(Char) >= L'A' && LeftoverFold(Char) <= L'Z';
}

/* A variable that is still there after the expansion, also of a batch file or of PowerShell */
static inline BOOL
LeftoverHasVariable(PCWSTR Part)
{
    UINT Percents = 0, Marks = 0, Dollars = 0, Slashes = 0, i;

    for (i = 0; Part[i]; i++)
    {
        Percents += Part[i] == L'%' && Part[i + 1];
        Marks += Part[i] == L'!';
        Dollars += Part[i] == L'$';
        Slashes += Part[i] == L'\\' || Part[i] == L'/';
    }
    return Percents || Marks > 1 || (Dollars && Slashes);
}

static inline BOOL
LeftoverIsAddress(PCWSTR Part)
{
    UINT i;

    for (i = 0; LeftoverIsLetter(Part[i]); i++)
        ;
    return i > 1 && Part[i] == L':' && Part[i + 1] == L'/' && Part[i + 2] == L'/';
}

/* On a server, or in a folder that depends on the current drive */
static inline BOOL
LeftoverIsElsewhere(PCWSTR Part)
{
    return Part[0] == L'\\' || (LeftoverIsLetter(Part[0]) && Part[1] == L':');
}

/*
 * The next part of a command line that may name a file. Spaces, quotes and the signs between options end a part. A full path may
 * have spaces without quotes, so it goes on to the next quote, and the caller tries it shorter and shorter.
 */
static inline LEFTOVER_PART
LeftoverNextPart(PCWSTR *Text, PWSTR Part, UINT Size)
{
    static const WCHAR Ends[] = L" \t\"'=,;&|<>()", FullEnds[] = L"\"|<>*?";
    PCWSTR Start = *Text;
    UINT Length, Next, i;
    BOOL Full, Option, Split;
    WCHAR Quote = 0;

    for (;;)
    {
        for (i = 0; Ends[i] && Ends[i] != *Start; i++)
            ;
        if (!*Start || !Ends[i])
            break;
        Quote = *Start == L'"' || *Start == L'\'' ? *Start : 0;
        Start++;
    }
    *Text = Start;
    if (!*Start)
        return LeftoverEnd;

    Option = *Start == L'-' || (*Start == L'/' && Start[1] != L'/');
    if (Option)
    {
        /* An option may have its value behind a colon, such as /log:C:\file */
        for (Next = 1; LeftoverIsLetter(Start[Next]) || Start[Next] == L'-'; Next++)
            ;
        if (Start[Next] == L':' && Start[Next + 1] && Start[Next + 1] != L' ' &&
            (!Quote || (LeftoverIsLetter(Start[Next + 1]) && Start[Next + 2] == L':')))
        {
            *Text = Start + Next + 1;
            return LeftoverNextPart(Text, Part, Size);
        }
    }
    Full = LeftoverIsLetter(Start[0]) && Start[1] == L':' && (Start[2] == L'\\' || Start[2] == L'/');
    if (Quote && !Full)
    {
        /* A quoted name is one name with all its blanks. After it come its words, because it may also be a whole command. */
        for (Length = 0, Split = FALSE; Start[Length] && Start[Length] != Quote; Length++)
        {
            if (Length + 1 >= Size)
                return LeftoverUnknown;
            Part[Length] = Start[Length];
            for (i = 0; Ends[i] && Ends[i] != Start[Length]; i++)
                ;
            Split = Split || Ends[i];
        }
        Part[Length] = 0;
        if (Split && Option)
        {
            for (i = 1; Part[i]; i++)
            {
                if (Part[i] == L'\\' || Part[i] == L'/')
                    return LeftoverUnknown;
            }
        }
        else if (Split && !LeftoverIsAddress(Part))
        {
            *Text = Start;
            return LeftoverHasVariable(Part) || LeftoverIsElsewhere(Part) ? LeftoverUnknown : LeftoverRelative;
        }
    }
    for (Length = Next = 0; Start[Length]; Length++)
    {
        const WCHAR *Signs = Full ? FullEnds : Ends;

        for (i = 0; Signs[i] && Signs[i] != Start[Length]; i++)
            ;
        if (Signs[i])
            break;
        if (Length + 1 >= Size)
            return LeftoverUnknown;
        Part[Length] = Start[Length];
    }
    Part[Length] = 0;
    if (Full)
    {
        /* Go on behind the first word, where another path may begin */
        for (Next = 0; Next < Length && Part[Next] != L' ' && Part[Next] != L'\t' && Part[Next] != L',' && Part[Next] != L';'; Next++)
            ;
        *Text = Start + Next;
        return LeftoverHasVariable(Part) ? LeftoverUnknown : LeftoverFull;
    }
    *Text = Start + Length;
    if (LeftoverIsAddress(Part))
    {
        /* file:///C:/folder */
        if (LeftoverFold(Part[0]) != L'F' || LeftoverFold(Part[1]) != L'I')
            return LeftoverNextPart(Text, Part, Size);
        return LeftoverUnknown;
    }
    if (LeftoverHasVariable(Part) || LeftoverIsElsewhere(Part))
        return LeftoverUnknown;
    if (!Option)
        return LeftoverRelative;
    for (i = 1; Part[i]; i++)
    {
        if (Part[i] == L'\\' || Part[i] == L'/')
            return LeftoverUnknown;
    }
    return LeftoverNextPart(Text, Part, Size);
}

/* Takes the last word off a path that may have gone on for too long */
static inline BOOL
LeftoverShorten(PWSTR Path)
{
    static const WCHAR Signs[] = L" \t',;&()=";
    UINT Length = 0, i;

    while (Path[Length])
        Length++;
    while (Length-- > 3)
    {
        for (i = 0; Signs[i] && Signs[i] != Path[Length]; i++)
            ;
        if (Signs[i])
        {
            Path[Length] = 0;
            return TRUE;
        }
    }
    return FALSE;
}

#define LEFTOVER_NAMES 256

/* Starts with the text alone */
typedef struct
{
    PCWSTR Text;
    LEFTOVER_PART Kind;
    UINT Names;
} LEFTOVER_COMMAND;

/* Every name that a command line may have, each also shorter. One with more names than anybody needs is not understood. */
static inline LEFTOVER_PART
LeftoverNextName(LEFTOVER_COMMAND *Command, PWSTR Part, UINT Size)
{
    if (!Command->Names || !LeftoverShorten(Part))
        Command->Kind = LeftoverNextPart(&Command->Text, Part, Size);
    if (Command->Kind != LeftoverFull && Command->Kind != LeftoverRelative)
        return Command->Kind;
    return ++Command->Names > LEFTOVER_NAMES ? LeftoverUnknown : Command->Kind;
}
