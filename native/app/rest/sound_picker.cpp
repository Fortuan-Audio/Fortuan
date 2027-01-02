// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound Lab. See sound_picker.h. The look, the keys and the order of a round follow the listening
// page the app's presets were first rated on: a round of sounds, one key each, the list with the current one in the middle,
// the wave with a loop strip over it and a keyboard drawn at the foot. Nothing moves while nothing plays.
#include "rest/sound_picker.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <sstream>

#include "ai/mix.h"
#include "arrange/draw_util.h"
#include "core/sound_page.h"
#include "devices/browser.h"
#include "devices/dock.h"
#include "edits.h"
#include "files/audio.h"
#include "frame/frame.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "json.h"
#include "labs/lab_folder.h"
#include "platform/platform.h"
#include "rest/analysis.h"
#include "rest/preset_listen.h"
#include "rest/rest_util.h"

namespace fn::rest {
using fm::Value;
using ui::textAt;
using ui::textW;
using ui::fillP;
using ui::lineP;

namespace {

constexpr SkColor kA = 0xff4c8dff, kB = 0xffe8af56;  // colour: A and B as on the Mixer's chips, in every theme
constexpr double kLevel = -20;  // LUFS: low enough that short hits reach it under full scale more often
constexpr SkColor kOnFill = 0xff101112;  // colour: writing on the bright answer colours
// Weak, Okay, Great, Amazing
constexpr SkColor kRate[4] = {0xff8b8c8f, 0xffc9cacc, 0xff4fc878, 0xffffc83d};  // colour: the four answers mean the same in every theme
constexpr SkColor kMarkKey = 0xff271b3b, kMarkInk = 0xffdcc6ff, kPlayKey = 0xff10262e, kPlayInk = 0xff8fdcf5;  // colour: the drawn keys' two groups
constexpr const char* kRateName[4] = {"Weak", "Okay", "Great", "Amazing"};
constexpr const char* kDuelName[4] = {"A better", "B better", "Same", "Both weak"};
constexpr const char* kActName[kPickerActs] = {"Weak", "Okay", "Great", "Amazing", "Switch", "Loop", "Half", "Twice", "Start",
    "Repeat", "Dry first", "Beat", "Favourite", "Tweak", "Next Melody", "Back", "Later", "Dislike", "Broken", "Last Melody", "Like"};
// the melodies a sound is played with (drums keep their own pattern). 0: the instrument's own phrase; the rest: start, length, semitones over its root
struct Note { float s, l; int p; };
struct Tune {
  std::string name, shape, rhythm, scale;  // the last three: what is learnt from (empty: made by hand)
  std::vector<Note> notes;
};
// the instrument's own phrase, five written by hand, then every shape in every rhythm (64)
const std::vector<Tune>& tunes() {
  static const std::vector<Tune> all = [] {
    std::vector<Tune> t{
        {"Own Phrase", "", "", "", {}},
        {"Major Run", "", "", "", {{0, .45f, 0}, {.5f, .45f, 4}, {1, .45f, 7}, {1.5f, .45f, 12}, {2, .45f, 11}, {2.5f, .45f, 7}, {3, .45f, 9}, {3.5f, .45f, 4}}},
        {"Minor Line", "", "", "", {{0, .7f, 0}, {.75f, .7f, 3}, {1.5f, .45f, 7}, {2, .9f, 5}, {3, .45f, 3}, {3.5f, .45f, 2}}},
        {"Long Fifths", "", "", "", {{0, 1.9f, 0}, {2, 1.9f, 7}}},
        {"Octave Bounce", "", "", "", {{0, .2f, 0}, {.5f, .2f, 12}, {1, .2f, 0}, {1.75f, .2f, 12}, {2, .2f, -2}, {2.5f, .2f, 10}, {3, .2f, 3}, {3.5f, .4f, 5}}},
        {"Off-Beat Fifths", "", "", "", {{.5f, .3f, 0}, {.5f, .3f, 7}, {1.5f, .3f, 0}, {1.5f, .3f, 7}, {2.5f, .3f, -4}, {2.5f, .3f, 3}, {3.5f, .3f, -2}, {3.5f, .3f, 5}}}};
    struct Shape { const char* name; int step[8]; bool major; };  // steps of the scale
    static const Shape kShape[8] = {
        {"Rising", {0, 1, 2, 3, 4, 5, 6, 7}, true},    {"Falling", {7, 6, 4, 3, 2, 1, 0, 0}, false},
        {"Arch", {0, 2, 4, 7, 6, 4, 2, 0}, true},      {"Valley", {4, 2, 0, -1, 0, 2, 3, 4}, false},
        {"Leaps", {0, 4, 2, 7, 4, 9, 7, 4}, true},     {"Turns", {0, 1, 0, -1, 0, 2, 1, 0}, false},
        {"Pedal", {0, 7, 0, 5, 0, 4, 0, 2}, false},    {"Call and Answer", {0, 2, 4, 4, 5, 3, 1, 0}, true}};
    struct Beat { const char* name; std::vector<std::pair<float, float>> at; };
    const Beat kBeatOf[8] = {
        {"Eighths", {{0, .45f}, {.5f, .45f}, {1, .45f}, {1.5f, .45f}, {2, .45f}, {2.5f, .45f}, {3, .45f}, {3.5f, .45f}}},
        {"Quarters", {{0, .9f}, {1, .9f}, {2, .9f}, {3, .9f}}},
        {"Dotted", {{0, .7f}, {.75f, .7f}, {1.5f, .45f}, {2, .7f}, {2.75f, .7f}, {3.5f, .45f}}},
        {"Off-Beat", {{.5f, .35f}, {1.5f, .35f}, {2.5f, .35f}, {3.5f, .35f}}},
        {"Gallop", {{0, .4f}, {.5f, .2f}, {.75f, .2f}, {1, .4f}, {1.5f, .4f}, {2, .4f}, {2.5f, .2f}, {2.75f, .2f}, {3, .9f}}},
        {"Held", {{0, 1.4f}, {1.5f, 1.4f}, {3, .9f}}},
        {"Triplets", {{0, .3f}, {.3333f, .3f}, {.6667f, .3f}, {1, .9f}, {2, .3f}, {2.3333f, .3f}, {2.6667f, .3f}, {3, .9f}}},
        {"Syncopated", {{0, .6f}, {.75f, .4f}, {1.25f, .6f}, {2, .6f}, {2.75f, .4f}, {3.25f, .6f}}}};
    static const int kMajor[7] = {0, 2, 4, 5, 7, 9, 11}, kMinor[7] = {0, 2, 3, 5, 7, 8, 10};
    for (const Shape& s : kShape)
      for (const Beat& b : kBeatOf) {
        Tune u{std::string(s.name) + " " + b.name, s.name, b.name, s.major ? "Major" : "Minor", {}};
        for (size_t i = 0; i < b.at.size(); ++i) {
          const int d = s.step[i * 8 / std::max<size_t>(8, b.at.size())], oct = d < 0 ? -1 : d / 7;
          u.notes.push_back({b.at[i].first, b.at[i].second, oct * 12 + (s.major ? kMajor : kMinor)[d - oct * 7]});
        }
        t.push_back(std::move(u));
      }
    return t;
  }();
  return all;
}

// ---------------------------------------------------------------- the key systems
// A key is a letter or sign (by what it types), an arrow and the like, or a place on the keyboard (KeyEvent::pos).
struct K {
  Key key = Key::Unknown;
  uint8_t pos = 0, pos2 = 0;
};
struct System {
  const char* name;
  const char* why;
  K act[kPickerActs];
  K duel[4];  // A better, B better, Same, Both weak
};
constexpr K key(Key k) { return {k, 0, 0}; }
constexpr K at(uint8_t p, uint8_t p2 = 0) { return {Key::Unknown, p, p2}; }
constexpr int kSystemCount = 7;
// places: number row 1 = under Esc, 2..11 = 1..0; Q row from 14; A row from 26; Z row from 37; 48 = left of Z (European)
const System kSystems[kSystemCount] = {
    {"Numbers", "1 to 4, higher is better. Letters are first letters",
     {key(Key::Num1), key(Key::Num2), key(Key::Num3), key(Key::Num4), key(Key::S), key(Key::L), key(Key::LeftBracket), key(Key::RightBracket),
      key(Key::Num0), key(Key::R), key(Key::E), key(Key::B), key(Key::F), key(Key::T), key(Key::N), key(Key::Left), key(Key::Right), key(Key::D), key(Key::U), key(Key::M), key(Key::Y)},
     {key(Key::Num1), key(Key::Num2), key(Key::Num3), key(Key::Num4)}},
    {"Arrows", "One hand, no looking: left weak, right great, up amazing",
     {key(Key::Left), key(Key::Down), key(Key::Right), key(Key::Up), key(Key::S), key(Key::L), key(Key::LeftBracket), key(Key::RightBracket),
      key(Key::Num0), key(Key::R), key(Key::E), key(Key::B), key(Key::F), key(Key::T), key(Key::N), key(Key::Backspace), key(Key::Enter), key(Key::D), key(Key::U), key(Key::M), key(Key::Y)},
     {key(Key::Left), key(Key::Right), key(Key::Up), key(Key::Down)}},
    {"Left Hand", "Rating under resting fingers, right hand stays on the mouse",
     {at(26), at(27), at(28), at(29), at(14), at(15), at(16), at(17), at(18), at(40), at(39), at(41), at(30), at(31), at(38),
      key(Key::Left), key(Key::Right), at(37), at(19), at(42), at(43)},
     {at(26), at(27), at(28), at(29)}},
    {"Ilja's", "Bottom row, numbers for A or B and the loop",
     {at(39), at(38), at(37), at(48, 1), at(41), at(3, 34), at(4), at(5), at(6), at(40), at(16), at(33), at(42), at(43), at(32),
      key(Key::Left), key(Key::Right), at(28), key(Key::U), at(30), at(31)},
     {at(48, 1), at(37), at(38), at(39)}},
    {"Low Row", "Z X C V: Z is A better, X is B better",
     {at(37), at(38), at(39), at(40), key(Key::S), key(Key::L), key(Key::LeftBracket), key(Key::RightBracket),
      key(Key::Num0), key(Key::R), key(Key::E), key(Key::B), key(Key::F), key(Key::T), key(Key::N), key(Key::Left), key(Key::Right), key(Key::D), key(Key::U), key(Key::M), key(Key::Y)},
     {at(37), at(38), at(39), at(40)}},
    {"Right Hand", "M , . / along the bottom right",
     {at(43), at(44), at(45), at(46), key(Key::S), key(Key::L), key(Key::LeftBracket), key(Key::RightBracket),
      key(Key::Num0), key(Key::R), key(Key::E), key(Key::B), key(Key::F), key(Key::T), key(Key::N), key(Key::Left), key(Key::Right), key(Key::D), key(Key::U), key(Key::H), key(Key::Y)},
     {at(43), at(44), at(45), at(46)}},
    {"Home Row", "J K L ; under the right fingers, G loops",
     {at(32), at(33), at(34), at(35), key(Key::S), key(Key::G), key(Key::LeftBracket), key(Key::RightBracket),
      key(Key::Num0), key(Key::R), key(Key::E), key(Key::B), key(Key::F), key(Key::T), key(Key::N), key(Key::Left), key(Key::Right), key(Key::D), key(Key::U), key(Key::H), key(Key::Y)},
     {at(32), at(33), at(34), at(35)}},
};
// what an American keyboard has at the places, for when the computer does not say
const char* kUs[49] = {"", "`", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P",
    "[", "]", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "\\", "<"};
uint8_t placeOf(Key k) {
  for (int p = 1; p < 49; ++p) if (keyAtPos((uint8_t)p) == k) return (uint8_t)p;
  return 0;
}
bool hits(const K& k, const KeyEvent& e) {
  if (k.pos) {
    const uint8_t p = e.pos ? e.pos : placeOf(e.key);
    return p == k.pos || (k.pos2 && p == k.pos2);
  }
  if (e.key == k.key) return true;
  // the number row of a French keyboard types signs: its places count as the numbers
  return k.key >= Key::Num0 && k.key <= Key::Num9 && e.pos >= 2 && e.pos <= 11 && keyAtPos(e.pos) == k.key;
}

// ---------------------------------------------------------------- the sounds
struct Sound {
  const dev::DeviceDef* d = nullptr;
  std::string preset, name, key;  // key as the Browser's: "inst:saw/<preset>"
};
struct Turn { int a = 0, b = -1; int done = -1; };  // b >= 0: a comparison. done: 0..3 once answered

const std::vector<Sound>& allSounds() {
  static std::vector<Sound> v;
  if (!v.empty()) return v;
  const dev::Catalog& C = dev::Catalog::get();
  auto take = [&](const dev::DeviceDef& d) {
    if (!d.offered || d.plug() || d.midi || d.family == dev::Family::Analysis || d.family == dev::Family::Midi) return;
    for (const dev::Preset& p : d.presets) {
      if (p.twin >= 0 || p.id == "init" || p.id == "flat") continue;
      const size_t bar = p.name.rfind('|');
      v.push_back({&d, p.id, bar == std::string::npos ? p.name : p.name.substr(bar + 1),
                   std::string(d.inst ? "inst:" : "fx:") + d.type + "/" + p.id});
    }
  };
  for (const auto& d : C.instruments()) take(d);
  for (const auto& d : C.effects()) take(d);
  return v;
}

// key <tab> value lines, kept in the settings
using Marks = std::map<std::string, std::string>;
Marks readMarks(const std::string& s) {
  Marks m;
  std::istringstream in(s);
  for (std::string line; std::getline(in, line);)
    if (const size_t t = line.find('\t'); t != std::string::npos) m[line.substr(0, t)] = line.substr(t + 1);
  return m;
}
std::string writeMarks(const Marks& m) {
  std::string s;
  for (auto& [k, v] : m) s += k + "\t" + v + "\n";
  return s;
}

// The presets of the newest release.
const char* const kNewest[] = {
#include "rest/newest_sounds.inc"
};
bool isNewest(const std::string& key) {
  for (const char* k : kNewest)
    if (key == k) return true;
  return false;
}

using Pcm = std::shared_ptr<const std::vector<float>>;
struct Audio {
  Pcm L, R;
  double sr = 48000, beat = 0.5;  // seconds of a beat in it
  float gain = 0.8f;
  double secs() const { return L ? (double)L->size() / sr : 0; }
};

class Picker;
Picker* gPicker = nullptr;

class Picker : public ui::View {
 public:
  Picker(AppCore& app, bool newest) : fApp(app), fRng(std::random_device{}()), fNewest(newest) {
    gPicker = this;
    movable = false;
    auto& p = app.frame().prefs;
    fMarks = readMarks(p.text("picker.marks"));
    fSys = std::clamp((int)p.number("picker.keys"), 0, kSystemCount - 1);
    std::istringstream bad(p.text("picker.badMelodies"));
    for (int i; bad >> i;) if (isTune(i)) fBad.insert(i);
    std::istringstream recent(p.text("picker.recentMelodies"));
    for (int i; recent >> i;) if (isTune(i)) fRecent.push_back(i);
    fTaste = readMarks(p.text("picker.melodyTaste"));
    fMelody = std::clamp((int)p.number("picker.melody"), 0, (int)tunes().size() - 1);
    if (fBad.count(fMelody)) fMelody = nextTune();
    fDryFirst = p.flag("picker.dry");
    fBody = p.flag("picker.body");
    if (SoundPage* s = app.sound()) { s->watch(this, [this] { invalidate(); }); s->look(); }
    plan();
  }
  ~Picker() override {
    *fAlive = false;
    if (SoundPage* s = fApp.sound()) s->watch(this, nullptr);
    if (gPicker == this) gPicker = nullptr;
  }
  bool canFocus() const override { return true; }
  bool ownsSpace() const override { return true; }
  std::string describe() const override { return "sound lab"; }
  void fitTo(SkSize s) override {
    // never under the size everything fits in: a smaller window of the app draws the whole picker smaller
    width(std::clamp(s.width() - 24, 1000.f, 1120.f));
    height(std::clamp(s.height() - 24, 680.f, 780.f));
  }
  PickerState state() const {
    PickerState s;
    s.open = true; s.end = fEnd; s.duel = !fEnd && turn().b >= 0; s.playing = fPlaying;
    s.at = fAt; s.size = (int)fRound.size(); s.system = fSys;
    if (!fEnd && !fRound.empty()) { s.key = snd(side()).key; if (auto m = fMarks.find(s.key); m != fMarks.end()) s.mark = m->second; }
    return s;
  }
  void start() { if (!fRound.empty()) load(true); }

