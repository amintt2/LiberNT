/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which recent documents Home shows
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <windef.h>
#include <winnt.h>

#include "dll/win32/windows.storage/folders/RecentFilter.h"

static int Failures;

#define CHECK(Condition) \
    do { if (!(Condition)) { Failures++; printf("FAIL line %d: %s\n", __LINE__, #Condition); } } while (0)

static const PCWSTR Roots[] =
{
    L"C:\\Windows", L"C:\\Program Files", L"C:\\Users\\ann\\AppData\\Local\\", L"C:\\Users\\ann\\AppData\\Local\\Temp", L"D:\\", L""
};

static const struct { PCWSTR Path; BOOL Allowed; } Paths[] =
{
    { L"C:\\Users\\ann\\Documents\\letter.docx", TRUE },
    { L"D:\\photo.jpg", TRUE },
    { L"C:\\Users\\ann\\Documents\\README", TRUE },
    { L"C:\\Users\\ann\\my.exe\\notes.txt", TRUE },
    { L"C:\\Windows.old\\letter.txt", TRUE },
    { L"C:\\Users\\ann\\AppData notes.txt", TRUE },
    { L"C:\\Users\\ann\\setup.exe.txt", TRUE },
    { L"c:\\windows\\win.ini", FALSE },
    { L"C:/Windows/win.ini", FALSE },
    { L"C:\\Program Files\\App\\readme.txt", FALSE },
    { L"C:\\Users\\ann\\AppData\\Local\\Temp\\a.txt", FALSE },
    { L"C:\\USERS\\ANN\\APPDATA\\LOCAL\\x\\a.txt", FALSE },
    { L"C:\\Users\\ann\\Downloads\\setup.exe", FALSE },
    { L"C:\\Users\\ann\\Downloads\\SETUP.EXE", FALSE },
    { L"C:\\Users\\ann\\Downloads\\run.ps1", FALSE },
    { L"C:\\Users\\ann\\Desktop\\App.lnk", FALSE },
    { L"C:\\$Recycle.Bin\\S-1-5\\$R1.txt", FALSE },
    { L"D:\\$RECYCLE.BIN\\a.txt", FALSE },
    { L"\\\\server\\share\\a.txt", FALSE },
    { L"\\\\?\\C:\\a.txt", FALSE },
    { L"C:a.txt", FALSE },
    { L"C:\\", FALSE },
    { L"C:\\Users\\", FALSE },
    { L"C:", FALSE },
    { L"a.txt", FALSE },
    { L"", FALSE },
};

int main(void)
{
    unsigned i;

    for (i = 0; i < sizeof(Paths) / sizeof(Paths[0]); i++)
    {
        if (RecentPathAllowed(Paths[i].Path, Roots, sizeof(Roots) / sizeof(Roots[0])) != Paths[i].Allowed)
        {
            Failures++;
            printf("FAIL path %u is %s\n", i, Paths[i].Allowed ? "hidden" : "shown");
        }
    }
    CHECK(RecentPathInside(L"C:\\Windows", L"C:\\Windows\\"));
    CHECK(!RecentPathInside(L"C:\\Win", L"C:\\Windows"));
    CHECK(!RecentPathInside(L"D:\\a.txt", L"D:\\"));

    CHECK(RecentAttributesAllowed(FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_READONLY));
    CHECK(!RecentAttributesAllowed(FILE_ATTRIBUTE_DIRECTORY));
    CHECK(!RecentAttributesAllowed(FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_HIDDEN));
    CHECK(!RecentAttributesAllowed(FILE_ATTRIBUTE_SYSTEM));

    CHECK(!RecentWasModified(1000000000ULL, 900000000ULL));
    CHECK(!RecentWasModified(1000000000ULL, 1000000000ULL));
    CHECK(!RecentWasModified(1000000000ULL, 1000000000ULL + RECENT_WRITE_SLACK));
    CHECK(RecentWasModified(1000000000ULL, 1000000001ULL + RECENT_WRITE_SLACK));

    printf("%d failures\n", Failures);
    return Failures != 0;
}
