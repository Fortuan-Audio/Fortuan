// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: your speakers, what is kept and what the engine is told (core/speaker_set.h).
#include "core/speaker_set.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/room_fix.h"
#include "core/sound_cards.h"
#include "core/sound_page.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/settings.h"
#include "song/engine.h"
#include "song/song.h"

namespace fn {
using frame::Json;
namespace {
std::string file(AppCore& a) { return a.host().settingsDir() + "/speakers.json"; }
std::string num(double v, int places) { char t[40]; std::snprintf(t, sizeof t, "%.*f", places, v); return t; }
bool yes(const Json& j, const char* k) { const Json* q = j.find(k); return q && q->boolean(); }
double within(const Json& j, const char* k, double none, double lo, double hi) { const double v = j.getNum(k, none); return std::isfinite(v) ? std::clamp(v, lo, hi) : none; }
const char* const kJobs[] = {"left", "right", "both", "backLeft", "backRight", "bass", "alone"};
// a speaker's curve, within what the engine takes: at most six cuts, 3 dB each, 6 dB together
std::vector<std::array<double, 3>> cutsOf(const Json& L) {
  std::vector<std::array<double, 3>> v;
  double left = 6;
  for (const Json& b : L.a) {
    if (b.a.size() != 3 || v.size() == 6) break;
    const double hz = b.a[0].num(), db = std::max(b.a[1].num(), -std::min(3.0, left)), q = b.a[2].num();
    if (!(hz >= 20 && hz <= 20000 && db < 0 && q >= 0.1 && q <= 20)) continue;
    v.push_back({hz, db, q});
    left += db;
  }
  return v;
}
std::string cm(double m) { return num(std::round(std::fabs(m) * 100), 0) + " cm"; }
// the sweep that lines them up starts at 60 Hz: of a subwoofer it says too little
bool bass(const SpeakerSetup& s, size_t i) { return s.room.speakers[i].job == place::Bass || s.room.speakers[i].kind == "sub"; }
}  // namespace

SpeakerSet::SpeakerSet(AppCore& app) : fA(app) {
  load();
  think();
  frame::CommandDef d;
  d.id = "audio.speakers";
  d.title = "Speakers";
  d.group = "Sound";
  d.keywords = "speaker setup room map place move advice surround subwoofer multiple outputs channels wattage angle level limit distance";
  d.run = [this] { openSpeakersWindow(fA); };
  app.frame().cmds.add(std::move(d));
}

void SpeakerSet::load() {
  std::string text;
  if (frame::readFile(file(fA), &text)) {
    const Json j = Json::parse(text);
    fOn = yes(j, "on");
    if (const Json* L = j.find("setups"))
      for (const Json& q : L->a) {
        SpeakerSetup s;
        s.name = q.get("name", "Room");
        s.output = q.get("output");
        s.curves = !q.find("curves") || yes(q, "curves");
        s.level = within(q, "level", SpeakerSetup::kSafe, -60, 0);
        s.room.w = within(q, "w", 4, 1.5, 60);
        s.room.d = within(q, "d", 4.5, 1.5, 60);
        s.room.wide = within(q, "wide", 0, 0, 59);
        s.room.deep = within(q, "deep", 0, 0, 59);
        s.room.h = within(q, "h", 2.5, 1.8, 30);
        s.room.seat = {within(q, "seatX", s.room.w / 2, 0, s.room.w), within(q, "seatY", s.room.d / 2, 0, s.room.d), within(q, "seatZ", 1.2, 0, 30)};
        s.room.seatStays = yes(q, "seatStays");
        if (const Json* S = q.find("speakers"))
          for (const Json& k : S->a) {
            if ((int)s.speakers.size() == kMost) break;
            SpeakerSetup::One o;
            o.id = "s" + std::to_string(fNext++);
            o.name = k.get("name");
            o.card = k.get("card");
            o.out = (int)within(k, "out", 0, 0, 31);
            o.watts = within(k, "watts", 0, 0, 20000);
            o.sens = within(k, "sens", 0, 0, 130);
            o.amp = within(k, "amp", 0, 0, 20000);
            o.trim = within(k, "trim", 0, -60, 0);
            o.later = within(k, "later", 0, 0, 500);
            o.heard = yes(k, "heard");
            o.flipped = yes(k, "flipped");
            o.further = within(k, "further", 0, 0, 200);
            o.curved = yes(k, "curved");
            o.stale = yes(k, "stale");
            if (const Json* C = k.find("cuts")) o.cuts = cutsOf(*C);
            place::Speaker p;
            p.kind = place::kind(k.get("kind")).id;
            o.from = within(k, "from", place::kind(p.kind).from, 0, 12000);
            o.upto = within(k, "upto", place::kind(p.kind).upto, 0, 20000);
            const std::string job = k.get("job");
            for (int i = 0; i < 7; ++i) if (job == kJobs[i]) p.job = (place::Job)i;
            p.at = {within(k, "x", 1, 0, s.room.w), within(k, "y", 0.4, 0, s.room.d), within(k, "z", 1.2, 0, 30)};
            p.turn = within(k, "turn", 0, -180, 180);
            p.stays = yes(k, "stays");
            s.speakers.push_back(std::move(o));
            s.room.speakers.push_back(std::move(p));
          }
        fSetups.push_back(std::move(s));
      }
    fNow = std::clamp((int)j.getNum("now"), 0, std::max(0, (int)fSetups.size() - 1));
  }
  if (fSetups.empty()) { fSetups.emplace_back(); place::arrange(fSetups[0].room); fOn = false; }
}

void SpeakerSet::save() const {
  Json L = Json::array();
  for (const SpeakerSetup& s : fSetups) {
    Json S = Json::array();
    for (size_t i = 0; i < s.speakers.size(); ++i) {
      const SpeakerSetup::One& o = s.speakers[i];
      const place::Speaker& p = s.room.speakers[i];
      Json k = Json::object();
      k.set("name", o.name).set("card", o.card).set("out", o.out).set("watts", o.watts).set("sens", o.sens).set("amp", o.amp).set("trim", o.trim).set("later", o.later).set("from", o.from).set("upto", o.upto);
      k.set("heard", o.heard).set("flipped", o.flipped).set("further", o.further);
      Json C = Json::array();
      for (const auto& b : o.cuts) { Json one = Json::array(); for (double v : b) one.push(Json(v)); C.push(std::move(one)); }
      k.set("curved", o.curved).set("stale", o.stale).set("cuts", std::move(C));
      k.set("kind", p.kind).set("job", kJobs[p.job]).set("x", p.at.x).set("y", p.at.y).set("z", p.at.z).set("turn", p.turn).set("stays", p.stays);
      S.push(std::move(k));
    }
    Json q = Json::object();
    q.set("curves", s.curves).set("name", s.name).set("output", s.output).set("level", s.level).set("w", s.room.w).set("d", s.room.d).set("h", s.room.h).set("wide", s.room.wide).set("deep", s.room.deep);
    q.set("seatX", s.room.seat.x).set("seatY", s.room.seat.y).set("seatZ", s.room.seat.z).set("seatStays", s.room.seatStays).set("speakers", std::move(S));
    L.push(std::move(q));
  }
  Json j = Json::object();
  j.set("on", fOn).set("now", fNow).set("setups", std::move(L));
  frame::writeFileAtomic(file(fA), j.dump());
}

void SpeakerSet::think() { fAdvice = place::best(setup().room, fRefused); }
void SpeakerSet::changed(bool keep) {
  if (keep) { think(); save(); apply(); }
  if (onChanged) onChanged();
}

// ---- setups
void SpeakerSet::addSetup() {
  if (busy()) return;
  SpeakerSetup s;
  for (int n = 1;; ++n) {
    s.name = "Room " + std::to_string(n);
    if (std::none_of(fSetups.begin(), fSetups.end(), [&](const SpeakerSetup& o) { return o.name == s.name; })) break;
  }
  place::arrange(s.room);
  fSetups.push_back(std::move(s));
  pick((int)fSetups.size() - 1);
}
void SpeakerSet::pick(int i) {
  if (busy() || i < 0 || i >= (int)fSetups.size()) return;
  fNow = i;
  fBefore.clear();
  fRefused.clear();
  fNote.clear();
  changed();
}
void SpeakerSet::rename(const std::string& name) { if (!name.empty()) fSetups[(size_t)fNow].name = name, changed(); }
void SpeakerSet::remove() {
  if (busy()) return;
  fSetups.erase(fSetups.begin() + fNow);
  if (fSetups.empty()) { fSetups.emplace_back(); place::arrange(fSetups[0].room); fOn = false; }
  pick(std::min(fNow, (int)fSetups.size() - 1));
}

// ---- speakers
std::string SpeakerSet::jobName(place::Job j) {
  static const char* const names[] = {"Left", "Right", "Left and right", "Behind, left", "Behind, right", "Bass", "Only tracks sent to it"};
  return names[j];
}
std::string SpeakerSet::title(int i) const {
  const SpeakerSetup& s = setup();
  return !s.speakers[(size_t)i].name.empty() ? s.speakers[(size_t)i].name : jobName(s.room.speakers[(size_t)i].job);
}
std::vector<SpeakerSet::Output> SpeakerSet::outputs() const {
  std::vector<Output> v;
  const std::string main = fA.cards().leader();
  for (const SoundCards::Card& c : fA.cards().cards()) {
    const int n = std::clamp(fA.sound() ? fA.sound()->outsOf(c.uid) : 2, 1, 32);
    for (int k = 0; k < n; ++k) v.push_back({c.uid == main ? "" : c.uid, c.name, k});
  }
  if (v.empty() || !v[0].card.empty()) v.insert(v.begin(), {{"", "Main output", 0}, {"", "Main output", 1}});
  return v;
}
std::string SpeakerSet::outputName(int i) const {
  const SpeakerSetup::One& s = setup().speakers[(size_t)i];
  std::string card = "Main output";
  for (const SoundCards::Card& c : fA.cards().cards()) if (c.uid == (s.card.empty() ? fA.cards().leader() : s.card)) card = c.name;
  return card + ", " + std::to_string(s.out + 1);
}
bool SpeakerSet::clash(int i) const {
  const auto& v = setup().speakers;
  for (size_t k = 0; k < v.size(); ++k) if ((int)k != i && v[k].card == v[(size_t)i].card && v[k].out == v[(size_t)i].out) return true;
  return false;
}
// without speakers every card plays the whole song on its first two outputs, and the main one on the two that are chosen in Settings
bool SpeakerSet::risky(int i) const {
  const SpeakerSetup::One& o = setup().speakers[(size_t)i];
  return place::kind(setup().room.speakers[(size_t)i].kind).least > 0 && wholeSong(o.card, o.out);
}
bool SpeakerSet::wholeSong(const std::string& card, int out) const { return out < 2 || (card.empty() && out / 2 == std::atoi(fA.frame().prefs.text("audio.outPair").c_str())); }
void SpeakerSet::free(SpeakerSetup::One& s, bool risky) const {
  for (const Output& o : outputs()) {
    if (risky && wholeSong(o.card, o.out)) continue;
    const auto& v = setup().speakers;
    if (std::any_of(v.begin(), v.end(), [&](const SpeakerSetup::One& k) { return k.card == o.card && k.out == o.out; })) continue;
    s.card = o.card;
    s.out = o.out;
    return;
  }
  if (!risky) s.out = std::min(31, (int)setup().speakers.size());  // no output is left: it says so, and waits
}
void SpeakerSet::addPair() {
  addOne(place::Left);
  addOne(place::Right);
}
void SpeakerSet::addOne(place::Job job) {
  SpeakerSetup& s = fSetups[(size_t)fNow];
  if (busy() || (int)s.speakers.size() >= kMost) return;
  SpeakerSetup::One o;
  o.id = "s" + std::to_string(fNext++);
  free(o);
  place::Speaker p;
  p.job = job;
  if (job == place::Bass) p.kind = "sub";
  o.from = place::kind(p.kind).from, o.upto = place::kind(p.kind).upto;
  place::Room like = s.room;  // where such a one usually stands, in this room
  like.speakers = {p};
  place::arrange(like);
  p.at = like.speakers[0].at;
  p.turn = std::round(place::aimed(s.room, p.at));
  s.speakers.push_back(std::move(o));
  s.room.speakers.push_back(std::move(p));
  s.level = std::min(s.level, SpeakerSetup::kSafe);  // nobody has heard the new one yet
  fBefore.clear();
  fRefused.clear();
  changed();
}
void SpeakerSet::removeSpeaker(int i) {
  SpeakerSetup& s = fSetups[(size_t)fNow];
  if (busy() || i < 0 || i >= (int)s.speakers.size()) return;
  s.speakers.erase(s.speakers.begin() + i);
  s.room.speakers.erase(s.room.speakers.begin() + i);
  fBefore.clear();
  fRefused.clear();
  changed();
}
void SpeakerSet::edit(const std::function<void(SpeakerSetup&)>& f, bool keep) {
  if (busy()) return;
  SpeakerSetup& s = fSetups[(size_t)fNow];
  const place::Room was = s.room;
  f(s);
  place::Room& r = s.room;
  for (size_t i = 0; i < std::min(was.speakers.size(), r.speakers.size()); ++i) {
    const place::Kind& k = place::kind(r.speakers[i].kind);
    SpeakerSetup::One& o = s.speakers[i];
    if (was.speakers[i].kind != k.id) { o.from = k.from, o.upto = k.upto, o.trim = 0, o.later = 0, o.cuts.clear(), o.curved = o.heard = false; if (risky((int)i)) free(o, true); }
    o.from = std::max(o.from, k.least);
    if (o.upto > 0) o.upto = std::max(o.upto, std::max(30.0, o.from * 1.2));
  }
  const auto in = [&](place::Spot& p, double edge) { p.x = std::clamp(p.x, edge, r.w - edge); p.y = std::clamp(p.y, edge, r.d - edge); };
  r.wide = std::clamp(r.wide, 0.0, r.w - 0.6);
  r.deep = std::clamp(r.deep, 0.0, r.d - 0.6);
  r.seat.x = std::clamp(r.seat.x, 0.3 + r.wide / 2, r.w - 0.3 - r.wide / 2);
  r.seat.y = std::clamp(r.seat.y, 0.3 + r.deep / 2, r.d - 0.3 - r.deep / 2);
  const bool sat = place::apart(was.seat, r.seat) > 1e-6;
  bool other = was.wide != r.wide || was.deep != r.deep || was.w != r.w || was.d != r.d || was.h != r.h;  // no move: nothing to take back
  bool same = was.speakers.size() == r.speakers.size() && place::apart(was.seat, r.seat) < 1e-6 && was.w == r.w && was.d == r.d && was.h == r.h;
  for (size_t i = 0; i < r.speakers.size(); ++i) {
    in(r.speakers[i].at, 0.14);
    other = other || was.speakers[i].kind != r.speakers[i].kind || was.speakers[i].job != r.speakers[i].job || was.speakers[i].stays != r.speakers[i].stays;
    if (sat || place::apart(was.speakers[i].at, r.speakers[i].at) > 1e-6) s.speakers[i].heard = false, s.speakers[i].stale = s.speakers[i].curved;  // measured where it stood before
    same = same && place::apart(was.speakers[i].at, r.speakers[i].at) < 1e-6 && was.speakers[i].turn == r.speakers[i].turn;
  }
  if (!same || other) fRefused.clear();
  if (other) fBefore.clear();
  changed(keep);
}
void SpeakerSet::mark() { if (!busy()) fBefore.push_back(setup().room); }
void SpeakerSet::undo() {
  if (fBefore.empty() || busy()) return;
  SpeakerSetup& s = fSetups[(size_t)fNow];
  s.room = fBefore.back();
  fBefore.pop_back();
  for (SpeakerSetup::One& o : s.speakers) o.heard = false, o.stale = o.curved;
  fRefused.clear();
  changed();
}

// ---- the sound
void SpeakerSet::setOn(bool on) {
  if (busy() || on == fOn || (on && setup().speakers.empty())) return;
  fOn = on;
  if (on) fSetups[(size_t)fNow].output = fA.cards().leader();
  fNote.clear();
  changed();
}
std::string SpeakerSet::why() const {
  if (!fOn) return {};
  if (fA.frame().prefs.flag("audio.bitPerfect")) return "Off while Bit-perfect is on: levels and delays change the sound";
  const std::string& o = setup().output;
  if (!o.empty() && o != fA.cards().leader()) {
    for (const SoundCards::Card& c : fA.cards().cards()) if (c.uid == o) return "Only with " + c.name + " as main output";
    return "Its sound card is not connected";
  }
  return {};
}
double SpeakerSet::limit() const {
  const SpeakerSetup& s = setup();
  double v = s.level;
  for (const SpeakerSetup::One& o : s.speakers) v = std::min(v, place::most(o.watts, o.amp) - o.trim);  // all of them come down, so that they stay equally loud
  return std::clamp(v, -60.0, 0.0);
}
double SpeakerSet::loudest(int i) const {
  const SpeakerSetup::One& o = setup().speakers[(size_t)i];
  if (o.sens <= 0 || o.watts <= 0) return 0;
  const double power = o.amp > 0 ? o.amp : o.watts;  // full scale drives the amplifier as far as it goes
  return place::loudest(o.sens, power, place::nearestEar(setup().room, setup().room.speakers[(size_t)i]), limit() + o.trim);
}
const std::string& SpeakerSet::error(const std::string& id) const {
  static const std::string none, risk = "Without speakers this output plays low notes, too. Give it output 3 or higher";
  for (size_t i = 0; i < setup().speakers.size(); ++i) if (setup().speakers[i].id == id && risky((int)i)) return risk;
  for (const auto& e : fErrors) if (e.first == id) return e.second;
  return none;
}

void SpeakerSet::apply(bool again) {
  if (busy()) return;
  const SpeakerSetup& s = setup();
  std::string l, routes;
  if (fOn && why().empty()) {
    const double level = limit();
    const std::vector<std::string> to = places();
    if (const song::Song* song = fA.arrangement()->song())
      for (const song::Track& t : song->tracks) if (const auto at = std::find(to.begin(), to.end(), t.speaker); at != to.end() && t.kind != "return" && !(t.out.empty() && !t.grp.empty()))
        routes += (routes.empty() ? "{\"track\":" : ",{\"track\":") + Json(t.id).dump() + ",\"bus\":" + std::to_string(at - to.begin()) + "}";
    for (size_t i = 0; i < s.speakers.size(); ++i) {
      const SpeakerSetup::One& o = s.speakers[i];
      if ((fAside && bass(s, i)) || risky((int)i)) continue;
      for (const SoundCards::Card& c : fA.cards().cards()) if (!o.card.empty() && c.uid == o.card && c.uid != fA.cards().leader() && !c.on) fA.cards().setOn(c.uid, true);
      static const double share[7][2] = {{1, 0}, {0, 1}, {0.5, 0.5}, {0.5, 0}, {0, 0.5}, {0.5, 0.5}, {0, 0}};  // those behind you 6 dB softer: a stereo song stays in front
      const double* q = share[s.room.speakers[i].job], db = std::clamp(level + o.trim, -60.0, 0.0);
      l += (l.empty() ? "{\"id\":" : ",{\"id\":") + Json(o.id).dump() + ",\"uid\":" + Json(o.card).dump() + ",\"ch\":" + std::to_string(o.out) + ",\"l\":" + num(q[0], 2) + ",\"r\":" + num(q[1], 2) +
           ",\"db\":" + num(db, 2) + ",\"top\":" + num(db, 2) + ",\"ms\":" + num(o.later, 3) + ",\"lo\":" + num(std::max(o.from, place::kind(s.room.speakers[i].kind).least), 0) + ",\"hi\":" + num(o.upto, 0);
      std::string b;
      for (size_t k = 0; k < to.size(); ++k) if (const Sent w = sent(to[k]); w.l == (int)i || w.r == (int)i)
        b += (b.empty() ? "{\"b\":" : ",{\"b\":") + std::to_string(k) + (w.l == w.r ? ",\"l\":0.5,\"r\":0.5}" : w.l == (int)i ? ",\"l\":1,\"r\":0}" : ",\"l\":0,\"r\":1}");
      l += b.empty() ? "}" : ",\"buses\":[" + b + "]}";
    }
  }
  if (routes != fRoutes || (again && !routes.empty())) {
    fRoutes = routes;
    fA.arrangement()->engine().send("{\"cmd\":\"speakerroutes\",\"list\":" + Json("[" + routes + "]").dump() + "}", nullptr);
  }
  if (l == fSent && !again) { sendCurves(); return; }
  if (l.empty() && !fSentAny) return;
  fSent = l;
  fSentAny = fSentAny || !l.empty();
  fA.arrangement()->engine().send("{\"cmd\":\"speakers\",\"list\":" + Json("[" + l + "]").dump() + "}", [this](const std::string& a) { take(a); });
}
void SpeakerSet::ask() { if (!fSent.empty() && !busy()) fA.arrangement()->engine().send("{\"cmd\":\"speakerstat\"}", [this](const std::string& a) { take(a); }); }
void SpeakerSet::take(const std::string& answer) {
  bool ok = false;
  const Json j = Json::parse(answer, &ok);
  const Json* L = ok ? j.find("speakers") : nullptr;
  if (!L) return;
  struct After { SpeakerSet& s; ~After() { s.sendCurves(); } } after{*this};  // they belong to an output: a card that comes back gets them again
  std::vector<std::pair<std::string, std::string>> v;
  for (const Json& q : L->a) if (q.get("state") != "plays") v.push_back({q.get("id"), q.get("state") == "finding" ? "Finding its place" : q.get("error", "It does not play")});
  if (v == fErrors) return;
  fErrors = std::move(v);
  if (onChanged) onChanged();
}

// ---- a track to one speaker
SpeakerSet::Sent SpeakerSet::sent(const std::string& where) const {
  const int n = (int)setup().speakers.size(), a = std::atoi(where.c_str()) - 1;
  const size_t plus = where.find('+');
  const int b = plus == std::string::npos ? a : std::atoi(where.c_str() + plus + 1) - 1;
  return a >= 0 && a < n && b >= 0 && b < n ? Sent{a, b} : Sent{};
}
std::vector<std::string> SpeakerSet::places() const {
  std::vector<std::string> v;
  if (const song::Song* s = fA.arrangement()->song())
    for (const song::Track& t : s->tracks) if (v.size() < 4 && !t.speaker.empty() && sent(t.speaker).l >= 0 && std::find(v.begin(), v.end(), t.speaker) == v.end()) v.push_back(t.speaker);
  return v;
}
std::string SpeakerSet::sentTo(int i) const {
  std::string v;
  const auto to = places();
  if (const song::Song* s = fA.arrangement()->song())
    for (const song::Track& t : s->tracks) if (const Sent w = sent(t.speaker); (w.l == i || w.r == i) && std::find(to.begin(), to.end(), t.speaker) != to.end()) v += (v.empty() ? "" : ", ") + t.name;
  return v;
}
std::vector<ui::MenuItem> SpeakerSet::items(int track) {
  std::vector<ui::MenuItem> v;
  song::Song* s = fA.arrangement()->song();
  if (!s || track < 0 || track >= (int)s->tracks.size() || setup().speakers.empty()) return v;
  const song::Track& t = s->tracks[(size_t)track];
  const auto to = places();
  const bool inside = t.out.empty() && !t.grp.empty();
  const auto add = [&](const std::string& name, const std::string& where) {
    ui::MenuItem m;
    m.label = name;
    m.check = true;
    m.checked = t.speaker == where;
    m.disabled = !where.empty() && !m.checked && (inside || (to.size() >= 4 && std::find(to.begin(), to.end(), where) == to.end()));
    if (m.disabled) m.sub = inside ? "It is in a group: send the group" : "Four places at most in a song";
    m.run = [this, track, where] {
      song::Song* q = fA.arrangement()->song();
      if (!q) return;
      q->setSpeaker(track, where);
      fA.arrangement()->edited(false);
      if (!where.empty() && !fOn) fA.ui().notify("Speakers are off. Until they are on, this track plays with the rest", 0);
    };
    v.push_back(std::move(m));
  };
  add("With Rest of Song", "");
  v.push_back({"-"});
  const auto& L = setup().speakers;
  for (size_t i = 0; i < L.size(); ++i) add(std::to_string(i + 1) + "  " + title((int)i), std::to_string(i + 1));
  const auto pair = [&](place::Job a, place::Job b, const char* name) {
    const int l = place::first(setup().room, a), r = place::first(setup().room, b);
    if (l >= 0 && r >= 0) add(std::string(name) + " " + std::to_string(l + 1) + " + " + std::to_string(r + 1), std::to_string(l + 1) + "+" + std::to_string(r + 1));
  };
  pair(place::Left, place::Right, "Pair in Front");
  pair(place::BackLeft, place::BackRight, "Pair Behind You");
  return v;
}

// ---- a curve for each speaker
bool SpeakerSet::curved() const { return std::any_of(setup().speakers.begin(), setup().speakers.end(), [](const SpeakerSetup::One& o) { return o.curved; }); }
std::string SpeakerSet::curvesWhy() const {
  if (!setup().curves || !curved()) return {};
  return fA.roomIf() && fA.room().heard() ? "Curves rest while Room correction is on: both would correct twice" : std::string();
}
void SpeakerSet::sendCurves() {
  if (busy()) return;
  std::string l, key;
  if (!fSent.empty() && setup().curves && curvesWhy().empty())
    for (const SpeakerSetup::One& o : setup().speakers) if (!o.cuts.empty()) {
      std::string b;
      for (const auto& c : o.cuts) b += (b.empty() ? "[" : ",[") + num(c[0], 2) + "," + num(c[1], 3) + "," + num(c[2], 3) + "]";
      l += (l.empty() ? "{\"id\":" : ",{\"id\":") + Json(o.id).dump() + ",\"bells\":[" + b + "]}";
    }
  key = l;
  if (!l.empty()) { key += "|" + fSent; for (const auto& e : fErrors) key += "|" + e.first + e.second; }
  if (key == fCurvesSent) return;
  fCurvesSent = key;
  fA.arrangement()->engine().send("{\"cmd\":\"speakerroom\",\"action\":\"set\",\"curves\":" + Json("[" + l + "]").dump() + "}", nullptr);
}
bool SpeakerSet::ready(std::string& input) {
  ui::ArrangeScreen& arr = *fA.arrangement();
  fNote = !fOn ? "Switch speakers on first" : !why().empty() ? why() : arr.playing() ? "Stop song first" : arr.engine().microphone(true) < 0 ? "This computer does not let Fortuan use the microphone" : "";
  if (!fNote.empty()) { if (onChanged) onChanged(); return false; }
  if (fA.sound() && fA.sound()->tone()) fA.sound()->toneOn(false);
  const auto& p = fA.frame().prefs;
  const std::string in = p.text("audio.input");
  input = ",\"ch\":" + std::to_string(std::max(0, std::atoi(p.text("audio.inputChannels").c_str()) - 1)) + (in.empty() ? "" : ",\"uid\":" + Json(in).dump());
  return true;
}
void SpeakerSet::measure() {
  std::string input;
  if (busy() || !ready(input)) return;
  apply();
  fCurving = true;
  const double db = std::clamp(limit() - 12, -60.0, -20.0);
  fA.arrangement()->engine().send("{\"cmd\":\"speakerroom\",\"action\":\"measure\",\"db\":" + num(db, 1) + input + "}", [this](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    if ((ok && yes(j, "ok")) || !fCurving) return;
    fCurving = false;
    fNote = "Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer"));
    if (onChanged) onChanged();
  });
  if (onChanged) onChanged();
}
void SpeakerSet::fetchCurves() {
  fA.arrangement()->engine().send("{\"cmd\":\"speakerroom\"}", [this](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    const Json* L = ok ? j.find("curves") : nullptr;
    if (!L) return;
    int found = 0;
    for (SpeakerSetup::One& o : fSetups[(size_t)fNow].speakers)
      for (const Json& q : L->a) if (q.get("id") == o.id) {
        const Json* b = q.find("bells");
        o.cuts = b ? cutsOf(*b) : std::vector<std::array<double, 3>>();
        o.curved = true;
        o.stale = false;
        ++found;
      }
    fSetups[(size_t)fNow].curves = true;
    fNote = found ? "Each speaker has its own curve" : "No curve came back";
    changed();
  });
}

