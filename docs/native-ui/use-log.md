# The use log

Ilja, 30 December 2026: "everything that I do in the program gets recorded, but doesn't take up a lot of room as well. So you can check
crashes, or if something goes wrong, since I'm testing it by using it."

**Settings > Developer > "Record what I do".** Off for everybody until it is switched on. The log stays on that computer and is never
sent. (`use-log/on`, an empty file in the settings folder, switches it on at the next start: for a computer looked after from outside.)

| Line | What |
|---|---|
| `press`, `drag`, `held`, `wheel`, `key` | what was under the pointer and what it stands in, where, how far, how long |
| `type` | that something was typed, never what |
| `do` | every command, window, play and stop, plug-in (from `crash::step`) |
| `edit` | every undo step with its new values: `edit Volume * \| tracks.2.vol=0.71 x101`. A drag is one line. Texts show as `(text)` |
| `says` | every message in the corner, with its kind (3 = error) |
| `slow`, `stall`, `gap` | pictures over 25 ms and where the time went; anything over 100 ms on the UI thread; sound gaps |
| `state`, `stat` | the song in a few words; once a minute pictures, time and memory |

**How it works.** `crash/use_log.*` writes into a file of 1 MB that is mapped into memory, like the crash trail: a line is a copy of a
few bytes, there is no thread, no timer and no disk call, and the audio thread is never touched. What was written survives a crash.
At most 40 files, 200 lines a second, nothing with less than 500 MB free. `feedback/use.cpp` says what goes in.

**A new feature needs nothing** if it is a command or an undo step. Anything else: `use::line("do", ...)`, UI thread only, `use::clean`
if a name could be in it.

**The black box** (2 Jan 2027, for 1.882): Settings > General > "Keep last 30 seconds before a fault", on. While the log is off, the same
lines go round in one file of 192 KB, `last-faults/now.use` (`use::beginBox`), also on Windows. `use::keep("sound gap")` writes the last
half minute as a text beside it: after a sound gap while playing, a freeze over 3 s, a plug-in that stopped; each kind at most once a
minute. After a crash the next start does it. 20 texts stay, crashes longest. Help > Last Faults shows them (`feedback/faults.cpp`).
Nothing of it is sent. Something new that can go wrong: one `use::keep("...")`, UI thread only.

**Looking for trouble** is `tools/use-log/use.py`, a script without AI or network. `use.py install` (Mac) starts it every minute: it finds
crashes, hangs (with where the program stands), errors, sound gaps, slow pictures, stalls, many undos in a row, and pressing the same
thing again and again with nothing happening. Each becomes a small text with the minute before it in `use-log/troubles`; the same
one is counted, and written again at most once an hour. `List.txt` has all of them, the most serious first.

**For an AI:** read `List.txt`, then only the texts it names; `use.py around 14:05` for a time Ilja mentions. Never the whole log. It
is Ilja's own use, and this repository is public: findings go into a branch or pull request in your own words, never copied.

It is a record, not a replay: a problem is repeated by hand or in a test from the lines before it.

Tests: `fortuan_native_use_log_test` (`--bench`: what it costs), `fortuan_native_feedback_test` (in the app), `tools/use-log/test_use.py`.
