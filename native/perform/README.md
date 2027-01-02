# Push live performer: the brain

Play along with a song on the pads; the app learns which pad is which sound; the same pads then play the song, other pads vary it.
Plain C++ without the app or a drawing library, so it can stand beside the sound engine. Test: `fortuan_native_perform_test`.

- `shapes.*` any shape on any pads, with the free pads in it and round it.
- `links.*` `learn()` compares the hits with the song's slices, `Table` is the look-up made ahead: a hit costs about 0.1 microseconds.
- `stage.*` makes the sound: every stem is one line of sound, a pad's slice or variation ends what was in it. The same pads at the same
  moments give the original back sample for sample. Speed changes by holding, cutting and splicing, never by resampling.
- `follow_you.h` the song's clock follows the player, one fader from 0 (the player is pulled to the song) over 1 (as played) to 2.
  A new speed is taken at once, without a step, or at the next bar line (`atBar`, the Speed at Bar switch).

Why there is no neural network in the linking: on made-up songs the plain way finds 99 to 100 % of the pads of a tight player and
95 to 99 % of a loose one after 2 to 8 bars, in 4 ms. Real playing has not been measured yet.

Two who follow each other run away: a hand judged 10 ms wrong took a song from 124 to 250 in three minutes. `follow_you.h` now learns
what is habit (always early) and what is a wish (getting faster); the test `together` keeps it so. Two sounds that always come at the
same moment can not be told apart by the hits alone; the shape has to say it, and where no shape does, the place: the lower pad (left
before right) gets the drum, kick first.
