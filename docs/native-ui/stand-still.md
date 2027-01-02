# Stand still

A paused film still shows a picture. With Stand Still the chord under the playhead goes on sounding, and every edit, Mute or move of the playhead is heard in it.

- **Where:** right-click Play, the Transport menu, the command palette (`transport.still`). No key and no button of its own; Customise can add one. Play, Stop or the command ends it. Stop itself works as before.
- **How:** the engine renders the moment offline in the background, as Scrub does (`arrange/stand_still.cpp`), starting at the oldest note that still sounds. `dsp/al_hold.h` reads the spectrum of a third of a second and puts every peak on a whole number of turns of a 5 s loop, so there is no seam. `engine/mix/pv_hold.h` plays it past the meters; a new one takes over in 40 ms.
- **Costs nothing while off:** one relaxed load a block. Never in an export, a recording or the song.
- **Measured:** `tools/stand-still/check.cpp`: the chord is right in 189 of 200 moments, the loudness moves 0.4 dB. `fortuan_native_quick_test --engine` measures the time from an edit to its sound.
- **Limits:** a drum hit becomes a rustle. Notes of a track that plays only live are not in it. Not while recording or on stage (Live).
