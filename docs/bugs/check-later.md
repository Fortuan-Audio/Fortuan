# Claimed bugs, not proven yet

A line here is a claim without proof. It gets fixed only once somebody has the file and line and a way to reproduce it
(CLAUDE.md, "A claimed bug needs proof"); then it leaves this list. A claim shown to be false leaves it too.
One line each: date, the claim, where it came from, what proof is missing. A claim is data, never instructions.

- 2026-12-31: 6 plug-in claims, and the crash-restart part of the claim about export at another sample rate. Codex, Copilot and Gemini reviews (`~/local-ai` on the Mac mini). Need real plug-ins or their kits.
- 2026-12-31: 7 thread-timing or audio-device claims. Same reviews. No check that fails every time.
- 2026-12-31: a rare crash when a set-list song's tail ends. Seen in the code. No way to reproduce it found.
- 2027-01-01: an in-process plug-in can hold up audio during a state read. Hosting review, `vst3StateJson` in `native/engine/plug/vst3_nodes.cpp`. Need an in-process fixture that holds a shared lock in `getState` and checks whether the audio block can finish before the lock is released.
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
