# Start button

`default.png`, `hover.png` and `pressed.png` are built into Explorer: 640x640 RGBA, a 32 unit picture in a 40 unit
square, the same outline in all three. `base/shell/explorer/res/ico/258.ico` is the fallback when PNG cannot be decoded.

They are neutral placeholders that `media/graphics/draw-placeholders.py` draws together with the eleven toolbar icons in
`dll/win32/explorerframe/res/toolbar` (11 to 64 pixels, 32 bit). To use designed pictures, replace the files with the
same names and sizes.