  // ------------------------------------------------------------ keys
  bool key(const KeyEvent& e) override {
    if (e.mods & (kPrimary | kAlt)) return false;
    if (e.key == Key::Escape) {
      if (fHelp) { fHelp = false; invalidate(); }
      else if (!fEnd && fAnswered) { fEnd = true; stop(); invalidate(); }
      else close();
      return true;
    }
    if (e.key == Key::Slash && (e.mods & kShift)) { fHelp = !fHelp; invalidate(); return true; }
    if (fEnd) {
      if (e.key == Key::Enter || e.key == Key::Space) again();
      return true;
    }
    if (e.key == Key::Space) { if (fPlaying) stop(); else play(fPos); return true; }
    if (e.key == Key::Tab) { swap(); return true; }
    if (e.key == Key::W && fSys != 2) { fBody = !fBody; fApp.frame().prefs.set("picker.body", frame::Json(fBody)); invalidate(); return true; }
    const System& s = kSystems[fSys];
    if (turn().b >= 0) {
      for (int i = 0; i < 4; ++i) if (hits(s.duel[i], e)) { if (!e.repeat) answer(i); return true; }
      for (int i = kSwitch; i < kPickerActs; ++i) if (hits(s.act[i], e)) { act(i); return true; }
      return true;
    }
    for (int i = 0; i < kPickerActs; ++i) if (hits(s.act[i], e)) { if (!e.repeat || i == kBack || i == kLater) act(i); return true; }
    return true;  // the app's own keys are not for in here
  }

