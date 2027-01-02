# Safe on stage (30 Dec 2026)

What keeps the sound going and the work safe when something outside goes wrong. Read it before touching the sound thread, the
unplugged card, recording files or any code that reads a file.

## The sound thread never waits
- Rule: nothing between a call for sound and its answer takes or gives back memory, waits for a lock, opens a file or sleeps.
- `native/common/rt_check.h` marks the stretches (`AL_RT_SCOPE`): `render()`, the input, the thread that plays ahead, the workers.
  `AL_RT_REST` marks a place that may wait, with its reason beside it.
- Check: `tools/native-lab/rt_check.py` on a build with `-DAL_RTSAN=ON` (clang 20). GitLab's job `rtsan` runs it when the code changed, at most once
  a day (`CHECKS` in tools/release-watch/conductor.py), and fails with the place. native-ci.yml has the same job for when GitHub starts again.
- What helps: `Params::Give` (a list that arrives changes places with the old one), `Processor::bring` (big things are made on the
  sending thread), `Instrument::places` (room for every number).
- What was made elsewhere is handed over with `native/engine/core/shelf.h`: `Shelf` (the newest table counts), `Brought` (a part only one
  way of a device needs), `Keep` (so the sound thread is never the last to let go). Never `std::atomic_load` of a `shared_ptr`: it locks.
- The same check plays every effect and instrument with every preset, dial and menu (`native/tests/rt_devices.cpp`). A new device is in it
  by itself. `rt_devices <catalog> <presets> - sums` says how loud each one was: compare it before and after a change that must not be heard.
- After `Processor::set(np)`, numbers and texts in `np` can still be read, a list cannot (it has changed places): read it in `p`.
- A device that holds others (Rack, Serpent) works out their new settings in `bring` and hands them over with `Post`; the message carries the
  mark `_brought`. Without the mark (an export, a test) `set` works them out itself.

