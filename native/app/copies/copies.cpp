// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "copies/copies.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>

#include "../instruments/pcopy_map.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/library.h"
#include "devices/catalog.h"
#include "devices/main_dials.h"
#include "devices/plug_face.h"
#include "devices/song_link.h"
#include "files/audio.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"
#include "scene.h"
#include "song/knobs.h"
#include "song/shape.h"
#include "song/song.h"

namespace fn::copies {
using fm::Value;
using song::Song;
namespace fs = std::filesystem;

namespace {
constexpr double kRate = 48000, kLead = .25, kGap = .1;  // seconds before the first note, and of silence between two
bool gBusy = false;

std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
std::string lower(std::string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
Value nums(const std::vector<double>& v) {
  std::vector<Value> o;
  for (double x : v) o.push_back(Value::num(std::round(x * 1e6) / 1e6));
  return fm::makeArr(std::move(o));
}
double slot(const Plan& p) { return p.held + p.rel + kGap; }

struct Recipe { const char *plug, *dials; };
const Recipe kRecipes[] = {
#define RECIPE(a, b) {a, b},
#include "copies/recipes.inc"
#undef RECIPE
};

Dial dialOf(const dev::ParamDef& q, double now, bool plug) {
  Dial o;
  o.d.k = q.k;
  o.d.label = q.label;
  // a plug-in's own numbers are 0 to 1 and its words for them are only known while it is there: its copy says percent
  o.d.unit = plug ? "%" : q.unit;
  o.d.lo = plug ? 0 : q.lo;
  o.d.hi = plug ? 100 : q.hi;
  o.d.log = !plug && q.log;
  o.d.def = std::clamp(plug ? now * 100 : now, o.d.lo, o.d.hi);
  if (q.count) o.steps = std::clamp((int)std::lround(q.hi - q.lo) + 1, 2, kSteps);
  return o;
}
// not worth a recording: they only say how loud or how high, or the copy has its own
bool dull(const std::string& label) {
  const std::string s = lower(label);
  for (const char* w : {"bypass", "output", "volume", " vol", "gain", "level", "pan", "tun", "pitch", "fine", "coarse", "master", "main ", "transpose", "bend", "midi", "polyphony", "voices", "octave", "semi", "preset", "program"}) if (s.find(w) != std::string::npos) return true;
  return false;
}
}  // namespace

double Dial::place(double v) const {
  v = std::clamp(v, d.lo, d.hi);
  return d.log ? std::log(v / d.lo) / std::log(d.hi / d.lo) : (v - d.lo) / (d.hi - d.lo);
}
double Dial::value(double at) const { return d.log ? d.lo * std::pow(d.hi / d.lo, at) : d.lo + (d.hi - d.lo) * at; }

std::vector<Run> runsOf(const Plan& p) {
  std::vector<Run> out;
  const size_t D = p.dials.size();
  Run base;
  for (const Dial& d : p.dials) base.at.push_back(d.place(d.d.def));
  out.push_back(base);
  Run soft = base;
  soft.vel = .3;
  soft.keeps = p.full || p.whole;
  out.push_back(soft);
  if (p.whole) {  // playing it, not only hearing the song again: more touches, each with its own sound (.3 and .8 are there)
    static const double more[] = {1.0, .55, .15, .68, .42, .9};
    for (int i = 0; i < kDetails[std::clamp(p.detail, 0, kDetailCount - 1)].touches - 2; ++i) { Run r = base; r.vel = more[i]; out.push_back(r); }
  }
  for (size_t i = 0; i < D; ++i)
    for (int s = 0; s < p.dials[i].steps; ++s) {
      Run r = base;
      r.at[i] = s / double(p.dials[i].steps - 1);
      if (std::fabs(r.at[i] - base.at[i]) < .06) continue;  // that is where it stands: recorded already
      r.keeps = p.full || s == 0 || s == p.dials[i].steps - 1;
      out.push_back(r);
    }
  for (size_t v = 0; v < p.versions.size(); ++v) {
    Run r = base;
    r.version = (int)v + 1;  // it stands where the kept dials stand: turning them goes on from it
    out.push_back(r);
  }
  // several dials at once, spread evenly: a dial does something else when the others stand elsewhere
  static const double step[5] = {.8566748838545029, .733891856627126, .6287067210378087, .5385972572236101, .4614016778604};
  // the places the song itself goes to come first, in the room of the evenly spread ones: no more runs than without them
  const int most = D > 1 ? (int)std::min<size_t>(16, 4 * D) : 0;
  int own = 0;
  if (!p.used.empty() && D) {
    std::vector<std::vector<double>> have;
    for (const Run& r : out) if (!r.version) { have.push_back(r.at); have.back().push_back(r.vel); }
    for (std::vector<double>& x : al::pcopy::farthest(have, p.used, D > 1 ? most - 4 : 4, .05)) {
      Run r;
      r.vel = x.back();
      x.pop_back();
      r.at = std::move(x);
      r.keeps = p.full;
      r.together = true;
      out.push_back(r);
      ++own;
    }
  }
  if (D > 1)
    for (size_t n = 1; (int)n <= most - own; ++n) {
      Run r;
      for (size_t i = 0; i < D; ++i) r.at.push_back(std::fmod(.5 + step[i] * (double)n, 1.0));
      r.vel = .3 + .6 * std::fmod(.5 + step[4] * (double)n, 1.0);
      r.keeps = p.full;
      r.together = true;
      out.push_back(r);
    }
  return out;
}

std::vector<std::vector<double>> usedPlaces(const Song& S, int ti, const std::vector<Dial>& dials) {
  std::vector<std::vector<double>> out;
  if (ti < 0 || ti >= (int)S.tracks.size() || !S.tracks[(size_t)ti].read || dials.empty()) return out;
  const Value T = S.value().get("tracks"), off = S.value().get("pautoOff"), C = S.trackValue(ti).get("clips");
  const bool plug = dev::songPlug(S.trackValue(ti).get("inst")).isObj();
  struct L { const std::vector<song::Pt>* pts = nullptr; song::Knob k; };
  std::vector<L> lanes(dials.size());
  bool any = false;
  for (size_t i = 0; i < dials.size(); ++i) {
    const std::string pid = "i:" + S.tracks[(size_t)ti].id + ":" + dials[i].d.k;
    const auto l = S.pauto.find(pid);
    if (l == S.pauto.end() || l->second.empty() || fm::scene::truthy(off.get(pid))) continue;
    if (!(lanes[i].k = song::findKnob(T, pid))) continue;
    lanes[i].pts = &l->second;
    any = true;
  }
  if (!any) return out;
  for (size_t c = 0; c < C.size(); ++c) {
    const Value one = C.at(c), N = one.get("notes");
    if (fm::scene::truthy(one.get("mute")) || !N.size()) continue;
    const double a = one.get("start").num(), len = one.get("len").num();
    double touch = 0;
    for (size_t k = 0; k < N.size(); ++k) touch += N.at(k).get("v").isNum() ? std::clamp(N.at(k).get("v").num(), 0., 1.) : .8;
    const int n = std::clamp((int)std::lround(len * 2), 2, 64);
    for (int q = 0; q < n && out.size() < 2000; ++q) {
      std::vector<double> x;
      for (size_t i = 0; i < dials.size(); ++i) {
        if (!lanes[i].pts) { x.push_back(dials[i].place(dials[i].d.def)); continue; }
        const double v = std::clamp(song::ptsAt(*lanes[i].pts, a + len * (q + .5) / n, lanes[i].k.base()), 0., 1.);
        x.push_back(plug ? v : dials[i].place(lanes[i].k.real(v)));
      }
      x.push_back(touch / (double)N.size());
      out.push_back(std::move(x));
    }
  }
  return out;
}

Size sizeOf(const Plan& p) {
  Size s;
  for (const Run& r : runsOf(p)) { ++s.runs; s.kept += r.keeps; }
  // 16 bits, two sides, packed without loss to about six tenths; the map to about half
  s.bytes = s.kept * (double)p.notes.size() * p.held * kRate * 4 * .6 + s.runs * (double)p.notes.size() * al::pcopy::kCell * 2 * .5;
  s.seconds = s.runs * (kLead + (double)p.notes.size() * slot(p));
  return s;
}
std::string sizeText(double b) {
  char t[32];
  if (b >= 1e9) std::snprintf(t, sizeof t, "%.1f GB", b / 1e9);
  else if (b >= 1e7) std::snprintf(t, sizeof t, "%d MB", (int)std::lround(b / 1e6));
  else std::snprintf(t, sizeof t, "%.1f MB", b / 1e6);
  return t;
}

std::vector<Dial> dialsOf(const Song& S, int ti) {
  if (ti < 0 || ti >= (int)S.tracks.size()) return {};
  return part::dialsOfDevice(S, ti, S.trackValue(ti).get("inst"), "");
}
std::vector<Dial> part::dialsOfDevice(const Song& S, int ti, const Value& I, const std::string& fx) {
  std::vector<Dial> out;
  const Value T = S.value().get("tracks"), P = dev::songPlug(I);
  const bool plug = P.isObj();
  const dev::DeviceDef* def = dev::defOf(I, fx.empty());
  if (!def) return out;
  const std::string id = S.tracks[ti].id;
  std::vector<std::pair<int, Dial>> all;
  std::vector<std::string> words;
  if (plug) {
    const std::string name = lower(text(P.get("name")));
    for (const Recipe& r : kRecipes)
      if (words.empty() && name.find(r.plug) != std::string::npos)
        for (std::string s = r.dials; !s.empty();) { const size_t e = s.find('|'); words.push_back(s.substr(0, e)); s = e == std::string::npos ? "" : s.substr(e + 1); }
    if (words.empty()) words = {"cutoff", "vcf freq", "filter 1 freq", "filter freq", "flt freq", "wt pos", "env 1 attack", "attack", "env att", "env 1 release", "release", "env rel", "resonance", "vcf reso", "filter 1 res", "macro 1", "macro 2", "macro 3", "macro 4", "brightness", "tone", "shape"};
  }
  const dev::MainDials& M = dev::mainDials(*def);
  const std::vector<std::string> mod = song::modulatedPids(T);
  std::map<std::string, std::string> part;  // a plug-in's dials are named without the part they are in
  if (plug)
    for (const dev::Tab& t : def->tabs)
      if (t.name.rfind("Main", 0) != 0) {
        std::string g = t.name;  // "Filter 1 2" is the second page of "Filter 1"
        const size_t n = g.size();
        if (n > 3 && g[n - 2] == ' ' && isdigit((unsigned char)g[n - 1]) && isdigit((unsigned char)g[n - 3])) g.resize(n - 2);
        for (const dev::Section& c : t.sections) for (const std::string& k : c.params) part[k] = g;
      }
  // "Filter 1" + "2 Freq" is Filter 2 Freq: such a tab holds several of its kind, and the dial says which
  const auto named = [&](const dev::ParamDef& q) {
    std::string g = part.count(q.k) ? part[q.k] : "";
    if (g.empty() || lower(q.label).find(lower(g)) != std::string::npos) return q.label;
    const size_t n = g.size();
    if (n > 2 && g[n - 2] == ' ' && isdigit((unsigned char)g[n - 1]) && isdigit((unsigned char)q.label.c_str()[0])) g.resize(n - 2);
    return g + " " + q.label;  // "VCF Freq", not "Freq"
  };
  std::map<std::string, size_t> first;  // the best dial for each word, not four attacks: "Filter 1 Freq" before "Delay 1 Filter 1 Freq"
  if (plug)
    for (size_t w = 0; w < words.size(); ++w) {
      std::pair<size_t, const dev::ParamDef*> best{1u << 30, nullptr};
      for (const dev::ParamDef& q : def->params) {
        const std::string l = lower(named(q));
        const size_t f = l.find(words[w]);
        if (f == std::string::npos || dull(l) || first.count(q.k)) continue;
        if (const size_t s = l.size() + (f ? 1000 : 0); s < best.first) best = {s, &q};
      }
      if (best.second) first[best.second->k] = w;
    }
  int at = 0;
  for (const dev::ParamDef& q : def->params) {
    ++at;
    if (q.hi <= q.lo || q.k == "og") continue;
    const std::string full = named(q);
    const std::string pid = (fx.empty() ? "i:" + id : "f:" + id + ":" + fx) + ":" + q.k;
    const song::Knob k = song::findKnob(T, pid);
    if (!k) continue;
    int rank = 1000 + at;
    const auto lane = S.pauto.find(pid);
    if ((lane != S.pauto.end() && !lane->second.empty()) || std::count(mod.begin(), mod.end(), pid)) rank = at;
    else if (dull(full)) rank = 5000 + at;
    else if (plug) { if (const auto f = first.find(q.k); f != first.end()) rank = 100 + (int)f->second; }
    else if (q.k == M.a) rank = 100;
    else if (q.k == M.b) rank = 101;
    else { const std::string l = lower(q.label); if (l == "attack") rank = 110; else if (l == "release") rank = 111; else if (l == "resonance") rank = 112; }
    all.push_back({rank, dialOf(q, plug ? (k.known ? k.value : q.def) : k.value, plug)});
    all.back().second.d.label = full;
  }
  std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.first < b.first; });
  for (auto& [r, d] : all) out.push_back(std::move(d));
  return out;
}