  void act(int a) {
    if (fEnd || fRound.empty()) return;
    switch (a) {
      case kWeak: case kOkay: case kGreat: case kAmazing:
        if (turn().b >= 0) answer(a); else rate(a);
        break;
      case kSwitch: swap(); break;
      case kLoop: fLoop = !fLoop; if (fLoop && fLoopB <= fLoopA) { fLoopA = 0; fLoopB = audio().secs(); } play(fPos); break;
      case kHalf: case kTwice: {
        if (!fLoop) break;
        const double len = std::max((fLoopB - fLoopA) * (a == kHalf ? 0.5 : 2.0), audio().beat / 4);
        fLoopB = std::min(fLoopA + len, audio().secs());
        play(fLoopA);
        break;
      }
      case kStart: play(0); break;
      case kRepeat: play(fLoop ? fLoopA : 0); break;
      case kDry:
        fDryFirst = !fDryFirst;
        fApp.frame().prefs.set("picker.dry", frame::Json(fDryFirst));
        if (snd(side()).d->inst == false && turn().b < 0) { fDry = fDryFirst; load(true); }
        break;
      case kBeat: fBeat = !fBeat; ++fGen; fCache.clear(); load(true); break;
      case kFavorite: favourite(); break;
      case kTweak:
        if (turn().b >= 0) break;
        mark(snd(turn().a).key, "t");
        advance(0);
        break;
      case kMelody: learn(fMelody, -0.25); setMelody(nextTune()); break;
      case kLast: lastMelody(); break;
      case kLike: likeMelody(); break;
      case kDislike: dislikeMelody(); break;
      case kBroken:
        if (turn().b >= 0) break;
        mark(snd(turn().a).key, "x");
        advance(4);
        break;
      case kBack: go(fAt - 1); break;
      case kLater: later(); break;
      default: break;
    }
    invalidate();
  }

  // ------------------------------------------------------------ the pointer
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down) {
      if (e.button != 0) return true;
      focus();
      if (fStrip.contains(p.x(), p.y()) && !fEnd) { fDrag = beatAt(p.x()); fDragged = false; return true; }
      return true;
    }
    if (e.kind == PointerEvent::Move && fDrag >= 0) {
      const double t = beatAt(p.x());
      if (std::fabs(t - fDrag) > 1e-6) { fDragged = true; fLoop = true; fLoopA = std::min(t, fDrag); fLoopB = std::max(t, fDrag); invalidate(); }
      return true;
    }
    if (e.kind != PointerEvent::Up) return true;
    if (fDrag >= 0) {
      fDrag = -1;
      if (fDragged) play(fLoopA);
      else act(kLoop);
      return true;
    }
    if (fWave.contains(p.x(), p.y()) && !fEnd) {
      play((p.x() - fWave.left()) / fWave.width() * audio().secs());
      return true;
    }
    for (auto& h : std::vector<Hit>(fHits))
      if (h.r.contains(p.x(), p.y())) { h.run(); return true; }
    return true;
  }

  // ------------------------------------------------------------ drawing
  void paint(SkCanvas* c, const Ctx& x) override {
    const ui::Theme& th = x.th;
    const SkRect all = bounds();
    fHits.clear();
    fStrip = fWave = fCards[0] = fCards[1] = SkRect::MakeEmpty();
    c->drawRRect(SkRRect::MakeRectXY(all, ui::winCorner(8), ui::winCorner(8)), fillP(th.bg));
    const float L = 24, R = all.width() - 24, W = R - L;
    // head: where in the round, a bar for it, close
    textAt(c, x, "Sound Lab", L, 30, 15, th.ink, false, true);
    const std::string cnt = fRound.empty() ? "" : std::to_string(std::min(fAt + 1, (int)fRound.size())) + " of " + std::to_string(fRound.size());
    textAt(c, x, cnt, L + 130, 30, 13, th.mut);
    button(c, x, SkRect::MakeXYWH(R - 24, 12, 24, 24), "\xC3\x97", false, [this] { close(); });
    button(c, x, SkRect::MakeXYWH(R - 52, 12, 24, 24), "?", fHelp, [this] { fHelp = !fHelp; invalidate(); });
    paintOutput(c, x, L + 230, R - 64);
    const float barW = W / std::max<size_t>(1, fRound.size());
    for (size_t i = 0; i < fRound.size(); ++i) {
      const SkRect r = SkRect::MakeXYWH(L + barW * i, 42, barW - 1, 6);
      c->drawRect(r, fillP(fRound[i].done >= 0 ? colOf(snd(fRound[i].a)) : SkColorSetA(th.ink, 0x28)));
      if ((int)i == fAt && !fEnd) c->drawRect(r, lineP(th.ink, 1));
    }
    if (fHelp) { paintHelp(c, x, L, 68); return; }
    if (fEnd) { paintEnd(c, x, L, W); return; }
    if (fRound.empty()) { textAt(c, x, "No sounds left to rate", L, 90, 20, th.ink, false, true); return; }

    const bool duel = turn().b >= 0;
    const Sound& s = snd(side());
    const float boardH = std::clamp(all.height() * 0.30f, 170.f, 232.f);
    const float boardTop = all.height() - boardH - 70;  // two rows of buttons under it
    const float listW = std::min(360.f, W * 0.36f), stageR = R - listW - 24, stageW = stageR - L;
    paintList(c, x, SkRect::MakeXYWH(stageR + 24, 64, listW, boardTop - 76));

    // the tag, the name, the device
    float y = 80;
    const std::string tag = duel ? "Which is better?" : "Rate this sound";
    c->drawRect(SkRect::MakeXYWH(L, y - 15, textW(x, tag, 13) + 18, 22), fillP(th.panel2));
    textAt(c, x, tag, L + 9, y, 13, th.ink);
    if (duel || !s.d->inst)  // an instrument has no other side
      button(c, x, SkRect::MakeXYWH(stageR - 110, y - 18, 110, 28), "Switch  " + label(kSystems[fSys].act[kSwitch]), true, [this] { swap(); });
    y += 40;
    textAt(c, x, duel ? s.d->name : s.name, L, y, 28, th.ink, false, true);
    textAt(c, x, duel ? std::string("Two of its presets, names hidden") : s.d->name + " \xC2\xB7 " + s.d->group, L, y + 22, 14, th.mut);
    y += 38;

    const float waveH = std::max(56.f, boardTop - y - (duel ? 156.f : 108.f));
    fStrip = SkRect::MakeXYWH(L, y, stageW, 22);
    y += 26;
    fWave = SkRect::MakeXYWH(L, y, stageW, waveH);
    paintStrip(c, x);
    paintWave(c, x, duel ? (fSide ? kB : kA) : colOf(s));
    y += waveH + 12;
    if (duel) {
      for (int i = 0; i < 2; ++i) {
        const SkRect r = SkRect::MakeXYWH(L + i * (stageW / 2 + 4), y, stageW / 2 - 4, 40);
        const SkColor k = i ? kB : kA;
        c->drawRect(r, fillP(fSide == i ? th.panel2 : th.panel));
        c->drawRect(SkRect::MakeXYWH(r.left(), r.top(), 6, r.height()), fillP(k));
        if (fSide == i) c->drawRect(r, lineP(k, 1));
        textAt(c, x, i ? "B" : "A", r.left() + 18, r.centerY() + 8, 24, k, false, true);
        textAt(c, x, fSide == i ? "You hear this" : "Click to hear", r.left() + 46, r.centerY() + 4, 12, th.mut);
        fCards[i] = r;
        fHits.push_back({r, [this, i] { if (fSide != i) swap(); else play(fPos); }});
      }
      y += 48;
    }
    // the four answers
    for (int i = 0; i < 4; ++i) {
      const float w = (stageW - 18) / 4;
      const SkRect r = SkRect::MakeXYWH(L + i * (w + 6), y, w, 46);
      const SkColor k = duel ? (i == 0 ? kA : i == 1 ? kB : i == 2 ? kRate[1] : kRate[0]) : kRate[i];
      c->drawRect(r, fillP(k));
      if (turn().done == i) c->drawRect(r.makeOutset(2, 2), lineP(th.ink, 2));
      const std::string n = duel ? kDuelName[i] : kRateName[i];
      textAt(c, x, n, r.centerX() - textW(x, n, 15) / 2, r.top() + 22, 15, kOnFill, false, true);
      const std::string kl = label(duel ? kSystems[fSys].duel[i] : kSystems[fSys].act[i]);
      textAt(c, x, kl, r.centerX() - textW(x, kl, 12) / 2, r.top() + 39, 12, kOnFill);
      fHits.push_back({r, [this, i] { if (turn().b >= 0) answer(i); else rate(i); }});
    }
    y += 62;
    textAt(c, x, note(), L, y, 13, th.mut);

    paintBoard(c, x, SkRect::MakeXYWH(L, boardTop, W, boardH));
    // under it: the key system, the wave's look, dry first, beat
    float ox = L, oy = all.height() - 32;
    auto opt = [&](const std::string& t, bool on, std::function<void()> run) {
      const SkRect r = SkRect::MakeXYWH(ox, oy, textW(x, t, 12) + 20, 24);
      button(c, x, r, t, on, std::move(run));
      ox = r.right() + 6;
      return r;
    };
    // a drop-down says so: an arrow at its end
    auto drop = [&](const std::string& t, std::function<void()> run) {
      const SkRect r = SkRect::MakeXYWH(ox, oy, textW(x, t, 12) + 36, 24);
      c->drawRect(r, fillP(th.panel2));
      textAt(c, x, t, r.left() + 10, r.centerY() + 4, 12, th.ink);
      const float ax = r.right() - 14, ay = r.centerY();
      c->drawPath(SkPathBuilder().moveTo(ax - 4, ay - 2).lineTo(ax, ay + 2).lineTo(ax + 4, ay - 2).detach(), lineP(th.mut, 1.4f));
      fHits.push_back({r, std::move(run)});
      ox = r.right() + 6;
      return r;
    };
    fKeysBtn = drop(std::string("Keys: ") + kSystems[fSys].name + (fSys == 0 ? " (standard)" : ""), [this] { keysMenu(); });
    opt("Beat  " + label(kSystems[fSys].act[kBeat]), fBeat, [this] { act(kBeat); });
    opt("Dry first  " + label(kSystems[fSys].act[kDry]), fDryFirst, [this] { act(kDry); });
    opt(std::string("Wave: ") + (fBody ? "Body and peaks" : "Solid"), false, [this] { fBody = !fBody; fApp.frame().prefs.set("picker.body", frame::Json(fBody)); invalidate(); });
    // the melody, on a row of its own above
    ox = L; oy -= 30;
    fMelodyBtn = drop(std::string("Melody: ") + tunes()[(size_t)fMelody].name, [this] { melodyMenu(); });
    opt("Last  " + label(kSystems[fSys].act[kLast]), false, [this] { act(kLast); });
    opt("Next  " + label(kSystems[fSys].act[kMelody]), false, [this] { act(kMelody); });
    opt("Like  " + label(kSystems[fSys].act[kLike]), false, [this] { act(kLike); });
    opt("Dislike  " + label(kSystems[fSys].act[kDislike]), false, [this] { act(kDislike); });
    opt("Broken Sound  " + label(kSystems[fSys].act[kBroken]), false, [this] { act(kBroken); });
  }

