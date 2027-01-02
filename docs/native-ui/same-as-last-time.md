# Same as last time

You come back to redo one line. Arm the track, sing a little, right-click the record button and choose **Compare With Old Take**. Fortuan says in words what differs from the take under the playhead: louder or quieter, more noise, more or less bass, brighter or duller, closer or further.

- The sound comes from "Keep sound before Record" (`files/early.cpp`), so that setting has to be on. Nothing is recorded and no sound is changed.
- `ai/take_compare.h` measures both the same way: loudness while it sounds, noise between phrases, balance, and how steeply syllables end.
- The limits are as wide as one voice differs from itself from one sentence to the next, so small changes are not told.

Measured with 26 voices in five recorded rooms (`tools/same-take`): louder and quieter always right, something said wrongly 3 to 10 times in 102. **Closer or further** was right 9 times in 10 only in rooms with some echo, and far less in a dry room. So it is told only when it is plain, and "Sounds like old take" does not promise the same distance. Tuning is not compared.
