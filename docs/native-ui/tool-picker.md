# Tool Picker

Ilja, 28 Dec 2026: "hold middle click or any other modifier, and then all your tools appear above your cursor in like a circle around it,
so you don't have to travel your mouse that far". Code: `native/app/picker/`. Test: `fortuan_native_picker_test --out DIR` (with pictures).

## What it does

- **Hold the middle button** (or any other button, a key with a button, or a key you hold): the tools stand around the pointer. Let go on one: it is
  taken. Let go in the middle: it stays open, and a click takes one. A quick flick in a direction works before it is drawn.
- **The middle once more**, while it stays open: the tool before this one. The middle says so: "Back to Pencil". Only where the picker holds a tool.
- **It follows the place**: pickers made for the notes or the Mixer (`Place`) win there over the one for everywhere, on the same button.
- **Several pickers**, each with its own button or key, shape (half circle, circle, compass, fan, two rings, honeycomb, grid, column, row),
  labels, look and size. It comes with Tools, Notes, Mixer and Device (all four the middle button), Mix and edit, and My buttons (no button yet).
- **Solo, Mute, Record arm** open the tracks as a list in their own colours, in the order of the song. A slide with the left button over the
  boxes switches several. Volume, tempo, any dial: a slot that is slid up and down.
- **Steps** (2 Jan 2027, Ilja: "any macro, basically"): one slot does up to 12 things in their order, a dial put at a value too. All of it is one
  undo step. A step that can do nothing now is passed over; after a question on the screen or another song the rest is not done. Kept in the
  slot's id (`steps:`, a line each), so nothing else of the format changed. Called Steps because a macro here is a macro dial or a macro key.
- **Solo, Mute, Record arm "Under pointer"** (how `here`): the track the picker was opened over, at once. Resting on the slot still opens the
  list; over no track it is the list. The Mixer's picker comes with it.
- **Over a device** its first 8 dials stand around the pointer, in the order macro dials and the Push have them (`dial:1` ...; `Place::Device`).
  The value is a bar along the slot's edge in the colour of its kind; pull the slot up or down: the others fade and the number stands in the middle. A device in a window of its own has no ring yet.
- **Tool Bar** is what the older way is called: the tool buttons in the bar, with left, right and added mouse tools
  (arrangement.md, "More mouse tools"). It works as before, beside the picker. Ilja, 28 Dec 2026: "we will have toolbar as standards, and then you
  can turn on logic style or click tools". The setting `arrange.toolWay` (`ArrangeScreen::setToolWay`, `tools.cpp`): empty = Tool Bar; `logic` = one
  tool for a click, one for Cmd or Ctrl + click (Marquee at first), the right button is the menu and its pick is gone from the bar; `click` = every
  click has its own (added: Cmd + click Marquee, Cmd + right click Scissors, Shift + right click Eraser). Each way keeps its own tools
  (`arrange.toolWay.<way>`), so turning one on and off again changes nothing. A button that an added tool has already stays with that
  tool until "Use it here" is pressed.

## Changing it

