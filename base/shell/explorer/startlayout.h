/*
 * PROJECT:     LiberNT Explorer
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Where the Start panel and its items are, and which item a key moves to
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#pragma once

#define START_PANEL_GAP 12
#define START_PANEL_WIDTH 834
#define START_PANEL_HEIGHT 866
#define START_PANEL_SIDE 33
#define START_PANEL_INDENT 64
#define START_HEADER_HEIGHT 66
#define START_FOOTER_HEIGHT 64
#define START_CELL_WIDTH 96
#define START_CELL_HEIGHT 84
#define START_PIN_COLUMNS 8
#define START_PIN_ROWS 2
#define START_RECENT_COLUMNS 2
#define START_RECENT_HEIGHT 56
#define START_HEADING_HEIGHT 32
#define START_ROW_HEIGHT 44
#define START_SECTION_GAP 12
#define START_LETTER_SIZE 48
#define START_LETTER_COLUMNS 7
#define START_RESULT_WIDTH 344
#define START_MAX_ACTIONS 5
#define START_NO_ITEM (-1)

typedef enum _START_ALIGNMENT
{
    StartAlignLeft,
    StartAlignCenter,
    StartAlignRight
} START_ALIGNMENT;

typedef enum _START_SECTION
{
    StartSectionPinned,
    StartSectionRecent,
    StartSectionAll,
    StartSectionResults,
    StartSectionActions,
    StartSectionLetters,
    StartSectionUser,
    StartSectionPower
} START_SECTION;

typedef enum _START_KIND
{
    StartKindHeading,
    StartKindToggle,
    StartKindPin,
    StartKindRecent,
    StartKindLetter,
    StartKindApp,
    StartKindResult,
    StartKindAction,
    StartKindIndex,
    StartKindUser,
    StartKindPower
} START_KIND;

typedef enum _START_MOVE
{
    StartMoveLeft,
    StartMoveRight,
    StartMoveUp,
    StartMoveDown,
    StartMoveFirst,
    StartMoveLast,
    StartMovePageUp,
    StartMovePageDown
} START_MOVE;

/* The rectangle of an item that is not Fixed is relative to the top of the scrolled content */
typedef struct _START_ITEM
{
    RECT Rect;
    START_SECTION Section;
    START_KIND Kind;
    BOOL Fixed;
    BOOL Disabled;
    UINT Index;
} START_ITEM;

typedef struct _START_GROUP
{
    WCHAR Letter;
    UINT First;
    UINT Count;
} START_GROUP;

typedef struct _START_METRICS
{
    INT Dpi;
    LONG Width;
    LONG Height;
    INT Columns;
} START_METRICS;

typedef struct _START_LAYOUT
{
    START_ITEM *Items;
    UINT Count;
    UINT Capacity;
    LONG ContentHeight;
} START_LAYOUT;

static inline LONG
StartScale(INT Dpi, LONG Value)
{
    return (Value * Dpi + 48) / 96;
}

static inline LONG
StartClamp(LONG Value, LONG Low, LONG High)
{
    return Value > High ? (High < Low ? Low : High) : Value < Low ? Low : Value;
}

static inline VOID
StartMeasure(const RECT *Work, INT Dpi, INT Columns, START_METRICS *Metrics)
{
    LONG Gap = 2 * StartScale(Dpi, START_PANEL_GAP), Fit;

    Metrics->Dpi = Dpi;
    Metrics->Width = StartClamp(StartScale(Dpi, START_PANEL_WIDTH), 1, Work->right - Work->left - Gap);
    Metrics->Height = StartClamp(StartScale(Dpi, START_PANEL_HEIGHT), 1, Work->bottom - Work->top - Gap);
    Fit = ((Metrics->Width + 1) * 96 / Dpi - 2 * START_PANEL_SIDE) / START_CELL_WIDTH;
    Metrics->Columns = (INT)StartClamp(Columns, 1, Fit);
}

