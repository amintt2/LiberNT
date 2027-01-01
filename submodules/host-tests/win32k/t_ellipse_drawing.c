/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Ellipses, arcs, pies, chords and round rectangles against the rules of docs/win32k/ellipses.md, pixel by pixel
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "subsystems/win/win32k/gdi/ntgdi/drawing.c"
#include <hostrt.h>

#define SIZE 160
#define ORIGIN 20

typedef enum { ShapeEllipse, ShapeRoundRect, ShapeArc, ShapePie, ShapeChord } KIND;

typedef struct
{
    KIND Kind;
    LONG Width, Height, CornerWidth, CornerHeight, Pen;
    POINTL Start, End;
    BOOL Clockwise;
} CASE;

static DC_ATTR Attributes;
static DC Dc;
static SURFACE Surface;
static BRUSH Brush;
static UCHAR Canvas[SIZE][SIZE];
static ULONG Calls, Twice, Outside, Painted;
static BOOL Record = TRUE;

PGDIOBJ NTAPI GDIOBJ_ShareLockObj(HGDIOBJ Object, DWORD Type) { return (PGDIOBJ)&Brush; }
VOID NTAPI GDIOBJ_vDereferenceObject(POBJ Object) { }
VOID APIENTRY EngSetLastError(ULONG Error) { }

BOOL APIENTRY
IntEngBitBlt(SURFOBJ *Target, SURFOBJ *Source, SURFOBJ *Mask, CLIPOBJ *Clip, XLATEOBJ *Colors, RECTL *Rect, POINTL *SourcePoint,
             POINTL *MaskPoint, BRUSHOBJ *BrushObject, POINTL *BrushOrigin, ROP4 Rop)
{
    LONG x, y;

    Calls++;
    if (Rect->left >= Rect->right || Rect->top >= Rect->bottom || Rect->left < Dc.co.rclBounds.left ||
        Rect->right > Dc.co.rclBounds.right || Rect->top < Dc.co.rclBounds.top || Rect->bottom > Dc.co.rclBounds.bottom)
    {
        Outside++;
        return TRUE;
    }
    if (!Record)
        return TRUE;
    for (y = Rect->top; y < Rect->bottom; y++)
    {
        for (x = Rect->left; x < Rect->right; x++)
            Twice += Canvas[y][x]++ != 0;
        Painted += Rect->right - Rect->left;
    }
    return TRUE;
}

/* THE RULES, FOR ONE PIXEL **************************************************/

static BOOL Inside(LONG64 X, LONG64 Y, LONG64 a, LONG64 b)
{
    return (__int128)(X * X) * (b * b) + (__int128)(Y * Y) * (a * a) <= (__int128)(a * a) * (b * b);
}

static BOOL InShape(LONG x, LONG y, LONG Width, LONG Height, LONG CornerWidth, LONG CornerHeight)
{
    LONG FromSide = min(x, Width - 1 - x), FromEnd = min(y, Height - 1 - y);
    LONG64 X, Y, a, b;

    if (FromSide < 0 || FromEnd < 0)
        return FALSE;
    CornerWidth = min(CornerWidth, Width);
    CornerHeight = min(CornerHeight, Height);
    if (CornerWidth <= 0 || CornerHeight <= 0)
        return TRUE;
    if (FromSide >= (CornerWidth - 1) / 2 || FromEnd >= (CornerHeight - 1) / 2)
        return TRUE;
    a = CornerWidth / 2 * 2;
    b = CornerHeight / 2 * 2;
    X = a - 2 * FromSide;
    Y = b - 2 * FromEnd;
    return Inside(X - 1, Y, a, b) || Inside(X, Y - 1, a, b);
}

