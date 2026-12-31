/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Verify where the Start panel lies, what its sections hold and which item each key moves to
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int BOOL, INT;
typedef int32_t LONG;
typedef uint64_t ULONGLONG;
typedef uint32_t UINT;
typedef uint16_t WCHAR;
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG x, y; } POINT;
#define VOID void
#define TRUE 1
#define FALSE 0
#define ABE_LEFT 0
#define ABE_TOP 1
#define ABE_RIGHT 2
#define ABE_BOTTOM 3

#include "base/shell/explorer/startlayout.h"

static int Failures, Checks;

#define CHECK(Condition, ...) \
    do { Checks++; if (!(Condition)) { Failures++; fprintf(stderr, "FAIL %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

static START_ITEM Items[512];

static BOOL
Inside(const RECT *Inner, const RECT *Outer)
{
    return Inner->left >= Outer->left && Inner->top >= Outer->top && Inner->right <= Outer->right && Inner->bottom <= Outer->bottom;
}

static void
TestPlacement(void)
{
    static const struct { LONG Width, Height; INT Dpi; } Screens[] = {
        { 1920, 1080, 96 }, { 1920, 1080, 144 }, { 1024, 768, 96 }, { 1024, 768, 144 }, { 2560, 1440, 120 }, { 800, 600, 96 },
    };
    unsigned i;

    for (i = 0; i < sizeof(Screens) / sizeof(Screens[0]); i++)
    {
        LONG W = Screens[i].Width, H = Screens[i].Height, Bar = StartScale(Screens[i].Dpi, 48), Gap = StartScale(Screens[i].Dpi, 12);
        RECT Monitor = { W, 100, 2 * W, 100 + H }, Work = Monitor, Taskbar = Monitor, Button, Panel, Hidden;
        START_METRICS Metrics;

        Work.bottom -= Bar;
        Taskbar.top = Work.bottom;
        Button = Taskbar;
        Button.right = Button.left + Bar;
        StartMeasure(&Work, Screens[i].Dpi, 8, &Metrics);
        CHECK(Metrics.Width <= W - 2 * Gap && Metrics.Height <= H - Bar - 2 * Gap, "%d@%d: the panel is larger than the work area", W, Screens[i].Dpi);
        CHECK(Metrics.Columns >= 1 && Metrics.Columns <= 8, "%d@%d: %d columns", W, Screens[i].Dpi, Metrics.Columns);
        StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_BOTTOM, StartAlignCenter, &Panel);
        CHECK(Panel.bottom == Taskbar.top - Gap, "%d@%d: the gap is %d", W, Screens[i].Dpi, Taskbar.top - Panel.bottom);
        CHECK(Panel.left - Monitor.left - (Monitor.right - Panel.right) <= 1 && Panel.left - Monitor.left - (Monitor.right - Panel.right) >= -1,
              "%d@%d: the panel is not centred", W, Screens[i].Dpi);
        CHECK(Inside(&Panel, &Work), "%d@%d: the panel leaves the work area", W, Screens[i].Dpi);
        StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_BOTTOM, StartAlignLeft, &Panel);
        CHECK(Panel.left == Monitor.left + Gap && Panel.bottom == Taskbar.top - Gap, "%d@%d: left alignment is at %d", W, Screens[i].Dpi, Panel.left);
        StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_BOTTOM, StartAlignRight, &Panel);
        CHECK(Panel.right == Monitor.right - Gap, "%d@%d: right alignment ends at %d", W, Screens[i].Dpi, Panel.right);
        Hidden = Taskbar;
        Hidden.top += Bar - 2;
        Hidden.bottom += Bar - 2;
        StartPlace(&Metrics, &Monitor, &Monitor, &Hidden, &Button, ABE_BOTTOM, StartAlignCenter, &Panel);
        CHECK(Panel.bottom == Taskbar.top - Gap, "%d@%d: a hidden taskbar covers the panel", W, Screens[i].Dpi);
    }
}

