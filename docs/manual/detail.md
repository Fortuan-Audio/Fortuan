# Detail

![Detail in Fortuan](img/detail.webp)

Detail adds detail that the recording does not have: tones lifted out of the noise around them, sharper attacks, new harmonics above the top of the recording. It uses the same algorithms as **File > Export > Upsample File**, inside the song, on a track or on the Master.

You find it in the effects browser under **Tone & colour**, and as **Insert > Add Detail to selected track**.

## How it works
Detail needs the whole sound, not only the moment that plays. While the song stands, it records what reaches it, then renders from the playhead on. Dials can be turned while the song plays: the second under the playhead is rendered first. Until a render is ready the sound passes untouched, bit for bit.

An edit or a dial in front of Detail makes the render old. It is taken away at once and made again when the song stands. Undo brings the last one back.

## The controls
- **Amount**: level of all added detail. It follows the hand at once, nothing is rendered again.
- **Clarity**: lifts tones out of the noise around them.
- **Sharpen**: sharper attacks and transients.
- **Crunch**: new grain above the notes, dense and bright.
- **New highs**: new harmonics above the top of the recording.
- **Inner detail** (Tone): tails, breaths and room come up.
- **Warmth** (Tone): soft harmonics in the low mids.

Above 100 % is sound design.

## The picture
The white line is the input, the coloured one what is added. One dot per dial, where in the spectrum it works: drag it up for more. At the top: how far the render is.

## Good to know
- Exports have the full render, at the export's own sample rate. At 96 kHz or higher there is room for new highs above 20 kHz.
- **Difference** plays only what Detail adds, **Match** compares at equal loudness.
- Only **Amount** and the common dials take automation and modulators: the others are one render for the whole song.
- What it adds comes from one pass of the song. A sound in front of it that is different on every pass, such as a free-running LFO or a random range, does not meet it exactly.
