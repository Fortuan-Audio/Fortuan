# Native app: analysis and AI (stage 15)

Code in `native/app/ai/`. `AppCore` owns one `ai::AiServices`, which registers the commands and opens the panels.

| Part | Files | What it does |
|---|---|---|
| Jobs | `net.h/.cpp` | Two worker threads; `run(work, done)` runs `done` on the UI thread. A zero-size view wakes the window every 0.1 s only while jobs run (no timer of its own). |
| HTTP + keys | `net_mac.mm` (NSURLSession, Keychain), `net_win.cpp` (WinHTTP, Credential Manager), `net_none.cpp` (Linux/web: no HTTP, keys in memory) | Assistant calls, model downloads. |
| ONNX Runtime | `onnx.h/.cpp`, header in `native/third_party/onnxruntime/` | 1.22.0 C API, loaded with dlopen/LoadLibrary. The library is downloaded on first use (`ModelStore`, SHA-256 pinned per platform) into `<settings>/models/`. fp16 models are converted at the edges. |
| Models | `models.h/.cpp` | `ModelStore` (download to `.part`, check SHA, unpack a member of a .tgz/.zip), `CortexStore` (the `cortex-models` release manifest, port of desktop/cortex-models.js). |
| Unmix | `unmix.h/.cpp`, `limits.h/.cpp`, `graphs/` | The first model in the list: seven parts by several models, and every split beside the app (section below). |
| Stems | `stems.h/.cpp` | The single models: HTDemucs 4 and 6 (chunks of 343980 with 25% crossfade), Kim vocals, BS-RoFormer SW, karaoke (RoFormer STFT in/out), and Quick (built-in HPSS + bands). Stems go to `<settings>/stems/<name>-<model>/`. Adding them as tracks waits on arrangement editing. |
| Listening | `listen.h/.cpp` | Sample library: `aj_listen.h` features, chroma, key, words; Find similar (z-scored weights), Fits this song (key + tempo). Listens only when idle, saved to `samples.json`. |
| Mix check | `rest/mix*.cpp` | See [mix-check.md](mix-check.md). |
| Generate | `generate.h/.cpp`, `gen_maker.h/.cpp`, `gen_parts.h`, `generate_window.cpp` | `generate`: the 20 genres and the short makers the assistant and Start me a loop use. `gen_maker`: everything the window makes, without a window. Its kinds (`Kind`): Drums (a kit of five, each with its own steps, also set by hand: `Eu::hand`), Bass, Melody, Chords (genre, classic, chord lane, Chord Match set), Follow (key per bar and chord per bar of another clip, audio through the engine's `a2m`), Edit (`change()`); `busy`/`loose` are one hand for the settings that belong together; presets as JSON. `gen_parts`: the window's own controls. `generate_window` (Ilja's picks of 26 Dec 2026: LY2 KD2 DR1 CT3 TK1 PC0 BT3): a wide window under the note editor (`SongBridge::notesRect`). Left: Make, Style, Sound and Key as drop-downs, the drum rows or the bass's steps, the takes (every one is kept, each kind has its own, another clip starts anew). Right: the busy and loose pad, the main settings, More (pref `generate.more`). It works on the clip in the note editor, or a new clip on the selected track. It is live: every change goes into the clip and its loop at once and starts the sound (looking at another drum or opening the window writes nothing), all of it ONE undo step. Before / After swaps the clip's old notes in and out while it plays; Keep my notes adds to them (off each time the window opens). Stop only ends the sound; after it changes are written silently until Play. Apply keeps the notes, gives the loop back, writes the song's chords and closes the window; closing without Apply (or opening another clip) puts the clip back (an edit made meanwhile stays). A new take leaves kick, snare and drums set by hand alone; so does the pad. Own presets: pref `generate.presets`, in the Sound menu and under ⋯. `View::noNotes`: notifications stand above the window, not over its Apply. |
| Sing | `singToNotes` in `ai.cpp` | `aj_pitch.h` a2m pitch track to notes. |
| Assistant | `assistant.h/.cpp`, `skills.cpp` | axolotl chat: Claude, Gemini, Groq, OpenRouter, Ollama, OpenAI, your own (OpenAI-compatible). One Skills registry (song, mix, music, devices, commands, teach); local answers for the chips without a key; up to 12 tool rounds; monthly cost stop; one undo step per answer. Claude models: Opus 5.6 (default), Sonnet 5.6, Haiku 5.5, Fable 5.2. |
| Production skills | `studio.h/.cpp`, `song_edit.h/.cpp`, `rx.h/.cpp`, `skills_mix.cpp`, `skills_arrange.cpp`, `skills_write.cpp` | See below. |
| Screens | `screens.cpp` | Assistant (panel #101116, bubbles #1c1f28, "Hi, I'm axolotl."), Generate, Split into stems, Samples, Cortex models, mix answers. |

Check: `build/fortuan_native_ai_test --out DIR [--song F]` (archives, SHA, STFT round trip, stems with stand-in ONNX-shaped models, listening,
mix, generate, sing, assistant against a fake AI, screenshots of every panel, idle = no frames). A real model run:
`FN_ORT_LIB=libonnxruntime.so FN_STEM_MODEL=htdemucs.onnx FN_STEM_WAV=song.wav`.

Written notes (Generate, the assistant's beats/chords/melodies) become a new MIDI clip on the selected instrument track after its last clip, one undo step. The wireframe axolotl (frame/axolotl.h) turns behind the chat: in the free space under the greeting while the chat is empty, then it glides down, fainter, its head looking out from behind the buttons (`AxoBehind`, an overlay with a kept picture, 20 a second).

Listening before adding (22 Dec 2026): a finished split adds nothing by itself. The window shows a row for the original and
one per stem (switch, play, waveform, average level); `SongBridge::hear` plays a row through the preview voice with the samples
shared, not copied, and a second row goes on from the same place. Add makes the switched-on stems tracks (`SongBridge::addStems`,
`Song::addStems`): in place of the clip they came from, or from the song's start for a file. Tests: ai_test, clip_menu_test.

Stage 15b: split stems become new audio tracks (SongBridge::addAudio in AppCore: Song::addAudio + addAudioClip per stem
on a new track at beat 0, Song::amendNext() merges them into one undo step; saved as FLAC parts at the next save).
AI voices (ai/voice.{h,cpp}, window "AI voices", command audio.voiceAi): OpenVoice V2 (MIT) ref_encoder + converter ONNX,
downloaded once (pinned SHA-256, <settings>/models/openvoice-v2-fp16); spectrogram/noise/4 s chunks as desktop/voice-ai-worker.js;
three built-in blends (VocalSet colours), "Make a voice from an example" (saved in <settings>/voice-ai/voices/<id>.json),
"Sing with this voice" converts a WAV and adds the take as a new audio track. Not ported: the page's pitch fitting
(colours per semitone, probe runs), choir layers, the Voice device's note-following render.

Not done yet: Synapse/Cortex rendering inside the engine (they are engine devices), Mac/Windows HTTP only tested by CI compile,
a real OpenVoice run (only stand-in graphs in CI).

## The assistant's production skills

They answer a sentence without any AI, and the AI uses the same code as tools. The buttons Mix, Dynamics, Write, Arrange and Sound over the
suggestions list every sentence (`Skill::menu`); `ai_test --skills` sends each one to a made-up loop (one undo step, no clip over another, undo brings the
song back exactly).

| Skill | Says | Does |
|---|---|---|
| Sidechain (S1 to S18) | "sidechain the bass to the kick, 3 ways", "duck the music under the vocal", "ways to sidechain" | Ducker, Volume Shaper, Dynamic EQ, multiband, ghost trigger, ... as versions A to D |
| Glue (G1 to G16) | "glue the drums", "put a drum bus on the drums" | groups the tracks when needed; bus or parallel compression, saturation, room, ... |
| Transitions | "transition into bar 17", "add a 2 bar fill into bar 9" | fill, crash, reverse tail, riser, sweep, tape stop, gap, impact |
| Bass lock, B versions, shared spaces | "lock the bass to the kick", "make a B version", "set up shared spaces" | three versions each |
| Arrange | "arrange my loop", "arrange it as a trance track" | the loop becomes a full structure with sections |
| Write | "write techno drums", "neo-soul chords for 8 bars", "melody over the chords", "another one" | 19 grooves, the chord sets, melodies that follow the chord lane |
| Sound | "make a reese bass" | 13 recipes: instrument, effects, settings |

Skills that listen (`skills_listen.cpp`, `skills_checks.cpp`, `skills_fixit.cpp`, maths in `measure.*`, song changes in `moves.*`):

| Skill | Says | Does |
|---|---|---|
| Mix check | "check my mix" | levels, loudness, clashes per band, on the loudest 16 bars |
| Levels | "gain staging", "balance the mix" | device gain to -6 dBFS peak; faders by role, at most 6 dB each |
| EQ room | "make room with EQ" | low cuts and small dips; the more important sound keeps its place |
| Master | "master it", "master it for the club", "level match the master" | a level-matched chain, measured again up to the style's loudness and ceiling |
| Low end and mono | "check the kick and bass phase", "check my mix in mono", "make the lows mono" | flip or nudge, width, Utility mono |
| Vocals | "set up a vocal chain", "ride the vocal" | EQ, compression, de-ess, returns; a volume lane |
| Fix-it list | "fix-it list for my mix", "fix 1", "undo 1", "re-check" | numbered findings, each its own undo step |
| Reference, energy | "match my mix to a reference", "energy map of my song" | compares with the song's reference; loudness per section with things to change |
| Export check | "export check" | peaks, loudness, format settings |

`Ear` (`ear.*`) renders through `SongBridge::listen` (the engine's file render, one at a time) and keeps what it heard per track until that track
changes. The first listen on a big song takes a while (Fractals, 26 tracks: about 90 s), later ones are instant. A song change during a render
stops the answer; `ArrangeScreen` loads the changed song once the engine is free. Check: `build/fortuan_native_listen_test --out DIR
[--song F.421 [--ask "Master it"]]` with the real engine. The browser preview has no file render and keeps the older estimates.

Rules for a new one:
- Change the song through one `Edit` and one `Studio::commit`; never while only answering a question (`isQuestion`).
- Versions hold a whole song value each. Switching applies the difference (`mergeChange`), so changes made by hand in between stay.
- Measure nothing unless asked, and nothing while the song plays. Thresholds that were not measured are called starting points in the answer.
- The conversation sent to Claude only grows: the system text is fixed when a talk starts and news goes in front of the next message
  (`Assistant::send`). Changing earlier turns, or the tool list, makes Claude refuse its own thinking blocks.

## Fortuan's own model (2 Jan 2027)

The trained 4B answers in the assistant as "Fortuan's own (on this computer)" (`own_tools.*`, `own_model.*`, `own_chat.cpp`).
It is listed only when `<settings>/models/fortuan-4b/` holds `fortuan-4b.gguf` and `llama-server` (llama.cpp, MIT; Mac and
Linux so far). The helper is a process of its own on 127.0.0.1 behind a fresh key, at low priority; a shell ends it when the app
goes. It knows only the 16 commands it was trained on; `own_tools.cpp` writes the song the way its lessons did and turns the
calls into one undo step. The built-in skills still answer their sentences first.

- **Test Yourself** runs the fixed cases of `ownCases()` on a made-up song: right or wrong, seconds, memory, sound dropouts
  while a song plays.
- **That Was Wrong**, an Undo of its change, a call it could not do and a failed test case are kept in
  `<settings>/own-ai/misses.jsonl`. Nothing leaves the computer. Turning them into lessons is not built yet.
- Not yet: getting the files onto other computers by itself, Windows, other commands than these, the engine's own learning
  parts as tools.

## Unmix, and splits beside the app (task UNM, 30 Dec 2026)

Vocals, Drums, Bass, Guitar, Piano, Sax & Brass, Other; behind More also Kick, Snare, Toms, Strings and Synth. The band comes from HTDemucs 6 (Fast) or BS-RoFormer SW, Sax & Brass from
the "wind" part of ZFTurbo's 53-instrument BS-RoFormer, cleaner vocals, drums and bass in High from Meta's Stem Fission (small). The parts always add up to the song:
Other is the song minus every ticked part.

- Fast: `n6`, then `wind`. Balanced: `sw6`, then `wind` on what is left. High: the same, then vocals, drums
  and bass from `fis` and guitar and piano from `sw6`, on the song without the horns.
- Own order: dragging a part up in the list takes it out alone before the parts under it; neighbours still in the usual order share
  a pass (`unmixPlan`). Each later pass hears the song without what is gone. It is slower and often less clean than the usual
  order, which is why the window only offers it.
- Two results: the last one stays beside the new one, switched while it plays at the same place (only when it takes under an eighth
  of the memory).
- The horns are taken from the song without the whole band, also when the band is not ticked: that is 2 to 3 dB.
- Measured on 12 s of three MUSDB18 test songs with real horns (URMP) mixed in at -6 dB. SDR in dB, higher is cleaner:

| | Vocals | Drums | Bass | Horns | Other |
|---|---|---|---|---|---|
| Song 1, Fast (horns first) | 9.6 | 7.5 | 9.6 | 11.0 | 7.8 |
| Song 1, Balanced, horns first | 12.9 | 10.4 | 10.5 | 11.1 | 10.0 |
| Song 1, Balanced | 13.1 | 10.4 | 10.3 | 14.1 | 10.4 |
| Song 1, High | 13.8 | 10.6 | 10.9 | 14.1 | 10.8 |
| Song 3, Balanced | 8.9 | 11.0 | 13.2 | 13.8 | 7.5 |
| Song 3, High | 9.6 | 11.0 | 13.4 | 13.8 | 7.6 |

- High since 2 Jan 2027 takes vocals, drums and bass from Stem Fission instead of `sw6` and `vox`. Song 1 by Meta's own program, same
  mix and seconds: 14.0, 11.2 and 11.7 dB where High had 13.8, 10.6 and 10.9. The app's path against that program on 8 s of song 3:
  11.4, 12.1, 14.9 against 11.6, 12.3, 15.1. It needs about 2 minutes for every 4 seconds on 3 slow busy cores.
- Only vocals, drums and bass ticked, 12 s of each song without added horns, the app's own split program (dB; 20 s of sound, 3 cloud cores):

  | | Vocals | Drums | Bass | Took | Peak memory |
  |---|---|---|---|---|---|
  | Song 2, Balanced | 18.1 | 14.7 | -1.2 | 2.4 min | 4.0 GB |
  | Song 2, High | 18.7 | 16.0 | 1.0 | 9 min | 3.3 GB |
  | Song 3, Balanced | 9.7 | 11.3 | 13.3 | 1.9 min | 4.0 GB |
  | Song 3, High | 10.2 | 12.0 | 14.7 | 8.5 min | 3.3 GB |
  | Song 1, High | 15.0 | 11.7 | 12.2 | 8.7 min | 3.3 GB |

  Song 2's bass is low in both because a second deep instrument counts as "other" there.
- A dial from less leakage to more detail: measured and left out. Giving each bin more to its loudest part, or the quieter or louder of
  Balanced's and High's answers, moves leakage by 1 to 2 dB, and the part gets no cleaner than High is. The average of both is no gain either
  (vocals up to 0.4 dB better, bass up to 1 dB worse).
- The kit out of Drums or out of the song (programmed kits from one-shots in two songs, dB): kick 20.2 and 4.9 against 14.9 and 3.0,
  snare 3.8 and 7.9 against 5.1 and 7.1. Strings (two real string stems in songs): 8.3 after the whole band against 3.1 out of the
  song; the other one failed both ways (0.2 and 0.3). So parts behind More depend on the song, much more than the first seven.
- The synth goes first, out of the whole song: after the band nothing of it is left, because the piano and guitar models take it
  (10 s, dB: lead 3.4 from the song, 0.0 after the band). Strings measured about the same out of the song and after the band.
- Tried and left out: Kim's vocals before the band (worse than Balanced), left and right swapped and averaged (0.05 dB for twice the
  time), the horns once more after the second pass (0.5 to 0.6 dB worse). Three short clips are few: measure again before
  trusting a difference under half a dB. Nobody has judged it by ear yet.
- `fis`, Stem Fission v1-Small: two published weight files (1.7 GB), our own two small graphs beside them
  (`tools/native-app/make_fission_graphs.py`) that read the weights in place. `StemSplitter::fission` goes chunk by
  chunk: `fissionMel` and the encoder (what it hears is 80 MB for 8 seconds, too much to keep for a song), then the separator.
  The spectrum goes in as left real, left imaginary, right real, right imaginary; the masks come back with all real parts first.
  Mixing that up cost 7 dB and no error. Their sizes stay open through the
  input `one`: with known sizes ONNX Runtime holds on to freed values (7.9 GB). Same output as Meta's program: 123 and 126 dB.
  On Linux `splitWork` also tells the C library to hand memory back.
- Every model but Quick runs in a program of its own: this same program with `--split-work <folder>` (`splitChild`, first in every
  `main`). It has the lowest priority, leaves two cores free, holds one model at a time and gives nothing back into the app but WAV
  files. The app looks five times a second (`limits.h`): over 60 % of the computer's memory, or too little left for the rest,
  and it is stopped with a message. Peak seen: about 4 to 5 GB. A crash there is a message too. If the app goes, so does it.
- Licences: Stem Fission and Kim's vocals MIT. HTDemucs, BS-RoFormer SW and the 53-instrument weights have no licence of their own stated (the code
  around them is MIT), so they are downloads the user starts and never part of the app.
- `wind`: the download is the published checkpoint; `unpackWind` turns it into the two weight files that our two small graphs read
  (made by `tools/native-app/make_bsr53_graphs.py`). The trunk is the same in all of that model's instrument files and lies once, in
  the folder `wind`; kick, snare, toms, strings and synth each add their own 25 MB. Strings come out in the same pass as the
  horns. The kit comes out of Drums (`UnmixStep::from`), which then shows as "Rest of drums".


### Find Instrument (2 Jan 2027, `ai/find.h`)

Mark an area in a clip's spectrum, press Find Instrument under it: the 53-instrument model hears the ten seconds around the mark
once, then each instrument's small part says what it would take. The share of the marked sound it explains (1 - what is left / what
was there, over the marked bins) ranks them; the best five can be heard, Take out runs that instrument over the whole clip and puts it in a layer
of its own beside the one it came from (`SongBridge::addLayer`). With layers there it listens to the chosen layer, else to Other.

- Two kinds of split: `find` and `one:<instrument>`, both beside the app like the others. One download of 1.4 GB (`unpackAll`), after which
  the parts behind More in Unmix need none.
- Trial, 10 s of songs with a real instrument mixed in, the mark where it stands out most, 2 s and two octaves or so: saxophone,
  trumpet (as wind, brass), two string groups and a synth lead came first; a synth pad was called strings, and that
  part took it out at 7 dB. How clean: 1 to 7 dB for the first guess, and the second was 1 to 5 dB cleaner in three of the six. So the window
  lets you hear them instead of choosing by itself.
- Looked at and not used: Banquet (find by example; its weights are for non-commercial use only).