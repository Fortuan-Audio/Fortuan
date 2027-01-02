# Projects of other programs

Fortuan opens the project files of other music programs as a new song. Ableton Live is the first (27 Dec 2026, Ilja's
ask), DAWproject the second: it brings songs from Bitwig Studio, Cubase, Studio One and others, and takes Fortuan's to
them. The frame below is made so the next ones (FL Studio, REAPER) only add a reader.

Code: `native/app/imports/`. Tests: `tests/imports_test.cpp`, `tests/daw_test.cpp`, `tests/als_write_test.cpp`, the Files tab part in `tests/places_test.cpp`.

## What the user gets

- **File > Import > Ableton Live Set…**, a `.als` dropped on the window, or opened from the Files tab: a new song in a
  new tab. The `.als` is never changed. The song is unsaved until it is saved as a `.421`.
- **A window after opening** that says how close each part came, in four grades (below), which sounds were not found,
  and what was left out.
- **Files tab**: a `.als` stands in its folder like a Fortuan song. It folds open into its tracks, and a track, a group
  or the whole set is dragged into the open song with its devices, clips, automation and sounds.

## How other programs do it (research, Dec 2026)

| Program | Reads | How far |
| --- | --- | --- |
| Bitwig Studio | `.als` (Live 8.1+), `.flp` | Arrangement and launcher clips, tempo, time signatures, cue markers, automation, groups with routing, warp (its closest mode), MPE, note chance. VST2/VST3 plug-ins with their settings and automation. Simpler and Sampler become its Sampler. Common EQs, compressors and reverbs become its own with the main settings. Racks become containers. A device it cannot make is left as an empty, named device in the chain. No Audio Units, no input routing. From `.flp`: no native devices, no automation. |
| Studio One, Cubase, Bitwig | DAWproject | An open exchange format: tracks, clips, notes, warp, automation, plug-in states. Built-in devices only as a small generic set (EQ, compressor, gate, limiter). Fortuan reads it (`imports/daw_read.*`) and writes it (`rest/dawproject.*`), see below. |
| Logic, Pro Tools, Cubase | AAF, OMF | Audio clips at their places with fades and levels. No MIDI devices, no effects. |
| REAPER, Ardour | Their own formats, some third-party converters | Text formats, well documented. |
| DawVert (open source, GPL-3) | 30+ formats to each other | Goes through one neutral model, with tables that say which knob of one program is which of another. The same idea as here. |

What the good ones share: one neutral model in the middle, the sound files found again even when the project moved,
plug-ins loaded with their saved state, and honesty about what was not carried. What none of them do: say **how close**
each device came, or check the result **by ear against the other program**. Those two are Fortuan's own additions.

## The frame

```
 .als ──► reader (als_read) ──► neutral project (foreign.h) ──► device rules (translate) ──► builder (build) ──► song
 .bwproject ─► (bitwig_read) ─┤
 .rpp ───────► (rpp_read) ───┤
 .flp .song .ptx ► (flp_read, s1_read, ptx_read)
 .dawproject ► (daw_read) ──┤                                                                └──► report
                              ┘
```

1. **A reader per program** (`als_read.cpp`). It only reads: every track, clip, note, warp marker, automation dot, and
   every number of every device under the file's own names (`Bands.0/ParameterA/Freq`). It decides nothing.
   An `.als` is gzip of XML; Live 8 to 12.4 are read (24 public sets checked, plus sets made by Live 12.2.7).
2. **The neutral project** (`foreign.h`): tracks, clips, devices, automation in beats and plain units. Nothing in it
   knows Ableton or Fortuan.
3. **Device rules** (`translate.cpp`): one rule per device of the other program. A rule reads the file's numbers, makes
   Fortuan's device and gives a grade:
   - **Same**: the same thing, every setting carried (Utility).
   - **Close**: Fortuan's device of that kind, the main settings carried; it can sound a little different (EQ Eight to
     Pro EQ, Compressor, Glue Compressor, Limiter, Gate, Reverb, Delay, Simpler, Sampler, Drum Rack).
   - **Plays another sound**: something plays so the notes are heard (Operator, Wavetable and the other synths play Soft
     keys for now).
   - **Left out**: nothing of it is in the song; the report names it.
   A rule also says which knob of the file moves which dial here, so the device's automation follows.
4. **The builder** (`build.cpp`): the song. It knows only the neutral project, so it serves every reader.
5. **The report**: counted per grade while the rules run.

### What is carried from Ableton Live now