static void
TestEdges(void)
{
    RECT Monitor = { 0, 0, 1920, 1080 }, Work = Monitor, Taskbar = Monitor, Button = { 0, 0, 48, 48 }, Panel;
    START_METRICS Metrics;

    Work.top = Taskbar.bottom = 48;
    StartMeasure(&Work, 96, 8, &Metrics);
    CHECK(Metrics.Width == 834 && Metrics.Height == 866 && Metrics.Columns == 8, "the full size is %dx%d", Metrics.Width, Metrics.Height);
    StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_TOP, StartAlignCenter, &Panel);
    CHECK(Panel.top == 60 && Panel.left == 543, "below a top taskbar the panel is at %d,%d", Panel.left, Panel.top);
    Work = Taskbar = Monitor;
    Work.left = Taskbar.right = 48;
    StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_LEFT, StartAlignCenter, &Panel);
    CHECK(Panel.left == 60 && Panel.top == 12, "beside a left taskbar the panel is at %d,%d", Panel.left, Panel.top);
    Work = Taskbar = Monitor;
    Work.right = Taskbar.left = 1872;
    StartPlace(&Metrics, &Monitor, &Work, &Taskbar, &Button, ABE_RIGHT, StartAlignCenter, &Panel);
    CHECK(Panel.right == 1860, "beside a right taskbar the panel ends at %d", Panel.right);
}

static UINT
Home(const START_METRICS *Metrics, UINT Pins, BOOL Expanded, UINT Recent, UINT Apps, START_LAYOUT *Layout)
{
    static START_GROUP Groups[2];

    Groups[0].First = 0;
    Groups[0].Count = Apps / 2;
    Groups[1].First = Apps / 2;
    Groups[1].Count = Apps - Apps / 2;
    memset(Layout, 0, sizeof(*Layout));
    Layout->Items = Items;
    Layout->Capacity = 512;
    StartLayoutHome(Layout, Metrics, Pins, 2, Expanded, Recent, Groups, Apps ? 2 : 0);
    StartLayoutFooter(Layout, Metrics);
    return Layout->Count;
}

static UINT
CountKind(const START_LAYOUT *Layout, START_SECTION Section, START_KIND Kind)
{
    UINT i, Count = 0;

    for (i = 0; i < Layout->Count; i++)
        Count += Layout->Items[i].Section == Section && Layout->Items[i].Kind == Kind;
    return Count;
}

static void
TestSections(void)
{
    static const INT Dpis[] = { 96, 120, 144, 192 };
    unsigned d;

    for (d = 0; d < 4; d++)
    {
        RECT Work = { 0, 0, 3840, 2000 };
        START_METRICS Metrics;
        START_LAYOUT Layout, Short;
        LONG Without, i, j;

        StartMeasure(&Work, Dpis[d], 8, &Metrics);
        Home(&Metrics, 5, FALSE, 3, 7, &Layout);
        CHECK(CountKind(&Layout, StartSectionPinned, StartKindPin) == 5 && CountKind(&Layout, StartSectionRecent, StartKindRecent) == 3 &&
                  CountKind(&Layout, StartSectionAll, StartKindApp) == 7 && CountKind(&Layout, StartSectionAll, StartKindLetter) == 2,
              "%d: the sections do not hold what they were given", Dpis[d]);
        CHECK(CountKind(&Layout, StartSectionPinned, StartKindToggle) == 0, "%d: a toggle without hidden pins", Dpis[d]);
        for (i = 0; i < (LONG)Layout.Count; i++)
        {
            for (j = i + 1; j < (LONG)Layout.Count; j++)
            {
                const RECT *a = &Items[i].Rect, *b = &Items[j].Rect;

                if (Items[i].Fixed == Items[j].Fixed && StartCanFocus(&Items[i]) && StartCanFocus(&Items[j]) && a->left < b->right &&
                    b->left < a->right && a->top < b->bottom && b->top < a->bottom)
                    CHECK(FALSE, "%d: items %d and %d overlap", Dpis[d], i, j);
            }
            CHECK(Items[i].Rect.left >= 0 && Items[i].Rect.right <= Metrics.Width && (Items[i].Fixed || Items[i].Rect.bottom <= Layout.ContentHeight),
                  "%d: item %d leaves the panel", Dpis[d], i);
        }
        Without = Layout.ContentHeight;
        Home(&Metrics, 5, FALSE, 0, 7, &Short);
        CHECK(CountKind(&Short, StartSectionRecent, StartKindHeading) == 0 && Short.ContentHeight < Without, "%d: an empty Recent section takes room", Dpis[d]);
        Home(&Metrics, 0, FALSE, 0, 7, &Short);
        CHECK(CountKind(&Short, StartSectionPinned, StartKindHeading) == 0, "%d: an empty Pinned section has a heading", Dpis[d]);
        Home(&Metrics, 20, FALSE, 0, 0, &Short);
        CHECK(CountKind(&Short, StartSectionPinned, StartKindPin) == 16 && CountKind(&Short, StartSectionPinned, StartKindToggle) == 1,
              "%d: collapsed pins show %u", Dpis[d], CountKind(&Short, StartSectionPinned, StartKindPin));
        Home(&Metrics, 20, TRUE, 0, 0, &Short);
        CHECK(CountKind(&Short, StartSectionPinned, StartKindPin) == 20, "%d: expanded pins show %u", Dpis[d], CountKind(&Short, StartSectionPinned, StartKindPin));
    }
}