  bool tick(double now) override {
    if (!fPlaying) return false;
    const double t = posAt(now);
    if (!fLoop && t >= audio().secs()) { fPlaying = false; fPos = 0; invalidate(fWave.makeOutset(2, 30)); return false; }
    fPos = t;
    invalidate(fWave.makeOutset(2, 30));
    return true;
  }

 private:
  struct Hit { SkRect r; std::function<void()> run; };

  const Sound& snd(int i) const { return allSounds()[(size_t)i]; }
  const Turn& turn() const { static const Turn none; return fAt < (int)fRound.size() ? fRound[fAt] : none; }
  int side() const { return turn().b >= 0 && fSide ? turn().b : turn().a; }
  SkColor colOf(const Sound& s) const { return s.d->color; }
  const Audio& audio() const { return fNow; }
  std::string note() const {
    if (!fWhy.empty()) return fWhy;
    return fNow.L ? "Space plays and stops. Click the wave to play from there, drag the strip over it to loop" : "Making sound\xE2\x80\xA6";
  }
  void close() {
    stop();
    *fAlive = false;
    if (window()) window()->closeLayer(this);
  }
  void mark(const std::string& k, const std::string& m) {
    fMarks[k] = m;
    fApp.frame().prefs.set("picker.marks", frame::Json(writeMarks(fMarks)));
    record("appRatings/" + doc(k), {{"key", k}, {"mark", m}});
  }
  static std::string doc(std::string k) { std::replace(k.begin(), k.end(), '/', '~'); return k; }
  // beside the other picks of the Sound Lab (labs/lab_folder.h): Fortuan Link takes them to the web
  void record(const std::string& path, const std::vector<std::pair<const char*, std::string>>& data) {
    fm::ObjBuilder d, o;
    for (auto& [k, v] : data) d.set(fm::key(k), Value::str(v));
    o.set(fm::key("path"), Value::str(path));
    o.set(fm::key("op"), Value::str("set"));
    o.set(fm::key("data"), d.build());
    o.set(fm::key("t"), Value::num((double)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()));
    fLab.put(fm::json::toText(o.build()));
  }

  // ------------------------------------------------------------ melodies
  static bool isTune(int i) { return i >= 0 && i < (int)tunes().size(); }
  // what is known of a melody: its own points, and a share of the points of its shape, rhythm and scale
  static std::vector<std::pair<std::string, double>> traits(int m) {
    const Tune& t = tunes()[(size_t)m];
    std::vector<std::pair<std::string, double>> k{{"m " + std::to_string(m), 1.0}};
    if (!t.shape.empty()) { k.push_back({"s " + t.shape, 0.4}); k.push_back({"r " + t.rhythm, 0.4}); k.push_back({"c " + t.scale, 0.15}); }
    return k;
  }
  double points(const std::string& k) const {
    const auto at = fTaste.find(k);
    return at == fTaste.end() ? 0.0 : std::atof(at->second.c_str());
  }
  double taste(int m) const {
    double s = 0;
    for (auto& [k, w] : traits(m)) s += w * points(k);
    return s;
  }
  void learn(int m, double by) {
    for (auto& [k, w] : traits(m)) fTaste[k] = std::to_string(std::clamp(points(k) + by, -4.0, 4.0));
    fApp.frame().prefs.set("picker.melodyTaste", frame::Json(writeMarks(fTaste)));
    record("appMelodies/taste", {{"points", writeMarks(fTaste)}});
  }
  // the next one: not disliked, not heard lately, what the points favour, with some luck so new kinds still turn up
  int nextTune() {
    std::set<int> lately(fRecent.end() - std::min<size_t>(fRecent.size(), 16), fRecent.end());
    std::uniform_real_distribution<double> luck(0, 1.5);
    int best = fMelody;
    double top = -1e9;
    for (int i = 0; i < (int)tunes().size(); ++i) {
      if (i == fMelody || fBad.count(i)) continue;
      const double s = taste(i) + luck(fRng) - (lately.count(i) ? 100 : 0);
      if (s > top) { top = s; best = i; }
    }
    return best;
  }
  // fRecent is the trail of melodies heard, in order. A new one goes in right after the one it replaces, and going back
  // takes nothing off it: every melody heard stays one press or one click away
  void setMelody(int m) {
    if (m == fMelody) return;
    auto at = std::find(fRecent.begin(), fRecent.end(), fMelody);
    if (at == fRecent.end()) fRecent.push_back(fMelody);
    fRecent.erase(std::remove(fRecent.begin(), fRecent.end(), m), fRecent.end());
    fRecent.insert(std::find(fRecent.begin(), fRecent.end(), fMelody) + 1, m);
    if (fRecent.size() > 48) fRecent.erase(fRecent.begin(), fRecent.end() - 48);
    playMelody(m);
  }
  void playMelody(int m) {
    fMelody = m;
    std::string s;
    for (int i : fRecent) s += std::to_string(i) + " ";
    fApp.frame().prefs.set("picker.recentMelodies", frame::Json(s));
    fApp.frame().prefs.set("picker.melody", frame::Json((double)m));
    ++fGen; fCache.clear(); load(true);
    invalidate();
  }
  // back to the one before; again goes further back
  void lastMelody() {
    auto at = std::find(fRecent.begin(), fRecent.end(), fMelody);
    while (at != fRecent.begin() && at != fRecent.end() && fBad.count(*(at - 1))) --at;
    if (at == fRecent.begin() || at == fRecent.end()) { fApp.ui().notify("No earlier melody", 0); return; }
    const int was = *(at - 1), left = fMelody;
    learn(was, 0.5);
    playMelody(was);
    fApp.ui().notify("Back to " + tunes()[(size_t)was].name + ", from " + tunes()[(size_t)left].name, 0);
  }
  void likeMelody() {
    learn(fMelody, 1.5);
    fApp.ui().notify("Liked " + tunes()[(size_t)fMelody].name, 0);
  }
  void keepBad() {
    std::string s, names;
    for (int i : fBad) { s += std::to_string(i) + " "; names += (names.empty() ? "" : ", ") + tunes()[(size_t)i].name; }
    fApp.frame().prefs.set("picker.badMelodies", frame::Json(s));
    record("appMelodies/disliked", {{"names", names}});
  }
  void dislikeMelody() {
    if (fBad.size() + 1 >= tunes().size()) { fApp.ui().notify("Last melody left. Bring one back under Melody", 0); return; }
    const int was = fMelody;
    fBad.insert(was);
    keepBad();
    learn(was, -1);
    setMelody(nextTune());
    fApp.ui().notify("Will not play " + tunes()[(size_t)was].name + " again", 0);
  }
  ui::MenuItem tuneItem(int i) {
    ui::MenuItem m;
    m.label = tunes()[(size_t)i].name;
    m.check = true;
    m.checked = fMelody == i;
    m.run = [this, alive = fAlive, i] {
      if (!*alive) return;
      if (fBad.erase(i)) keepBad();
      focus();
      setMelody(i);
    };
    return m;
  }
  // lately heard on top, then the liked, every melody by its shape, and the disliked (choosing one brings it back)
  void melodyMenu() {
    if (!window()) return;
    std::vector<ui::MenuItem> items;
    auto head = [&](const char* t) { ui::MenuItem h; h.head = true; h.label = t; items.push_back(std::move(h)); };
    auto group = [&](const std::string& name, const std::vector<int>& ids) {
      if (ids.empty()) return;
      ui::MenuItem m;
      m.label = name;
      for (int i : ids) m.kids.push_back(tuneItem(i));
      items.push_back(std::move(m));
    };
    head("Playing");
    items.push_back(tuneItem(fMelody));
    std::vector<int> heard;  // newest first
    for (size_t i = fRecent.size(); i-- > 0 && heard.size() < 12;)
      if (fRecent[i] != fMelody && !fBad.count(fRecent[i])) heard.push_back(fRecent[i]);
    if (!heard.empty()) {
      head("Heard Before");
      for (int i : heard) items.push_back(tuneItem(i));
    }
    head("All Melodies");
    std::vector<int> liked, hand, bad(fBad.begin(), fBad.end());
    for (int i = 0; i < (int)tunes().size(); ++i) {
      if (points("m " + std::to_string(i)) >= 1 && !fBad.count(i)) liked.push_back(i);
      if (tunes()[(size_t)i].shape.empty()) hand.push_back(i);
    }
    group("Liked", liked);
    group("Written", hand);
    std::map<std::string, std::vector<int>> shapes;
    std::vector<std::string> order;
    for (int i = (int)hand.size(); i < (int)tunes().size(); ++i) {
      auto& v = shapes[tunes()[(size_t)i].shape];
      if (v.empty()) order.push_back(tunes()[(size_t)i].shape);
      v.push_back(i);
    }
    for (const std::string& s : order) group(s, shapes[s]);
    group("Disliked", bad);
    above(std::move(items), fMelodyBtn);
  }
  void above(std::vector<ui::MenuItem> items, const SkRect& btn) {
    const SkRect w = winRect();
    ui::openMenuAbove(*window(), std::move(items), {w.left() + btn.left() * winScale(), w.top() + btn.top() * winScale()}, this);
  }

