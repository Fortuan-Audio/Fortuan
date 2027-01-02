// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Foresight, see foresight.h.
#include "rest/foresight.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <utility>

#include "../dsp/al_mixmeasure.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"
#include "samples/install.h"

namespace fn::rest {
using fm::Value;
using song::Song;

namespace foresight {
namespace {
size_t mix(size_t h, size_t v) { return h ^ (v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2)); }
size_t of(const Value& v) { return std::hash<std::string>()(fm::json::toText(v)); }
}  // namespace

std::vector<Span> spans(double end) {
  std::vector<Span> o;
  for (double a = 0; a < end - 1e-9; a += kPiece) o.push_back({a, std::min(end, a + kPiece)});
  return o;
}

std::vector<size_t> keys(const Value& scene, const std::string& rest, const std::vector<Span>& sp, double bpm) {
  size_t all = std::hash<std::string>()(rest);
  std::vector<size_t> own(sp.size(), 0);
  auto add = [&](size_t h, double a, double b) {
    for (size_t i = 0; i < sp.size(); ++i) if (a < sp[i].b && b > sp[i].a - kLead) own[i] = mix(own[i], h);
  };
  all = mix(all, of(fm::objWithout(scene, fm::key("nodes"))));
  const Value N = scene.get("nodes");
  for (size_t n = 0; n < N.size(); ++n) {
    const Value node = N.at(n), notes = node.get("clips"), audio = node.get("aclips");
    all = mix(all, of(fm::objWithout(fm::objWithout(node, fm::key("clips")), fm::key("aclips"))));
    for (size_t k = 0; k < notes.size(); ++k) {
      const Value c = notes.at(k), list = c.get("notes");
      const double s = c.get("s").num(), l = c.get("l").isNum() ? c.get("l").num() : 1e9, off = c.get("off").num();
      add(mix(n, of(fm::objWithout(c, fm::key("notes")))), s, s + l);
      for (size_t q = 0; q < list.size(); ++q) {
        const double at = s + list.at(q).get("s").num() - off;
        if (at < s || at >= s + l) continue;  // the clip does not play it
        // its pedal may hold it, so it counts from where it starts to the clip's end when the clip has controllers
        add(mix(n, of(list.at(q))), at, c.find("cc") ? s + l : at + std::max(1e-3, list.at(q).get("l").num()));
      }
    }
    for (size_t k = 0; k < audio.size(); ++k) {
      const Value c = audio.at(k);
      add(mix(n, of(c)), c.get("at").num(), c.get("dur").isNum() ? c.get("at").num() + c.get("dur").num() * bpm / 60 : 1e9);
    }
  }
  for (size_t i = 0; i < sp.size(); ++i) own[i] = mix(mix(mix(own[i], all), std::hash<double>()(sp[i].a)), std::hash<double>()(sp[i].b));
  return own;
}

void Scale::heard(float cost, double percent) {
  if (cost < 1e-4f || percent <= 0 || !std::isfinite(percent)) return;
  fR.push_back(percent / cost);
  if (fR.size() > 64) fR.erase(fR.begin());
}
double Scale::factor() const {
  if (fR.size() < 8) return 0;
  auto r = fR;
  std::sort(r.begin(), r.end());
  const size_t n = r.size();
  const double mid = r[n / 2];
  return r[n * 3 / 4] - r[n / 4] <= mid * .3 ? mid : 0;  // they do not agree: nothing is claimed
}
}  // namespace foresight

using namespace foresight;

namespace {
double steady() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
constexpr float kOver = 1.0001f;  // as the clip log: over 0 dBFS, and not by rounding
}  // namespace

Foresight::Foresight(AppCore& app) : fApp(app) { setHidden(true); }

bool Foresight::on() const { return fApp.frame().prefs.flag("performance.foresight"); }

void Foresight::waitFor(double s) {
  const double at = steady() + s;
  if (fDue > steady() && fDue <= at) return;
  fDue = at;
  fApp.host().callLater(s);
}
void Foresight::timeUp() {
  if (fDue < 0 || steady() < fDue - 0.02) return;
  fDue = -1;
  next();
}