// the notes the track plays, at most kMostNotes of them, spread over all; or, for the whole keyboard, every kEvery-th key
std::vector<int> notesOf(const Song& S, int ti, bool whole, int detail) {
  if (ti < 0 || ti >= (int)S.tracks.size()) return {};
  std::set<int> used;
  const Value t = S.trackValue(ti), C = t.get("clips");
  for (size_t i = 0; i < C.size(); ++i) { const Value n = C.at(i).get("notes"); for (size_t k = 0; k < n.size(); ++k) if (n.at(k).get("p").isNum()) used.insert(std::clamp((int)std::lround(n.at(k).get("p").num()), 0, 127)); }
  if (whole) {  // any key is at most half a step from a recording
    const int every = kDetails[std::clamp(detail, 0, kDetailCount - 1)].every;
    int a = kLow, b = kHigh;
    while (!used.empty() && a > *used.begin() + every / 2) a -= every;
    while (!used.empty() && b < *used.rbegin() - every / 2) b += every;
    std::vector<int> o;
    for (int p = std::max(0, a); p <= std::min(127, b); p += every) o.push_back(p);
    return o;
  }
  bool changes = false;  // an arpeggiator or a chord plays notes that are not in the clips
  for (const song::Fx& f : S.tracks[ti].fx) { const dev::DeviceDef* d = dev::Catalog::get().fx(f.type); changes = changes || (f.on && d && d->midi); }
  if (changes && !used.empty()) { const int a = std::max(0, *used.begin() - 12), b = std::min(127, *used.rbegin() + 12); for (int p = a; p <= b; p += 4) used.insert(p); }
  std::vector<int> v(used.begin(), used.end()), o;
  if ((int)v.size() <= kMostNotes) return v;
  for (int i = 0; i < kMostNotes; ++i) o.push_back(v[(size_t)std::lround(i * double(v.size() - 1) / (kMostNotes - 1))]);
  return o;
}
bool hasNotes(const Song& S, int ti) { return !notesOf(S, ti, false).empty(); }

