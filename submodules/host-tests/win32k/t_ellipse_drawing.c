/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Ellipses, arcs, pies, chords and round rectangles against the rules of docs/win32k/ellipses.md, pixel by pixel
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "subsystems/win/win32k/gdi/ntgdi/drawing.c"
/* Logical coordinates are device coordinates here */
#define IntLPtoDP(dc, Points, Count) TRUE
#include "subsystems/win/win32k/gdi/ntgdi/arc.c"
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
static BRUSH Brush, Pen;
static LONG PenLocks;
static UCHAR Canvas[SIZE][SIZE];
static ULONG Calls, Twice, Outside, Painted;
static BOOL Record = TRUE;

PGDIOBJ NTAPI GDIOBJ_ShareLockObj(HGDIOBJ Object, DWORD Type) { return (PGDIOBJ)&Brush; }
VOID NTAPI GDIOBJ_vDereferenceObject(POBJ Object) { PenLocks -= (PBRUSH)Object == &Pen; }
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

/* EXACT NUMBERS *************************************************************/

typedef unsigned __int128 UINT128;
typedef __int128 INT128;
typedef struct { ULONG Digits[40]; } BIG;

static BIG MakeBig(UINT128 Value)
{
    BIG r = { { (ULONG)Value, (ULONG)(Value >> 32), (ULONG)(Value >> 64), (ULONG)(Value >> 96) } };

    return r;
}

static BIG MultiplyBig(const BIG *a, const BIG *b)
{
    BIG r = { { 0 } };
    ULONG i, j;

    for (i = 0; i < 40; i++)
    {
        ULONG64 Carry = 0;

        for (j = 0; a->Digits[i] && i + j < 40; j++)
        {
            Carry += (ULONG64)a->Digits[i] * b->Digits[j] + r.Digits[i + j];
            r.Digits[i + j] = (ULONG)Carry;
            Carry >>= 32;
        }
    }
    return r;
}

static int CompareBig(const BIG *a, const BIG *b)
{
    int i;

    for (i = 39; i >= 0; i--)
    {
        if (a->Digits[i] != b->Digits[i])
            return a->Digits[i] > b->Digits[i] ? 1 : -1;
    }
    return 0;
}

/* a + b, or a - b for a >= b */
static BIG AddBig(const BIG *a, const BIG *b, BOOL Subtract)
{
    BIG r;
    LONG64 Carry = 0;
    ULONG i;

    for (i = 0; i < 40; i++)
    {
        Carry += Subtract ? (LONG64)a->Digits[i] - b->Digits[i] : (LONG64)a->Digits[i] + b->Digits[i];
        r.Digits[i] = (ULONG)Carry;
        Carry >>= 32;
    }
    return r;
}

static BIG SquareTimes(INT128 Value, UINT128 Factor)
{
    BIG v = MakeBig(Value < 0 ? -(UINT128)Value : (UINT128)Value), f = MakeBig(Factor), r = MultiplyBig(&v, &v);

    return MultiplyBig(&r, &f);
}

static int SignOf(INT128 Value)
{
    return (Value > 0) - (Value < 0);
}

