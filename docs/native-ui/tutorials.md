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
- **Show me** plays the action with a drawn hand and puts it back; **Do it for me** does it and keeps it. Both work in any open song,
  also an empty one: missing tracks, notes, loops and sections are added first. Each is one undo step.
- At the end it asks to keep or take away the tracks it added.
- Progress is a setting (`lessons.progress`): the number of the action reached, or done. Going on starts at the first action of that
  step (`resumeAt`). The list of tutorials says "Step 2 of 3".

## Adaptive explanations

- The arrows beside the explanation switch its format for the current step. The arrows below the step list still move through the tutorial.
- **Look around** has six authored formats for every action. **Hear it** plays or stops the open song with the regular transport. Choose
  **Try it** to see a goal with the pointer and action pictures out of view.
- **I'm lost** opens the pointer and offers a demonstration. **Why?** adds the reason for the action.
  **Show me once, then I do it** uses the existing hand and puts its changes back before hiding the cues for your turn.
- **Quick recap** appears in Tutorials from the next local calendar day after a checked step. It asks up to three short questions
  about the saved steps of one tutorial. Reveal the answers when ready.
- **Settings › Developer › Learning rounds** shows optional ratings. Each step is one round. Compare its explanations, choose
  **Prefer this** or **I didn't get it**, then use the regular step arrows to go on. Ratings require opt-in.
- **Learning data** in the tutorial or Developer settings explains the opt-in. The app keeps consent, aggregate counts by lesson,
  step and explanation, rewrite flags and the pending recap in `tutorial-learning.json` in the settings folder. The adaptive tutorial
  sends nothing. Chat and microphone are **Soon** and cannot take input.
- **Turn off** pauses recording, adaptation, recaps and export. **Delete data** removes the learning file, local training
  snapshot and their temporary files, and revokes consent.
  Existing tutorial progress still uses `lessons.progress`.

## Local explanations and chat

The app ships without a tutorial model engine. Written explanations work immediately. **Ask Qwen3.5-4B locally**,
microphone input and **Hard questions · Claude or ChatGPT · Off** show **Soon**. These controls are disabled.
There is no simulated answer, network request, automatic escalation or background model job.

### Provider contract

1. A future adapter for **Qwen3.5-4B** implements `ExplanationProvider` in `lessons/provider.h` and installs in
   `Runner::localTutor`. The slot starts empty. `ready()` is a cheap state check. Inference must run off the UI and
   audio threads. Complete each request once on the UI thread, with an empty reply on failure.
2. On entering a step, `Runner::stepIn` first shows the existing adaptive choice. A ready provider can suggest a
   different format for an unfinished action. A format already chosen for the step carries over between actions.
   The arrows still work while the model thinks. A manual choice, a new request, navigation or closing the
   tutorial invalidates stale replies. The regular check clock never requests inference.
3. `provider.cpp` builds an immutable snapshot. The local adapter gets the lesson, step, action, written choices
   and selected ID. Its sources are current tutorial copy and reasons, real tips from `tips::all()` with platform
   modifiers resolved, and referenced commands from `frame::Registry` with current shortcuts. A chat question
   also gets the other tutorials' action texts. A future adapter can retrieve relevant excerpts from this set.
   It has no song, live values, palette search results, learner file, tool callbacks or exam material.
4. A choice names an existing written ID. To write a new variant, the model orders two or three complete sources
   including a current variant, for example `["variant/text", "why"]`. The app renders those lines from the snapshot
   and adds a temporary Qwen choice to the arrows. This deliberately limits generation to source text. An unknown
   reference, a mixed choice and composition, or an overlong reply is rejected as a whole. A missing, busy or
   abstaining provider leaves the written explanation usable.
5. Only a ready local provider exposes the question field. **Ask** or Enter calls `answer`. The question is input,
   never evidence. The answer can cite one to three sources and scrolls inside the box. An unsupported answer
   yields a notice. Questions and replies are transient. No reply executes commands, changes a check, awards
   credit or becomes a recap answer.
6. `OutsideTutor::hardQuestion` is a separate interface for Claude or ChatGPT. There is no implementation,
   connection, credential access or call site. A future connection must be explicitly chosen and authorised
   independently of recording and training. Neither of those permissions allows data to leave this computer.

### Local training lessons