static BOOL InOutline(const CASE *c, LONG x, LONG y)
{
    LONG Less = 2 * c->Pen, Outwards = (y < c->Height / 2) ? y - 1 : y + 1;

    if (!InShape(x, y, c->Width, c->Height, c->CornerWidth, c->CornerHeight))
        return FALSE;
    if (Less >= c->Width || Less >= c->Height)
        return TRUE;
    /* The pixel at the end of a row always belongs to the outline */
    if (!InShape(x - 1, y, c->Width, c->Height, c->CornerWidth, c->CornerHeight) ||
        !InShape(x + 1, y, c->Width, c->Height, c->CornerWidth, c->CornerHeight))
        return TRUE;
    return !InShape(x - c->Pen, y - c->Pen, c->Width - Less, c->Height - Less, c->CornerWidth - Less, c->CornerHeight - Less) ||
           !InShape(x, Outwards, c->Width, c->Height, c->CornerWidth, c->CornerHeight);
}

/* 1 inside the limits, 0 outside, -1 too close to the line of a chord to say */
static int InLimits(const CASE *c, LONG x, LONG y)
{
    const POINTL *First = c->Clockwise ? &c->End : &c->Start, *Second = c->Clockwise ? &c->Start : &c->End;
    LONG64 cx = c->Width / 2, cy = c->Height / 2;
    LONG64 sx = First->x - cx, sy = First->y - cy, ex = Second->x - cx, ey = Second->y - cy, Turn, AfterStart, BeforeEnd;

    if (c->Kind == ShapeEllipse || c->Kind == ShapeRoundRect)
        return 1;
    if (!sx && !sy) sx = 1;
    if (!ex && !ey) ex = 1;
    Turn = sy * ex - sx * ey;
    if (!Turn && sx * ex + sy * ey > 0)
        return 1;
    if (c->Kind == ShapeChord)
    {
        double a = max(c->Width / 2, 1), b = max(c->Height / 2, 1), Ratio = 1 / hypot(sx / a, sy / b), px = sx * Ratio, py = sy * Ratio;
        double qx, qy, Side;

        Ratio = 1 / hypot(ex / a, ey / b);
        qx = ex * Ratio;
        qy = ey * Ratio;
        px = min(px, c->Width - 1 - c->Width / 2);
        qx = min(qx, c->Width - 1 - c->Width / 2);
        py = min(py, c->Height - 1 - c->Height / 2);
        qy = min(qy, c->Height - 1 - c->Height / 2);
        if (hypot(qx - px, qy - py) < 0.05)
            return -1;
        /* Counterclockwise from the start is the right side of the line from start to end, with y down */
        Side = ((px - qx) * (y - cy - py) - (py - qy) * (x - cx - px)) / hypot(qx - px, qy - py);
        return fabs(Side) < 0.02 * (1 + hypot(c->Width, c->Height) / hypot(qx - px, qy - py)) ? -1 : Side < 0;
    }
    AfterStart = sy * (x - cx) - sx * (y - cy);
    BeforeEnd = ey * (x - cx) - ex * (y - cy);
    return Turn >= 0 ? AfterStart >= 0 && BeforeEnd <= 0 : AfterStart >= 0 || BeforeEnd <= 0;
}

/* RUNNING A CASE ************************************************************/

static void Clear(void)
{
    memset(Canvas, 0, sizeof(Canvas));
    Calls = Twice = Outside = Painted = 0;
}

static BOOL Draw(const CASE *c, LONG Left, LONG Top)
{
    POINTL Start = { (LONG)((ULONG)c->Start.x + Left), (LONG)((ULONG)c->Start.y + Top) };
    POINTL End = { (LONG)((ULONG)c->End.x + Left), (LONG)((ULONG)c->End.y + Top) };

    Dc.dclevel.flPath = c->Clockwise ? DCPATH_CLOCKWISE : 0;
    Brush.lWidth = c->Pen;
    switch (c->Kind)
    {
        case ShapeEllipse:
            return c->Pen ? IntDrawEllipse(&Dc, Left, Top, c->Width, c->Height, &Brush)
                          : IntFillEllipse(&Dc, Left, Top, c->Width, c->Height, &Brush);
        case ShapeRoundRect:
            return c->Pen ? IntDrawRoundRect(&Dc, Left, Top, Left + c->Width, Top + c->Height, c->CornerWidth, c->CornerHeight, &Brush)
                          : IntFillRoundRect(&Dc, Left, Top, Left + c->Width, Top + c->Height, c->CornerWidth, c->CornerHeight, &Brush);
        default:
            return c->Pen ? IntDrawArc(&Dc, Left, Top, c->Width, c->Height, &Start, &End, &Brush)
                          : IntFillArc(&Dc, Left, Top, c->Width, c->Height, &Start, &End, c->Kind == ShapeChord ? GdiTypeChord : GdiTypePie);
    }
}

