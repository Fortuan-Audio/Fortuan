// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): see pitch.h.
#ifndef AL_MATH_SYSTEM
#define AL_MATH_SYSTEM 1  // the app build has no vendored llvm-libc; bit parity with the page is not a goal here
#endif
#include "clipfx/pitch.h"

#include <algorithm>
#include <cmath>

#include "../../engine/jobs/aj_stretch.h"
#include "signalsmith-stretch/signalsmith-stretch.h"

namespace fn::clipfx {

void pitchShift(Buf& b, double semis, double formant) {
  const size_t N = b.frames();
  if (N == 0 || (semis == 0 && formant == 0)) return;
  signalsmith::stretch::SignalsmithStretch<float> s;
  s.presetDefault(b.channels(), (float)b.sr);
  s.setTransposeSemitones((float)semis);
  s.setFormantSemitones((float)formant, true);  // compensate: the voice keeps its formants while transposed
  // pad so a short piece still fills the stretcher's look-ahead
  const size_t pad = (size_t)s.outputSeekLength(1.f) + 16;
  std::vector<std::vector<float>> in(b.ch.size()), out(b.ch.size());
  for (size_t c = 0; c < b.ch.size(); ++c) {
    in[c].assign(N + 2 * pad, 0.f);
    std::copy(b.ch[c].begin(), b.ch[c].end(), in[c].begin() + (long)pad);
    out[c].assign(N + 2 * pad, 0.f);
  }
  std::vector<float*> ip, op;
  for (auto& v : in) ip.push_back(v.data());
  for (auto& v : out) op.push_back(v.data());
  if (!s.exact(ip, (int)(N + 2 * pad), op, (int)(N + 2 * pad))) return;
  for (size_t c = 0; c < b.ch.size(); ++c) std::copy(out[c].begin() + (long)pad, out[c].begin() + (long)(pad + N), b.ch[c].begin());
}

namespace {
// the clip's pitch over time, seconds after `lead` seconds before the clip's start
std::vector<al::aj::Pt> lineOf(const ClipJob& j, double lead) {
  std::vector<al::aj::Pt> l;
  for (const auto& [x, v] : j.pl) l.push_back({v + j.st + j.ct / 100, lead + j.secAt(x - j.off)});
  return l;
}
std::vector<al::aj::Pt> laidPts(const WarpSet& w, double spb, double seconds, const song::TempoMap* tempo, double og) {
  std::vector<al::aj::Pt> pts;
  if (tempo && tempo->on()) {
    for (auto& [s, t] : song::warpLine(w.pts, seconds, og, *tempo)) pts.push_back({s, t});
  } else {
    for (auto& p : w.pts) pts.push_back({p.first, p.second * spb});
  }
  if (pts.front().s > 0 && pts.front().t > 0) pts.insert(pts.begin(), {0, 0});
  return pts;
}
Buf laid(const Buf& src, const WarpSet& w, double spb, const song::TempoMap* tempo, double og, const std::vector<al::aj::Pt>& line, double formant) {
  if (!w.on || w.pts.size() < 2 || src.frames() == 0) return src;
  const std::vector<al::aj::Pt> pts = laidPts(w, spb, src.seconds(), tempo, og);
  std::vector<const float*> chs;
  for (auto& c : src.ch) chs.push_back(c.data());
  Buf b;
  b.sr = src.sr;
  al::aj::How h;  // as the arrangement stretches it
  h.mode = w.mode; h.q = w.q; h.kinds = w.kinds;
  h.gap = w.how.gap; h.env = w.how.env; h.grain = w.how.grain; h.flux = w.how.flux; h.tones = w.how.tones; h.tight = w.how.tight;
  h.add = w.how.add; h.cut = w.how.cut;
  h.line = line; h.formant = formant;
  b.ch = al::aj::stretch(chs, src.frames(), src.sr, pts, h);
  return b;
}
}  // namespace

Buf warpRender(const Buf& src, const WarpSet& w, double spb, const song::TempoMap* tempo, double og) { return laid(src, w, spb, tempo, og, {}, 0); }
spectral::RawMap rawMap(const ClipJob& j, double seconds) {
  spectral::RawMap m;
  m.spb = j.spb();
  if (!j.warp.on || j.warp.pts.size() < 2) { m.sec = [spb = j.spb()](double b) { return b * spb; }; return m; }
  m.repitch = j.warp.mode == "pitch" || j.warp.mode == "repitch" || j.warp.mode == "re-pitch";
  m.sec = [pts = laidPts(j.warp, j.spb(), seconds, &j.tempo, j.start - j.off), spb = j.spb()](double b) {
    const double t = b * spb;
    size_t i = 0;
    while (i + 2 < pts.size() && pts[i + 1].t <= t) ++i;
    return pts[i].s + (pts[i + 1].s - pts[i].s) * (t - pts[i].t) / std::max(1e-9, pts[i + 1].t - pts[i].t);
  };
  return m;
}
std::string autoTakes(const Buf& b) {
  if (!b.frames()) return "cx";
  std::vector<const float*> chs;
  for (auto& c : b.ch) chs.push_back(c.data());
  return al::aj::autoKind(chs, b.frames(), b.sr, al::aj::onsets(chs[0], chs.back(), b.frames(), b.sr), b.seconds() / 2);
}
Buf sungWarp(const Buf& src, const ClipJob& j) {
  return laid(src, j.warp, j.spb(), &j.tempo, j.start - j.off, lineOf(j, j.offSec()), j.fm);
}
void sung(Buf& b, const ClipJob& j) {
  if (j.pl.empty()) { pitchShift(b, j.st + j.ct / 100.0, j.fm); return; }
  if (!b.frames()) return;
  std::vector<const float*> chs;
  for (auto& c : b.ch) chs.push_back(c.data());
  b.ch = al::aj::shiftLine(chs, b.frames(), b.sr, lineOf(j, 0), j.fm);
}
Buf warpRender(const Buf& src, const ClipJob& j) { return warpRender(src, j.warp, j.spb(), &j.tempo, j.start - j.off); }

}  // namespace fn::clipfx
