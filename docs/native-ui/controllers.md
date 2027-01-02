# Fortuan Native: controllers (stage 12)

Code: `native/app/ctl/`. Test: `build/fortuan_native_ctl_test --out DIR` (ctest `ctl`, ~70 checks + `push-window.png`).

## Parts
- `midi.h`: `MidiSystem` (ports, open, send; messages and hot-plug delivered on the UI thread). Backends:
  `platform/mac/midi_mac.cpp` (Core MIDI, posts to the main queue), `platform/win/midi_win.cpp` (Windows MIDI Services or WinMM for each port, see below; posts to a
  message-only window; hot-plug via RegisterDeviceNotification), `ctl/midi_none.cpp` (Linux, web), `VirtualMidi` (tests).
- `hub.h`: devices (input + output paired by name), profile per device (Push 1 Live Port, else generic MIDI),
  plug-and-play for hardware, never for virtual ports (IAC, Network Session, loopMIDI...), per-device switch in Prefs
  `midi.devices`, MIDI learn (`midi.maps`). Timed work asks the window's frame clock for ONE wake (`wakeAt`), no timers.
- `model.h`: `ctl::Model`, everything a controller sees and does in the app. The song layer implements it;
  `EmptyModel` until a song is open; tests use a fake.
- `push1.*`: Push 1. One state machine; `paint()` computes the wanted screen / pads / buttons and sends only what differs.
  Note (in key / chromatic, fourths / thirds / in a row), Drum (kit colours, 4x4), Session (Live: the parts, see below), Mixer
  (Volume: pad meters, master meter on the rate column), device / volume / pan knobs with banks, touch read-out,
  tempo knob = song position (Shift tempo), swing knob = selected track volume, 9th knob, Scales page, Repeat =
  arpeggiator (`arp.*`), tap vs hold on Repeat / Scales / Quantize (`midi.pushHold`), browser on the display
  (Browse, Add Effect, Add Track, Device twice; Select adds + white pad flash), pressure, touch strip, double / triple Play.
- No MIDI clock goes to the Push 1, so its own pulse/blink channels are never used: pulses, blinks, the metronome glow
  and meters are stepped by the app on the frame clock (only while something moves).
- Pads brightness (`midi.padBrightness`) dims ordinary colours; "raw" lights (held pads, flashes, meters, Chord Match)
  keep their shade. Controllers never sleep (the old "Push sleeps after 5 minutes" setting is gone).
- `push_view.*`: the Push window, the sent state cell for cell; clicks go through the hardware path. Lights, pictures, quick access, the
  window and the tutorial since 1.858: [push.md](push.md), which wins where this page says something else.
- `controllers.*`: AppCore's owner of the hub; commands `ctl.learn` (Cmd/Ctrl+L), `ctl.stopAll`, `ctl.mappings`,
  `view.push`, `midi.pressure`; the Controllers window.

- **MIDI clock and time code** (task NGP8): F8 / FA / FB / FC, F2 song position, F1 quarter frames and the time code
  full frame SysEx go to `MidiSystem::onSync`, never to `onMessage` (controllers and MIDI learn do not see them); Core
  MIDI and WinMM now keep them instead of dropping real-time bytes, and F1 / F2 keep their data bytes. `send()` may be
  called from the clock sender thread: both backends lock their output table.

## Windows MIDI Services and exact times (31 Dec 2026)
- `platform/win/midi_services.h`: `Windows.Devices.Midi2`, which Microsoft says comes with Windows 11 25H2 (build 26200) and later, starting
  in 2027. Its interface is final. Until a PC has it, everything goes through WinMM as before; nobody has to switch anything on. We ship no
  preview copy of it (allowed, but under terms that make us follow every preview).
- WinMM still lists the ports, so names, saved choices and hot-plug are the same. A port is opened at the service when the service has one
  with the same number and name, else, or when that fails or takes over 3 s, by WinMM. Ports opened before the service ran move over.
- One connection for each device, shared by its ports; the port is the packet's group. In: the service's time stamp becomes
  `midiEventNs()`. MIDI 2.0 is read whole (`ctl/ump.*`).
- The interfaces are declared by hand. Ids and method order were read from Microsoft's metadata (`Windows.Devices.Midi2.winmd` 0.99.107).
- `MidiSystem::sendAt`: a message leaves at its moment by the system's clock (Core MIDI, Windows MIDI Services). False = wait and `send()`.
  The clock and time code (`rest/midi_due.h`) and Outboard's notes use it: handed over up to 20 ms early. WinMM and ALSA cannot: there the
  thread that looks every half millisecond sends, as before.