static void Check(const CASE *c)
{
    RECTL Bounds = Dc.co.rclBounds;
    ULONG Wrong = 0, Seen = 0;
    LONG x, y;

    Clear();
    HOST_CHECK_MSG(Draw(c, ORIGIN, ORIGIN), "drawing failed");
    for (y = ORIGIN; y < ORIGIN + c->Height; y++)
    {
        for (x = ORIGIN; x < ORIGIN + c->Width; x++)
        {
            LONG px = x - ORIGIN, py = y - ORIGIN;
            int Want = x >= Bounds.left && x < Bounds.right && y >= Bounds.top && y < Bounds.bottom &&
                       (c->Pen ? InOutline(c, px, py) : InShape(px, py, c->Width, c->Height, c->CornerWidth, c->CornerHeight));

            if (Want)
                Want = InLimits(c, px, py);
            if (Want >= 0 && Want != (Canvas[y][x] != 0))
                Wrong++;
            Seen += Canvas[y][x];
        }
    }
    HOST_CHECK_MSG(!Wrong && !Twice && !Outside && Seen == Painted,
       "kind %d, %dx%d, corner %dx%d, pen %d, from %d,%d to %d,%d, clockwise %d: %u wrong pixels, %u painted twice, %u beside the box, %u calls outside",
       c->Kind, c->Width, c->Height, c->CornerWidth, c->CornerHeight, c->Pen, c->Start.x, c->Start.y, c->End.x, c->End.y,
       c->Clockwise, Wrong, Twice, Painted - Seen, Outside);
}

static ULONG CountPieces(void)
{
    static POINTL Stack[SIZE * SIZE];
    ULONG Pieces = 0, Depth;
    LONG x, y, dx, dy;

    for (y = 1; y < SIZE - 1; y++)
    {
        for (x = 1; x < SIZE - 1; x++)
        {
            if (!Canvas[y][x])
                continue;
            Pieces++;
            Depth = 0;
            Canvas[y][x] = 0;
            Stack[Depth++] = (POINTL){ x, y };
            while (Depth)
            {
                POINTL p = Stack[--Depth];

                for (dy = -1; dy <= 1; dy++)
                {
                    for (dx = -1; dx <= 1; dx++)
                    {
                        if (!Canvas[p.y + dy][p.x + dx])
                            continue;
                        Canvas[p.y + dy][p.x + dx] = 0;
                        Stack[Depth++] = (POINTL){ p.x + dx, p.y + dy };
                    }
                }
            }
        }
    }
    return Pieces;
}

static ULONG Random(void)
{
    static ULONG Seed = 12345;

    Seed = Seed * 1664525 + 1013904223;
    return Seed >> 8;
}

/* TESTS *********************************************************************/

static void TestSizes(void)
{
    CASE c = { ShapeEllipse };
    ULONG Pieces;

    for (c.Width = 1; c.Width <= 48; c.Width++)
    {
        for (c.Height = 1; c.Height <= 48; c.Height++)
        {
            c.CornerWidth = c.Width;
            c.CornerHeight = c.Height;
            for (c.Pen = 0; c.Pen <= 7; c.Pen = c.Pen * 2 + 1)
                Check(&c);
            c.Pen = 1;
            Clear();
            Draw(&c, ORIGIN, ORIGIN);
            Pieces = CountPieces();
            HOST_CHECK_MSG(Pieces == 1, "the outline of %dx%d has %u pieces", c.Width, c.Height, Pieces);
        }
    }
}

