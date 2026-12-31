/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Decides which folders an uninstalled program may have left behind
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

static inline WCHAR
LeftoverFold(WCHAR Char)
{
    return Char >= L'A' && Char <= L'Z' ? (WCHAR)(Char + (L'a' - L'A')) : Char;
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

    if (LeftoverFold(Path[0]) < L'a' || LeftoverFold(Path[0]) > L'z' || Path[1] != L':' || Path[2] != L'\\' || !Path[3])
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

/* The folder carries the name of the program: "7-Zip" for "7-Zip 23.01 (x64)" */
static inline BOOL
LeftoverNamedAfter(PCWSTR Folder, PCWSTR Program)
{
    UINT End = LeftoverLength(Folder), Start = End, i;

    while (Start && Folder[Start - 1] != L'\\')
        Start--;
    if (End - Start < 2)
        return FALSE;
    for (i = 0; i < End - Start; i++)
    {
        if (!Program[i] || LeftoverFold(Program[i]) != LeftoverFold(Folder[Start + i]))
            return FALSE;
    }
    return !Program[i] || Program[i] == L' ';
}