bool canCopy(const Song& S, int ti, std::string* why) {
  auto no = [why](const char* s) { if (why) *why = s; return false; };
  if (ti < 0 || ti >= (int)S.tracks.size() || S.tracks[ti].bus || S.tracks[ti].group) return no("Only for tracks with an instrument");
  const Value I = S.trackValue(ti).get("inst");
  if (!I.isObj() || !I.get("preset").isStr()) return no("Only for tracks with an instrument");
  if (S.tracks[ti].frozen || S.isCopy(ti)) return no("Track is frozen already");
  const std::string p = text(I.get("preset"));
  for (const char* k : {"vxsyn", "vxkit", "thrt"}) if (p == k) return no("This instrument listens or sings, so a copy can't hold it");
  return true;
}

Plan planFor(const Song& S, int ti, bool full, bool whole) {
  Plan p;
  const Value I = S.trackValue(ti).get("inst"), P = dev::songPlug(I);
  p.track = S.tracks[ti].id;
  p.inst = I;
  p.plug = text(P.get("key"));
  const dev::DeviceDef* d = dev::defOf(I, true);
  p.name = P.isObj() ? text(P.get("name")) : d ? d->name : "Instrument";
  p.color = d ? d->color : 0xff5f8fd8;  // colour: the copy keeps its instrument's
  p.full = full;
  p.whole = whole;
  p.notes = notesOf(S, ti, whole);
  p.dials = dialsOf(S, ti);
  if (p.dials.size() > kStartDials) p.dials.resize(kStartDials);
  return p;
}