void Foresight::look() {
  Song* s = songOf(fApp);
  if (!on() || !s) {
    fKeys.clear();
    fPlanned = false;
    return show();
  }
  const double end = songEndBeat(*s);
  if (s != fSong) { fKept.clear(); fScale.clear(); }
  if (s != fSong || s->history().seq() != fSeq || end != fEnd) {
    fSong = s;
    fSeq = s->history().seq();
    fEnd = end;
    fPlanned = false;
    if (fRunning) fApp.arrangement()->engine().cancelBounce();  // a piece of the song as it was
  }
  fQuietAt = steady() + quietSec;
  if (!fRunning && !fPlanning) waitFor(quietSec);
}

// which pieces there are and what each depends on, off the UI thread
void Foresight::plan() {
  Song* s = songOf(fApp);
  fPlanning = true;
  fScene = mixScene(*s);
  fAuto = s->autoListJson();
  double bpm = s->bpm;
  for (auto& p : s->tempo.pts) bpm = std::max(bpm, p.bpm);
  background(fApp, [this, alive = fAlive, scene = fScene, rest = fAuto + fm::json::toText(s->value().get("tempo")), sp = spans(fEnd), bpm, seq = fSeq, song = fSong]() -> std::function<void()> {
    Value v;
    std::string e;
    auto k = std::make_shared<std::vector<size_t>>();
    if (fm::json::read(scene, v, e)) *k = keys(v, rest, sp, bpm);
    return [this, alive, sp, k, seq, song] {
      if (!*alive) return;
      fPlanning = false;
      if (seq != fSeq || song != fSong || !on()) return waitFor(quietSec);  // edited meanwhile
      fSpans = sp;
      fKeys = *k;
      fPlanned = true;
      if (fKept.size() > 400) std::erase_if(fKept, [&](auto& x) { return std::find(fKeys.begin(), fKeys.end(), x.first) == fKeys.end(); });
      show();
      next();
    };
  });
}

void Foresight::next() {
  ui::ArrangeScreen* A = fApp.arrangement();
  Song* s = songOf(fApp);
  if (!A || !s || !on() || fRunning || fPlanning || A->playing() || A->recording()) return;  // Stop calls look()
  if (fApp.energy().jobsWait()) return;  // AppCore::energyTurned() looks again
  if (const double t = steady(); t < fQuietAt - 0.02) return waitFor(fQuietAt - t);
  if (A->engine().loading() || pendingBounces()) return waitFor(1);
  if (s != fSong || s->history().seq() != fSeq) return look();
  for (int i = 0; i < (int)s->tracks.size(); ++i) if (!s->standbyPlugs(i).empty()) return;
  for (auto& f : s->masterFx) if (f.type == "vst3") return;
  if (!fPlanned) return plan();
  // the piece under the playhead first, then on from there
  const size_t n = fKeys.size(), here = (size_t)std::max(0.0, A->beatNow() / kPiece);
  size_t at = n;
  for (size_t k = 0; k < n && at == n; ++k) if (const size_t i = (here + k) % n; !fKept.count(fKeys[i])) at = i;
  if (at == n) { fScene.clear(); return; }
  if (fScene.empty()) { fPlanned = false; return plan(); }
  size_t last = at;  // and the missing ones right after it: one load of the song for all of them
  while (last + 1 < n && last - at + 1 < kRun && !fKept.count(fKeys[last + 1])) ++last;
  const std::vector<Span> sp(fSpans.begin() + (long)at, fSpans.begin() + (long)last + 1);
  const std::vector<size_t> key(fKeys.begin() + (long)at, fKeys.begin() + (long)last + 1);
  song::Engine::BounceJob j;
  j.scene = fScene;
  j.autoList = fAuto;
  j.from = std::max(0.0, sp[0].a - kLead);
  j.to = sp.back().b;
  j.masterOnly = true;
  static int count = 0;
  j.out = renderDir() + "/foresight-" + std::to_string(++count) + ".mixm";
  fRunning = true;
  AppCore* ap = &fApp;
  bouncePending(*ap, 1);
  const song::TempoMap tempo = s->tempo;
  A->engine().measure(j, renderDir(), [this, ap, alive = fAlive, key, sp, tempo, from = j.from, out = j.out](bool ok, std::string res) {
    bouncePending(*ap, -1);
    al::mm::Result r;
    const bool got = al::mm::read(out, r) && !r.tracks.empty();  // also of a pass that was stopped: as far as it came
    std::error_code ec;
    std::filesystem::remove(out, ec);
    if (!*alive) return;
    fRunning = false;
    if (const size_t m = res.find("\"loadMs\":"); m != std::string::npos) fLoadMs = std::max(fLoadMs, std::atof(res.c_str() + m + 9));
    const bool later = res.find("cancelled") != std::string::npos || res.find("busy") != std::string::npos || res.find("already running") != std::string::npos;
    const double t0 = tempo.secOf(from);
    for (size_t k = 0; k < sp.size(); ++k) {
      const double a = tempo.secOf(sp[k].a) - t0, b = tempo.secOf(sp[k].b) - t0;
      if (later && (!got || r.seconds < b)) break;
      auto p = std::make_shared<Piece>();
      if (got) {
        const al::mm::Track& m = r.tracks.back();
        auto each = [&](const std::vector<float>& v, double step, auto f) {  // the stretches that begin in this piece
          for (size_t i = (size_t)std::max(0.0, std::ceil(a / step - 1e-6)); i < v.size() && (double)i * step < b - 1e-6; ++i) f(tempo.beatOf(t0 + (double)i * step), v[i]);
        };
        each(m.powOut, al::mm::kPowSec, [&](double, float v) { p->pow.push_back(v); });
        each(m.out, al::mm::kPeakSec, [&](double at, float v) { if (v > kOver) p->peaks.push_back({at, v}); });
        each(r.cost, al::mm::kCostSec, [&](double at, float v) { p->cost.push_back({at, v}); });
        ++fPasses;
      }
      fKept[key[k]] = p;  // one that cannot be rendered is not tried again
    }
    show();
    if (!later) return next();
    fQuietAt = std::max(fQuietAt, steady() + quietSec);
    waitFor(quietSec);
  });
}

