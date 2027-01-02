// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: what keeps the first rounds after the first day (Ilja, 2 Jan 2027).
//  - Warm-up: on a later day the app offers yesterday's one thing, without help, about 30 seconds.
//  - Words I've met: the terms of every action reached so far; a word shows its place in the app.
//  - Short rounds: "Pause after" 1, 3 or 5 actions, and "Quiet view" (all but the step is dimmed, nothing is locked).
// Everything stays on this computer (settings lessons.recall, lessons.pause, lessons.quiet).
#pragma once
#include <string>
#include <vector>

namespace fn {
class AppCore;
}

namespace fn::lessons {

class Runner;

void defineHabits(AppCore& app);  // the settings and the commands help.words and help.warmUp
void noteRecall(Runner& R);       // the person did this action themselves: it is what comes back tomorrow
int today();                      // the local day, as one number that only grows
bool warmUpDue(AppCore& app);     // something of an earlier day, not asked today, not turned down twice in a row
bool offerWarmUp(AppCore& app);   // the small card, when due; false = nothing was opened
bool startWarmUp(AppCore& app);   // that one action, help hidden; it closes by itself when done
void endWarmUp(Runner& R);        // done: what it added goes, and one line says so

struct Word {
  std::string term, means;
  std::string lesson;  // where it was met: the tutorial and its action
  int action = 0;
};
std::vector<Word> wordsMet(AppCore& app);
void openWords(AppCore& app);
bool showWord(const Word& w);  // its place is shown by the hand, as "Show me" does

int pauseAfter(AppCore& app);  // 0 = never
void setPauseAfter(AppCore& app, int actions);
bool quietView(AppCore& app);
void setQuietView(AppCore& app, bool on);

}  // namespace fn::lessons
