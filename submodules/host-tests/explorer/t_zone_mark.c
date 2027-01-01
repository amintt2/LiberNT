/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests which marks on a file say that it came from the Internet
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <string.h>
#include <windef.h>
#include <winnt.h>

#include "dll/win32/explorerframe/cabinet/zonemark.h"

static const struct { const char *Mark; BOOL Remote; } Marks[] =
{
    { "[ZoneTransfer]\r\nZoneId=0\r\n", FALSE },
    { "[ZoneTransfer]\r\nZoneId=1\r\n", FALSE },
    { "[ZoneTransfer]\r\nZoneId=2", FALSE },
    { "[ZoneTransfer]\r\nZoneId=3\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneId=4\r\n", TRUE },
    { "[ZoneTransfer]\nzoneid = 3\n", TRUE },
    { "[ZoneTransfer]\n\tZONEID\t=\t1\n", FALSE },
    { "[ZoneTransfer]\r\nZoneId=03\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneId=99999999999999999999\r\n", TRUE },
    { "[ZoneTransfer]\r\nReferrerUrl=http://a/?ZoneId=0\r\nZoneId=3\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneId=\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneId=x\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneIds=0\r\n", TRUE },
    { "[ZoneTransfer]\r\nZoneId", TRUE },
    { "Zone", TRUE },
    { "", TRUE },
};

int
main(void)
{
    static const char Wide[] = "Z\0o\0n\0e\0I\0d\0=\0000\0";
    int Failures = 0;
    size_t Index;

    for (Index = 0; Index < sizeof(Marks) / sizeof(Marks[0]); Index++)
    {
        if (ZoneMarkIsRemote(Marks[Index].Mark, (DWORD)strlen(Marks[Index].Mark)) != Marks[Index].Remote)
        {
            Failures++;
            printf("FAIL mark %u\n", (unsigned)Index);
        }
    }
    if (!ZoneMarkIsRemote(Wide, sizeof(Wide) - 1))
    {
        Failures++;
        printf("FAIL wide mark\n");
    }
    printf("%d failures\n", Failures);
    return Failures != 0;
}
