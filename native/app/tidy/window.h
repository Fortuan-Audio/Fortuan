// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Clean Up Project in the app (window.cpp).
#pragma once
#include <string>

namespace fn { class AppCore; }

namespace fn::tidy {
void install(AppCore& app);    // the command project.tidy
void open(AppCore& app);       // the window (pressed again: it closes)
bool cleanShowing(AppCore& app);  // false = the song shows "my layout"
void showClean(AppCore& app);
void cleanUp(AppCore& app);    // the window's Clean Up, with its options as they are
void showMine(AppCore& app);   // Back to My Layout
bool busy(AppCore& app);       // sound is still being compared
std::string status(AppCore& app);  // what the window last said
}  // namespace fn::tidy