void Foresight::reading(double percent) {
  ui::ArrangeScreen* A = fApp.arrangement();
  if (fKeys.empty() || !A || !A->playing() || percent <= 0) return;
  const double b = A->beatNow();
  const size_t i = (size_t)std::max(0.0, b / kPiece);
  if (i >= fKeys.size()) return;
  const auto it = fKept.find(fKeys[i]);
  if (it == fKept.end()) return;
  const std::pair<double, float>* c = nullptr;
  for (auto& x : it->second->cost) if (x.first <= b) c = &x;
  if (!c) return;
  const double was = fScale.factor();
  fScale.heard(c->second, percent);
  if ((was > 0) != (fScale.factor() > 0)) show();
}

void Foresight::show() {
  ui::ArrangeScreen* A = fApp.arrangement();
  Song* s = songOf(fApp);
  fClips.clear();
  fHeavy.clear();
  std::vector<float> pow;
  size_t have = 0;
  const double f = fScale.factor();
  for (size_t i = 0; s && i < fKeys.size(); ++i) {
    const auto it = fKept.find(fKeys[i]);
    if (it == fKept.end()) continue;
    ++have;
    const Piece& p = *it->second;
    pow.insert(pow.end(), p.pow.begin(), p.pow.end());
    for (auto& [b, v] : p.peaks) {
      const double db = 20 * std::log10(v);
      if (!fClips.empty() && s->sigs.bar(fClips.back().beat) == s->sigs.bar(b)) fClips.back().v = std::max(fClips.back().v, db);
      else fClips.push_back({b, db});
    }
    Place top;
    for (auto& [b, c] : p.cost) if (c * f > top.v) top = {b, c * f};
    if (top.v >= kHeavy) fHeavy.push_back(top);
  }
  fWhole = have && have == fKeys.size();
  fLufs = fWhole ? al::mm::lufs(pow) : -120;
  std::vector<double> at;
  for (auto& c : fClips) at.push_back(c.beat);
  if (fApp.samples()) fApp.samples()->foresee(std::move(at));
  if (!A) return;
  std::string t;
  if (fWhole && fLufs > -70) {
    char b[48];
    std::snprintf(b, sizeof b, "Whole song: %.1f LUFS", fLufs);
    t = b;
    if (!fClips.empty()) {
      const auto& c = *std::max_element(fClips.begin(), fClips.end(), [](auto& x, auto& y) { return x.v < y.v; });
      std::snprintf(b, sizeof b, ", %.1f dB over", c.v);
      t += ". Clips at bar " + s->sigs.bar(c.beat) + b;
    }
    t += ".";
  }
  A->loud.foretell(t);
}

}  // namespace fn::rest
