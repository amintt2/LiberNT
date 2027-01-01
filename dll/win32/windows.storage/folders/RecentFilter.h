/*
 * PROJECT:     LiberNT Windows Storage
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Decides which recent documents Home shows
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define RECENT_WRITE_SLACK 20000000ULL

static inline WCHAR
RecentFold(WCHAR Char)
{
    if (Char == L'/')
        return L'\\';
    return Char >= L'A' && Char <= L'Z' ? (WCHAR)(Char + (L'a' - L'A')) : Char;
}

static inline BOOL
RecentPartIs(PCWSTR Part, UINT Length, PCWSTR Name)
{
    UINT i;

    for (i = 0; i < Length; i++)
    {
        if (!Name[i] || RecentFold(Part[i]) != RecentFold(Name[i]))
            return FALSE;
    }
    return !Name[i];
}

static inline BOOL
RecentPathInside(PCWSTR Path, PCWSTR Root)
{
    UINT Length = 0, i;

    while (Root[Length])
        Length++;
    while (Length && RecentFold(Root[Length - 1]) == L'\\')
        Length--;
    if (Length < 3)
        return FALSE;
    for (i = 0; i < Length; i++)
    {
        if (!Path[i] || RecentFold(Path[i]) != RecentFold(Root[i]))
            return FALSE;
    }
    return !Path[Length] || RecentFold(Path[Length]) == L'\\';
}

static inline BOOL
RecentPathAllowed(PCWSTR Path, const PCWSTR *Roots, UINT RootCount)
{
    static const PCWSTR Programs[] =
    {
        L".exe", L".com", L".scr", L".bat", L".cmd", L".msi", L".msp", L".msix", L".appx", L".lnk", L".url", L".pif", L".dll",
        L".sys", L".cpl", L".msc", L".ps1", L".vbs", L".vbe", L".js", L".jse", L".wsf", L".wsh", L".hta", L".reg", L".inf"
    };
    WCHAR Drive = RecentFold(Path[0]);
    UINT Start = 3, End, Dot = 0, i;

    if (Drive < L'a' || Drive > L'z' || Path[1] != L':' || RecentFold(Path[2]) != L'\\' || !Path[3])
        return FALSE;
    for (End = Start; ; End++)
    {
        if (Path[End] == L'.')
            Dot = End;
        if (Path[End] && RecentFold(Path[End]) != L'\\')
            continue;
        if (RecentPartIs(Path + Start, End - Start, L"$Recycle.Bin") || RecentPartIs(Path + Start, End - Start, L"RECYCLER"))
            return FALSE;
        if (!Path[End])
            break;
        Start = End + 1;
    }
    if (End == Start)
        return FALSE;
    for (i = 0; Dot >= Start && i < sizeof(Programs) / sizeof(Programs[0]); i++)
    {
        if (RecentPartIs(Path + Dot, End - Dot, Programs[i]))
            return FALSE;
    }
    for (i = 0; i < RootCount; i++)
    {
        if (RecentPathInside(Path, Roots[i]))
            return FALSE;
    }
    return TRUE;
}

static inline BOOL
RecentAttributesAllowed(DWORD Attributes)
{
    return !(Attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
}

static inline BOOL
RecentWasModified(ULONGLONG Opened, ULONGLONG Written)
{
    return Written > Opened && Written - Opened > RECENT_WRITE_SLACK;
}
