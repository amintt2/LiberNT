/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Place the Start button, the search box and the task buttons on the taskbar
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

typedef struct _TASKBAR_GROUP
{
    int StartWidth;
    int SearchWidth;
    int SearchIconWidth;
    int TasksWidth;
    int CellWidth;
} TASKBAR_GROUP;

typedef struct _TASKBAR_PLACES
{
    int StartLeft;
    int SearchLeft;
    int SearchWidth;
    int TasksLeft;
    int TasksWidth;
} TASKBAR_PLACES;

static inline void
TaskbarPlaceGroup(const TASKBAR_GROUP *Group, int Centered, int BarWidth, int Room, TASKBAR_PLACES *Places)
{
    int Search = Group->SearchWidth, Tasks = Group->TasksWidth, Total, Left;

    if (Room < 0)
        Room = 0;
    if (Group->StartWidth + Search + Tasks > Room && Search > Group->SearchIconWidth)
        Search = Group->SearchIconWidth;
    if (Group->StartWidth + Search + (Tasks < Group->CellWidth ? Tasks : Group->CellWidth) > Room)
        Search = 0;
    if (Group->StartWidth + Search + Tasks > Room)
        Tasks = Room - Group->StartWidth - Search;
    if (Tasks < 0)
        Tasks = 0;
    Total = Group->StartWidth + Search + Tasks;
    Left = Centered ? (BarWidth - Total) / 2 : 0;
    if (Left > Room - Total)
        Left = Room - Total;
    if (Left < 0)
        Left = 0;
    Places->StartLeft = Left;
    Places->SearchLeft = Left + Group->StartWidth;
    Places->SearchWidth = Search;
    Places->TasksLeft = Places->SearchLeft + Search;
    Places->TasksWidth = Tasks;
}

static inline int
TaskbarFittingButtons(const int *Widths, int Count, int Room, int MoreWidth)
{
    int Fitting = 0, Used = 0, Total = 0, i;

    for (i = 0; i < Count; i++)
        Total += Widths[i];
    if (Total <= Room)
        return Count;
    while (Fitting < Count && Used + Widths[Fitting] + MoreWidth <= Room)
        Used += Widths[Fitting++];
    return Fitting;
}

static inline int
TaskbarLabelWidth(int Labels, int Plain, int CellWidth, int Room, int MaxWidth)
{
    int Width = Labels > 0 ? (Room - Plain * CellWidth) / Labels : 0;

    if (Width > MaxWidth)
        Width = MaxWidth;
    return Width < CellWidth ? CellWidth : Width;
}