- Tempo with its changes and ramps, time signature with its changes, locators (as markers), the loop.
- MIDI, audio, group and return tracks: name, colour, level, pan, mute, sends, groups inside groups.
- Arrangement clips. MIDI: notes, velocity, muted notes, loops (a looped clip becomes one clip per round).
  Audio: place, start inside the file, gain, fades, mute, **warp markers and warp mode** (Beats, Tones, Texture,
  Re-Pitch, Complex). Recordings that are not warped keep their own speed.
- Sets that only live in the Session view: laid out scene by scene, each scene a section.
- Session view clips beside an arrangement: in the clip launcher, a scene for each row.
- Audio clip transpose, where the clip is warped (Live keeps its length then).
- Automation of level, pan, sends and of every device dial a rule names, with straight lines kept straight.
- Sounds: looked for where the file says, then beside the set, then by name anywhere in the set's project folder (so a
  moved or copied project still finds them). WAV, AIFF, FLAC, MP3, OGG, M4A. They are stored inside the song.
- **VST3 plug-ins**: the same plug-in is loaded with the state Live saved, when it is installed here.
- Effects: EQ Eight, EQ Three, Compressor, Glue Compressor, Limiter, Gate, Utility, Reverb, Delay, Echo, Saturator, Redux,
  Auto Filter, Chorus-Ensemble, Phaser-Flanger, Drum Buss, Multiband Dynamics (how close: "How a rule is matched by ear").
  Also the older Auto Filter, Overdrive, Roar, Hybrid Reverb (a hall, not its recorded room) and Channel EQ; not measured.
- Live's synths play the nearest of ours, with wave, filter, envelope and octave: Drift, Wavetable, Analog and Meld the
  Wavetable, Operator the FM6. Their loudness is set against Live's export of its demo song; the report says "Plays another sound".
- The Pitch MIDI effect moves the notes. Arpeggiator: style, speed, gate, steps up (synced speeds read from the
  list's number, 6 as 1/16 and 8 as 1/8: not checked in Live).
- A compressor gets no make-up it did not have: what ours adds by itself is taken off at its output.
- Racks: an Effect Rack with an untouched (empty) chain plays that chain at its fader; else the first chain. a Drum Rack becomes a kit of 16 pads with its samples.

### Not carried yet (the report says so each time)

Clip envelopes, note chance, MPE, take lanes, VST2 plug-ins without a VST3 of the same maker installed, parallel rack chains, effects inside Drum Rack pads, Live's synths as their own sound, MIDI effects other than Pitch and Arpeggiator, sidechain
routing, input routing, Max for Live devices.

## Bitwig Studio (30 Dec 2026)

`bitwig_read.*` reads a `.bwproject` itself (File > Import > Bitwig Studio Project…, dropped, or from the Files tab): tracks and
groups, notes, recordings with their warp markers, the launcher, automation with its curves and automation clips, tempo, markers,
plug-ins (VST3, CLAP, and a VST2 whose VST3 is installed) with their settings. The file is a tree of numbered objects; what each
number means was found by saving small projects and comparing. Tested against Bitwig's own DAWproject of the same song.

## REAPER (30 Dec 2026)

`rpp_read.*` reads a `.rpp` (File > Import > REAPER Project…, dropped, or from the Files tab): tracks, folders and buses, sends,
items with their takes, fades and speed, notes, volume, pan, send and plug-in lines, tempo and time signatures, markers, VST3, CLAP,
Audio Unit plug-ins and a VST2 whose VST3 is installed, with their settings. ReaEQ becomes Pro EQ. Not carried: the pan of one item, JS
effects, its other own effects.

## Cubase (31 Dec 2026, `imports/cpr_read.cpp`)

File > Import > Cubase Project reads `.cpr` (Cubase and Nuendo 5 and later).

Carried: tempo and tempo changes, signatures, markers and the cycle, audio, instrument, MIDI, group, effect and folder
tracks, parts and events, notes, controllers, recordings (also in musical mode), event gain and fades, faders, pans,
mutes, solos, group routing, sends, VST3 inserts and instruments with their settings, automation of volume, pan and mute.

Not carried: Cubase's own effects and instruments, automation of sends and plug-in knobs, event volume curves, inserts
on a send's way, VariAudio and other edits inside a recording, tempo ramps (they play as steps).

Checked against Cubase 15's own exports of two test songs: pans, faders, mono and stereo sounds, sends and groups null at
-129 dB, fades and automation ramps at -50 to -86 dB. A mono recording gets 3 dB less on its clip, as Cubase plays it.

## Logic Pro (31 Dec 2026, `imports/logic_read.cpp`)

File > Import > Logic Pro Project reads the `.logicx` folder (the alternative saved last). The object layout is the one
published by Evilander/logic2ableton (MIT).

Carried: tempo, signatures, markers, tracks in the arrangement's order, MIDI and audio regions, loops, take folders (the
chosen take), notes, recordings, faders, pans, mutes, solos and buses.