  // ------------------------------------------------------------ the round
  // unrated first; every fifth is a comparison of two presets of one device; one in twenty is a Great one again
  void plan() {
    const auto& all = allSounds();
    std::vector<int> fresh, loved;
    for (int i = 0; i < (int)all.size(); ++i) {
      if (fNewest && !isNewest(all[i].key)) continue;
      auto m = fMarks.find(all[i].key);
      if (m == fMarks.end()) fresh.push_back(i);
      else if (m->second == "g" || m->second == "a") loved.push_back(i);
    }
    std::shuffle(fresh.begin(), fresh.end(), fRng);
    std::shuffle(loved.begin(), loved.end(), fRng);
    fRound.clear();
    std::set<int> used;
    size_t f = 0, l = 0;
    auto next = [&]() -> int {
      while (f < fresh.size()) { const int i = fresh[f++]; if (used.insert(i).second) return i; }
      while (l < loved.size()) { const int i = loved[l++]; if (used.insert(i).second) return i; }
      return -1;
    };
    for (int n = 0; n < 20; ++n) {
      int a = -1;
      if (n == 10) while (l < loved.size() && a < 0) { if (used.insert(loved[l]).second) a = loved[l]; ++l; }
      if (a < 0) a = next();
      if (a < 0) break;
      Turn t{a};
      if (n % 5 == 4)
        for (size_t i = f; i < fresh.size(); ++i)
          if (all[fresh[i]].d == all[a].d && used.insert(fresh[i]).second) { t.b = fresh[i]; break; }
      fRound.push_back(t);
    }
    fAt = 0; fEnd = false; fAnswered = 0; fSide = 0;
    fCache.clear();
  }
  void again() { plan(); load(true); invalidate(); }
  void rate(int r) {
    if (turn().b >= 0 || fRound.empty()) return;
    static const char* kMark[4] = {"w", "o", "g", "a"};
    mark(snd(turn().a).key, kMark[r]);
    if (r > 0 && snd(turn().a).d->group.find("rum") == std::string::npos) learn(fMelody, 0.15 * r);
    advance(r);
  }
  void answer(int i) {
    if (turn().b < 0) return;
    Marks duels = readMarks(fApp.frame().prefs.text("picker.duels"));
    const std::string a = snd(turn().a).key, b = snd(turn().b).key;
    duels[a + " " + b] = i == 0 ? "a" : i == 1 ? "b" : i == 2 ? "same" : "weak";
    fApp.frame().prefs.set("picker.duels", frame::Json(writeMarks(duels)));
    record("appDuels/" + doc(a) + "--" + doc(b), {{"a", a}, {"b", b}, {"answer", duels[a + " " + b]}});
    if (i == 3) { mark(a, "w"); mark(b, "w"); }
    advance(i);
  }
  void advance(int done) {
    if (fRound[fAt].done < 0) ++fAnswered;
    fRound[fAt].done = done;
    if (fAt + 1 >= (int)fRound.size()) { fEnd = true; stop(); invalidate(); return; }
    go(fAt + 1);
  }
  void go(int i) {
    if (i < 0 || i >= (int)fRound.size()) return;
    fAt = i; fSide = 0;
    load(true);
    invalidate();
  }
  void later() {
    if (fAt + 1 >= (int)fRound.size() || turn().done >= 0) { go(fAt + 1); return; }
    const Turn t = fRound[fAt];
    fRound.erase(fRound.begin() + fAt);
    fRound.push_back(t);
    go(fAt);
  }
  // a star in the Browser, and another preset of the same device two places on
  void favourite() {
    const Sound s = snd(side());
    if (dev::DevicesDock* D = fApp.devicesDock()) D->browser()->starKey(s.key, true);
    std::set<int> used;
    for (const Turn& t : fRound) { used.insert(t.a); used.insert(t.b); }
    const auto& all = allSounds();
    std::vector<int> more;
    for (int i = 0; i < (int)all.size(); ++i)
      if (all[i].d == s.d && !used.count(i) && !fMarks.count(all[i].key)) more.push_back(i);
    if (!more.empty()) fRound.insert(fRound.begin() + std::min<size_t>(fAt + 2, fRound.size()), Turn{more[fRng() % more.size()]});
    fApp.ui().notify("Starred in Browser", 0);
  }