static INT
Find(const START_LAYOUT *Layout, START_KIND Kind, UINT Index)
{
    UINT i;

    for (i = 0; i < Layout->Count; i++)
    {
        if (Layout->Items[i].Kind == Kind && Layout->Items[i].Index == Index)
            return (INT)i;
    }
    return -2;
}

#define MOVE(From, Move) StartMove(Items, Layout.Count, From, Move, 400)

static void
TestKeyboard(void)
{
    RECT Work = { 0, 0, 1920, 1032 };
    START_METRICS Metrics;
    START_LAYOUT Layout;
    INT Current;

    StartMeasure(&Work, 96, 8, &Metrics);
    Home(&Metrics, 10, FALSE, 3, 6, &Layout);
    CHECK(MOVE(START_NO_ITEM, StartMoveDown) == Find(&Layout, StartKindPin, 0), "Down from the search field");
    CHECK(MOVE(START_NO_ITEM, StartMoveUp) == START_NO_ITEM, "Up from the search field");
    CHECK(MOVE(Find(&Layout, StartKindPin, 0), StartMoveUp) == START_NO_ITEM, "Up from the first pins");
    CHECK(MOVE(Find(&Layout, StartKindPin, 0), StartMoveRight) == Find(&Layout, StartKindPin, 1), "Right from the first pin");
    CHECK(MOVE(Find(&Layout, StartKindPin, 7), StartMoveRight) == Find(&Layout, StartKindPin, 8), "Right wraps to the next row");
    CHECK(MOVE(Find(&Layout, StartKindPin, 8), StartMoveLeft) == Find(&Layout, StartKindPin, 7), "Left wraps to the previous row");
    CHECK(MOVE(Find(&Layout, StartKindPin, 0), StartMoveLeft) == Find(&Layout, StartKindPin, 0), "Left from the first pin");
    CHECK(MOVE(Find(&Layout, StartKindPin, 9), StartMoveRight) == Find(&Layout, StartKindPin, 9), "Right from the last pin");
    CHECK(MOVE(Find(&Layout, StartKindPin, 1), StartMoveDown) == Find(&Layout, StartKindPin, 9), "Down in the grid");
    CHECK(MOVE(Find(&Layout, StartKindPin, 7), StartMoveDown) == Find(&Layout, StartKindPin, 9), "Down to a shorter row");
    CHECK(MOVE(Find(&Layout, StartKindPin, 8), StartMoveDown) == Find(&Layout, StartKindRecent, 0), "Down to Recent");
    CHECK(MOVE(Find(&Layout, StartKindRecent, 0), StartMoveUp) == Find(&Layout, StartKindPin, 9), "Up to the last row of pins");
    CHECK(MOVE(Find(&Layout, StartKindRecent, 0), StartMoveDown) == Find(&Layout, StartKindRecent, 2), "Down in Recent");
    CHECK(MOVE(Find(&Layout, StartKindRecent, 2), StartMoveDown) == Find(&Layout, StartKindLetter, 0), "Down to All");
    CHECK(MOVE(Find(&Layout, StartKindLetter, 0), StartMoveDown) == Find(&Layout, StartKindApp, 0), "Down to the first app");
    CHECK(MOVE(Find(&Layout, StartKindApp, 0), StartMoveRight) == Find(&Layout, StartKindApp, 0), "Right in the list");
    CHECK(MOVE(Find(&Layout, StartKindApp, 0), StartMoveLast) == Find(&Layout, StartKindApp, 5), "End");
    CHECK(MOVE(Find(&Layout, StartKindApp, 5), StartMoveFirst) == Find(&Layout, StartKindLetter, 0), "Home");
    CHECK(MOVE(Find(&Layout, StartKindApp, 5), StartMoveDown) == Find(&Layout, StartKindUser, 0), "Down to the footer");
    CHECK(MOVE(Find(&Layout, StartKindUser, 0), StartMoveUp) == Find(&Layout, StartKindApp, 5), "Up from the user");
    CHECK(MOVE(Find(&Layout, StartKindPower, 0), StartMoveUp) == Find(&Layout, StartKindApp, 5), "Up from the power button");
    CHECK(MOVE(Find(&Layout, StartKindUser, 0), StartMoveRight) == Find(&Layout, StartKindPower, 0), "Right to the power button");
    CHECK(MOVE(Find(&Layout, StartKindPower, 0), StartMoveLeft) == Find(&Layout, StartKindUser, 0), "Left to the user");
    CHECK(MOVE(Find(&Layout, StartKindPower, 0), StartMoveDown) == Find(&Layout, StartKindPower, 0), "Down from the power button");
    Current = MOVE(Find(&Layout, StartKindPin, 0), StartMovePageDown);
    CHECK(MOVE(Find(&Layout, StartKindPin, 0), StartMovePageUp) == Find(&Layout, StartKindPin, 0), "Page Up from the first pin");
    CHECK(MOVE(Find(&Layout, StartKindPin, 9), StartMovePageUp) < Find(&Layout, StartKindPin, 8), "Page Up from the second row of pins");
    CHECK(MOVE(Find(&Layout, StartKindApp, 5), StartMovePageDown) == Find(&Layout, StartKindApp, 5), "Page Down from the last app");
    CHECK(Current > Find(&Layout, StartKindRecent, 0), "Page Down went to %d", Current);
    CHECK(MOVE(Current, StartMovePageUp) <= Find(&Layout, StartKindRecent, 0), "Page Up went to %d", MOVE(Current, StartMovePageUp));

    Current = StartTab(Items, Layout.Count, START_NO_ITEM, FALSE);
    CHECK(Current == Find(&Layout, StartKindPin, 0), "Tab to Pinned");
    Current = StartTab(Items, Layout.Count, Find(&Layout, StartKindPin, 5), FALSE);
    CHECK(Current == Find(&Layout, StartKindRecent, 0), "Tab to Recent");
    Current = StartTab(Items, Layout.Count, Current, FALSE);
    CHECK(Current == Find(&Layout, StartKindLetter, 0), "Tab to All");
    Current = StartTab(Items, Layout.Count, Current, FALSE);
    CHECK(Current == Find(&Layout, StartKindUser, 0), "Tab to the user");
    Current = StartTab(Items, Layout.Count, Current, FALSE);
    CHECK(Current == Find(&Layout, StartKindPower, 0), "Tab to the power button");
    CHECK(StartTab(Items, Layout.Count, Current, FALSE) == START_NO_ITEM, "Tab back to the search field");
    CHECK(StartTab(Items, Layout.Count, START_NO_ITEM, TRUE) == Find(&Layout, StartKindPower, 0), "Shift+Tab from the search field");
    CHECK(StartTab(Items, Layout.Count, Find(&Layout, StartKindRecent, 1), TRUE) == Find(&Layout, StartKindPin, 0), "Shift+Tab to Pinned");

    Home(&Metrics, 0, FALSE, 0, 0, &Layout);
    CHECK(MOVE(START_NO_ITEM, StartMoveDown) == Find(&Layout, StartKindUser, 0), "Down in an empty panel");
}