Open **Learning data** in a tutorial or **Settings › Developer › Tutorial learning data**. **Allow recording**
enables local feedback only. With recording on, **Export training…** opens a second disclosure. **Allow export**
authorises exactly one snapshot. Cancel, Escape and the default Enter action give no permission. Recording must
still be on at write time. Nothing uploads or trains automatically.

`LearningData::exportTraining` atomically replaces `tutorial-training.json` in the local settings folder.
The format is a variant-selection dataset for Qwen3.5-4B. Each row says how a written format worked for a step.
For example, the following row represents two successful action checks and one positive rating.

```json
{
  "schema": "tutorial.variant.v1",
  "model": "Qwen3.5-4B",
  "split": "train",
  "examEligible": false,
  "lessons": [
    {"lesson": "lm.lookAround", "step": "la.play", "variant": "points",
     "checked": 2, "lost": 0, "preferred": 1, "didNotGetIt": 0}
  ]
}
```

- Start from the shipped catalogue. Join `lesson` and `step` (first action's check ID) to the authored step.
  Use `variant` as the candidate label and the aggregate counts as evidence. Checks count actions, not people.
  Only known written IDs with at least one passed check qualify. Ratings alone and **Do it for me** never qualify.
- Never copy saved keys or arbitrary fields. Only fixed IDs and non-negative integer counts cross this boundary.
  No names, paths, dates, song content, questions, generated text, outside responses or recap copy are exported.
  There is no free-text export path. Adding one would require separate review first.
- **Training only.** Never use tutorial answers, variants, recaps or a split of this file as the model's exam.
  Keep independently authored evaluation questions and expected answers in a separate corpus. The exporter
  has no exam mode. Future dataset consumers must exclude this schema from evaluation. The app has no trainer
  or exam importer.

## How it is built
- `lessons.cpp`, `more_steps.cpp` and `film_steps.cpp`: the texts, nested: `LessonDef`, its steps (`PartDef`: title, icon, actions)
  and their actions (`StepDef`: check, title, body, fix, mustAct, rest). `LessonDef::steps` is all actions in a row, and the runner
  counts those; `partAt` says which step one belongs to. `{file.export}` in a text becomes that command's key now.
- `runner.h`: the state of the running tutorial, the checks of the first four tutorials.
- `adaptive.cpp`: local consent and counts. Step keys use lesson ID and the first action's check ID. Variants have stable IDs
  in `StepDef::variants`. An empty list uses shared plain text, pointer and practice choices. Add a variant by adding an
  `Explanation` with its ID, label, behaviour and copy. Add `why` and `recall` copy beside the variants.
- A newly passed action check adds one success for the visible explanation of that step. Already-satisfied checks and
  **Do it for me** earn no credit. Lost requests count separately from success and mark the step for rewriting, as does
  **I didn't get it**. Positive ratings are feedback only. A variant needs at least two recorded successes to compete
  on its smoothed success rate against lost requests. Adaptation is local to each step and uses no learner categories.
  Completing a step through a new check queues its recall prompt. The oldest pending date stays due until reviewed.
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

`fortuan_native_lessons_test --only words,course,mouse,mouseEmpty,mousePiano,look,alone0 --out DIR`

- `mouse`, `mouseEmpty`, `mousePiano` do every action only by pressing where the ring stands.
- `alone0` to `alone5` do Show me and Do it for me in six different songs.
- `flow` checks that a step goes on by itself inside and waits at its end, and that all rests once the pictures have moved; `pics` draws
  every picture at five moments on sheets.
- `slide` checks that the box never jumps, that its arrow is there first and that it comes to rest.
- `look` makes a picture of every action (`--tut melody`, `--theme light`, `--size 1100 700`) and checks that the box never covers the thing.
- `--engine` runs the levels with the real sound engine.

The adaptive CI group is `fortuan_native_lessons_test --only adaptive --out DIR`. It covers opt-in, local storage,
ratings, rewrite flags, check-based selection, the next local date, opt-out, deletion and tutorial controls at a small size.
A test-only provider holds replies to exercise fallback, source validation, composition, chat and stale responses.
Export checks cover the two permissions, cancellation, re-export, filtering, training-only metadata and deletion.
`fortuan_native_reach_test` also opens the separate export confirmation at all three window sizes.
