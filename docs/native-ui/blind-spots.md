# Blind spots

What the speakers and the room hide from you where you sit. It is made of what Room correction measured at the first spot (`core/blind_spots.h`); nothing new has to be measured.

- **EQ:** the graph shades every stretch of a sixth of an octave or more that arrives 6 dB or more under the middle. Take a band into one and it says "Hard to hear at your seat".
- **Room correction:** with the first spot chosen it names the song's bass notes that fall into a hole ("Hard to hear here: F1, F#1 in Bass").
- With the correction on, what it repairs is not shaded any more. On another output nothing is shown.

Measured with three recorded rooms (`tools/blind-spots/check.py`): a bass note's loudness is predicted within 3 dB for 25 of 25 notes at the seat, and for 24 or 25 of 25 when the head is 20 cm away. A real room with Ilja's microphone has not been tried.
