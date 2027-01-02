# Tutorials, the ? menu and pointing at things

Ilja's picks of 26 Dec 2026: HM3 HJ1 PT1 BX1 TX2 MK3 DM4 EN2 PR3 WH3 LS2 (the picker's codes) and ten new tutorials.
Code: `native/app/lessons/`, `native/app/arrange/tutorial.cpp` (pointing). Test: `fortuan_native_lessons_test`.

## What it is
- **? button** (`help.menu`, help_menu.cpp): a small menu under it. A search (tutorials and short films by name, then commands, then
  tutorials and films by what they teach; Enter takes the first), two doors (Point at things, Tutorials), and Keys / What is new.
- **Point at things** (`help.tutorial`, F1): the app keeps working. A card at the pointer names what is under it, with its key and its
  value now. Esc or the chip at the top ends it. The words are the tips themselves (`tip`, `View::helpAt`), so a new button needs only its tip.
- **Tutorials** (`help.lessons`): one window with all 18 tutorials (the first, "Your first sound", starts by itself for a newcomer, setup.md) by goal, and the short films (tips.md) under them. `help.tour` starts
  Look around.
- **A tutorial**: a few steps, each with 1 to 4 actions. A step is what you learn and one stop in the list; an action is one thing
  to do, with its own check (start and stop are two actions of one step).
- **The box** stands beside the thing and never covers it. Box and arrow are one shape with one blue line around it (green when done).
  To the next thing it slides in about half a second: the arrow goes first, the box follows, the ring fades over (`Guide::aim`,
  `glide`, `show`; at once with Fewer animations). A ring marks the thing, green shows the result, a chip says what the hand does
  if it is not a plain click (Double-click, Right-click, a key).
- **The list at the side** of the box names the steps, each with its icon. Yours is open and shows its actions; done ones are ticked.
  A click goes to that step.
- **Pictures**: each action of the step has its own, side by side. Yours moves, done ones get a tick. Under them one line, and a live
  line with the value it checks.
- **The meter**: where a value has to be reached, a small bar with a green part shows how much is missing.
- **Going on**: inside a step the next action follows by itself, after its tick has been seen (and the result heard), never while the
  mouse button is held or a menu is open. From step to step only by the **arrows**. They are never greyed out; the right one turns
  green when the step is done. After the last step comes the end.
- **More ways, Still lost, Try alone** (round 1, `help_ways.cpp`): the two small arrows beside the title say the same step another
  way (Picture, Steps, Hand, Map) and never move the lesson on; the last way picked is kept. **Still lost?** asks can't find it,
  can't hear it, what's that word, or mine looks different, and helps at once. **Try alone**, at the end, runs the round again with
  the help hidden; Help brings it back for that action. Where somebody got lost stays on this computer (`lessons.lost`).
- **Show me** plays the action with a drawn hand and puts it back; **Do it for me** does it and keeps it. Both work in any open song,
  also an empty one: missing tracks, notes, loops and sections are added first. Each is one undo step.
- At the end it asks to keep or take away the tracks it added.
- Progress is a setting (`lessons.progress`): the number of the action reached, or done. Going on starts at the first action of that
  step (`resumeAt`). The list of tutorials says "Step 2 of 3".

## How it is built
- `lessons.cpp`, `more_steps.cpp` and `film_steps.cpp`: the texts, nested: `LessonDef`, its steps (`PartDef`: title, icon, actions)
  and their actions (`StepDef`: check, title, body, fix, mustAct, rest). `LessonDef::steps` is all actions in a row, and the runner
  counts those; `partAt` says which step one belongs to. `{file.export}` in a text becomes that command's key now.
- `runner.h`: the state of the running tutorial, the checks of the first four tutorials.
- `Work` (one per check name): `check` done or not, `live` the live line, `place` where and how the hand does it, `fix` does it,
  `prepare` adds what is missing, `enter` when the action begins, `leave` when its step is left (last action first).
  `first_steps.cpp`, `more_steps.cpp` and `film_steps.cpp` fill them.
- `Place`: the ring `r`, `act` (Click, Twice, Drag, Draw, Right, Sweep, Keys), `by` for a drag, `hold` where to grip, `ghost` the green
  result, `type` text to type, `around` a menu it stands in, `first` what has to happen before ("First open the clip").
  `place` is asked again and again, so a step with several presses returns the next one each time.
