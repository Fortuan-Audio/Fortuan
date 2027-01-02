# Setup of a new app

Ilja's picks, 28 Dec 2026: a short card beside the part of the app each question is about. Code: `native/app/setup/`. Test:
`fortuan_native_setup_test --out DIR` (with pictures). Command: `help.setup`, "Set up again…" (Help menu and Settings).

The card is never taller than the window: the questions scroll, and Back and Next stay under them. A card that grows by
itself is stood anew at once.

## When it opens

- On the first start of a new settings folder only (`AppFrame::newcomer`). Whoever has the app already is not asked.
- The stored setting `setup.done`: empty = never begun, `open` = begun, `done` = finished, skipped or closed. A setup left in
  the middle (the app was quit) comes back at the next start, unless a song is brought back.
- A start with a song to open (or one brought back) does not open it.

## Welcome pages (first start only, 2 Jan 2027)

Before the questions, up to three pages (`Setup::kWho`, `kKnow`, `kHear`):

1. "Made music on a computer before?" Never / A little / Yes, I use a DAW. Nothing is picked for you. "Yes" goes straight
   to the questions; the answer is kept in `you.level`.
2. "What do you already know?" Play an instrument, read music, comfortable with computers, DJ (`you.knows`).
3. "Press a pad. Do you hear it?" Eight drum pads, also on the letter keys. "No sound" shows the output choice and Test.

"I hear it" leads to the small signs (below), and their "Start" skips the four questions: compact header, example song kept, and the tutorial "Your first sound"
(`lm.firstSound`) starts. "Set up again…" never shows these pages.

## Small signs (first start, 2 Jan 2027)

One page, "Small signs to know" (`Setup::kSigns`, `setup/signs.cpp`): what the app says without words. Each row is a real
control of the app, so it does here what it does everywhere, and a row one has tried gets a tick (its place is there from
the start; nothing has to be tried).

| Sign | What one can do on the page |
|---|---|
| Corner mark | Right-click the button (a trackpad alone: "Two-finger click"): a real menu opens and says what it is |
| Small arrow | Click: a real list opens, the pick stands on the button |
| Dials and numbers | Drag up or down, Shift for fine, double-click puts it back, a click on the number types it |
| Hint line, in top bar | Point at any sign: the small line reads it, as the grey line of the top bar does |
| Dashed and grey | What is planned (soon.md) |
| Undo | Its key as it is set now |

Until a button with a corner mark was right-clicked once (on this page or anywhere), the hint line adds "Right-click: menu"
to every such button whose tip does not say it already (`ui::cornerHint`, the stored `you.corner`).

When it shows: somebody new gets it after "I hear it" (sound first), and its "Start" begins the first tutorial. A DAW user
gets it right after "Yes, I use a DAW", before the questions. The last page has "Small signs" to see it again, also in
"Set up again". A new sign is a row in `Signs::Signs`; keep the page without scrolling (`setup_test` holds that).

## The first start

- The app lies over a small example song (`setup/example.cpp`), counted as a new song nobody touched.
- It starts nearly empty, and each question "builds up" a part: the middle of the app and the track headers come first, then
  the bar over the tracks, then the foot.
- A line goes from the card to the part it is about. A dashed line goes from the pointed question to the button that
  changes it later, which shows through the cover.
- Done, Skip and the X put an empty song in its place. "Look around" then starts the tour.

## The questions

Four, in three groups: You (what was used before, theme), Song (track controls and layout; tools and where notes are
written), Sound (speakers and microphone). Each shows its main choices only. "More choices" adds the rest under its own
heading, one group at a time. Every option is a setting the app has anyway (`Option::writes`), so an answer and a change in
Settings are the same thing. Picking takes effect at once.

On top of a question stands a large moving picture with its parts named (`setup/stage.cpp`). The pointer on an option plays
it there; the app itself changes only on a click (Ilja, 31 Dec 2026: hovering must not move big parts around). The card
glides only a little between pages, and the line to its part is bright on a new page and then quiet.

## Sound

The first start picks by itself (`SoundPage::autoPick`, `deviceScore` in `core/sound_rank.cpp`): an interface first, else
what the computer plays through; never a Bluetooth microphone. It switches ranking on and ticks nothing that passes sound
through other software. The card says what plays and records and why, so there is often only Next. Under it: the switch
"Switch by itself, by rank" with both lists, or with it off the two rows of choices. Picked by hand twice over a higher
ranked device, a device moves above it (`SoundPage::learnPick`). Whoever has the app already keeps their choices.
Nothing about devices leaves the computer.

Beside Test: two level meters, Out (the tone as it leaves, engine status `tonePeak`) and In (the microphone, opened with Test). They move only while the tone plays.

## Set up again

The same card, without the example song and the covers. Its first page, "Keep your settings?", lists by name each setting
that differs from a new app, with two choices: Yours (picked from the start) and Standard, each with its drawing and word.
Before anything goes back, a settings backup is made ("before Set up again"); if it cannot be saved, nothing is reset.
Nothing differs: the questions come at once.

Asked for (Help menu, Settings): Next leads to the four questions. Opened by itself for an app already in use
(`seeSetupOnce`): one button, Done; with nothing differing it does not open.

## Size and place (Ilja, 31 Dec 2026)

Everything of a page is seen at once: the card is drawn larger on a large screen and takes up to three columns before it
scrolls. Only the middle scrolls; the buttons at the foot are always on the screen. The card can be dragged by any empty
part; a new page brings it wholly back on the screen. `setup_test` (testAllAtOnce) holds this at six screen sizes.

## Adding a question

1. A row in `setup/items.cpp` (`make()`): id, name, options (value, label, the settings each one writes), the default, where
   it is changed later, the button for that (`spot`), and `when` if it only counts after another answer. Put the id in a step
   (`steps()`) or a chapter of "More" (`chapters()`). A setting that writes more than plain values needs its own case in
   `valueOf`, `choose` and `putBack`.
2. A drawing per option in `setup/pics.inc`, keyed `"item=value"`. Themes, sound cards and "Notes open" draw themselves.

A drawing is made of shapes in a box of 32 x 22 points, one a line:
`kind|line width|strength|colour|dashes|x y scale|path`.
Kinds: `l` line, `q` quiet line, `a` accent line, `s` solid, `f` faint solid, `A` accent solid, `t` text (the path field is
`x y size words`, x = the middle). An empty field takes the usual. The colour is hex or `bg`. The path is an SVG path.
`setup/pics.cpp` reads them.