static void
TestResults(void)
{
    RECT Work = { 0, 0, 1920, 1032 }, View;
    START_GROUP Letters[27];
    START_METRICS Metrics;
    START_LAYOUT Layout = { Items, 0, 512, 0 };
    POINT Point;
    INT i;

    StartMeasure(&Work, 96, 8, &Metrics);
    StartLayoutResults(&Layout, &Metrics, 4, 5);
    CHECK(CountKind(&Layout, StartSectionResults, StartKindHeading) == 2, "the best match has no heading of its own");
    CHECK(MOVE(Find(&Layout, StartKindResult, 0), StartMoveDown) == Find(&Layout, StartKindResult, 1), "Down from the best match");
    CHECK(MOVE(Find(&Layout, StartKindResult, 3), StartMoveDown) == Find(&Layout, StartKindResult, 3), "Down from the last result");
    CHECK(MOVE(Find(&Layout, StartKindResult, 0), StartMoveUp) == START_NO_ITEM, "Up from the best match");
    CHECK(MOVE(Find(&Layout, StartKindResult, 2), StartMoveRight) == Find(&Layout, StartKindAction, 0), "Right to the actions");
    CHECK(MOVE(Find(&Layout, StartKindAction, 0), StartMoveUp) == Find(&Layout, StartKindAction, 0), "Up from the first action");
    CHECK(MOVE(Find(&Layout, StartKindAction, 0), StartMoveDown) == Find(&Layout, StartKindAction, 1), "Down in the actions");
    CHECK(MOVE(Find(&Layout, StartKindAction, 4), StartMoveDown) == Find(&Layout, StartKindAction, 4), "Down from the last action");
    CHECK(StartTab(Items, Layout.Count, Find(&Layout, StartKindResult, 2), FALSE) == Find(&Layout, StartKindAction, 0), "Tab to the actions");

    View.left = 0;
    View.right = Metrics.Width;
    View.top = 66;
    View.bottom = Metrics.Height;
    Point.x = Items[Find(&Layout, StartKindResult, 1)].Rect.left + 5;
    Point.y = Items[Find(&Layout, StartKindResult, 1)].Rect.top + 5 + 66 - 20;
    CHECK(StartHitTest(Items, Layout.Count, &View, 20, Point) == Find(&Layout, StartKindResult, 1), "the scrolled result is not under the pointer");
    Point.y = 10;
    CHECK(StartHitTest(Items, Layout.Count, &View, 300, Point) == START_NO_ITEM, "content under the search field was hit");

    memset(Letters, 0, sizeof(Letters));
    Letters[3].Count = Letters[20].Count = 1;
    memset(&Layout, 0, sizeof(Layout));
    StartLayoutLetters(&Layout, &Metrics, Letters, 27);
    CHECK(Layout.Count == 27, "a layout without room for items counts %u", Layout.Count);
    Layout.Items = Items;
    Layout.Capacity = 512;
    Layout.Count = 0;
    StartLayoutLetters(&Layout, &Metrics, Letters, 27);
    CHECK(StartTab(Items, Layout.Count, START_NO_ITEM, FALSE) == 3, "the index does not start at the first letter with apps");
    CHECK(MOVE(3, StartMoveRight) == 20 && MOVE(20, StartMoveLeft) == 3, "arrows stop at letters without apps");
    for (i = 0; i < 27; i++)
        CHECK(Items[i].Rect.left >= 0 && Items[i].Rect.right <= Metrics.Width && Items[i].Rect.top >= 0, "letter %d leaves the panel", i);
}

