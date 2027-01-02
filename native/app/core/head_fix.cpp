// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: headphone correction, the pairs kept and the matching (core/head_fix.h).
#include "core/head_fix.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "core/ui/resources.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "song/engine.h"

namespace fn {
using frame::Json;
using al::room::Bell;
namespace {
std::string file(AppCore& a) { return a.host().settingsDir() + "/headphones.json"; }
std::string num(double v, int places) { char t[40]; std::snprintf(t, sizeof t, "%.*f", places, v); return t; }
std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }
Json matchesJson(const al::head::Matches& m) {
  Json j = Json::object(), s = Json::array();
  for (double v : m.sum) s.push(std::round(v * 100) / 100);
  j.set("rounds", m.rounds).set("sum", std::move(s));
  return j;
}
al::head::Matches readMatches(const Json* j) {
  al::head::Matches m;
  const Json* s = j ? j->find("sum") : nullptr;
  if (!s || s->a.size() != m.sum.size()) return m;
  for (size_t i = 0; i < m.sum.size(); ++i) m.sum[i] = s->a[i].num();
  m.rounds = std::max(0, (int)j->getNum("rounds"));
  return m;
}
void readEars(const Json* j, std::array<double, al::head::kBands> (&v)[2], bool (&has)[2]) {
  for (size_t e = 0; j && e < 2 && e < j->a.size(); ++e) {
    if (j->a[e].a.size() != (size_t)al::head::kBands) continue;
    for (size_t i = 0; i < v[e].size(); ++i) v[e][i] = j->a[e].a[i].num();
    has[e] = true;
  }
}
Json earsJson(const std::array<double, al::head::kBands> (&v)[2], const bool (&has)[2]) {
  Json j = Json::array();
  for (int e = 0; e < 2; ++e) {
    Json a = Json::array();
    if (has[e]) for (double d : v[e]) a.push(std::round(d * 100) / 100);
    j.push(std::move(a));
  }
  return j;
}
}  // namespace

HeadFix::HeadFix(AppCore& app) : fA(app) {
  load();
  frame::CommandDef d;
  d.id = "head.correct";
  d.title = "Headphone correction";
  d.group = "Live";
  d.keywords = "headphones earphones in-ear equalizer calibrate by ear stax sennheiser beyerdynamic";
  d.run = [this] { openHeadWindow(fA); };
  fA.frame().cmds.add(std::move(d));
}

const std::vector<HeadModel>& HeadFix::catalog() {
  if (!fCatalog.empty()) return fCatalog;
  const res::Blob* b = res::find("headphones/opra.tsv");
  if (!b) return fCatalog;
  std::istringstream all(std::string((const char*)b->data, b->size));
  std::string one;
  while (std::getline(all, one)) {
    std::vector<std::string> f;
    std::istringstream in(one);
    std::string part;
    while (std::getline(in, part, '\t')) f.push_back(part);
    if (f.size() != 5) continue;
    std::istringstream n(f[3]);
    n.imbue(std::locale::classic());
    HeadModel m{f[0], f[1], f[2], f[4], 0};
    n >> m.pre;
    fCatalog.push_back(std::move(m));
  }
  return fCatalog;
}