static void TestRandom(void)
{
    ULONG i;

    for (i = 0; i < 12000; i++)
    {
        CASE c = { Random() % 5, 1 + Random() % 120, 1 + Random() % 120 };

        c.CornerWidth = c.Kind == ShapeRoundRect ? (LONG)(Random() % 140) - 10 : c.Width;
        c.CornerHeight = c.Kind == ShapeRoundRect ? (LONG)(Random() % 140) - 10 : c.Height;
        c.Pen = c.Kind == ShapeArc ? 1 + Random() % 9 : c.Kind >= ShapePie ? 0 : Random() % 10;
        c.Start.x = (LONG)(Random() % 300) - 100;
        c.Start.y = (LONG)(Random() % 300) - 100;
        c.End.x = (LONG)(Random() % 300) - 100;
        c.End.y = (LONG)(Random() % 300) - 100;
        c.Clockwise = Random() & 1;
        if (i % 3 == 0)
            RECTL_vSetRect(&Dc.co.rclBounds, Random() % 80, Random() % 80, 80 + Random() % 80, 80 + Random() % 80);
        else
            RECTL_vSetRect(&Dc.co.rclBounds, 0, 0, SIZE, SIZE);
        Check(&c);
    }
    RECTL_vSetRect(&Dc.co.rclBounds, 0, 0, SIZE, SIZE);
}

/* Shapes with axes beyond 16 bits, seen through a window on a random piece of their curve */
static void TestLarge(void)
{
    ULONG i, Wrong, Both = 0;
    LONG x, y;

    for (i = 0; i < 3000; i++)
    {
        LONG w = 60000 + Random() * 64 % 2000000000, h = (i % 3) ? 60000 + Random() * 64 % 2000000000 : 1 + Random() % 200;
        CASE c = { ShapeEllipse, w, h, w, h, (i & 1) ? 1 + Random() % 50 : 0 };
        double Angle = Random() % 6283 / 1000.0;
        LONG Left = (LONG)(SIZE / 2 - (w / 2 + w / 2 * cos(Angle))), Top = (LONG)(SIZE / 2 - (h / 2 + h / 2 * sin(Angle)));

        Clear();
        Draw(&c, Left, Top);
        for (Wrong = 0, y = 0; y < SIZE; y++)
        {
            for (x = 0; x < SIZE; x++)
            {
                BOOL Want = c.Pen ? InOutline(&c, x - Left, y - Top) : InShape(x - Left, y - Top, w, h, w, h);

                Wrong += Want != (Canvas[y][x] != 0);
            }
        }
        Both += Painted != 0 && Painted != SIZE * SIZE;
        HOST_CHECK_MSG(!Wrong && !Twice && !Outside, "%dx%d at %d,%d, pen %d: %u wrong pixels, %u painted twice",
                       w, h, Left, Top, c.Pen, Wrong, Twice);
    }
    HOST_CHECK_MSG(Both > 2000, "only %u windows show the curve", Both);
}

/* A pie and the pie of the other direction share only the two lines, and the same holds for chords */
static void TestBothDirections(void)
{
    static UCHAR First[SIZE][SIZE];
    ULONG i, Missing;
    LONG x, y;

    for (i = 0; i < 2000; i++)
    {
        CASE c = { ShapePie + i % 2, 1 + Random() % 100, 1 + Random() % 100 };

        c.CornerWidth = c.Width;
        c.CornerHeight = c.Height;
        c.Start.x = Random() % 100;
        c.Start.y = Random() % 100;
        c.End.x = Random() % 100;
        c.End.y = Random() % 100;
        Clear();
        Draw(&c, ORIGIN, ORIGIN);
        memcpy(First, Canvas, sizeof(First));
        Clear();
        c.Clockwise = TRUE;
        Draw(&c, ORIGIN, ORIGIN);
        for (Missing = 0, y = 0; y < SIZE; y++)
        {
            for (x = 0; x < SIZE; x++)
                Missing += !First[y][x] && !Canvas[y][x] && InShape(x - ORIGIN, y - ORIGIN, c.Width, c.Height, c.Width, c.Height);
        }
        HOST_CHECK_MSG(Missing <= (c.Kind == ShapeChord), "kind %d, %dx%d, from %d,%d to %d,%d: %u pixels in neither direction",
           c.Kind, c.Width, c.Height, c.Start.x, c.Start.y, c.End.x, c.End.y, Missing);
    }
}

