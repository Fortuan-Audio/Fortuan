// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Find Instrument. An area of a clip's spectrum is marked where an instrument stands out; the model with 53
// instruments (unmix.h) listens to the ten seconds around it, and each instrument says how much of the marked sound is its own.
// The best few can be heard, and the one that is picked is taken out of the whole clip, as a layer of its own.
// It is two kinds of split (stems.h): "find" gives the guesses, "one:cello" takes one instrument out of anything.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "ai/stems.h"

namespace fn::ai {

struct Instrument { const char *key, *name, *sha256; };
const std::vector<Instrument>& instruments();  // all 53, in the order of the model's file
uint32_t guessColor(size_t rank);  // 0 = the best

constexpr int kGuesses = 5;
constexpr int kFindSamples = 861 * 512;  // what the model hears at once, at 44100 Hz: ten seconds
// run: {"", the spectrum}, {"head", ints {instrument}} -> that instrument's mask. a: at most kFindSamples at 44100 Hz.
// out: how each of the best sounds, best first; found: which they are and the share of the marked sound they explain (0..1)
bool findInstruments(const ModelRun& run, const Audio& a, const Mark& mark, std::vector<Audio>& out, std::vector<FoundPart>& found,
                     const std::function<void(double)>& p, const std::atomic<bool>& cancel, std::string& err);

// where the ten seconds begin for a mark in a sound of `len` seconds
double findFrom(const Mark& m, double len);

}  // namespace fn::ai
