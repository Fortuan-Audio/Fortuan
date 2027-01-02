// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Rebuild a Loop from My Samples ("Mosaic", 2 Jan 2027). A loop is cut at its hits, each piece is matched
// with the closest one-shot of the user's own sample folders (the sample library's ear, prints.h), and the one-shots are
// laid down where the pieces were, as loud as they were. Rendered once into one recording. This file is the part without
// the app (tests/similar_test.cpp); mosaic_cmd.cpp is the clip menu's side.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ai/audio.h"
#include "similar/prints.h"

namespace fn {
class AppCore;
}
namespace fn::sim {

// the starts of the pieces, in frames: 0, then every hit; hits closer than 60 ms count once, and a stretch longer than a
// beat is cut at every beat, so that held sounds are rebuilt from several pieces too
std::vector<size_t> mosaicCuts(const ai::Audio& loop, double bpm);
// what each piece sounds like (not ok = silent, and it stays silent)
std::vector<Print> mosaicPrints(const ai::Audio& loop, const std::vector<size_t>& cuts);
// for every piece a place in the pool, -1 = none. stray 0: the closest sound; 1: one of the 6 closest; 2: one of the 24
// closest. The same seed gives the same choice.
std::vector<int> mosaicPick(const std::vector<Print>& pieces, const std::vector<const Print*>& pool, int stray, uint64_t seed);
// the loop built anew, as long as the loop: sound i (null = silence) from its own start at cut i, cut off at the next one,
// as loud as the piece it replaces
ai::Audio mosaicRender(const ai::Audio& loop, const std::vector<size_t>& cuts, const std::vector<const ai::Audio*>& sounds);

constexpr double kMosaicMaxSecs = 60;  // a loop, not a song
// the clip (as it sounds, without the track's effects) rebuilt on a new track below it; the clip is muted. One undo step.
void rebuildFromSamples(AppCore& app, const std::string& clipId, int stray);

}  // namespace fn::sim