/* An auto-hidden taskbar lies outside the monitor until Start brings it back, so its height counts and not its place */
static inline VOID
StartPlace(const START_METRICS *Metrics, const RECT *Monitor, const RECT *Work, const RECT *Taskbar, const RECT *Button,
           UINT Edge, START_ALIGNMENT Alignment, RECT *Panel)
{
    LONG Gap = StartScale(Metrics->Dpi, START_PANEL_GAP), Left, Top, High = Work->top, Low = Work->bottom;
    LONG First = Work->left, Last = Work->right;

    Left = Alignment == StartAlignCenter  ? (Taskbar->left + Taskbar->right - Metrics->Width) / 2
           : Alignment == StartAlignRight ? Taskbar->right - Gap - Metrics->Width
                                          : Taskbar->left + Gap;
    switch (Edge)
    {
        case ABE_TOP:
            High = Monitor->top + Taskbar->bottom - Taskbar->top;
            High = Taskbar->bottom > High ? Taskbar->bottom : High;
            Top = High + Gap;
            break;
        case ABE_LEFT:
            First = Monitor->left + Taskbar->right - Taskbar->left;
            First = Taskbar->right > First ? Taskbar->right : First;
            Left = First + Gap;
            Top = Button->top;
            break;
        case ABE_RIGHT:
            Last = Monitor->right - (Taskbar->right - Taskbar->left);
            Last = Taskbar->left < Last ? Taskbar->left : Last;
            Left = Last - Gap - Metrics->Width;
            Top = Button->top;
            break;
        default:
            Low = Monitor->bottom - (Taskbar->bottom - Taskbar->top);
            Low = Taskbar->top < Low ? Taskbar->top : Low;
            Top = Low - Gap - Metrics->Height;
            break;
    }
    Panel->left = StartClamp(Left, First + Gap, Last - Gap - Metrics->Width);
    Panel->top = StartClamp(Top, High + Gap, Low - Gap - Metrics->Height);
    Panel->right = Panel->left + Metrics->Width;
    Panel->bottom = Panel->top + Metrics->Height;
}

static inline VOID
StartPut(START_LAYOUT *Layout, START_SECTION Section, START_KIND Kind, UINT Index, BOOL Fixed, LONG Left, LONG Top,
         LONG Width, LONG Height)
{
    if (Layout->Count < Layout->Capacity)
    {
        START_ITEM *Item = &Layout->Items[Layout->Count];

        Item->Rect.left = Left;
        Item->Rect.top = Top;
        Item->Rect.right = Left + Width;
        Item->Rect.bottom = Top + Height;
        Item->Section = Section;
        Item->Kind = Kind;
        Item->Index = Index;
        Item->Fixed = Fixed;
        Item->Disabled = FALSE;
    }
    Layout->Count++;
}

static inline VOID
StartPutHeading(START_LAYOUT *Layout, const START_METRICS *Metrics, START_SECTION Section, LONG Left, LONG Width, LONG Top)
{
    StartPut(Layout, Section, StartKindHeading, 0, FALSE, Left, Top, Width, StartScale(Metrics->Dpi, START_HEADING_HEIGHT));
}

static inline VOID
StartLayoutFooter(START_LAYOUT *Layout, const START_METRICS *Metrics)
{
    LONG Button = StartScale(Metrics->Dpi, 40), Side = StartScale(Metrics->Dpi, START_PANEL_INDENT - 8);
    LONG Top = Metrics->Height - (StartScale(Metrics->Dpi, START_FOOTER_HEIGHT) + Button) / 2;
    LONG Width = StartClamp(StartScale(Metrics->Dpi, 240), Button, Metrics->Width - 2 * Side - 2 * Button);

    StartPut(Layout, StartSectionUser, StartKindUser, 0, TRUE, Side, Top, Width, Button);
    StartPut(Layout, StartSectionPower, StartKindPower, 0, TRUE, Metrics->Width - Side - Button, Top, Button, Button);
}