void SpeakerSet::find(int i) {
  if (busy() || i < 0 || i >= (int)setup().speakers.size()) return;
  auto say = [this](const std::string& s) { fNote = s; if (onChanged) onChanged(); };
  if (!fOn) { say("Switch speakers on first"); return; }
  if (!why().empty()) { say(why()); return; }
  const double db = std::clamp(limit() - 14, -60.0, -6.0);
  fNote.clear();
  fA.arrangement()->engine().send("{\"cmd\":\"speakerfind\",\"id\":" + Json(setup().speakers[(size_t)i].id).dump() + ",\"seconds\":3,\"db\":" + num(db, 1) + "}", [say](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    if (!ok || !yes(j, "ok")) say("No sound: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer")));
  });
  if (onChanged) onChanged();
}

void SpeakerSet::lineUp() {
  if (busy()) return;
  int full = 0;
  for (size_t i = 0; i < setup().speakers.size(); ++i) full += !bass(setup(), i);
  if (full < 2) { fNote = "It takes two speakers that are no subwoofers"; if (onChanged) onChanged(); return; }
  std::string input;
  if (!ready(input)) return;
  fAside = true;
  apply();
  fLining = true;
  fA.arrangement()->engine().send("{\"cmd\":\"speakerline\",\"db\":-20" + input + "}", [this](const std::string& a) {  // and each speaker's own level below that
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    if ((ok && yes(j, "ok")) || !fLining) return;
    fLining = fAside = false;
    fNote = "Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer"));
    apply();
    if (onChanged) onChanged();
  });
  if (onChanged) onChanged();
}
void SpeakerSet::stop() {
  if (!busy()) return;
  fA.arrangement()->engine().send(fCurving ? "{\"cmd\":\"speakerroom\",\"action\":\"stop\"}" : "{\"cmd\":\"cardlinestop\"}", nullptr);
  fLining = fCurving = fAside = false;
  apply();
  if (onChanged) onChanged();
}
void SpeakerSet::event(const Json& j) {
  if (j.get("ev") == "speakerroom") {
    if (!fCurving) return;
    fCurving = false;
    if (yes(j, "ok")) { fetchCurves(); return; }
    std::string who;
    for (size_t i = 0; i < setup().speakers.size(); ++i) if (setup().speakers[i].id == j.get("id")) who = title((int)i);
    fNote = who.empty() ? "Not measured: something changed meanwhile" : "Microphone does not hear " + who + " clearly. Nothing was changed";
    sendCurves();
    if (onChanged) onChanged();
    return;
  }
  if (!fLining) return;
  fLining = fAside = false;
  SpeakerSetup& s = fSetups[(size_t)fNow];
  const Json* L = j.find("speakers");
  if (yes(j, "ok") && L && !L->a.empty()) {
    for (const Json& q : L->a)
      for (SpeakerSetup::One& o : s.speakers) if (o.id == q.get("id")) {
        o.trim = std::clamp(q.getNum("db"), -60.0, 0.0);
        o.later = std::clamp(q.getNum("ms"), 0.0, 500.0);
        o.further = std::max(0.0, q.getNum("at")) * 0.343;
        o.flipped = q.getNum("sign", 1) < 0;
        o.heard = true;
      }
    fNote = "Lined up: they arrive together and equally loud";
    // a subwoofer: as late as its place on the map asks, as loud as the others on average
    double trim = 0, when = 0;
    int n = 0;
    for (size_t i = 0; i < s.speakers.size(); ++i) if (s.speakers[i].heard && !bass(s, i)) trim += s.speakers[i].trim, when += s.speakers[i].later + place::apart(s.room.speakers[i].at, s.room.seat) / 0.343, ++n;
    for (size_t i = 0; n && i < s.speakers.size(); ++i) if (bass(s, i)) {
      s.speakers[i].trim = trim / n;
      s.speakers[i].later = std::clamp(when / n - place::apart(s.room.speakers[i].at, s.room.seat) / 0.343, 0.0, 500.0);
      fNote = "Lined up. Subwoofer set from your map, not measured: the sweep holds too little deep bass";
    }
  } else {
    std::string who;
    for (size_t i = 0; i < s.speakers.size(); ++i) if (s.speakers[i].id == j.get("silent")) who = title((int)i);
    fNote = !j.get("error").empty() ? "Not lined up: " + j.get("error") : who.empty() ? "Nothing heard. Check microphone" : "Microphone does not hear " + who;
  }
  changed();
}

