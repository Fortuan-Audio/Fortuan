// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: ways of explaining, "Still lost" and "Try alone" (help_ways.h).
#include "lessons/help_ways.h"

#include <string>

#include "keyboard/key_piano.h"
#include "lessons/guide.h"
#include "lessons/runner.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"

namespace fn::lessons {

const char* wayName(int way) {
  static const char* const N[kWays] = {"Picture", "Steps", "Hand", "Map"};
  return N[way >= 0 && way < kWays ? way : 0];
}

const Explain* explainOf(const Runner& R) {
  static const Explain E[] = {
    {"playing", "Play song", "▶ button with ring", "Click it once, or press Space", "Song starts and playhead moves",
     "Track: one row, one instrument. Play: starts song. Playhead: line showing where song is."},
    {"fs.keys", "Play a sound", "Keys on screen", "Click one, or press a letter", "Your notes over song",
     "Keys: a piano on screen. Letters on your keyboard play it too. Note: one key's sound."},
    {"fs.mute", "Mute drum track", "M on drum track", "Click it once", "Drums go quiet, others play on",
     "Mute (M): silences one track. Nothing is deleted."},
    {"fs.unmute", "Bring drums back", "Same M button", "Click it again", "Drums come back",
     "Mute (M): click again to hear track. Undo: takes last change back."},
  };
  if (!R.les || std::string(R.les->id) != "lm.firstSound") return nullptr;
  for (auto& e : E) if (std::string(e.check) == R.step().check) return &e;
  return nullptr;
}

void beforeAlone(Runner& R) {
  const std::string c = R.step().check;
  if (c == "playing" && R.playing()) R.A()->stop();
  // mute and bring back: the one is the other's undoing
  const char* other = c == "fs.mute" ? "fs.unmute" : c == "fs.unmute" ? "fs.mute" : nullptr;
  if (other && R.check(c)) if (const Work* w = workOf(other); w && w->fix) w->fix(R);
}

// ---- which way it is explained
int way() { return running() && explainOf(*runner()) ? runner()->way : (int)Picture; }
void setWay(int w) {
  Runner* R = runner();
  if (!running() || R->ended || !explainOf(*R)) return;
  R->way = (w % kWays + kWays) % kWays;
  R->lost = LostNone;
  R->app.frame().prefs.set("lessons.way", frame::Json(R->way));
  if (R->way == Hand && !R->ok && !R->hand.on) showMe();
}

// ---- Still lost
namespace {
// kept on this computer: where somebody got lost, and in what way
void noteLost(Runner& R, const char* what) {
  frame::Prefs& P = R.app.frame().prefs;
  frame::Json j = frame::Json::parse(P.text("lessons.lost"));
  if (j.type != frame::Json::Obj) j = frame::Json::object();
  const std::string key = std::string(R.les->id) + "/" + R.step().check + "/" + what;
  const frame::Json* cur = j.find(key);
  j.set(key, frame::Json((cur ? (int)cur->num(0) : 0) + 1));
  P.set("lessons.lost", frame::Json(j.dump()));
}
void say(Runner& R, LostAt at, const std::string& words, const std::string& button = "", std::function<void(Runner&)> fix = nullptr) {
  R.lost = at;
  R.lostSays = words;
  R.lostButton = button;
  R.lostFix = std::move(fix);
}
bool silentTracks(Runner& R) {
  bool any = false;
  for (auto& t : R.S()->tracks) if (t.kind == "inst" || t.kind == "audio") { if (!t.mute) return false; any = true; }
  return any;
}
void hearing(Runner& R) {
  if (R.S()->masterDb <= -50) return say(R, LostHear, "Master level is all way down. Raise it in Mixer.", "Open Mixer", [](Runner& R) { if (!R.A()->mixer() || R.A()->mixer()->hidden()) R.A()->toggleMixer(); });
  if (silentTracks(R)) return say(R, LostHear, "Every track is muted.", "Unmute all", [](Runner& R) {
    for (size_t t = 0; t < R.S()->tracks.size(); ++t) if (R.S()->tracks[t].mute) R.A()->toggleTrack((int)t, "mute");
  });
  const bool keys = std::string(R.step().check) == "fs.keys";  // a key sounds with the song stopped, too
  if (!keys && !R.playing()) return say(R, LostHear, "Song is stopped.", "Play", [](Runner& R) { R.A()->play(R.A()->cursor()); });
  if (R.playing() && R.heardAWhile() && R.peak() <= -60) return say(R, LostHear, "This part of song is silent.", "Play from start", [](Runner& R) { R.A()->stop(); R.A()->play(0); });
  const std::string level = R.peak() > -60 ? "Fortuan is sending sound (" + fmt("%.0f", R.peak()) + " dB)." : "No sound measured yet.";
  say(R, LostHear, level + " Check headphones, volume and chosen output.", "Audio settings", [](Runner& R) { R.app.frame().cmds.run("settings.audio"); });
}
void putBack(Runner& R) {
  int shut = 0;
  ui::View* keys = R.app.keyPiano() && R.app.keyPiano()->visible() ? static_cast<ui::View*>(R.app.keyPiano()) : nullptr;
  for (ui::View* l : R.windows()) if (!R.stood.count(l) && l != keys) { R.app.ui().closeLayer(l); ++shut; }
  if (ui::PianoRoll* P = R.A()->pianoRoll(); P->isOpen()) { P->close(); ++shut; }
  if (R.A()->mixer() && !R.A()->mixer()->hidden()) { R.A()->toggleMixer(); ++shut; }
  R.stepIn();
  say(R, LostView, shut ? "Closed what was opened on top. Try again." : "Nothing else is open. Map shows where to look.",
      shut ? "" : "Show map", shut ? std::function<void(Runner&)>() : [](Runner&) { setWay(Map); });
}
}  // namespace

void lost(LostAt what) {
  Runner* R = runner();
  if (!running() || R->ended || !explainOf(*R)) return;
  if (what == LostNone || what == LostAsk) { R->lost = what; return; }
  R->stopHand();
  switch (what) {
    case LostFind:
      noteLost(*R, "find");
      R->way = Map;
      say(*R, LostFind, "Blue mark on map is what you need.", "Show me", [](Runner&) { lost(LostNone); showMe(); });
      break;
    case LostHear: noteLost(*R, "hear"); hearing(*R); break;
    case LostWord: noteLost(*R, "word"); say(*R, LostWord, explainOf(*R)->words); break;
    case LostView: noteLost(*R, "view"); putBack(*R); break;
    default: break;
  }
}
LostAt lostAt() { return running() ? runner()->lost : LostNone; }
std::string lostSays() { return running() && runner()->lost > LostAsk ? runner()->lostSays : ""; }
void lostFix() {
  if (!running() || runner()->lost <= LostAsk || !runner()->lostFix) return;
  Runner* R = runner();
  const auto fix = R->lostFix;
  R->lost = LostNone;
  R->lostFix = nullptr;
  fix(*R);
}

// ---- Try alone
bool alone() { return running() && runner()->alone; }
int helped() { return runner() ? runner()->helped : 0; }
void tryAlone() {
  Runner* R = runner();
  if (!running() || !atEnd()) return;
  const std::string id = R->les->id;
  R->nextAlone = true;
  start(id, 0);
}
void wantHelp() {
  Runner* R = runner();
  if (!alone() || R->ended) return;
  noteLost(*R, "alone");
  ++R->helped;
  R->alone = false;
  R->aloneLater = true;  // the next action is tried alone again
}

}  // namespace fn::lessons