- What it does not mend: the engine stamps a block when the sound card wakes it, so the wobble of that wake-up is still in the stamps.
- Test: `fortuan_native_midi_win_test`, a pretend PC, also under Wine. Not yet tried: a real PC with the service, a real MIDI device.

## MPE, pressure and the MIDI lights (25 Dec 2026)
Three switches the menus had and nothing followed. Their rows: Settings > Record and MIDI > Capture and controllers.
- **Two keyboards** (`midi.twoKeys`: `own`, `same`; Ilja's pick, 31 Dec 2026), `ctl/key_tracks.h`: one keyboard alone plays the armed
  instruments, else the selected one. Once a second one is played each has its own track: the keyboard you touch goes to the selected or
  armed instrument that is free, else it stays, and the first time it takes the next instrument below. The headers show three keys and
  the keyboard's number, Controllers says "Plays Bass". Record without an armed track keeps both. The ports of one keyboard count as one.
- **MPE Input** (`midi.mpe`: `auto`, `on`, `off`; Automatic from the start), `Generic` in `hub.cpp`: channels 2 to 16 are fingers.
  Automatic plays a keyboard this way when its name is known (`playsMpe`), when it says so (the MPE Configuration Message, RPN 6;
  0 channels takes it back), or when two held notes bend apart on channels of their own (`shows`). Always: every keyboard.
  Each finger's bend (its range from RPN 0, 48 semitones unless the controller says otherwise) and pressure go to its own note:
  `Model::mpe` -> `Engine::mpe` -> the engine's `mpe` command. The master channel (1, or 16 after its message) bends all fingers
  on top. A track played this way is in `Song::mpeTracks` (never saved): its scene node gets `npmpe: 12`, twelve more voices of
  its instrument. A new scene goes out only when the tracks change; at most four keep their voices. Recorded notes that move get
  up to 15 voices, always the one that has been quiet the longest, so a note that still rings keeps its bend.
- **Plug-ins** play all fingers themselves (`engine/plug/fingers.h`): each finger's note gets a MIDI channel, 2 to 16, and the
  format carries its moves: VST3 note expression, else the channel's own controllers (IMidiMapping); CLAP note expression;
  Audio Units MIDI. `PluginInstance::perNote` says what the plug-in can do. One that says nothing and is not in `mpeByName`
  gets one voice for all fingers (the first one's bend up to 2 semitones, the firmest pressure). The user's word is in the
  track's plug-in (`mpe`: `on` or `off`), menu MPE of the devices. Recorded notes play the same way: the scene's reader
  (`scenePlugFingers`) puts the moves into the track's note list, 128 frames apart. Check: `tools/native-lab/mpe_plug_check.py`.
- **MIDI 2.0** (`ctl/ump.*`): Core MIDI (macOS) and ALSA (Linux 6.5, alsa-lib 1.2.10) hand over whole packets of the devices that
  speak it, through a port of their own; all others come as before. A packet becomes the MIDI 1.0 bytes everything knows, with
  the fine value beside them (`midiFine()`: 16-bit velocity, 32-bit controllers), and one note's own bend, pitch and slide
  (`MidiNoteMove`, `Surface::move`). A keyboard that moves notes that way gets a finger for each note, on one channel.
  Windows: the same through Windows MIDI Services (below); on an older Windows it makes MIDI 1.0 of such a keyboard before we hear it.
- **MIDI files**: a track with notes that move is written as MPE (`pianoroll/midi_file.*`) and read back with its bends.
- The engine makes loudness of a finger's pressure (squared, down to silence), so a light finger is sent as 0.45, not 0.
- A recording keeps it: `NoteRec::expr`, written as the note's own slide and pressure (`nex`), with few points.
- **Slide on the pads** (CC 74 of a finger's channel, 25 Dec 2026): how high on its pad the finger is, 0..1, the middle (64)
  exactly 0.5. It moves one dial of the track's instrument for that note alone: `song/pad_slide.*` says which and how far.
  Each instrument names its dial (`devices/main_dials.inc`); the track keeps another choice in its key `slide`
  (`k` the dial, "-" = none, `a` -1..1, how much of its way it goes from the middle to the edge). Menus: a right-click on the
  instrument, on the dial itself, and on the note editor's lane. No dial for kits; a plug-in has its own idea of the slide.
  `withPadSlides` writes the scene node's `slide` only for a track that is played this way or has notes that slide, so any
  other song's scene is as before. In the engine (`BusNode::Slide`, bus_graph.h) every voice lane has its own instrument,
  whose dial goes there over 8 ms. A recording writes `nex.pt`, the note editor shows it as the lane "Pad slide".
- **Pad and Key Pressure** (`midi.pressure`, on): off = pressure of a Push, a keyboard or an MPE finger is not passed on.
- **MIDI In / Out Display** (`view.midiio`, on): `MidiLights` (arrange/frame_bars) in the transport bar, there only while a MIDI
  device is on or the MIDI clock goes out. `Hub::onMidi` lights them; what a Push or a Launchpad is sent (its lights, its
  screen) does not count as Out. One picture when a light goes on, one when it goes off. The switch and "Hide" in the lights'
  own menu (`ui.hide.transport.midi`) are one setting.

## Links between controls and knobs (MIDI learn, 22 Dec 2026)
- `maps.*`: `Maps` (owned by the hub): every link with range (lower end = turned round), takeover (pick up / scale / jump), endless knobs
  (found by the first moves, speed), send back, kept for every project (Prefs `midi.maps`) or in the song (its `ctl` value, one undo
  step). The song's own link wins over the general one for the same knob. Same fields as the old app's `UI.ctl` / `S.ctl`.
- `learn_view.*`: MIDI learn on the screen (Cmd/Ctrl+L, Esc): click a knob, move a control; Shift-click = this project only, Alt-click =
  remove. A view that shows song knobs answers `View::knobSpots()` (track headers, Mixer strips, the devices dock); a new one with
  knobs should too. The outlines look 8 times a second where the knobs are, only while MIDI learn is on.
- `connected.*`: everything connected in one list (Ilja, 30 Dec 2026), in the Controllers window and under the audio devices of
  the setup: MIDI devices, macro devices, computer keyboard, gaming keypads, game controllers, trackpad and mice. Green lamp =
  works, and it lights when the device sends. One list per device with ready layouts (none for the Push). Keyboards with a
  known template: Instrument, Mixer levels, Mixer pans, Live control, Keys only (Prefs `midi.layout`). Macro devices:
  Standard, Tracks first, Editing first, and the user's own keys kept (Prefs `deck.own`). It looks again every 1.5 s while shown.
  Playing with the rest (ctl/playable.h): a Razer Tartarus or Orbweaver can have buttons of its own (Drum Pads, or Transport and
  Tracks). On the Mac this is macOS's own per-device key remap (hidutil, no permission), on only while Fortuan is in front: the
  keypad then sends F13, F16 to F20 and number-pad keys, so those keys of another keyboard do the same meanwhile. A game
  controller's buttons play drum pads by themselves. Finger pads turn the trackpad into 4 by 4 pads, for this run only, Esc ends
  them. Mac only; sticks are Soon. Not tried on a real keypad or game controller.
- `ctl_panel.*`: the Controllers window. "Send Values Back" per device (Prefs `midi.surfaces`): only those get values back, at
  most 30 a second. On from the start for a surface or grid known by its name.
- `follow.*`: targets that follow the app: `@dev:0-7` (the selected track's device), `@vol:` / `@pan:0-7` (a bank of 8 tracks), `@ms`, `@pad:0-15`
  (drum kit), `@cmd:play` and the other buttons. Links, templates and surfaces share it (`Hub::follow()`).
- `templates.*`: ready sets for MPK mini, MiniLab, Launchkey, KeyLab, Komplete Kontrol and "any controller", own ones (Prefs `midi.templates`),
  and set up by moving. A known keyboard gets its set the first time it is plugged in (`midi.templatesSeen`). Transport messages (MMC) work.
- `mackie.*` (Mackie Control, HUI) and `grid.*` (Launchpad, APC): `Surface` profiles. A device gets one when its name says so AND the user turned
  Send Values Back is on (from the start), or when the user picked it in the device's list (Prefs `midi.worksAs`). Grids show the clip launcher (the old app: sections).
- The hub's guard: what we sent and read back within 50 ms is dropped; a device that loops or floods (1500 messages a second) is stopped with
  a line to the user. Stop all controllers is remembered (`midi.stopAll`).
- Tests on the whole app: `tests/push_app_test.cpp` (the Push), `tests/learn_app_test.cpp` (links, pictures `app/controllers.png`), `tests/surfaces_app_test.cpp` (templates, Mackie, HUI, Launchpad X, APC40).

## Push buttons, lights and the Push editor (22 Dec 2026)
- As in the old app: lower row = the 8 tracks in their colours (tap selects, the selected one glows), upper row = arm (red), or mute (yellow) /
  solo (green) after Mute or Solo. Tap Tempo taps the tempo. Pan & Send in the Mixer: pans, then the sends to each return; Volume goes back.
- Lights: usable = full brightness (127), on = a quick wave (0, 1, 127), other rhythms for page, held, waits and records ([push.md](push.md)), no job = dark. `PushGlow::next` says when a light changes, so a glow
  wakes the app only then and sends one message, without working out the rest (`Push1::stepGlows`). Meters and the beat are left alone (`Want::own`).
- `push_map.*`: the controls (places in mm), the actions, the built-in table and the user's settings (Prefs `midi.pushMap`, same text as the old
  editor's file). Layers: always, Shift / Select / Delete held, one pad mode, one knob mode; the most special one wins. An action is a Push function
  or any app command (`cmd:<id>`). A release goes to what the press started.
- `push_editor.*`: the window (command `ctl.pushEditor`, Controllers window, right-click a button in the Push window).
- **The blue box** (`focus_box.*`, `View::setMark`): the selected track's header, the device on the knobs, with the Mixer open the bank's strips
  (or the selected one). The mark is drawn by the view itself, so it scrolls and folds with it; nothing is measured per frame. A newly marked
  device, strip or track scrolls into view once.
- **Presets window** (`push_list.*`): opens, follows and closes with the list on the Push (`Hub::onPushList`); a click picks, double-click or Use = Select.
- **Add lists on the pads**: three lists of 8 rows, two pads wide, in the group colours, the picked row white. The bottom or top pad scrolls on. In
  Browse the pads go on playing.
- The hub's echo guard: 127 and 0 are both a press or release and a step of a glowing light, so they count as the finger unless other lights came
  back in the same second. Otherwise a press within 50 ms of a light step was lost.

## The last buttons without a job (part W2-E, 22 Dec 2026)
Buttons that had a job keep it; new jobs for those went on Shift. All are actions of the Push editor.
- **Double** (`Model::doubleClip`, `Song::doubleClip`, command `clip.double`): the launched loop of the track, else its selected clip, the one at the
  playhead or its first. MIDI = notes, controllers and envelopes written a second time; audio or repeats = as many repeats again. Never over a following clip.
- **Fixed Length**: tap = on / off, hold + knob 1 = 1 to 32 bars. The same switch as Record's right-click menu and `rec.fixed` (Prefs `rec.fixed`,
  `rec.fixedBars`). Counted from the bar line nearest to where Record was pressed, on through a loop; the song plays on. Punch in / out wins. Clip
  launcher slots keep their own length setting.
- **Track**: the track's own controls on the knobs, also from track to track; again or Device = back. **User**: MIDI learn, explained on the display; the hub never lets User itself be learned.
- **Shift + Automation**: Read, Write, Touch, Latch. **Shift + Clip**: start, length, repeats of the clip (a beat a step, with Shift a 1/16; one undo step until the
  knob is let go; other clips are walls). **Shift + Master**: master volume and the Master's effects (`f:@master:<fxid>:<key>`, `song::knobTracks`), In / Out page.
- **Step pages**: in Drum mode Octave Up / Down show the next or last 32 steps of a longer clip.
- `Push1::sayLine` = the last display line for 1.8 s, gone at the next press.

## Chord Match and the drum step lane (task NUI12b)
- **Presets on the pads** (`push1_sets.cpp`): hold Note (250 ms or the hold time) or Chord Match menu > Presets on the Push pads. Top two rows =
  groups, then the open group's presets, bottom row = the loaded preset's first eight chords. Shift + pad = favourite, Octave scrolls, knob 1 = group,
  knob 2 = preset. Prefs `cmb.padPage` "groups" / "grid" (everything at once).
- **Pad looks**: `ChordSet::pads` (pad 0..63 -> colour, effect, brightness), saved in `cmb.own`; a built-in preset becomes "My ..." first. Right-click a pad
  in the Chord Match or the Push window. Effects are stepped on the Push only; the screen shows a still mark.
- **Chord Match on the pads**: Shift + Note (or the command "Chord Match on the Push pads"). The Push plays `midiwin::Hub` (the same object as the Chord Match window): pads go to `padDown`/`padUp`, its notes reach the top/bottom tracks through the hub's `noteOut`. Lights: chord pads one step dimmer than full, note pads two, the last played chord full, held pads white, next-chord hints breathe (stepped by the app every 0.2 s, the Push 1 has no MIDI clock). All raw: Pads brightness never squeezes these shades. A set picked in the window repaints the Push through `Hub::push`.
- **Drum step lane**: in Drum mode the top 4 rows are 32 steps of 1/16 of the selected pad, top row first. Tap = add/remove a note of that pad's pitch (36 + pad) in the track's MIDI clip under the playhead (else its first; a new 2-bar clip when there is none). One undo step per tap. On steps in the pad's colour, beats marked, the playing step white.
- `SongModel::drumPads` reads the kit's `inst.pads` (type colours as the page's DTYPE); drum tracks are `inst.type == "drums"` (or named like a kit).

## Pad cues, chords and strum (22 Dec 2026)

Brought back from the old app (commit `8264f85b`), with the same timings.

- (Since 1.858 every function has its own picture and the numbers roll: [push.md](push.md). What follows is how it was before.)
- **Numbers and waves** (`push1_cues.cpp`): Octave Up / Down shows the octave on the pads for 0.35 s in the opposite colour of the track,
  over a diagonal wave; the pads around it stay lit and the wave never covers the number. Root, scale, rows, chord, inversion and the
  arpeggiator's settings flash the same way. Accent, Repeat, Scales, Device and Mixer have a wave each; Scales and Repeat play theirs
  when the button is let go, so a hold shows none. The browser's lists wave the way they scroll and knock at their end.
- All of it is raw shade: "Pads brightness" never dims it. It steps on the hub's frame clock (`fCueAt`, a stored time), and sends only the
  pads that change. The Push window shows it because it mirrors what was sent. Tests that count or compare pads must wait for a wave to end.
- **Chords on the pads** (`push1_chords.cpp`): Scales page, last knob (above the Master, `Chords`), with Shift = `Inversion`. Inversion Auto is the
  voice leading: each chord takes the inversion closest to the one before. Saved in `midi.push`. Notes are counted, so two chords that share
  a note do not cut each other off, and a release reaches every armed track.
- **Scales** stays on when you go to Note; its button keeps glowing until it is pressed on its own page.
- **Strum** (`arp.*`): Repeat page, knob 8 = strum time (Off, 5 to 250 ms), last knob = Mode (Arp, Arp + Strum, Strum). Pads the arpeggiator holds are dim
  green, the sounding note bright green. Switching Hold off ends the kept notes.
- **Play a song** (`push1_song.cpp`, `song_pads.*`, the player itself in `native/perform/deck.*`): Shift + User opens it, User leaves it; also
  the command "Shapeshift: play a song on Push" (a working name, `kSongPadsName`). Play starts and stops a loop. While Record is lit it learns: the song plays as it is and you play
  along on any pads. Press Record and the pads play the song: the same pads give the original back, pads beside them play variations.
  Sounds you did not hit while learning follow the hit before them (`Link::heads`). Record again adds to the map; Delete clears it, Undo brings
  it back. The map is kept beside the loop (`map.json`) and is there again when the loop is opened. **Home**, the free pad top right (white, a
  house in the windows), brings the song back on the next bar: its own speed, all its parts, no effects. **Strength**: soft hits play soft, hard
  ones loud, between 45 and 80 % exactly the original (`strength()` in `perform/stage.h`); Accent makes every hit the original. Free pads that are open at the same moment
  all play something different and take the next variation in every round; Select + a free pad (right-click in the window) keeps its variation. Every variation is
  as loud as its original (`matchVaried`, once, when the loop is read), and the next ones correct slowly what is left, 2 dB at most. Left / Right choose the song. The strip and Shift + dial 1 share the speed (0 = the song's, 1 = yours, 2 = more than
  yours); Shift + dial 2 how far the other pads go (0 to 100 % in five steps), 3 the rest of the song, 4 whether the song fills in for a
  pad you leave alone (off at first). The pads beside yours vary first; after every 8 bars in which you play, a ring further out opens.
  In Perform it goes on adapting (`native/perform/adapt.*`), right away, in three kinds, each with a switch, and one for all: **Timing** (how early
  or late a pad is hit against the others, taken out by the clock that follows), **Variants** (a variation you keep comes up
  sooner on other free pads) and **Shapes** (free pads played the same for three rounds are offered as a new shape: New maps them, Delete
  does not). No pad in use changes its sound and no mapped pad loses one. The switches are Shift + dial 5 to 8 or the thin button above them,
  and the row under the song in the Shapeshift window; both are one state (`SongPads::adapting`, setting `push.adaptOff`).
  **Fortuan Leads** and **Speed at Bar**, in the same row and in Settings under Controllers (`push.lead`, `push.speedAtBar`), both off at
  first. Leads on: Follow at 0, the song keeps its own time (off brings the Follow value back; turning Follow up switches Leads off). Speed at
  Bar on: one speed per bar, changed at the bar line; off: a new speed is taken at once. Sounds that always come together (kick and bass) go by place: the drum on the lower pad.
  **The open song** goes on the pads too (`native/app/ctl/own_song.*`). **This Part** in the window (Shift + Add Track on the Push) takes the
  loop if it is on, else the section at the playhead, else 8 bars. **Whole Song** (Add Track, command `push.ownSong`) takes every section, a
  long one in pieces of 8 bars. Nothing is split by AI: 421Thalamus renders the mix and each kind of track alone (a drum kit: kick, snare,
  hats and the rest apart), at the same seed as an export; the notes are the parts, chords by what they contain, recordings cut on the beat.
  What the tracks alone do not add up to (the Master's work) is a part of its own that runs along, so together they are the mix, in 32-bit
  float. Variations stay in the song's key. Each part needs one tempo. In a whole song each part is a loop folder of its own
  (`arrangement.json` names them); the next one is read while this one plays and comes in to the sample (`Deck::after`, `Stage::enter`): an
  early hit on its first beat is already its own. The map goes along (`carried`): a pad keeps its sound, a new note goes to the pad of that
  instrument whose note is nearest. After the last part it stops. Left / Right or a click jump to another part at the next bar, Repeat keeps
  this one going round, Up / Down choose the song.
  **Rehearsing** (`native/perform/rehearse.*`): two sounds that always come together (kick and bass) can't be told apart by when they are
  hit, so it asks: Swap or Keep (New or Delete on the Push), once. After each round it says how many hits were right, and which part was
  missed in which bar. **Keep Timing** (command `push.ownTiming`) moves the notes in the open song to where you played them, one undo step;
  what all hits have in common is the way to the ear and is left out. Then the loop has to be made anew before timing can be kept again.
  The dials turn sixteen effects (`native/perform/macros.*`), two each, and the two thin rows switch them, several at once: Stutter /
  Filter, Gate / Echo, Pump / Reverb, Slow / Reverse, Swing / Pitch, Drive / Crush, Vary / Width, Build / Freeze (upper / lower). A dial held still for a third of a second (not turned) shows the eight effects of one
  row in the pads under it, the top pad first: a hit there puts that effect on the dial's thin button (it changes places with the one
  that stood there; a thin button of that dial chooses upper or lower), and is not played. The effects work
  on the whole song; switched on with a pad held, on that pad's part only. All off: not one sample is touched. Their light and their
  sound read the same beat (`macroLight`), so a thin button does what the effect does; off = dim and still. The upper row has only red,
  amber, yellow and green: amber, and green for the dial in your hand; the lower one an effect's own colour in three strengths (`push_macro_light.h`). With both of a dial on, it turns the one switched on last.
  A hit lights its whole shape. A known pad stands brighter the surer the song is of it; a pad that plays variations is dark on the Push and has a small dot
  in the app's windows, a big one when it is kept. The only frame is the one that grows from a beat before a pad is due (roast of 31 Dec 2026, in place of the hairline); a shape has one colour. While it learns the screen lists the shapes, how sure each is as a level going up; performing it draws each shape
  in miniature, flashing with the song; while a dial or thin button is touched, the effects.
  Before there are shapes it draws the loop's sound (`ctl/push_wave.h`): 136 moments across (a cell's left and right half), up to
  three lines high, average strength measured between the sound's own quiet and loud moments, silence a flat line, and while it
  plays a line that moves. Over USB the screen has no upper or lower half cell and no grey.
  A hit goes from the MIDI thread to the sound thread (`DirectRoute::song`), never through the app's. The look of a pad is made in
  `push_song_light.h` only.
  **The window** (`shapeshift_view.*`, the command and menu entry "Shapeshift window"; the older Push window stays): the Push in 3D,
  straight from above; a drag turns it gently, never mirrored; four small tilts bottom right. A found shape draws its line round
  itself, then its gaps fill up, it rises and the line goes. Without a Push it opens a practice one. The player's name is `kSongPadsName`, its sign
  `shapeshift_sign.h`: each is written once. Not done: the shapes as small pads on the Push's display (its half-block signs are not
  checked on a real one). Loops are private folders in `Push songs` in the settings folder: song.json, variations.json, WAV files.
  Any song: Choose Song in the Shapeshift window, or drop a file on it (`ctl/song_maker.*`): speed and beat 1, four stems with the app's own model, parts and
  variations. Its loudest 8 bars become the loop; a click on its waveform takes others, as a loop of its own. One steady tempo is assumed; where it was found twice too fast or too slow, Half and Double beside the waveform cut the same place again, and 8 Bars / 4 Bars sets the length (a map is only carried over to a cut of the same tempo and length). The Push's arrows choose.
  Tests: `macros_test.cpp` (the effects alone, needs nothing else) and `song_pads_test.cpp`, part of `fortuan_native_ctl_test`; `FN_PAD_SONG=<folder>` runs it with a real loop.
  **The strip's lights** (`stripPicture` in `ctl/push_light.h`) say what kind of value is in the hand: an amount from the bottom,
  a volume as a dim column with a bright top, a frequency, the pitch bend or who leads the speed as one mark, pan and other
  two-sided values from the middle. While a dial is turned they show its value, unless a finger is on the strip.