Not carried yet: plug-ins, instruments and their settings, sends, automation, fades, flex, tracks with no region.
A panned mono recording sits a little differently (Logic's mono pan law is not applied).
## FL Studio, Studio One, Pro Tools (31 Dec 2026)

File > Import > FL Studio Project…, Studio One Song… and Pro Tools Session…; a drop on the window and the Files tab too.
Tested on small public projects (`native/app/tests/data/imports`) and, for FL Studio, on 192 full-size projects by Misumi Yuko
(github.com/MisumiYuko/MY-FL-Projects, CC BY 4.0, not kept here): all open. **Nothing compared by ear.**

To send an FL Studio song: File > Export > Zipped loop package (unzip it here), and File > Export > Wave file to compare with.

| | Carried | Not carried |
| --- | --- | --- |
| FL Studio `.flp` (`flp_read.cpp`), FL 9 to 26 | a track for each channel that plays, pattern notes, audio clips, samplers with their sample, mixer inserts and buses (level, pan, effects), Parametric EQ 2, plug-ins with their settings (VST3, CLAP, Audio Unit; a VST2 whose VST3 is installed), markers, tempo and tempo automation, automation of channel and mixer level and pan and of VST3 knobs; patterns without a playlist become scenes | send buses and send levels, effect mix and on/off automation, channel pitch, EQ band sweeps, automation in FL's other own devices and in VST2 or CLAP knobs, event automation inside patterns, FL's own instruments and other effects |
| Studio One `.song` (`s1_read.cpp`) | tracks, folders, notes, pedal and controllers, audio events, level, pan, sends, buses, effect channels, VST3 with settings, tempo, markers | automation, fades and gain of events, pattern parts, other takes, its own devices |
| Pro Tools `.ptx .ptf .pts` (`ptx_read.cpp`, libptformat) | audio regions at their places, MIDI notes | tempo (120), levels, pan, fades, automation, plug-ins |

## The mixer a song was made in (30 Dec 2026)

The same song was exported from each program and from Fortuan, 32 bit float, and the two files subtracted. What differed was measured
and copied, so an imported song keeps the sound of its own mixer (song key `panLaw`, clip keys `fis` / `fos` with numbers):

| | Pan | Between two dots of volume | Fades | Clip edges |
| --- | --- | --- | --- | --- |
| Ableton Live | sine, 3 dB up at a side | 40 dB along the dial, below -18 dB a curve; Bezier curves | cubic S with skew and slope | 4 ms in and out, crossed where two clips touch |
| Bitwig Studio | balance, 1.64 at a side | straight on the cube root of the level | S (sine) | none |
| REAPER | balance, straight | straight, or straight on its fader; bent lines are Bezier curves | seven shapes, each with a curve | none |
| Logic Pro | stereo: the other side squared, whole steps of 64; mono: 3 dB up at a side | (v / 90) squared, v 0 to 127 | t / (t + (1 - t) k), k = 1 + curve / 10 | |
| Cubase | balance, straight; a mono sound 3 dB down | dial d: 0.5 (d / 0.570306) squared up to 0.5, straight to 1 at 0.789087, straight to 2 at 1 | straight from the handles | |

The song is as loud as there: the room Settings leaves above (6 dB) comes back at the Master.
Left over against the program's own export: pan, level and sends below -60 dB, fades below -110 dB (Live). REAPER: pan, level and
fades -77 to -129 dB, volume lines about -50 dB. Not the same: Bitwig
glides its automation about 33 ms behind, and each program stretches recordings in its own way.
`fortuan_native_imports_test --sets <folder> --save <folder> --render <beats> --rate <hz>` renders every project of a folder for this.

## DAWproject (27 Dec 2026)

The open exchange format (github.com/bitwig/dawproject, version 1.0): a ZIP with `project.xml`, the sounds and the saved
settings of the plug-ins.

**Tried with Bitwig Studio 6.0 Beta 5** (28 Dec 2026, Ilja's Mac): tracks, groups, sends, routing, markers, clips,
the launcher, note slides and pressure, EQ, compressor, limiter and missing plug-ins arrive. That beta cuts every
automation line and the tempo changes at beat 8 on the way in, also in a four track probe file that passes the
official rules check. Its export writes a note's timbre as -1 .. 1, which the reader turns back into 0 .. 1.

**Who reads and writes it** (checked 27 Dec 2026): Bitwig Studio 5.0.9, Studio One 6.5 (now Fender Studio Pro), Cubase 14,
Cubasis 3.7.1, VST Live 2.2, n-Track Studio 10.2.2, each from that version on. REAPER only with an extension made by others.
Not: Ableton Live, Logic, Pro Tools, FL Studio.

**File > Import > DAWproject…**, a drop on the window and the Files tab open one, as with an `.als`. **File > Export >
DAWproject…** first says who opens it and what goes along, then asks: *Without Sound* or *With Finished Sound*. The second
renders every track and puts it as audio into a group "Finished sound"; the tracks they come from are muted. That is the way
to a program that has none of Fortuan's instruments. After writing, a window lists what stayed behind.

| | Out | In |
| --- | --- | --- |
| Tempo, time signatures, sections (as markers) | yes | yes |
| Tracks, groups, returns, sends (before or after the fader), outputs | yes | yes, a VCA fader is left out |
| Notes with slides, pressure, timbre; pedal, bend, other controllers | yes, muted notes are left out | yes |
| Recordings: warp markers, fades, gain, transpose | yes, edits inside a clip are left out | yes, clips inside clips too |
| Clip launcher | yes (Studio One does not read it) | yes |
| VST3, CLAP, Audio Unit plug-ins with settings and automation | yes | yes, when installed here; the same plug-in in another format opens with its start settings |
| VST2 plug-ins | there are none | named in the report |
| EQ, compressor, gate, limiter | main settings, as the format's own | yes |
| Fortuan's other devices | no: finished sound | |
| Clip envelopes, macros, modulators | no | |

Checking what was written against the format's own rules: `Project.xsd` from its repository, then
`xmllint --noout --schema Project.xsd project.xml` for the files `fortuan_native_daw_test --out DIR` leaves in DIR.
Not yet tried with a file saved by a real other program: `fortuan_native_daw_test --files DIR` opens every one in a folder.

## Save for Live: writing an `.als` (29 Dec 2026)

`imports/als_write.*` writes a neutral project as a Live Set, `imports/unbuild.*` makes that project of a song.

**Tried in Live 13 (beta, 13.0b29, Mac), not in Live 11 or 12.** `fortuan_native_als_write_test --out DIR` leaves six
probe sets, their sounds and a `READ ME.txt` that says what each must show in `DIR/sets`. 29 Dec 2026, on the owner's
Mac mini (Live 11 and 12 are not installed there):

| Probe | Live 13 beta |
| --- | --- |
| 1 Empty, 2 Notes, 3 Audio, 4 Warped, 5 Groups and levels, 6 Tempo change | all open without a message; tracks, clips, names, colours, groups, levels, pan, mute, locators, tempo and signature changes and warping look right |

Saved again by Live (set 5), the reader takes it back with its 6 tracks, 4 clips and 4 sounds. Not checked: the sound
(Live's audio engine was off) and notes one by one.

**What was learned, and from where.** Live refuses a set in which a part it expects is missing, so the document is written
whole, as Live 11.0 (`11.0_433`) saves it: every block with all its values, in the same order. Newer versions convert older sets
when they open them. The structure (element names, order, kinds of values, which numbers must be unique) was read out of public
sets saved by Live 11.0 to 12.4 and compared with what other open source writers do: DawVert (GPL-3), logic2ableton (MIT, whose sets
were opened in Live 12.4.3), AlsSurgeon. No code or table was ported from them, and no file, template or sound of Ableton's or of
anybody's set is in this repository.

- Tracks, and everything automation can point at, share one row of numbers, each used once; `NextPointeeId` stands above all.
- The header is that of Live 11.0 (`Creator`, `Revision`), as Live reads the version there. The set's own note says
  "Written by Fortuan" and holds a sum of the document, so a set Live saved since is told from an untouched one.
- Sounds are named relative to the set (`RelativePathType` 1) and with their full path. The folder can move as a whole.
- A sound that is not warped has its times in seconds; one that is warped has them in beats, with its markers.
- A jump of the tempo is two dots at one place. A change of the time signature is an event of the Master.
- A track's info text says `fortuan:<track>`: that is how a set that comes back is understood.

| In it | Stays behind (the window after writing says so) |
| --- | --- |
| Tempo and time signature with changes, sections as locators | Instruments, effects, plug-ins: their finished sound is there |
| Tracks, groups, names, colours, level, pan, mute | Sends (a return goes as its sound), automation but the tempo |
| Notes with velocity, muted notes | Slides, pressure, note chance, launcher clips |
| Recordings: offset, gain, fades, transpose, warp markers and mode | Edits inside a clip (they are in the finished sound) |

A track without devices goes as itself. Any other goes as two: "Bass" plays its finished sound as one clip, "Bass notes" holds its
notes, or "Bass dry" (off) its recordings. **A file that is there already is never written over.**

## How a rule is matched by ear (the plan for "closest sounding")

A rule is only "Close" on paper until it is measured. The check for one device:

1. A test set in Ableton with one track: a fixed test sound (noise burst, sweep, drum loop, a chord) through the device
   at a few settings (default, each main knob at low and high).
2. Ableton renders it. Fortuan opens the same set and renders it with 421Thalamus.
3. The two files are compared: level (LUFS), spectrum in thirds of an octave, envelope over time. The differences go
   into a table per device; the rule's formulas are tuned until they are as small as the two designs allow.
4. The pair of files stays in the repository as a test, so a later change cannot make a rule worse.

**Measured on 2 January 2027** against Live 13 (beta 13.0b29) on the owner's Mac mini: one test sound (clicks, a sweep,
noise, drum hits, a chord; 44.1 kHz) through each device at two settings, each track exported by Live. Dry tracks match
exactly. The recordings are on that Mac, not in the repository, so step 4 is not done: a later change is not checked by itself.

Level: Fortuan minus Live. Spectrum: mean difference over thirds of an octave. Both in dB, at the two settings.

| Live device | Fortuan plays | Level | Spectrum | Still different |
| --- | --- | --- | --- | --- |
| Saturator (Analog Clip) | Clipper | 0.0 / -0.3 | 0.0 / 0.4 | its curved types are not measured |
| Redux | Bitcrusher | 0.0 / -0.1 | 0.3 / 0.2 | |
| EQ Three | Pro EQ | -0.4 / -0.2 | 0.7 / 0.8 | |
| Echo (filters, ping-pong) | Echo delay | +0.4 / -1.9 | 0.7 / 1.2 | reverb and modulation not carried |
| OTT preset | OTT | +0.7 / 0.0 | 1.2 / 0.4 | other Multiband Dynamics settings are not measured |
| Drum Buss | Strip | +0.1 / +0.5 | 1.5 / 1.4 | |
| Chorus-Ensemble | Chorus | +0.3 / -1.1 | 1.5 / 1.4 | narrower in Live than ours; Ensemble not measured |
| Auto Filter (low-pass) | Auto Filter | -0.1 / +1.0 | 2.1 / 3.0 | Live's LFO is stereo, ours is not; other types not measured |
| Phaser-Flanger (Phaser) | Phaser | +0.6 / -4.5 | 2.2 / 4.6 | with much feedback ours is quieter; Flanger and Doubler not measured |

## Own ideas, in the order they are worth doing

1. **Listening tests per device** (above). The only way to earn the word "closest".
2. **More rules**, by how often devices appear in real sets: Auto Pan, Overdrive, Simple Delay.
3. **Live's synths by ear**: compare each stand-in with Live's own export, then its LFOs and second oscillator. Electric,
   Tension and Collision have no rule yet.
4. **Clip envelopes** (Fortuan has them).
5. **A "missing sounds" step**: point at a folder once, every lost sound is found there by name.
6. **Plug-in knob automation** from an `.als` (from a `.dawproject` it is there).
7. **Drum Rack in full**: more than 16 pads, each pad's own effects, choke groups.
9. **Next readers**: FL Studio (`.flp`, binary, documented by PyFLP), Logic and Cubase (their files are
    closed, but tracks, notes and lines can be found in them; their mixers are measured, see above).
10. **More of the way back** (Save for Live, above): sends, level and pan automation, MPE, launcher clips.

## Adding a reader for another program

1. `imports/<app>_read.cpp`: `bool read<App>(path, Project&, err, deep)` filling `foreign.h`. Device kinds get the
   program's prefix (`"flstudio:Fruity Reeverb 2"`).
2. Name it in `isForeign`, `foreignApp` and `readForeign` (`build.cpp`).
3. Rules for its devices in `translate.cpp`, each with a grade.
4. A test that writes a small file of that program and opens it (`tests/imports_test.cpp` is the model).

Nothing else changes: opening, the report and the Files tab follow by themselves.
