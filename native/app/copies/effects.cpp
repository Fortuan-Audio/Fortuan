// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: copies of effects (docs/native-ui/changeable-copies.md, Ilja's pick EF2).
//   learned  a test sound goes through the effect alone, once for every step of a dial; from what comes out the copy is learned
//            (native/instruments/effect_learn.h). First once as it stands: that says whether the effect rings, how close a copy
//            gets, and so whether one is worth making.
//   takes    the track itself is recorded through the effect, once for every step. Exact, but only for what was recorded.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <set>

#include "../instruments/effect_learn.h"
#include "arrange/arrange.h"
#include "cmds/track_menu.h"
#include "copies/copies.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "devices/plug_face.h"
#include "devices/song_link.h"
#include "files/audio.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"
#include "song/knobs.h"
#include "song/song.h"

namespace fn::copies {
using fm::Value;
using song::Song;
namespace fs = std::filesystem;
namespace fc = al::fcopy;

namespace {
constexpr double kRate = 48000, kLead = .25, kNoise = 3, kRing = 6, kLevel = .5, kOwn = 5, kTest = 4;  // seconds
constexpr size_t at(double sec) { return (size_t)(sec * kRate + .5); }
std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
Value nums(const std::vector<double>& v) {
  std::vector<Value> o;
  for (double x : v) o.push_back(Value::num(std::round(x * 1e6) / 1e6));
  return fm::makeArr(std::move(o));
}
void join(fc::Pair& a, const fc::Pair& b) { a.l.insert(a.l.end(), b.l.begin(), b.l.end()); a.r.insert(a.r.end(), b.r.begin(), b.r.end()); }
fc::Pair quiet(double sec) { fc::Pair p; p.l.assign(at(sec), 0.f); p.r = p.l; return p; }
fc::Pair piece(const fc::Pair& a, size_t from, size_t n) {
  fc::Pair o;
  for (auto [x, y] : {std::pair{&a.l, &o.l}, {&a.r, &o.r}}) { y->assign(n, 0.f); for (size_t i = 0; i < n && from + i < x->size(); ++i) (*y)[i] = (*x)[from + i]; }
  return o;
}

// noise on one side at a time, with silence behind it: what rings
fc::Pair rings(double ring) {
  fc::Pair p;
  std::mt19937 g(5);
  std::normal_distribution<float> n(0, .2f);
  for (int s = 0; s < 2; ++s) {
    fc::Pair q = quiet(kNoise + ring);
    float a = 0;
    for (size_t i = 0; i < at(kNoise); ++i) (s ? q.r : q.l)[i] = a = .6f * a + n(g);
    join(p, q);
  }
  return p;
}
// noise at eight levels: how it bends. Then the track's own sound
fc::Pair levels(const fc::Pair& own) {
  fc::Pair p;
  std::mt19937 g(3);
  std::normal_distribution<float> n(0, .22f);
  float a = 0, b = 0;
  for (float v : {.03f, .5f, .1f, .9f, .25f, .06f, .7f, .15f})
    for (size_t i = 0; i < at(kLevel); ++i) { p.l.push_back(v * (a = .9f * a + n(g))); p.r.push_back(v * (b = .9f * b + n(g))); }
  join(p, own);
  join(p, quiet(.5));
  return p;
}
// notes and hits, for a track that is silent
fc::Pair notes(double sec, unsigned seed) {
  fc::Pair p = quiet(sec);
  std::mt19937 q(seed);
  std::normal_distribution<float> N(0, .3f);
  for (double t = 0; t < sec; t += .25) {
    const double f = 55 * std::pow(2., (double)(q() % 36) / 12), pan = (double)(q() % 100) / 100;
    const int kind = (int)(q() % 3);
    double ph = 0;
    for (size_t i = at(t); i < std::min(p.l.size(), at(t + .6)); ++i) {
      const double s = (double)(i - at(t)) / kRate;
      ph += f / kRate;
      const double v = .35 * (kind == 0 ? (2 * (ph - std::floor(ph)) - 1) * std::exp(-3 * s) : kind == 1 ? std::sin(6.283185 * ph) * std::exp(-6 * s) * 1.5 : N(q) * std::exp(-20 * s));
      p.l[i] += (float)(v * (1 - pan * .5));
      p.r[i] += (float)(v * (.5 + pan * .5));
    }
  }
  return p;
}

struct FxRun { std::vector<double> x; };
std::vector<FxRun> runsOf(const FxPlan& p, bool together) {
  Plan q;
  q.dials = p.dials;
  std::vector<FxRun> out;
  for (const Run& r : copies::runsOf(q)) {
    if (std::any_of(out.begin(), out.end(), [&](const FxRun& o) { return o.x == r.at; })) continue;  // (an instrument's soft notes)
    size_t moved = 0;
    for (size_t i = 0; i < r.at.size(); ++i) moved += std::fabs(r.at[i] - p.dials[i].place(p.dials[i].d.def)) > 1e-9;
    if (moved > 1 && !together) continue;
    out.push_back({r.at});
  }
  return out;
}
}  // namespace

std::vector<Dial> fxDialsOf(const Song& S, int ti, const std::string& fx) {
  const int i = S.fxAt(ti, fx);
  if (i < 0) return {};
  std::vector<Dial> v = part::dialsOfDevice(S, ti, S.trackValue(ti).get("fx").at((size_t)i), fx);
  v.erase(std::remove_if(v.begin(), v.end(), [](const Dial& d) { return d.d.k == "mix" && d.d.def <= 0; }), v.end());
  return v;
}

namespace {
bool device(const Song& S, int ti, const std::string& fx, Value& f, const dev::DeviceDef*& d, std::string* why) {
  auto no = [why](const char* s) { if (why) *why = s; return false; };
  const int i = S.fxAt(ti, fx);
  if (i < 0) return no("Effect is gone");
  if (S.tracks[(size_t)ti].frozen) return no("Track is frozen already");
  f = S.trackValue(ti).get("fx").at((size_t)i);
  if (S.isFxCopy(ti, fx)) return no("This is a copy already");
  d = dev::defOf(f, false);
  if (!d || d->midi) return no("Only for effects that change sound");
  const std::string type = text(f.get("type"));
  for (const char* k : {"side", "vocoder", "duck", "stage"}) if (type == k) return no("This effect listens to another track, so a copy can't hold it");
  for (const char* k : {"spec", "tuner", "measure", "loud"}) if (type == k) return no("This one only shows, it changes nothing");
  if (const std::string src = text(f.get("p").get("src")); !src.empty() && S.trackIndex(src) >= 0) return no("This effect listens to another track, so a copy can't hold it");
  return true;
}
}  // namespace

bool canCopyFx(const Song& S, int ti, const std::string& fx, std::string* why) {
  Value f;
  const dev::DeviceDef* d = nullptr;
  return device(S, ti, fx, f, d, why);
}
bool canTakeFx(const Song& S, int ti, const std::string& fx, std::string* why) {
  Value f;
  const dev::DeviceDef* d = nullptr;
  auto no = [why](const char* s) { if (why) *why = s; return false; };
  if (!device(S, ti, fx, f, d, why)) return false;
  if (S.tracks[(size_t)ti].bus || S.tracks[(size_t)ti].group) return no("Versions are for tracks with clips");
  if (S.tempo.on()) return no("Versions need one tempo for whole song");
  if (S.trackEnd(ti) <= 0) return no("Track has no clips yet");
  if (fxDialsOf(S, ti, fx).empty()) return no("This effect has no dials to keep");
  if (S.liveFxFrom(ti, Song::Render::Post, S.fxAt(ti, fx)) != S.fxAt(ti, fx) + 1) return no("An effect before it listens to another track");
  return true;
}

FxPlan fxPlanFor(const Song& S, int ti, const std::string& fx) {
  FxPlan p;
  p.track = S.tracks[(size_t)ti].id;
  p.fx = fx;
  p.value = S.trackValue(ti).get("fx").at((size_t)S.fxAt(ti, fx));
  const Value plug = dev::songPlug(p.value);
  p.plug = text(plug.get("key"));
  p.name = dev::fxTitle(p.value);
  const dev::DeviceDef* d = dev::defOf(p.value, false);
  p.color = d ? d->color : 0xff5f8fd8;  // colour: the copy keeps its effect's
  p.dials = fxDialsOf(S, ti, fx);
  if (p.dials.size() > 1) p.dials.resize(1);
  p.secs = S.tempo.secOf(S.trackEnd(ti)) + S.trackTail(ti, Song::Render::Post);
  return p;
}

Size sizeOf(const FxPlan& p) {
  Size s;
  s.runs = s.kept = (int)runsOf(p, !p.takes).size();
  // 24 bits, two sides, packed to about seven tenths. Learned: the longest that rings, from both sides
  s.bytes = (p.takes ? p.secs * kRate : (double)s.runs > 0 ? (kRing + kNoise) * .7 * kRate * 2 : 0) * 6 * .7 * s.runs;
  s.seconds = s.runs * (p.takes ? p.secs : 2 * (kNoise + kRing)) + (p.takes ? 0 : 40);
  return s;
}

struct FxWork {
  FxPlan p;
  std::function<void(std::string)> end;
  std::vector<FxRun> runs;
  size_t next = 0;
  bool ended = false, warm = false, bouncing = false;
  std::string state;            // the plug-in's settings: recording turns the one that is in the song
  Value stands, inst, clips;    // the effect in the song while it is recorded; what plays through it (takes)
  double ring = 0;              // seconds it rings on; 0 = it does not: the bent kind
  fc::Pair in, test;            // what is played through it, and the part that only judges
  std::vector<fc::Pair> out;    // what came back, for every run
  std::vector<std::string> bufs;
  std::vector<double> gains;
  fc::Learned bent;             // learned from it as it stands: its filters serve the other steps too
  std::vector<fc::Learned> got;
  std::atomic<double> done{0};
  std::atomic<bool> stopped{false};
  double off = 0;
};
double progress(const FxWork& w) { return w.done; }
double offOf(const FxWork& w) { return w.off; }

namespace {
typedef std::shared_ptr<FxWork> W;
// every file gets a name of its own: the engine remembers what it read under a name, and two Fortuans share the folder
std::string unique() {
  static const unsigned first = std::random_device{}();
  static int no = 0;
  return "-" + std::to_string(first) + "-" + std::to_string(++no);
}
void finish(AppCore& app, const W& w, const std::string& why) {
  if (w->ended) return;
  w->ended = true;
  part::claim(false);
  part::plugState(app, w->p.plug, w->state);
  if (app.arrangement()) app.arrangement()->making("");
  w->end(why);
}
int track(AppCore& app, const W& w) {
  Song* S = rest::songOf(app);
  const int ti = S ? S->trackIndex(w->p.track) : -1;
  if (w->ended) return -1;
  if (w->stopped) { finish(app, w, "stopped"); return -1; }
  const int i = ti < 0 ? -1 : S->fxAt(ti, w->p.fx);
  if (i < 0) { finish(app, w, "the effect is gone"); return -1; }
  const Value T = S->trackValue(ti);
  if (!T.get("fx").at((size_t)i).sameNode(w->stands) || (w->p.takes && (!T.get("inst").sameNode(w->inst) || !T.get("clips").sameNode(w->clips)))) { finish(app, w, "the track changed meanwhile"); return -1; }
  return ti;
}

// the effect with its dials at a place: its own numbers, or for a plug-in lanes that stand still
Value dialled(const FxPlan& p, const std::vector<double>& x) {
  Value f = p.value;
  if (!p.plug.empty()) return f;
  Value q = f.get("p").isObj() ? f.get("p") : fm::emptyObj();
  for (size_t i = 0; i < p.dials.size() && i < x.size(); ++i) q = fm::objWith(q, fm::key(p.dials[i].d.k), Value::num(p.dials[i].value(x[i])));
  return fm::objWith(f, fm::key("p"), q);
}
std::string lanes(const Song& S, const FxPlan& p, const std::vector<double>& x, int sceneFx) {  // "" or ",{...},{...}"
  std::string s;
  if (p.plug.empty()) return s;
  for (size_t i = 0; i < p.dials.size() && i < x.size(); ++i) {
    song::Knob k = song::findKnob(S.value().get("tracks"), "f:" + p.track + ":" + p.fx + ":" + p.dials[i].d.k);
    if (!k) continue;
    if (sceneFx >= 0) k.fx = sceneFx;
    char b[64];
    std::snprintf(b, sizeof b, ",\"pts\":[0,%.6g,0],\"map\":[0,1]}", x[i]);
    s += ",{" + song::knobAddress(k) + b;
  }
  return s;
}

// bounces a scene and hands its sound over on the UI thread; `also` runs beside, on what came
void sound(AppCore& app, const W& w, song::Engine::BounceJob j, std::function<void(fc::Pair&)> also, std::function<void(fc::Pair)> then) {
  j.rate = kRate;
  j.out = rest::renderDir() + "/fxcopy" + unique() + ".wav";
  if (app.arrangement()->held()) { finish(app, w, "the song plays in Live"); return; }
  if (app.arrangement()->playing()) app.arrangement()->stop();
  AppCore* ap = &app;
  rest::bouncePending(app, 1);
  w->bouncing = true;
  app.arrangement()->engine().bounce(j, rest::renderDir(), [ap, w, out = j.out, also, then](bool ok, std::string res) {
    rest::bouncePending(*ap, -1);
    w->bouncing = false;
    if (!ok) { finish(*ap, w, w->stopped ? "stopped" : res.substr(0, 160)); return; }
    rest::background(*ap, [ap, w, out, also, then]() -> std::function<void()> {
      files::Pcm in;
      std::string err;
      const bool ok = files::readAudio(out, in, err);
      std::error_code ec;
      fs::remove(out, ec);
      auto p = std::make_shared<fc::Pair>();
      p->l = std::move(in.L);
      p->r = in.R.empty() ? p->l : std::move(in.R);
      if (ok && also) also(*p);
      return [ap, w, ok, err, p, then] {
        if (w->ended) return;
        if (!ok) { finish(*ap, w, err); return; }
        then(std::move(*p));
      };
    });
  });
}
// a sound through the effect alone. What comes back begins where `x` begins
void through(AppCore& app, const W& w, int ti, const fc::Pair& x, const std::vector<double>& place, std::function<void(fc::Pair)> then) {
  Song* S = rest::songOf(app);
  fc::Pair y = quiet(kLead);
  join(y, x);
  files::Pcm f;
  f.L = y.l;
  f.R = y.r;
  files::WriteOpts o;
  o.bits = 32;
  std::string err;
  const std::string wav = rest::renderDir() + "/fxcopy-in" + unique() + ".wav";
  if (!files::writeAudio(wav, f, o, err)) { finish(app, w, err); return; }
  const double secs = (double)y.l.size() / kRate;
  song::Engine::BounceJob j;
  j.scene = S->fxCopyScene(ti, dialled(w->p, place), wav, secs, kRate);
  const std::string l = lanes(*S, w->p, place, 0);
  j.autoList = "[" + (l.empty() ? l : l.substr(1)) + "]";
  j.to = S->tempo.beatOf(secs);
  const size_t n = x.l.size();
  const bool warm = w->warm || w->p.plug.empty();
  AppCore* ap = &app;
  sound(app, w, j, [n, wav](fc::Pair& p) { p = piece(p, at(kLead), n); std::error_code ec; fs::remove(wav, ec); }, [=](fc::Pair p) {
    if (warm) { then(std::move(p)); return; }
    w->warm = true;  // some plug-ins take their settings only while they play: the first time does not count
    if (const int t = track(*ap, w); t >= 0) through(*ap, w, t, x, place, then);
  });
}

// ------------------------------------------------------------------------------------------------------------ into the song
Value dialList(const FxPlan& p) {
  std::vector<Value> ds;
  for (const Dial& d : p.dials) {
    fm::ObjBuilder b;
    b.set(fm::key("k"), Value::str(d.d.k));
    b.set(fm::key("lo"), Value::num(d.d.lo));
    b.set(fm::key("hi"), Value::num(d.d.hi));
    b.set(fm::key("log"), Value::boolean(d.d.log));
    ds.push_back(b.build());
  }
  return fm::makeArr(std::move(ds));
}
void place(AppCore& app, const W& w, fm::ObjBuilder c) {
  const int ti = track(app, w);
  if (ti < 0) return;
  Song* S = rest::songOf(app);
  std::vector<Value> runs;
  for (size_t i = 0; i < w->runs.size(); ++i) {
    fm::ObjBuilder b;
    b.set(fm::key("x"), nums(w->runs[i].x));
    b.set(fm::key("buf"), Value::str(w->bufs[i]));
    b.set(fm::key("g"), Value::num(w->gains[i]));
    runs.push_back(b.build());
  }
  c.set(fm::key("d"), dialList(w->p));
  c.set(fm::key("runs"), fm::makeArr(std::move(runs)));
  dev::CopyFace f;
  f.fx = true;
  f.name = w->p.name;
  f.color = w->p.color;
  fm::ObjBuilder P;
  for (const Dial& d : w->p.dials) { f.dials.push_back(d.d); P.set(fm::key(d.d.k), Value::num(d.d.def)); }
  P.set(fm::key("fc"), c.build());
  part::plugState(app, w->p.plug, w->state);
  const bool ok = w->p.takes ? S->keepFxTakes(ti, w->p.fx, dev::copyType(f), P.build(), w->bufs[0], 20 * std::log10(w->gains[0])) : S->keepFx(ti, w->p.fx, dev::copyType(f), P.build(), w->p.at, w->p.spare);
  if (!ok) { finish(app, w, "the track could not be changed"); return; }
  app.arrangement()->edited(true);
  finish(app, w, "");
}
// up to full scale, as a sound of the song
bool keep(Song& S, const W& w, files::Pcm& f, const std::string& flac, double gain, std::string& err) {
  const std::string b = S.addAudio(f.L, f.R, kRate, err, flac);
  w->bufs.push_back(b);
  w->gains.push_back(gain);
  return !b.empty();
}
double level(files::Pcm& f) {
  float top = 0;
  for (auto* c : {&f.L, &f.R}) for (float v : *c) top = std::max(top, std::fabs(v));
  if (top < 1e-9f) return 1;
  const float g = top / .98f;
  for (auto* c : {&f.L, &f.R}) for (float& v : *c) v /= g;
  return g;
}

// ------------------------------------------------------------------------------------------------------------ learned
void learned(AppCore& app, const W& w) {  // everything came back: it learns, beside the app
  AppCore* ap = &app;
  struct Files { std::vector<files::Pcm> pcm; std::vector<std::string> flac; std::vector<double> gain; };
  rest::background(app, [ap, w]() -> std::function<void()> {
    const size_t half = at(kNoise + w->ring);
    if (w->ring > 0) {
      for (const fc::Pair& y : w->out) { w->got.push_back(fc::learnLong(w->in, y, at(kNoise), half, at(w->ring))); if (w->stopped) break; w->done = .7 + .25 * (double)w->got.size() / (double)w->out.size(); }
    } else {
      std::vector<fc::Pair> ys;
      for (fc::Pair& y : w->out) ys.push_back({fc::late(y.l), fc::late(y.r)});
      w->got = fc::learnBent(w->in, ys, kRate, [&](double p) { w->done = .5 + .45 * p; return !w->stopped; }, &w->bent);
    }
    w->out.clear();
    auto f = std::make_shared<Files>();
    if (!w->stopped) {
      fc::trim(w->got);
      for (const fc::Learned& m : w->got) {
        files::Pcm p;
        for (size_t i = 0; i < m.h[0].size(); ++i) { p.L.insert(p.L.end(), m.h[0][i].begin(), m.h[0][i].end()); p.R.insert(p.R.end(), m.h[1][i].begin(), m.h[1][i].end()); }
        f->gain.push_back(level(p));
        f->flac.push_back(files::encodeFlac(p, 24));
        f->pcm.push_back(std::move(p));
      }
    }
    return [ap, w, f] {
      if (track(*ap, w) < 0) return;
      std::string err;
      for (size_t i = 0; i < f->pcm.size(); ++i) if (!keep(*rest::songOf(*ap), w, f->pcm[i], f->flac[i], f->gain[i], err)) { finish(*ap, w, err); return; }
      fm::ObjBuilder c;
      c.set(fm::key("mode"), Value::str(w->ring > 0 ? "rings" : "bent"));
      std::vector<double> q;
      if (w->ring <= 0) for (int k : w->got[0].filters) q.push_back(k);
      c.set(fm::key("filters"), nums(q));
      c.set(fm::key("off"), Value::num(std::round(w->off * 10) / 10));
      place(*ap, w, std::move(c));
    };
  });
}
void steps(AppCore& app, const W& w) {
  const int ti = track(app, w);
  if (ti < 0) return;
  if (w->next >= w->runs.size()) { learned(app, w); return; }
  AppCore* ap = &app;
  through(app, w, ti, w->in, w->runs[w->next].x, [ap, w](fc::Pair y) {
    w->out.push_back(std::move(y));
    ++w->next;
    w->done = .25 + (w->ring > 0 ? .45 : .25) * (double)w->next / (double)w->runs.size();
    steps(*ap, w);
  });
}
// as it stands: does it ring, and how close does a copy get
void first(AppCore& app, const W& w, const fc::Pair& own) {
  const int ti = track(app, w);
  if (ti < 0) return;
  w->test = piece(own, at(kOwn), at(kTest));
  fc::Pair x = rings(kRing);
  const fc::Pair train = levels(piece(own, 0, at(kOwn)));
  join(x, quiet(.5));
  join(x, train);
  join(x, quiet(kRing / 2));
  join(x, w->test);
  join(x, quiet(1));
  AppCore* ap = &app;
  std::vector<double> base;
  for (const Dial& d : w->p.dials) base.push_back(d.place(d.d.def));
  through(app, w, ti, x, base, [ap, w, train](fc::Pair y) {
    w->done = .1;
    rest::background(*ap, [ap, w, train, y = std::move(y)]() -> std::function<void()> {
      const size_t half = at(kNoise + kRing), a = 2 * half + at(.5), b = a + train.l.size() + at(kRing / 2), n = at(kTest + 1);
      // how long it rings: what is left after the noise, in tenths of a second, down to 60 dB under it
      const double loud = std::max(fc::energy(y.l, 0, at(kNoise)) + fc::energy(y.r, 0, at(kNoise)), fc::energy(y.l, half, half + at(kNoise)) + fc::energy(y.r, half, half + at(kNoise))) / kNoise;
      double ring = 0;
      for (int i = 0; i < (int)(kRing * 10); ++i)
        for (size_t from : {at(kNoise), half + at(kNoise)}) {
          const size_t p = from + at(i * .1 + (i ? 0 : .08)), q = from + at((i + 1) * .1);
          if ((fc::energy(y.l, p, q) + fc::energy(y.r, p, q)) / (i ? .1 : .02) > loud * 1e-6 && loud > 1e-6) ring = (i + 1) * .1;
        }
      const fc::Pair in = rings(kRing), t = piece(w->test, 0, n), heard = piece(y, b, n), later{fc::late(heard.l), fc::late(heard.r)};
      w->in = train;
      const fc::Pair back = piece(y, a, train.l.size());
      const fc::Learned& bent = w->bent = fc::learnBent(train, {{fc::late(back.l), fc::late(back.r)}}, kRate, [&](double) { return !w->stopped; })[0];
      w->off = fc::apart(later, fc::played(bent, t, kRate), 0, n);
      if (ring > 0) {
        const fc::Learned m = fc::learnLong(in, piece(y, 0, 2 * half), at(kNoise), half, at(ring));
        const double off = fc::apart(later, fc::played(m, t, kRate), 0, n);
        if (off < w->off) { w->off = off; w->ring = std::min(kRing, ring + .1); w->in = rings(w->ring); }
      }
      return [ap, w] {
        if (track(*ap, w) < 0) return;
        if (w->off > kRough && !w->p.anyway) { finish(*ap, w, "rough " + std::to_string((int)std::lround(-w->off))); return; }
        w->done = .25;
        w->runs = runsOf(w->p, w->ring <= 0);
        steps(*ap, w);
      };
    });
  });
}
// the track up to the effect: what it will play
void dry(AppCore& app, const W& w) {
  const int ti = track(app, w);
  if (ti < 0) return;
  Song* S = rest::songOf(app);
  const int i = S->fxAt(ti, w->p.fx);
  song::Engine::BounceJob j;
  const bool none = S->tracks[(size_t)ti].bus || S->tracks[(size_t)ti].group || S->trackEnd(ti) <= 0;
  if (!none) j.scene = i ? S->trackRenderScene(ti, Song::Render::Post, false, kRate, i - 1) : S->trackRenderScene(ti, Song::Render::Pre, false, kRate);
  if (j.scene.empty()) {
    fc::Pair p = notes(kOwn, 1);
    join(p, notes(kTest, 77));
    first(app, w, p);
    return;
  }
  j.autoList = cmds::recordingAuto(*S, ti, i > 0);
  j.to = std::min(S->trackEnd(ti), S->tempo.beatOf(120));
  AppCore* ap = &app;
  sound(app, w, j, [](fc::Pair& p) {  // its loudest stretches, one after the other
    const size_t need = at(kOwn + kTest), step = at(.5);
    std::vector<std::pair<double, size_t>> part;
    double all = 0;
    for (size_t a = 0; a + step <= p.l.size(); a += step) { part.push_back({fc::energy(p.l, a, a + step) + fc::energy(p.r, a, a + step), a}); all += part.back().first; }
    std::sort(part.rbegin(), part.rend());
    std::vector<size_t> from;
    for (auto& [e, a] : part) if (from.size() * step < need && e > 1e-3) from.push_back(a);
    // every other one to learn from, the rest to judge by
    fc::Pair o, judge;
    std::sort(from.begin(), from.end());
    for (size_t k = 0; k < from.size(); ++k) join(k % 2 ? judge : o, piece(p, from[k], step));
    for (fc::Pair* q : {&o, &judge}) {
      const size_t n = q == &o ? at(kOwn) : at(kTest);
      if (q->l.size() < n) { fc::Pair m = notes(q == &o ? kOwn : kTest, q == &o ? 1 : 77); join(*q, piece(m, 0, n - q->l.size())); }
      *q = piece(*q, 0, n);
      for (auto* c : {&q->l, &q->r}) for (size_t i = 0; i < c->size(); ++i) { const size_t z = i % step; if (z < 96) (*c)[i] *= (float)z / 96; else if (step - z < 96) (*c)[i] *= (float)(step - z) / 96; }
    }
    p = o;
    join(p, judge);
  }, [ap, w](fc::Pair p) { first(*ap, w, p); });
}

// ------------------------------------------------------------------------------------------------------------ takes
void take(AppCore& app, const W& w) {
  const int ti = track(app, w);
  if (ti < 0) return;
  Song* S = rest::songOf(app);
  if (w->next >= w->runs.size()) {
    fm::ObjBuilder c;
    c.set(fm::key("mode"), Value::str("takes"));
    c.set(fm::key("bpm"), Value::num(S->bpm));
    place(app, w, std::move(c));
    return;
  }
  const std::vector<double>& x = w->runs[w->next].x;
  const int i = S->fxAt(ti, w->p.fx);
  Value T = S->trackValue(ti);
  std::vector<Value> F;
  for (size_t k = 0; k < T.get("fx").size(); ++k) F.push_back((int)k == i ? fm::objWith(dialled(w->p, x), fm::key("on"), Value::boolean(true)) : T.get("fx").at(k));
  T = fm::objWith(T, fm::key("fx"), fm::makeArr(std::move(F)));
  song::Engine::BounceJob j;
  j.scene = S->trackRenderScene(ti, Song::Render::Post, false, kRate, i, &T);
  // the lanes of the dials that are kept go on moving the copy: they are not recorded
  const song::Knob k = song::findKnob(S->value().get("tracks"), "f:" + w->p.track + ":" + w->p.fx + ":" + w->p.dials[0].d.k);
  Value L;
  std::string err;
  std::vector<Value> keepL;
  if (fm::json::read(cmds::recordingAuto(*S, ti, true), L, err))
    for (size_t q = 0; q < L.size(); ++q) {
      const Value v = L.at(q);
      const bool ours = text(v.get("n")) == w->p.track && text(v.get("k")) == "fx" && (int)v.get("i").num() == k.fx && std::any_of(w->p.dials.begin(), w->p.dials.end(), [&](const Dial& d) { return d.d.k == text(v.get("key")); });
      if (!ours) keepL.push_back(v);
    }
  std::string a = fm::json::toText(fm::makeArr(std::move(keepL))), b = lanes(*S, w->p, x, -1);
  if (!b.empty()) a = a == "[]" ? "[" + b.substr(1) + "]" : a.substr(0, a.size() - 1) + b + "]";
  j.autoList = a;
  j.to = S->trackEnd(ti);
  j.tail = S->trackTail(ti, Song::Render::Post);
  AppCore* ap = &app;
  auto f = std::make_shared<files::Pcm>();
  auto flac = std::make_shared<std::string>();
  auto gain = std::make_shared<double>(1);
  const bool counts = w->warm || w->p.plug.empty();
  w->warm = true;
  sound(app, w, j, [f, flac, gain](fc::Pair& p) { f->L = std::move(p.l); f->R = std::move(p.r); *gain = level(*f); *flac = files::encodeFlac(*f, 24); }, [=](fc::Pair) {
    if (track(*ap, w) < 0) return;
    if (counts) {
      std::string err;
      if (!keep(*rest::songOf(*ap), w, *f, *flac, *gain, err)) { finish(*ap, w, err); return; }
      ++w->next;
    }
    w->done = (double)w->next / (double)w->runs.size();
    take(*ap, w);
  });
}
}  // namespace

std::shared_ptr<FxWork> make(AppCore& app, FxPlan p, std::function<void(std::string)> end) {
  auto w = std::make_shared<FxWork>();
  w->p = std::move(p);
  w->end = std::move(end);
  Song* S = rest::songOf(app);
  const int ti = S ? S->trackIndex(w->p.track) : -1, i = ti < 0 ? -1 : S->fxAt(ti, w->p.fx);
  if (i < 0 || !part::claim(true)) { w->ended = true; w->end(i < 0 ? "the effect is gone" : "another copy is being made"); return w; }
  const Value T = S->trackValue(ti);
  w->stands = T.get("fx").at((size_t)i);
  w->inst = T.get("inst");
  w->clips = T.get("clips");
  app.arrangement()->making(w->p.track, ui::Sign::Crystal);
  auto go = [w](AppCore& a) {
    if (w->p.takes) { w->runs = runsOf(w->p, false); take(a, w); }
    else dry(a, w);
  };
  if (w->p.plug.empty()) { go(app); return w; }
  if (const dev::PlugFace* f = dev::plugFace(w->p.plug)) w->p.at = f->v;
  AppCore* ap = &app;
  app.plugins().state(w->p.plug, [ap, w, go](std::string st) {
    if (w->ended) return;
    w->state = std::move(st);
    if (w->state.empty()) { finish(*ap, w, "the plug-in does not tell its settings"); return; }
    go(*ap);
  });
  return w;
}
void stop(AppCore& app, const std::shared_ptr<FxWork>& w) {
  if (!w || w->ended) return;
  w->stopped = true;
  if (w->bouncing) app.arrangement()->engine().cancelBounce();
}

bool realFxBack(AppCore& app, int ti, const std::string& fx) {
  Song* S = rest::songOf(app);
  Song::FxMoved m;
  if (!S || !S->dropFxCopy(ti, fx, &m)) return false;
  app.arrangement()->edited(true);
  turnBack(app, m.plug, m.to);
  return true;
}

}  // namespace fn::copies
