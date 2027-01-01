/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which folders may be offered after a program is uninstalled
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <string.h>
#include <windef.h>
#include <winnt.h>

/* The part of the upper case table that the test needs */
static WCHAR
RtlUpcaseUnicodeChar(WCHAR Char)
{
    if ((Char >= L'a' && Char <= L'z') || (Char >= 0xE0 && Char <= 0xFE && Char != 0xF7) || (Char >= 0x430 && Char <= 0x44F))
        return Char - 0x20;
    return Char;
}

#include "dll/win32/windows.storage/folders/AppLeftovers.h"

static int Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { Failures++; printf("FAIL line %d: %s\n", __LINE__, #Condition); } } while (0)

static const PCWSTR Shared[] =
{
    L"C:\\Program Files", L"C:\\Program Files (x86)", L"C:\\Users\\ann\\AppData\\Local", L"C:\\Users\\ann\\AppData\\Roaming\\",
    L"C:\\ProgramData", L"C:\\Users\\ann", L"C:\\Users\\ann\\AppData\\Local\\Programs"
};
static const PCWSTR Closed[] =
{
    L"C:\\Windows", L"C:\\Program Files\\Common Files", L"C:\\Users\\ann\\Documents", L"C:\\ProgramData\\Microsoft"
};
static const PCWSTR Used[] =
{
    L"C:\\Program Files\\Vendor\\Other", L"D:\\Games\\chess\\chess.exe", L"C:\\Program Files\\Suite", L"", L"c:\\program files\\\x00e9t\x00e9\\a.exe", L"D:\\\x041f\x0440\x043e"
};

static const struct { PCWSTR Path; BOOL Allowed; } Folders[] =
{
    { L"C:\\Program Files\\Alpha", TRUE },
    { L"C:\\Program Files\\Alpha\\", TRUE },
    { L"C:\\Program Files\\Vendor\\Alpha", TRUE },
    { L"C:\\Program Files\\Suite 2", TRUE },
    { L"C:\\Users\\ann\\AppData\\Roaming\\Alpha", TRUE },
    { L"C:\\ProgramData\\Alpha", TRUE },
    { L"C:\\Windows Tools", TRUE },
    { L"D:\\Alpha", TRUE },
    { L"D:\\R", TRUE },
    { L"C:\\", FALSE },
    { L"C:", FALSE },
    { L"", FALSE },
    { L"Alpha", FALSE },
    { L"\\\\server\\share\\Alpha", FALSE },
    { L"\\\\?\\C:\\Alpha", FALSE },
    { L"C:\\Program Files", FALSE },
    { L"c:\\program files\\", FALSE },
    { L"C:\\Users", FALSE },
    { L"C:\\Users\\ann", FALSE },
    { L"C:\\Users\\ann\\AppData", FALSE },
    { L"C:\\Users\\ann\\AppData\\Local\\Programs", FALSE },
    { L"C:\\Windows", FALSE },
    { L"C:\\WINDOWS\\System32\\Alpha", FALSE },
    { L"C:\\Program Files\\Common Files\\Alpha", FALSE },
    { L"C:\\Users\\ann\\Documents\\Alpha", FALSE },
    { L"C:\\ProgramData\\Microsoft\\Alpha", FALSE },
    { L"C:\\Program Files\\Vendor", FALSE },
    { L"C:\\Program Files\\Vendor\\Other", FALSE },
    { L"C:\\Program Files\\Suite\\Alpha", FALSE },
    { L"D:\\Games", FALSE },
    { L"C:\\Program Files\\\x00c9T\x00c9", FALSE },
    { L"D:\\\x041f\x0420\x041e", FALSE },
    { L"D:\\\x041f\x0420", TRUE },
    { L"D:\\Games\\chess", FALSE },
    { L"C:\\Program Files\\Alpha\\..\\Vendor", FALSE },
    { L"C:\\Program Files\\.", FALSE },
    { L"C:\\Program Files\\\\Alpha", FALSE },
    { L"C:\\Program Files\\Alpha*", FALSE },
    { L"C:\\Program Files\\Alpha.", FALSE },
    { L"C:\\Program Files\\Alpha ", FALSE },
    { L"C:/Program Files/Alpha", FALSE },
    { L"C:\\Program Files\\Alpha:stream", FALSE },
};

static const struct { PCWSTR Text; PCSTR Parts; } Commands[] =
{
    { L"", "" },
    { L"/c /quiet --flag -x", "" },
    { L"/c \"C:\\Users\\ann\\A b\\x.exe\" /q", "F C:\\Users\\ann\\A b\\x.exe;R b\\x.exe;" },
    { L"/c C:\\A\\x.exe /q", "F C:\\A\\x.exe /q;" },
    { L"/c \"\"C:\\A b\\x.exe\" -q\"", "F C:\\A b\\x.exe;R b\\x.exe;" },
    { L"/log:C:\\A\\l.txt", "F C:\\A\\l.txt;" },
    { L"--dir=C:/A/b", "F C:/A/b;" },
    { L"/select,C:\\A", "F C:\\A;" },
    { L"C:\\A;D:\\B", "F C:\\A;D:\\B;F D:\\B;" },
    { L"A\\x.exe plain", "R A\\x.exe;R plain;" },
    { L"https://host/b%20c%20d?x=1", "R 1;" },
    { L"file:///C:/A", "?" },
    { L"%NOT_SET%\\x.exe", "?" },
    { L"\"%~dp0x.exe\"", "?" },
    { L"/c C:\\%NOT_SET%\\x.exe", "?" },
    { L"/v:on /c !HOME!\\x.exe", "R on;?" },
    { L"$env:LOCALAPPDATA\\x.exe", "?" },
    { L"\\\\server\\share\\x.exe", "?" },
    { L"C:x.exe", "?" },
    { L"--zoom 50%", "R 50%;" },
    { L"\\Users\\ann\\x.exe", "?" },
    { L"\"My App\\data file.ini\"", "R My App\\data file.ini;R My;R App\\data;R file.ini;" },
    { L"/c \"My Tools\\other.exe\" /q", "R My Tools\\other.exe;R My;R Tools\\other.exe;" },
    { L"/c \"\"My Tools\\other.exe\" -q\"", "R My Tools\\other.exe;R My;R Tools\\other.exe;" },
    { L"-File 'My Tools\\x.ps1'", "R My Tools\\x.ps1;R My;R Tools\\x.ps1;" },
    { L"--file=\"My Tools\\x\"", "R My Tools\\x;R My;R Tools\\x;" },
    { L"/file:\"My Tools\\x\"", "R My Tools\\x;R My;R Tools\\x;" },
    { L"\"Tools\\a,b(1).txt\"", "R Tools\\a,b(1).txt;R Tools\\a;R b;R 1;R .txt;" },
    { L"\"Tools\\x.exe\" y", "R Tools\\x.exe;R y;" },
    { L"\"My A\\x;C:\\B c\"", "R My A\\x;C:\\B c;R My;R A\\x;F C:\\B c;R c;" },
    { L"\"/log:C:\\A b\\l.txt\"", "F C:\\A b\\l.txt;R b\\l.txt;" },
    { L"\"/log:My Tools\\l.txt\"", "?" },
    { L"\"--file My Tools\\x\"", "?" },
    { L"\"\\\\server\\My Tools\\x\"", "?" },
    { L"\"C:My Tools\\x\"", "?" },
    { L"\"My %NOT_SET%\\x\"", "?" },
    { L"\"My App\\open", "R My App\\open;R My;R App\\open;" },
};

static void
TestCommands(void)
{
    UINT Index, i;

    for (Index = 0; Index < sizeof(Commands) / sizeof(Commands[0]); Index++)
    {
        PCWSTR Text = Commands[Index].Text;
        WCHAR Part[64];
        char Parts[256];
        UINT Length = 0;
        LEFTOVER_PART Kind;

        while ((Kind = LeftoverNextPart(&Text, Part, 64)) == LeftoverFull || Kind == LeftoverRelative)
        {
            Parts[Length++] = Kind == LeftoverFull ? 'F' : 'R';
            Parts[Length++] = ' ';
            for (i = 0; Part[i]; i++)
                Parts[Length++] = (char)Part[i];
            Parts[Length++] = ';';
        }
        if (Kind == LeftoverUnknown)
            Parts[Length++] = '?';
        Parts[Length] = 0;
        if (strcmp(Parts, Commands[Index].Parts))
        {
            Failures++;
            printf("FAIL command %u: %s\n", Index, Parts);
        }
    }
    {
        WCHAR Path[] = L"C:\\A b\\x.exe /q", Short[] = L"C:\\A";
        PCWSTR Long = L"abcdefgh";
        WCHAR Part[4];

        CHECK(LeftoverShorten(Path) && LeftoverSame(Path, L"C:\\A b\\x.exe"));
        CHECK(LeftoverShorten(Path) && LeftoverSame(Path, L"C:\\A"));
        CHECK(!LeftoverShorten(Short));
        CHECK(LeftoverNextPart(&Long, Part, 4) == LeftoverUnknown);
    }
}

/* Words, paths that get shorter and shorter, and quoted names, each just as many as allowed and one more */
static void
TestLimit(void)
{
    static const struct { PCWSTR Before, Word, After; BOOL Exact; } Cases[] =
    {
        { L"", L"a ", L"", TRUE },
        { L"C:\\x", L" a", L"", FALSE },
        { L"", L"C:\\ ", L"", FALSE },
        { L"\"x", L" a", L"\"", FALSE },
    };
    UINT Index, Words, i;

    for (Index = 0; Index < sizeof(Cases) / sizeof(Cases[0]); Index++)
    {
        for (Words = LEFTOVER_NAMES - 1; Words <= LEFTOVER_NAMES; Words++)
        {
            static WCHAR Text[4096], Part[4096];
            LEFTOVER_COMMAND Command = { Text, LeftoverEnd, 0 };
            LEFTOVER_PART Kind;
            UINT Length = 0, Names = 0;
            PCWSTR From;

            for (From = Cases[Index].Before; *From; From++)
                Text[Length++] = *From;
            for (i = 0; i < Words; i++)
            {
                for (From = Cases[Index].Word; *From; From++)
                    Text[Length++] = *From;
            }
            for (From = Cases[Index].After; *From; From++)
                Text[Length++] = *From;
            Text[Length] = 0;
            while ((Kind = LeftoverNextName(&Command, Part, 4096)) == LeftoverFull || Kind == LeftoverRelative)
            {
                Names++;
                CHECK(Names <= LEFTOVER_NAMES);
            }
            if (Cases[Index].Exact)
                CHECK(Names == Words && Kind == LeftoverEnd);
            else
                CHECK(Names == LEFTOVER_NAMES && Kind == LeftoverUnknown);
        }
    }
    {
        LEFTOVER_COMMAND Command = { L"\"My Tools\\x y\" z", LeftoverEnd, 0 };
        static const PCWSTR Names[] = { L"My Tools\\x y", L"My Tools\\x", L"My", L"Tools\\x", L"y", L"z" };
        WCHAR Part[64];

        for (i = 0; i < sizeof(Names) / sizeof(Names[0]); i++)
            CHECK(LeftoverNextName(&Command, Part, 64) == LeftoverRelative && LeftoverSame(Part, Names[i]));
        CHECK(LeftoverNextName(&Command, Part, 64) == LeftoverEnd);
    }
}

int
main(void)
{
    UINT Index;

    for (Index = 0; Index < sizeof(Folders) / sizeof(Folders[0]); Index++)
    {
        if (LeftoverAllowed(Folders[Index].Path, Shared, sizeof(Shared) / sizeof(Shared[0]), Closed,
                            sizeof(Closed) / sizeof(Closed[0]), Used, sizeof(Used) / sizeof(Used[0])) != Folders[Index].Allowed)
        {
            Failures++;
            printf("FAIL folder %u\n", Index);
        }
    }
    CHECK(LeftoverNameValid(L"Alpha"));
    CHECK(LeftoverNameValid(L"7-Zip 23.01 (x64)"));
    CHECK(!LeftoverNameValid(L""));
    CHECK(!LeftoverNameValid(L"R"));
    CHECK(!LeftoverNameValid(L"."));
    CHECK(!LeftoverNameValid(L".."));
    CHECK(!LeftoverNameValid(L"..\\Alpha"));
    CHECK(!LeftoverNameValid(L"Vendor/Alpha"));
    CHECK(!LeftoverNameValid(L"Alpha*"));
    CHECK(!LeftoverNameValid(L"C:"));
    CHECK(!LeftoverNameValid(L"Alpha "));
    CHECK(!LeftoverNameValid(L"Alpha\n"));
    CHECK(LeftoverSame(L"C:\\Alpha", L"c:\\alpha\\"));
    CHECK(!LeftoverSame(L"C:\\Alpha", L"C:\\Alpha\\Beta"));
    TestCommands();
    TestLimit();
    printf("%d failures\n", Failures);
    return Failures != 0;
}
