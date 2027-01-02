# Live delay and sound

`allivedelaycheck` runs in native-ci.yml after the other engine checks, and by hand in seconds:
`ninja allivedelaycheck && ./allivedelaycheck native/tests/fixtures/live`. It compares with the fixed references in
`native/tests/fixtures/live`. `alvoicecheck` checks the sound of the presets, tuning, characters and the notes you play.

| Measurement | Expected result |
| --- | --- |
| Shapeshift hit at a callback boundary, loop and device both at 48 kHz | The first frame of the next callback contains sound in both channels for all three hits. |
| Null output buffer at 48 kHz | Fixed stays at 256 frames when a track is armed. Automatic switches from 256 to 128 when armed and restores 256 when disarmed. |
| Voice Effects grain delay in Low, Normal and High ranges | Reported and rendered delay in frames at 44.1 kHz is 1357 / 1038 / 630, at 48 kHz is 1477 / 1129 / 686, and at 96 kHz is 2954 / 2259 / 1371. |
| Voice Effects Low delay | Reports 4 ms rounded to whole frames and the dry impulse matches at all three sample rates, with correction, characters, formant, harmonies, the notes you play and pitch shifts of up to an octave. Only One note and shifts over an octave use the grain delay. |
| Wet Low delay | At 48 kHz the first correction response to an isolated unvoiced transient is within three frames of 216 frames. The pitch-shifting taps move during voiced sound, so their wet onset and the 4 ms compensation measure different things. |

The sound comparison checks all frames at their original positions in each channel. Both RMS level and the largest absolute residual after subtracting the reference must pass, within 0.02 dB and 0.000002 of full scale, respectively.

| Stereo reference at 48 kHz | Frames | Reference RMS (L / R) |
| --- | ---: | --- |
| `voice.wav`, two synthetic vowels through Natural with Low delay | 20480 | −16.7323 / −16.7323 dBFS |
| `pads.wav`, three synthetic stereo hits | 2816 | −24.3278 / −27.1516 dBFS |

The references are 32-bit float WAVs prepared from the expected response. The Natural voice passes the input through 192 frames late. The pad reference places each source slice at its hit frame, with a 24-frame attack fade at 48 kHz. The check reads these files as given. Any change that weakens a limit or updates a reference must record the old and new measurements and the reason in the change.

The pad check calls the output callback directly at matching pad and output rates. It leaves out controller scanning, driver scheduling, microphone and speaker round-trip time, and real-device buffer negotiation. The separate null-device check covers the current record-arm buffer policy. The voice reference covers Natural, while the separate preset checks exercise the wet Voice Effects paths.

Run on Linux, 2 Jan 2027: nothing failed. Voice and pads are sample for sample the references (largest difference 0), a pad sounds on the first
frame of the next callback, the first corrected sound of a lone click comes after 216 frames (4.5 ms). Not run on Mac or Windows.
