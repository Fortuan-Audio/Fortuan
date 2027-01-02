// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: ways of explaining, "Still lost" and "Try alone" (help_ways.h).
#include "lessons/help_ways.h"

#include <string>

#include "ai/ai.h"

#include "keyboard/key_piano.h"
#include "lessons/guide.h"
#include "lessons/path.h"
#include "lessons/runner.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"

namespace fn::lessons {

const char* wayName(int way) {
  static const char* const N[kWays] = {"Picture", "Steps", "Hand", "Map"};
  return N[way >= 0 && way < kWays ? way : 0];
}

const Explain* explainFor(const std::string& check) {
  static const Explain E[] = {
    {"playing", "Play song", "▶ button with ring", "Click it once, or press Space", "Song starts and playhead moves",
     "Track: one row, one instrument. Play: starts song. Playhead: line showing where song is."},
    {"fs.keys", "Play a sound", "Keys on screen", "Click one, or press a letter", "Your notes over song",
     "Keys: a piano on screen. Letters on your keyboard play it too. Note: one key's sound."},
    {"fs.mute", "Mute drum track", "M on drum track", "Click it once", "Drums go quiet, others play on",
     "Mute (M): silences one track. Nothing is deleted."},
    {"fs.unmute", "Bring drums back", "Same M button", "Click it again", "Drums come back",
     "Mute (M): click again to hear track. Undo: takes last change back."},
    {"fb.track", "Add a drum kit", "+ Instrument under tracks", "Click it, choose Drum kit", "Nothing yet: next you give it hits",
     "Drum kit: one instrument with many drums, each on its own row."},
    {"fb.clip", "Make an empty clip", "Row of drum track", "Double-click empty space", "Nothing yet: clip is empty",
     "Clip: a block on a track that holds notes."},
    {"fb.kick", "Place kicks", "Green places in Kick row", "Double-click each one", "A deep thud on every beat",
     "Kick: the low drum. Beat: one tap of your foot."},
    {"fb.snare", "Place snares", "Green places in Snare row", "Double-click both", "A crack on beats 2 and 4",
     "Snare: the sharp drum, most often on 2 and 4."},
    {"fb.hats", "Place hats", "Green places in Closed hat row", "Double-click each one", "Ticks between kicks",
     "Hat: two small cymbals, short and bright."},
    {"fb.loop", "Loop your beat", "Your clip", "Click it, press loop key, then Play", "Your beat, round and round",
     "Loop: a part that repeats until you stop it."},
    {"rt.fast", "Make it faster", "Big Tempo number at top", "Drag it up", "Same beat, quicker",
     "Tempo: how many beats in a minute (BPM)."},
    {"rt.slow", "Make it slower", "Same Tempo number", "Drag it down", "Same beat, calmer",
     "Tempo: how many beats in a minute (BPM)."},
    {"rt.click", "Count a bar", "Metronome button", "Click it once", "A click on each beat, first one stronger",
     "Bar: a group of beats, here four. Metronome: click that marks beats."},
    {"rb.track", "Add a bass", "+ Instrument under tracks", "Click it, choose a bass", "Nothing yet: next you give it notes",
     "Bass: low part under everything."},
    {"rb.notes", "Place four notes", "Green places in note editor", "Double-click each one", "Bass between kicks",
     "Note: one sound, with a pitch (row) and a length."},
    {"rb.octave", "Move down an octave", "Your four notes", "Right-drag over them, then Shift and ↓", "Same tune, deep below",
     "Octave: same note, twice or half as high. Sub: the very low bass."},
    {"sy.play", "Play a synth", "▶ button with ring", "Click it once", "Synth notes in a loop",
     "Synth: an instrument that makes its sound itself."},
    {"sy.cutoff", "Move Cutoff", "Dial with ring", "Drag it up or down", "Sound gets darker or brighter",
     "Cutoff: above this point, high part of sound is taken away."},
    {"os.attack", "Slow down Attack", "Attack dial", "Drag it up", "Notes swell in",
     "Attack: time a note takes to reach full level."},
    {"os.decay", "Shorten Decay", "Decay dial", "Drag it down", "Short hits",
     "Decay: time a note takes to fall after its peak."},
    {"ls.repeat", "Repeat your loop", "Your clips", "Select all, press duplicate a few times", "A longer song",
     "Arrangement: your song laid out left to right."},
    {"ls.sections", "Mark three parts", "Strip above tracks", "Drag three times", "Same sound, now with names",
     "Section: a named part of a song, like Intro or End."},
    {"ls.intro", "Thin out start", "Clips in first section", "Right-drag them, right-click one, choose Mute", "A quieter start",
     "Intro: how a song begins."},
    {"ls.end", "Thin out end", "Clips in last section", "Mute some, one by one", "Parts leave",
     "Outro or End: how a song finishes."},
    {"ls.play", "Play it all", "▶ button and Loop", "Loop off, then Play from start", "Your whole song",
     "Loop off: song runs to its end."},
    {"lv.open", "Open Mixer", "Mixer button", "Click it once", "Nothing changes yet",
     "Mixer: one strip of controls per track."},
    {"lv.level", "Turn one down", "A fader in Mixer", "Drag it down", "That part steps back",
     "Level: how loud. dB: unit level is counted in."},
    {"lv.pan", "Move it to one side", "Pan knob", "Drag it", "Sound moves left or right",
     "Pan: where a sound sits between left and right."},
    {"lv.send", "Add some room", "Send knob", "Drag it up", "Sound gets space around it",
     "Reverb: echo of a room. Send: how much of a track goes to it."},
    {"lv.group", "Group two tracks", "Two track names", "Shift-click both, press group keys", "Nothing changes in sound",
     "Group: tracks you handle as one."},
    {"se.save", "Save your song", "Your keyboard", "Press save keys, give it a name", "Nothing: it is kept safe",
     "Project: your song file, which you can open again."},
    {"se.open", "Open Export", "File menu", "Choose Export", "Nothing yet",
     "Export: make a sound file that plays anywhere."},
    {"se.preset", "Choose Streaming", "Export window", "Click Streaming", "Nothing yet",
     "Preset: a ready set of settings."},
    {"se.write", "Make your file", "Export button in window", "Click it, choose a folder", "Your file plays in any player",
     "WAV, MP3: kinds of sound file."},
  };
  for (auto& e : E) if (std::string(e.check) == check) return &e;
  return nullptr;
}
const Explain* explainOf(const Runner& R) { return R.les && roundOf(R.les->id) ? explainFor(R.step().check) : nullptr; }

void beforeAlone(Runner& R) {
  const std::string c = R.step().check;
  if (c == "playing" && R.playing()) R.A()->stop();
  if (c == "rt.click") R.app.frame().prefs.set("midi.metronome", frame::Json(false));
  if (c == "fb.loop" && R.S()->loopOn) R.A()->toggleLoop();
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
  R->seen |= 1u << R->way;
  R->lost = LostNone;
  R->app.frame().prefs.set("lessons.way", frame::Json(R->way));
  if (R->way == Hand && !R->ok && !R->hand.on) showMe();
}

// ---- chat
namespace {
const char* const kQuestions[3] = {"What do I do now?", "Where is it?", "What do these words mean?"};
void openChat(Runner& R) {
  ai::AiServices* ai = R.app.ai();
  if (!ai) return;
  ai::Skill s;
  s.id = "lesson";
  s.title = "Tutorial";
  s.chips = {kQuestions[0], kQuestions[1], kQuestions[2]};
  s.local = chatAnswer;
  s.sys = chatContext;
  ai->skills.add(std::move(s), true);
  ai->openAssistant();
}
}  // namespace
std::string chatAnswer(const std::string& question) {
  Runner* R = runner();
  const Explain* e = running() && !R->ended ? explainOf(*R) : nullptr;
  if (!e) return "";
  // letters alone count: a spoken question comes with its own commas and marks
  const auto letters = [](const std::string& t) {
    std::string o;
    for (char c : lower(t)) if (c >= 'a' && c <= 'z') o += c;
    return o;
  };
  const std::string q = letters(question);
  if (q == letters(kQuestions[0])) return std::string(e->goal) + ": " + e->act + ". You hear: " + e->hear + ".";
  if (q == letters(kQuestions[1])) return std::string(e->find) + ". Still lost > Can't find it shows a map.";
  if (q == letters(kQuestions[2])) return e->words;
  return "";
}
std::string chatContext() {
  Runner* R = runner();
  const Explain* e = running() && !R->ended ? explainOf(*R) : nullptr;
  if (!e) return "";
  return std::string("The person is new to music programs and is doing the tutorial \"") + R->les->title + "\", step \"" + R->step().title + "\". The lesson says: " +
         e->goal + ". Where: " + e->find + ". Do: " + e->act + ". Heard: " + e->hear + ". Words: " + e->words +
         " Answer about this step in at most two short sentences. Keep technical terms as they are. The written lesson stays in charge; do not change the song unless asked.";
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
    case LostChat: R->lost = LostNone; openChat(*R); break;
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
  if (R && R->les && !R->ended && R->faded()) { R->asked = true; R->show(); return; }
  if (!alone() || R->ended) return;
  noteLost(*R, "alone");
  ++R->helped;
  R->alone = false;
  R->aloneLater = true;  // the next action is tried alone again
}

}  // namespace fn::lessons
