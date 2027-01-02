# Screen readers (Ilja's pick from the roast, 31 Dec 2026)

VoiceOver on the Mac, and Narrator, NVDA and JAWS on Windows, read Fortuan's controls: name, value, on or off, and what has the
keys. Linux (AT-SPI) is not connected yet.

## How it hangs together
- **A view says what it is**: `View::speak(Spoken&)` (core/ui/spoken.h). Button, Toggle, Dial, Slider, NumberField, TextField,
  MenuRow and the menus do it already, so a new control made from them is read out without any work. The name is the label, else the
  tooltip up to its colon, else the name of its command.
- **Things a view paints itself** (a track's volume, a clip, a note) come from `View::spokenParts()`: the same boxes the mouse
  tests (`tipParts`, `knobAt`, `actionAt`), with a role and a name. The song's are in arrange/spoken_song.cpp.
- **What is under the arrow keys** when a view has the focus but paints its own selection: `View::spokenNow()` ("Clip Bass, bar 5").
- **`ui::Reader`** (core/ui/reader.h) makes one flat list with parents from the view tree. `AppCore::wireReader`
  (core/app_reader.cpp) gives it what views don't know: names of the window's parts, song knobs, which buttons are on.
- **Mac**: platform/mac/reader_mac.mm, NSAccessibility. **Windows**: platform/win/reader_win.cpp, UI Automation.
- Notices are read out as they appear (`Window::onNotice`).

## What it costs
Nothing without a screen reader: the list is only made when a system asks for it. With one, at most ten times a second, and
only after a frame that changed something. No timer, no thread, no extra frames. `reader_test` holds both.

## Rules for new parts
1. Use the widgets. A control without words needs a tooltip; its first words are its name.
2. Painting your own controls? Fill `spokenParts()` from the boxes the mouse already uses.
3. `fortuan_native_reader_test --out DIR` writes every screen as it is read out (DIR/*.txt) and fails on a control without a name.
4. `--selftest-window` asks through the real system interface on Mac and Windows and writes `"reader"` into window.json.

## Keys
Tab walks the controls as always. The screen reader's own cursor (VoiceOver: Ctrl+Option+arrows, Narrator: Caps Lock+arrows) reaches
everything else. On something painted, such as a track's volume: Up and Down change it, Enter or Space presses it, Escape lets go.
