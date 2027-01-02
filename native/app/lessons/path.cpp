// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the first rounds, the bridges to what somebody knows and how often an action was done (path.h).
#include "lessons/path.h"

#include <algorithm>

#include "lessons/runner.h"

namespace fn::lessons {

namespace {
bool knowsWord(const std::string& knows, const char* w) { return (" " + knows + " ").find(" " + std::string(w) + " ") != std::string::npos; }
void moveTo(std::vector<std::string>& v, const std::string& id, size_t at) {
  v.erase(std::remove(v.begin(), v.end(), id), v.end());
  v.insert(v.begin() + (long)std::min(at, v.size()), id);
}
}  // namespace

std::vector<std::string> rounds(const std::string& knows) {
  std::vector<std::string> v = {"lm.firstSound", "lm.firstBeat", "lm.tempo", "lm.bassLine", "lm.ownSound", "lm.loopToSong", "lm.levels", "lm.saveExport"};
  if (knowsWord(knows, "tech")) moveTo(v, "lm.ownSound", 2);                              // sound shaping early
  if (knowsWord(knows, "play") || knowsWord(knows, "read")) moveTo(v, "lm.bassLine", 1);  // notes before beats
  if (knowsWord(knows, "dj")) v.erase(std::remove(v.begin(), v.end(), "lm.tempo"), v.end());  // tempo and bars are theirs already
  return v;
}
std::vector<std::string> myRounds() {
  Runner* R = theRunner();
  return rounds(R ? R->app.frame().prefs.text("you.knows") : std::string());
}
int roundOf(const std::string& id) {
  const auto v = myRounds();
  const auto it = std::find(v.begin(), v.end(), id);
  return it == v.end() ? 0 : (int)(it - v.begin()) + 1;
}

const char* bridgeFor(const std::string& check, const std::string& knows) {
  struct Row { const char *check, *dj, *play, *read, *tech; };
  static const Row T[] = {
    {"playing", "Same as Play on a deck.", "", "", ""},
    {"fs.mute", "Like cutting a channel on your mixer.", "Like one player resting.", "", ""},
    {"fs.keys", "", "Same layout as a piano.", "White keys are C D E F G A B.", ""},
    {"fb.kick", "Four on the floor, as you mix it.", "Kick is the bass drum of a kit.", "Four quarter notes in one 4/4 bar.", "16 steps in a bar, kick on every fourth."},
    {"rt.fast", "", "Same tempo you count in with.", "Tempo: speed mark above a score.", "Tempo counts beats per minute (BPM)."},
    {"rb.notes", "", "Higher row is higher pitch, as along a keyboard.", "Read left to right, like a staff.", "Across is time, up is pitch."},
    {"rb.octave", "", "Same note name, one octave down.", "Same letter, 12 semitones lower.", "One octave down halves frequency."},
    {"sy.cutoff", "Like filter knob on your mixer.", "Like a mute on a horn: less bright.", "", "A low-pass filter, set in Hz."},
    {"os.attack", "", "How a note starts: like a bow biting or easing in.", "", "Time to full level, shown in ms."},
    {"os.decay", "", "How fast a plucked string dies away.", "", "Time from peak down to Sustain, in ms."},
    {"ls.sections", "Intro, drop and outro, as you mix them.", "Like verse and chorus.", "Like rehearsal letters.", ""},
    {"lv.level", "Same as a channel fader.", "Like one player playing softer.", "Like a dynamic mark.", "Decibels: -6 dB is half voltage."},
    {"lv.pan", "Like balance on a stereo.", "Where a player sits on stage.", "", "Share of level between left and right."},
    {"lv.send", "Like an effect send on your mixer.", "Like one room everybody plays in.", "", "A copy of the signal into a bus."},
  };
  for (const Row& r : T) {
    if (check != r.check) continue;
    const std::pair<const char*, const char*> order[] = {{"dj", r.dj}, {"play", r.play}, {"read", r.read}, {"tech", r.tech}};
    for (auto& [word, says] : order) if (*says && knowsWord(knows, word)) return says;
    // somebody with none of these: hear it instead
    if (knows.empty() && check == "os.attack") return "Short is a hit, long fades in. Try both.";
  }
  return "";
}

int timesDone(Runner& R, const std::string& check) {
  const frame::Json j = frame::Json::parse(R.app.frame().prefs.text("lessons.done"));
  const frame::Json* n = j.find(check);
  return n ? (int)n->num(0) : 0;
}
void noteDone(Runner& R, const std::string& check) {
  frame::Prefs& P = R.app.frame().prefs;
  frame::Json j = frame::Json::parse(P.text("lessons.done"));
  if (j.type != frame::Json::Obj) j = frame::Json::object();
  const frame::Json* n = j.find(check);
  j.set(check, frame::Json((n ? (int)n->num(0) : 0) + 1));
  P.set("lessons.done", frame::Json(j.dump()));
}

}  // namespace fn::lessons