- **Live on the Push** (`push1_live.cpp`; the parts: [live-engine.md](live-engine.md), [live-screen.md](live-screen.md)): Session = Live on and
  its page, again = Live off and back to the notes. The upper buttons under the display are the parts of the song, their names stand above
  them on the last line, `+` after the last one makes a new part (Shift + it = a copy of the playing one). Green = plays, yellow and
  blinking = waits, amber = there. More than eight parts: Left / Right move along; the page follows a part that is chosen elsewhere.
  Pads: a row = a track (Up / Down), a column = a part. In the track's colour: full where it plays, dim where it has something, blinking
  in the waiting part, grey for the rest of the playing column and for muted clips, pale in a held track's own part. A pad plays its
  part. The button at the right end of a row holds the track (lit = held). The display says how the playing part goes on.
  With a [set list](set-list.md) the third line is the next song and how it stands; Shift + Session = it takes over (again = it does not).
  Launchpads and APCs show the same grid. With `fn::partsLive` false the clips' session grid is there as before.
- Left out: chord voicing (was in the old panel only), and the Push following a Mixer that was opened in the app.

## Not done yet
- Tried on a virtual Push and controller only, not on a real one. Linux ALSA MIDI, and loop length pads.

## Switching a Push on while Fortuan is open (25 Dec 2026)
- macOS shows a device's ports one by one, and its name may come later. `Hub::scan` remembers for each device which output and which
  kind its surface was started with (`startedOut`, `startedAs`) and starts it again when either changes. Before, a Push whose input
  came first was started without an output and stayed dark.