static void
TestActions(void)
{
    static const struct { LONG Width, Height; INT Dpi; } Screens[] = {
        { 1920, 1080, 96 }, { 1920, 1080, 144 }, { 1024, 768, 96 }, { 1024, 768, 144 }, { 800, 600, 96 }, { 800, 600, 120 }, { 800, 600, 144 },
    };
    unsigned i;
    INT a;

    for (i = 0; i < sizeof(Screens) / sizeof(Screens[0]); i++)
    {
        INT Dpi = Screens[i].Dpi;
        RECT Work = { 0, 0, Screens[i].Width, Screens[i].Height - StartScale(Dpi, 48) };
        START_LAYOUT Layout = { Items, 0, 512, 0 };
        START_METRICS Metrics;
        START_PANE Pane;

        StartMeasure(&Work, Dpi, 8, &Metrics);
        StartLayoutPane(&Metrics, &Pane);
        StartLayoutResults(&Layout, &Metrics, 4, START_MAX_ACTIONS);
        CHECK(Pane.Compact == (Metrics.Height < StartScale(Dpi, 462)), "%dx%d@%d: compact is %d", Screens[i].Width, Screens[i].Height, Dpi, Pane.Compact);
        for (a = 0; a < START_MAX_ACTIONS; a++)
        {
            const RECT *Rect = &Items[Find(&Layout, StartKindAction, a)].Rect;

            CHECK(Inside(Rect, &Pane.Card), "%dx%d@%d: action %d ends at %d in a panel of %d", Screens[i].Width, Screens[i].Height, Dpi, a, Rect->bottom, Metrics.Height);
            CHECK(Rect->bottom - Rect->top >= StartScale(Dpi, 24), "%dx%d@%d: action %d is %d high", Screens[i].Width, Screens[i].Height, Dpi, a, Rect->bottom - Rect->top);
            CHECK(!a || Rect->top == Items[Find(&Layout, StartKindAction, a - 1)].Rect.bottom, "%dx%d@%d: action %d overlaps", Screens[i].Width, Screens[i].Height, Dpi, a);
        }
    }
}

