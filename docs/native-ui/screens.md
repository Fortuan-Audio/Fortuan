# Every screen its own sharpness

Ilja, 30 Dec 2026: Fortuan recognises the screen by itself, asks only when it cannot, says once that the screen is verified, and
a line that was picked as "one pixel" is as thick on every screen.

## Recognising a screen (`core/screen_find.cpp`)
The platform fills `ScreenInfo` (`Host::screenInfo()`): maker and model code, name, EDID where the system gives it, real size,
built in or not, and whether the system rescales the picture. A screen never says where its red, green and blue dots stand, so:

1. `res/screens/oled.txt` (OLED models by code) and names of newer models in the code.
2. `res/screens/lcd.bin` (18,300 LCD models), a Mac's own LCD, or the technology a DisplayID 2 block names.
3. QD-OLED's colours. A few LCDs with quantum dots look alike, so this is only *likely*: the setup still asks.

Both lists come from linuxhw/EDID by `tools/native-app/make_screens.py`. Nothing about the screen leaves the computer.
Run over the whole collection (143,283 readouts), 92 % get a kind, 8 % stay unknown; codes used for LCD and OLED alike are left out.

| | Reads |
|---|---|
| Mac | CGDisplay numbers and size, `IODisplayEDID` (Intel), `IOAVServiceCopyEDID` (Apple Silicon, private, looked up at run time and not needed) |
| Windows | QueryDisplayConfig, EDID from the registry |
| Linux | `/sys/class/drm/*/edid` |

## What follows from it (`frame/screens.cpp`, `core/ui/screen_profile.h`)
- **Size**: each screen keeps its own `look.zoom` (`screen.own`). A new one gets the same real size as the screen picked last, 8 %
  smaller on a laptop, in steps of 1/8 device pixel a point.
- **Never tiny** (Ilja, 31 Dec 2026): without a pick elsewhere the usual size leaves the screen's height 1080 points (4K pixel by
  pixel: 200 %). No size goes under the one that leaves 1800 (4K: 125 %). Every reset (Default in Set up again, the arrow, reset
  all, Cmd/Ctrl + 0) gives the usual size, not 100 %, and a smaller size saved before is replaced by it.
- **While the slider is dragged** everything behind is sized at once; Settings keeps its size until the mouse lets go
  (`Window::holdSize`).
- **Lines**: `hairline()` in `core/ui/sharp.h` is a whole number of pixels; `hairlineLight()` makes good what rounding adds or takes.
- **Verified**: said once per screen, never when the system rescales the picture, because then no pixel is exact.
- **Rescaled**: the note and Settings name the resolution the screen shows pixel by pixel (`ScreenInfo::sharp`, a Mac: "1440 x 900").
- **A size that cannot be** (289 x 21 mm, or 16 x 9 cm for the shape) is not believed: the other field of the EDID, else the usual
  size (`readEdid`, `density`).
- **Own choice**: Settings > Look > Screen, and a setup question when the screen is not known.

## Drawing per dot
Simulated (S-CIELAB, geometry assumed): on QD-OLED, separate places for red, green and blue halve the colour fringe of white text and
take three quarters off white rings. On LG's OLED white text gets worse, on an LCD there is nothing to gain. So only QD-OLED will get
it, after its real dot places are read from a close-up photo. Until then everything is drawn plainly on every screen.

## The fringe filter (Ilja, 2 Jan 2027)
Settings > Look > Screen > QD-OLED colour fringe filter: Off (always the start), Soft, Medium, Strong. Finding a QD-OLED never
switches it on. It works on the finished picture (`Window::present`, `core/ui/dot_filter.h`): green is dimmed where the pixel
above is darker, red and blue where the pixel below is darker. Flat areas are untouched and nothing gets brighter. It does
nothing on other screens, on a rescaled picture or in HDR. It costs one small shader pass a presented frame while on; not yet
timed on a Mac or seen on a real QD-OLED.
