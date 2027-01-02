// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Volume Shaper's start and bands (engine/core/dev_md.h, Vs), as its panel, its picture and the song
// read them. Start: the song's bar lines ("song" or nothing in the song), the notes of a track ("note": model/scene.h hands
// the engine their beats) or the hits in a track's sound ("audio": its sidechain). Bands: one, two or three, and which follow.
#pragma once
#include <array>
#include <string>

#include "devices/catalog.h"

namespace fn::dev::vshape {

enum class Start { Bars, Notes, Hits };
Start start(const DeviceState& s);
int bands(const DeviceState& s);                    // 1, 2 or 3
std::array<double, 2> splits(const DeviceState& s);  // where the bands meet, Hz, the lower one first
// low, mid, high: which bands the curve moves. With two bands there is no mid (false); with one, all three are true
std::array<bool, 3> follow(const DeviceState& s);
void setFollow(DeviceState& s, std::array<bool, 3> on);  // at least one stays on
double cycle(const DeviceState& s);                 // beats the curve lasts

// a setting that does nothing right now, whatever it says: its dial or choice is drawn pale (it can still be turned)
bool idle(const std::string& type, const DeviceState& s, const std::string& key);
// An idle one that is not drawn at all (its place stays): a box another choice switches off. What a dial at zero rests stays grey.
bool leaves(const std::string& type, const std::string& key);
bool combSongPitch(const DeviceState& s);
bool combChoiceEnabled(const DeviceState& s, const std::string& key, const std::array<float, 5>& report);

}  // namespace fn::dev::vshape
