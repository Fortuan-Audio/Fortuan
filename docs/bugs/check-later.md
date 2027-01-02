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
- 2027-01-01: an X11 plug-in editor can leave events queued without a readable socket. Grok review, `native/engine/plug/plug_ui_x11.cpp`. Need an editor and a repeatable way to strand its pending events.
- 2027-01-01: the diagnostic probe can stall between fork and exec. Grok review, `native/host/diag.cpp`. Need a check that trips the child while another parent thread holds an allocator lock.
- 2027-01-01: a failed VST3 or CLAP process call may replay a batch it already heard. Grok review, `native/host/vst3_format.cpp` and `native/host/clap_format.cpp`. Need a plug-in that consumes events before reporting failure and an audible stuck-note check.
- 2027-01-01. Mix audit claim 1. Cross-path reads of the newest note, loop round and Stage send level, and the 16-pass routing limit. Need a split-render regression with the offending routing and a timing or ThreadSanitizer check.
- 2027-01-01. Mix audit claim 2. Long note-effect warm-up and note or controller scans on seek and loop wraps. Need a dense song that demonstrates a missed audio deadline without changing which notes or controls are chased.
- 2027-01-01. Mix audit claim 3. Metering all playback tracks on the device thread may cost its callback budget. Need callback timings with Mixer meters enabled on a large project.
- 2027-01-01. Mix audit claim 4. A preempted pool worker can leave a reserved entry unwritten, and wake tokens can outlive a worker's idle interval. Need a controlled scheduler test and evidence of the callback cost of sleep, yield and job ordering.
- 2027-01-01. Mix audit claim 5. Sing's render-time rate-mismatch branch and the cost of lane polling, chain scans, timing reads and clip curves. Need to reproduce the rate mismatch on a supported path and profile the recurring work.
- 2027-01-01. Mix audit claim 6. Cache contention and per-frame ring indexing. Need hardware counters or a reproducible callback timing regression.
- 2027-01-01. Mix audit claim 7. Possible clicks when reduced latency changes the clip cursor, when playback enters or leaves live-only mode, and when the follow-mode ring corrects its fill. Need sample-level checks through the actual device transitions.
- 2027-01-01: audible warble and aliasing from sample slips with Ableton Link (engine audit item 6). A one-sample slip changes the read speed by up to 5.35% at 32 frames or 2.50% at 64 frames in `native/engine/mix/np_link.h`. Need an end-to-end Link recording with measured sidebands and a check of live input, speaker buses and outboard timing before changing the slip path.