// ---- what to move
std::string SpeakerSet::advised() const {
  const place::Move& m = fAdvice;
  if (!m) return {};
  if (m.what == place::Move::Turn) {
    const double by = std::remainder(m.turn - setup().room.speakers[(size_t)m.speaker].turn, 360);
    return "Turn " + title(m.speaker) + " " + num(std::fabs(by), 0) + "° to point at you";
  }
  const double by = std::max(std::fabs(m.dx), std::fabs(m.dy));
  if (m.what == place::Move::Pair) {
    const std::string who = "Left and right speaker: ";
    return who + (m.dx > 0 ? cm(by) + " outwards, each" : m.dx < 0 ? cm(by) + " inwards, each" : m.dy > 0 ? cm(by) + " away from front wall" : cm(by) + " towards front wall");
  }
  const std::string who = m.what == place::Move::Seat ? "Your seat: " : title(m.speaker) + ": ";
  return who + cm(by) + (m.dx > 0 ? " to the right" : m.dx < 0 ? " to the left" : m.dy > 0 ? " away from front wall" : " towards front wall");
}
void SpeakerSet::accept() {
  if (!fAdvice || busy()) return;
  mark();
  const place::Move m = fAdvice;
  edit([&](SpeakerSetup& s) { s.room = place::moved(s.room, m); });
}
void SpeakerSet::refuse() {
  if (!fAdvice) return;
  fRefused.push_back(fAdvice);
  changed();
}
std::vector<std::string> SpeakerSet::notes() const {
  std::vector<std::string> v;
  const SpeakerSetup& s = setup();
  const place::Room& r = s.room;
  const int l = place::first(r, place::Left), q = place::first(r, place::Right);
  for (size_t i = 0; i < s.speakers.size(); ++i) if (clash((int)i)) { v.push_back(title((int)i) + " shares its output with another speaker"); break; }
  if (l >= 0 && q >= 0) {
    const auto &a = s.speakers[(size_t)l], &b = s.speakers[(size_t)q];
    if (a.heard && b.heard && a.flipped != b.flipped) v.push_back("Left and right push opposite ways. One cable may be reversed");
    if (a.card != b.card) v.push_back("Keep left and right on one sound card");
    if (r.speakers[(size_t)l].kind != r.speakers[(size_t)q].kind) v.push_back("Left and right are different kinds. Two alike give a steadier picture");
  }
  // what the microphone heard against the map: a speaker that computes sounds further away than it stands
  double nearest = 1e9;
  for (size_t i = 0; i < s.speakers.size(); ++i) if (s.speakers[i].heard) nearest = std::min(nearest, place::apart(r.speakers[i].at, r.seat) - s.speakers[i].further);
  double most = 0.25;
  std::string odd;
  for (size_t i = 0; i < s.speakers.size(); ++i) if (s.speakers[i].heard) {
    const double off = s.speakers[i].further + nearest - place::apart(r.speakers[i].at, r.seat);
    if (std::fabs(off) > most) most = std::fabs(off), odd = title((int)i) + " sounds " + cm(off) + (off > 0 ? " further" : " nearer") + " than on the map. Check the map, or it computes inside";
  }
  if (!odd.empty()) v.push_back(odd);
  for (size_t i = 0; i < s.speakers.size(); ++i) if (const auto& o = s.speakers[i]; !bass(s, i) && !o.heard && o.later > 0) { v.push_back("Something moved since they were lined up. Line them up again"); break; }
  for (size_t i = 0; i < s.speakers.size(); ++i) if (const double db = loudest((int)i); db > 100) { v.push_back(title((int)i) + " can reach about " + num(db, 0) + (r.wide > 0 || r.deep > 0 ? " dB for who stands nearest. That harms ears in minutes" : " dB at your seat. That harms ears in minutes")); break; }
  if (const double by = place::rows(r); r.deep > 0 && by > 6) v.push_back("Front row gets about " + num(by, 0) + " dB more than the last. Raise speakers, or add a pair further back and line them up");
  if (!curvesWhy().empty()) v.push_back(curvesWhy());
  for (const SpeakerSetup::One& o : s.speakers) if (o.stale && s.curves) { v.push_back("Something moved since the curves were measured. Measure them again"); break; }
  if (limit() < s.level - 0.05) v.push_back("Held at " + num(limit(), 0) + " dB: an amplifier is stronger than its speaker");
  return v;
}
}  // namespace fn