std::vector<int> HeadFix::search(const std::string& words, int most) {
  std::istringstream in(lower(words));
  std::vector<std::string> w;
  for (std::string s; in >> s;) w.push_back(s);
  std::vector<std::pair<size_t, int>> hit;  // shorter names first: the plain model before its many ear tips
  if (!w.empty())
    for (size_t i = 0; i < catalog().size(); ++i) {
      std::string n = lower(fCatalog[i].name());
      std::string tight;  // "dt990" finds "DT 990"
      for (char c : n) if (c != ' ' && c != '-') tight += c;
      if (std::all_of(w.begin(), w.end(), [&](const std::string& s) { return n.find(s) != std::string::npos || tight.find(s) != std::string::npos; }))
        hit.push_back({n.size(), (int)i});
    }
  std::stable_sort(hit.begin(), hit.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  std::vector<int> v;
  for (size_t i = 0; i < hit.size() && (int)i < most; ++i) v.push_back(hit[i].second);
  return v;
}

void HeadFix::load() {
  std::string text;
  if (!frame::readFile(file(fA), &text)) return;
  const Json j = Json::parse(text);
  if (const Json* L = j.find("list"))
    for (const Json& q : L->a) {
      HeadSet s;
      s.model = {q.get("maker"), q.get("model"), q.get("by"), q.get("bands"), q.getNum("pre")};
      s.output = q.get("output");
      s.amount = std::clamp(q.getNum("amount", 1), 0.0, 1.0);
      s.feed = std::clamp(q.getNum("feed", 0.8), 0.0, 1.0);
      s.ears = readMatches(q.find("ears"));
      s.speakers = readMatches(q.find("speakers"));
      readEars(q.find("lavPhones"), s.lav.phones, s.lav.hasPhones);
      readEars(q.find("lavSpeakers"), s.lav.speakers, s.lav.hasSpeakers);
      fSets.push_back(std::move(s));
    }
  fNow = std::min((int)fSets.size() - 1, std::max(0, (int)j.getNum("now")));
  fLevel = std::clamp(j.getNum("level", -34), -60.0, -20.0);
}

void HeadFix::save() const {
  Json j = Json::object(), L = Json::array();
  for (const HeadSet& s : fSets) {
    Json q = Json::object();
    q.set("maker", s.model.maker).set("model", s.model.model).set("by", s.model.by).set("bands", s.model.bands).set("pre", s.model.pre);
    q.set("output", s.output).set("amount", s.amount).set("feed", s.feed).set("ears", matchesJson(s.ears)).set("speakers", matchesJson(s.speakers));
    q.set("lavPhones", earsJson(s.lav.phones, s.lav.hasPhones)).set("lavSpeakers", earsJson(s.lav.speakers, s.lav.hasSpeakers));
    L.push(std::move(q));
  }
  j.set("now", std::max(0, fNow)).set("level", fLevel).set("list", std::move(L));
  frame::writeFileAtomic(file(fA), j.dump());
}

std::string HeadFix::out() const { return fA.sound() ? fA.sound()->volume().name : std::string(); }

void HeadFix::changed() {
  send();
  if (onChanged) onChanged();
}

void HeadFix::add(const HeadModel& m) {
  cancel();
  stopMeasure();
  size_t i = 0;
  while (i < fSets.size() && fSets[i].model.name() != m.name()) ++i;
  if (i == fSets.size()) fSets.push_back({m, out()});
  else fSets[i].model = m;
  fNow = (int)i;
  save();
  if (!on()) setOn(true);
  changed();
}
void HeadFix::pick(int i) {
  if (i < 0 || i >= (int)fSets.size()) return;
  cancel();
  stopMeasure();
  fNow = i;
  save();
  changed();
}
void HeadFix::remove() {
  if (fNow < 0) return;
  cancel();
  stopMeasure();
  fSets.erase(fSets.begin() + fNow);
  fNow = std::min(fNow, (int)fSets.size() - 1);
  save();
  changed();
}
void HeadFix::setAmount(double a, bool keep) {
  if (fNow < 0) return;
  fSets[(size_t)fNow].amount = std::clamp(a, 0.0, 1.0);
  if (keep) save();
  changed();
}
void HeadFix::setFeed(double a, bool keep) {
  if (fNow < 0) return;
  fSets[(size_t)fNow].feed = std::clamp(a, 0.0, 1.0);
  if (keep) save();
  changed();
}
void HeadFix::setWithout(bool on) {
  if (fWithout == on) return;
  fWithout = on;
  changed();
}
void HeadFix::useHere() {
  if (fNow < 0) return;
  fSets[(size_t)fNow].output = out();
  save();
  changed();
}
void HeadFix::clearMatches() {
  if (fNow < 0) return;
  cancel();
  fSets[(size_t)fNow].ears = {};
  fSets[(size_t)fNow].speakers = {};
  save();
  changed();
}

// ---- the sound
bool HeadFix::on() const { return fA.frame().prefs.flag("head.on"); }
void HeadFix::setOn(bool on) { fA.frame().prefs.set("head.on", Json(on)); }  // its observer calls send()

bool HeadFix::cross() const { return fA.frame().prefs.flag("head.cross"); }
void HeadFix::setCross(bool on) { fA.frame().prefs.set("head.cross", Json(on)); }
bool HeadFix::canCompare() const { return (on() || cross()) && set() && why().empty() && !matching(); }

std::string HeadFix::why() const {
  if (!(on() || cross()) || !set()) return {};
  if (fA.frame().prefs.flag("audio.bitPerfect")) return "Off while Bit-perfect is on";
  if (!set()->output.empty() && out() != set()->output) return "Only for " + set()->output;
  return {};
}

std::vector<Bell> HeadFix::modelCurve() const { return set() ? al::head::readBands(set()->model.bands) : std::vector<Bell>(); }
std::vector<Bell> HeadFix::fullCurve() const {
  std::vector<Bell> v = modelCurve();
  if (!set()) return v;
  const auto want = set()->lav.ready() ? set()->lav.wanted() : al::head::wanted(set()->ears, set()->speakers);
  for (const Bell& b : al::head::bellsFor(want)) v.push_back(b);
  if (v.size() > 32) v.resize(32);
  for (Bell& b : v) b.db *= set()->amount;
  return v;
}

// what the engine is told; "" = nothing to do
std::string HeadFix::line(const std::vector<Bell>& v, double cross) const {
  std::string b;
  for (const Bell& x : v) b += (b.empty() ? "[" : ",[") + std::to_string(x.type) + "," + num(x.hz, 1) + "," + num(x.db, 2) + "," + num(x.q, 3) + "]";
  if (b.empty() && cross <= 0) return {};
  const double most = al::head::peakDb(v);
  if (fWithout && !matching()) {  // flat, as loud as with the curve
    const double pre = std::clamp(al::head::loudnessDb(v) - most, -24.0, 0.0);
    return pre > -0.05 ? std::string() : ",\"pre\":" + num(pre, 2);
  }
  return ",\"bands\":" + Json("[" + b + "]").dump() + ",\"pre\":" + num(-std::min(24.0, most), 2) + (cross > 0 ? ",\"cross\":" + num(cross, 3) : "");
}

void HeadFix::send(bool again) {
  std::string l = kNone;
  const HeadSet* s = set();
  const bool mayBe = s && !fA.frame().prefs.flag("audio.bitPerfect");
  if (matching()) {  // on them: the model's curve only, what the ears add is being found. On speakers: nothing
    if (mayBe && !fOnSpeakers) l = line(modelCurve());
  } else if (mayBe && (on() || cross()) && (s->output.empty() || s->output == out())) l = line(on() ? fullCurve() : std::vector<Bell>(), cross() ? 0.4 * s->feed : 0);
  if (l.empty()) l = kNone;
  if (l == fSent && !again) return;
  if (l == kNone && fSent.empty()) return;  // it never had one
  fSent = l;
  fA.arrangement()->engine().send("{\"cmd\":\"headeq\"" + (l == kNone ? std::string() : l) + "}", nullptr);
}

// ---- matching by ear
void HeadFix::tone() {
  fA.arrangement()->engine().send("{\"cmd\":\"headtone\",\"on\":true,\"band\":" + std::to_string(band()) + ",\"gain\":" + num(fGain, 1) + ",\"db\":" + num(fLevel, 1) + "}", nullptr);
}
std::string HeadFix::begin(bool speakers) {
  if (!set()) return "Choose headphones first";
  stopMeasure();
  if (fA.arrangement()->playing()) return "Stop song first";  // never into a show by itself
  if (speakers && !set()->ears.rounds) return "Match on headphones first";
  if (fA.sound() && fA.sound()->tone()) fA.sound()->toneOn(false);
  fOnSpeakers = speakers;
  fOrder.clear();
  for (int i = 0; i < al::head::kBands; ++i) if (i != al::head::kRef) fOrder.push_back(i);
  fChance = (unsigned)std::chrono::steady_clock::now().time_since_epoch().count() | 1;
  const auto next = [this] { fChance ^= fChance << 13; fChance ^= fChance >> 17; fChance ^= fChance << 5; return fChance; };
  for (size_t i = fOrder.size(); i > 1; --i) std::swap(fOrder[i - 1], fOrder[next() % i]);
  fRound = {};
  fStep = 0;
  fGain = (int)(next() % 13) - 6;  // never starts where it ended last
  send();
  tone();
  if (onChanged) onChanged();
  return {};
}
void HeadFix::nudge(double db) {
  if (!matching()) return;
  fGain = std::clamp(fGain + db, -30.0, 24.0);
  tone();
  if (onChanged) onChanged();
}
void HeadFix::louder(double db) {
  fLevel = std::clamp(fLevel + db, -60.0, -20.0);
  if (matching()) tone();
  if (onChanged) onChanged();
}
void HeadFix::same() {
  if (!matching()) return;
  fRound[(size_t)band()] = fGain;
  if (++fStep < steps()) {
    fChance ^= fChance << 13; fChance ^= fChance >> 17; fChance ^= fChance << 5;
    fGain = (int)(fChance % 13) - 6;
    tone();
    if (onChanged) onChanged();
    return;
  }
  HeadSet& s = fSets[(size_t)fNow];
  (fOnSpeakers ? s.speakers : s.ears).add(fRound);
  cancel();
  save();
  changed();
}
void HeadFix::cancel() {
  if (!matching()) return;
  fStep = -1;
  fA.arrangement()->engine().send("{\"cmd\":\"headtone\",\"on\":false}", nullptr);
  changed();
}

// ---- measuring with a microphone at the ear
std::string HeadFix::measure(int ear, bool speakers) {
  if (!set()) return "Choose headphones first";
  if (measuring()) return "Measuring already";
  cancel();
  auto& engine = fA.arrangement()->engine();
  if (fA.arrangement()->playing()) return "Stop song first";
  if (engine.microphone(true) < 0) return "This computer does not let Fortuan use the microphone";
  if (fA.sound() && fA.sound()->tone()) fA.sound()->toneOn(false);
  fEar = ear ? 1 : 0;
  fEarSpeakers = speakers;
  fMeasureTrouble.clear();
  const auto& p = fA.frame().prefs;
  const std::string in = p.text("audio.input");
  // headphones: one sweep on both sides, the microphone's ear hears it. Speakers: left, then right; the near one counts
  engine.send("{\"cmd\":\"roomsweep\",\"db\":" + std::string(speakers ? "-20" : "-30") + ",\"speakers\":" + (speakers ? "2" : "1") + ",\"ch\":" +
                  std::to_string(std::max(0, std::atoi(p.text("audio.inputChannels").c_str()) - 1)) + (in.empty() ? "" : ",\"uid\":" + Json(in).dump()) + "}",
              [this](const std::string& a) {
                bool ok = false;
                const Json j = Json::parse(a, &ok);
                const Json* yes = ok ? j.find("ok") : nullptr;
                if (yes && yes->b) return;  // what it heard comes as an event
                fEar = -1;
                fMeasureTrouble = "Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer"));
                if (onChanged) onChanged();
              });
  if (onChanged) onChanged();
  return {};
}
void HeadFix::event(const Json& j) {
  if (!measuring() || j.get("ev") != "roomsweep") return;
  const int ear = fEar;
  fEar = -1;
  const Json* yes = j.find("ok");
  const Json* sides = j.find("side");
  const size_t side = fEarSpeakers ? (size_t)ear : 0;
  const Json* db = sides && sides->a.size() > side ? sides->a[side].find("db") : nullptr;
  const std::string fault = j.get("fault");
  // the far speaker may be too weak at this ear: only the near one is used
  const bool heard = (yes && yes->b) || (fault == "side" && (size_t)j.getNum("missing", -1) != side);
  if (!heard || !db || !set()) {
    fMeasureTrouble = fault == "clipped" ? "Too loud for microphone. Turn its input down" : fault == "quiet" ? "Too quiet. Turn volume up" : fault == "gap" ? "Recording had a gap. Measure again" : "Nothing heard. Check microphone";
  } else {
    std::vector<double> v;
    for (const Json& x : db->a) v.push_back(x.num());
    al::head::Lav& l = fSets[(size_t)fNow].lav;
    (fEarSpeakers ? l.speakers : l.phones)[ear] = al::head::bandsOf(v);
    (fEarSpeakers ? l.hasSpeakers : l.hasPhones)[ear] = true;
    save();
  }
  changed();
}
void HeadFix::stopMeasure() {
  if (!measuring()) return;
  fEar = -1;
  fA.arrangement()->engine().send("{\"cmd\":\"roomstop\"}", nullptr);
  if (onChanged) onChanged();
}
void HeadFix::clearMeasures() {
  if (fNow < 0) return;
  stopMeasure();
  fSets[(size_t)fNow].lav = {};
  fMeasureTrouble.clear();
  save();
  changed();
}
}  // namespace fn
