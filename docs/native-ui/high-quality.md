# High-quality files: render, dither, upsampling, detail

Ilja's request of 29 December 2026. Render, upsampling and detail are all off unless picked. Dither is flat TPDF, as before.

## High-quality render (Export)

`export.render` and `export.filter` (`files.cpp`, `Exporter`).

- **Off** (default).
- **Clean devices**: every device's "clean" switch is on for the export (the song key `sq`, not saved). Same file rate, same mix.
- **Whole song at 2×, 4× or 8×**: clean devices too, and the engine renders at that many times the file's rate (never above 384 kHz). `al_hqsrc.h` then brings it down to the file's rate, before loudness, limiter and dither. A very long song gets a lower multiple, so the engine's WAV stays under 4 GB.

Whole-song rendering changes how some sounds come out: the engine has not been made rate-independent. Noise is quieter at higher rates, and the linear-phase Pro EQ has a fixed 3,841 taps, so it loses low-end accuracy. Scaling those with the rate is not done.

## Dither and noise shaping

`export.dither`: tpdf (default), shaped (gentle), strong, off. Shaping is used only at 16 bit and below, never for 24 bit, float or MP3. The CD preset picks gentle shaping. The shaping filters are our own, computed for the file's rate (`al_noiseshape.h`); no published coefficient tables are copied. Measured at 16 bit: gentle is 10 to 16 dB and strong 16 to 29 dB quieter than TPDF when weighted with the hearing threshold the design uses. On the independent ITU-468 weighting the gain at 44.1 and 48 kHz is only 4 to 5 dB. Do not promise the large numbers in the interface.

## Upsampling and detail for a finished file

Menu File > Export > Upsample File…, also a button in the Export window (`files/improve.cpp`). The source file is never changed, and no existing file is overwritten. Filters are the six presets of `al_hqsrc.h`; detail is `al_detail.h` (clarity, sharpen, new highs, inner detail, warmth; 100 % is the musical range, up to 300 % is for sound design). New highs are invented from what is below them, not recovered. Whole-number files are turned down if their peaks would clip.

The Extreme filter spans 65,536 samples at the lower rate, or about a million samples at 16×.

## Live upsampling to the DAC

`audio.upsample` and `audio.upsampleFilter` in Settings > Audio, off by default. The engine keeps running at the song's rate; the device layer (`common/live_rate.h`) upsamples on the way out. The sound is turned down to leave room for peaks between samples: 1.5 dB with a linear-phase filter, 3 dB intermediate, 4 dB minimum phase.

Choose **Extreme** for the same very long, linear-phase filter as **Render filter > Extreme** in Export. It uses a partitioned FFT on the device output, adds about 0.7 seconds at 44.1 or 48 kHz, and reports the delay in Settings > Audio. **Upsample to sound card > Off** bypasses the filter and restores the normal device rate. Export keeps its own filter setting.

The DSP check measures the impulse responses of both paths. It requires less than 0.00001 dB of passband gain error through 99.96% of the source Nyquist frequency, and a stopband below −170 dB from source Nyquist up, measured before device gain and format conversion.

## Tests

`alhqsrccheck`, `alnoisecheck`, `aldetailcheck`, `alliveratecheck` (native/tests, run by native-ci.yml). The file and export paths are in `app/tests/files_test.cpp`, the live path in `app/tests/sound_test.cpp`.

Not tested: a real DAC, Windows and Linux sound cards, listening.

## Not done

- Noise level and linear-phase EQ length following the sample rate (see above).
- The filter used when a sample is loaded (`al_resample.h`) is unchanged: it is only 52 dB down at 22.05 kHz.
- A neural "AI detail" model. Candidates checked on 29 December 2026: Apollo (music restoration, 66 MB, CC BY-SA 4.0, no ONNX export yet), FlashSR by YatharthS (Apache-2.0, ONNX, 16 to 48 kHz only).
