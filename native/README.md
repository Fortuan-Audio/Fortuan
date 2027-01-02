# Fortuan, the inside in one page

One program in C++. The window and the sound engine (421Thalamus) are linked together; nothing runs in a browser.
`tools/native-app/check_guide.py` runs with every build and release, and stops it when this page names something that is not there or
gives a number that is not true.

## Where things are

| Folder | What |
|---|---|
| `native/app/` | what you see: window, arrangement, Mixer, devices, Settings. Drawn with Skia, one picture clock. The 3D look (`core/ui/relief.h`) sits between the views and the kept picture |
| `native/engine/thalamus/` | 421Thalamus: `engine.cpp` with its `parts/`, and `thalamus.h`, the calls the app makes |
| `native/engine/mix/` | the song as the engine plays it: tracks, groups, sends, master |
| `native/engine/core/` | instruments and effects |
| `native/engine/plug/`, `native/host/` | plug-ins: VST3, AU, CLAP and LV2, also in a process of their own |
| `native/instruments/` | the larger instruments |
| `native/dsp/` | small pieces of sound maths that all of them share |
| `native/common/` | sound cards: Core Audio, WASAPI, ASIO, ALSA, and a pretend one for the checks |
| `native/model/` | the song as data: undo, and the .421 file (`native/model/pf421.h`) |

## From a key to the speaker

1. A key, pad or MIDI note goes straight to the engine (`native/app/ctl/direct.h`, `native/app/keyboard/quick_keys.h`).
   The song and the screen hear of it afterwards.
2. The sound card asks for a block. Its thread hands the block to the sound thread and leaves in time with what is there
   (`native/engine/thalamus/parts/shield.inc`). The sound thread renders it (`native/engine/thalamus/parts/render.inc`).
3. Tracks nobody plays live are rendered ahead on other processor cores (`native/engine/thalamus/parts/twobuf.inc`).
4. Key Magnet maps live keys together at each input sample and reads written leader harmony on the follower's song clock.
   The prepared graph indexes the written chords for seeks. Pitch groups end clip notes on Stop, and a block allowance limits
   optional moves and chase attacks.
   At a loop seam, note effects restore live keys in Move mode at the destination chord's pitches.
   The original key or clip note still owns its release (`native/engine/mix/bus_graph.h`).

A second computer can stand by: it plays the same song silently and is heard when this one stops asking for sound
(`native/engine/thalamus/parts/twin.inc`, docs/native-ui/spare.md).

## From the window to the engine

- A dial has a slot of its own: its value is in the next block (`native/engine/thalamus/parts/slots.inc`).
- What makes or shapes sound is a plain call in `native/engine/thalamus/thalamus.h`: play, notes, dials, clips, metronome, count-in,
  what you listen to, test tone.
- An edited song is built beside the one that plays and takes over between two blocks. No block waits for it
  (`swapMoment` in `native/engine/thalamus/parts/twobuf.inc`).
- Lines of text (`thal::command`) are left for sound cards and their set-up, recording, frozen tracks, room correction, export,
  reports and the checks.
- The app reaches the engine through one file, `native/app/song/thal_engine.cpp`.

## Rules for the sound thread

No waiting for another thread, no memory asked for, no disk, no text. When something is late the shield carries the sound on.
`native/common/rt_check.h` finds what breaks this.

## Build

    tools/native-app/dev.sh             # the app, built again at every change
    cmake -S native -B build -G Ninja   # the engine alone
    cmake --build build --target alengine albus

`alengine` is the engine as a command line program, `albus` renders a song to a file. Both are for checks.

## Checks

- Sound: `tools/native-lab/`. A pretend sound card, compared sample by sample. Never with real speakers on.
- App: `native/app/tests/`, one program each, `fortuan_native_<name>_test`.
- Every build: `.github/workflows/native-ui.yml` on Linux, Windows and Mac. Engine alone: `.github/workflows/native-ci.yml`.

More: `docs/framework-map/` (the map, and in `docs/framework-map/next.md` what comes next), `docs/native-ui/dropout-shield.md`,
`docs/perf/cpu-rules.md`, `docs/design/fewer-things.md`.