static void
TestScrollAndDrop(void)
{
    RECT Work = { 0, 0, 1920, 1032 };
    START_METRICS Metrics;
    START_LAYOUT Layout;
    const RECT *Rect;

    StartMeasure(&Work, 96, 8, &Metrics);
    Home(&Metrics, 10, FALSE, 0, 60, &Layout);
    Rect = &Items[Find(&Layout, StartKindApp, 59)].Rect;
    CHECK(StartReveal(&Items[Find(&Layout, StartKindApp, 59)], 0, 700, Layout.ContentHeight, 8) == Rect->bottom + 8 - 700, "the last app is not scrolled in");
    CHECK(StartReveal(&Items[Find(&Layout, StartKindPin, 0)], 900, 700, Layout.ContentHeight, 100) == 0, "the first pin does not scroll to the top");
    CHECK(StartReveal(&Items[Find(&Layout, StartKindPower, 0)], 120, 700, Layout.ContentHeight, 8) == 120, "a fixed item scrolled the content");
    CHECK(StartReveal(&Items[Find(&Layout, StartKindPin, 0)], 50, 700, 300, 8) == 0, "short content scrolls");
    Rect = &Items[Find(&Layout, StartKindPin, 2)].Rect;
    CHECK(StartDropIndex(Items, Layout.Count, Rect->left + 3, Rect->top + 9) == 2, "a drop on the left half");
    CHECK(StartDropIndex(Items, Layout.Count, Rect->right - 3, Rect->top + 9) == 3, "a drop on the right half");
    CHECK(StartDropIndex(Items, Layout.Count, 0, Items[Find(&Layout, StartKindPin, 8)].Rect.top + 1) == 8, "a drop at the start of the second row");
    CHECK(StartDropIndex(Items, Layout.Count, 4000, 4000) == 10, "a drop past the end");
    CHECK(StartDropIndex(Items, Layout.Count, 100, 0) == START_NO_ITEM, "a drop above the pins");
}

static void
TestAge(void)
{
    const ULONGLONG Minute = 600000000ULL, Hour = 60 * Minute, Day = 24 * Hour, Now = 1000 * Day + 10 * Hour;
    UINT Count;

    CHECK(StartAge(Now, Now - Minute / 2, &Count) == StartAgeNow && StartAge(Now, Now + Minute, &Count) == StartAgeNow, "just now");
    CHECK(StartAge(Now, Now - 59 * Minute, &Count) == StartAgeMinutes && Count == 59, "%u minutes", Count);
    CHECK(StartAge(Now, Now - 10 * Hour, &Count) == StartAgeHours && Count == 10, "%u hours", Count);
    CHECK(StartAge(Now, Now - 11 * Hour, &Count) == StartAgeYesterday, "the evening before is not yesterday");
    CHECK(StartAge(Now, Now - 34 * Hour, &Count) == StartAgeYesterday, "the morning before is not yesterday");
    CHECK(StartAge(Now, Now - 35 * Hour, &Count) == StartAgeDate, "two days before has no date");
    CHECK(StartAge(Now, Now + 2 * Day, &Count) == StartAgeDate, "a time to come has no date");
    CHECK(StartAge(1000 * Day + 5 * Minute, 1000 * Day - 5 * Minute, &Count) == StartAgeMinutes && Count == 10, "minutes across midnight");
}

int main(void)
{
    TestAge();
    TestPlacement();
    TestEdges();
    TestSections();
    TestKeyboard();
    TestResults();
    TestActions();
    TestScrollAndDrop();
    printf("%d checks, %d failures\n", Checks, Failures);
    return Failures != 0;
}