/* Empty sections leave no heading and no gap. Pins past Rows wait behind the toggle unless Expanded */
static inline VOID
StartLayoutHome(START_LAYOUT *Layout, const START_METRICS *Metrics, UINT Pins, UINT Rows, BOOL Expanded, UINT Recent,
                const START_GROUP *Groups, UINT GroupCount)
{
    LONG Indent = StartScale(Metrics->Dpi, START_PANEL_INDENT), Side = StartScale(Metrics->Dpi, START_PANEL_SIDE);
    LONG Heading = StartScale(Metrics->Dpi, START_HEADING_HEIGHT), Gap = StartScale(Metrics->Dpi, START_SECTION_GAP);
    LONG CellWidth = StartScale(Metrics->Dpi, START_CELL_WIDTH), CellHeight = StartScale(Metrics->Dpi, START_CELL_HEIGHT);
    LONG Row = StartScale(Metrics->Dpi, START_ROW_HEIGHT), RecentRow = StartScale(Metrics->Dpi, START_RECENT_HEIGHT);
    LONG Outer = Metrics->Width - 2 * Indent, Inner = Metrics->Width - 2 * Side, Top = StartScale(Metrics->Dpi, 22);
    LONG RecentWidth = Inner / START_RECENT_COLUMNS;
    UINT Shown = Expanded || Pins <= Rows * Metrics->Columns ? Pins : Rows * Metrics->Columns, i, j;

    if (Pins)
    {
        StartPutHeading(Layout, Metrics, StartSectionPinned, Indent, Outer, Top);
        if (Pins > Rows * Metrics->Columns)
        {
            LONG Width = StartScale(Metrics->Dpi, 112);

            StartPut(Layout, StartSectionPinned, StartKindToggle, Expanded != FALSE, FALSE, Metrics->Width - Indent - Width,
                     Top + StartScale(Metrics->Dpi, 2), Width, Heading - StartScale(Metrics->Dpi, 4));
        }
        Top += Heading + StartScale(Metrics->Dpi, 8);
        for (i = 0; i < Shown; i++)
            StartPut(Layout, StartSectionPinned, StartKindPin, i, FALSE, Side + (LONG)(i % Metrics->Columns) * CellWidth,
                     Top + (LONG)(i / Metrics->Columns) * CellHeight, CellWidth, CellHeight);
        Top += (LONG)((Shown + Metrics->Columns - 1) / Metrics->Columns) * CellHeight + Gap;
    }
    if (Recent)
    {
        StartPutHeading(Layout, Metrics, StartSectionRecent, Indent, Outer, Top);
        Top += Heading + StartScale(Metrics->Dpi, 8);
        for (i = 0; i < Recent; i++)
            StartPut(Layout, StartSectionRecent, StartKindRecent, i, FALSE,
                     Side + (LONG)(i % START_RECENT_COLUMNS) * RecentWidth, Top + (LONG)(i / START_RECENT_COLUMNS) * RecentRow,
                     RecentWidth, RecentRow);
        Top += (LONG)((Recent + START_RECENT_COLUMNS - 1) / START_RECENT_COLUMNS) * RecentRow + Gap;
    }
    if (GroupCount)
    {
        StartPutHeading(Layout, Metrics, StartSectionAll, Indent, Outer, Top);
        Top += Heading + StartScale(Metrics->Dpi, 8);
        for (i = 0; i < GroupCount; i++)
        {
            StartPut(Layout, StartSectionAll, StartKindLetter, i, FALSE, Side + StartScale(Metrics->Dpi, 16), Top, Row, Row);
            Top += Row;
            for (j = 0; j < Groups[i].Count; j++, Top += Row)
                StartPut(Layout, StartSectionAll, StartKindApp, Groups[i].First + j, FALSE, Side, Top, Inner, Row);
        }
    }
    Layout->ContentHeight = Top + StartScale(Metrics->Dpi, 16);
}

static inline VOID
StartLayoutLetters(START_LAYOUT *Layout, const START_METRICS *Metrics, const START_GROUP *Letters, UINT Count)
{
    LONG Size = StartScale(Metrics->Dpi, START_LETTER_SIZE), Step = Size + StartScale(Metrics->Dpi, 4);
    LONG Rows = (LONG)(Count + START_LETTER_COLUMNS - 1) / START_LETTER_COLUMNS, Left, Top;
    LONG Space = Metrics->Height - StartScale(Metrics->Dpi, START_HEADER_HEIGHT + START_FOOTER_HEIGHT);
    UINT i;

    Left = (Metrics->Width - START_LETTER_COLUMNS * Step) / 2;
    Top = StartClamp((Space - Rows * Step) / 2, StartScale(Metrics->Dpi, 8), Space);
    for (i = 0; i < Count; i++)
    {
        StartPut(Layout, StartSectionLetters, StartKindIndex, i, FALSE, Left + (LONG)(i % START_LETTER_COLUMNS) * Step,
                 Top + (LONG)(i / START_LETTER_COLUMNS) * Step, Size, Size);
        if (Layout->Count <= Layout->Capacity)
            Layout->Items[Layout->Count - 1].Disabled = !Letters[i].Count;
    }
    Layout->ContentHeight = Top + Rows * Step + StartScale(Metrics->Dpi, 8);
}

