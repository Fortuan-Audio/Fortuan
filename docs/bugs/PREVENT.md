# Bugs not to write again

From the whole-program hunt of 31 Dec 2026 (ChatGPT GPT-6.3 Astra, 56 likely bugs, each re-checked by a second pass). The causes,
not the single bugs. CLAUDE.md carries the eight rules; this page says what each came from.

| Rule | Found by the hunt |
|---|---|
| 1. What is started is ended where it was started | pedal left on the old track; pad released in another mode; Canvas voice after a mode switch; note held through a plug-in graph rebuild, a full MIDI queue, a skipped CLAP block, an unplugged controller, a Chance edit, Sing drums with no note-off |
| 2. A new kind of thing joins every list | Clips recording missing from "are we recording"; plug-in and ARA state missing from Time Machine; embedded audio not converted; Sample Delay applied twice and Bass Mono kept in bounces; volume and pan automation dropped from a bounce; panic without the pedal; new MIDI ports never reach clock sending; undo states skip the silent-audio repair |
| 3. One rule lives in one place | recovery conflict asked only on manual recovery; mute judged by fader volume; punch and fixed-length with their own stop time; standby archive keeps renewed entries |
| 4. Nothing is frozen at the old rate, tempo, buffer or device | playhead and loop move on a rate change; reversal inside the cooldown is lost; monitor margin for the old buffer; recording at half speed after a rate change; trimmed audio returns after a tempo change; time edits without the tempo map; loop wrap converted in beats; wrong microphone still open; second ASIO output stops the first |
| 5. Every time says which clock it is on | volume automation early on delay-compensated tracks; MIDI sync sent early; take at song start lands late; take end cut by a fixed 350 ms; delay compensation capped at one second |
| 6. The sound thread does not build, allocate or wait | Kick rendered on first hit; reverb impulse built live; Pro EQ allocates; Metro simulates the whole song; unbounded LV2 queues; 3 and 5 ms waits on reload; 25 ms wait for an isolated plug-in; two ALSA threads on one FIFO |
| 7. A thread or callback has one owner who ends it first | fading set-list song freed while read; finished preparation applied to a removed song; live take's source song closed; window joins itself; plug-in callbacks outlive the plug-in; scanner answers a destroyed engine; Quit flag not reset after Cancel |
| 8. Ends are checked: writer and reader, smallest and largest | song with more than 2,000 tracks saves but never opens; archived-only song treated as empty; autosave deadline with no timer; 20 kHz to 30 Hz in 1 ms rings 36 times louder; export limiter clicks; export tail plays the next clip; hard-panned import written to the wrong side |

A hunt finding is likely, not proven: show it with a test that fails, then repair the cause.
