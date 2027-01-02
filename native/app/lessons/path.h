// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the first rounds for somebody new (eight short tutorials, each ends in something to hear). Their order
// and the line that ties a term to what the person knows (settings you.knows, asked in setup/), and how much help an
// action still gets: ring and hand the first time, ring the second time, then nothing until they wait or ask.
#pragma once
#include <string>
#include <vector>

namespace fn::lessons {

class Runner;

std::vector<std::string> rounds(const std::string& knows);  // lesson ids in order; knows = words of "play read tech dj"
std::vector<std::string> myRounds();                        // for the person at this computer
int roundOf(const std::string& id);                         // 1 = first of myRounds(); 0 = not one of them
const char* bridgeFor(const std::string& check, const std::string& knows);  // "" = none

// help fades: how often the person did this action themselves (settings lessons.done)
int timesDone(Runner& R, const std::string& check);
void noteDone(Runner& R, const std::string& check);
constexpr double kAskAfter = 8;  // seconds without it, then the marks come back

}  // namespace fn::lessons
