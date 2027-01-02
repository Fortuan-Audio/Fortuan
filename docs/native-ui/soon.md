# Soon: what is planned but not built yet

Ilja, 30 Dec 2026: "we'll have the dashed line, but also say soon grayed out a little bit on all of them, so I know easily what is
coming, and same for users". One look everywhere: a dashed line around it, a little grey, the word **Soon** at its right end. It
cannot be clicked, dragged or chosen with the keys, and it does not count in a group's number.

**Code:** `core/ui/soon.*`.
- A menu entry: `MenuItem::soon = true` (none in the app right now).
- A row of a window: `add<SoonRow>("Name", "One short line")`.
- An effect that is in the catalog but has no processor (`silentEffect`, devices/catalog.cpp): the Browser shows it as Soon by
  itself in every view, last in its group. Take it off that list when its processor lands and it becomes an ordinary effect.
- Something drawn by hand: `drawSoonLine`, `drawSoonWord`, its picture at `kSoonPicture`.

**Rules**
- Only what Ilja asked for or picked. An idea is not a promise to users.
- It stands where the finished thing will stand.
- The pull request that builds it takes its Soon away.
- No date.
- On the framework maps the same look comes from `status: planned` (docs/framework-map).

**Marked now**

| What | Where | Why it may stand there |
|---|---|---|
| Local Qwen3.5-4B explanations and chat, microphone | In a tutorial, below the explanation | Needs on-device inference and speech input |
| Hard tutorial questions via Claude or ChatGPT | Below local tutorial chat | Interface only, off, nothing sent |
| Live helper (Inpu, the jackal) | Assistant window, the team row | Ilja's picks, 30 Dec 2026: docs/assistant/team.md |
| Sticks of game controllers (on Windows and Linux also: keypad buttons of its own, game controllers, fingers on trackpad) | Controllers list | Ilja, 30 Dec 2026 |
| Cortex as an effect | Browser, Effects | docs/cortex-device.md: instrument and effect |
| Google Drive, Dropbox, OneDrive | File > Cloud… | Ilja's pick, 27 Dec 2026 |
| Fortuan account | File > Cloud… | Ilja, 28 Dec 2026: email link or Google |
| Synced setup, playing style, lessons, phone pairing, sharing, work together, community, proof of authorship, early builds, bug news, storage | Settings > Account | Ilja, 1 Jan 2027: all of them |
| On My Page | Share Device window (Grid > Device…) | Ilja asked for own devices, 27 Dec 2026; needs accounts |

Not marked: the small "+ effect" search box, which is for adding something at once.
