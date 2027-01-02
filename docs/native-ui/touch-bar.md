# The Touch Bar

Ilja's picks (26 Dec 2026): TB2 "the Touch Bar shows the song, drag to move the playhead", then the further pages:
SG3 TP2 DG2 VL1 LA1 DV1 PR1 SM3 NT1 PB1 AU3 LK3 AB3 MC1, and in words what Fn shows. For the 2017 15-inch MacBook Pro that runs
Fortuan's own system (tools/own-system), and for every MacBook Pro with a Touch Bar on macOS. The code is `native/app/touchbar/`.

| File | What |
|---|---|
| `strip.h` | the way to the glass: show a picture, take touches, send a key, change a light. Knows nothing of what is shown |
| `t1bridge.cpp` | that way on Linux: T1Bridge's socket `/run/t1bridge/touchbar.sock` (github.com/standardagents/t1bridge, docs/interfaces.md, hardware IPC version 1) |
| `slide.h` | the slider under a finger |
| `strip_mac.mm` | that way on macOS: Apple's NSTouchBar, one item over the whole width |
| `strip_none.cpp` | Windows, the web: no strip |
| `bar.cpp` | what always stands there, the list of pages, the lock, what Fn shows |
| `place.cpp` | which page belongs to what the person works at |
| `page.h`, `pages.cpp` | what a page is; the pages by name; the jump that waits for the next bar |
| `cells.cpp` | a page that is a row of buttons or faders: only cells that hold something else are drawn again |
| `song_page.cpp`, `fader_pages.cpp`, `row_pages.cpp`, `stage_page.cpp` | Song; Volumes and Device; Launch and Presets; Stage and Notes |

A new page is a `Kind`, a name in `pages.cpp` and a class with `changed`, `paint` and a hand (`down`, `move`, `up`, or `touch`
for several fingers). It draws in points (the bar is 30 high) and never learns where the picture goes.

## What always stands there

