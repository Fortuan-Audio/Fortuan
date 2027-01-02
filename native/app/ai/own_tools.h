// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan's own model speaks a small set of commands (what it was trained with: tool names, a song written as JSON, a JSON
// list of calls back). This is the translation both ways, with no model and no network, so tests can run it whole.
#pragma once
#include <string>
#include <vector>

#include "frame/json.h"
#include "value.h"

namespace fn::ai {

// the words the model was trained on; both are part of what it learned, so change them only with a new training run
extern const char* const kOwnSystem;

// the song as the model reads it. ids[n - 1] = the song's track id behind the model's track number n
std::string ownState(const fm::Value& song, std::vector<std::string>& ids);
std::string ownUser(const fm::Value& song, const std::string& request, std::vector<std::string>& ids);

// the model's answer as a list of calls; false = it is not one
bool ownParse(const std::string& answer, frame::Json& calls);

struct OwnDone {
  fm::Value song;                   // the changed song (the one given when nothing changed)
  std::vector<std::string> did;     // one line per change
  std::vector<std::string> missed;  // one line per call that could not be done
  std::string question;             // it asks back
  double bpm = 0;                   // the new tempo, 0 = as it was (the song has its own way to set it)
};
OwnDone ownRun(const fm::Value& song, const frame::Json& calls, const std::vector<std::string>& ids);

}  // namespace fn::ai
