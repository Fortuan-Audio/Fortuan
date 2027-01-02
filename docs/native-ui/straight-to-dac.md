# Straight to DAC, and the record's own rate

Settings > Audio > Sound card. Code: `SoundPage` (core/sound_page.cpp), `openDirect` (engine/thalamus/parts/direct.inc).

- **On / Off** is the whole choice (Roast Room r17, 2 Jan 2027). On takes a DAC for Fortuan alone, in its own whole numbers; an
  interface or a loudspeaker stays shared. On carries a sign: an empty ring, or a green tick while it works. The sign is read back
  from the device (`direct().state == 3`), never from what was asked for. Its room is always there.
- **What reaches it now** has room for its longest text, so no row under it moves.
- **Details** (folded): on which devices it works (`audio.directHow`): DACs, any device, or any device with the system making
  the numbers. "on" and "mixed" of earlier versions go there (`movedDirect`).
- **The record's rate** (r19): with Sample rate on Follow device, a reference played while the song stands, and a file of 30 s or
  more heard in the Browser, open the DAC at the file's own rate (`recordRate`). The sound waits for the output
  (`thal::previewHold`), so it begins whole and unconverted. Upsampling, when on, goes on top of that rate. The line says
  "as the record" or "4 × the record".
- It never moves while the song plays, while recording, in Live, with a sample rate of your own, or on a shared device. The
  song's start brings its rate back first; else it is back 5 s after the record's end.
- Files are read up to 60 s in the Browser, as before.

Not tried on a real DAC.
