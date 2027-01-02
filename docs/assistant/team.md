# Assistant team: one engine, several animals

Ilja, 30 December 2026: improve and redesign the assistants with a builder picker; several animal assistants, each good at
one thing; presets of one engine, each with its own instructions, tools and picture; what is not built shows as Soon. Ilja
approved new animals the same day.

Status: **built** (31 December 2026), Ilja picked a team, one per job; it moves while it
thinks; you get the others both ways (it picks itself, and a press holds one). The animals per job, names, colours and the
Ask button follow the recommendation below until Ilja picks otherwise (SDK part "Assistants", ids `assistant.<id>`).

In the code: `native/app/ai/team.cpp` (the helpers, their briefs and the words that route a question),
`native/app/arrange/animals.cpp` (draws them; after a change to the drawings run `node tools/native-app/make_animals.js`),
the window, the team row and what stands behind the chat in `ai/screens.cpp`, the Ask button in `arrange/bar_parts.cpp`. The brief goes
in front of the message only when the helper changes, so the system prompt stays the same and cached. All helpers have every
tool; narrowing tools per job is not built.

![The drawings](team/animals.png)

Original drawings, one 40 x 40 box each, in [team/animals.js](team/animals.js): strokes, extra strokes for the big size,
eyes, filled marks, which strokes move while it thinks, and soft flat shapes under the strokes (`b`, the second set of
2 Jan 2027). The file holds all thirty, the same set as the SDK part
"Assistants". After a change run `node tools/native-app/make_animals.js`.

## The team

Thirty, one per job, by Ilja's picks of 2 January 2027. The first seven were built first; all thirty are in the app.
The list, with names, facts, briefs and the words that route a question, is `native/app/ai/team.cpp`. A word there that ends
in a dot counts only as a whole word.

| Group | Job, name (animal) |
|---|---|
| Mix and Master | Ask Axolotl, Mix Vesper (bat), Master Strix (owl), Low end Cetus (whale), Dynamics Clamp (crocodile), Reference Chroma (chameleon), Levels Cobra, Analysis Fennec, Repair Ursa (bear) |
| Write and Arrange | Arrange Otto (octopus), Write Ibis, Beats Picus (woodpecker), Groove Frog, Loops Cycle (scarab), New song Hippo |
| Sounds and Takes | Sound Simba (cat), Samples Lyra (lyrebird), Vocals Arion (dolphin), Morph Morpho (butterfly), Record Chelys (tortoise) |
| Edit and Tidy | Edit Horus (falcon), Timing Gallus (rooster), Routing Weaver (spider), Memory Raven, Batch Hive (bee), Shortcuts Lepus (hare) |
| Stage and Learn | Live Anubis (jackal), Controls Pegasus (horse), Visuals Peacock, Teach Mentor (elephant) |

Anubis reads the ready check's list (`stage_check`, core/ready_check.cpp). Every helper has every tool; the brief says what
it is for. A helper never loses the Undo, the monthly stop or "analyse only when asked".

The row over the chat holds the Axolotl, five places for who was last at work (kept in `assistant.row`) and **All**, which
shows every helper by group where the chat stands.

## The window (Ilja, 2 Jan 2027)

"The previous one was better": two gears, an undo arrow that said nothing, Clear in the middle of the row, a second row of
tabs repeating the team, a huge drawing, and no axolotl. Since then:

- **Axolotl is the Ask helper.** Behind the chat: the wireframe model in its water (a line across the window at its head, the
  deep under it). It glides down once the chat talks and looks out from behind the buttons. It turns only while it thinks.
  Another helper's drawing stands in the same place, small (132 points) and quiet. The fennec stays in the drawings, unused.
- **One gear**: the window's own. Its menu: Assistant settings, Undo, Clear chat, Report an answer.
- **Undo** is a button under the answer that changed the song, named after the question: "Undo: Write a techno beat". No
  answer to take back, no button.
- **Clear** at the right end of the title row, only while the chat has something.
- **The AI in use** is a button in the title row: a list of every AI, Connect Claude, and the key and monthly stop.
- **One way to choose the helper**: the team row. The lists Mix, Dynamics, Write, Arrange and Sound open from **Commands**
  beside the field and follow the helper (`Helper::lists` in team.cpp); the buttons under the chat do too.
- **Send** becomes Stop while an answer runs.

Since 2 January 2027 the window is called **Engineers** (Ilja's pick; the button under it stays Ask). An animal with a given
name shows which animal it is, small and grey, with one fact under it. Names not picked for good stay open to change.

The December design's four parts (web app, docs/lanes/axc-next.md, axr-next.md), in `ai/chat_parts.cpp` and `ai/cards.cpp`:

- **Context cards and track tabs** on top: the song with its tempo (and Check My Mix), a tab for each track selected
  while the window is open (up to six), the loop, and tracks the last mix check marked.
- **Search drawer** above the field while typing: commands, `@` for tracks, sentences about a named track. Up and Down,
  Tab fills in, Enter sends, Esc closes.
- **Report cards**: after a change, what moved, an Amount slider (0 to 150 %, for level, pan and effect values) and A/B;
  after a mix check, peak, LUFS and crest per track, the findings and buttons that fix them. Slider and A/B stay inside
  the answer's one Undo step, and stop once the song is edited by hand.

The Settings card and About keep the turning axolotl: they are Fortuan's card, not the assistant.
