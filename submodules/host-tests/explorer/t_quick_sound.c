/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Sound outputs and applications that fit in the quick settings
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#include <stdio.h>
#include <base/shell/explorer/quicksound.h>

static unsigned Checks, Failures;

static void
Check(int Value, int Expected, const char *Name, int Line)
{
    Checks++;
    if (Value == Expected)
        return;
    Failures++;
    fprintf(stderr, "line %d: %s is %d, expected %d\n", Line, Name, Value, Expected);
}
#define CHECK_EQ(Value, Expected) Check((Value), (Expected), #Value, __LINE__)

static const QUICK_SOUND_SIZES Sizes = { 88, 92, 28, 44 };

static QUICK_SOUND_FIT
Fit(int Room, int Outputs, int Apps)
{
    QUICK_SOUND_FIT Result;

    QuickSoundFit(&Sizes, Room, Outputs, Apps, &Result);
    return Result;
}

static void
TestInvariants(void)
{
    int Room, Outputs, Apps, Broken = 0;

    for (Room = 0; Room <= 600; Room += 3)
    {
        for (Outputs = 0; Outputs <= 16; Outputs++)
        {
            for (Apps = 0; Apps <= 8; Apps++)
            {
                QUICK_SOUND_FIT Result = Fit(Room, Outputs, Apps);

                if (Result.Outputs < 0 || Result.Outputs > QUICK_SOUND_OUTPUTS || Result.Outputs > Outputs ||
                    Result.Apps < 0 || Result.Apps > QUICK_SOUND_APPS || Result.Apps > Apps ||
                    (Result.Height > Room && Result.Height != Sizes.Master))
                {
                    Broken++;
                }
            }
        }
    }
    CHECK_EQ(Broken, 0);
}

static struct
{
    int Percent, Mute, RejectPercent, RejectMute, RejectRead, Reads;
} Audio;

static long
SetAudioPercent(void *Context, int Percent)
{
    CHECK_EQ(Context == &Audio, 1);
    if (Audio.RejectPercent)
        return -1;
    Audio.Percent = Percent;
    return 0;
}

static long
SetAudioMute(void *Context, int Mute)
{
    CHECK_EQ(Context == &Audio, 1);
    if (Audio.RejectMute)
        return -1;
    Audio.Mute = Mute;
    return 0;
}

static long
ReadAudio(void *Context, int *Percent, int *Mute)
{
    CHECK_EQ(Context == &Audio, 1);
    Audio.Reads++;
    if (Audio.RejectRead)
        return -1;
    *Percent = Audio.Percent;
    *Mute = Audio.Mute;
    return 0;
}

/* Starts at 40 %, asks for a level and compares what is shown with what is expected */
static void
TestApply(int Muted, int Asked, int RejectPercent, int RejectMute, int RejectRead, int Percent, int Mute)
{
    static const QUICK_SOUND_TARGET Target = { &Audio, SetAudioPercent, SetAudioMute, ReadAudio };
    int ShownPercent = 40, ShownMute = Muted, Failed = RejectPercent || (RejectMute && Muted && Asked > 0);

    Audio.Percent = 40;
    Audio.Mute = Muted;
    Audio.RejectPercent = RejectPercent;
    Audio.RejectMute = RejectMute;
    Audio.RejectRead = RejectRead;
    Audio.Reads = 0;
    CHECK_EQ(QuickSoundApply(&Target, Asked, &ShownPercent, &ShownMute), !Failed);
    CHECK_EQ(ShownPercent, Percent);
    CHECK_EQ(ShownMute, Mute);
    CHECK_EQ(Audio.Reads, Failed);
    CHECK_EQ(ShownPercent, Audio.Percent);
    CHECK_EQ(ShownMute, Audio.Mute);
}

int
main(void)
{
    static const int Items[] = { 3, 10, 7 };
    int Top, Index, Broken = 0;

    CHECK_EQ(Fit(1000, 0, 0).Height, 88);
    CHECK_EQ(Fit(1000, 1, 0).Outputs, 0);
    CHECK_EQ(Fit(1000, 2, 0).Outputs, 2);
    CHECK_EQ(Fit(1000, 2, 0).Height, 180);
    CHECK_EQ(Fit(1000, 9, 8).Outputs, 3);
    CHECK_EQ(Fit(1000, 9, 8).Apps, 4);
    CHECK_EQ(Fit(1000, 9, 8).Height, 88 + 92 + 28 + 4 * 44);
    CHECK_EQ(Fit(296, 2, 8).Apps, 2);
    CHECK_EQ(Fit(295, 2, 8).Apps, 1);
    CHECK_EQ(Fit(179, 2, 1).Outputs, 0);
    CHECK_EQ(Fit(179, 2, 1).Apps, 1);
    CHECK_EQ(Fit(20, 2, 8).Height, 88);

    CHECK_EQ(QuickSoundTop(5, 8, 4), 4);
    CHECK_EQ(QuickSoundTop(-1, 8, 4), 0);
    CHECK_EQ(QuickSoundTop(2, 1, 4), 0);
    CHECK_EQ(QuickSoundReveal(0, 5, 8, 4), 2);
    CHECK_EQ(QuickSoundReveal(4, 1, 8, 4), 1);
    CHECK_EQ(QuickSoundReveal(1, 3, 8, 4), 1);
    for (Top = 0; Top <= 4; Top++)
    {
        for (Index = 0; Index < 8; Index++)
        {
            int Result = QuickSoundReveal(Top, Index, 8, 4);

            Broken += Index < Result || Index >= Result + 4;
        }
    }
    CHECK_EQ(Broken, 0);
    CHECK_EQ(QuickSoundNextPage(0, 5, 3), 2);
    CHECK_EQ(QuickSoundNextPage(2, 5, 3), 0);
    CHECK_EQ(QuickSoundNextPage(0, 9, 3), 3);

    CHECK_EQ(QuickSoundStep(99, 2), 100);
    CHECK_EQ(QuickSoundStep(1, -2), 0);
    CHECK_EQ(QuickSoundStep(50, 2), 52);

    CHECK_EQ(QuickSoundMove(Items, 3, -1, 1), 3);
    CHECK_EQ(QuickSoundMove(Items, 3, -1, -1), 7);
    CHECK_EQ(QuickSoundMove(Items, 3, 7, 1), 3);
    CHECK_EQ(QuickSoundMove(Items, 3, 3, -1), 7);
    CHECK_EQ(QuickSoundMove(Items, 0, 5, 1), 5);

    TestApply(0, 70, 0, 0, 0, 70, 0);
    TestApply(1, 70, 0, 0, 0, 70, 0);
    TestApply(1, 0, 0, 0, 0, 0, 1);
    TestApply(0, 70, 1, 0, 0, 40, 0);
    TestApply(1, 70, 1, 0, 0, 40, 1);
    TestApply(1, 70, 0, 1, 0, 70, 1);
    TestApply(0, 70, 0, 1, 0, 70, 0);
    TestApply(1, 70, 1, 1, 1, 40, 1);

    TestInvariants();
    printf("%u checks, %u failures\n", Checks, Failures);
    return Failures != 0;
}
