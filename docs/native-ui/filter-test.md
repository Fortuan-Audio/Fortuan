# Listening: one choice, listening level, two filters blind

Ilja's picks in the Roast Room, 2 Jan 2027. Test: `fortuan_native_hifi_test`. **Nothing here was judged by ear or on a real DAC yet.**

## One choice on top (`audio.use`, core/sound_use.cpp)
Three buttons on top of Settings > Audio. They set these rows, and open the output once:

| Row | Best sound | Playing live |
|---|---|---|
| Sample rate | follows the device | follows the device |
| Buffer | 1024 | Automatic (128 while you play) |
| Upsampling | the highest the card takes | off |
| Filter | Reference | as it is |
| Reduced latency | as it is | on |
| Skip slow effects | off | over 6 ms |

Own settings brings back what stood there before. A row of the table changed by hand makes it Own settings. Bit-perfect is never
touched, because it plays louder; neither is Straight to DAC, which is on for DACs by itself (straight-to-dac.md).

## Listening level
Under Output volume (the Mixer's Show menu): saved once for each output (`state.audio.listenLevel`), a mark on the slider that is lit within
a percent of it, one click back. The command `audio.listenLevel` saves the first one, then goes back to it. Fortuan never goes there by itself.

## Two filters blind (`audio.filterTest`, rest/filter_test.h)
Up to 12 seconds from the playhead, or the loop, are rendered at the engine's rate, converted with both filters to the card's highest
multiple (dsp/al_hqsrc.h) and brought to the same loudness (BS.1770). They go to the card at that rate, so the live upsampling is not in
the way; the change between them takes 5 ms. Headphone and room correction are not in it.

Eight rounds of "X is A" or "X is B". Seven right is a difference heard (guessing: 1 in 28), six is not sure, fewer is guessing. Then
which is nicer, then the names. A card that takes no higher rate has nothing to compare, and the window says so.

## Converting files
Recordings and samples in a song are converted once when they are loaded, by the fine grade of dsp/al_resample.h: what folds back is
140 dB down, below what 24 bits hold. References, split stems, changed voices and screen sounds use it too. Still read live with a
shorter filter: a sound you try in the browser, and the songs on the pads.
