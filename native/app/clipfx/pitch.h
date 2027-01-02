// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): pitch and stretch for the render's first stage (order 10), with the engine's own C++:
// Signalsmith Stretch (native/third_party/signalsmith, the library the page's worker runs as WebAssembly) for transpose and
// formant, and the warp renders of native/engine/jobs/aj_warp.h (Smooth, Beats, Re-Pitch) for a clip with warp on.
#pragma once
#include "clipfx/audio.h"
#include "clipfx/settings.h"
#include "spectral/layers.h"

namespace fn::clipfx {

// same length out; semitones (cents included) and formant semitones (formants kept when 0)
void pitchShift(Buf& b, double semitones, double formant);
// the whole recording laid on the clip's beats (seconds out = beats x secondsPerBeat)
Buf warpRender(const Buf& src, const WarpSet& w, double secondsPerBeat, const song::TempoMap* tempo = nullptr, double songBeat0 = 0);
Buf warpRender(const Buf& src, const ClipJob& j);  // with the song's tempo changes
// the clip's pitch: st, ct, its pitch line and the formant. sungWarp: in one go with the stretching (a clip with a line);
// sung: on the part it plays
Buf sungWarp(const Buf& src, const ClipJob& j);
void sung(Buf& b, const ClipJob& j);
spectral::RawMap rawMap(const ClipJob& j, double recordingSeconds);  // the clip's beats -> its recording, as warpRender lays it
std::string autoTakes(const Buf& b);  // the kind Auto picks for this sound

}  // namespace fn::clipfx
