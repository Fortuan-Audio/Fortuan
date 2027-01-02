// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task W1-E): Check my mix (the sorted list of findings) and the changes it offers.
#pragma once
#include <string>
#include <vector>

#include "rest/mixfind.h"

namespace fn {
class AppCore;
}

namespace fn::rest {

void openMixCheck(AppCore& app, const std::string& kind = "");  // Check my mix, or the window of one kind of finding
void lowCut(AppCore& app, const std::string& track, double hz);  // a gentle high-pass on its Pro EQ (one undo step)
std::vector<Finding> mixFindings(AppCore& app);              // of the newest measurements (empty when there are none)
// how a Dip is made: a cut that stays, or a dynamic band that cuts only while the other track plays, on everything or on the middle
enum class Dip { Always, WhileOther, WhileOtherMiddle };
bool applyFix(AppCore& app, const Finding& f, Dip way = Dip::Always);   // one undo step
void showFinding(AppCore& app, const Finding& f);            // selects its track and goes to the place
std::string mixAnswer(AppCore& app, const std::string& kind);  // the assistant's words (starts a pass when there is none)

}  // namespace fn::rest
