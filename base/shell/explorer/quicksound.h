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
