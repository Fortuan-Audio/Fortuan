# A microphone that listens along during a show

Ilja, 1 Jan 2027: "mic running all show", "a live audio engineer" that is always preventive. This is its first step: it **only watches and
warns**. It never changes the sound. Menu Transport > Live, the Live menu, Settings > Live, command `live.listenAlong`.

## What it does

- Fortuan knows what it gives the speakers. What the microphone hears is split into what that explains and the rest (people, talk, the
  stage). Only the first part says how the speakers sound, so a crowd that talks or sings along is not taken for a fault.
- **Take soundcheck** keeps how each third of an octave (63 Hz to 8 kHz) arrives now. Later it shows each one's difference.
- It warns when a difference stays for 15 seconds of music: everything 3.5 dB louder or quieter, or bass, lower middle, middle or treble
  4 dB off after the overall level is taken out. With each warning comes what to look at first. It takes the warning back by itself.
- It says nothing while it is not sure: no music, a crowd far louder than the speakers, a microphone or speaker that was moved (the sound
  arrives at another time), or another measurement running. After a move: a new soundcheck, or "It did not move".
- The list of what was said has the time. The soundcheck is kept for the next evening (`showcheck.json` in the settings folder).
- The window can be shut: it goes on listening. It plays no sound of its own, and records nothing.

## What it cannot know

- A change of an amplifier's knob, a hot speaker and a turned-down output all look like "quieter". It says what to look at, not who did it.
- One microphone hears one place. It tells change, not how it sounds elsewhere.
- Tracks sent to one speaker alone and live inputs that do not pass Fortuan are not in what it compares with.
- A wide, mostly one-sided mix may leave a band unsure. It then stays empty.

## How

`native/dsp/al_showwatch.h`: when the sound arrives by the phase of both (looked for again every 5 seconds), then a six-second average of
what left and right explain of the microphone at each pitch. No device or clock in it, so the two sound cards may differ.
`native/engine/mix/np_showwatch.h` and `thalamus/parts/showwatch.inc`: the way from the device's threads, a thread of its own, the command
`showwatch`. `native/app/core/show_ear.*`: the soundcheck that is kept, the words, the window.

## Checks

`native/tests/showwatch_check.cpp`: a made-up hall with an echo: people come in, talk, sing one note, the treble goes, all gets quieter, a
crowd drowns the music, the microphone is moved. `tools/native-lab/np_showwatch_check.py`: the whole engine on the pretend device.
`alshowwatchcheck soak SONGS.f32 MINUTES SEED` plays songs for hours, louder and quieter, with people who talk and sing. Six evenings of
20 minutes on 2 Jan 2027 (4.5 minutes of our own test sounds, over and over): no false warning, never thought it was moved, and each time
it said that the treble was gone, that all was 6 dB quieter and that the microphone had been moved. Before the repair of that day it
believed about three times a minute that it had been moved, and then stopped comparing. Another arrival now has to be found four
times in a row, and pitches that the soundcheck's song did not have are added from a later song.

**Simulated only.** Not tried with a real microphone, a real hall or a real crowd. First thing to find out there: false warnings in an
hour of music, before anything is ever allowed to act on it.
