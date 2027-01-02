# Changeable copies: Freeze that keeps dials

Ilja, 28 and 30 Dec 2026. A track's instrument (one of ours, or a plug-in) is recorded with its dials in several places. The track then
plays the recording: clips stay open, up to eight dials still turn, and the plug-in is no longer needed. For heavy tracks, for Fortuan OS,
and for a producer who does not have the plug-in.

## In the app

- Freeze track asks as before and has a third answer, **Keep dials…**. Also in the track menu, in the Mixer's list of heavy tracks, and
  as the command `track.keepDials`.
- Whole keyboard (30 Dec): instead of the notes of this song, a recording every few keys from C1 to C7 (wider where the track
  plays further), in several touches: the copy is then an instrument to play. Light (every 6 keys, 2 touches), **Standard**
  (every 4, 4; recommended and preselected), Fine (every 3, 6), Every key (8). Each choice shows its size. A track without notes
  starts here. A row "For" sets it: This song (only its notes), Instrument (★ Standard), Live (★ Fine), Sending (★ Light),
  with a line saying what the choice does (Ilja, 31 Dec: purpose and descriptions). Not for drum kits: a key without its own recording is moved up to two half steps.
- The window (`copies/window.cpp`): a "Kind" row, Snapshot (samples only) or Dynamic Multisample; up to eight dials (four chosen at first), each with its steps as dots (drag for more or fewer, 2 to 9, five at first), up to
  four more versions of the sound, Small or Full, and the size before anything is recorded.
- "Every plug-in track": records each plug-in track, one after the other, with the same kind, purpose and closeness.
- The library (Ilja, 31 Dec): a whole-keyboard freeze is kept in <library>/Snapshots. Browser: a Snapshots tab after a line (by plug-in),
  a Snapshots section in Library and among Instruments; each row carries the camera sign and its kind.
- Settings > Plug-ins > Copies: Small or Full, for new copies.
- The copy is a device: its dials keep their keys, so lanes, modulators and controllers go on working. Added: Filter, Attack, Release,
  Drive, Space, One voice, and a blend dial for each version.
- With versions the copy's picture is a pad: a dot between the versions moves all their blend dials.
- Unfreeze brings the real instrument back with the dials as they were turned.

### Where the plug-in is missing

- "Only where … is missing" in the window, or File > Copies for missing plug-ins… (`plugins.copies`) for every plug-in of the song: the
  copy rests beside the plug-in, which plays on. A plug-in that was turned at another dial since makes the copy old, and it says so.
- Opened on a computer without the plug-in, the copy plays by itself (`copies::stepIn`, called by `rest/standby.cpp`). Its dials stand
  as the plug-in's did. Back where the plug-in is, it takes over with the dials as they were turned on the copy.
- An old copy does not step in where the song holds a recording of the track (plugins.md, "Recordings that stand in").

### Rehearsal (song/bare.cpp)

In the same window **Hear song without plug-ins** plays the song as a computer without any plug-in plays it, until it is pressed again or the
window closes. Each row says what is heard in a plug-in's place, and a line on top counts them:

| Row | What plays |
| --- | --- |
| Copy, close / alike / rough | its copy, dials turn |
| Older copy | a copy made before the plug-in was turned at another dial |
| Recording, no dials | the track's own recording (plugins.md, "Recordings that stand in") |
| Silent | an instrument with neither |
| Left out | an effect with neither: the sound goes past it. Always so for plug-ins on the Master |

`Song::withoutPlugs` is that list and `Song::bareSong` makes it: a song value only the live scene and its lanes are built from. The song, its
file, undo and exports never see it. While it is on the plug-ins are not loaded; what was turned in them is read first, as with Freeze.

### How close

A copy says what kind it is: in its dials' heading, in its tip and in the window's rows. For an instrument the number is told from the map
(`pcopy::turnedOff`): each place with several dials moved is left out once and worked out from the others, so it needs no recording more. Under
3.5 dB "close", under 7 "alike", else "rough". Against the real thing (`pcopy_check table`, all four dials at random places): told 4.7, 6.0, 6.0;
measured 5.1, 6.4, 7.6 (Analog, Wavetable, FM). With its dials as recorded it is the recording. For a learned effect: how far its error
lies under the sound, 35 dB "close", 18 "alike". Copies made before 1.882 have no number.

### To somebody else

`copies/leave.cpp`: before a song goes out (Work Together, offers) with copies of plug-ins in it, Fortuan asks once for each plug-in:
Send copies, Without copies, Cancel. It says so when the maker forbids passing on recordings (Native Instruments, Spectrasonics).

## Effects

An effect's menu has **Freeze and Keep Dials…** (`copies/window_fx.cpp`), with two kinds:

- **Learned copy** works on new sounds too. `copies/effects.cpp` plays test sounds through the effect alone, once for every step of a
  dial, and `instruments/effect_learn.h` finds what turns the one into the other:
  - *rings* (rooms, plates, echoes): one response from each side to each side, up to 6 s, from noise on one side at a time;
  - *bent* (drives, amps, EQs): the sound itself and seven fixed curves of it behind up to three filters, each
    with a response of up to 4096 frames (`common/effect_shapes.h`). An effect that bends nothing gets no curves.
  It is judged by the track's own sound, which it did not learn from. Closer than 11 dB under the sound it is refused, "Make it anyway"
  stays possible. Effects that move (chorus) or answer slowly (compressors) end up there. The number is taken from test sound and the track together, so it can be a little lower than the one in the song.