/* The card beside the results. Where all actions do not fit below the large icon, a small one shares a line with the name */
typedef struct _START_PANE
{
    RECT Card;
    BOOL Compact;
    LONG Actions;
    LONG Row;
} START_PANE;

static inline VOID
StartLayoutPane(const START_METRICS *Metrics, START_PANE *Pane)
{
    LONG Side = StartScale(Metrics->Dpi, START_PANEL_SIDE), Room;
    LONG Width = StartClamp(StartScale(Metrics->Dpi, START_RESULT_WIDTH), 1, (Metrics->Width - 2 * Side) / 2);

    Pane->Card.left = Side + Width + StartScale(Metrics->Dpi, 16);
    Pane->Card.top = StartScale(Metrics->Dpi, START_HEADER_HEIGHT + 8);
    Pane->Card.right = Metrics->Width - Side;
    Pane->Card.bottom = Metrics->Height - StartScale(Metrics->Dpi, 24);
    Pane->Row = StartScale(Metrics->Dpi, 36);
    Pane->Actions = StartScale(Metrics->Dpi, START_HEADER_HEIGHT + 188);
    Room = Pane->Card.bottom - StartScale(Metrics->Dpi, 4);
    Pane->Compact = Pane->Actions + START_MAX_ACTIONS * Pane->Row > Room;
    if (Pane->Compact)
    {
        Pane->Actions = Pane->Card.top + StartScale(Metrics->Dpi, 48);
        Pane->Row = StartClamp((Room - Pane->Actions) / START_MAX_ACTIONS, 1, Pane->Row);
    }
}

/* The best match is a taller row under its own heading, and the actions stay beside the scrolled results */
static inline VOID
StartLayoutResults(START_LAYOUT *Layout, const START_METRICS *Metrics, UINT Results, UINT Actions)
{
    LONG Side = StartScale(Metrics->Dpi, START_PANEL_SIDE), Heading = StartScale(Metrics->Dpi, START_HEADING_HEIGHT);
    LONG Row = StartScale(Metrics->Dpi, START_ROW_HEIGHT), Best = StartScale(Metrics->Dpi, 72);
    LONG Width = StartClamp(StartScale(Metrics->Dpi, START_RESULT_WIDTH), 1, (Metrics->Width - 2 * Side) / 2);
    LONG Top = StartScale(Metrics->Dpi, 8), i;
    START_PANE Pane;

    if (Results)
    {
        StartPutHeading(Layout, Metrics, StartSectionResults, Side, Width, Top);
        Top += Heading;
        StartPut(Layout, StartSectionResults, StartKindResult, 0, FALSE, Side, Top, Width, Best);
        Top += Best + StartScale(Metrics->Dpi, 8);
    }
    if (Results > 1)
    {
        StartPutHeading(Layout, Metrics, StartSectionResults, Side, Width, Top);
        if (Layout->Count <= Layout->Capacity)
            Layout->Items[Layout->Count - 1].Index = 1;
        Top += Heading;
        for (i = 1; i < (LONG)Results; i++, Top += Row)
            StartPut(Layout, StartSectionResults, StartKindResult, (UINT)i, FALSE, Side, Top, Width, Row);
    }
    Layout->ContentHeight = Top + StartScale(Metrics->Dpi, 16);
    StartLayoutPane(Metrics, &Pane);
    for (i = 0; i < (LONG)Actions; i++)
        StartPut(Layout, StartSectionActions, StartKindAction, (UINT)i, TRUE, Pane.Card.left + StartScale(Metrics->Dpi, 8),
                 Pane.Actions + i * Pane.Row, Pane.Card.right - Pane.Card.left - StartScale(Metrics->Dpi, 16), Pane.Row);
}

static inline BOOL
StartCanFocus(const START_ITEM *Item)
{
    return Item->Kind != StartKindHeading && !Item->Disabled;
}

