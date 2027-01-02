// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja's picks, 30 and 31 Dec 2026): the assistant is a team, one animal per job, on one engine. A helper
// is data: name, animal and what it adds to the question. It picks itself from what is asked; a press on one in the chat
// holds that one instead. The main one is the axolotl (Ilja, 2 Jan 2027: "where is the axolotl?"). Animals, names and jobs: docs/assistant/team.md.
#pragma once
#include <string>
#include <vector>

#include "arrange/animals.h"

namespace fn::ai {

struct Helper {
  const char* job;     // under its picture
  const char* name;    // a given name, or the animal's own ("Cat")
  const char* kind;    // the animal, small and grey beside a given name; "" = the name says it
  const char* fact;    // why this animal, under its name
  ui::Animal animal;
  const char* does;    // its greeting's second line
  const char* brief;   // what the AI is told when this one answers
  const char* words;   // a question with one of these words is its own (space separated, matched from the start of a word; "hum." = that word only)
  const char* lists;   // the command lists it offers: "Tab" or "Tab/Section", space separated; "" = all of them
  int group = 0;       // where it stands among all of them (kGroups)
  bool soon = false;   // planned: shown, never chosen
};

inline constexpr const char* kGroups[] = {"Mix and Master", "Write and Arrange", "Sounds and Takes", "Edit and Tidy", "Stage and Learn"};
const std::vector<Helper>& team();  // the first is the main one
// Who the question belongs to: the helper with the most of its words in it, else `now` (a follow-up stays where it was)
int helperFor(const std::string& question, int now);
// A command of the list `tab`, `section` (ai::MenuLine) is one this helper offers
bool helperLists(const Helper& h, const std::string& tab, const std::string& section);

}  // namespace fn::ai