  // ------------------------------------------------------------ making and playing
  std::string cacheKey(int i, bool dry) const { return std::to_string(i) + (dry ? "d" : ""); }
  void load(bool andPlay) {
    stop();
    fWhy.clear();
    fPos = 0; fLoop = false; fLoopA = fLoopB = 0;
    if (fRound.empty() || fEnd) return;
    fDry = !snd(side()).d->inst && turn().b < 0 && fDryFirst;
    show(andPlay);
  }
  // the sound that is up: from the cache, or made now and shown when it is ready
  void show(bool andPlay) {
    const int i = side();
    fWant = cacheKey(i, fDry);
    fPlayWhenReady = andPlay;
    if (auto a = fCache.find(fWant); a != fCache.end()) {
      fNow = a->second;
      fEnv.clear();
      if (andPlay) play(fPos < fNow.secs() ? fPos : 0);
      prefetch();
    } else {
      fNow = {};
      fEnv.clear();
      render(i, fDry);
    }
    invalidate();
  }
  void prefetch() {
    if (turn().b >= 0) { const int other = fSide ? turn().a : turn().b; if (!fCache.count(cacheKey(other, false))) render(other, false); }
    else if (fAt + 1 < (int)fRound.size()) { const int n = fRound[fAt + 1].a; const bool d = !snd(n).d->inst && fRound[fAt + 1].b < 0 && fDryFirst; if (!fCache.count(cacheKey(n, d))) render(n, d); }
  }
  void failed(const std::string& key, const std::string& why) {
    if (key == fWant) { fWhy = why; invalidate(); }
  }
  // dry: an effect's source without the effect
  void render(int i, bool dry) {
    const std::string ck = cacheKey(i, dry);
    if (fBusy.count(ck)) return;
    const Sound s = snd(i);
    ui::ArrangeScreen* A = fApp.arrangement();
    song::Song* S = A ? A->song() : nullptr;
    dev::DevicesDock* D = fApp.devicesDock();
    if (!S || !D) { failed(ck, "Open a song first"); return; }
    if (A->playing()) { failed(ck, "Stop the song to listen, then press Space"); return; }
    const Value made = D->freshDevice(*s.d, s.preset, false);
    if (!made.isObj()) { failed(ck, "This preset needs a sample of its own. Skip it with Later"); return; }

    const dev::Catalog& C = dev::Catalog::get();
    const bool drumFx = !s.d->inst && s.d->family == dev::Family::Dynamics;
    const dev::DeviceDef* drums = C.inst("drums");
    const dev::DeviceDef* src = s.d->inst ? s.d : drumFx && drums ? drums : C.inst("saw");
    if (!src) src = &C.instruments().front();
    Phrase f = phraseFor(*src, "");
    if (const Tune& tune = tunes()[(size_t)fMelody]; !tune.notes.empty() && src != drums && src->group.find("rum") == std::string::npos) {
      const int root = f.notes.front().p;
      std::vector<song::Song::ENote> n;
      for (const Note& k : tune.notes) { song::Song::ENote e = f.notes.front(); e.s = k.s; e.l = k.l; e.p = root + k.p; e.v = 0.85; n.push_back(e); }
      f.notes = n; f.beats = 4;
    }
    if (!s.d->inst) f.tail = std::max(f.tail, s.d->family == dev::Family::Delay || s.d->family == dev::Family::Space ? 2.5 : 1.0);

    auto track = [](const char* id, const Value& inst, const std::vector<song::Song::ENote>& notes, double beats, const Value& fx) {
      fm::ObjBuilder c, t;
      c.set(fm::key("id"), Value::str(id));
      c.set(fm::key("name"), Value::str("Picker"));
      c.set(fm::key("start"), Value::num(0));
      c.set(fm::key("len"), Value::num(beats));
      c.set(fm::key("off"), Value::num(0));
      c.set(fm::key("notes"), song::Song::notesValue(notes));
      t.set(fm::key("id"), Value::str(id));
      t.set(fm::key("kind"), Value::str("inst"));
      t.set(fm::key("name"), Value::str("Picker"));
      t.set(fm::key("vol"), Value::num(0.8));
      t.set(fm::key("pan"), Value::num(0));
      t.set(fm::key("mute"), Value::boolean(false));
      t.set(fm::key("solo"), Value::boolean(false));
      t.set(fm::key("fx"), fx);
      t.set(fm::key("inst"), inst);
      t.set(fm::key("clips"), fm::makeArr({c.build()}));
      return t.build();
    };
    std::vector<Value> tracks{track("picker", s.d->inst ? made : dev::newInst(*src), f.notes, f.beats,
                                    s.d->inst || dry ? fm::makeArr({}) : fm::makeArr({made}))};
    // Beat: a kick on every beat and a hat between, under anything that is not a drum itself
    if (fBeat && drums && src != drums && src->group.find("rum") == std::string::npos) {
      std::vector<song::Song::ENote> beat;
      for (int b = 0; b < (int)std::ceil(f.beats); ++b) {
        song::Song::ENote k = f.notes.front(); k.s = b; k.l = 0.25; k.p = 36; k.v = 0.7; beat.push_back(k);
        k.s = b + 0.5; k.p = 42; k.v = 0.4; beat.push_back(k);
      }
      tracks.push_back(track("picker-beat", dev::newInst(*drums), beat, f.beats, fm::makeArr({})));
    }
    Value v = fm::objWith(S->value(), fm::key("tracks"), fm::makeArr(std::move(tracks)));
    v = fm::objWith(v, fm::key("mfx"), fm::makeArr({}));
    v = fm::objWith(v, fm::key("master"), Value::num(1));
    song::Engine::BounceJob j;
    j.scene = S->sceneJsonOf(v, 48000, S->audioDir());
    j.autoList = "[]";
    j.out = renderDir() + "/picker-" + fm::edits::newId() + ".wav";
    j.to = f.beats;
    j.tail = f.tail;
    j.background = true;
    const double beatSec = 60.0 / std::max(20.0, S->bpm);
    fBusy.insert(ck);
    A->engine().bounce(j, renderDir(), [this, alive = fAlive, out = j.out, ck, beatSec, gen = fGen](bool ok, std::string) {
      files::Pcm a;
      std::string err;
      const bool read = ok && files::readAudio(out, a, err);
      std::error_code ec;
      std::filesystem::remove(out, ec);
      if (!*alive) return;
      fBusy.erase(ck);
      if (gen != fGen) { if (ck == fWant) show(fPlayWhenReady); return; }
      if (!read || a.L.empty()) { failed(ck, "This one could not be made. Skip it with Later"); return; }
      float top = 0;
      for (auto* ch : {&a.L, &a.R}) for (float v : *ch) top = std::max(top, std::fabs(v));
      Audio au;
      au.sr = a.sr; au.beat = beatSec;
      if (a.R.empty()) a.R = a.L;
      // every sound at the same loudness, so none wins by being louder
      ai::Audio heard;
      heard.sr = a.sr;
      heard.ch = {a.L, a.R};
      const double lufs = ai::integratedLufs(heard);
      au.gain = lufs > -60 ? (float)std::pow(10.0, (kLevel - lufs) / 20.0) : 0.8f;
      if (top > 0) au.gain = std::min(au.gain, 0.98f / top);  // never over full scale
      au.L = std::make_shared<const std::vector<float>>(std::move(a.L));
      au.R = std::make_shared<const std::vector<float>>(std::move(a.R));
      fCache[ck] = au;
      if (ck == fWant && !fEnd) show(fPlayWhenReady);
    });
  }
  double posAt(double t) const {
    const double run = fFrom + (t - fT0);
    if (fLoop && fLoopB > fLoopA && run >= fLoopB) return fLoopA + std::fmod(run - fLoopA, fLoopB - fLoopA);
    return run;
  }
  void stop() {
    if (fPlaying) fPos = posAt(now());
    fPlaying = false;
    if (ui::ArrangeScreen* A = fApp.arrangement()) A->engine().previewStop();
  }
  void play(double from) {
    ui::ArrangeScreen* A = fApp.arrangement();
    if (!fNow.L || !A) { fPlayWhenReady = true; if (!fNow.L && !fRound.empty() && !fEnd) show(true); return; }
    if (A->playing()) { fWhy = "Stop the song to listen, then press Space"; invalidate(); return; }
    fWhy.clear();
    A->engine().previewStop();
    from = std::clamp(from, 0.0, std::max(0.0, fNow.secs() - 0.01));
    if (fLoop && fLoopB > fLoopA) {
      if (from < fLoopA || from >= fLoopB) from = fLoopA;
      // the loop as one long sound, so it goes round to the sample
      auto make = [&](const Pcm& in) {
        auto o = std::make_shared<std::vector<float>>();
        const size_t a = (size_t)(fLoopA * fNow.sr), b = std::min(in->size(), (size_t)(fLoopB * fNow.sr)), s = (size_t)(from * fNow.sr);
        o->insert(o->end(), in->begin() + std::min(s, b), in->begin() + b);
        while (b > a && o->size() < (size_t)(120 * fNow.sr)) o->insert(o->end(), in->begin() + a, in->begin() + b);
        return Pcm(o);
      };
      A->engine().previewFrom(make(fNow.L), make(fNow.R), fNow.sr, 0, fNow.gain);
    } else {
      A->engine().previewFrom(fNow.L, fNow.R, fNow.sr, from, fNow.gain);
    }
    fFrom = fPos = from;
    fT0 = now();
    fPlaying = true;
    animate();
    invalidate();
  }
  // Switch: in a comparison A and B, else an effect with and without; the place in the sound stays
  void swap() {
    if (fRound.empty() || fEnd) return;
    const bool duel = turn().b >= 0;
    if (!duel && snd(turn().a).d->inst) { play(fPos); return; }
    const bool was = fPlaying, loop = fLoop;
    const double at = fPlaying ? posAt(now()) : fPos, a = fLoopA, b = fLoopB;
    stop();
    if (duel) fSide ^= 1; else fDry = !fDry;
    fPos = at; fLoop = loop; fLoopA = a; fLoopB = b;
    show(was || !duel);
  }
  double beatAt(float px) const {
    const double t = std::clamp((px - fStrip.left()) / fStrip.width(), 0.f, 1.f) * audio().secs();
    return std::min(audio().secs(), std::round(t / audio().beat) * audio().beat);
  }