static inline INT
StartNearest(const START_ITEM *Items, UINT Count, START_SECTION Section, LONG Row, LONG Center)
{
    LONG Best = 0;
    INT Found = START_NO_ITEM;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        LONG Distance = Items[i].Rect.left + Items[i].Rect.right - Center;

        if (Items[i].Section != Section || Items[i].Rect.top != Row || !StartCanFocus(&Items[i]))
            continue;
        Distance = Distance < 0 ? -Distance : Distance;
        if (Found == START_NO_ITEM || Distance < Best)
        {
            Found = (INT)i;
            Best = Distance;
        }
    }
    return Found;
}

static inline INT
StartEdgeItem(const START_ITEM *Items, UINT Count, START_SECTION Section, BOOL Last)
{
    INT Found = START_NO_ITEM;
    UINT i;

    for (i = 0; i < Count && (Last || Found == START_NO_ITEM); i++)
    {
        if (Items[i].Section == Section && StartCanFocus(&Items[i]))
            Found = (INT)i;
    }
    return Found;
}

/* The section before or after the one of Current that has something to focus, START_NO_ITEM for the search field */
static inline INT
StartNextSection(const START_ITEM *Items, UINT Count, INT Current, BOOL Back)
{
    INT Step = Back ? -1 : 1, i = Current == START_NO_ITEM ? (Back ? (INT)Count - 1 : 0) : Current + Step;

    for (; i >= 0 && i < (INT)Count; i += Step)
    {
        if ((Current == START_NO_ITEM || Items[i].Section != Items[Current].Section) && StartCanFocus(&Items[i]))
            return i;
    }
    return START_NO_ITEM;
}

static inline INT
StartTab(const START_ITEM *Items, UINT Count, INT Current, BOOL Back)
{
    INT Next = StartNextSection(Items, Count, Current, Back);

    return Next == START_NO_ITEM ? Next : StartEdgeItem(Items, Count, Items[Next].Section, FALSE);
}

static inline INT
StartMoveRow(const START_ITEM *Items, UINT Count, INT Current, BOOL Up)
{
    const RECT *From = &Items[Current].Rect;
    LONG Center = From->left + From->right, Row = 0;
    BOOL Found = FALSE;
    INT Next;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        const RECT *To = &Items[i].Rect;

        if (Items[i].Section != Items[Current].Section || !StartCanFocus(&Items[i]) ||
            (Up ? To->bottom > From->top : To->top < From->bottom))
            continue;
        if (!Found || (Up ? To->top > Row : To->top < Row))
            Row = To->top;
        Found = TRUE;
    }
    if (Found)
        return StartNearest(Items, Count, Items[Current].Section, Row, Center);
    if (Items[Current].Section == StartSectionActions || Items[Current].Section == StartSectionPower ||
        (!Up && (Items[Current].Section == StartSectionResults || Items[Current].Section == StartSectionUser)))
    {
        if (!Up || Items[Current].Section == StartSectionActions)
            return Current;
        Current = StartEdgeItem(Items, Count, StartSectionUser, FALSE);
        if (Current == START_NO_ITEM)
            return Current;
    }
    Next = StartNextSection(Items, Count, Current, Up);
    return Next == START_NO_ITEM ? Next : StartNearest(Items, Count, Items[Next].Section, Items[Next].Rect.top, Center);
}

static inline INT
StartMovePage(const START_ITEM *Items, UINT Count, INT Current, LONG Distance)
{
    LONG Target = Items[Current].Rect.top + Distance, Best = 0;
    INT Found = Current;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        LONG Away = Items[i].Rect.top - Target, Moved = Items[i].Rect.top - Items[Current].Rect.top;

        if ((Distance < 0 ? Moved >= 0 : Moved <= 0) || Items[i].Fixed != Items[Current].Fixed || Items[i].Section == StartSectionActions || !StartCanFocus(&Items[i]))
            continue;
        Away = Away < 0 ? -Away : Away;
        if (Found == Current || Away < Best)
        {
            Found = (INT)i;
            Best = Away;
        }
    }
    return Found;
}