- A Push that is still starting can miss what it is sent: everything is said again after 1, 3 and 6 seconds (`Surface::sayAgain`).
- `controllers.log` in the settings folder (at most 64 KB): the ports, and what each device was started as. Look there first.
- Settings > `midi.pushWindow` (on): the Push window opens when a Push is switched on while Fortuan runs, not when Fortuan starts with one.
- **The picked item** in a list or a menu on the display has a triangle in front of its name (Ilja's pick, 31 Dec 2026). While an add list is open only its opener, Select and the arrows that work are lit.
- **The Push window** is described in [push.md](push.md).
- Closing the Mixer in the app takes the Push out of its Mixer mode.
- **Pressure as a modulator** (`{type: "prs", p: {cv, sm, amt}}`, as in the old app's songs): how hard a pad or key of the track is
  pressed moves any knob. Feel Soft / Even / Firm (`cv` 1 to 3), Smooth, Amount. The engine's source 13 (`ModGraph::PRESS`) reads the
  track's live pressure itself, so nothing waits for the screen; a track with one gets no vibrato from its pads on top.
- The first firm press (over 20 %) on an instrument adds one on the knob that suits it (`song::pressureKnob`: the filter, Growl's mouth,
  a bow's pressure ...), one undo step, once per track (`przNo` in the track). None for plug-ins, the piano and drum kits.
- All notes of a track share one pressure: the hardest pad counts. Pressure is not recorded into clips.
- Checks: ctl_test, knobs_test, `tools/native-lab/nb_press_check.py` (the engine, played live).

## Mackie Control and HUI, completed (28 Dec 2026)
Code: `ctl/mackie.*`. Checks: `meterChecks` in ctl_test, surfaces_app_test. Nothing here was tried on a real surface yet.
- **Meters** on both, with the red light of a Mackie over 0 dB; nothing is sent while the song is stopped.
- **Assignment buttons:** Track, Send, Pan, Plug-in, EQ, Instrument. The same button again: the next send, or the next 8 knobs. HUI: Send A to E.
- **Flip** (Mackie): faders and knobs swap. **Name / Value:** levels under the names. **SMPTE / Beats:** the display shows time.
- **F1 to F8:** a part in Live, else a section of the song; the one that plays is lit. **Read, Write, Touch, Latch:** the automation mode.
- **Marker** alone adds one; held with Rewind or Fast forward it jumps between them. **Zoom** with left and right. **Scrub:** fine wheel steps.
- **Solo** with the global light: every solo off. **Global view:** the Mixer.
- A fader in the hand stays on its track when the bank moves, and the display shows its value while it is touched.
- X-Touch: displays in the tracks' colours. The first Logic Control's start is answered. Everything is said again 1, 3 and 6 s after the start.
- `Hub::Desk` is what all surfaces of a desk share: first track, assignment, send, page, flip, levels, clock.
- Phones and tablets over OSC: [osc.md](osc.md).
- A phone that opens Fortuan's own page: [phone.md](phone.md).

## Grow: variations of a clip on the pads

Shift + Double, or the command "Grow: variations of this clip on Push pads", opens it on the selected track's MIDI clip (`ctl/grow_pads.*`,
`ctl/push1_grow.cpp`). The bottom row is the clip as it was. Each column is a grower (Near, Less, Answer, Rhythm, Melody, Sound, Yours,
Wild), each row up a step further away. A pad writes its notes and knobs into the clip, at the next bar while the song plays. Nothing
regrows by itself. A pad held for half a second or more, past its start, plays only while held: letting go brings back
what played before. Select + pad keeps it, Shift + pad grows all pads out of it, Left (or the sixth upper button) goes back. Upper row: lock
Rhythm, Notes, Sound, then Back, Build, Live. Dials: Far, Identity, Busy, Loose, Bright, Space. What you change by hand while a pad plays
stays with that pad; on the bottom row it becomes the clip. The clip keeps all of it (its key `grow`).

The variations are rule based (`perform/grow.*`, no model, no rendered audio). **Live** offers only what `grow::safe()` passes: no added
notes, no pitch outside the key or the clip, nothing louder, the first note of every bar and a kit's lowest drum stay, and no knob
moves (a knob known by its name only may do anything on a plug-in). Wild is off, and when pads were kept only
those are offered. It promises no surprises, not that every pad sounds good. Knobs with automation are never moved.

**Drop** (the fourth upper button) puts the drop moves on the same pads, the ones "Keep going into drop" offers, here on one clip:
Echo (the last beat echoes on and fades), Returns (drops out until the clip goes on), Thinner (off-beats left out, softer) and Goes On
(what leads up to it comes again). Each row up reaches further back from the clip's end, or from the first section end inside it; Live
keeps to one bar. They play only the clip's own hits, never louder, and Live has them whether or not variations were kept.

It hears the song around the clip (`ctl/song_model_grow.cpp`). A bass line (half its notes below E3) keeps its notes on the kick hits
of the drum tracks, in every variation. Phrases are four bars counted from the section's start: changes gather toward each phrase's end,
and the Answer and Wild columns add a kit fill there, four hits where a section ends (never in Live). A clip that stops inside a phrase,
or a short one that repeats, gets no fill.

It also hears the harmony, half a bar at a time: the chord lane, else three or more notes the other instruments play together. A note
Grow gave a new pitch or place on a beat goes to that chord. Your own notes are left as you wrote them. Not yet: launcher loops, several tracks at once, audio clips.
