# How late the live voice is

## Voice Effects with Low delay (measured in the engine, 48 kHz, no sound card)

| What it does | How late |
| --- | --- |
| Nothing to change | 4.0 ms exactly |
| Shifting, voice around 227 Hz | about 4 to 6 ms |
| Shifting, voice around 450 Hz | about 3 to 4 ms |
| Shifting, low voice (90 to 110 Hz) | about 6 to 9 ms |

The reading point wanders by up to one period of the voice, so a single moment can be later than these averages.
Never call the path "4 ms" without saying this. The check "live, shifting" in `native/tests/voice_check.cpp` holds the worst average under 11 ms.

## Microphone to ear (not measured yet)

Total = the sound card's round trip + the number above.

1. Settings > Audio > Measure delay, microphone near the speaker (or a cable from output to input). It shows "Out and back in: N ms".
2. Note the sound card, microphone, sample rate and buffer size, and repeat at the smallest buffer that plays cleanly.
3. Aim: under 10 ms in total on a wired interface. Bluetooth can not get there.
4. Monitor and main outputs must stay within 1 ms of each other.

Both Mac and Windows need a row. Nobody has sung through the path yet.

## Doubles and consonants

The doubles sit 11 and 19 ms behind the lead on vowels. "s", "t" and breaths come 1.5 and 2.5 ms behind it
(`hiss` and `tighten` in `native/engine/core/dev_voice.h`). Not yet judged by ear on a dry voice.
