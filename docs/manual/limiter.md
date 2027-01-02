# Limiter: a plain-language guide

![Limiter in Fortuan](img/limiter.webp)

The Limiter makes a song or a track louder and keeps every peak under a ceiling. Use it last on the Master. It also works on a track. For many tracks, or for a light safety net, use the [Simple Limiter](simple-limiter.md).

To cut the peaks hard or soft, use the [Clipper](clipper.md). The Limiter of older songs is now called [Classic Limiter](classic-limiter.md).

## Make a song louder, step by step

1. Add **Limiter** to the Master, after your other effects.
2. Stop the song. Click **Learn**. The Limiter listens to the whole song once and sets **Loudness** as high as it stays clean.
3. Play the loudest part. Click **Match** to hear it as loud as without the Limiter. Now you judge the sound and not the loudness.
4. Click **Dry** to compare with the song without the Limiter.
5. If it is too much, pull **Loudness** down. If a yellow or red mark stays, click **Fix**.

**Ceiling** is the highest level that comes out. `-1 dB` is safe for streaming. Leave **True peak** on. It also holds the peaks between samples.

## Choose the sound

**Character** is one button with a list of pictures.

| Character | Sound |
|---|---|
| Neutral | Adds nothing |
| Velvet | Smooth, sharp snaps |
| Glass | Open and pure |
| Ember | Warm and full |
| Flint | Dry, with hard snaps |
| Zita, ADClip, Calf | Limiters and a clipper by others |

- With **Neutral** you set **Style**: 0 is clean, 1 keeps hits punchy, 2 is loud. With **Auto** ticked, Learn picks the Style. Moving Style yourself turns Auto off.
- With **Velvet, Glass, Ember or Flint** you set **Smooth** (how even the body is), **Snap** (how loud clicks and attacks pass), **Warmth** (low overtones) and **Body** (how far quiet parts are lifted). 50 is the character as meant.

**Preset** has starting points in the groups Master, Smooth, Hi-fi, Hits, Psytrance and Other algorithms.

## Read the picture

- **Sections** of your song stand at the top. Click one to play from there.
- **Map** is the whole song. Orange and cream at the top show what the Limiter takes away. The white line is the loudness. Pull it up or down. Click anywhere in the map to play from there.
- **Marks** show the places that suffer. Yellow may be heard. Red is too much.
- **Wall** is the last seconds of sound. Pull the white dot on the right to move the ceiling. Pull the dot on the left to push the sound.
- The **bar** under the wall shows which stage works most: **Level**, **Tips** or **Peaks**.
- Four **meters** show **Transients**, **Low end**, **Distortion** and **Pumping** at their worst place. Click a meter to go there.
- **Colours** changes the colours of the song and of the Limiter.

The Limiter never listens to the whole song by itself. When you change the song, the map says so. Click **Learn** to listen again and set the loudness again. To listen again and keep your loudness, click **Fix** once: the first click only measures. Moving a dial needs no new listening. The map follows a moment later.

Learn and Fix work while the song is stopped, for a Limiter on the Master or on a track.

## Different settings for each section

1. Make sections above the tracks.
2. Click **Per section**.
3. Click a section. Now **Loudness**, **Style**, **Character**, **Smooth**, **Snap**, **Warmth** and **Body** are for that section only. Click it again to go back to the whole song.
4. **On / Off** leaves a section alone. **Copy** gives these settings to other sections: click them, then **Done**.
5. You can drag the border between two sections in the picture. It moves in the song too.

**Ceiling** is one for the whole song. So are True peak and everything on the Stages tab. **Learn** with no section chosen sets every section. With one chosen it sets only that one. **Fix** turns down only the worst place. If you have one setting for the whole song, it switches Per section on so that the other sections stay as they are.

In sections, use Neutral, Velvet, Glass, Ember or Flint. A section cannot change to or from Zita, ADClip or Calf.

## Listen without changing anything

The strip along the foot is only for your ears. Nothing there is saved or exported.

- **Match** plays the song as loud as it came in. The key shows by how much.
- **Dry** plays the song without the Limiter. Click to switch, or hold for a quick look.
- **=** joins Dry to Match. When Dry goes off, the limited song stays as quiet as Dry for two seconds, so you compare the sound. Click = to break the line.
- **Difference** plays only what the Limiter changes.

## The Stages tab

- **Level** evens out loud parts, **Tips** clips the tips of hits where the music hides it, **Peaks** catches what is left. You can switch each one off. The ceiling is always there.
- **Release**: below 0 lets go faster, above 0 slower.
- **Link hits** and **Link body**: how much left and right move together.
- **Sub cut** takes rumble under 25 Hz away.
- **Quick** is for playing live, with 2 ms delay. Off sounds best.
- **Turn down** pushes a part of the song less. You can automate it.

With Zita, ADClip and Calf only True peak, Sub cut and Turn down apply, and Release for Zita and Calf.

## Export

If this Limiter is last on the Master, with True peak on and a ceiling at or under the export ceiling, export does not limit the song a second time.
