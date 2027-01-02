# One clock for the pads and the effects

While the song plays, effects follow its tempo and place, as always. While it stands and Shapeshift plays a song from the pads, the
effects on tracks you hear live (a voice, a guitar) follow the pads: echoes in beats, Looper's bars, Ceiba's and Serpent's rhythm, and the
tempo and bar plug-ins ask for. Stop the pads and everything is as it was.

- `perform::Deck::beginBlock` gives beat and tempo at the first sample of a block (`common/performed_clock.h`), before the card's delay.
  A graph quantum later in the block gets the beat at its own place. `RenderContext::ClockScope` lays it over the song's tempo on the
  rendering thread only: no queue, no lock. A device asks `performedRolling()`; `rolling()` still means the song.
- **The tempo is calm** (`SteadyTempo`): the song leans up to 12 % towards the player at a hit. Effects get the tempo of about the last
  second and a new one only once it is 1.5 % away, or an echo would wobble in pitch.
- The song alone still drives clips, ARA, automation, recording and export. Sound the pads make has its own way out (`pads-through-mix`).
- **Sing it once stays with the song.** Its notes stand at beats of this song, and a song on the pads is another one with beats of its own:
  it would pull a singer to notes of the wrong place. (The first version, #2063, did so.)

Checks: `tests/stage_check.cpp` (who leads, quantum offsets, return, bars, plug-ins, ARA, Looper, calm tempo) and
`app/tests/perform_test.cpp` (pad samples are exactly the same with and without the clock). Nothing was heard on a sound card.