bool busy() { return gBusy; }
bool part::claim(bool on) {
  if (on && gBusy) return false;
  gBusy = on;
  return true;
}
void part::endRehearsal(AppCore& app) {
  Song* S = rest::songOf(app);
  if (!S || S->bare.expired() || !app.arrangement()) return;
  S->bare.reset();
  app.arrangement()->sendAgain();
}
void part::plugState(AppCore& app, const std::string& plug, const std::string& state) {
  if (state.empty()) return;
  app.plugins().load(plug, state, [](std::string) {});
  if (Song* S = rest::songOf(app)) S->setPlugState(plug, state, true);
}

// ---------------------------------------------------------------------------------------------------- the recording
struct Work {
  Plan p;
  std::vector<Run> runs;
  std::function<void(double, double)> step;
  std::function<void(std::string)> end;
  size_t next = 0, read = 0;                 // runs that were started, and measured
  bool stopped = false, ended = false;
  std::string wrong;
  double began = 0;
  bool warm = false;                         // a plug-in has played once: some take their settings only while they play
  std::string state;                         // the plug-in's settings that are copied: recording turns the one that is in the song
  fm::Value stands;                          // the track's instrument while it records: a version may stand there, not the sound it starts from
  std::string was;                           // and as it stood when the recording began: back to that when nothing comes of it
  struct Out { std::vector<float> map; std::shared_ptr<files::Pcm> pcm; std::string flac; double gain = 1; std::vector<double> loops; };
  std::vector<Out> out;
};
namespace {
double nowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// a plug-in plays its own recording: its dials were turned for it
void asItWas(AppCore& app, const std::shared_ptr<Work>& w) { part::plugState(app, w->p.plug, w->state); }
void finish(AppCore& app, const std::shared_ptr<Work>& w, std::string why) {
  if (w->ended) return;
  w->ended = true;
  gBusy = false;
  if (app.arrangement()) app.arrangement()->making("");
  if (!why.empty()) { w->state = w->was; asItWas(app, w); }
  w->end(why);
}

// one recorded run: every note measured, and its sound kept if it is one of those
bool measureRun(const std::string& file, const Plan& p, const Run& r, Work::Out& o, std::string& err) {
  files::Pcm in;
  if (!files::readAudio(file, in, err)) return false;
  if (in.R.empty()) in.R = in.L;
  const size_t n = (size_t)std::lround((p.held + p.rel) * in.sr), h = (size_t)std::lround(p.held * in.sr);
  in.L.resize(std::max(in.L.size(), (size_t)((kLead + (double)p.notes.size() * slot(p)) * in.sr) + 8), 0.f);
  in.R.resize(in.L.size(), 0.f);
  al::pcopy::Meter m(in.sr);
  float cell[al::pcopy::kCell];
  auto keep = std::make_shared<files::Pcm>();
  keep->sr = in.sr;
  float peak = 0;
  for (size_t i = 0; i < p.notes.size(); ++i) {
    const size_t a = (size_t)std::lround((kLead + (double)i * slot(p)) * in.sr);
    const float *l = in.L.data() + a, *q = in.R.data() + a;
    m.measure(l, q, n, p.held, p.rel, cell);
    for (float v : cell) o.map.push_back((float)(v * al::pcopy::kMapScale));
    if (!r.keeps) continue;
    const al::pcopy::Loop lp = al::pcopy::findLoop(l, q, h);
    o.loops.push_back((double)lp.from / in.sr);
    o.loops.push_back((double)lp.to / in.sr);
    keep->L.insert(keep->L.end(), l, l + h);
    keep->R.insert(keep->R.end(), q, q + h);
  }
  if (!r.keeps) return true;
  for (auto* c : {&keep->L, &keep->R}) for (float v : *c) peak = std::max(peak, std::fabs(v));
  if (peak > 1e-6f) {
    o.gain = peak / .98;
    for (auto* c : {&keep->L, &keep->R}) for (float& v : *c) v = (float)(v / o.gain);
  }
  o.flac = files::encodeFlac(*keep, 16);
  o.pcm = keep;
  return true;
}

void place(AppCore& app, const std::shared_ptr<Work>& w) {  // everything is measured: into the song
  Song* S = rest::songOf(app);
  const int ti = S ? S->trackIndex(w->p.track) : -1;
  if (ti < 0) { finish(app, w, "the track is gone"); return; }
  if (!S->trackValue(ti).get("inst").sameNode(w->stands)) { finish(app, w, "the instrument changed meanwhile"); return; }
  const Plan& p = w->p;
  std::string err;
  std::vector<Value> runs;
  std::vector<float> map;
  for (size_t i = 0; i < w->runs.size(); ++i) {
    const Run& r = w->runs[i];
    Work::Out& o = w->out[i];
    map.insert(map.end(), o.map.begin(), o.map.end());
    std::vector<double> at = r.at;
    at.push_back(r.vel);
    for (size_t v = 0; v < p.versions.size(); ++v) at.push_back(r.version == (int)v + 1 ? 1 : 0);
    fm::ObjBuilder b;
    b.set(fm::key("x"), nums(at));
    if (o.pcm) {
      const std::string buf = S->addAudio(o.pcm->L, o.pcm->R, o.pcm->sr, err, std::move(o.flac));
      if (buf.empty()) { finish(app, w, err); return; }
      b.set(fm::key("buf"), Value::str(buf));
      b.set(fm::key("g"), Value::num(o.gain));
      b.set(fm::key("lp"), nums(o.loops));
      o.pcm.reset();
    }
    runs.push_back(b.build());
  }
  files::Pcm m;
  m.L = map;
  const std::string mb = S->addAudio(m.L, {}, kRate, err, files::encodeFlac(m, 16));
  if (mb.empty()) { finish(app, w, err); return; }
  dev::CopyFace f;
  f.name = p.name;
  f.color = p.color;
  std::vector<Value> ds;
  fm::ObjBuilder I;
  for (const Dial& d : p.dials) {
    f.dials.push_back(d.d);
    fm::ObjBuilder b;
    b.set(fm::key("k"), Value::str(d.d.k));
    b.set(fm::key("lo"), Value::num(d.d.lo));
    b.set(fm::key("hi"), Value::num(d.d.hi));
    b.set(fm::key("def"), Value::num(d.d.def));
    b.set(fm::key("log"), Value::boolean(d.d.log));
    ds.push_back(b.build());
  }
  for (const Version& v : p.versions) f.versions.push_back(v.name);
  if (!p.dials.empty()) {  // told from the map itself, so it costs no recording: a run the others have to work out
    const int ax = (int)(p.dials.size() + 1 + p.versions.size()), notes = (int)p.notes.size(), some = std::max(1, notes / 6);
    std::vector<double> places;
    std::vector<int> ask;
    std::vector<float> few;
    for (size_t i = 0; i < w->runs.size(); ++i) {
      const Run& r = w->runs[i];
      places.insert(places.end(), r.at.begin(), r.at.end());
      places.push_back(r.vel);
      int moved = 0;
      for (size_t v = 0; v < p.versions.size(); ++v) places.push_back(r.version == (int)v + 1 ? 1 : 0);
      for (size_t k = 0; k < r.at.size(); ++k) moved += std::fabs(r.at[k] - w->runs[0].at[k]) > 1e-9 && r.at[k] > 0 && r.at[k] < 1;
      if (r.together || (p.dials.size() == 1 && !r.version && moved)) ask.push_back((int)i);
      for (int n = 0; n < notes; n += some) few.insert(few.end(), map.begin() + (long)((i * (size_t)notes + (size_t)n) * al::pcopy::kCell), map.begin() + (long)((i * (size_t)notes + (size_t)n + 1) * al::pcopy::kCell));
    }
    f.off = al::pcopy::turnedOff(few.data(), (notes + some - 1) / some, places, ax, (int)p.versions.size(), ask);
  }
  std::vector<double> roots(p.notes.begin(), p.notes.end());
  fm::ObjBuilder mapv, cp;
  mapv.set(fm::key("buf"), Value::str(mb));
  if (f.off >= 0) cp.set(fm::key("off"), Value::num(std::round(f.off * 10) / 10));
  cp.set(fm::key("held"), Value::num(p.held));
  cp.set(fm::key("rel"), Value::num(p.rel));
  cp.set(fm::key("vel"), Value::num(1));
  cp.set(fm::key("nv"), Value::num((double)p.versions.size()));
  cp.set(fm::key("roots"), nums(roots));
  cp.set(fm::key("d"), fm::makeArr(std::move(ds)));
  cp.set(fm::key("runs"), fm::makeArr(std::move(runs)));
  cp.set(fm::key("map"), mapv.build());
  I.set(fm::key("preset"), Value::str(dev::copyType(f)));
  I.set(fm::key("cp"), cp.build());
  for (const Dial& d : p.dials) I.set(fm::key(d.d.k), Value::num(d.d.def));
  asItWas(app, w);
  if (!p.at.empty()) {
    fm::ObjBuilder b;
    for (const auto& [k, v] : p.at) b.set(fm::key(k), Value::num(std::round(v * 1e4) / 1e4));
    I.set(fm::key("at"), b.build());
  }
  if (!(p.spare ? S->keepSpare(ti, I.build(), p.at) : S->keepDials(ti, I.build()))) { finish(app, w, "the track could not be changed"); return; }
  app.arrangement()->edited(true);
  finish(app, w, "");
  if (p.whole) library::keepSnapshot(app, ti, p.name + " · " + S->tracks[(size_t)ti].name);  // playable anywhere: kept for other songs

}

void nextRuns(AppCore& app, const std::shared_ptr<Work>& w) {
  Song* S = rest::songOf(app);
  const int ti = S ? S->trackIndex(w->p.track) : -1;
  if (w->stopped) { finish(app, w, "stopped"); return; }
  if (!w->wrong.empty()) { finish(app, w, w->wrong); return; }
  if (ti < 0) { finish(app, w, "the track is gone"); return; }
  if (w->next >= w->runs.size()) { if (w->read >= w->runs.size()) place(app, w); return; }
  const Plan& p = w->p;
  const Value T = S->value().get("tracks");
  song::Engine::BounceJob j;
  j.rate = kRate;
  j.from = 0;
  j.to = S->tempo.beatOf(kLead + (double)p.notes.size() * slot(p));
  static int no = 0;
  std::vector<std::string> outs;
  if (p.plug.empty()) w->warm = true;
  const bool only = !w->warm;                // this time nothing is kept
  w->warm = true;
  const size_t first = w->next, many = p.plug.empty() ? 4 : 1;  // one plug-in is one plug-in; our own play side by side
  for (size_t k = 0; k < many && w->next < w->runs.size(); ++k, ++w->next) {
    const Run& r = w->runs[w->next];
    std::vector<Song::CopyNote> notes;
    for (size_t i = 0; i < p.notes.size(); ++i) notes.push_back({p.notes[i], kLead + (double)i * slot(p), p.held, r.vel});
    Value inst = r.version ? p.versions[(size_t)r.version - 1].inst : p.inst;
    std::string lanes = "[";
    for (size_t i = 0; i < p.dials.size() && !(r.version); ++i) {
      const Dial& d = p.dials[i];
      const double v = d.value(r.at[i]);
      if (p.plug.empty()) { inst = fm::objWith(inst, fm::key(d.d.k), Value::num(v)); continue; }
      const song::Knob q = song::findKnob(T, "i:" + p.track + ":" + d.d.k);  // a plug-in is turned by a lane that stands still
      if (!q) continue;
      char b[64];
      std::snprintf(b, sizeof b, ",\"pts\":[0,%.6g,0],\"map\":[0,1]}", r.at[i]);
      lanes += (lanes.size() > 1 ? ",{" : "{") + song::knobAddress(q) + b;
    }
    const std::string scene = S->copyScene(ti, inst, notes, kRate), out = rest::renderDir() + "/copy-" + std::to_string(++no) + ".wav";
    outs.push_back(out);
    if (k == 0) { j.scene = scene; j.out = out; j.autoList = lanes + "]"; }
    else j.more.push_back({scene, out, lanes + "]"});
  }
  if (only) w->next = first;
  if (app.arrangement()->playing()) app.arrangement()->stop();
  AppCore* ap = &app;
  rest::bouncePending(app, 1);
  app.arrangement()->engine().bounce(j, rest::renderDir(), [ap, w, outs, first, only](bool ok, std::string res) {
    rest::bouncePending(*ap, -1);
    if (!ok) { if (!w->stopped) w->wrong = res.substr(0, 160); nextRuns(*ap, w); return; }
    if (only) { std::error_code ec; fs::remove(outs[0], ec); nextRuns(*ap, w); return; }
    rest::background(*ap, [ap, w, outs, first]() -> std::function<void()> {
      auto err = std::make_shared<std::string>();
      auto got = std::make_shared<std::vector<Work::Out>>(outs.size());
      for (size_t i = 0; i < outs.size(); ++i) {
        if (err->empty()) measureRun(outs[i], w->p, w->runs[first + i], (*got)[i], *err);
        std::error_code ec;
        fs::remove(outs[i], ec);
      }
      return [ap, w, err, got, first] {
        if (w->ended) return;
        if (!err->empty()) w->wrong = *err;
        for (size_t i = 0; i < got->size(); ++i) w->out[first + i] = std::move((*got)[i]);
        w->read += got->size();
        const double done = (double)w->read / (double)w->runs.size(), spent = nowSec() - w->began;
        w->step(done, done > 0 ? spent / done * (1 - done) : -1);
        nextRuns(*ap, w);
      };
    });
  });
}
}  // namespace

