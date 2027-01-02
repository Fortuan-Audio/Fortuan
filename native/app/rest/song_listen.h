// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Hear a song without opening it: a save keeps the last seconds heard of that song (from Capture's sound buffer) beside the
// app's settings, never inside the .421, and the project page plays them.
#pragma once
#include <cstdint>
#include <string>

namespace fn {
class AppCore;
}

namespace fn::rest {

void installListen(AppCore& app, const std::string& settingsDir);
void listenMark(AppCore& app);  // the transport or the selection moved: notes where in the buffer a Play began
void listenKeep(AppCore& app, const std::string& songPath);  // the song was saved
std::string listenFile(const std::string& songPath);         // where that song's seconds are kept ("" = not installed)
void listenPlay(AppCore& app, const std::string& songPath);  // plays them; a second call for the same song stops
// frames to keep: what was heard since Play began at `mark`, 10 s at most; 0 = under 3 s, not worth keeping
uint64_t listenFrames(uint64_t now, uint64_t mark, double rate);

}  // namespace fn::rest
