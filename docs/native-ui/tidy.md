# Clean Up Project

File > Clean Up Project… (command `project.tidy`, code `native/app/tidy/`). Also offered in Work Together before a folder is
chosen. Nothing is ever done by itself: the plan is shown first.

## Rules
- The sound does not change. After Clean Up the song is rendered as it was and as it is; if the two differ (more than the song
  differs from itself), the step is taken back. In the web preview there is no engine, and the window says so.
- Nothing is deleted. Tracks with nothing to play (and muted ones nothing listens to) go to the archive.
- One Undo step.

## What it does
- **Names** for tracks, clips and groups that still have a default one ("Audio 7"), from clip names, the instrument, the notes
  and, for the rest, the sound. A guess it is not sure of has a button to say what it is, and Hear plays that track alone.
  A name you gave is never replaced.
- **Colours, order and groups** by family (Drums, Bass, Music, Vocals, FX). Groups are plain folders, they process nothing.
  A group with a device or a fader of its own is left as it is.
- **Keep My System** (default) keeps the order your families first appear in and the colours you use. **Full Clean** does not.

## Your layout and the clean one
The song keeps your names, colours, order and folds (`"tidy"` in the .421 file, not part of Work Together's turns).
**Back to My Layout** puts them back on the song as it is now: the sound changes a collaborator made stay, tracks they added
stay next to the closest family and are named as new. **Clean Layout** goes the other way. Off unless you click it.

## Not built yet
Drum tracks folded into one drum kit, naming by a listening model, a song map with section markers, a handover card.

Check: `fortuan_native_tidy_test --out DIR` (with the engine it renders before and after).