std::shared_ptr<Work> make(AppCore& app, Plan p, std::function<void(double, double)> step, std::function<void(std::string)> end) {
  auto w = std::make_shared<Work>();
  w->p = std::move(p);
  if (const Song* S = rest::songOf(app)) w->p.used = usedPlaces(*S, S->trackIndex(w->p.track), w->p.dials);
  w->runs = runsOf(w->p);
  w->out.resize(w->runs.size());
  w->step = std::move(step);
  w->end = std::move(end);
  if (gBusy) { w->ended = true; w->end("another copy is being made"); return w; }
  gBusy = true;
  part::endRehearsal(app);
  w->began = nowSec();
  app.arrangement()->making(w->p.track, ui::Sign::Crystal);
  auto go = [w](AppCore& a) {
    if (Song* S = rest::songOf(a)) if (const int ti = S->trackIndex(w->p.track); ti >= 0) w->stands = S->trackValue(ti).get("inst");
    nextRuns(a, w);
  };
  if (w->p.plug.empty()) { go(app); return w; }
  if (const dev::PlugFace* f = dev::plugFace(w->p.plug); f && w->p.at.empty()) w->p.at = f->v;
  AppCore* ap = &app;
  app.plugins().state(w->p.plug, [ap, w, go](std::string st) {
    if (w->ended) return;
    w->state = w->was = std::move(st);
    if (w->state.empty()) { finish(*ap, w, "the plug-in does not tell its settings"); return; }
    if (!w->p.first.empty()) { w->state = w->p.first; asItWas(*ap, w); }
    go(*ap);
  });
  return w;
}
void stop(AppCore& app, const std::shared_ptr<Work>& w) {
  if (!w || w->ended) return;
  w->stopped = true;
  if (w->next == 0 && !w->warm) { finish(app, w, "stopped"); return; }
  app.arrangement()->engine().cancelBounce();
}

