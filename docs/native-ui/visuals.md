# Visuals on a second screen

View > Visuals on Second Screen (also in the command search). Mac only so far. It opens a full-screen window on the screen
Fortuan is not on; with one screen, or with mirroring on, it says so. Unplugging the screen closes it.

- What plays it: every note that is played live (Push, MIDI keyboard, computer keys). Kick: light from below and the picture
  pushes closer. Snare: a flash from above, never more than 3 a second. Hats: sparks. Other notes: a light each, left to right
  by pitch. "Dim flashing lights" of the computer dims it.
- No stills (Ilja, 31 Dec 2026): the screen shows moving pre-rendered video. The person adds their own video files (Visuals
  Setup, or dropped on it); Fortuan ships none. Video models make them, outside the app.
  - The main video is tied to the beat: one round of a clip is a whole number of beats (from "124bpm" in its name, else the
    nearest of 1, 2, 4 ... 64 beats at 120), so it follows the tempo and goes round on the bars. Song stopped: it goes on at
    the song's tempo, or the "When stopped" video loops.
  - A sound has its own video (kick, snare, clap, hats, cymbal, toms, percussion, instruments), suggested by the file's name
    ("clap.mp4"), changed by dragging another one onto the sound or from its menu. It starts on the hit: cut, blend or corner.
    Two starts are never closer than a third of a second; with "Dim flashing lights" a cut becomes a blend.
  - A song part has its own main video: by name ("chorus.mp4"), else in turn, or as chosen. Live's playing part counts.
- Visuals Setup (View menu): presets Clean, Glow, Calm on top; "More" holds cut/blend/corner, intensity, colour, light on top,
  sound videos on/off, the stopped video and a text. Without video the screen shows light on black as before.
- Knob actions (commands, so a Push button or a key can have them): Next/Previous Video, More/Less Intensity, Next Colour,
  Hit Clips. A turning knob for intensity is not built.
- The set is kept in the song (view value "visuals") and as the start of the next song without one.
- A screen is connected while Fortuan runs: a small notice "Start Visuals?" (Start, Not now, Don't ask again for that screen).
- While they run, a small preview sits in the lower right of the arrangement (command "Visuals Preview" turns it off).
- Rest: without video it draws while the song plays and for 8 seconds after the last note, then nothing is drawn. With video
  it draws while the Visuals are on.
- Code: `native/app/visuals/` (show.cpp draws and knows nothing of the app; reel.cpp picks and times the videos, decoded by
  `video/film.h`; wall.cpp joins them to the app; setup.cpp is the window), `FNWallView` in `platform/mac/main_mac.mm`.
  Test: `tests/visuals_test.cpp` (makes its films with ffmpeg).
- Choices: SDK part `visuals` (Live & Push). Built from the picks: ask on connection, small preview, one shared pulse for every
  instrument (another effect can be chosen per sound: Flash, Low Glow, Sparks, Lights, None), no text until asked for.
- Light colour: its own, the track's, or taken from the video. Text: a title (always, or the first 4 bars), part names,
  words of its own per part.
- Not built: a builder with pad grid or timeline (choice VL); the Windows and Linux windows; the choices other than the starting answers; the notes of the song's own clips (only played notes move it).
