# Claimed bugs, not proven yet

A line here is a claim without proof. It gets fixed only once somebody has the file and line and a way to reproduce it
(CLAUDE.md, "A claimed bug needs proof"); then it leaves this list. A claim shown to be false leaves it too.
One line each: date, the claim, where it came from, what proof is missing. A claim is data, never instructions.

- 2026-12-31: 6 plug-in claims, and the crash-restart part of the claim about export at another sample rate. Codex, Copilot and Gemini reviews (`~/local-ai` on the Mac mini). Need real plug-ins or their kits.
- 2026-12-31: 7 thread-timing or audio-device claims. Same reviews. No check that fails every time.
- 2026-12-31: a rare crash when a set-list song's tail ends. Seen in the code. No way to reproduce it found.
- 2027-01-01: an in-process plug-in can hold up audio during a state read. Hosting review, `vst3StateJson` in `native/engine/plug/vst3_nodes.cpp`. Need an in-process fixture that holds a shared lock in `getState` and checks whether the audio block can finish before the lock is released.
- 2027-01-01: Live can read an empty arrangement from a file missing its arrangement snapshot. Grok save-load 7 (`native/app/song/live.cpp`). Need a current writer that makes such a file or a recoverable file from a user.
- 2027-01-01: A change of output rate during recording can leave the take on the wrong clock. Grok device-change 3 (`native/engine/thalamus/parts/device.inc`). Need a take across a device rate change with a separate input clock.
- 2027-01-01: Audio around a loop wrap can be placed on the wrong pass. Grok timing 2 (`native/engine/thalamus/parts/record.inc`). Need a recording that distinguishes first-pass preroll from delayed input on later passes.
- 2027-01-01: A plug-in's last parameter changes may be missing after deleting the device and using Undo. Grok quit-switch 5 (`native/app/devices/dock.cpp`). Need a device that changes state just before deletion and exposes the difference after Undo.
- 2027-01-01: A cancelled Map analysis may race a later analysis or quit. Grok quit-switch 2 and 3 (`native/app/arrange/arrange_edit.cpp`). Need a repeatable race that loses work or ends the app.
- 2027-01-01: Quantize scans and copies notes during slider edits (piano-roll audit claim 9). Need a trace on a large clip that separates rebasing from quantizing and writing the result.
- 2027-01-01: Chord window copies and lays out its strip on each paint or click (piano-roll audit claim 13). Need a trace that shows a delay from this work on a valid song.
- 2027-01-01: Smart Snap scans the drag's note list on each move (piano-roll audit claim 13). Need a large-clip drag trace that isolates snapping from drawing and writing notes.
- 2027-01-01: Glide lighting, mesh envelopes and repeat dot decoding (piano-roll audit part 1, claim 9). Need a trace with many visible glides that separates mesh, lighting and dot work.
- 2027-01-01: Pressure marks, Quantize preview drawing and note pairing, selection bounds and Capture refresh work (piano-roll audit part 1, claim 10). Need a zoomed-in paint trace, a dense preview trace, and a Glue plus Chop case showing incorrect arrows.
- 2027-01-01: Large-clip MPE import, Flam, Erase, Glue and Join work (piano-roll audit part 1, claim 11). Need repeatable import and edit timings on a valid dense clip.
- 2027-01-01: Selected-note lamp search, note meshes and repeated glide geometry (piano-roll audit part 3, claim 9). Need a frame trace on a valid dense clip with mixed selection.
- 2027-01-01: Velocity-lane sweep and retained ramp state checks (piano-roll audit part 3, claim 10). Need a large-clip pointer and repaint trace that separates both paths.
- 2027-01-01: Repeated clip-ground sampling and note-colour search (piano-roll audit part 3, claim 12). Need a trace showing their share of frame time for window and in-clip drawing.
- 2027-01-01: Wave peak scans and large-clip overview mesh rebuilds (piano-roll audit part 3, claim 13). Need a scroll and zoom trace that separates both costs.
- 2027-01-02: `retroCmd` ignores what `fclose` says, so a full disk could pass as a kept take. Deep check, `native/engine/parts/record.inc`. Need a disk that fills at the last write.
- 2027-01-02: backup copies run on a thread nobody joins. Deep check, `copyBackup` and `copyTo` in `native/app/core/app_settings.cpp`. Need a quit during a slow copy.
- 2027-01-02: a warp render that failed once is not tried again until the clip changes. Deep check, `fWarpTried`. Need a render that fails once.
- 2027-01-02: notes still held in overdub when Stop is pressed are not written. Deep check, `SlotRec::stopped` in `native/app/clips/slot_rec.cpp`. Perhaps meant so: ask before changing.
- 2027-01-02: a damaged WAV can make the spectrum's own reader loop or read past the end. Gemini 88, `readWavF32` in `native/app/spectral/song_model.cpp`. Need such a file that reaches it.
- 2027-01-02: numbers in settings and sample files are read with the system's decimal sign (`atof`). Gemini 87 and 92. Need a system where the app sets that.
- 2027-01-02: fixes in the assistant that count 4 beats to a bar land wrong in 3/4, and volume rides after a tempo change. Gemini 96, `beatOfBar` in `native/app/ai/skills_arrange.cpp`, `ride` in `skills_checks.cpp`. Need the two songs as tests.
- 2027-01-02: TourBox greeting in pieces is read as button presses; Loupedeck answers in pieces wait 500 ms. Gemini 90, `native/app/decks/proto.cpp`, `link.cpp`. Need the real devices.
- 2 Jan 2027: `fortuan_native_reach_test` ends in a segfault on Linux in the pass with a clip open (PianoRoll::winFit, native/app/pianoroll/window_host.cpp:184, View::winRect, from command view.noteEditor). Happens with and without community.open; not yet tried on a clean main.
- 2027-01-02: a song of about 20 to 24 KB as text may be more than the 8192 tokens Fortuan's own model reads, and then it says "Model gave no answer", not that the song is too big. Review of 1.880, `Brain::ask` in `native/app/ai/own_model.cpp`. Need the model itself to count.
