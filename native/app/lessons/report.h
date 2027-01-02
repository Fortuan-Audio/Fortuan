// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: where somebody got stuck in a tutorial, kept on this computer only (settings lessons.report), and teach
// mode (Settings, Developer): a friend marks the explanation they like and writes a step in their own words. Nothing is
// sent: the report window shows it all and Copy puts it on the clipboard. No song, no voice, no chat, no name.
#pragma once
#include <string>

namespace fn {
class AppCore;
}
struct SkPoint;

namespace fn::lessons {

class Runner;

void noteRight(Runner& R);          // the action is right: how long it took
void notePress(Runner& R, SkPoint at);  // a press during a tutorial: away from the marks and the box = a wrong press
void noteHandDid(Runner& R);        // "Do it for me"
void noteGaveUp(Runner& R);         // closed before its end
constexpr double kPause = 20;       // seconds without a press or a key: they stopped

bool teaching(Runner& R);
void preferWay(Runner& R);          // the way it is explained now is liked best, among those seen
bool preferred(Runner& R);          // it is marked for this action
void sayBack(Runner& R, const std::string& words);
// A sentence in somebody's own words, kept by hand in the report as a card: the tutorial shows it at its start.
std::string cardOf(AppCore& app, const std::string& lesson);  // "" = none
void keepCard(AppCore& app, const std::string& lesson, const std::string& words);  // "" takes it away

std::string reportText(AppCore& app);  // the worst steps first
void clearReport(AppCore& app);
void openReport(AppCore& app);

}  // namespace fn::lessons