/* The sign of a * sqrt(m) + b * sqrt(n) + c, by squaring until no root is left */
static int SignOfRoots(INT128 a, UINT128 m, INT128 b, UINT128 n, INT128 c)
{
    long double First = a * sqrtl(m), Second = b * sqrtl(n), Sum = First + Second + c;
    BIG a2, b2, c2, Left, Right, Rest;
    int Roots, Mixed = SignOf(a) * SignOf(b), Whole, Result;

    /* Far from zero the rounding of the roots cannot change the sign */
    if (fabsl(Sum) > 0x1p-50L * (fabsl(First) + fabsl(Second) + fabsl((long double)c)))
        return Sum > 0 ? 1 : -1;

    a2 = SquareTimes(a, m);
    b2 = SquareTimes(b, n);
    c2 = SquareTimes(c, 1);
    Roots = Mixed >= 0 ? (SignOf(a) ? SignOf(a) : SignOf(b)) : CompareBig(&a2, &b2) * SignOf(a);
    if (Roots * SignOf(c) >= 0)
        return Roots ? Roots : SignOf(c);

    /* (a * sqrt(m) + b * sqrt(n))^2 - c^2 */
    Left = AddBig(&a2, &b2, FALSE);
    Whole = CompareBig(&Left, &c2);
    Rest = Whole >= 0 ? AddBig(&Left, &c2, TRUE) : AddBig(&c2, &Left, TRUE);
    Result = Whole ? Whole : Mixed;
    if (Whole * Mixed < 0)
    {
        BIG Four = MakeBig(4);

        Left = MultiplyBig(&Rest, &Rest);
        Right = MultiplyBig(&a2, &b2);
        Right = MultiplyBig(&Right, &Four);
        Result = CompareBig(&Left, &Right) * Whole;
    }
    return Result > 0 ? Roots : Result < 0 ? SignOf(c) : 0;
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

/* 1 inside the limits, 0 outside, -1 if the rounding of the ends of a chord may decide. All from the center. */
static int InRays(KIND Kind, LONG Width, LONG Height, LONG64 sx, LONG64 sy, LONG64 ex, LONG64 ey, LONG64 x, LONG64 y)
{
    INT128 Turn, AfterStart, BeforeEnd;
    LONG64 a = max(Width / 2, 1), b = max(Height / 2, 1);
    BOOL Sector;
    int Side;

    if (!sx && !sy) sx = 1;
    if (!ex && !ey) ex = 1;
    Turn = (INT128)sy * ex - (INT128)sx * ey;
    if (!Turn && (INT128)sx * ex + (INT128)sy * ey > 0)
        return 1;
    AfterStart = (INT128)sy * x - (INT128)sx * y;
    BeforeEnd = (INT128)ey * x - (INT128)ex * y;
    Sector = Turn >= 0 ? AfterStart >= 0 && BeforeEnd <= 0 : AfterStart >= 0 || BeforeEnd <= 0;
    if (Kind != ShapeChord || !Turn || Sector != (Turn > 0))
        return Sector;

    /* The ends are the rays divided by their length on the ellipse. The center is on the positive side for a small part. */
    {
        UINT128 m, n;
        INT128 First, Second;
        long double Length, Distance, px, py, qx, qy, Root;

        m = (UINT128)((INT128)sx * sx) * (UINT128)(b * b) + (UINT128)((INT128)sy * sy) * (UINT128)(a * a);
        n = (UINT128)((INT128)ex * ex) * (UINT128)(b * b) + (UINT128)((INT128)ey * ey) * (UINT128)(a * a);
        First = (INT128)x * ey - (INT128)y * ex;
        Second = (INT128)y * sx - (INT128)x * sy;
        Side = SignOfRoots(First, m, Second, n, Turn * ((INT128)a * b));

        Root = a * (long double)b / sqrtl(m);
        px = sx * Root;
        py = sy * Root;
        Root = a * (long double)b / sqrtl(n);
        qx = ex * Root;
        qy = ey * Root;
        Length = hypotl(qx - px, qy - py);
        Distance = fabsl((qx - px) * (y - py) - (qy - py) * (x - px));
        if (Distance <= 2 * (Length + hypotl(x - px, y - py) + 1) * max(max(Width, Height), 2) / 0x40000000)
            return -1;
    }
    return Side <= 0;
}

static int InLimits(const CASE *c, LONG x, LONG y)
{
    const POINTL *First = c->Clockwise ? &c->End : &c->Start, *Second = c->Clockwise ? &c->Start : &c->End;
    LONG64 cx = c->Width / 2, cy = c->Height / 2;

    if (c->Kind == ShapeEllipse || c->Kind == ShapeRoundRect)
        return 1;
    return InRays(c->Kind, c->Width, c->Height, First->x - cx, First->y - cy, Second->x - cx, Second->y - cy, x - cx, y - cy);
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

/* ABSOLUTE COORDINATES ******************************************************/

static LONG RandomLong(ULONG Kind)
{
    switch (Kind % 4)
    {
        case 0: return (LONG)(Random() % 400) - 100;
        case 1: return (LONG)(Random() % 2000000) - 1000000;
        case 2: return (LONG)(Random() << 8 ^ Random());
        default: return Random() & 1 ? MAXLONG - (LONG)(Random() % 5) : (LONG)MINLONG + (LONG)(Random() % 5);
    }
}

static BOOL Fits(LONG64 Value)
{
    return Value >= (LONG)MINLONG && Value <= MAXLONG;
}

/* Moves the shape so that the canvas shows its curve near the direction, and draws it. Returns the number of wrong pixels. */
static ULONG CheckWindow(KIND Kind, LONG Width, LONG Height, LONG64 sx, LONG64 sy, LONG64 ex, LONG64 ey, BOOL AtEnd, PULONG Unsure)
{
    LONG64 vx = AtEnd ? ex : sx, vy = AtEnd ? ey : sy;
    long double a = max(Width / 2, 1), b = max(Height / 2, 1), Length = hypotl(vx / a, vy / b);
    LONG64 cx = SIZE / 2 - (Length ? llroundl(vx / Length) : 0), cy = SIZE / 2 - (Length ? llroundl(vy / Length) : 0);
    LONG64 Left = cx - Width / 2, Top = cy - Height / 2;
    POINTL Start = { (LONG)(cx + sx), (LONG)(cy + sy) }, End = { (LONG)(cx + ex), (LONG)(cy + ey) };
    ULONG Wrong = 0;
    LONG x, y;

    if (!Fits(Left) || !Fits(Top) || !Fits(cx + sx) || !Fits(cy + sy) || !Fits(cx + ex) || !Fits(cy + ey))
        return 0;
    Clear();
    Dc.dclevel.flPath = 0;
    Brush.lWidth = 1;
    if (Kind == ShapeArc)
        IntDrawArc(&Dc, (LONG)Left, (LONG)Top, Width, Height, &Start, &End, &Brush);
    else
        IntFillArc(&Dc, (LONG)Left, (LONG)Top, Width, Height, &Start, &End, Kind == ShapeChord ? GdiTypeChord : GdiTypePie);
    for (y = 0; y < SIZE; y++)
    {
        for (x = 0; x < SIZE; x++)
        {
            CASE c = { ShapeEllipse, Width, Height, Width, Height, 1 };
            LONG64 px = x - Left, py = y - Top;
            int Want = px >= 0 && py >= 0 && px < Width && py < Height &&
                       (Kind == ShapeArc ? InOutline(&c, (LONG)px, (LONG)py) : InShape((LONG)px, (LONG)py, Width, Height, Width, Height));

            if (Want)
                Want = InRays(Kind, Width, Height, sx, sy, ex, ey, x - cx, y - cy);
            if (Want < 0)
                ++*Unsure;
            else
                Wrong += Want != (Canvas[y][x] != 0);
        }
    }
    return Wrong + Twice + Outside;
}

static void TestExact(void)
{
    ULONG i, Wrong, Unsure = 0, Small = 0, Shown = 0;

    for (i = 0; i < 4000; i++)
    {
        static const LONG Limits[] = { 150, 5000, 1000000, 1 << 27, MAXLONG };
        LONG Limit = Limits[i % 5], Width = 1 + (LONG)((Random() << 8 ^ Random()) & MAXLONG) % Limit;
        LONG Height = 1 + (LONG)((Random() << 8 ^ Random()) & MAXLONG) % Limit;
        LONG64 sx = RandomLong(i / 5), sy = RandomLong(i / 5), ex = RandomLong(i / 20), ey = RandomLong(i / 20);
        KIND Kind = ShapeArc + i / 7 % 3;
        ULONG Before = Unsure;

        /* The same ray, the opposite ray, and rays one step away from them */
        if (i % 4 == 0)
        {
            LONG Factor = (LONG)(Random() % 200) - 100;

            sx = (LONG)(Random() % 20000000) - 10000000;
            sy = (LONG)(Random() % 20000000) - 10000000;
            ex = sx * Factor + (LONG)(Random() % 3) - 1;
            ey = sy * Factor + (LONG)(Random() % 3) - 1;
        }
        Wrong = CheckWindow(Kind, Width, Height, sx, sy, ex, ey, i / 3 % 2, &Unsure);
        Shown += Painted != 0;
        if (Limit <= 5000)
            Small += Unsure - Before;
        HOST_CHECK_MSG(!Wrong, "kind %d, %dx%d, rays %lld,%lld to %lld,%lld: %u wrong pixels", Kind, Width, Height,
                       (long long)sx, (long long)sy, (long long)ex, (long long)ey, Wrong);
    }
    printf("%u windows with pixels, %u pixels on a chord, %u of them in shapes up to 5000\n", Shown, Unsure, Small);
    HOST_CHECK(Shown > 1500);
    HOST_CHECK(Small < 50);
}

static BOOL IsPainted(KIND Kind, LONG Left, LONG Top, LONG Right, LONG Bottom, POINTL Start, POINTL End, LONG x, LONG y)
{
    Clear();
    Dc.dclevel.flPath = 0;
    Brush.lWidth = 1;
    if (Kind == ShapeArc)
        IntDrawArc(&Dc, Left, Top, Right - Left, Bottom - Top, &Start, &End, &Brush);
    else
        IntFillArc(&Dc, Left, Top, Right - Left, Bottom - Top, &Start, &End, Kind == ShapeChord ? GdiTypeChord : GdiTypePie);
    return Canvas[y][x] != 0;
}

static void TestNearRays(void)
{
    static const LONG64 Steps[] = { 1, 3, 1000, 44739268, 67108864, 134217728, 400000000 };
    ULONG i, Unsure = 0;
    int k;

    /* Both ends are close together below the center: only a sliver at the right edge belongs to the small part */
    HOST_CHECK(!IsPainted(ShapeChord, 0, 0, 10, 100, (POINTL){ 10, 65 }, (POINTL){ 10, 60 }, 9, 30));
    HOST_CHECK(IsPainted(ShapeChord, 0, 0, 10, 100, (POINTL){ 10, 60 }, (POINTL){ 10, 65 }, 9, 30));
    HOST_CHECK(!IsPainted(ShapeChord, 0, 0, 100, 10, (POINTL){ 60, 10 }, (POINTL){ 65, 10 }, 30, 9));
    HOST_CHECK(IsPainted(ShapeChord, 0, 0, 100, 10, (POINTL){ 65, 10 }, (POINTL){ 60, 10 }, 30, 9));

    /* One vector is three times the other */
    HOST_CHECK(IsPainted(ShapeArc, 50, 50, 150, 150, (POINTL){ -134217704, 103 }, (POINTL){ -44739168, 101 }, 149, 100));
    HOST_CHECK(IsPainted(ShapeArc, 50, 50, 150, 150, (POINTL){ -44739168, 101 }, (POINTL){ -134217704, 103 }, 149, 100));
    HOST_CHECK(IsPainted(ShapeArc, 50, 50, 150, 150, (POINTL){ -134217704, 104 }, (POINTL){ -44739168, 101 }, 149, 100) !=
               IsPainted(ShapeArc, 50, 50, 150, 150, (POINTL){ -44739168, 101 }, (POINTL){ -134217704, 104 }, 149, 100));

    for (i = 0; i < ARRAYSIZE(Steps) * 9 * 4; i++)
    {
        LONG64 Step = Steps[i % ARRAYSIZE(Steps)], dx = (LONG)(i / 7 % 3) - 1, dy = (LONG)(i / 21 % 3) - 1;
        LONG64 sx = i / 63 & 1 ? Step : -Step, sy = i / 63 & 2 ? 1 : -1, ex = 3 * sx + dx, ey = 3 * sy + dy;

        for (k = ShapeArc; k <= ShapeChord; k++)
        {
            HOST_CHECK(!CheckWindow(k, 100, 90, sx, sy, ex, ey, FALSE, &Unsure));
            HOST_CHECK(!CheckWindow(k, 100, 90, ex, ey, sx, sy, TRUE, &Unsure));
            HOST_CHECK(!CheckWindow(k, 100, 90, sy, sx, ey, ex, FALSE, &Unsure));
        }
    }
}

/* THE CALLER ****************************************************************/

static BOOL Flipped;
static ULONG Lines;

PBRUSH NTAPI PEN_ShareLockPen(HPEN hPen) { PenLocks++; return &Pen; }

ULONG APIENTRY XFORMOBJ_iGetXform(XFORMOBJ *pxo, XFORML *pxform)
{
    XFORM Transform = { Flipped ? -1.0f : 1.0f, 0, 0, 1.0f, 0, 0 };

    memcpy(pxform, &Transform, sizeof(Transform));
    return GX_SCALE;
}

BOOL APIENTRY IntEngLineTo(SURFOBJ *Surface, CLIPOBJ *Clip, BRUSHOBJ *BrushObject, LONG x1, LONG y1, LONG x2, LONG y2, RECTL *Bounds, MIX Mix)
{
    Lines++;
    return TRUE;
}

static BOOL CallArc(LONG Left, LONG Top, LONG Right, LONG Bottom, LONG sx, LONG sy, LONG ex, LONG ey, ARCTYPE Type)
{
    BOOL Ret;

    Clear();
    Lines = 0;
    Dc.dclevel.flPath = 0;
    PenLocks = 0;
    Ret = IntArc(&Dc, Left, Top, Right, Bottom, sx, sy, ex, ey, Type);
    HOST_CHECK(Pen.lWidth == 1 && !PenLocks);
    return Ret;
}

static void TestCaller(void)
{
    static const LONG Edges[] = { MINLONG, MINLONG + 1, -1500000000, -1000000000, -5, 0, 90, 1000000000, 1500000000, MAXLONG - 1, MAXLONG };
    ULONG i, j, Type, Advanced, Wrong, Failed = 0, Good = 0;
    LONG x, y;

    Pen.lWidth = 1;
    for (i = 0; i < ARRAYSIZE(Edges); i++)
    for (j = 0; j < ARRAYSIZE(Edges); j++)
    for (Type = GdiTypeArc; Type <= GdiTypePie; Type++)
    for (Advanced = 0; Advanced < 2; Advanced++)
    for (Flipped = 0; Flipped < 2; Flipped++)
    {
        LONG64 Left = min(Edges[i], Edges[j]), Right = (LONG64)max(Edges[i], Edges[j]) + Advanced, Width = Right - Left;
        KIND Kind = Type == GdiTypeChord ? ShapeChord : Type == GdiTypePie ? ShapePie : ShapeArc;
        LONG64 cx = Left + Width / 2, cy = 20 + (60 + (LONG)Advanced) / 2, sx = 300 - cx, sy = 10 - cy, ex = -20 - cx, ey = 75 - cy;
        BOOL Ret;

        if (i == j)
            continue;
        Pen.ulPenStyle = (i + j) % 2 ? PS_INSIDEFRAME : PS_SOLID;
        Attributes.iGraphicsMode = Advanced ? GM_ADVANCED : GM_COMPATIBLE;
        Ret = CallArc(Edges[i], 80, Edges[j], 20, 300, 10, -20, 75, Type);
        if (Right - Advanced - Left == 1 && Type >= GdiTypeChord)
        {
            HOST_CHECK(Ret && !Calls && !Lines);
            continue;
        }
        HOST_CHECK_MSG(Ret == (Width <= MAXLONG && Right <= MAXLONG), "%d to %d, advanced %u: %d", Edges[i], Edges[j], Advanced, Ret);
        if (!Ret)
        {
            HOST_CHECK(!Calls && !Lines);
            Failed++;
            continue;
        }
        Good++;
        for (Wrong = 0, y = 0; y < SIZE; y++)
        {
            for (x = 0; x < SIZE; x++)
            {
                LONG w = (LONG)Width, h = 60 + Advanced;
                CASE c = { ShapeEllipse, w, h, w, h, 1 };
                LONG64 px = x - Left;
                BOOL Inside = px >= 0 && px < w && y >= 20 && y < 20 + h;
                int Area = Inside && Kind != ShapeArc && InShape((LONG)px, y - 20, w, h, w, h);
                int Edge = Inside && InOutline(&c, (LONG)px, y - 20);

                if (Area)
                    Area = Flipped ? InRays(Kind, w, h, ex, ey, sx, sy, x - cx, y - cy) : InRays(Kind, w, h, sx, sy, ex, ey, x - cx, y - cy);
                if (Edge)
                    Edge = Flipped ? InRays(ShapeArc, w, h, ex, ey, sx, sy, x - cx, y - cy) : InRays(ShapeArc, w, h, sx, sy, ex, ey, x - cx, y - cy);
                if (Area >= 0 || Edge > 0)
                    Wrong += (Area > 0 || Edge > 0) != (Canvas[y][x] != 0);
            }
        }
        HOST_CHECK_MSG(!Wrong && !Outside, "%d to %d, type %u, advanced %u, flipped %d: %u wrong pixels", Edges[i], Edges[j], Type,
                       Advanced, Flipped, Wrong);
    }
    HOST_CHECK(Failed > 50 && Good > 50);
    Flipped = FALSE;
    Attributes.iGraphicsMode = GM_COMPATIBLE;

    /* A point or an edge that the origin of the DC moves out of range */
    Dc.ptlDCOrig.x = 100;
    HOST_CHECK(!CallArc(0, 0, 50, 50, MAXLONG, 0, 0, 90, GdiTypePie) && !Calls);
    HOST_CHECK(!CallArc(MAXLONG - 60, 0, MAXLONG - 10, 50, 0, 0, 0, 90, GdiTypePie) && !Calls);
    HOST_CHECK(CallArc(-90, 0, -40, 50, 0, 0, 0, 90, GdiTypePie) && Calls && Lines == 2);
    Dc.ptlDCOrig.x = 0;

    Brush.lWidth = 1;
    Clear();
    HOST_CHECK(!IntFillRoundRect(&Dc, MINLONG, 10, 100, 50, 20, 20, &Brush) && !Calls);
    HOST_CHECK(!IntDrawRoundRect(&Dc, 10, -1500000000, 50, 1500000000, 20, 20, &Brush) && !Calls);
    HOST_CHECK(IntFillRoundRect(&Dc, (LONG)MINLONG + 101, 10, 100, 50, 20, 20, &Brush) && Canvas[30][99] && !Canvas[30][100] && !Canvas[10][99]);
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
        HOST_CHECK_MSG(!Missing, "kind %d, %dx%d, from %d,%d to %d,%d: %u pixels in neither direction",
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
        { TestSizes, TestRandom, TestBothDirections, TestWinetest, TestHuge, TestNothingToDraw, TestLarge, TestExact, TestNearRays,
          TestCaller };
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
