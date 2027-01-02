# Headphone correction

Ilja, 31 Dec 2026: head microphones make headphone calibration easy, "I personally don't have that ... maybe we can find ways for
people who don't have it. Be creative."

**Not yet judged by ear on real headphones.** The checks use made-up ears and the null device's cable.

- **Where:** menu Transport > Headphone Correction, Settings > Live, the command `head.correct`.
- **Where it sits:** where room correction sits, at the very end of what the device plays. Never in an export, a recording or the song.
- **One output:** headphones are kept with the output they are used on and are silent on any other.

## Published curve
The model's parametric EQ from OPRA (https://github.com/opra-project/OPRA, data CC BY-SA 4.0), about 6200 models compiled in
(`native/app/res/headphones/opra.tsv`, rebuilt by `tools/native-app/make_headphones.py`). It is an average pair: not your pads, not
your head. A model that is not listed can still be matched by ear.

## Matching by ear
Noise a third of an octave wide at 1 kHz, then at another pitch: make the second as loud as the first. Nine pitches in chance order,
each starting up to 6 dB off. Then the same on speakers. What is added is (on headphones) minus (on speakers), so the listener's own
hearing drops out (`native/dsp/al_headfit.h`). Without the speaker round average hearing (ISO 226) is assumed and only half of the
difference is used, at most 6 dB. More rounds are averaged.

Loudness matching is rough, a few dB from try to try, and says least in the bass and above 8 kHz.

## Measuring with a lavalier mic
A cheap lavalier rests at the entrance of the ear canal. For each ear: one sweep on the headphones, then, with the headphones off
and the mic not moved, one on the speakers (left, then right; the near one counts). What is added is speakers minus headphones, so
the mic's own colour and the ear's shape drop out, and no reference mic is needed. Only 200 Hz to 8 kHz is used (the room rules
below, the mic's place above), at most 9 dB. One ear is enough; two are averaged. Once an ear has both sweeps, this counts in place
of the matching by ear. It listens to the input chosen in Settings. Not for in-ears. The sweeps go around every correction.

Not yet tried with a real lavalier.

## Crossfeed
Ilja, 2 Jan 2027. On speakers each ear hears both, the far one without its high notes. The switch Crossfeed (`head.cross`, also in
Settings > Live) gives each ear that much of the other side below about 700 Hz (`RoomCross` in `native/engine/mix/np_room.h`). At the
usual Amount (80 %) bass of one side is about 6.5 dB quieter in the other ear, at 100 % 3.5 dB. What is the same left and right is not
changed by a single sample, and nothing comes later. It works without the curve too, only on the headphones' own output, never in an export.

**Hear without** plays the sound as it came, turned down to be as loud as with the curve (`loudnessDb`, pink noise as BS.1770 hears it),
because the louder one always seems better. It ends with the window.

## Ideas, not built
A phone on a flat board for left against right and worn pads. Left and right corrected apart. Blind rounds of corrected against
not corrected, as `filter-test.md` does for filters.