Esc, Play, Record, the button with the list of pages, the page, volume, screen light, key light. While Live is on (Ilja, 27 Dec 2026: "with countdown and
a live on escape. You don't need the escape button when you're in live mode anyway"):

- The red sign LIVE stands where Esc was (`kLiveSign` and `kOnAir` in bar.cpp). A touch does nothing; held for one second it is
  one Escape, because the 2016 and 2017 MacBooks have no other Escape key.
- At the right end the countdown (`leftWords`): "4 bars left", or "Drop in 2" while a part waits. Counts, or bars when it is more
  than one. The Stage page says the same itself, so there it is not shown.
- The lock: a touch shuts the page, Play, Record and Fn; the sign's Escape and volume still work; held for one second it opens.
  It is open again after Live.

**Volume, screen light, key light** (Ilja, 27 Dec 2026: "hold and slide just like in a normal touch bar, as well as press up and
down"). A short touch on the left or right half is one of 16 steps down or up, when the finger comes up. A finger that moves 3
points or stays 0.35 s opens a slider under itself, with the handle where the finger is; lifting closes it. The line under each sign shows
how much it is. They work while the bar is locked. The lights go in steps that look even (the square of the place), and
the screen never goes out altogether. How bright they are is read from `/sys/class/backlight` and `/sys/class/leds`.

**Fn** shows buttons for Fortuan (`Bar::doings`, others in Live), and at the right end one that shows F1 to F12 until Fn is let go.

**The page follows** what was opened or clicked last: Mixer, Volumes. Browser, Presets. Devices, Device. Note editor, Notes.
Tracks, Song. In Live and while the Stage window is open: Stage. A page picked by hand stays until that changes. It never
changes under a finger.

## The pages

- **Song**: the parts' names, the clips of every track in its colour, the loop, the playhead. What has been played is darker.
  Under a finger the 16 bars around it spread over the width, and the place under the finger stays where it is. A touch goes to
  the bar there, a slide to single beats. Stopped at once; playing at the next bar line, with a yellow line until then (a jump
  carries what the frame came late, so the beat has no step). Stop takes a waiting jump away. While recording and in Live it only shows.
- **Volumes**: a small fader for each track, ten at a time, with arrows when there are more. A slide moves the volume by as much
  as the finger, a tap mutes.
- **Launch**: the parts. A touch goes on there at the next bar, and it blinks until then. In Live it is a click on the part.
- **Device**: the main dials of the selected track's device. The button at the left goes to the next one.
- **Presets**: slide through the names, a touch loads one (one step to undo).
- **Stage**: the part, how much of it is over, the bars left, what comes next. Touching it does nothing.
- **Notes**: two octaves for the selected track, several fingers, a slide plays on. The strip feels no strength: every note has the same.

## macOS

macOS keeps its own Esc at the left, its own volume and brightness at the right, and decides itself what Fn shows (System
Settings > Keyboard > Touch Bar Settings). So there Fortuan has about 685 points, no Esc and no volume of its own, and the list of
pages has one more entry, Commands, with the buttons that Fn shows elsewhere.
In Live the sign is asked for in the place of Esc (`escapeKeyReplacementItemIdentifier`). As long as macOS does not show it there,
it stands at the left of Fortuan's own part.

## When it is there

On macOS whenever Fortuan is in front and the Mac has a Touch Bar. On Linux with `FORTUAN_SYSTEM=1` (the system's session sets it), or for trying with `FORTUAN_TOUCHBAR=<socket>`. T1Bridge lets one
program draw at a time, and its own keys (`t1-touchbar.service`) are there first: Fortuan asks for the bar, and stops that
service if it gets no answer within 1.5 s. The session starts the service again when Fortuan has ended, so there is always an
Esc key. If the service goes away, Fortuan tries again after 0.5 s, later every 30 s.

When the screen goes dark, `fortuan-awake` writes `$XDG_RUNTIME_DIR/fortuan.dark`, and the bar goes black too. The first touch
then only brings the picture back.

## Cost

No loop and no timer of its own. The bar is compared with the app's own frames, at most 60 times a second, and only the part
that changed is drawn and sent. Levels and dials are looked at 30 times a second while something plays. The song without its playhead is one kept picture. The playhead moves in whole pixels, so
in a long song most frames send nothing.

## No waiting under a finger

Ilja on the real MacBook, 27 Dec 2026: "a bit laggy compared to the native MacBook OS". A picture goes to the glass over USB, the
kernel waits for the chip's answer, and T1Bridge hears no finger meanwhile. So what counts is how much is sent and how many wait:

- Only the parts that changed are sent, each as its own rectangle (`SkRegion`). Before, one rectangle was put around all buttons,
  so every touch on one sent the whole bar: 130,200 pixels; now a button is about 8,900, a slider's move 1,600.
- One picture is on its way at a time. A second one waiting in T1Bridge would be old when it is shown.
- What a finger changes is drawn at once; the limit of 60 a second is for everything else.
- An open slider is moved by the strip's own thread (`Strip::slide`), which also sends the light: it does not wait for the
  window. The test measures under 1 ms from the touch to the picture that is sent, while the app does nothing for 40 ms.
  What USB and the chip take after that is only known on a real one. The pages and the start of a slide still go through the window.

**A button lights before the window knows** (30 Dec 2026): the bar tells the strip where its buttons are (`Strip::pressable`),
and the strip's own thread lights the one a finger lands on. The window may still be waiting for the display (up to one picture,
16 ms) or be busy with a heavy one.

**What the glass takes** is measured on every start: three seconds after the bar is there, the picture that stands is sent again,
whole and as one button, 24 times each, unseen. Help > Performance report shows the middle and the worst time, and how often a
finger is reported. Only a real Touch Bar gives real numbers. They decide what comes next:

- whole picture well under 16 ms: the glass keeps up with 60 a second; what is left is on the way of the finger.
- more: the way through T1Bridge and the kernel driver is too slow, and both get replaced by our own (below).

**Read in T1Bridge, not yet repaired**: its service does everything on one thread. While a picture goes to the glass it reads no
finger, and of the reports that gathered meanwhile only the last reaches Fortuan, so a very quick tap during heavy drawing can be
lost. Our own service would read fingers on a thread of their own and keep every report.

## Checks

`fortuan_native_touchbar_test --out DIR` runs the pages and the buttons, then a pretended T1Bridge that speaks its protocol, and
writes pictures. The 2017 MacBook showed an older version of it (before 27 Dec 2026).
