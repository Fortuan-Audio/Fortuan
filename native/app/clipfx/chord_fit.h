// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Chord Fit. Moves the notes inside any recording, chords included, onto the chords of the chord track,
// for the render's stage 60. A short-time spectrum is taken; each steady peak is taken with its neighbours and moved to
// the nearest chord note, and a note's harmonics move with it by the same ratio, so its sound stays itself. What is not
// a steady note (noise, hits) and what lies where no chord is stays as it was.
#pragma once
#include <vector>

#include "clipfx/audio.h"
#include "clipfx/settings.h"

namespace fn::clipfx {

// b is changed in place. chords: in seconds of b. With fit.delta, b becomes only what Chord Fit changed (new minus old).
void chordFit(Buf& b, const std::vector<ChordSpan>& chords, const ChordFitSet& fit);

}  // namespace fn::clipfx
