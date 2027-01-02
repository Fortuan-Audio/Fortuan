// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): see pipeline.h.
#include "clipfx/pipeline.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

#include "clipfx/chord_fit.h"
#include "clipfx/effects.h"
#include "clipfx/pitch.h"
#include "clipfx/slices.h"

namespace fn::clipfx {

namespace {
struct Stage { std::string name; StageFn run; ActiveFn active; bool builtin = false; };
std::mutex gM;
std::map<int, Stage>& reg() {
  static std::map<int, Stage> m = [] {
    std::map<int, Stage> s;
    s[10] = {"pitch", nullptr, nullptr, true};
    s[30] = {"slices", nullptr, nullptr, true};
    s[50] = {"repair (empty slot)", nullptr, nullptr, true};
    s[55] = {"spectral (empty slot)", nullptr, nullptr, true};
    s[60] = {"chordfit", nullptr, nullptr, true};
    s[80] = {"clipfx", nullptr, nullptr, true};
    s[85] = {"gainline", nullptr, nullptr, true};
    s[90] = {"post", nullptr, nullptr, true};
    return s;
  }();
  return m;
}
}  // namespace

void registerStage(int order, StageFn run) { registerStage(order, "stage " + std::to_string(order), std::move(run), nullptr); }
void registerStage(int order, const std::string& name, StageFn run, ActiveFn active) {
  std::lock_guard<std::mutex> g(gM);
  reg()[order] = {name, std::move(run), std::move(active), false};
}
std::vector<StageInfo> stages() {
  std::lock_guard<std::mutex> g(gM);
  std::vector<StageInfo> v;
  for (auto& [o, s] : reg()) v.push_back({o, s.name, s.builtin});
  return v;
}

bool needsRender(const ClipJob& j) {
  if (builtinActive(j) || layersOn(j)) return true;
  std::lock_guard<std::mutex> g(gM);
  for (auto& [o, s] : reg())
    if (!s.builtin && s.run && (!s.active || s.active(j.clip))) return true;
  return false;
}

double gainLineAt(const std::vector<GainPt>& p, double b) {
  if (p.empty()) return 0;
  if (b <= p[0].x) return p[0].v;
  for (size_t i = 1; i < p.size(); ++i)
    if (b <= p[i].x) {
      double t = (b - p[i - 1].x) / std::max(1e-9, p[i].x - p[i - 1].x), c = p[i - 1].c;
      if (c != 0) t = c > 0 ? std::pow(t, 1 + c * 3) : 1 - std::pow(1 - t, 1 - c * 3);
      return p[i - 1].v + (p[i].v - p[i - 1].v) * t;
    }
  return p.back().v;
}

Buf renderClip(const ClipJob& j, const Buf& recording) {
  Buf layered;
  if (layersOn(j)) renderLayers(j, layered = recording);
  const Buf& rec = layered.ch.empty() ? recording : layered;
  // 10: stretch first (the whole recording on the clip's beats), then cut the used part
  const bool sings = !j.pl.empty();  // a pitch line is sung in one go with the stretching
  Buf whole = !j.warp.on ? rec : sings ? sungWarp(rec, j) : warpRender(rec, j);
  const double sr = whole.sr;
  const double usedBeats = std::max(1 / 64.0, j.len - j.ring);
  size_t a = (size_t)std::llround(j.offSec() * sr), n = (size_t)std::llround(j.secAt(usedBeats) * sr);
  Buf x = whole.slice(a, n);
  if (x.ch.empty()) { x.ch.assign(1, std::vector<float>(n, 0.f)); x.sr = sr; }
  if ((j.st != 0 || j.ct != 0 || j.fm != 0 || sings) && !(sings && j.warp.on)) sung(x, j);
  const Buf base = x;
  StageCtx ctx{sr, j.bpm, j.offSec() / j.spb(), j.lenSec() / j.spb(), j.clip, base};
  std::vector<std::pair<int, Stage>> todo;
  {
    std::lock_guard<std::mutex> g(gM);
    for (auto& [o, s] : reg()) todo.push_back({o, s});
  }
  for (auto& [order, s] : todo) {
    if (order == 10) continue;
    if (!s.builtin) {
      if (s.run && (!s.active || s.active(j.clip))) s.run(x, ctx);
      continue;
    }
    if (order == 30 && j.sl.on) renderSlices(x, j);
    if (order == 60 && j.cf.on) {
      std::vector<ChordSpan> c = j.chords;
      if (j.rev) {  // the part is turned round after this (order 90): the chords go in turned round too
        const double end = n / sr;
        for (ChordSpan& s : c) s = {end - std::min(s.b, end), end - std::min(s.a, end), s.pcs, s.name};
      }
      chordFit(x, c, j.cf);
    }
    if (order == 80 && (j.fxOn() || j.tail > 0)) {
      size_t used = x.frames();
      x.resize(used + (size_t)std::llround((j.secAt(j.len + j.tail) - j.lenSec()) * sr));
      runFxChain(j.fx, x, 60 / j.spbHere());
    }
    if (order == 85 && !j.gl.empty()) {
      for (size_t i = 0; i < x.frames(); i += 64) {
        float g = (float)dbToGain(gainLineAt(j.gl, j.off + j.beatsAt((i + 32) / sr)));
        for (auto& c : x.ch) for (size_t k = i; k < std::min(x.frames(), i + 64); ++k) c[k] *= g;
      }
    }
    if (order == 90) {
      if (j.swap && x.channels() == 2) std::swap(x.ch[0], x.ch[1]);
      if (j.mono && x.channels() == 2)
        for (size_t i = 0; i < x.frames(); ++i) { float m = 0.5f * (x.ch[0][i] + x.ch[1][i]); x.ch[0][i] = x.ch[1][i] = m; }
      if (j.pol) for (auto& c : x.ch) for (float& v : c) v = -v;
      if (j.rev) { size_t u = std::min(x.frames(), n); for (auto& c : x.ch) std::reverse(c.begin(), c.begin() + (long)u); }
    }
  }
  return x;
}

}  // namespace fn::clipfx
