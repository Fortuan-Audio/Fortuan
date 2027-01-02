# The framework: what comes next

Ilja wants the inside of Fortuan to get better round after round, with research, ideas and their picks. This list is where a next
session starts. Ilja picks in the Desktop SDK, part "Inside Fortuan" (project folder `sdk/parts/framework`, picks `answers/framework.*`):
build what is picked. A question goes there only when it is a matter of taste (`sdk/review/RULES.md`); what has one right answer is built.

The order that everything follows: what is played goes to the engine first, the sound card second, the song and the screen last.

## Done
- MIDI notes, bends, wheels, pressure, MPE, Push 1 and Launchpad pads: on the MIDI thread (`ctl/direct.*`).
- Push 1 and Launchpad hit lights follow the note without waiting for the window. Windows uses a MIDI output thread.
- Computer keys: on a thread that only reads the keyboard (`keyboard/quick_keys.*`).
- Push arpeggiator and strums: handed over 40 ms ahead, placed by the engine.
- Dials, faders, pans and sends: a slot per value (`engine/thalamus/parts/slots.inc`), from the hand into the sound that plays without
  waiting for a load; the song that is being made gets the newer values in the same hand-over. Checks: `alslotcheck`,
  `fortuan_native_play_test --dials`. Tracks rendered ahead (Dual buffer) still sound about 40 ms after the dial.
- A song edited while it plays: the new version takes over in 0.07 ms (0.14 at most, 120 times measured on Linux, 5 tracks, blocks of
  128 and 64), without a gap. A single pointer swap would gain nothing. The change now picks its moment between two blocks
  (`swapMoment`), so the sound thread never waits for it (before: up to 5 ms when the two met). Check: "forty edits" in `shield_check.py`.
- Plain calls for all that makes or shapes sound: play, notes, dials, automation, clips, metronome, count-in, listening, test tone,
  output level, Delta (`thalamus.h`). `tools/native-app/check_guide.py` stops a build in which one of them goes as text again.

- Steady timing (Ilja's pick S15, 27 Nov; a setting since 1.878, off at start, because it costs 0.9 ms on average at 128 samples):
  a played note sounds one buffer after it was played (8 ms at most), at its own sample
  (`steadyHold`, `applyLiveQuantum`). `tools/native-lab/nb_steady_check.py` measures it on the recorded sound.
- The playhead, the levels and the spectra wait for the ear (`arrange/heard.h`, `ThalEngine::late`). `beatNow()` is the heard place, for
  what is drawn; `edgeBeat()` is the engine's, for what is sent to it.

- Two keyboards, a track each (Ilja's pick `framework.two`): `ctl/key_tracks.h`.
- A million live notes, none lost and none stuck (`almillionnotescheck`, in CI).
- MIDI 2.0 moves of single notes go to the engine on the MIDI thread, as MPE does (`Fingers::moveNamed`).

## Next, in this order
1. Measure computer keys on a real Mac, Windows and Fortuan OS computer: `quickKeys().first` counts the presses that came the short way,
   `late` the ones that the window had first. If the Mac's stays 0, the way left is Input Monitoring, a permission: ask Ilja first.
2. Play still waits behind a part of the song that is being loaded (`ThalEngine::post`, the engine's `cmdM`): 10 to 17 ms for a whole
   small song on Linux, 190 ms for a very heavy one, nothing otherwise. (Stop: `thal::stopAtOnce`. Dials: see Done.)
3. Lines of text (`thal::command`) are left for sound cards, recording, room correction, frozen tracks, export and reports. Nobody hears
   the difference there; make one a plain call when it is touched anyway.
4. Fortuan OS: a processor core for sound, then blocks of 64 (1.3 ms, not 2.7).
5. Key to sound, measured with a cable from the output to the input.
8. The played tracks render 128 samples at once (`scene.inc`, `quantum`), so a buffer of 32 or 64 does not make a key faster yet. A
   shorter quantum for them alone; check first that automation and modulators sound the same.
