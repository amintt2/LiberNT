# Desktop animations

This page says how long the desktop's animations take, how they move, and how the person's settings change them.

Every wait, length, distance and scale is a row of `MOTION_ACTIONS` in `sdk/include/libernt/motion.h`. Code takes its values from there and holds no number of its own, so that one change moves the whole desktop.

## Rules

- What the person did shows on the next frame. A press, a selection, a drag or typed text never waits for an animation.
- Every animation uses the one curve of `MotionPosition`: it starts fast and ends slowly, `cubic-bezier(.2, .7, .2, 1)`. Only progress bars are linear.
- Every animation can be turned back. It goes back from where it is, in `MotionBackLength` of the closing length, so that nothing jumps.
- A slow machine keeps the lengths and drops frames or effects. An animation never takes longer because frames are late.
- Input works from the first frame of an opening window, menu or panel.

## Values

`MotionGet(Action, Percent, Reduced)` gives a row with the person's settings applied. `Motion<Action>Wait`, `Motion<Action>Length`, `Motion<Action>Scale` and `Motion<Action>Distance` are the same values as constants, for code that needs one at compile time.

| Field | Meaning |
| --- | --- |
| `Wait` | Milliseconds before the action starts. The settings do not change it |
| `Length` | Milliseconds of movement, 0 = at once |
| `Scale` | Size at the hidden end, in thousandths |
| `Distance` | Pixels at 96 DPI from the hidden place, away from the edge or button the thing belongs to |
| `Fades` | Whether it also fades |

`Percent` is the animation speed setting (`DWM_PROP_ANIMATION_SCALE`), from 25 to 200. Any other value counts as 100.

`Reduced` is true when the person turned animation effects off (`SPI_GETCLIENTAREAANIMATION`). Nothing moves or grows then; windows, panels and notices keep a short fade when they open, and are gone at once when they close. The compositor applies this to every `DWM_PROP_TRANSITION` request, so a program that sends one does not have to ask. What already moves when the switch is turned is in its final place on the next frame. `SPI_GETANIMATION` turns the movement of windows off as well, as programs expect.

`SPI_GETMENUSHOWDELAY` still answers programs with the stored delay.

## Helpers

`MotionBetween(From, To, Elapsed, Length)` gives a place on the way between two places. `MotionTimeAt(Position)` gives the time at which the curve comes to a position, so that an animation turned back can start there. In Explorer, `ShellMotion(Action)` is `MotionGet` with the person's settings.

A window that is restored while it minimizes, or snapped while it moves, starts from what is on the screen. The compositor scales the lengths of its own animations and of `DWM_PROP_TRANSITION` requests with the speed setting, so requests carry the unscaled length. A timer that waits for one uses `ShellMotion`.

## Themes

A theme that has this in its `plasmarc` gets the values of this page for menus and windows:

```ini
[LiberNT:Animation]
enabled=true
```

It can override one with `menu-open-`, `window-open-` or `window-close-` followed by `scale`, `duration` or `curve` (four numbers from 0 to 1), and with `menu-open-offset`. A theme without `enabled` and without these keys leaves windows without an opening animation; menus always have theirs.

## Refresh rate

An animation steps once per refresh of the monitor it is on. `DWM_FRAME_HEADER.Rates` lists the monitors with their rates. dwm paces each frame by the fastest monitor that the frame before it changed, and does not present a monitor on which nothing changed. When two monitors with different rates change at the same time, the slower one can hold the faster one back.

The taskbar that hides itself moves its own window. While it moves, a pool thread waits for the vertical blank of its monitor and posts one message per refresh (`base/shell/explorer/refreshtick.h`). At rest there is no thread and no timer.