/* The item a key moves to from Current, START_NO_ITEM for the search field */
static inline INT
StartMove(const START_ITEM *Items, UINT Count, INT Current, START_MOVE Move, LONG Page)
{
    const START_ITEM *From;
    INT Next = Current;

    if (Current == START_NO_ITEM)
        return Move == StartMoveDown ? StartTab(Items, Count, Current, FALSE) : Current;
    From = &Items[Current];
    switch (Move)
    {
        case StartMoveUp:
        case StartMoveDown:
            return StartMoveRow(Items, Count, Current, Move == StartMoveUp);
        case StartMoveFirst:
        case StartMoveLast:
            return StartEdgeItem(Items, Count, From->Section, Move == StartMoveLast);
        case StartMovePageUp:
        case StartMovePageDown:
            return StartMovePage(Items, Count, Current, Move == StartMovePageUp ? -Page : Page);
        case StartMoveRight:
            if (From->Section == StartSectionResults)
                Next = StartEdgeItem(Items, Count, StartSectionActions, FALSE);
            else if (From->Section == StartSectionUser)
                Next = StartEdgeItem(Items, Count, StartSectionPower, FALSE);
            break;
        case StartMoveLeft:
            if (From->Section == StartSectionPower)
                Next = StartEdgeItem(Items, Count, StartSectionUser, FALSE);
            break;
    }
    if (From->Section == StartSectionPinned || From->Section == StartSectionRecent || From->Section == StartSectionLetters)
    {
        INT Step = Move == StartMoveLeft ? -1 : 1, i;

        for (i = Current + Step; i >= 0 && i < (INT)Count && Items[i].Section == From->Section; i += Step)
        {
            if (StartCanFocus(&Items[i]))
                return i;
        }
    }
    return Next == START_NO_ITEM ? Current : Next;
}

static inline INT
StartHitTest(const START_ITEM *Items, UINT Count, const RECT *Viewport, LONG Scroll, POINT Point)
{
    BOOL Inside = Point.x >= Viewport->left && Point.x < Viewport->right && Point.y >= Viewport->top && Point.y < Viewport->bottom;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        LONG y = Items[i].Fixed ? Point.y : Point.y - Viewport->top + Scroll;

        if ((Items[i].Fixed || Inside) && StartCanFocus(&Items[i]) && Point.x >= Items[i].Rect.left &&
            Point.x < Items[i].Rect.right && y >= Items[i].Rect.top && y < Items[i].Rect.bottom)
            return (INT)i;
    }
    return START_NO_ITEM;
}

/* The scroll position nearest to Scroll that shows Item whole */
static inline LONG
StartReveal(const START_ITEM *Item, LONG Scroll, LONG Page, LONG ContentHeight, LONG Margin)
{
    if (!Item->Fixed)
    {
        if (Item->Rect.bottom + Margin > Scroll + Page)
            Scroll = Item->Rect.bottom + Margin - Page;
        if (Item->Rect.top - Margin < Scroll)
            Scroll = Item->Rect.top - Margin;
    }
    return StartClamp(Scroll, 0, ContentHeight - Page);
}

/* The place a dragged pin takes: before the pin whose left half is under the pointer, after it otherwise */
static inline INT
StartDropIndex(const START_ITEM *Items, UINT Count, LONG x, LONG y)
{
    INT Place = START_NO_ITEM;
    UINT i;

    for (i = 0; i < Count; i++)
    {
        const RECT *Rect = &Items[i].Rect;

        if (Items[i].Kind != StartKindPin || y < Rect->top)
            continue;
        if (y < Rect->bottom && x < (Rect->left + Rect->right) / 2)
            return (INT)Items[i].Index;
        Place = (INT)Items[i].Index + 1;
    }
    return Place;
}

typedef enum _START_AGE
{
    StartAgeNow,
    StartAgeMinutes,
    StartAgeHours,
    StartAgeYesterday,
    StartAgeDate
} START_AGE;

/* How long ago Then was. Both are local times in the 100 nanosecond units of a FILETIME */
static inline START_AGE
StartAge(ULONGLONG Now, ULONGLONG Then, UINT *Count)
{
    const ULONGLONG Minute = 600000000ULL, Day = 1440 * Minute;
    ULONGLONG Minutes = Now > Then ? (Now - Then) / Minute : 0;

    *Count = (UINT)(Minutes < 60 ? Minutes : Minutes / 60);
    if (Then > Now + Day || Now / Day > Then / Day + 1)
        return StartAgeDate;
    if (Minutes < 60)
        return Minutes ? StartAgeMinutes : StartAgeNow;
    return Now / Day == Then / Day ? StartAgeHours : StartAgeYesterday;
}
