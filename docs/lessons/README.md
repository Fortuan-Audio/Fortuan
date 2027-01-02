# Lessons travel

Ilja, 2 January 2027: what we learn in one part of Fortuan should be found by the other parts, adapted, and tried there, even
when the parts are different. The first case: sliding a finished picture came from the 3D page and made scrolling in the real
app lighter (18.4 to 11.2 ms a frame, PR 2343).

## Why that one worked

Six things, and they are the whole method:

1. The 3D page knew which of its fixes mattered, because it switched each one off in turn.
2. It sent the traps along, not only the trick.
3. It sent its check along (scroll away and back, compare with a whole redraw, 0 pixels differ).
4. The app measured again in the new place, old and new, and did not trust the page's numbers.
5. One half was left out: stretching while zooming blurred the song to save a millisecond.
6. The trick changed shape: tiles in the page, one picture used round in the app. The reason it works stayed.

## A card

`docs/lessons/cards.json`, one entry per lesson. Plain words, short.

| Field | What it says |
|---|---|
| `for` | the situation, so another part can see itself in it |
| `trick`, `why` | what to do, and the reason it works (the reason is what travels) |
| `needs` | what must be true in a new place |
| `not_when` | when not to use it: the false matches that look like a fit |
| `already` | files that do this already, so they stop showing up as candidates |
| `own` | what the new place sets for itself (limits, the switch back to the old way). Numbers are never copied |
| `proof` | where it was measured, the number, the date. No number, no card |
| `traps` | what went wrong on the way |
| `check` | the test that goes with it to every new place |
| `adapt` | the questions a new place answers to fit the trick to itself |
| `fits` | where to show it: file patterns, and a pattern the code must hold |
| `never` | a pattern the code must not hold any more; it fails `before_merge` |
| `tried` | every place it was tried: `better`, `worse`, `same` or `open`, with a note. A "worse" says under which conditions, so it can be tried again when they change |

A card that was better in two places shows first: two examples make the shared rule visible. It is still a guess in a third
place. With one place it is "seen once".

Two kinds of card, kept apart on purpose. A **win** carries a measured gain to places that may gain the same (`fits`). A
**fault** carries a repaired bug's pattern so its brothers are found and it cannot come back (`never`). Only a fault stops a merge.

## How a lesson reaches another task

Nobody is woken and nobody has to search.

- `python3 tools/lessons/match.py` prints the few cards that fit the files a branch changes and were not tried there
  (five at most, proven ones first). `before_merge.py` prints the same after its checks. It never stops a merge.
- The task adapts the trick with the card's questions, takes the card's check along, and measures old and new.
- It answers in a commit message, whatever the outcome:
  `Lesson: kept-picture used, 9 ms -> 6 ms` or `Lesson: kept-picture does not fit: the grid redraws only what changed already`.
  `match.py --said` lists these answers; whoever touches the cards next writes them into `tried`. A "does not fit" is as useful
  as a gain: it narrows the card.

## Before a try: five questions

From the three views compared on 2 January (Fable, Astra, Grok). One "no" and the card is answered with "does not fit: why".

1. Is the same cause really present here, or do only the words match (a note "slide" is not a sliding picture)?
2. Does it cost enough here to matter? Measure first.
3. Can we tell exactly which earlier work is still valid?
4. Can a wrong result be detected (the card's check)?
5. Does this place already solve it?

Then: the number is named before the code is written, old and new are measured in turns (card `old-and-new-in-turns`), and the
old way stays behind a switch until the new one has won.

## The other way round

A slow or broken place can look for a past win: `python3 tools/lessons/match.py --find slow scroll redraw`.

## A second AI

Only for a far move or a card with a large gain, never for an ordinary fix, and never to write the same change twice. Its job is
small: "three ways this match could be wrong, and the cheapest test for each". It gets the card, two places with file and
line, and the command that measures. Not the source files, and no search of the whole code. Two AIs agreeing is not proof;
the measurement is.

## How much

One try at a time per card, two a week at most; a third needs a new fact. After ten tries, count: how many were better, what
they cost, how much code they added. The system grows only if that count is good.

## Where new cards come from

- A change whose `Better:` line shows a large gain (`match.py --harvest` lists them), once somebody can say why it worked.
- A repair of a bug that could have brothers: write its pattern as `never`, run `match.py --check`, repair what it finds.
- A try that failed. Keep it on the card with its conditions.
- Another field (sound engine and drawing both meet a deadline every few milliseconds; checks and drawing both do work only
  when something changed). These are guesses: mark the try `open` and say "a far move".

## Rules

- A lesson in a new place is a guess until measured there. "Better somewhere and worse nowhere" holds as for every change.
- Near moves first (the same kind of work in another part). Far moves are few and marked.
- Few cards. A card nobody could use in a month goes.
- Looks and taste have their own cards (project memory, taste-cards.md): only Ilja can judge those.

## The next best step for 3D speed

The 3D page keeps its numbers, its tries (failed ones too) and its open steps in the project files, `3d-view/speed/plan.json`.
`plan.py` there ranks the steps: the chance that this kind of trick helps, from every try so far, times the milliseconds saved,
divided by the effort. It has no clock: the page's speed gate prints it. A gain that may fit elsewhere becomes a card here.
