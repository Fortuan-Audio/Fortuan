// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: "Why no sound?": what keeps the selected track, or the whole song, from being heard, each with the one
// press that puts it right. Also the output guard's notice (engine/mix/out_guard.h).
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace fn {
class AppCore;

struct Silence {
  std::string says;               // one short line
  std::string fixName;            // "" = nothing to press
  std::function<void()> fix;
};
std::vector<Silence> whySilent(AppCore& app);  // the nearest to the sound card first
void openWhySilent(AppCore& app);              // the command "help.noSound"
void installWhySilent(AppCore& app);
void watchGuard(AppCore& app);                 // once a frame: says so when the output guard has muted
}  // namespace fn