struct Batch {
  std::vector<Plan> plans;
  std::function<void(int, double, double)> step;
  std::function<void(int, std::string)> end;
  std::shared_ptr<Work> now;
  std::string why;
  size_t at = 0;
  int made = 0;
  bool stopped = false;
};
namespace {
void nextPlan(AppCore& app, const std::shared_ptr<Batch>& b) {
  if (b->stopped || b->at >= b->plans.size()) {
    b->now = nullptr;
    b->end(b->made, b->stopped ? "stopped" : b->why);
    return;
  }
  AppCore* ap = &app;
  const int i = (int)b->at;
  auto w = make(app, b->plans[b->at], [b, i](double done, double left) { b->step(i, done, left); }, [ap, b](std::string why) {
    if (why.empty()) ++b->made;
    else if (why == "stopped") b->stopped = true;
    else if (b->why.empty()) b->why = b->plans[b->at].name + ": " + why;
    ++b->at;
    nextPlan(*ap, b);
  });
  if (!w->ended) b->now = w;
}
}  // namespace
std::shared_ptr<Batch> makeAll(AppCore& app, std::vector<Plan> plans, std::function<void(int, double, double)> step, std::function<void(int, std::string)> end) {
  auto b = std::make_shared<Batch>();
  b->plans = std::move(plans);
  b->step = std::move(step);
  b->end = std::move(end);
  if (gBusy) { b->end(0, "another copy is being made"); return b; }
  nextPlan(app, b);
  return b;
}
void stop(AppCore& app, const std::shared_ptr<Batch>& b) {
  if (!b) return;
  b->stopped = true;
  if (b->now) stop(app, b->now);
}
std::vector<int> plugTracks(const Song& S) {
  std::vector<int> v;
  for (int i = 0; i < (int)S.tracks.size(); ++i)
    if (canCopy(S, i) && dev::songPlug(S.trackValue(i).get("inst")).isObj()) v.push_back(i);
  return v;
}

