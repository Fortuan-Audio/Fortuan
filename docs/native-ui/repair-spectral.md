# Repair devices and spectral editing of audio clips (task NGP, worker spectral)

Native port of the page's task CDR (tools/edits/cdr/). Code: `native/app/spectral/`. Test: `fortuan_native_spectral_test --out DIR`.

## Where
- `dsp.{h,cpp}`: radix-2 FFT, Hann, one STFT pass with per-bin gains for every channel (`stftGains`), spectrogram, tone and RMS meters.
- `repair.{h,cpp}`: De-click (second-difference detector, LPC fill from both sides), De-hum (50 / 60 Hz found by itself, peaking cuts
  on the fundamental and harmonics, run forwards and backwards), De-noise (spectral gate on a 64-band noise print, learned from a
  selection or found in the quietest tenth of the clip), De-reverb (late-tail estimate from the power 50 ms ago), De-ess (band level above
  `f` over a threshold). Data `c.cd.sp.rp = {click,hum,noise,verb,ess}: {on, ab, amt, p}`; parameter names and defaults are the page's
  (`amt` 0..1 wet is a native extra). Stage: `repairStage(Chans&, sr, sp)` (order 50).
- `edits.{h,cpp}`: edits in `c.cd.sp.edits` as the page keeps them (`op` att | erase | heal, `k` box | harm | brush | lasso, times in beats of
  the clip's audio, Hz); a time-only or band-only selection is a box. Delete = att by the depth (60 dB = erase), Extract (selection only,
  whole length or trimmed), Heal (gain toward the level just before / after), Hear (`renderSelection`, trimmed with 5 ms fades).
  `sp.eab` = hear without the edits, `sp.n` = FFT size. Stage: `spectralStage(Chans&, sr, sp, samplesPerBeat)` (order 55).
- `view.{h,cpp}`: the Spectrum window (spectrogram on a log axis, zoom with the wheel or − / + / Fit, tools Time, Frequency, Box,
  Harmonics, Brush, buttons Hear / Delete / Extract / Heal, Depth, the edits list with on / off and delete, the repair panel with the
  five devices and Learn noise). Commands `audio.spectral`, `audio.spectralDelete`, `audio.spectralExtract`, `audio.spectralHeal`.
- `song_model.cpp`: `SpectralModel` over song::Song and the arrangement's selection; `install()` is the one call in app_core.cpp.

## Layers of an unmixed clip (2 Jan 2027)
Unmix's parts kept inside the clip: `Keep in clip as layers` in the split window, or `Unmix…` in the Spectrum window. Code: `layers.{h,cpp}`.
- Data: `c.cd.sp.ly = {of, solo, list: [{k, n, buf, c, on, db}]}`. The recording stays in `c.buf`; each layer is a sound of the song (`buf`), saved
  with it. `of` is the recording they were made of: when the clip plays another one (Bounce, Commit, Turn) they are not used.
- The sound is the recording plus what changed: `recording + Σ (level × layer after its edits − layer)`. All on and nothing edited is the recording
  to the bit, and no render. What no part holds goes into Other when the layers are made, so all off is silence.
- Edits on layers stand in `sp.edits` with two more keys: `ly` (the layer it works on, none = the whole clip) and, for `op: "move"`, `to`. A move
  without `ly` takes the sound from every other layer. They run first of all, on the recording (`renderLayers`, before stage 10), so a shape drawn on a
  warped clip is taken back to the recording's own time, and in Re-Pitch to its own pitch (`clipfx::rawMap`). All other edits run at 55 as before.
- The window: the layers stand beside the picture (tick, Solo, level; a click on a row makes the tools work on that layer), each in its own colour in
  the picture, `Move to` and `Find Instrument` (analysis-ai.md) in the bar under the selection, `Layers` with All On, Copy to New Track, Unmix Again, Remove. In the clip itself (Spectral
  mode) the colours and Move to are there, the column is not.
- Memory: the window keeps up to 600 MB of layer sounds and lets them go when it closes; a render loads layers one at a time and keeps only the stretch an edit changes.
- Repaired with it: edits were heard too late in a clip that begins later in its recording (stage 55 did not know the clip's offset), and edits, gain
  line and pitch line of an unwarped clip slid along the sound when the song's tempo changed (`Song::holdOffsets`).
- Not there yet: layers of different Unmix results side by side, and the other steps of the plan (own order, more parts, find one instrument).

## Not done yet
- (Done by the clipfx worker: `native/app/clipfx/spectral_stages.cpp` registers `repairStage` at 50 and `spectralStage` at 55 in the
  render-once pipeline, so repair and spectral edits are heard through the clip's cached render.)
- Extract writes a WAV (temp folder `fortuan-spectral/`) and says so; putting it on a new audio track below needs a song-layer call that
  adds an audio buffer. Hear renders the selection to `preview.wav`; playing it needs an engine preview call.
- The page's Wave | Notes | Spectrum switch inside the piano roll: here it is its own window. No lasso tool in the UI (the data is read),
  no moving of edit shapes by drag, no "Hear the noise only" button (`p.dl` is honoured).

## Parity ids
`command:audio.spectral`, `command:audio.spectralDelete`, `command:audio.spectralExtract`, `command:audio.spectralHeal`.