- **Settings > Shortcuts > Tool Picker** (command `picker.page`, also "Tool Picker…" in the tool buttons' menus; `frame/settings_picker.cpp`): a picture of
  every picker, and for the chosen one its button (press it on the field), shape, names, look, size and when it shows.
- **Edit slots** (command `picker.edit`, or let go on an empty slot; `picker/edit.cpp`): the picker stays where it opens. Drag a slot onto another
  one: they change places. Drag it out: gone. The tray beside it is dragged or clicked into a slot. Every step has an undo until it closes.
- **Steps** beside Map: what the slot does is the first step. While that slot is chosen its steps stand beside it, and the tray, Any command and Map add
  to them. Drag a step by its number, drag its value sideways, or press the target to take the dial's value of now. A click on a step's way changes it (Toggle, On, Off; selected track, under the pointer, all). What opens a list can't be a step.
- **Watch me** in the step list: edit mode goes, the app works as always, and each thing done becomes a step (`picker/watch.h`): a command, a tool, Mute, Solo and
  Record arm of a track, a dial with where it was put. Stop brings edit mode back. Moving clips and notes is not watched: that belongs to one place of one song.
- **Map**: a cable from the slot to the pointer. What it can take lights up with its name; a click takes it and does not press it. Then two or
  three small drawings ask how it should work, where there is more than one way. A click elsewhere leaves the first.

## All pickers (`Feel`)

Ilja's pick, 28 Dec 2026: `SH1.3.2 SL1 LB1.1.1 SZ1 MO1 PT2 MD2 PK3 WD1 TR1 MP1`, and "Let's add all of the shapes and the settings. They're all
good. The main one will be the half circle." So his line is how it starts, and every other choice is on the page:

| Setting | Choices, the usual one first |
|---|---|
| Opening | Spring out, Unfold, Pop, One by one, None. Reduced motion is always None |
| Pointing | Lift, Fill, Line, Edge |
| Middle | Name, Dot, Tool (what a click there brings), Cross (a click there only closes) |
| Pick by | Both, Let go, Click, Pass through (going out over a slot's edge picks; never a slot that opens more) |
| Track list | List, Fan (beside round pickers, up to 16 tracks, else a list), Columns |
| Map asks | Drawings, Words, Nothing |

A new choice: a value at the end of its enum, a line in its list (`model.cpp`), its drawing on the page. `testFeel` goes through all of them.

## Files

| File | What |
|---|---|
| `model.h` | the pickers as data and as text, in one setting, `picker.sets`; `picker.wheel` = `picker` or `move` |
| `layout.h` | where each slot stands and what a point means. Sums only, no window |
| `actions.h` | what a slot shows (`face`), is (`kind`) and does (`run`), its lists, its ways (`hows`) |
| `control_at.h` | which control is under a point, and pressing it later |
| `layer.h` | `Board`: one picker laid out and drawn (also the pictures in the settings); `Layer`: it moving |
| `picker.h` | `System`: the gesture. `AppCore` hands it every press, move, scroll and key first |
| `watch.h` | `Watch`: what is done in the app becomes steps |
| `edit.h` | `Editor`: edit mode, the tray, the cable, the question |

## What the cable finds (`controlAt`)

The first that answers:

1. `View::actionSpots()`: buttons a view paints itself. Track headers and Mixer channels name Mute, Solo and Record arm as
   `track:solo:@<track id>`; anything else is `spot:<name>` and is pressed where it stands.
2. `View::cmd`: the command of a button.
3. A control of the bars (`ArrangeScreen::findControl`), as its command where there is one, else `bar:<id>`.
4. `View::knobSpots()`: dials and faders, `knob:<pid>`.
5. Any view that looks like a button: `ui:<window>|<its words>|<number>`. It works only while that button is on the screen; the slot is dim else.

**A new view with buttons of its own** needs `actionSpots` (or `cmd`), and it can be mapped. Nothing else.

## A new kind of slot

1. A short id in `model.h`'s list (`word:<id>`). Settings of a newer version are kept as they are, so an old app shows it dim.
2. `Actions::face`, `kind` and `run` in `actions.cpp`; `list` if it opens one; `hows` if it can work in several ways, the usual one first.
3. A drawing for each way in `drawWay` (`edit.cpp`), a place in the tray in `groups()`.

## A new shape

1. A value at the end of `Shape`, a line in `shapes()` (`model.cpp`): id, name, usual number of slots.
2. Its places in `layOut` (`layout.cpp`). Slots count from the left, clockwise, so that a tool keeps its direction from shape to shape.
   `testGeometry` checks each shape in every corner: all on the screen, none over another, the middle free.
3. Its small drawing in `drawShape` (`layer.cpp`).

## Never stuck

- The middle of the picker is where the button went down. It never moves, not at the edge of the screen either: the slots turn or move instead.
- Every press that opens it owns its release, also after the picker has gone (`fEat`), so no half click reaches the song.
- It closes with nothing picked at: Escape, a right click, another program in front, a dialog, another song, another window size, the end of the app
  (`lost`, `cancel`, `alive`). The key that held it does nothing until it comes up (`fSpent`).
- Edit mode puts back what is in the hand when the keyboard goes to another program (`letGo`). The picker's own button does nothing over it.
- A mapped button whose window is closed does nothing, and says "not on screen". It is found again by its words, never by a kept pointer.
- It asks for frames only while something moves (docs/perf/cpu-rules.md). Pointing at another slot draws those two again; the cable, the outline and
  what is dragged are drawn over the finished picture (`paintOverlay`). `fitTo` returns at once for the same size: it is called on every layout.

## Fits the user's own hands (31 Dec 2026)

`mice/hands.h` says whether there is a mouse or only a trackpad, and what the mouse's extra buttons are called. It looks when
the app starts and comes back to the front. `ui::triggerName` uses those names ("Back button" instead of "Side button 1").
On a trackpad alone the pickers of a new app open with Q held (there is no wheel button); a tap of Q still does Q's command.
Pickers the user has set themselves are not touched. The setup screen's "Opens with" does not read this yet.