namespace {
// turns a plug-in's dials once the engine has the plug-in again, then goes
class Later : public ui::View {
 public:
  Later(AppCore& app, std::string plug, std::vector<std::pair<std::string, double>> to) : fA(app), fPlug(std::move(plug)), fTo(std::move(to)) { setHidden(true); }
  void start() { wakeAt(now() + .3); }  // (it has to stand in the window for that)
  bool hitSelf(SkPoint) const override { return false; }
  void wake(double t) override {
    if (fDone) return;
    const dev::PlugFace* f = dev::plugFace(fPlug);
    if (!fA.arrangement() || ++fTries > 100) { fDone = true; return; }
    if (fA.arrangement()->engine().loading() || !f || !f->def || f->v.empty()) { wakeAt(t + .2); return; }
    // a song that was just opened may put its own settings into the plug-in after this: looked at a few times more
    if (fWas.empty()) for (auto& [k, v] : fTo) if (const auto it = f->v.find(k); it != f->v.end()) fWas[k] = it->second;
    for (auto& [k, v] : fTo) {
      const auto is = f->v.find(k);
      const auto was = fWas.find(k);
      if (is == f->v.end() || was == fWas.end() || std::fabs(is->second - was->second) > .002) continue;  // it has moved: ours, or the user's hand
      dev::turnPlug(fPlug, k, v);
    }
    if (++fLooked >= 5) fDone = true; else wakeAt(t + .4 * fLooked);
  }

