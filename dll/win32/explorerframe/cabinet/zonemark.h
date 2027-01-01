/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Reads the mark that a file received from the Internet carries
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define ZONE_MARK_STREAM L":Zone.Identifier"
#define ZONE_MARK_MAX_SIZE 4096
#define ZONE_MARK_INTERNET 3

/* A mark that names no zone counts as one from the Internet */
static inline BOOL
ZoneMarkIsRemote(const char *Mark, DWORD Length)
{
    static const char Name[] = "zoneid";
    DWORD Start, Index;

    for (Start = 0; Start < Length; Start++)
    {
        ULONG Zone = 0;
        BOOL Digits = FALSE;

        if (Start && Mark[Start - 1] != '\n' && Mark[Start - 1] != '\r')
            continue;
        for (Index = Start; Index < Length && (Mark[Index] == ' ' || Mark[Index] == '\t'); Index++)
            ;
        if (Length - Index < sizeof(Name) - 1)
            continue;
        {
            DWORD Letter = 0;

            while (Letter < sizeof(Name) - 1 && (Mark[Index + Letter] | 0x20) == Name[Letter])
                Letter++;
            if (Letter != sizeof(Name) - 1)
                continue;
            Index += Letter;
        }
        while (Index < Length && (Mark[Index] == ' ' || Mark[Index] == '\t'))
            Index++;
        if (Index >= Length || Mark[Index] != '=')
            continue;
        for (Index++; Index < Length && (Mark[Index] == ' ' || Mark[Index] == '\t'); Index++)
            ;
        for (; Index < Length && Mark[Index] >= '0' && Mark[Index] <= '9'; Index++)
        {
            Digits = TRUE;
            if (Zone < ZONE_MARK_INTERNET)
                Zone = Zone * 10 + (ULONG)(Mark[Index] - '0');
        }
        return !Digits || Zone >= ZONE_MARK_INTERNET;
    }
    return TRUE;
}