## Stage lock (2 Jan 2027, for 1.882)
- Setting `live.lock`, off by default. On while Live is on and the song plays (`song/stage_lock.h`, wired in `core/stage_lock.cpp`).
- Two kinds. `again("stop")`: Stop, Live and Stop all sound go through with a second press within 3 s. `holds()`: everything else that
  would end the sound (another song or tab, closing it, quitting, an export, the sound card's settings, measuring) waits for Stop.
- Ask it where the sound would stop, in the function every button, key, menu, controller and the assistant come by. A command that
  reaches no such place goes into `AppCore::wireStageLock`; so does a setting that opens the sound card (`Prefs::holds`, only for what a
  press or a command changes).
- Never held: the set list, Link, MIDI clock and the DAW around Fortuan, an unplugged card, the computer shutting down.
- Test: `fortuan_native_stage_lock_test` runs every command once during a Live song, then random clicks. `--off` counts without the lock.

## Show rehearsal (2 Jan 2027, for 1.882)
- Set list > Rehearse, Live > Rehearse Set (`set.rehearse`, `core/rehearsal.h`). Plays 20 s of every song with a random press every
  0.1 to 0.5 s (parts, holds, Mutes, macros, XY pad), and the change to the next song as in the show.
- It is this same program started with `--rehearse <folder>`, at normal priority (`ai::Child::gentle` off), on the show's sound card and
  buffer, silent (`SoundPage::hush`). It works on copies of the songs and the settings in the temp folder, which goes afterwards.
- It talks in lines: `song`, `press` (before the press, so a crash names it), `say`, `load`, `done`, `end`. When it falls, that is the song's
  result and a new one plays the rest. It ends as soon as somebody plays, and when the app is gone.
- It says: a crash and the last press, sound that came late, a load from 80 %, plug-ins that stopped or are not here, missing sounds, a
  song that cannot be opened or follows only after a stop. The ready check shows the last result (`rehearsal.json`).
- While it runs the app's own engine shares the card (`SoundPage::lend`), so a DAC kept for Fortuan alone can be used twice. An ASIO card
  cannot: then it says so and ends. Ableton Link, MIDI clock and time code stay off in it.
- Not in it: controllers, the phone, recording, what the other programs of the evening take of the processor.
- Test: `fortuan_native_rehearsal_test` (five songs, three with a planted fault).

## Damaged files
- `native/fuzz`: every reader (songs, zip, JSON, MIDI, sound files, SoundFont, SFZ, Ableton and DAWproject sets) gets millions of
  damaged files, with AddressSanitizer. Check: `tools/native-lab/fuzz_check.py`, native-ci.yml, job `broken-files`.
- A file that broke a reader stays in `native/fuzz/found/<reader>/` and is tried again first each time.
- A new reader gets a line in `native/fuzz/readers.cpp`.

## The sound card is pulled out
- `audio.unplug`, "Go on silently until it is back" (the default): the engine's own clock calls the same `render()` into nothing
  (`parts/standin.inc`), from the moment of the last real call, so the song is where it would have been when the card is back.
- A recording stops, because nothing comes in. What was recorded stays.
- **While Live is on, the sound never moves to another output by itself** (`SoundPage::holdForShow`, engine command `hold`). When
  the card in use goes, the chosen one or the one "System sound" leads to (`playsOn`, Fortuan OS), neither the system's default
  nor the ranks take over: the song goes on silently, with a button to play elsewhere. It comes back with the card. "Keep playing
  on default output" is the one setting that still moves.

## Recordings survive a power cut
- A take is written into `<settings folder>/takes/<run>/<n>/` while it is recorded. `parts/recsync.inc` asks the disk every 2 s, on a
  thread of its own, to really keep it. A power cut costs at most those 2 seconds.
- Beside it `song.info` says which song and where (`files/take_safe.h`). At the next start, or when that song is opened, the take goes
  back to its track (`files/take_back.cpp`). The length in the file's head is repaired from its size. After three tries it is left alone.
- A saved song has its recordings in it, so its takes are removed then.

## Every edit survives a crash (for 1.873)
- The autosave writes a whole song every few minutes, beside the sound while it plays (`core/keep_beside.h`), after Stop when you
  record. In between, each edit goes to
  the end of `<settings folder>/edits/<run>/<n>/edits.log` (`files/edit_safe.h`, format in `model/edit_log.h`).
- `AppCore::noteEdits()` hands over the song's root, a pointer to something that never changes. A thread of its own, after everything
  else, works out what differs, writes it and asks the disk every 2 s to really keep it. It never touches the sound thread. Edits that
  come faster than every 0.1 s become one entry, so a drag is a few entries.
- The first entry is the whole song with its view and plug-in settings; new sounds lie beside the file. An entry has a checksum: reading
  stops at the first one that is cut off or damaged and gives the state before it.
- Its folder goes when the song is saved or kept (`EditSafe::done`). What is left at the next start becomes a kept copy in `autosave`
  (`EditSafe::back`, on another thread under the splash), and its tab opens that. One Undo step leads to the state before those edits.
- A kept copy and the edits lie side by side for a moment: the later one counts, by when the song was taken hold of ("asof" in the `.json`
  beside the copy, "at" in the log), not by when the file reached the disk. Whoever writes a kept copy writes "asof" too.
- If the song's own file was saved elsewhere since, it becomes a song of its own. After three tries that ended the app it is left alone.
- The switch is `project.autosave`. A crash of the app costs about 0.1 s of edits, a power cut at most about 2 s.
- Not in it: a dial still held, what a plug-in changed inside itself since its settings were last read, and a Live take that waits to
  be written until Stop (its recordings are safe, see above).
- Test: `fortuan_native_edit_safe_test` (kills the app while it plays and is edited), on Linux, Windows and the Mac.

## The signal path
- Settings > Audio, `audio.path` (`SoundPage::pathText`): rate, exclusive or shared, converted by the system or not, the measured delay.

## Windows and CLAP
- `native/common/win_steady.h`: the program and its plug-in processes tell Windows not to slow them down when they are in the background.
- `clap.thread-pool` (`host/clap_format.cpp`): a plug-in may compute on up to 4 threads of Fortuan, one plug-in at a time. It is refused
  where the system gives no sound priority. Check: `tools/native-lab/clap_pool_check.py`.

## Songs that must not get lost (bug hunt, 31 Dec 2026)
- The autosave asks for one call when its copy is due (`keepLater`, `core/song_keep.cpp`): nothing needs to move for it, and no frame is drawn.
- While the song plays the copy is written beside the sound (`core/keep_beside.h`): the screen's thread takes hold of the song as it is
  (values and recordings are shared, nothing is copied), a quiet thread packs it, writes it and puts it in its place. Plug-ins are not
  asked for their newest settings then; the next copy after Stop does. Not while recording: takes are safe on their own (`files/take_safe.h`).
  A Save or a newer copy meanwhile: the older one never reaches its place. Your own file is never written while the song plays.
- A song counts as empty only with no tracks, no file and nothing in the archive (`Song::nothing()`).
- Unsaved work that comes back while its file was saved elsewhere since becomes a song of its own (`AppCore::apartFromNewer`).
- A version of the Time Machine names the settings inside the plug-ins by their hash (`plugStates`); each different one lies once in
  `<settings folder>/versions/plugs`, at most 1 GB. On another computer they are not there: then the plug-ins keep what they have.
- The first `writeAudio` of an old `.audiolab` takes its sounds into the song; it is not saved as `.421` without them.
- A take for a slot of the Clips view counts as recording everywhere (`FileServices::taking()`), and Quit waits for it.
- Test: `fortuan_native_saved_songs_test`.

## A sound card that changes
- Whoever records or listens names the input, `"uid":""` is the default one. If another one is open, the right one is opened first
  (`otherInput`, `parts/record.inc`), or the answer is no.
- At another rate the places in the song move along (`placesTo`, `parts/scene.inc`): playhead, loop, Live's parts.
- While a take records, the app does not change the rate. If somebody else does, the take ends there.
- One ASIO driver plays at a time, the main card first (`mix/np_cards.h`).
- Check: `tools/native-lab/card_change_check.py`.

Test of the app side: `fortuan_native_stage_safe_test` (pulls the card, kills a recording app and starts it again), on Linux, Windows and the Mac.
The Mac test links `thalamus_null`, the engine with the pretend card (`AL_NULL_CARD`); the app itself always has Core Audio.

## An output that does not open at once (31 December 2026)

Found by the Fortuan OS check: the USB card was pulled, the first start's ranks chose "System sound" at once, a second before the
system pointed it at the computer's own card, and nothing played any more, not even when the USB card was back.

- `ThalEngine::setOutput` opens again after an open that failed (`fBeen`); before, only the next load of the song did.
- `AppCore::openAudioDevice` tries again by itself (`outputTimeUp`, `Host::callLater`): up to 8 times while nothing plays, 3 times while the
  default output plays instead, and then never after a choice made by hand or during a take. The warning comes only when that did not help.
- "default" chosen by name (a rank, the list) follows the computer as an empty choice does (`default-output` in sound_page.cpp).
- The engine keeps the song's time also when the first open fails while the song plays (device.inc).
- Checks: stage_safe_test ("held by the system", the null device's `busy`), and `unplug` in tools/own-system/test/start_test.py.
