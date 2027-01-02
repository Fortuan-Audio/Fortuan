# The dropout shield (v1.872)

A block that was not ready when the sound card needed it was a hole in the sound. Now something fitting plays instead.
Code: `native/engine/thalamus/parts/shield.inc`, `native/engine/mix/carry_on.h`, `due_gate.h`, `mem_lock.h`.

- **How.** The sound card's thread hands each block to a real-time sound thread and waits until shortly before it is due. In time: the
  same block, bit for bit, no later than before. Too late: tracks rendered ahead play on as they are, and the rest (what you play, the
  master's effects) is carried on from its last sound, fading over 60 ms. The late block is still rendered, so the song keeps its place.
- **Too heavy for longer** (70 ms, or more than six holes in about two seconds): each block is made one block earlier, with one block more
  delay, until two seconds were calm.
- **Memory.** The queue, the shield's own memory, each track's block and the song's samples are kept from being swapped out, at most a
  quarter of the computer's memory and no more than the system allows. An instrument's own memory is not included.
- **Causes removed** (31 Dec 2026, `allatecheck`), so there is less to cover. Metro with "again: never" worked out every step since the
  song's start at each jump (18 ms three hours in): it catches up in parts and keeps marks on the way (`core/dev_notefx5.h`). The reverb
  of an own device was made on the sound thread at each turn of its time (17 to 21 ms): made beside it now (`aside.h`), the old one
  rings out. An edited song takes over
  between two blocks (`swapMoment`, `parts/twobuf.inc`): the thread that loaded it waits for the right moment, the sound thread for nothing.
  Until v1.872 a block that met the change stood still for up to 5 ms. If one still meets it, it is carried on like a late block. An LV2 plug-in's messages are read up
  to where they stood when the block began. With several cards only the main one plays Fortuan OS's web sound: its pipe has one reader.
- **Tracks that run ahead again after an edit** (2 Jan 2027, `hvoAgain`): armed at the end of a block, so they fill their queue in the
  pause before the next one. Until v1.874 the sound thread stood and waited for them, up to 3 ms or 0.7 of a block. Not there in time: a
  hole that is carried over. Only a start inside another DAW (Fortuan Bridge) still waits, as that DAW expects sound from its first frame.
- **Not shielded:** Ableton Link, Outboards, tracks with speakers of their own, several cards at once. They are bound to the card's moment.
- **Counting.** `status` has `shield` (holes, late, withBand, eased) and `memory`. A hole that was covered still counts as a drop where the
  engine picks its buffer size (`parts/low_buffer.inc`).
- **Cost.** About 2.5 % of one core at 128 samples (Linux, pretend card).
- **Real card.** Mac mini, Bluetooth speaker, 256 frames, muted, 31 Dec 2026: 12 ms stops gave 0 overloads with the shield and 7 without.
  How a filled hole sounds there was not judged.
- **Checks.** `tools/native-lab/shield_check.py` (late blocks on purpose, on the pretend card with `AL_NULL_LATE=1`), `alshieldcheck`.
  Without `AL_NULL_LATE` the pretend card waits, so the sample-exact checks stay exact.
- Off: `{"cmd":"shield","on":false}`, and `"memory":false`.
