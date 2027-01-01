/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The boot screen's line fills with the progress and then shows that the system is still working
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include "ntos/inbv/inbvgop.c"
#include <hostrt.h>

#define LINE_WIDTH 100
#define LINE_HEIGHT 4
#define CYCLE ((ULONGLONG)INBV_LOGO_LOOP_CYCLE_MS * 10000)

static ULONG Frame[LINE_WIDTH * LINE_HEIGHT + 1];

static ULONG
CountLit(PULONG First)
{
    ULONG x, y, Count = 0;

    *First = LINE_WIDTH;
    for (x = 0; x < LINE_WIDTH; x++)
    {
        HOST_CHECK_MSG(Frame[x] >= INBV_LOGO_TRACK && Frame[x] <= 255, "pixel %u is %u", x, Frame[x]);
        for (y = 1; y < LINE_HEIGHT; y++)
            HOST_CHECK_MSG(Frame[y * LINE_WIDTH + x] == Frame[x], "row %u differs at pixel %u", y, x);
        if (Frame[x] == 255)
        {
            if (!Count++)
                *First = x;
        }
    }
    HOST_CHECK_MSG(Frame[LINE_WIDTH * LINE_HEIGHT] == 0xDEADBEEF, "drew behind the frame");
    return Count;
}

int main(void)
{
    ULONG i, First;

    for (i = 0; i < RTL_NUMBER_OF(g_Logo.Lut); i++)
        g_Logo.Lut[i] = i;
    g_Logo.Width = LINE_WIDTH;
    g_Logo.Height = LINE_HEIGHT;
    g_Logo.Frame = Frame;
    Frame[LINE_WIDTH * LINE_HEIGHT] = 0xDEADBEEF;

    InbvGopLogoDraw(0, 0);
    HOST_CHECK_MSG(CountLit(&First) == 0, "an empty line is lit");
    InbvGopLogoDraw(0, 40 * 256 + 128);
    HOST_CHECK_MSG(CountLit(&First) == 40 && First == 0, "40.5 pixels are drawn as %u from %u", CountLit(&First), First);
    HOST_CHECK_MSG(Frame[40] > INBV_LOGO_TRACK && Frame[40] < 255 && Frame[41] == INBV_LOGO_TRACK, "no soft end: %u %u",
                   Frame[40], Frame[41]);
    InbvGopLogoDraw(0, LINE_WIDTH * 256);
    HOST_CHECK_MSG(CountLit(&First) == LINE_WIDTH, "a full line is not full");

    InbvGopLogoDrawLoop(0);
    HOST_CHECK_MSG(CountLit(&First) == LINE_WIDTH, "the loop does not start from the full line");
    InbvGopLogoDrawLoop(CYCLE / 2);
    HOST_CHECK_MSG(CountLit(&First) == 50 && First == 50, "half way out: %u from %u", CountLit(&First), First);
    InbvGopLogoDrawLoop(CYCLE);
    HOST_CHECK_MSG(CountLit(&First) == 0, "the line did not run out");
    InbvGopLogoDrawLoop(CYCLE + CYCLE / 2);
    HOST_CHECK_MSG(CountLit(&First) == 30 && First == 20, "the piece in the middle: %u from %u", CountLit(&First), First);
    InbvGopLogoDrawLoop(CYCLE + CYCLE / 2 + CYCLE * 13 / 10 * 1000);
    HOST_CHECK_MSG(CountLit(&First) == 30 && First == 20, "the piece after 1000 passes: %u from %u", CountLit(&First), First);
    for (i = 0; i < 4000; i++)
    {
        InbvGopLogoDrawLoop(CYCLE * i / 997);
        CountLit(&First);
    }
    InbvGopLogoDrawLoop((ULONGLONG)30 * 24 * 3600 * 10000000);
    HOST_CHECK_MSG(CountLit(&First) <= 30, "the piece after 30 days: %u", CountLit(&First));
    return HOST_CHECK_DONE();
}