 private:
  AppCore& fA;
  std::string fPlug;
  std::vector<std::pair<std::string, double>> fTo;
  std::map<std::string, double> fWas;
  int fTries = 0, fLooked = 0;
  bool fDone = false;
};
}  // namespace

bool unfreeze(AppCore& app, int ti) {
  Song* S = rest::songOf(app);
  std::string plug;
  std::vector<std::pair<std::string, double>> moved;
  if (!S || !S->dropCopy(ti, &plug, &moved)) return false;
  app.arrangement()->edited(true);
  turnBack(app, plug, moved);
  return true;
}
void turnBack(AppCore& app, const std::string& plug, const std::vector<std::pair<std::string, double>>& to) {
  if (plug.empty() || to.empty()) return;
  if (dev::plugWanted) dev::plugWanted(plug);  // once it is loaded again (an engine takes a value for a plug-in it has)
  app.ui().root()->add<Later>(app, plug, to)->start();
}

void follow(AppCore& app) {
  Song* S = rest::songOf(app);
  if (!S || gBusy) return;  // while one is recorded its plug-in is turned for it
  for (int i = 0; i < (int)S->tracks.size(); ++i) {
    for (const song::Fx& x : S->tracks[(size_t)i].fx)
      if (S->hasFxSpare(i, x.id)) if (const dev::PlugFace* f = dev::plugFace(text(S->fxPlug(i, x.id).get("key"))); f && f->def) S->followFxSpare(i, x.id, f->v);
    if (!S->hasSpare(i)) continue;
    const Value p = dev::songPlug(S->trackValue(i).get("inst"));
    if (const dev::PlugFace* f = p.isObj() ? dev::plugFace(text(p.get("key"))) : nullptr; f && f->def) S->followSpare(i, f->v);
  }
}

std::string stepIn(AppCore& app, bool fresh) {
  Song* S = rest::songOf(app);
  if (!S || gBusy || !Song::plugPlace || !app.arrangement() || app.arrangement()->recording()) return "";
  std::vector<std::string> in, back;
  auto add = [](std::vector<std::string>& to, const std::string& n) { if (std::find(to.begin(), to.end(), n) == to.end()) to.push_back(n); };
  for (int i = 0; i < (int)S->tracks.size(); ++i) {
    const Value I = S->trackValue(i).get("inst");
    if (S->spareIn(i)) {
      const std::string n = text(dev::songPlug(I.get("orig")).get("name"));
      if (S->plugHere(i) && unfreeze(app, i)) add(back, n);
    } else if (fresh && S->hasSpare(i) && !S->plugHere(i)) {
      if (S->spareOld(i) && S->standbyHas(S->tracks[(size_t)i].id)) continue;  // its recording is truer than an old copy
      const std::string n = text(dev::songPlug(I).get("name"));
      if (S->useSpare(i)) add(in, n);
    }
  }
  for (int i = 0; i < (int)S->tracks.size(); ++i) {
    std::vector<std::string> ids;  // (the list changes on the way)
    for (const song::Fx& x : S->tracks[(size_t)i].fx) ids.push_back(x.id);
    for (const std::string& id : ids) {
      if (S->tracks[(size_t)i].frozen) break;
      const std::string n = text(S->fxPlug(i, id).get("name"));
      if (S->fxSpareIn(i, id)) { if (S->fxPlugHere(i, id) && realFxBack(app, i, id)) add(back, n); }
      else if (fresh && S->hasFxSpare(i, id) && !S->fxPlugHere(i, id) && !(S->fxSpareOld(i, id) && S->standbyHas(S->tracks[(size_t)i].id)) && S->useFxSpare(i, id)) add(in, n);
    }
  }
  if (in.empty() && back.empty()) return "";
  app.arrangement()->edited(true);
  auto names = [](const std::vector<std::string>& v) { return v[0] + (v.size() == 1 ? "" : v.size() == 2 ? " and " + v[1] : ", " + v[1] + " and " + std::to_string(v.size() - 2) + " more"); };
  std::string t;
  if (!in.empty()) t = names(in) + (in.size() == 1 ? " is" : " are") + " not on this computer. " + (in.size() == 1 ? "Its copy plays, and its dials turn" : "Their copies play, and their dials turn");
  if (!back.empty()) t += std::string(t.empty() ? "" : ". ") + names(back) + (back.size() == 1 ? " plays" : " play") + " again, with dials as you turned them on the copy";
  return t;
}

}  // namespace fn::copies
