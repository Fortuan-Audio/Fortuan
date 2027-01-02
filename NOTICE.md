# Fortuan: licence and third-party notices

Fortuan (the native app in `native/app/` and the 421Thalamus engine in `native/engine/`) is free
software under the **GNU General Public License, version 3 or (at your option) any later version** (`GPL-3.0-or-later`).
The full text is in [LICENSE](LICENSE). Ilja chose this licence on 21 December 2026 so that Fortuan can be fully open source and
can use the ASIO SDK (GPLv3) on Windows.

Copyright 2026 Ilja V. Jakovliev and the authors in [AUTHORS.md](AUTHORS.md). Additional terms under section 7 ask you to keep
the credit: [ADDITIONAL-TERMS.md](ADDITIONAL-TERMS.md). Name and logo: [TRADEMARK.md](TRADEMARK.md).

Parts of this repository and libraries it uses keep their own licences, all compatible with GPLv3:

| Part | Where | Licence |
| --- | --- | --- |
| ARA API (Celemony) | `native/third_party/ara_api/` | Apache-2.0 ([LICENSE.txt](native/third_party/ara_api/LICENSE.txt)) |
| libiamf reference decoder (Alliance for Open Media) | Linux CI checks for IAMF export | BSD-3-Clause-Clear ([LICENSE](https://github.com/AOMediaCodec/libiamf/blob/v2.0.1/LICENSE)) |
| Chromium's Web Audio nodes (The Chromium Authors; portions Google and Apple), ported to C++ statement by statement | `native/engine/core/` (`biquad.h`, `bufsrc.h`, `convolver.h`, `dyncomp.h`, `waveshaper.h`, `webnodes.h`, `timeline.h`, `nodes_auto.h`, `graph.h`), `native/dsp/al_mix.h` | BSD-3-Clause ([text](docs/licenses/chromium-LICENSE.txt)) |
| LLVM libc maths | `native/third_party/llvm-libc/` | Apache-2.0 with LLVM exception ([LICENSE.TXT](native/third_party/llvm-libc/LICENSE.TXT)) |
| fdlibm (Sun) | `native/third_party/fdlibm/` | Sun permissive notice ([LICENSE](native/third_party/fdlibm/LICENSE)) |
| miniz 3.0.2 (deflate for `.421` files in the native app) | `native/third_party/miniz/` | MIT ([LICENSE](native/third_party/miniz/LICENSE)) |
| SoulX-Singer (Soul-AILab), the network's layout rewritten in C++; its weights are not in the repository: the app offers them as a download with a pinned SHA-256 | `native/app/singer/` (the program `fortuan-singer` beside the app), `tools/soulx-lab/` | Apache-2.0 |
| ggml (the ggml authors), which runs that network | in `fortuan-singer`, fetched at build time (pinned commit) | MIT |
| VocalSet (Wilkins, Seetharaman, Wahl, Pardo 2018), the short voice samples the singers take their voices from | `native/app/singer/voices/`, part of `fortuan-singer` | CC BY 4.0 |
| VocalSet, singer f3 (Wilkins, Seetharaman, Wahl, Pardo), a voice sample for the timing test | `tools/soulx-lab/case-f3.gguf` | CC BY 4.0 |
| ONNX Runtime 1.22.0 C API header (Microsoft); the runtime library itself is downloaded on first use with a pinned SHA-256 | `native/third_party/onnxruntime/` (stem split, Cortex in the native app) | MIT ([LICENSE](native/third_party/onnxruntime/LICENSE)) |
| CMU Pronouncing Dictionary (Carnegie Mellon University): how English words sound, packed | `native/singing/words.bin` (made by `tools/singing/make_words.py`) | BSD-2-Clause style ([LICENSE](native/singing/LICENSE-cmudict)) |
| wordfreq 3.1.1 (Robyn Speer): one bit per word, whether it is among the 30,000 most used | `native/singing/words.bin` | data CC BY-SA 4.0, code Apache-2.0 |
| VocalSet voice blends (tone colours of the three built-in AI voices, from the page's table); the OpenVoice V2 model itself (MyShell, MIT; ONNX export moonbox-dev, MIT) is downloaded on first use with pinned SHA-256s | `native/app/ai/voice.cpp` | CC BY 4.0 (VocalSet, Wilkins et al. 2018) |
| Stem split models, downloaded on first use, not in the repository: HTDemucs 4 and 6 stems (Alexandre Défossez, Meta), BS-RoFormer SW (repackaged by jarredou), Mel-Band RoFormer Kim (Kimberley Jensen), Mel-Band RoFormer karaoke (aufr33, viperx), MVSep Mega 53 BS-RoFormer, its part for wind instruments (ZFTurbo, one file per instrument by noblebarkrr); ONNX files by StemSplitio, Ryan5453 (unblend) and Project42 | `native/app/ai/stems.cpp` | Kim: MIT. HTDemucs: no licence file for the weights (the Demucs code is MIT); its author is reported to have written that they are for scientific use only (demucs issue 327). BS-RoFormer SW: no licence stated for the weights. Mega 53: published in an MIT repository, nothing said about the weights themselves. Karaoke: as published by its authors |
| LAION CLAP `clap-htsat-unfused` (LAION, exported to ONNX and quantized by Xenova), the model behind the sample library's search by sound; downloaded on first use with pinned SHA-256s, not in the repository | `native/app/samples/sound_model.cpp` | Apache-2.0 |
| The RoBERTa word list (`roberta-base`: vocab.json, merges.txt; Meta), downloaded with that model; the few entries the test needs are in the repository | `native/app/samples/sound_model.cpp`, `native/app/tests/sound_words.h` | MIT |
| dr_flac (David Reid, dr_libs) 0.13.x, FLAC decoding of `.421` audio in the native app | `native/third_party/dr_libs/dr_flac.h` | Public domain or MIT-0 (licence text at the end of the file) |
| dr_mp3 (David Reid, dr_libs) 0.7.5, based on minimp3 (lieff, CC0): MP3 decoding in the native app | `native/third_party/dr_libs/dr_mp3.h` | Public domain or MIT-0 (licence text at the end of the file) |
| stb_vorbis 1.25 (Sean Barrett): OGG decoding in the native app | `native/third_party/stb/stb_vorbis.c` | MIT or public domain (licence text at the end of the file) |
| FAAD2 2.11.4 (M. Bakker, Nero AG): AAC decoding of M4A files in the native app. Code from FAAD2 is copyright (c) Nero AG, www.nero.com | `native/third_party/faad2/` | GPL-2.0-or-later ([COPYING](native/third_party/faad2/COPYING)) |
| libogg 1.3.5, libvorbis 1.3.7 (Xiph.Org Foundation): the Spotify sound of "Hear as Stream" | `native/third_party/libogg/`, `native/third_party/libvorbis/` | BSD-3-Clause ([COPYING](native/third_party/libvorbis/COPYING)) |
| libopus 1.5.2 (Xiph.Org Foundation and others): the YouTube sound of "Hear as Stream" | `native/third_party/libopus/` | BSD-3-Clause ([COPYING](native/third_party/libopus/COPYING)) |
| shine 3.1.1 (MP3 encoder of the native app's export) | `native/third_party/shine/` | LGPL-2.0-or-later ([COPYING](native/third_party/shine/COPYING)) |
| Headphone curves from OPRA, the Open Profiles for Revealing Audio (https://github.com/opra-project/OPRA; measurements and curves by oratory1990, AutoEq, crinacle, Rtings and others, named with each model), packed into one list | `native/app/res/headphones/opra.tsv` (made by `tools/native-app/make_headphones.py`), compiled into the program | data CC BY-SA 4.0 |
| File layouts, no code copied: Logic Pro's ProjectData as published by Evilander/logic2ableton; places of fields in Cubase projects as published by tphzz/cprlib | `native/app/imports/logic_read.cpp`, `cpr_read.cpp` | MIT (both) |
| libptformat (Damien Zammit, Robin Gareus; commit 8b4f04b, two changes: Windows paths, damaged files): reads Pro Tools sessions | `native/third_party/ptformat/` | LGPL-2.1-or-later ([COPYING.LESSER](native/third_party/ptformat/COPYING.LESSER)) |
| QR Code generator (Project Nayuki): the code a phone scans to become a microphone | `native/third_party/qrcodegen/` | MIT ([LICENSE](native/third_party/qrcodegen/LICENSE)) |
| Signalsmith Stretch and Signalsmith Linear (Geraint Luff): time stretching, and the FFT behind `native/dsp/al_fft.h` | `native/third_party/signalsmith/` | MIT ([LICENSE.txt](native/third_party/signalsmith/signalsmith-linear/LICENSE.txt)) |
| RustFFT bridge | `native/third_party/rustfft_ffi/` | BSD-3-Clause (RustFFT itself MIT or Apache-2.0) |
| Salamander Grand Piano V3 by Alexander Holm (recordings of a Yamaha C5): the Piano's studio grand is measured from them, and its knocks, key, damper and pedal noises are taken from them, shortened and processed | `tools/piano-lab/piano.pnm` | [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) |
| Versilian Community Sample Library (Versilian Studios): the Piano's concert grand (Steinway B) and upright (Knight) are measured from its recordings | `tools/piano-lab/piano.pnm` | CC0 1.0 |
| MIT KEMAR dummy-head measurements (Bill Gardner and Keith Martin, MIT Media Lab, 1994, Technical Report 280, "HRTF Measurements of a KEMAR Dummy-Head Microphone"): the Stage's headphone filters are made from them by `tools/stage/make_ears.py` | `native/dsp/al_stage_ears.h` | Copyright 1994 by the MIT Media Lab; "provided without any usage restrictions", the authors ask to be cited |
| Piper (the libratbag project): about 40 of the mouse drawings in Settings > Shortcuts > Mouse tools, recoloured and lit here; the other mice there are our own | `native/app/mice/mice_data.cpp` (made by `tools/native-app/mice/make.py`) | GPL-2.0-or-later; the G604 / G602 drawing CC BY-SA 4.0 |
| USB, Bluetooth and receiver numbers of mice from libratbag, OpenRazer, Solaar and the USB ID list (usb.ids); which mice are in use most, from linux-hardware.org (LsUSB) | `native/app/mice/mice_data.cpp` | MIT; GPL-2.0-or-later; GPL-2.0-or-later; BSD-3-Clause or GPL-2.0-or-later; CC BY 4.0 |
| Which screen models are LCD, QD-OLED, LG OLED or diamond OLED: made from the screen readouts of [linuxhw/EDID](https://github.com/linuxhw/EDID) (linux-hardware.org), only maker and model codes and OLED names, no serial numbers | `native/app/res/screens/` (made by `tools/native-app/make_screens.py`) | CC BY 4.0 |
| How a Logitech receiver is asked which mouse it belongs to, after Solaar | `native/app/platform/logi_receiver.cpp` | GPL-2.0-or-later |
| How macro devices talk (Settings > Shortcuts > Macro devices), written anew after: node-elgato-stream-deck, node-loupedeck and node-logitech-mx-creative-console (Julian Waller and contributors), loupedeck (foxxyz), mx-creative-console (Shen Shen), tuxbox (AndyCappDev), ShuttleControlUSB (hopejr), xkeys (SuperFly.tv); mirajazz; opendeck-akp03 and opendeck-akp153 (4ndv) | `native/app/decks/proto.cpp`, `native/app/decks/models.cpp` | MIT; MPL-2.0; GPL-3.0 |
| Ableton Link 4.1.1 (Ableton AG): tempo, beat, start and stop shared on the local network | fetched at build time | GPL-2.0-or-later (or a licence from Ableton) |
| ASIO SDK 2.3.5, its three interface headers (Steinberg Media Technologies GmbH). ASIO is a registered trademark of Steinberg Media Technologies GmbH | `native/third_party/asio/`, in the Windows app | GPL-3.0 (chosen from its dual licence) |
| Asio, the version without Boost (Christopher M. Kohlhoff), the network layer of Ableton Link | fetched at build time with it | BSL-1.0 |
| VST3 SDK (Steinberg) | fetched at build time | MIT |
| CLAP 1.2 plug-in interface headers (Alexandre Bique) | `native/third_party/clap/` | MIT ([LICENSE](native/third_party/clap/LICENSE)) |
| LV2 1.18.10 plug-in interface headers (Steve Harris, David Robillard and others) | `native/third_party/lv2/` | ISC ([LICENSE](native/third_party/lv2/LICENSE)) |
| Skia (Google), prebuilt by JetBrains skia-pack, with HarfBuzz, ICU, FreeType, libpng, zlib, expat, libwebp, libjpeg-turbo, wuffs | native app (`native/app/`), fetched at build time (`native/app/skia.lock`) | BSD-3-Clause (Skia, libjpeg-turbo, libwebp); MIT (HarfBuzz, expat); Unicode licence (ICU); FreeType licence (FTL); libpng and zlib licences; Apache-2.0 (wuffs, skia-pack scripts) |
| Inter (Rasmus Andersson) and JetBrains Mono (JetBrains) fonts | native app (`native/app/`), every build: compiled into the program at build time (`tools/native-app/fetch_fonts.sh`) | SIL Open Font License 1.1 (texts ship in the web zip) |
| Schibsted Grotesk (Schibsted) font | the feedback page (`feedback/`) and the phone page (`phone/`), not in the app | SIL Open Font License 1.1 (`feedback/public/font-license.txt`) |
| Hieroglyphs: outlines from Noto Sans Egyptian Hieroglyphs (Google); the sentences are from the ORAEC corpus of ancient texts (oraec.github.io) | the start pictures (`native/app/res/splash/`, `tools/own-system/start/signs.png`), made by `tools/native-app/hieroglyphs/` | SIL Open Font License 1.1; CC BY-SA 4.0 |
| SDL 3.4 (Sam Lantinga and contributors): window, input, clipboard and file dialogs of the Linux app | native app (`native/app/platform/linux/`), fetched at build time (pinned commit) | zlib |
| The Master Limiter's other algorithms, written anew after their sources: the peak limiter of zita-dpl1 as in dpl.lv2 (Fons Adriaensen, Robin Gareus; https://github.com/x42/dpl.lv2), ADClip8 with ClipOnly2 of Airwindows (Chris Johnson; https://github.com/airwindows/airwindows), the lookahead limiter of Calf Studio Gear (Krzysztof Foltman, Markus Schmidt, Thor Harald Johansen and others; https://github.com/calf-studio-gear/calf) | `native/engine/core/limiter_algos.h` | GPL-3.0-or-later; MIT; LGPL-2.0-or-later |
| AppImage type2-runtime (the AppImage project; with squashfuse, libfuse and zstd), the starter at the front of the Linux AppImage | fetched when the package is made (`tools/native-app/linux/package.sh`, pinned SHA-256) | MIT; BSD-2-Clause (squashfuse); LGPL-2.1 (libfuse); BSD-3-Clause (zstd) |
| VelociLoops (kunitoki), reads REX loops (.rx2, .rex, .rcy); with Takuya Ooura's FFT | `native/third_party/velociloops/` | The Unlicense ([LICENSE](native/third_party/velociloops/LICENSE)); Ooura's own terms (free to use, copy, change and pass on) |
| GuitarSet (Qingyang Xi, Rachel Bittner, Johan Pauwels, Xuzhou Ye, Juan Pablo Bello; https://zenodo.org/records/3371780), recordings the network of Catch was taught with, beside our own instruments; no recording is in the app | the numbers in `tools/catch-lab/catch.net` come from them | CC BY 4.0 |
| Solar System Scope (INOVE), maps of the Earth, the Sun, the planets and Saturn's rings (https://www.solarsystemscope.com/textures/), made from NASA's; made smaller here, Mars, Uranus and Neptune in calmer colours | Gaia's picture: `native/app/res/bodies/` (made by `tools/native-app/make_bodies.py`) | [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) |
| NASA: the Moon's colour and height (Scientific Visualization Studio, CGI Moon Kit), Pluto (PIA20291; NASA/JHUAPL/SwRI), the shape of Bennu (NASA 3D Resources) | the same | Public domain |
| Yoga (Meta) | native app (`native/app/`), flexbox layout of the view tree, fetched at build time (pinned commit) | MIT |
| Ubuntu 26.04 packages | the system image (`tools/own-system/`), fetched when it is built | each package's own, in the image under `/usr/share/doc/*/copyright` |
| snd_hda_macbookpro (davidjo), T1Bridge (Standard Agents; its Touch Bar service changed by `tools/own-system/drivers/touchbar.patch`) and applespi-haptic (ukbodypilot; the Linux kernel's applespi with taps, changed by `tools/own-system/drivers/trackpad.patch`) | the system image's drivers for the 2017 MacBook Pro, fetched when they are built (pinned commits, `tools/own-system/versions.env`) | GPL-2.0 (the kernel modules), MIT (T1Bridge's programs) |
| snd-usb-audio (the Linux kernel's USB sound driver, changed by `tools/own-system/drivers/usb-queue.patch`: a limit on the sound waiting at the USB controller) | the system image's driver for USB sound cards, built from Ubuntu's own kernel source (`KSOURCE` in `tools/own-system/versions.env`) | GPL-2.0-only (the module) |
| libfsapfs (Joachim Metz) and libfuse 3 (Miklos Szeredi and contributors), in the program that reads a Mac's newer drives | the system image (`tools/own-system/programs/fortuan-apfs.c`), from Ubuntu's packages; libfuse is built in | LGPL-3.0-or-later; LGPL-2.1 |
| x264 (the VideoLAN project and contributors), in the program that films the screen of Fortuan OS | the system image (`tools/own-system/programs/fortuan-shot.c`), from Ubuntu's packages, built in | GPL-2.0-or-later |
| BlueZ and bluez-alsa (their contributors), Bluetooth on Fortuan OS | the system image, Ubuntu's packages `bluez` and `bluez-alsa-utils` | GPL-2.0-or-later, LGPL-2.1-or-later; MIT |
| Firefox (Mozilla), unchanged, from Mozilla's own packages | not in the system image: Fortuan OS fetches it from Mozilla on the user's first press of Web (`tools/own-system/system/usr/lib/fortuan-system/web-get`) | MPL-2.0; the name and logo are Mozilla's trademarks |
| PulseAudio (sound of the web only) and FFmpeg's libavcodec (video in Firefox) | the system image, from Ubuntu's packages | LGPL-2.1-or-later; FFmpeg as Ubuntu builds it: GPL |
| Emscripten runtime (JS glue compiled into the browser build) | browser build of the native app | MIT / University of Illinois NCSA |

Downloaded AI models (stem splitting, Cortex, Synapse, voices) carry the licences named where they are downloaded.

New code added to this repository is GPL-3.0-or-later unless its file says otherwise. A new third-party library must have a
GPLv3-compatible licence (MIT, BSD, zlib, Apache-2.0, MPL-2.0, LGPL, GPL) and gets a line in the table above.
