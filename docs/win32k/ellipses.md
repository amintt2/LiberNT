# Ellipses, arcs and round rectangles

`gdi/ntgdi/drawing.c` in win32k draws the shapes of `Ellipse`, `RoundRect`, `Arc`, `ArcTo`, `Chord`, `Pie` and `AngleArc`. This page gives the rules it was written from, and how the result differs from the code before it.

## Sources

- Microsoft's pages for the functions above and for `SetArcDirection`.
- `test_arcs` in `modules/rostests/winetests/gdi32/bitmap.c`. It fixes the bounds and some pixels, and says itself that it does not fix the others. No pixel reference from Windows is in the source tree.
- The callers `IntArc`, `NtGdiEllipse` and `IntRoundRect`.

The code before held routines of GraphApp, whose license forbids selling the software. Those routines were only run to compare pictures, not read. The license header, the function prototypes and ReactOS's own wrappers in that file were read. The pixel of an ellipse is chosen by the midpoint rule of public mathematics.

## Rules

- The box is in device pixels, without its right and bottom edge. An empty box, a null pen and a null brush draw nothing and succeed.
- The outline is as wide as the pen and lies inside the box. A pen with no room for a hole paints the whole shape.
- The fill and the outline are two passes, and the fill also covers the pixels below the outline. Each pass paints a pixel once at most, because of `R2_XORPEN`.
- A shape without limits is the same when it is mirrored.
- An arc starts on the ray from the center to the first point and runs counterclockwise to the ray to the second point. `DCPATH_CLOCKWISE` swaps the points, and so does `IntArc` for a transform that mirrors. Two points in one direction give the whole ellipse.
- A pie is the part between the rays. A chord is the part between the curve and the straight line between its ends. Below half a turn it lies within the pie, above half a turn it contains the pie.
- The corners of a round rectangle are the quarters of one ellipse. A corner larger than the box is cut to the box, and a corner without width or height is square.
- A box whose edges do not fit into 32 bits, or that is wider or higher than `MAXLONG`, fails with `ERROR_ARITHMETIC_OVERFLOW` and draws nothing. `IntArc` computes the edges in 64 bits.
- Only rows inside the clip bounds are computed, so a huge or distant shape stays cheap.
- Ellipses and round rectangles use integers only: `NtGdiEllipse` and `NtGdiRoundRect` do not save the floating point state. Chords use `sqrt` and `floor`, and their callers save it.

## One row

The radius is half the size in whole pixels. An even size has no middle pixel, so its middle row and column are left out. All numbers are doubled, so that half pixels are integers too.

1. A pixel X, Y from the center belongs to the shape if (X - 1, Y) or (X, Y - 1) is inside `X² b² + Y² a² <= a² b²`: one of its two neighbors half a pixel nearer to the center. Axes up to 65535 fit into 64 bits. Larger ones are compared with 128 bits. Nothing is rounded.
2. The rows next to the middle span the full width.
3. The outline leaves out the same row of the shape that is smaller by the pen width on each side. This hole never goes beyond the end of the next row outwards, and the last pixel of a row always stays, so that an outline has no gap.
4. Each limit of an arc is a line, which gives one first or last column per row. Up to half a turn a pixel must be allowed by all lines, above it by one of them. The center is the pixel `Width / 2`, `Height / 2`, where the lines of a pie meet. The direction of the turn is compared with 128 bits, so rays that differ by one step stay different and multiples of one ray stay equal.
5. A chord has a third line through both ends of the curve. The ends are rounded to a fraction of a pixel, 1 / (2^30 / size), and are not moved into the box. This is the only rounding. It reaches a pixel for boxes near 2^30, far beyond the 2^27 that GDI documents for device space.
6. Equal rows below each other are painted as one rectangle.

## Differences from the code before

Counted by `gcc` builds of both on the host, for every box up to the size given.

| Shape | Equal pictures | Reason for the others |
|---|---|---|
| Filled ellipse, to 90 x 90 | 8047 of 8100 | Pixels on a tie, as in 6 x 5 and 16 x 7. The old result changed from size to size there. |
| Ellipse, pen 1, to 90 x 90 | 7917 of 8100 | The old outline doubled pixels in the second row of small shapes, and filled 4 x 4. The same ties. |
| Ellipse, pen 3, to 70 x 70 | 3979 of 4900 | The inner edge. The old code left a hole in shapes that are too flat for one. |
| Filled round rectangle, to 40 x 40 | 999 of 1600 | The old code missed rows, had unequal corners, and painted outside the box. |
| Round rectangle, pen 1, to 40 x 40 | 52 of 1600 | As above, and it painted pixels twice. |
| Arc, pen 1, to 70 x 70 | 968 of 4900 | The ends. The old code put 11171 pixels beyond the rays, the new one none. |
| Pie, to 70 x 70 | 138 of 4900 | The ends, as above. |
| Chord, to 70 x 70 | 519 of 4900 | The ends, as above, which move the whole line. |

`win32k.ellipse_drawing` in `submodules/host-tests/win32k` checks every pixel against these rules. It decides rays and chords with exact integers, and also runs `IntArc`.

## Known gaps

- `IntArc` draws the straight lines of pies and chords to the points the caller gave, not to the curve.
- `IntRoundRect` does not transform the size of the corners.
