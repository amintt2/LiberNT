/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Tests for GetJobAttributes(Ex) and the bidi memory functions
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <apitest.h>

#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>
#include <wingdi.h>
#include <winreg.h>
#include <winspool.h>
#include <winsplp.h>

START_TEST(JobAttributes)
{
    WCHAR Name[] = L"No such printer, LiberNT test";
    DEVMODEW Mode = { 0 };
    ATTRIBUTE_INFO_3 Info3;
    ATTRIBUTE_INFO_4 Info4;
    BIDI_RESPONSE_CONTAINER *Container;
    BYTE *Memory;

    Mode.dmSize = sizeof(Mode);
    Mode.dmCopies = 7;
    Mode.dmPrintQuality = 600;
    Mode.dmYResolution = 1200;

    memset(&Info4, 0xcc, sizeof(Info4));
    ok(GetJobAttributesEx(Name, &Mode, 4, (BYTE *)&Info4, sizeof(Info4), FILL_WITH_DEFAULTS), "Error %lu\n", GetLastError());
    ok(Info4.dwJobNumberOfPagesPerSide == 1, "%lu pages\n", Info4.dwJobNumberOfPagesPerSide);
    ok(Info4.dwJobNumberOfCopies == 7 && Info4.dwDrvNumberOfCopies == 7, "%lu copies\n", Info4.dwJobNumberOfCopies);
    ok(Info4.dmPrintQuality == 600 && Info4.dmYResolution == 1200, "Quality %d x %d\n", Info4.dmPrintQuality, Info4.dmYResolution);
    ok(Info4.dwNupDirection == RIGHT_THEN_DOWN, "Direction %lu\n", Info4.dwNupDirection);
    ok(Info4.dwDuplexFlags == 0, "Duplex %lx\n", Info4.dwDuplexFlags);
    ok(Info4.dwScalingPercentX == 100 && Info4.dwScalingPercentY == 100, "Scaling %lu\n", Info4.dwScalingPercentX);

    memset(&Info3, 0xcc, sizeof(Info3));
    ok(GetJobAttributes(Name, &Mode, &Info3), "Error %lu\n", GetLastError());
    ok(Info3.dwJobNumberOfCopies == 7, "%lu copies\n", Info3.dwJobNumberOfCopies);

    SetLastError(0xdeadbeef);
    ok(!GetJobAttributesEx(Name, &Mode, 4, (BYTE *)&Info4, sizeof(Info4) - 1, FILL_WITH_DEFAULTS), "Accepted a small buffer\n");
    ok(!GetJobAttributesEx(Name, &Mode, 5, (BYTE *)&Info4, sizeof(Info4), FILL_WITH_DEFAULTS), "Accepted level 5\n");
    ok(!GetJobAttributesEx(Name, &Mode, 4, (BYTE *)&Info4, sizeof(Info4), 0), "Succeeded without driver and defaults\n");

    Container = RouterAllocBidiResponseContainer(3);
    ok(Container != NULL, "Error %lu\n", GetLastError());
    if (Container)
    {
        ok(Container->Count == 3, "Count %lu\n", Container->Count);
        ok(Container->aData[2].pSchema == NULL, "Not cleared\n");
        RouterFreeBidiMem(Container);
    }

    Memory = RouterAllocBidiMem(100);
    ok(Memory != NULL, "Error %lu\n", GetLastError());
    RouterFreeBidiMem(Memory);
}
