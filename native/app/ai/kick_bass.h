// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: kick against bass in time. One rule for the assistant (skills_checks.cpp) and the window (rest/kick_bass.cpp).
#pragma once
#include <string>
#include <utility>
#include <vector>

#include "ai/measure.h"
#include "ai/song_edit.h"
#include "ai/studio.h"

namespace fn::ai {

// the tracks it means when none are said: the kick (else the drums), the sub (else the bass). "" = none found
void kickBassTracks(const Studio& S, const Edit& e, std::string& kick, std::string& bass);
// the song with the bass flipped and/or nudged as `w` says; whys (if given) gets what was done and why
Value kickBassLinedUp(const Value& song, const std::string& bass, const PhaseWay& w, std::vector<std::pair<std::string, std::string>>* whys = nullptr);
std::string kickBassWay(const PhaseWay& w);  // "flipped and 2.1 ms later", "as it is"

}  // namespace fn::ai
