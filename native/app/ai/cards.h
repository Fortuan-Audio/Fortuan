// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (Ilja, 2 Jan 2027, back from the December design): what stands under an answer. An answer that changed the
// song gets a card that names every change, with an Amount slider (0 to 150 % of what was applied) and A/B. A mix check gets
// a card with each track's numbers and what to fix. No screens here: this is the data and the arithmetic.
#pragma once
#include <string>
#include <vector>

#include "value.h"

namespace fn::ai {

struct Change {
  std::string where, what;  // "Bass", "Pro EQ -2.0 dB at 57 Hz"
};

struct Card {
  enum Kind { Applied, Mix };
  Kind kind = Applied;

  // ---- Applied
  fm::Value before, after;  // the song around the answer
  fm::Value shown;          // what the card has in the song now
  size_t since = 0;         // the song's undo steps when the answer began: the slider and A/B stay inside that one step
  double amount = 1;        // 0 .. 1.5 of what was applied
  bool was = false;         // A/B: the song from before is on
  bool adjustable = false;  // only levels and settings changed: nothing was added that cannot be half there
  std::vector<Change> changes;

  // ---- Mix
  struct Row { std::string id, name; double peak = 0, lufs = 0, crest = 0; bool flagged = false; };
  struct Finding { int level = 1; std::string text; };
  std::string heard;                // "bars 9 to 24"
  std::vector<Row> rows;            // the last one is the whole mix
  std::vector<Finding> found;
  std::vector<std::string> fixes;   // sentences that fix what was found, each answered without an AI
};

// `before` changed toward `after` by `amount`: 0 is before, 1 is after, above that goes further, inside each control's range
fm::Value songAtAmount(const fm::Value& before, const fm::Value& after, double amount);
// every change from `before` to `now` in words; `adjustable` (may be null) = only values changed, so there is an amount
std::vector<Change> songChanges(const fm::Value& before, const fm::Value& now, bool* adjustable);
// a card for an answer that changed the song (false = nothing a card could name)
bool makeApplied(Card& c, const fm::Value& before, const fm::Value& after, size_t since);

}  // namespace fn::ai