  // ------------------------------------------------------------ parts of the picture
  void button(SkCanvas* c, const Ctx& x, const SkRect& r, const std::string& t, bool on, std::function<void()> run) {
    c->drawRect(r, fillP(on ? x.th.accent : x.th.panel2));
    textAt(c, x, t, r.centerX() - textW(x, t, 12) / 2, r.centerY() + 4, 12, on ? x.th.onAccent : x.th.ink);
    fHits.push_back({r, std::move(run)});
  }
  // where it plays, read back from the device: a list to choose from, and the proof in one line
  void paintOutput(SkCanvas* c, const Ctx& x, float l, float r) {
    SoundPage* s = fApp.sound();
    if (!s) return;
    const SoundPage::Direct d = s->direct();
    std::string t = d.line;
    const float room = r - l - 44;
    if (textW(x, t, 12) > room) {
      while (t.size() > 4 && textW(x, t + "\xE2\x80\xA6", 12) > room) { do t.pop_back(); while (!t.empty() && (t.back() & 0xC0) == 0x80); if (!t.empty() && (uint8_t)t.back() >= 0xC0) t.pop_back(); }
      t += "\xE2\x80\xA6";
    }
    fOutBtn = SkRect::MakeLTRB(r - textW(x, t, 12) - 44, 12, r, 36);
    c->drawRect(fOutBtn, fillP(x.th.panel2));
    c->drawCircle(fOutBtn.left() + 13, fOutBtn.centerY(), 4, fillP(d.state == 3 ? kRate[2] : d.state == 2 ? kRate[3] : kRate[0]));
    textAt(c, x, t, fOutBtn.left() + 24, fOutBtn.centerY() + 4, 12, x.th.ink);
    SkPath p = SkPathBuilder().moveTo(r - 15, fOutBtn.centerY() - 2).lineTo(r - 11, fOutBtn.centerY() + 2).lineTo(r - 7, fOutBtn.centerY() - 2).detach();
    c->drawPath(p, ui::curveP(x.th.mut, 1.4f));
    fHits.push_back({fOutBtn, [this] { outputMenu(); }});
  }
  void outputMenu() {
    SoundPage* s = fApp.sound();
    if (!window() || !s) return;
    auto list = [this, s, alive = fAlive] {  // made again when a sound card comes or goes
      std::vector<ui::MenuItem> items = s->outputMenu();
      if (const std::string why = s->direct().why; !why.empty()) {
        ui::MenuItem h;
        h.head = true; h.label = "Not direct yet"; h.sub = why;
        items.insert(items.begin(), std::move(h));
      }
      for (auto& m : items) if (m.run) m.run = [this, alive, run = std::move(m.run)] { if (*alive) stop(); run(); if (*alive) { focus(); invalidate(); } };
      return items;
    };
    const SkRect w = winRect();
    ui::liveMenu(ui::openMenu(*window(), list(), {w.left() + fOutBtn.left(), w.top() + fOutBtn.bottom() + 2}, this), list);
  }
  void paintStrip(SkCanvas* c, const Ctx& x) {
    c->drawRect(fStrip, fillP(x.th.well));
    const double secs = audio().secs();
    if (secs <= 0) return;
    for (double t = 0; t <= secs; t += audio().beat)
      c->drawRect(SkRect::MakeXYWH(fStrip.left() + (float)(t / secs) * fStrip.width(), fStrip.top(), 1, fStrip.height()), fillP(x.th.line));
    if (fLoopB > fLoopA) {
      const SkRect r = SkRect::MakeLTRB(fStrip.left() + (float)(fLoopA / secs) * fStrip.width(), fStrip.top() + 3,
                                        fStrip.left() + (float)(fLoopB / secs) * fStrip.width(), fStrip.bottom() - 3);
      c->drawRect(r, fillP(SkColorSetA(x.th.accent, fLoop ? 0xc0 : 0x48)));
    }
  }
  // lowest and highest value in every device pixel, filled; "body" = how loud on average, over a faint peak shape
  void paintWave(SkCanvas* c, const Ctx& x, SkColor col) {
    c->drawRect(fWave, fillP(x.th.well));
    if (!fNow.L) return;
    const int n = std::max(1, (int)(fWave.width() * pixelScale()));
    if ((int)fEnv.size() != n) {
      fEnv.assign((size_t)n, {0, 0, 0});
      const auto& a = *fNow.L;
      const auto& b = *fNow.R;
      for (int i = 0; i < n; ++i) {
        const size_t s = a.size() * (size_t)i / n, e = std::max(s + 1, a.size() * (size_t)(i + 1) / n);
        float lo = 0, hi = 0;
        double sq = 0;
        for (size_t k = s; k < e && k < a.size(); ++k) {
          const float v = (a[k] + b[k]) * 0.5f;
          lo = std::min(lo, v); hi = std::max(hi, v); sq += (double)v * v;
        }
        fEnv[i] = {lo, hi, (float)std::sqrt(sq / (double)(e - s))};
      }
    }
    float top = 0.05f;
    for (auto& e : fEnv) top = std::max({top, e.hi, -e.lo});
    const float mid = fWave.centerY(), h = (fWave.height() / 2 - 3) / top;
    auto shape = [&](bool body) {
      SkPath p;
      for (int i = 0; i < n; ++i) {
        const float X = fWave.left() + (i + 0.5f) * fWave.width() / n, Y = mid - (body ? fEnv[i].rms : fEnv[i].hi) * h - 0.25f;
        if (i) p.lineTo(X, Y); else p.moveTo(X, Y);
      }
      for (int i = n - 1; i >= 0; --i)
        p.lineTo(fWave.left() + (i + 0.5f) * fWave.width() / n, mid - (body ? -fEnv[i].rms : fEnv[i].lo) * h + 0.25f);
      p.close();
      return p;
    };
    c->drawPath(shape(false), fillP(fBody ? SkColorSetA(col, 0x60) : col));
    if (fBody) c->drawPath(shape(true), fillP(col));
    if (fNow.secs() > 0) c->drawRect(ui::LinePos::line(this, fWave.left() + (float)(fPos / fNow.secs()) * fWave.width(), 1, fWave.top(), fWave.bottom()), fillP(x.th.ink));
  }
  void paintList(SkCanvas* c, const Ctx& x, const SkRect& r) {
    c->drawRect(r, fillP(x.th.panel));
    const float rowH = 34;
    const int half = (int)(r.height() / rowH / 2);
    for (int i = fAt - half; i <= fAt + half; ++i) {
      if (i < 0 || i >= (int)fRound.size()) continue;
      const SkRect row = SkRect::MakeXYWH(r.left(), r.centerY() - rowH / 2 + (i - fAt) * rowH, r.width(), rowH);
      if (row.top() < r.top() || row.bottom() > r.bottom()) continue;
      const Turn& t = fRound[i];
      const Sound& s = snd(t.a);
      const bool on = i == fAt;
      if (on) c->drawRect(row, fillP(x.th.panel2));
      if (t.b >= 0) {
        c->drawRect(SkRect::MakeXYWH(row.left() + 12, row.top() + 8, 8, 9), fillP(kA));
        c->drawRect(SkRect::MakeXYWH(row.left() + 12, row.top() + 17, 8, 9), fillP(kB));
      } else c->drawRect(SkRect::MakeXYWH(row.left() + 12, row.top() + 8, 8, 18), fillP(colOf(s)));
      std::string name = t.b >= 0 ? s.d->name + " A or B" : s.name;
      while (!name.empty() && textW(x, name, on ? 15.f : 13.f) > row.width() - 120) utf8::pop(name);
      textAt(c, x, name, row.left() + 30, row.centerY() + 5, on ? 15.f : 13.f, on ? x.th.ink : x.th.mut, false, on);
      if (t.done >= 0) {
        const std::string m = t.b >= 0 ? kDuelName[t.done] : t.done == 4 ? "Broken" : kRateName[t.done];
        textAt(c, x, m, row.right() - 10 - textW(x, m, 12), row.centerY() + 4, 12, t.b >= 0 || t.done == 4 ? x.th.mut : kRate[t.done], false, true);
      }
      fHits.push_back({row, [this, i] { go(i); }});
    }
  }
  std::string cap(uint8_t pos) const { return pos < 49 ? (!fLabels.label[pos].empty() ? fLabels.label[pos] : kUs[pos]) : ""; }
  std::string label(const K& k) const {
    if (k.pos) return cap(k.pos);
    switch (k.key) {
      case Key::Left: return "\xE2\x86\x90";
      case Key::Right: return "\xE2\x86\x92";
      case Key::Up: return "\xE2\x86\x91";
      case Key::Down: return "\xE2\x86\x93";
      case Key::Backspace: return "\xE2\x8C\xAB";
      case Key::Enter: return "Return";
      default: break;
    }
    const uint8_t p = placeOf(k.key);
    // a letter is that letter on every keyboard; a sign or number as it is printed
    return p ? kUs[p] : "";
  }
  // the keyboard as it lies on the desk; the keys that do something are lit, one look per group
  void paintBoard(SkCanvas* c, const Ctx& x, const SkRect& r) {
    if (window()) fLabels = window()->host().keyboard();
    c->drawRect(r, fillP(x.th.panel));
    const float u = std::min((r.width() - 16) / 16.5f, 66.f), h = (r.height() - 16) / 5;
    const float x0 = r.centerX() - u * 7.75f;
    const bool duel = turn().b >= 0;
    const System& s = kSystems[fSys];
    auto keyAt = [&](float X, float Y, float W, const std::string& cp, uint8_t pos, Key k) {
      const SkRect q = SkRect::MakeXYWH(X + 2, Y + 2, W - 4, h - 4);
      KeyEvent e;
      e.pos = pos;
      e.key = pos ? (!fLabels.label[pos].empty() && fLabels.label[pos].size() == 1 && letterKey(fLabels.label[pos][0]) != Key::Unknown ? letterKey(fLabels.label[pos][0]) : keyAtPos(pos)) : k;
      int rate = -1, what = -1;
      if (duel) { for (int i = 0; i < 4; ++i) if (hits(s.duel[i], e)) rate = i; }
      else for (int i = 0; i < 4; ++i) if (hits(s.act[i], e)) rate = i;
      for (int i = kSwitch; i < kPickerActs && rate < 0; ++i) if (hits(s.act[i], e)) what = i;
      SkColor bg = x.th.well, ink = x.th.dis;
      std::string t;
      if (rate >= 0) {
        bg = duel ? (rate == 0 ? kA : rate == 1 ? kB : rate == 2 ? kRate[1] : kRate[0]) : kRate[rate];
        ink = kOnFill;
        t = duel ? kDuelName[rate] : kRateName[rate];
      } else if (what >= 0) {
        const bool mark = what == kFavorite || what == kTweak || what == kMelody || what == kDislike || what == kBroken || what == kLast || what == kLike, move = what == kBack || what == kLater;
        bg = move ? x.th.panel2 : mark ? kMarkKey : kPlayKey;
        ink = move ? x.th.ink : mark ? kMarkInk : kPlayInk;
        t = kActName[what];
      }
      c->drawRect(q, fillP(bg));
      textAt(c, x, cp, q.left() + 5, q.top() + 12, 11, ink, false, rate >= 0 || what >= 0);
      if (!t.empty()) {
        float size = 11;
        while (size > 7 && textW(x, t, size) > q.width() - 4) size -= 0.5f;
        textAt(c, x, t, q.centerX() - textW(x, t, size) / 2, q.bottom() - 5, size, ink, false, true);
        if (rate >= 0) fHits.push_back({q, [this, rate] { if (turn().b >= 0) answer(rate); else this->rate(rate); }});
        else fHits.push_back({q, [this, what] { act(what); }});
      }
    };
    float y = r.top() + 8;
    for (int p = 1; p <= 13; ++p) keyAt(x0 + (p - 1) * u, y, u, cap((uint8_t)p), (uint8_t)p, Key::Unknown);
    keyAt(x0 + 13 * u, y, u * 2, "\xE2\x8C\xAB", 0, Key::Backspace);
    y += h;
    keyAt(x0, y, u * 1.5f, "Tab", 0, Key::Tab);
    for (int p = 14; p <= 25; ++p) keyAt(x0 + (1.5f + p - 14) * u, y, u, cap((uint8_t)p), (uint8_t)p, Key::Unknown);
    y += h;
    for (int p = 26; p <= 36; ++p) keyAt(x0 + (1.8f + p - 26) * u, y, u, cap((uint8_t)p), (uint8_t)p, Key::Unknown);
    keyAt(x0 + 13 * u, y, u * 2, "Return", 0, Key::Enter);
    y += h;
    keyAt(x0 + 1.2f * u, y, u, cap(48), 48, Key::Unknown);
    for (int p = 37; p <= 46; ++p) keyAt(x0 + (2.2f + p - 37) * u, y, u, cap((uint8_t)p), (uint8_t)p, Key::Unknown);
    keyAt(x0 + 13.4f * u, y, u, "\xE2\x86\x91", 0, Key::Up);
    y += h;
    const SkRect space = SkRect::MakeXYWH(x0 + 3.7f * u + 2, y + 2, 6 * u - 4, h - 4);
    button(c, x, space, fPlaying ? "Space: Stop" : "Space: Play", false, [this] { if (fPlaying) stop(); else play(fPos); invalidate(); });
    keyAt(x0 + 12.4f * u, y, u, "\xE2\x86\x90", 0, Key::Left);
    keyAt(x0 + 13.4f * u, y, u, "\xE2\x86\x93", 0, Key::Down);
    keyAt(x0 + 14.4f * u, y, u, "\xE2\x86\x92", 0, Key::Right);
  }
  void keysMenu() {
    if (!window()) return;
    std::vector<ui::MenuItem> items;
    for (int i = 0; i < kSystemCount; ++i) {
      ui::MenuItem m;
      m.label = std::string(kSystems[i].name) + (i == 0 ? " (standard)" : "");
      m.sub = kSystems[i].why;
      m.check = true;
      m.checked = fSys == i;
      m.run = [this, alive = fAlive, i] {
        if (!*alive) return;
        fSys = i;
        fApp.frame().prefs.set("picker.keys", frame::Json((double)i));
        record("appKeys/now", {{"layout", kSystems[i].name}});
        focus();
        invalidate();
      };
      items.push_back(std::move(m));
    }
    above(std::move(items), fKeysBtn);
  }
  void paintHelp(SkCanvas* c, const Ctx& x, float L, float y) {
    const System& s = kSystems[fSys];
    textAt(c, x, std::string("Keys: ") + s.name, L, y + 20, 22, x.th.ink, false, true);
    y += 52;
    for (int i = 0; i < kPickerActs; ++i) {
      const float col = i < 11 ? L : L + 380, row = y + (i < 11 ? i : i - 11) * 26;
      textAt(c, x, label(s.act[i]), col, row, 14, x.th.ink, false, true);
      std::string what = kActName[i];
      if (i < 4)
        for (int d = 0; d < 4; ++d)
          if (s.duel[d].key == s.act[i].key && s.duel[d].pos == s.act[i].pos) what += std::string(", in A or B: ") + kDuelName[d];
      textAt(c, x, what, col + 80, row, 14, x.th.mut);
    }
    y += 292;
    textAt(c, x, "Space play or stop \xC2\xB7 Tab switch \xC2\xB7 Esc end round \xC2\xB7 ? close this help", L, y, 14, x.th.mut);
  }
  void paintEnd(SkCanvas* c, const Ctx& x, float L, float W) {
    textAt(c, x, "Round done", L, 110, 34, x.th.ink, false, true);
    int n[4] = {};
    for (const Turn& t : fRound) if (t.done >= 0 && t.done < 4 && t.b < 0) ++n[t.done];
    for (int i = 0; i < 4; ++i) {
      const SkRect r = SkRect::MakeXYWH(L + i * 140, 140, 132, 80);
      c->drawRect(r, fillP(x.th.panel));
      c->drawRect(SkRect::MakeXYWH(r.left(), r.top(), r.width(), 4), fillP(kRate[i]));
      textAt(c, x, std::to_string(n[i]), r.left() + 12, r.top() + 48, 34, x.th.ink, false, true);
      textAt(c, x, kRateName[i], r.left() + 12, r.top() + 70, 13, x.th.mut);
    }
    textAt(c, x, "Great and Amazing sounds come back now and then. Favourites are starred in the Browser", L, 254, 14, x.th.mut);
    button(c, x, SkRect::MakeXYWH(L, 276, 150, 40), "Next round", true, [this] { again(); });
    button(c, x, SkRect::MakeXYWH(L + 160, 276, 110, 40), "Close", false, [this] { close(); });
    (void)W;
  }