- **Versions of track** records the track through the effect at each step and freezes it. Exact, but only for what the track plays now;
  the dial blends between the recordings. Needs one tempo for the whole song. Unfreeze brings the effect back.

`engine/core/dev_fcopy.h` plays both: convolution in blocks of 256, tails behind 8192 frames in blocks of 4096 spread over time, dials
blended in a side thread. 320 frames late, which the engine makes up for. The effect in the song: `type` is `fcopy~name~colour~dials`,
`p.fc` what was learned, `orig` the effect, and it keeps its id, so lanes and modulators go on. A plug-in effect can have a resting copy
too (`spare`), as an instrument.

How far the copy's error lies under the real effect in a song (`fortuan_native_fx_copies_test --only TYPE --any`), dB, more is better:

| Effect | As it stands | | Effect | As it stands |
| --- | --- | --- | --- | --- |
| Low-pass filter | 86 | | Echo delay | 53 |
| Space reverb | 62 | | Drive | 43 |
| Convolution | 59 | | Bitcrusher | 27 |
| Hall (moves) | 14 | | Compressor | 10, refused |
| OTT | 9, refused | | Chorus | 7, refused |

At 44.1 and 96 kHz the numbers are lower (Drive 38 and 24, Space reverb 27 and 26): copies are learned at 48 kHz, and the effects
themselves sound a little different at another rate. `--rate` in the test.

Dial between two steps: Drive 35, Space reverb 57. Versions of the track: 137, that is the same sound. A drive with five steps takes 40 s
to make, a reverb 16 s. In the song: 0.1 to 5 MB, for versions the track's length times the steps.

## How it works

1. `copies/copies.cpp` makes a plan: the dials (what is automated first, then `recipes.inc` for known plug-ins, then main dials), the
   notes the track plays (at most twelve), and the runs: the sound as it is, a softer one, every step of every dial alone, the versions,
   and up to sixteen places with several dials moved at once.
2. `Song::copyScene` makes a scene with only that instrument and those notes; 421Thalamus renders it beside everything else (four at a
   time for our own instruments, one for a plug-in, whose dials are held by lanes that stand still).
   Where the song's lanes move the dials, twelve of those sixteen places are the ones the song goes to (`usedPlaces`, `pcopy::farthest`: every
   half beat of every clip, each pick the one furthest from what is recorded). No more runs than before. Two dials moved at once, mean
   difference there: Analog 2.55 to 1.15 dB, Wavetable 5.31 to 3.37, FM 5.46 to 2.75; at random places 6.86 before, 6.81 after. Modulators
   and clip envelopes are not looked at.
3. `instruments/pcopy_map.h` measures each note: 32 bands, 40 moments, in dB. That map is kept for every run. Audio is kept for the base
   and the ends of each dial (Small) or for every run (Full).
4. `instruments/pcopy.cpp` (`pcopy`) plays the nearest kept run and bends its bands to what the map says for the dials' place
   (radial-basis weights over the runs). On a recorded place nothing is bent: that is the recording itself.

The song holds it in the instrument: `preset` is `pcopy~name~colour~dials~versions` (all the catalog needs, `devices/copy_def`), `cp` the
runs with their audio parts, `orig` the real instrument.

## What it measures (30 Dec, `pcopy_check table`)

Mean difference of the bands to the real instrument, in dB; in brackets with the dials ignored.

| Instrument | Untouched | One dial | All four at once |
| --- | --- | --- | --- |
| Analog | 0.4 | 2.3 | 5.1 (12.8) |
| Wavetable | 0.1 | 3.0 | 6.4 (23.3) |
| FM | 0.1 | 1.8, Full 1.1 | 7.6 (14.6) |

So a copy is the sound as recorded, close with one dial, and only like it with all dials far away. FM is the weakest.
Full is hardly closer than Small: its map is the same, only fewer bands have to be bent.

Real plug-ins on Ilja's Mac mini (`--plug`, start patch, the four dials it proposes; "itself" = the plug-in against itself, played twice):

| Plug-in | Itself | Untouched | One dial | All four | In the song |
| --- | --- | --- | --- | --- | --- |
| Pigments | 0.3 | 0.5 | 2.7 (10.1) | 6.9 (17.4) | 2.1 MB |
| Serum 2 | 0.9 | 0.2 | 2.8 (3.6) | 4.8 (7.2) | 5.5 MB |
| Twin 3 | 2.0 | 1.5 | 2.1 (3.3) | 2.8 (6.4) | 4.2 MB |

Weakest: the first step away from an end of a dial that changes everything there (Serum's wavetable place at 0.12: 13.6). More steps on
that dial help. In Serum's start patch the filter is off, so its dials hardly say anything there.

Ten held notes cost 1 % of a core untouched and 3.4 % with dials moved.

## Not in it

Instruments that listen or sing (Vocoder, Vocal) and effects that listen to another track can't be copied.

## Checks

`pcopy_check` (the instrument alone) and `fortuan_native_copies_test --engine` (question, window, recording, saving, undo, Unfreeze).
`--plug NAME` measures an installed plug-in. `COPY_CARRY=1` with it: the resting copy, the computer without the plug-in, the way back.
`fortuan_native_fx_copies_test`: the same for effects (`--plug`, `COPY_CARRY`, `--only TYPE`).
