# Outboard: a plain-language guide

![Outboard in Fortuan](img/outboard.webp)

Outboard sends a track to your hardware and brings it back, in time with the song. Use it for a compressor or a pedal. You need a sound card with more than two outputs. There is also an instrument called Outboard, for a synth that stands on your desk (see below).

## In one minute
1. Plug the hardware's input into outputs 3 + 4 of your sound card, and its output into two inputs.
2. Put Outboard on a track. Choose **Output** and **Input**. The input device is the one in Settings > Audio.
3. Press **Measure**. Six short chirps go through the hardware, and **Delay** is set to the time they took.

From now on the whole song waits for the hardware, so everything stays together.

## The settings
- **Output**: the pair the track goes to. The pair that plays your song cannot be chosen: the track then stays as it is.
- **Input**: a pair, or one input for a mono pedal. The first eight inputs can be used.
- **Send** and **Return** (the two lines in the picture): how loud it goes out and comes back. Pedals like a quiet Send.
- **Mix**: under 100 % the dry track is blended in, just as late as the hardware.

## One way only
- **Output without Input** sends a copy of the track, for headphones or a recorder. The track itself does not change.
- **Input without Output** plays what comes in.

## A synth on your desk
Use the instrument Outboard, on a track of its own. The notes of the track play the synth, and its sound comes back into the mixer.

1. Connect the synth's MIDI (or USB) to the computer, and its sound to an input of your sound card.
2. Choose **MIDI output**, **Channel** and **Input**.
3. Press **Measure**. The synth plays six short notes. Choose a sound with a quick start on the synth for this.

Bends, wheels and pressure go to the synth too. Leave **Input** at None if you listen to the synth some other way.

## Good to know
- Measure again after you change the sound card, its buffer or its sample rate.
- An export and a frozen track have no hardware: they contain the track without it. To keep the hardware's sound, record it on an audio track first.
- Outboard keeps the sound card's input open, so the computer may show that the microphone is in use.
- If the hardware is not there, the track plays as it is.