  AppCore& fApp;
  std::mt19937 fRng;
  bool fNewest = false;  // a round of the newest presets only
  labs::LabFolder fLab{fApp.host().settingsDir(), "sound"};
  std::set<int> fBad;
  std::vector<int> fRecent;  // the melodies heard, in order
  Marks fTaste;
  std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
  Marks fMarks;
  std::vector<Turn> fRound;
  int fAt = 0, fSide = 0, fSys = 0, fAnswered = 0, fMelody = 0, fGen = 0;  // fGen: sounds asked for before Beat or Melody changed
  bool fEnd = false, fHelp = false, fBeat = false, fDryFirst = false, fDry = false, fBody = false;
  bool fPlaying = false, fLoop = false, fPlayWhenReady = true, fDragged = false;
  double fPos = 0, fFrom = 0, fT0 = 0, fLoopA = 0, fLoopB = 0, fDrag = -1;
  Audio fNow;
  std::map<std::string, Audio> fCache;
  std::set<std::string> fBusy;
  std::string fWant, fWhy;
  struct Env { float lo, hi, rms; };
  std::vector<Env> fEnv;
  std::vector<Hit> fHits;
  SkRect fStrip = SkRect::MakeEmpty(), fWave = SkRect::MakeEmpty(), fKeysBtn = SkRect::MakeEmpty(), fMelodyBtn = SkRect::MakeEmpty(), fOutBtn = SkRect::MakeEmpty(), fCards[2];
  KeyboardInfo fLabels;
};

}  // namespace

PickerState pickerState() { return gPicker ? gPicker->state() : PickerState{}; }

int soundsLeft(const frame::Prefs& p, bool newest) {
  const Marks m = readMarks(p.text("picker.marks"));
  int n = 0;
  for (const Sound& s : allSounds())
    if ((!newest || isNewest(s.key)) && !m.count(s.key)) ++n;
  return n;
}

void openPicker(AppCore& app, bool newest) {
  if (gPicker && gPicker->window()) return;
  if (!songOf(app) && !(app.arrangement() && app.arrangement()->song())) { needSong(app); return; }
  auto v = std::make_unique<Picker>(app, newest);
  Picker* p = v.get();
  if (auto& labs = app.frame().labs) labs->note("sound lab", "opened");
  v->fitTo(app.ui().size());
  app.ui().openLayer(std::move(v), {0, 0}, true, false);
  p->focus();
  p->start();
}

void installPicker(AppCore& app, Reg& C) {
  auto& p = app.frame().prefs;
  p.define("picker.marks", frame::Json(std::string()));
  p.define("picker.duels", frame::Json(std::string()));
  p.define("picker.keys", frame::Json(0.0));
  p.define("picker.melody", frame::Json(0.0));
  p.define("picker.badMelodies", frame::Json(std::string()));
  p.define("picker.recentMelodies", frame::Json(std::string()));
  p.define("picker.melodyTaste", frame::Json(std::string()));
  p.define("picker.dry", frame::Json(false));
  p.define("picker.body", frame::Json(false));
  AppCore* ap = &app;
  C("view.soundPicker", "Sound Lab: Fortuan's own presets", "Developer", "sound picker rate presets sounds listen compare favourite stars round", [ap] { openPicker(*ap); });
}

}  // namespace fn::rest
