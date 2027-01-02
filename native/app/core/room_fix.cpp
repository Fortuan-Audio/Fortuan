// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: room correction, the places and the measuring (core/room_fix.h).
#include "core/room_fix.h"
#include "core/speaker_set.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../dsp/al_base64.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/blind_spots.h"
#include "core/phone_mic.h"
#include "core/sound_page.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "song/engine.h"

namespace fn {
using al::room::Fault;
using al::room::Side;
using al::room::Spot;
using frame::Json;
namespace {
std::string file(AppCore& a) { return a.host().settingsDir() + "/rooms.json"; }
std::string num(double v, int places) { char t[40]; std::snprintf(t, sizeof t, "%.*f", places, v); return t; }
bool yes(const Json& j, const char* k) { const Json* q = j.find(k); return q && q->boolean(); }
std::vector<double> list(const Json* j) {
  std::vector<double> v;
  if (j) for (const Json& x : j->a) v.push_back(x.num());
  return v;
}
Json listJson(const std::vector<double>& v) {
  Json j = Json::array();
  for (double x : v) j.push(std::round(x * 10) / 10);
  return j;
}
// a spot as the engine says it and as rooms.json keeps it
bool readSpot(const Json& j, Spot* s) {
  const Json* L = j.find("side");
  if (!L || L->a.empty()) return false;
  *s = Spot();
  for (const Json& q : L->a) {
    Side x;
    x.db = list(q.find("db"));
    x.clean = list(q.find("clean"));
    if (x.db.size() != (size_t)al::room::kPoints || x.clean.size() != x.db.size()) return false;
    const std::vector<uint8_t> b = al::dsp::fromBase64(q.get("low"));
    const double k = q.getNum("scale") / 32767;
    if (b.size() == 2 * (size_t)al::room::kLowLen)
      for (size_t i = 0; i + 1 < b.size(); i += 2) x.low.push_back((float)(k * (int16_t)(uint16_t)(b[i] | b[i + 1] << 8)));
    x.arriveMs = q.getNum("arriveMs");
    x.clear = q.getNum("clear");
    x.dirt = q.getNum("dirt", -99);
    s->side.push_back(std::move(x));
  }
  s->noise = list(j.find("noise"));
  s->clear = j.getNum("clear");
  s->lateMs = j.getNum("lateMs");
  s->ppm = j.getNum("ppm");
  s->moved = j.getNum("moved");
  s->takes = std::max(1, (int)j.getNum("takes", 1));
  s->fault = Fault::none;
  return true;
}
Json spotJson(const Spot& s) {
  Json j = Json::object(), L = Json::array();
  for (const Side& x : s.side) {
    Json q = Json::object();
    q.set("db", listJson(x.db)).set("clean", listJson(x.clean)).set("arriveMs", std::round(x.arriveMs * 1000) / 1000).set("clear", std::round(x.clear * 10) / 10).set("dirt", std::round(x.dirt * 10) / 10);
    float top = 0;
    for (float v : x.low) top = std::max(top, std::fabs(v));
    if (top > 0) {
      std::vector<int16_t> l;
      for (float v : x.low) l.push_back((int16_t)std::lround(v / top * 32767));
      q.set("low", al::dsp::packInt16(l)).set("scale", (double)top);
    }
    L.push(std::move(q));
  }
  j.set("side", std::move(L)).set("noise", listJson(s.noise)).set("clear", std::round(s.clear * 10) / 10).set("ppm", std::round(s.ppm * 10) / 10).set("moved", std::round(s.moved * 10) / 10).set("takes", s.takes);
  return j;
}
}  // namespace

Spot RoomPlace::spot(int i) const {
  const Take& t = spots[(size_t)i];
  if (t.aim[kAimSpeakers].ok() && t.aim[kAimAway].ok()) return al::room::joined(t.aim[kAimSpeakers], t.aim[kAimAway], t.aim[kAimUp]);
  for (const Spot& s : t.aim) if (s.ok()) return s;
  return t.aim[0];
}

RoomFix::RoomFix(AppCore& app) : fA(app) {
  load();
  frame::CommandDef d;
  d.id = "room.correct";
  d.title = "Room correction";
  d.group = "Live";
  d.keywords = "room measure microphone speakers venue acoustics equalizer calibrate sound check stage";
  d.run = [this] { openRoomWindow(fA); };
  fA.frame().cmds.add(std::move(d));
}

void RoomFix::load() {
  std::string text;
  if (!frame::readFile(file(fA), &text)) return;
  const Json j = Json::parse(text);
  if (const Json* L = j.find("places"))
    for (const Json& q : L->a) {
      RoomPlace p;
      p.name = q.get("name", "Room");
      p.output = q.get("output");
      p.kind = roomKind(q.get("kind")).id;
      p.who = std::clamp((int)q.getNum("who"), 0, 2);
      p.count = std::clamp((int)q.getNum("count", 5), 1, RoomPlace::kMostSpots);
      p.speakers = std::clamp((int)q.getNum("speakers", 2), 1, 2);
      p.target = std::clamp((int)q.getNum("target", 1), 0, 2);
      p.amount = std::clamp(q.getNum("amount", 1), 0.0, 1.0);
      p.timing = yes(q, "timing");
      p.mic = al::room::micKind(q.get("mic")).id;
      p.micName = q.get("micName");
      if (const Json* M = q.find("micCurve")) for (const Json& m : M->a) if (m.a.size() == 2) p.micCurve.at.push_back({m.a[0].num(), m.a[1].num()});
      p.applied = q.get("applied");
      p.loud = q.getNum("loud");
      bool old = false;
      if (const Json* S = q.find("spots"))
        for (size_t k = 0; k < S->a.size(); ++k) {
          const Json& s = S->a[k];
          const size_t at = (size_t)s.getNum("spot", (double)k), aim = (size_t)s.getNum("aim");
          if (at >= p.spots.size() || aim > 2) continue;
          if (s.find("db")) {  // 1.867: one curve for both speakers
            Json one = Json::object(), sides = Json::array();
            sides.push(s);
            one.set("side", std::move(sides)).set("clear", 30);
            old = readSpot(one, &p.spots[at].aim[0]) || old;
          } else readSpot(s, &p.spots[at].aim[aim]);
        }
      if (old) p.speakers = 1;
      refit(p);
      if (old && p.fit.ok) p.applied = line(p), p.loud = p.fit.loud * p.amount;
      if (!p.applied.empty() && !yes(q, "stale")) p.same = line(p);
      fPlaces.push_back(std::move(p));
    }
  fNow = std::min((int)fPlaces.size() - 1, std::max(0, (int)j.getNum("now")));
}

void RoomFix::save() const {
  Json j = Json::object(), L = Json::array();
  for (const RoomPlace& p : fPlaces) {
    Json q = Json::object(), S = Json::array(), M = Json::array();
    for (size_t i = 0; i < p.spots.size(); ++i)
      for (int a = 0; a < 3; ++a)
        if (p.spots[i].aim[a].ok()) S.push(std::move(spotJson(p.spots[i].aim[a]).set("spot", (int)i).set("aim", a)));
    for (const auto& m : p.micCurve.at) {
      Json x = Json::array();
      x.push(m.first);
      x.push(m.second);
      M.push(std::move(x));
    }
    q.set("name", p.name).set("output", p.output).set("kind", p.kind).set("who", p.who).set("count", p.count).set("speakers", p.speakers);
    q.set("target", p.target).set("amount", p.amount).set("timing", p.timing).set("mic", p.mic).set("micName", p.micName).set("micCurve", std::move(M));
    q.set("applied", p.applied).set("stale", differs(p)).set("loud", p.loud).set("spots", std::move(S));
    L.push(std::move(q));
  }
  j.set("now", std::max(0, fNow)).set("places", std::move(L));
  frame::writeFileAtomic(file(fA), j.dump());
}

void RoomFix::refit(RoomPlace& p) const {
  const RoomKind& k = roomKind(p.kind);
  al::room::Options o;
  o.bass = p.target == 0 ? 0 : k.bass;
  o.more = p.target == 2 ? 3 : 0;
  o.tilt = p.target == 0 ? 0 : k.tilt;
  o.detail = k.detail;
  o.boost = k.boost;
  o.first = p.who == 0 ? 2 : 1;
  o.align = p.who < 2;  // a delay is right for one place and wrong for all others
  o.timing = p.timing;
  o.use(al::room::micKind(p.mic), p.micCurve);
  std::vector<Spot> v;
  for (int i = 0; i < p.count; ++i) v.push_back(p.spot(i));
  p.fit = al::room::fit(v, o);
}

// what the engine is told for a place as it is on screen; "" = nothing is measured
std::string RoomFix::line(const RoomPlace& p) const {
  if (!p.fit.ok) return {};
  std::string sides;
  for (const al::room::FitSide& f : p.fit.side) {
    std::string b, h;
    for (const al::room::Bell& x : f.bells) b += (b.empty() ? "[" : ",[") + num(x.hz, 1) + "," + num(x.db * p.amount, 2) + "," + num(x.q, 3) + "]";
    for (double v : f.phase) h += (h.empty() ? "" : ",") + num(v, 3);
    sides += (sides.empty() ? "" : ",") + ("{\"bells\":[" + b + "],\"gain\":" + num(f.gain, 2) + ",\"late\":" + num(f.lateMs, 3) + (h.empty() ? "" : ",\"phase\":[" + h + "]") + "}");
  }
  return ",\"sides\":" + Json("[" + sides + "]").dump() + ",\"trim\":" + num(std::max(-24.0, p.fit.trim * p.amount), 2) + (p.fit.guard > 0 ? ",\"guard\":" + num(p.fit.guard, 1) : "");
}

void RoomFix::changed() {
  send();
  if (onChanged) onChanged();
}
void RoomFix::set(bool keep) {
  if (RoomPlace* p = mine()) refit(*p);
  if (keep) save();
  changed();
}

// ---- the sound
bool RoomFix::on() const { return fA.frame().prefs.flag("room.on"); }
void RoomFix::setOn(bool on) { fA.frame().prefs.set("room.on", Json(on)); }  // its observer calls send()
bool RoomFix::differs(const RoomPlace& p) const { const std::string l = line(p); return p.fit.ok && l != p.applied && l != p.same; }
bool RoomFix::canApply() const { return place() && differs(*place()); }
bool RoomFix::applied() const { return place() && !place()->applied.empty(); }

std::string RoomFix::why() const {
  if (!on() || !applied()) return {};
  if (fA.frame().prefs.flag("audio.bitPerfect")) return "Off while Bit-perfect is on";
  const std::string out = fA.sound() ? fA.sound()->volume().name : std::string();
  if (!place()->output.empty() && out != place()->output) return "Only for " + place()->output;
  return {};
}

void RoomFix::apply() {
  RoomPlace* p = mine();
  if (!canApply()) return;
  p->applied = line(*p);
  p->same.clear();
  p->loud = p->fit.loud * p->amount;
  fPreview = fCompare = false;
  save();
  if (!on()) setOn(true);
  changed();
}
void RoomFix::preview(bool on) {
  if (on == fPreview) return;
  fPreview = on;
  changed();
}
void RoomFix::compare(bool without) {
  if (without == fCompare) return;
  fCompare = without;
  changed();
}

// what is heard at the first spot with this line in the sound (core/blind_spots.h)
void RoomFix::seat(const RoomPlace* p, const std::string& line) {
  std::shared_ptr<const blind::Map> m;
  if (const al::room::Spot s = p ? p->spot(0) : al::room::Spot(); s.ok()) {
    std::vector<std::vector<al::room::Bell>> bells;
    if (line.size() > 1 && line[0] == ',') {
      const Json j = Json::parse(Json::parse("{" + line.substr(1) + "}").get("sides"));
      for (const Json& q : j.a) {
        bells.emplace_back();
        if (const Json* b = q.find("bells")) for (const Json& x : b->a) if (x.a.size() == 3) bells.back().push_back({x.a[0].num(), x.a[1].num(), x.a[2].num()});
      }
    }
    m = std::make_shared<const blind::Map>(blind::map(s, bells));
    if (!m->ok()) m = nullptr;
  }
  blind::here() = m;
}

void RoomFix::send(bool again) {
  std::string l = kNone;
  const RoomPlace* p = place();
  const std::string out = fA.sound() ? fA.sound()->volume().name : std::string();
  if (p && !fA.frame().prefs.flag("audio.bitPerfect") && (p->output.empty() || p->output == out)) {
    const bool draft = fPreview && p->fit.ok;
    if (draft || (on() && !p->applied.empty())) l = draft ? line(*p) : p->applied;
    if (l != kNone && fCompare) l = ",\"sides\":\"[{}]\",\"trim\":" + num(std::clamp(draft ? p->fit.loud * p->amount : p->loud, -24.0, 0.0), 2);
  }
  seat(p && (p->output.empty() || p->output == out) ? p : nullptr, l);
  if (l == fSent && !again) return;
  if (l == kNone && fSent.empty()) return;  // it never had one
  fSent = l;
  fA.arrangement()->engine().send("{\"cmd\":\"roomeq\"" + (l == kNone ? std::string() : l) + "}", nullptr);
  if (SpeakerSet* s = fA.speakersIf()) s->apply();  // the speakers' own curves rest meanwhile
}

// ---- places and settings
void RoomFix::add() {
  stop();
  RoomPlace p;
  if (const RoomPlace* o = place()) p.kind = o->kind, p.who = o->who, p.count = o->count, p.speakers = o->speakers, p.target = o->target, p.timing = o->timing, p.mic = o->mic, p.micName = o->micName, p.micCurve = o->micCurve;
  for (int n = 1;; ++n) {
    p.name = "Room " + std::to_string(n);
    if (std::none_of(fPlaces.begin(), fPlaces.end(), [&](const RoomPlace& o) { return o.name == p.name; })) break;
  }
  fPlaces.push_back(std::move(p));
  pick((int)fPlaces.size() - 1);
}
void RoomFix::pick(int i) {
  if (i < 0 || i >= (int)fPlaces.size()) return;
  stop();
  fNow = i;
  fTrouble.clear();
  fPreview = fCompare = false;
  fChecked = Spot();
  save();
  changed();
}
void RoomFix::rename(const std::string& name) {
  if (fNow < 0 || name.empty()) return;
  mine()->name = name;
  save();
  changed();
}
void RoomFix::remove() {
  if (fNow < 0) return;
  stop();
  fPlaces.erase(fPlaces.begin() + fNow);
  fNow = std::min(fNow, (int)fPlaces.size() - 1);
  fChecked = Spot();
  save();
  changed();
}
void RoomFix::setKind(const std::string& id) {
  if (!mine()) return;
  const int was = roomKind(mine()->kind).group;
  mine()->kind = roomKind(id).id;
  if (const int g = roomKind(id).group; g != was) mine()->who = g ? 2 : 0, mine()->count = 5 + 2 * mine()->who;
  set();
}
void RoomFix::setWho(int w) { if (mine()) mine()->who = std::clamp(w, 0, 2), mine()->count = 5 + 2 * mine()->who, set(); }
void RoomFix::setCount(int n) { if (mine()) mine()->count = std::clamp(n, 1, RoomPlace::kMostSpots), set(); }
void RoomFix::setTarget(int t) { if (mine()) mine()->target = std::clamp(t, 0, 2), set(); }
void RoomFix::setTiming(bool on) { if (mine()) mine()->timing = on, set(); }
void RoomFix::setAmount(double a, bool keep) {
  if (!mine()) return;
  mine()->amount = std::clamp(a, 0.0, 1.0);
  if (keep) save();
  changed();
}
void RoomFix::setSpeakers(int n) {  // what two speakers did says nothing about one
  if (!mine() || std::clamp(n, 1, 2) == mine()->speakers) return;
  mine()->speakers = std::clamp(n, 1, 2);
  resetAll();
}
void RoomFix::setMic(const std::string& id) {
  if (!mine()) return;
  mine()->mic = al::room::micKind(id).id;
  if (mine()->mic != "measure") mine()->micName.clear(), mine()->micCurve = {};
  set();
}
bool RoomFix::setMicFile(const std::string& path) {
  if (!mine()) return false;
  std::string text;
  al::room::Mic m;
  if (!path.empty()) {
    if (frame::readFile(path, &text)) m = al::room::Mic::read(text);
    if (!m.ok()) return false;
  }
  const size_t cut = path.find_last_of("/\\");
  mine()->micName = path.empty() ? "" : path.substr(cut == std::string::npos ? 0 : cut + 1);
  mine()->micCurve = m;
  if (m.ok()) mine()->mic = "measure";
  set();
  return true;
}

// ---- what a spot is worth
bool RoomFix::aims() const { return place() && place()->mic == "shotgun"; }
int RoomFix::takes(int i, int aim) const {
  int n = 0;
  if (place() && i >= 0 && i < RoomPlace::kMostSpots)
    for (int a = 0; a < 3; ++a) if (aim < 0 || aim == a) n += place()->spots[(size_t)i].aim[a].takes * place()->spots[(size_t)i].aim[a].ok();
  return n;
}
int RoomFix::grade(int i) const {
  if (!takes(i)) return 0;
  const Spot s = place()->spot(i);
  return s.clear >= 28 ? 3 : s.clear >= 18 ? 2 : 1;
}
std::string RoomFix::hint(int i) const {
  if (!takes(i)) return {};
  const Spot s = place()->spot(i);
  if (s.moved > 2.5) return "Passes differ. Reset and keep microphone still";
  if (grade(i) == 1) return "Noisy. Measure again, louder or with more passes";
  if (aims() && !place()->spots[(size_t)i].aim[kAimAway].ok()) return "Now aim away from speakers";
  if (i == 0 && place()->who == 0 && std::fabs(s.nearerCm()) > 8) return num(std::fabs(s.nearerCm()), 0) + " cm closer to " + (s.nearerCm() > 0 ? "left" : "right") + " speaker";
  for (const Side& x : s.side) if (x.dirt > -20) return "Speaker distorts. Turn it down";
  return {};
}
int RoomFix::measured() const {
  int n = 0;
  if (place()) for (int i = 0; i < place()->count; ++i) n += takes(i) > 0;
  return n;
}
double RoomFix::spread() const {
  if (measured() < 2 || !place()->fit.ok) return 0;
  double s = 0;
  int n = 0;
  for (const al::room::FitSide& f : place()->fit.side)
    for (int k = 0; k < al::room::kPoints; ++k) if (al::room::pointHz(k) > std::max(40.0, place()->fit.low) && al::room::pointHz(k) < 300) s += f.spread[(size_t)k], ++n;
  return n ? s / n : 0;
}
double RoomFix::worth(double* was) const {
  if (!place() || !place()->fit.ok) return 0;
  if (was) *was = place()->fit.was;
  return place()->fit.holds;
}

// ---- measuring
std::string RoomFix::input() const {
  if (fPhone) return ",\"from\":\"phone\",\"rate\":" + num(fPhone->rate(), 0);
  const auto& p = fA.frame().prefs;
  const std::string in = p.text("audio.input");
  return ",\"ch\":" + std::to_string(std::max(0, std::atoi(p.text("audio.inputChannels").c_str()) - 1)) + (in.empty() ? "" : ",\"uid\":" + Json(in).dump());
}
bool RoomFix::noise() const { return place() && (al::room::micKind(place()->mic).sways || fSways == input()); }
void RoomFix::fail(const std::string& why) {
  if (fPhone) fPhone->quit();
  fMeasuring = false;
  fTrouble = why;
  changed();
}
void RoomFix::measure(int spot, int passes, bool more, RoomAim aim) {
  if (fMeasuring || spot < 0 || spot >= RoomPlace::kMostSpots) return;
  if (!mine()) add();
  fTrouble.clear();
  fLive = RoomLive();
  fLive.spot = spot;
  fLive.aim = aim;
  fLive.passes = std::clamp(passes, 1, 8);
  fMore = more;
  fNew = Spot();
  sweep();
}
void RoomFix::check(int spot) {
  if (fMeasuring || !applied()) return;
  if (!on()) setOn(true);
  if (!why().empty()) return fail(why());
  preview(false);
  compare(false);
  fTrouble.clear();
  fLive = RoomLive();
  fLive.spot = spot;
  fLive.check = true;
  fNew = Spot();
  sweep();
}
void RoomFix::sweep() {
  ui::ArrangeScreen& arr = *fA.arrangement();
  RoomPlace& p = *mine();
  if (arr.playing()) return fail("Stop song first");  // never into a show by itself
  if (fPhone && !fPhone->here()) return fail("Phone is not connected");
  if (!fPhone && arr.engine().microphone(true) < 0) return fail("This computer does not let Fortuan use the microphone");
  const std::string out = fA.sound() ? fA.sound()->volume().name : std::string();
  bool any = false;
  for (int i = 0; i < RoomPlace::kMostSpots; ++i) any = any || takes(i);
  if (!any && !fLive.check) p.output = out;
  else if (out != p.output) return fail("This room was measured on " + p.output);
  if (fA.sound() && fA.sound()->tone()) fA.sound()->toneOn(false);
  fMeasuring = true;
  fLive.step = "quiet";
  fLive.rush = noise();
  fLive.db.assign((size_t)p.speakers, std::vector<double>(al::room::kPoints, NAN));
  arr.engine().send("{\"cmd\":\"roomsweep\",\"db\":" + num(level, 0) + ",\"speakers\":" + std::to_string(p.speakers) + (fLive.rush ? ",\"sound\":\"noise\"" : "") + (fLive.check ? ",\"through\":true" : "") + input() + "}", [this](const std::string& a) {
    bool ok = false;
    const Json j = Json::parse(a, &ok);
    if (ok && yes(j, "ok")) {  // what it heard comes as events
      if (fPhone && fMeasuring) fPhone->record();
      return;
    }
    fail("Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer")));
  });
  changed();
}
void RoomFix::stop() {
  if (!fMeasuring) return;
  if (fPhone) fPhone->quit();
  fMeasuring = false;
  fA.arrangement()->engine().send("{\"cmd\":\"roomstop\"}", nullptr);
  if (fListen) fListen = false, listen(true);
  changed();
}
void RoomFix::resetSpot(int i) {
  if (!mine() || i < 0 || i >= RoomPlace::kMostSpots) return;
  if (fMeasuring && fLive.spot == i) stop();
  mine()->spots[(size_t)i] = {};
  set();
}
void RoomFix::resetAll() {
  if (!mine()) return;
  stop();
  mine()->spots.assign(RoomPlace::kMostSpots, {});
  fTrouble.clear();
  set();
}
void RoomFix::listen(bool on) {
  if (on == fListen) return;
  fListen = on;
  if (fPhone || fMeasuring) return;  // it goes on listening after it
  if (on && fA.arrangement()->engine().microphone(true) < 0) { fListen = false; return; }
  fA.arrangement()->engine().send(on ? "{\"cmd\":\"roomlisten\",\"on\":true" + input() + "}" : "{\"cmd\":\"roomlisten\",\"on\":false}", nullptr);
}