- Helpers in `places.cpp`: a bar button, a track header, a device's dial, a clip, notes, an empty place, menu rows, adding a track or an
  effect; `helpPlace` for a command without a button. A place under the open note editor turns into closing the editor first.
- `pics.cpp`: the pictures, one line for each check in `table()`: a scene (a button of the transport, a dial and its curve, notes to
  place, a right-click ...) with its words and values. `drawPic` draws moment p from 0 to 1; a card shows it twice, then it stands.
- `guide.cpp`: the box and the marks, a whole-window layer that lets clicks through. `hand.cpp`: the hand.
- Checks run every 0.15 s through the box's `wakeAt`; nothing moves while nothing changes.

## A new tutorial
Add it to one of the three text files: id, title, minutes, goal, then its steps and in each 1 to 4 actions. Add its `Work` entries.
- A step: 2 to 4 words (22 characters at most) and an icon from `core/ui/menu_icons.cpp`.
- An action: a title of 20 characters at most and one line of 92 at most. The search reads both.
- `rest` is .9 seconds; more (1.5, 2.5) for what has to be seen or heard before going on.
- A step never opens with an action that is right by default (Stop, Solo off). One that is right before all its green places are
  filled comes last in its step.
- What an action opens or switches on and no later action switches off gets a `leave`.

It works in an empty song, a song with one piano track and a normal song; the ring stands where that very press does the step. Then run:

`fortuan_native_lessons_test --only words,course,habits,mouse,mouseEmpty,mousePiano,look,alone0 --out DIR`

- `mouse`, `mouseEmpty`, `mousePiano` do every action only by pressing where the ring stands.
- `alone0` to `alone5` do Show me and Do it for me in six different songs.
- `flow` checks that a step goes on by itself inside and waits at its end, and that all rests once the pictures have moved; `pics` draws
  every picture at five moments on sheets.
- `slide` checks that the box never jumps, that its arrow is there first and that it comes to rest.
- `look` makes a picture of every action (`--tut melody`, `--theme light`, `--size 1100 700`) and checks that the box never covers the thing.
- `--engine` runs the levels with the real sound engine.

## First rounds (2 Jan 2027, lessons/path.h)

Eight short tutorials in a row for somebody new: first sound, first beat, faster and slower, a bass line, your own sound,
from loop to song, levels, save and export. The order follows what the welcome pages were told (`you.knows`), and one grey
line ties a term to it. Help fades: a hand shows the move the first time, a ring the second time, and from then on the
marks wait for Help or eight quiet seconds. Arrows between explanations and "Still lost?" work in every round; "Try alone"
in the first five.

## Friend test (lessons/report.h)

Each action notes on this computer how long it took, presses away from the marks, pauses over 20 seconds, "Do it for me",
giving up and "Still lost". "Tutorial report" at the end of the Tutorials list shows the hardest steps first, with Copy.
Teach mode (Settings, Developer) adds "Like" beside the ways of explaining and a line for the step in one's own words.
Nothing is sent and no song, voice or chat is in it.

## Asking (help_ways.cpp)

"Still lost?" > "Ask a question" opens the Engineers window. It is told which step the person is on. Three questions are
answered from the lesson itself, without any AI; anything else goes to the AI the person set up.

## Asking by voice (ai/speech.h, ai/speak_button.h)

"Speak" beside the assistant's field: press, ask, and the words stand in the field. Nothing is sent until Send. It stops by
itself after a pause. Whisper base reads the sound on this computer (about 85 MB with ONNX Runtime, downloaded once).

## After the first day (lessons/habits.h)

- Warm-up: at a later start, a small card offers the last action done by hand, without help, about 30 seconds. Once a day;
  after two "Not now" it stays away.
- Words I've met: in the Tutorials list. A word shows its place in the app.
- Pause after 1, 3 or 5 actions, and Quiet view (all but the step is dimmed, everything can still be pressed): in the
  Tutorials list. Both off as standard.

## Say it back, and the door from another program (lessons/report.cpp, lessons/coming.cpp)

- In teach mode a friend writes the step in their own words at the end of a tutorial. The report lists each sentence with
  **Make card**. A kept card (`lessons.cards`) stands at that tutorial's start as "A beginner said: ...", on that computer.
  To put a good one into the app for everyone, send the report text and it is added by hand.
- **Coming From Another Program** (`help.coming`, also in the Tutorials list): one page for the program somebody knows:
  their words, the keys now, a press to take that program's keys (`keys.set`), and opening its projects. Setup opens it at
  its end for "Yes, I use a DAW".
