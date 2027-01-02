# Play it and the band goes there

You play the chorus, the band goes to the chorus. With Live on and the song cut into parts, Fortuan compares your last two to four bars with every part. When one matches clearly, the band goes there at the next bar line, at the bar you are in yourself, and plays that part whole in its next round.

- **Where:** the Live menu, "Follow what I play"; Settings › Live, `live.playGoes`. Off until you switch it on. It joins the ways to call a part (pads, keys, pedal); they work as before and win over it.
- **How it listens** (`song/part_ear.h`): one track of a part at a time, on the bar lines, octaves count as the same note, a note may be a fifth of a beat off. It needs six matching notes, 72 % of both sides, and a clear lead over every other part. Parts with the same music are one answer: the next one in the song.
- **It stays** while what you play is in the part that plays, while another part waits, and when it is not sure. Called off, it listens to two new bars first.
- **How it gets there** (`song/play_goes.cpp`, `LivePlay::launchInside`): the seam of Live with parts, at the next bar line that the engine can still make, `"mid":1` so notes held there start. No loading, no gap.
- **CPU:** one comparison when a note comes in or a bar is full, on the app's thread. Nothing on the sound thread, nothing while it is off.

## Measured

- `tools/play-goes/check.cpp`, 200 pop songs that were not used for tuning, a made-up player who is late, misses 7 % and hits 5 % beside: the right part within two bars 91.5 %, within four 98.5 %, a wrong part 1.4 %. Playing the part that runs: 4 jumps in 479. Improvising in the song's notes: 0 in 1200.
- `fortuan_native_parts_test`: 20 of 20 made-up songs within two bars; `--engine inside`: a part that comes in at its second bar sounds to the sample as the song written out.
- Not tried by a person at a keyboard yet.

It hears notes only, not a guitar or a voice at a microphone.
