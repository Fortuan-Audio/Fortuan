// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan's own model in the assistant's chat: a sentence goes in with the song, its commands change the song as one undo
// step. "That Was Wrong" and an Undo keep the sentence as a lesson. "Test yourself" runs the fixed cases.
#include <algorithm>
#include <cstdio>

#include "ai/ai.h"
#include "ai/own_tools.h"
#include "ai/studio.h"
#include "song/song.h"

namespace fn::ai {

using frame::Json;

struct AiServices::OwnTalk {
  int turn = 0;  // an answer to an earlier turn is thrown away
  std::string request, state, answer;
  fm::Value after;                    // the song as its last change left it (null = it changed nothing, or judged already)
  const song::Song* song = nullptr;
  // the self-test
  int right = 0;
  double seconds = 0, slowest = 0, memory = 0;
  long long dropouts = 0;
  bool played = false;
  std::string missed;
};

namespace {
bool isTest(std::string t) {
  for (char& c : t) c = (char)std::tolower((unsigned char)c);
  return t == "test yourself" || t == "self test" || t == "self-test";
}
std::string one(double v) { char b[32]; std::snprintf(b, sizeof b, "%.1f", v); return b; }

// was that step taken back since?
bool undone(const song::Song& s, const fm::Value& after) {
  const auto& steps = s.history().undoSteps();
  for (size_t i = steps.size(); i-- > 0;) if (steps[i].after.sameNode(after)) return false;
  return true;
}
}  // namespace

void AiServices::ownCancel() {
  if (fOwn) ++fOwn->turn;
}

void AiServices::ownAnswer(const std::string& text) {
  if (!fOwn) fOwn = std::make_shared<OwnTalk>();
  OwnTalk& o = *fOwn;
  const int turn = ++o.turn;
  song::Song* s = studio->song();
  if (s && s == o.song && !o.after.isNull() && undone(*s, o.after)) keepMiss(dir, "undone", o.request, o.state, o.answer);
  o.after = fm::Value();
  if (isTest(text)) {
    o.right = 0, o.seconds = o.slowest = o.memory = 0, o.missed.clear();
    o.played = bridge.playing && bridge.playing();
    o.dropouts = bridge.dropouts ? bridge.dropouts() : 0;
    assistant.planSays("Testing: " + std::to_string(ownCases().size()) + " commands on a made-up song. Your song is not touched.");
    ownTest(0);
    return;
  }
  if (!s) {
    assistant.planSays("No song is open.");
    assistant.planEnded("");
    return;
  }
  if (!brain->running()) assistant.planSays("Starting Fortuan's model\xE2\x80\xA6");
  std::vector<std::string> ids;
  const std::string user = ownUser(s->store().root(), text, ids);
  o.request = text;
  o.state = user.substr(0, user.rfind("\nRequest: "));
  o.answer.clear();
  brain->ask(user, [this, turn, ids](std::string answer, std::string err, double took) {
    OwnTalk& o = *fOwn;
    if (turn != o.turn) return;
    if (!err.empty()) { assistant.planEnded(err + "."); return; }
    o.answer = answer;
    Json calls;
    song::Song* s = studio->song();
    if (!s) { assistant.planEnded("No song is open."); return; }
    if (!ownParse(answer, calls)) {
      keepMiss(dir, "unreadable", o.request, o.state, answer);
      assistant.ownSays("I did not understand that. Say it another way.");
      assistant.planEnded("");
      return;
    }
    const OwnDone d = ownRun(s->store().root(), calls, ids);
    if (!d.song.sameNode(s->store().root())) studio->commit(d.song, "Fortuan AI");
    if (d.bpm > 0 && bridge.setBpm) bridge.setBpm(d.bpm);
    std::string say;
    auto line = [&say](const std::string& x) { say += (say.empty() ? "" : "\n") + x; };
    for (auto& x : d.did) line(x);
    for (auto& x : d.missed) line("Not done: " + x);
    if (!d.missed.empty()) keepMiss(dir, "could not", o.request, o.state, answer);
    if (!d.question.empty()) line(d.question);
    if (say.empty()) line("Nothing to do.");
    assistant.ownSays(say + "\n" + one(took) + " s");
    assistant.planEnded("");
    if (!d.did.empty()) o.after = s->store().root(), o.song = s;  // after the steps were joined into one
  });
}

void AiServices::ownTest(size_t at) {
  const int turn = fOwn->turn;
  if (at >= ownCases().size()) {
    OwnTalk& o = *fOwn;
    const size_t n = ownCases().size();
    std::string say = "Self-test: " + std::to_string(o.right) + " of " + std::to_string(n) + " right.\n" + one(o.seconds / (double)n) +
                      " s each, slowest " + one(o.slowest) + " s.";
    if (o.memory > 0) say += "\nMemory " + one(o.memory) + " GB.";
    if (o.played && bridge.dropouts) say += "\nSound dropouts while testing: " + std::to_string(bridge.dropouts() - o.dropouts) + ".";
    else say += "\nPlay a song and test again to count sound dropouts.";
    if (!o.missed.empty()) say += "\nWrong:" + o.missed;
    assistant.planSays(say);
    assistant.planEnded("");
    return;
  }
  const fm::Value song = ownTestSong();
  std::vector<std::string> ids;
  const std::string user = ownUser(song, ownCases()[at].request, ids);
  brain->ask(user, [this, turn, at, song, user](std::string answer, std::string err, double took) {
    OwnTalk& o = *fOwn;
    if (turn != o.turn) return;
    if (!err.empty()) { assistant.planEnded(err + "."); return; }
    const OwnCase& c = ownCases()[at];
    if (ownRight(song, c, answer)) ++o.right;
    else {
      o.missed += "\n\xE2\x80\x9C" + c.request + "\xE2\x80\x9D";
      keepMiss(dir, "self-test", c.request, user.substr(0, user.rfind("\nRequest: ")), answer);
    }
    o.seconds += took;
    o.slowest = std::max(o.slowest, took);
    o.memory = std::max(o.memory, brain->memoryGb());
    ownTest(at + 1);
  });
}

void AiServices::ownWrong() {
  if (!fOwn || assistant.busy() || fOwn->request.empty()) return;
  keepMiss(dir, "marked wrong", fOwn->request, fOwn->state, fOwn->answer);
  song::Song* s = studio->song();
  const bool back = s && s == fOwn->song && !fOwn->after.isNull() && !undone(*s, fOwn->after) && assistant.undoLast();
  fOwn->after = fm::Value();
  fOwn->request.clear();
  win.notify(back ? "Undone. Kept as lesson on this computer." : "Kept as lesson on this computer.", 1);
}

}  // namespace fn::ai