// ---- a phone as microphone
RoomFix::~RoomFix() = default;
bool RoomFix::usePhone(bool on) {
  if (on == !!fPhone) return true;
  if (on && !PhoneMic::possible()) return false;
  stop();
  const bool listened = fListen;
  if (listened) listen(false);
  fPhone.reset();
  if (on) {
    fPhone = std::make_unique<PhoneMic>([this] { fA.host().wakeFromThread(); });
    fPhone->onState = [this] {
      if (!fPhone->here() && fMeasuring) phoneGone();
      changed();
    };
    fPhone->onBroken = [this] { if (fMeasuring) phoneGone(); };
    fPhone->onHeard = [this](const std::vector<uint8_t>& pcm) {
      std::vector<int16_t> v(pcm.size() / 2);
      for (size_t i = 0; i < v.size(); ++i) v[i] = (int16_t)(uint16_t)(pcm[2 * i] | pcm[2 * i + 1] << 8);
      fA.arrangement()->engine().send("{\"cmd\":\"roomheard\",\"pcm\":\"" + al::dsp::packInt16(v) + "\"}", nullptr);
    };
    if (!mine()) add();
    fMicBefore = mine()->mic;
    setMic("phone");
  } else if (mine() && mine()->mic == "phone" && !fMicBefore.empty()) setMic(fMicBefore);
  if (listened) listen(true);
  changed();
  return true;
}
void RoomFix::phoneGone() {
  fA.arrangement()->engine().send("{\"cmd\":\"roomstop\"}", nullptr);
  fail("Phone lost its connection. Measure again");
}
void RoomFix::pump() { if (fPhone) fPhone->pump(); }

