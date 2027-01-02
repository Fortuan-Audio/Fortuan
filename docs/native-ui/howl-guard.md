# Howl Guard

Open **Settings > Audio > Howl Guard**. Name the place and confirm that the selected output pair feeds speakers. The guard watches while a physical input is monitored through the main mix, including while transport is stopped. It clears when the song or audio route changes. Re-enable it at the same place to recall the frequencies stored with that song.

A narrow tone that grows or stays loud in the input has to match the master speaker signal across successive windows. The guard warns, then applies a brief 3 dB dip to that frequency in the live monitor and checks how much the raw mic tone decays. A confirmed cut starts at −6 dB, deepens in 3 dB steps to at most −18 dB, and fades back to unity when the tone loses prominence. Up to four cuts can act independently. A returning tone extends the hold. A remembered frequency can shorten the confirmation after a warning.

**Watch only** is how it starts: it warns, says what it would have cut and changes no sound. Mark **Wrong warning** or **A howl was missed**; **Settings > Audio** shows false alarms and misses per watched hour. It cuts only after **Let howl guard cut** is turned on. The dips, notches and ceiling described below apply only then.

While it may cut and a live input is monitored, the main stereo output has a **−6 dBFS sample-peak ceiling**. Detection starts at **120 Hz**.

- **Freeze** keeps the current cut and pauses adaptation.
- **Undo** releases the cut and freezes adaptation until you resume.
- **Change log** lists events for this app session with the time, place, input, frequency and reason.
- Turn the mic away from the speaker, move the monitor, or lower gain when a warning appears.

The audio callback filters a copy used for direct monitoring. Instrument and clip sources, instrument inputs and raw recording taps keep their own signal. The detector runs on the existing meter thread. Online protection pauses for recording, export, mix capture and test signals. The first stage covers the ordinary master speaker path. Dedicated speaker buses, network copies and Outboard paths are outside its scope.

`alhowlcheck` simulates acoustic loops and checks warnings, cuts, release, recurrences, note swells, feed gaps and notch response.
