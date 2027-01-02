# Fortuan Native: a spare computer takes over

View > Helper Computer…, on both computers. On the spare: switch **Take over if other computer stops** on; it shows a code (the helper's).
On the one you play: give the spare's address and code under **Use a helper** and switch **Keep it as a spare** on. Both computers' sound
goes into the desk or speakers (two inputs). The spare is silent. When the main computer's sound stops, the spare is heard.

Code: `native/engine/thalamus/parts/twin.inc` (the whole link and the switch), `twin_hooks.inc` (what the engine calls), check:
`cmake --build build --target altwincheck`, then `python3 tools/native-lab/twin_check.py build/altwincheck <folder>` (Mac, Linux).

## How
The spare runs the same song 40 ms behind and muted. It gets the song with its sound files, Play, Stop, loop, dials, swapped clips and every played note
with the song sample it was taken at; being behind, it has the note before its sample comes. It is dead-man's handle, not a button: the
main computer says "my sound card asked for a block" every 5 ms, and 120 ms of silence (crash, freeze, power, cable) opens the spare.
Switching off on purpose or quitting says goodbye, and the spare stays silent. A spare that has taken over stays heard until switched off.

## Measured (2 Jan 2027, both on one Linux computer, over its own network, 12 instruments with effects and an audio file, 20 s)
- Same sound at the same place: 7402 of 7402 blocks bit for bit in one run; in others up to 5 blocks were nudged to keep time.
- Main program killed: spare heard 5 ms after its last block. Main program frozen: 118 ms.
- Silent while the main one lives, and after it is switched off on purpose.

## Not yet
- Not tried on two computers, a cable, Wi-Fi, Mac or Windows. Two sound cards' clocks are followed by nudging a few samples; untried.
- A cable pulled while the main one still plays: both are heard (the same sound, 40 ms apart).
- Switch the spare on first and press Play afterwards: it does not join a song that is already playing.
- Keys after a takeover need the keyboard on the spare too.
- Same Fortuan, same sample rate, same plug-ins on both. Plug-ins of makers that allow one computer at a time are not loaded on the spare.
- Live parts, set lists, clip launching and effect-chain edits made without a new song send are not mirrored.
- Dial moves reach the spare to about one block, not to the sample. Not encrypted: a network you trust, best a cable.