/* What test_arcs of the gdi32 winetest asks for, with the box at 0,0 */
static void TestWinetest(void)
{
    static const CASE Arcs[] =
    {
        { ShapeArc, 30, 15, 30, 15, 1, { -10, 5 }, { 10, -10 }, FALSE },
        { ShapeArc, 30, 15, 30, 15, 1, { 10, -10 }, { -10, 5 }, TRUE },
        { ShapeArc, 30, 15, 30, 15, 1, { -10, -9 }, { -10, -9 }, FALSE },
        { ShapeArc, 31, 16, 31, 16, 1, { 10, -10 }, { -10, 4 }, TRUE },
    };
    static const LONG Corners[][2] = { { 6, 9 }, { 6, 20 }, { 1, 1 }, { 0, 0 } };
    LONG x, y, i;

    for (i = 0; i < 4; i++)
    {
        LONG w = Arcs[i].Width, h = Arcs[i].Height;

        Clear();
        Draw(&Arcs[i], ORIGIN, ORIGIN);
        HOST_CHECK_MSG(Canvas[ORIGIN][ORIGIN + w / 2] && Canvas[ORIGIN + h - 1][ORIGIN + w / 2], "arc %d: no top or bottom", i);
        HOST_CHECK_MSG(Canvas[ORIGIN + 7][ORIGIN] && Canvas[ORIGIN + 7][ORIGIN + w - 1], "arc %d: no left or right", i);
        if (w == 30)
            HOST_CHECK_MSG(Canvas[ORIGIN][ORIGIN + 14] && Canvas[ORIGIN + 14][ORIGIN + 14], "arc %d: top or bottom too short", i);
        else
            HOST_CHECK_MSG(Canvas[ORIGIN + 8][ORIGIN] && Canvas[ORIGIN + 8][ORIGIN + 30], "arc %d: left or right too short", i);
        for (y = 0; y < 6 && i != 2; y++)
        {
            for (x = 0; x < 12; x++)
                HOST_CHECK_MSG(!Canvas[ORIGIN + y][ORIGIN + x], "arc %d: %d,%d is painted", i, x, y);
        }
    }

    for (i = 0; i < 4; i++)
    {
        CASE c = { ShapeRoundRect, 30, 15, Corners[i][0], Corners[i][1], 1 };
        LONG FreeX = i < 2 ? 3 : i == 2 ? 1 : 0, FreeY = i == 0 ? 4 : i == 1 ? 7 : i == 2 ? 1 : 0;

        Clear();
        Draw(&c, ORIGIN, ORIGIN);
        for (x = FreeX; x < 30 - FreeX; x++)
            HOST_CHECK_MSG(Canvas[ORIGIN][ORIGIN + x] && Canvas[ORIGIN + 14][ORIGIN + x], "round rectangle %d: gap in column %d", i, x);
        for (y = FreeY; y < 15 - FreeY; y++)
            HOST_CHECK_MSG(Canvas[ORIGIN + y][ORIGIN] && Canvas[ORIGIN + y][ORIGIN + 29], "round rectangle %d: gap in row %d", i, y);
        HOST_CHECK_MSG(i || (!Canvas[ORIGIN][ORIGIN] && !Canvas[ORIGIN + 14][ORIGIN + 29]), "a round corner is painted");
    }
}

