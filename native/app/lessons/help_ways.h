// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: more than one way to explain a step, "Still lost" and "Try alone" (round 1, "Your first sound"). The words and
// what is done stand here, the box in guide.cpp draws them.
#pragma once
#include <string>


namespace fn::lessons {

class Runner;

enum Way { Picture, Steps, Hand, Map, kWays };
const char* wayName(int way);

struct Explain {
  const char* check;  // the action
  const char* goal;   // what to do, alone
  const char* find;   // Steps: where it is, what to do, what is heard
  const char* act;
  const char* hear;
  const char* words;  // "What's that word?"
};
const Explain* explainFor(const std::string& check);  // the words for an action, whoever runs it
const Explain* explainOf(const Runner& R);  // of the action it is at; null = this tutorial explains one way only (path.h: the rounds have more)

// chat: the Engineers window, told which step it is; three questions it answers without any AI
std::string chatAnswer(const std::string& question);  // "" = not one of them
std::string chatContext();                            // for the AI: the step as the lesson says it; "" = no tutorial
void beforeAlone(Runner& R);  // an action that is done already is undone, so that it can be tried

}  // namespace fn::lessons
