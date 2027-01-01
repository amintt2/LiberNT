/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Choose the sound outputs and the applications that fit in the quick settings
 * COPYRIGHT:   Copyright 2027 LiberNT
 */

#pragma once

#define QUICK_SOUND_OUTPUTS 3
#define QUICK_SOUND_APPS    4

typedef struct _QUICK_SOUND_SIZES
{
    int Master;
    int Outputs;
    int AppsTitle;
    int AppRow;
} QUICK_SOUND_SIZES;

typedef struct _QUICK_SOUND_FIT
{
    int Outputs;
    int Apps;
    int Height;
} QUICK_SOUND_FIT;

static inline void
QuickSoundFit(const QUICK_SOUND_SIZES *Sizes, int Room, int Outputs, int Apps, QUICK_SOUND_FIT *Fit)
{
    int Rows;

    Fit->Outputs = 0;
    Fit->Apps = 0;
    Fit->Height = Sizes->Master;
    if (Outputs > 1 && Fit->Height + Sizes->Outputs <= Room)
    {
        Fit->Outputs = Outputs < QUICK_SOUND_OUTPUTS ? Outputs : QUICK_SOUND_OUTPUTS;
        Fit->Height += Sizes->Outputs;
    }
    Rows = (Room - Fit->Height - Sizes->AppsTitle) / Sizes->AppRow;
    if (Rows > Apps)
        Rows = Apps;
    if (Rows > QUICK_SOUND_APPS)
        Rows = QUICK_SOUND_APPS;
    if (Rows <= 0)
        return;
    Fit->Apps = Rows;
    Fit->Height += Sizes->AppsTitle + Rows * Sizes->AppRow;
}

static inline int
QuickSoundTop(int Top, int Count, int Visible)
{
    if (Top > Count - Visible)
        Top = Count - Visible;
    return Top < 0 ? 0 : Top;
}

static inline int
QuickSoundReveal(int Top, int Index, int Count, int Visible)
{
    if (Index < Top)
        Top = Index;
    else if (Index >= Top + Visible)
        Top = Index - Visible + 1;
    return QuickSoundTop(Top, Count, Visible);
}

static inline int
QuickSoundNextPage(int Top, int Count, int Visible)
{
    if (Top + Visible >= Count)
        return 0;
    return QuickSoundTop(Top + Visible, Count, Visible);
}

static inline int
QuickSoundStep(int Percent, int Step)
{
    Percent += Step;
    return Percent < 0 ? 0 : Percent > 100 ? 100 : Percent;
}

typedef struct _QUICK_SOUND_TARGET
{
    void *Context;
    long (*SetPercent)(void *Context, int Percent);
    long (*SetMute)(void *Context, int Mute);
    long (*Read)(void *Context, int *Percent, int *Mute);
} QUICK_SOUND_TARGET;

/* The sliders show what the sound system took, not what was asked for */
static inline int
QuickSoundApply(const QUICK_SOUND_TARGET *Target, int Percent, int *ShownPercent, int *ShownMute)
{
    long Result = Target->SetPercent(Target->Context, Percent);
    int ActualPercent, ActualMute;

    if (Result >= 0)
    {
        *ShownPercent = Percent;
        if (!*ShownMute || Percent <= 0)
            return 1;
        Result = Target->SetMute(Target->Context, 0);
        if (Result >= 0)
        {
            *ShownMute = 0;
            return 1;
        }
    }
    if (Target->Read(Target->Context, &ActualPercent, &ActualMute) >= 0)
    {
        *ShownPercent = ActualPercent;
        *ShownMute = ActualMute;
    }
    return 0;
}

static inline int
QuickSoundMove(const int *Items, int Count, int Current, int Step)
{
    int i;

    if (Count <= 0)
        return Current;
    for (i = 0; i < Count; i++)
    {
        if (Items[i] == Current)
            return Items[(i + Step + Count) % Count];
    }
    return Step < 0 ? Items[Count - 1] : Items[0];
}