/* The largest coordinates: the sanitizer finds overflows, the clip bounds keep it short */
static void TestHuge(void)
{
    static const LONG Places[] = { MINLONG, -1000000000, -70000, 50, 1000000000, MAXLONG };
    static const LONG Sizes[] = { -5, 1, 0xFFFF, 0x10000, 1000000007, MAXLONG };
    ULONG p, q, s, t, Kind, Pen;

    Record = FALSE;
    for (p = 0; p < ARRAYSIZE(Places); p++)
    for (q = 0; q < ARRAYSIZE(Places); q++)
    for (s = 0; s < ARRAYSIZE(Sizes); s++)
    for (t = 0; t < ARRAYSIZE(Sizes); t++)
    for (Kind = ShapeEllipse; Kind <= ShapeChord; Kind++)
    for (Pen = 0; Pen < 4; Pen++)
    {
        static const LONG Pens[] = { 0, 1, 100000, MAXLONG };
        CASE c = { Kind, Sizes[s], Sizes[t], Sizes[t], Sizes[s], Pens[Pen], { Places[q], Places[p] }, { Places[p], Places[q] } };

        Clear();
        if (Kind == ShapeRoundRect)
        {
            /* Any two corners, also in the wrong order */
            Brush.lWidth = c.Pen;
            if (c.Pen)
                IntDrawRoundRect(&Dc, Places[p], Places[q], Places[s], Places[t], Sizes[s], Sizes[t], &Brush);
            else
                IntFillRoundRect(&Dc, Places[p], Places[q], Places[s], Places[t], Sizes[s], Sizes[t], &Brush);
        }
        else
        {
            Draw(&c, Places[p], Places[q]);
        }
        HOST_CHECK_MSG(!Outside && Calls <= 4 * SIZE, "kind %u at %d,%d, %dx%d: %u calls, %u outside",
           Kind, Places[p], Places[q], c.Width, c.Height, Calls, Outside);
    }
    Record = TRUE;

    /* The bounds cover the middle of the left end of an ellipse of two billion pixels: a straight edge at this size */
    {
        CASE c = { ShapeEllipse, 2000000001, 2000000001, 0, 0, 0 };
        LONG x, y;

        Clear();
        Draw(&c, 50, 80 - 1000000000);
        for (y = 0; y < SIZE; y++)
        {
            for (x = 0; x < SIZE; x++)
            {
                if ((Canvas[y][x] != 0) != (x >= 50))
                {
                    HOST_CHECK_MSG(FALSE, "pixel %d,%d of the huge ellipse is wrong", x, y);
                    return;
                }
            }
        }
    }
}

static void TestNothingToDraw(void)
{
    CASE c = { ShapeEllipse, 20, 20, 20, 20, 1 };

    Brush.flAttrs = BR_IS_NULL;
    Clear();
    HOST_CHECK_MSG(Draw(&c, 0, 0) && !Calls, "a null pen draws");
    c.Pen = 0;
    HOST_CHECK_MSG(Draw(&c, 0, 0) && !Calls, "a null brush draws");
    Brush.flAttrs = 0;
    c.Width = 0;
    HOST_CHECK_MSG(Draw(&c, 0, 0) && !Calls, "an empty box draws");
    c.Width = 20;
    Dc.dclevel.pSurface = NULL;
    HOST_CHECK_MSG(!Draw(&c, 0, 0) && !Calls, "drawing without a surface succeeds");
    Dc.dclevel.pSurface = &Surface;
}

int main(int argc, char **argv)
{
    static void (*const Tests[])(void) =
        { TestSizes, TestRandom, TestBothDirections, TestWinetest, TestHuge, TestNothingToDraw, TestLarge };
    ULONG i;

    Dc.pdcattr = &Attributes;
    Dc.fs = DC_PREPARED;
    Dc.dclevel.pSurface = &Surface;
    Attributes.jROP2 = R2_COPYPEN;
    RECTL_vSetRect(&Dc.co.rclBounds, 0, 0, SIZE, SIZE);

    for (i = 0; i < ARRAYSIZE(Tests); i++)
    {
        if (argc < 2 || (ULONG)atoi(argv[1]) == i)
            Tests[i]();
    }
    return HOST_CHECK_DONE();
}