void RoomFix::event(const Json& j) {
  if (j.get("ev") == "roomlive") {
    const std::string step = j.get("step");
    if (fMeasuring == (step == "listen")) return;  // a late one
    fLive.step = step;
    fLive.at = (fLive.pass + j.getNum("at")) / fLive.passes;
    fLive.peak = j.getNum("peak", -120);
    fLive.rms = j.getNum("rms", -120);
    if (step == "sweep") fLive.hz = j.getNum("hz"), fLive.speaker = (int)j.getNum("speaker");
    if (const Json* n = j.find("noise")) fLive.noise = list(n);
    if (const Json* n = j.find("new"))
      for (const Json& q : n->a) {
        if (q.a.size() < 3) continue;
        const size_t c = (size_t)q.a[0].num(), from = (size_t)q.a[1].num();
        for (size_t i = 2; c < fLive.db.size() && i < q.a.size() && from + i - 2 < fLive.db[c].size(); ++i) fLive.db[c][from + i - 2] = q.a[i].num();
      }
    if (onLive) onLive();
    return;
  }
  if (!fMeasuring || !mine()) return;  // it was stopped meanwhile
  if (fPhone) fPhone->quit();
  Spot s;
  if (!yes(j, "ok") || !readSpot(j, &s)) {
    const std::string fault = j.get("fault");
    const int side = (int)j.getNum("missing", -1);
    return fail(fault == "clipped" ? "Too loud for microphone. Turn its input down"
                : fault == "quiet" ? "Too much noise. Play it louder, or wait until it is quiet"
                : fault == "gap" ? "Recording had a gap. Measure again"
                : fault == "side" ? std::string(side == 1 ? "Right" : "Left") + " speaker not heard"
                                  : "Nothing heard. Check microphone");
  }
  if (!fLive.rush && std::fabs(j.getNum("sway")) > 3) {  // the second tick much louder or softer than the first: what the tone said is bent
    fSways = input();
    fLive.pass = 0;
    fNew = Spot();
    return sweep();
  }
  fNew.add(s);
  if (++fLive.pass < fLive.passes) return sweep();
  fMeasuring = false;
  if (fLive.check) fChecked = fNew;
  else {
    Spot& at = mine()->spots[(size_t)fLive.spot].aim[fLive.aim];
    if (fMore) at.add(fNew); else at = fNew;
  }
  if (fListen) fListen = false, listen(true);
  set();
}
}  // namespace fn
