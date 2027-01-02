// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see timing_util.h.
#include "timing/timing_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "arrange/arrange.h"
#include "clipfx/model.h"
#include "include/core/SkCanvas.h"

namespace fn::timing {

double along(const TimeLine& L, double x) {
  if (L.size() < 2) return L.empty() ? x : x + L[0].second - L[0].first;
  size_t i = (size_t)(std::upper_bound(L.begin(), L.end(), x, [](double v, const auto& p) { return v < p.first; }) - L.begin());
  i = std::clamp<size_t>(i, 1, L.size() - 1);
  return L[i - 1].second + (L[i].second - L[i - 1].second) * (x - L[i - 1].first) / std::max(1e-9, L[i].first - L[i - 1].first);
}
TimeLine turned(TimeLine L) { for (auto& p : L) std::swap(p.first, p.second); return L; }

song::Song* songIn(ui::ArrangeScreen* a) { return a && a->song() && !a->song()->empty() ? a->song() : nullptr; }
void say(const Hooks& h, const std::string& text, int kind) { if (h.say) h.say(text, kind); }
void work(const Hooks& h, std::function<std::function<void()>()> w) {
  if (h.background) h.background(std::move(w));
  else if (auto then = w()) then();
}

bool partOf(song::Song& S, const std::string& id, Part& o) {
  int t, c;
  if (!S.findClip(id, t, c) || S.tracks[(size_t)t].clips[(size_t)c].midi) return false;
  const song::Clip& k = S.tracks[(size_t)t].clips[(size_t)c];
  o.id = id;
  o.buf = clipfx::loadSource(S.wavPath(k.buf));
  o.line = S.recordingLine(id);
  if (!o.buf || !o.buf->frames()) return false;
  if (o.line.size() < 2) { const double s = S.tempo.secOf(S.recStart(k)); o.line = {{0, s}, {o.buf->seconds(), s + o.buf->seconds()}}; }
  o.a = S.tempo.secOf(k.start);
  o.z = S.tempo.secOf(k.start + k.len);
  o.gain = k.gain;
  return true;
}

float Wave::at(double s0, double s1) const {
  float m = 0;
  for (int i = std::max(0, (int)((s0 - a) / bin)), e = std::min((int)v.size() - 1, (int)((s1 - a) / bin)); i <= e; ++i) m = std::max(m, v[(size_t)i]);
  return m;
}
Wave waveOf(const std::vector<Part>& ps, double a, double z) {
  Wave w;
  w.a = a;
  w.v.assign((size_t)std::max(1.0, std::ceil((z - a) / w.bin)), 0.f);
  for (const Part& p : ps) {
    const TimeLine back = turned(p.line);
    const double g = std::pow(10, p.gain / 20);
    const auto &x = p.buf->ch[0], &y = p.buf->ch.back();
    for (size_t i = (size_t)std::max(0.0, std::ceil((p.a - a) / w.bin)); i < w.v.size() && a + (double)i * w.bin < p.z; ++i) {
      const double s0 = along(back, a + (double)i * w.bin) * p.buf->sr, s1 = along(back, a + (double)(i + 1) * w.bin) * p.buf->sr;
      for (size_t k = (size_t)std::max(0.0, s0); k < x.size() && (double)k < s1; k += 3) w.v[i] = std::max(w.v[i], (float)(g * std::max(std::fabs(x[k]), std::fabs(y[k]))));
    }
  }
  return w;
}
Frames framesIn(const std::vector<Part>& ps, double a, double z, bool voice) {
  Frames o;
  const int n = std::max(1, (int)((z - a) / o.hop));
  o.level.assign((size_t)n, -120.f);
  o.band.assign((size_t)n * Frames::kBands, -120.f);
  if (voice) { o.air.assign((size_t)n, -120.f); o.pitch.assign((size_t)n, 0.f); }
  for (const Part& p : ps) {
    const TimeLine back = turned(p.line);
    const double sr = p.buf->sr, len = p.buf->seconds();
    const double s0 = std::clamp(along(back, std::max(a, p.a)) - .1, 0.0, len), s1 = std::clamp(along(back, std::min(z, p.z)) + .1, 0.0, len);
    const size_t f0 = (size_t)(s0 * sr), f1 = std::min(p.buf->frames(), (size_t)(s1 * sr));
    if (f1 < f0 + 64) continue;
    const Frames F = framesOf(p.buf->ch[0].data() + f0, p.buf->ch.back().data() + f0, f1 - f0, sr, o.hop, voice);
    for (int i = std::max(0, (int)std::ceil((p.a - a) / o.hop)); i < n && a + i * o.hop < p.z; ++i) {
      const int k = (int)std::lround((along(back, a + i * o.hop) - (double)f0 / sr) / F.hop);
      if (k < 0 || k >= F.n()) continue;
      if (voice) {
        o.air[(size_t)i] = std::max(o.air[(size_t)i], F.air[(size_t)k] + (float)p.gain);
        // the note of the louder one: the quiet tail of another clip does not name it
        if (F.pitch[(size_t)k] > 0 && (o.pitch[(size_t)i] <= 0 || F.level[(size_t)k] + (float)p.gain > o.level[(size_t)i])) o.pitch[(size_t)i] = F.pitch[(size_t)k];
      }
      o.level[(size_t)i] = std::max(o.level[(size_t)i], F.level[(size_t)k] + (float)p.gain);
      for (int b = 0; b < Frames::kBands; ++b) { float& v = o.band[(size_t)i * Frames::kBands + (size_t)b]; v = std::max(v, F.at(k)[b] + (float)p.gain); }
    }
  }
  return o;
}
void soundInto(const Part& p, double a, std::vector<float>& L, std::vector<float>& R, double sr) {
  const TimeLine back = turned(p.line);
  const float g = (float)std::pow(10, p.gain / 20);
  const auto &x = p.buf->ch[0], &y = p.buf->ch.back();
  for (size_t i = (size_t)std::max(0.0, std::ceil((p.a - a) * sr)); i < L.size() && a + (double)i / sr < p.z; ++i) {
    const double at = along(back, a + (double)i / sr) * p.buf->sr;
    if (at < 0 || at + 1 >= (double)x.size()) continue;
    const size_t k = (size_t)at;
    const float f = (float)(at - (double)k);
    L[i] += g * (x[k] * (1 - f) + x[k + 1] * f);
    R[i] += g * (y[k] * (1 - f) + y[k + 1] * f);
  }
}

song::Song::LineUp tiedTo(const fm::Value& clip, const Part& second, const std::vector<Part>& leads, const std::vector<Pull>& pulls) {
  song::Song::LineUp u;
  u.id = second.id;
  u.was = clip;
  u.keep.buf = clip.get("buf").isStr() ? std::string(clip.get("buf").str()) : "";
  const TimeLine own = turned(second.line);
  for (const Part& q : leads) u.keep.leads.push_back(q.id);
  for (const Pull& p : pulls) {
    if (leads.empty() || p.from < second.a - .02 || p.from > second.z + .02) continue;
    u.ties.push_back({p.from, p.to});
    size_t l = 0;  // the lead's clip that sings it
    auto away = [&](const Part& q) { return std::max({0.0, q.a - p.to, p.to - q.z}); };
    for (size_t k = 1; k < leads.size(); ++k) if (away(leads[k]) < away(leads[l])) l = k;
    song::Song::WordSpot s;
    s.s = along(own, p.from);
    s.l = along(turned(leads[l].line), p.to);
    s.d = p.from - p.to;
    s.lead = (int)l;
    s.kind = p.kind;
    s.unsure = !p.sure;
    u.keep.spots.push_back(s);
  }
  return u;
}

SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void Canvas::paint(SkCanvas* c, const ui::Ctx& x) {
  c->drawRoundRect(bounds(), ui::ctlCorner(6), ui::ctlCorner(6), fillOf(ui::pageTheme().well));
  if (!draw) return;
  c->save();
  c->clipRect(bounds());
  draw(c, bounds(), x);
  c->restore();
}
void Canvas::paintOverlay(SkCanvas* c, const ui::Ctx& x) {
  if (fHead >= 0 && fHead <= bounds().width()) c->drawRect(ui::LinePos::line(this, fHead, 1.5f, 0, bounds().height()), fillOf(x.th.ink));
}
bool Canvas::tick(double) {
  fHead = head ? head() : -1;
  if (fLine.moved(this, fHead, 0, bounds().width())) overlayMoved();  // the picture under it stays as it is
  return fHead >= 0;
}

Pick::Pick(const std::string& name, std::function<Items()> items, std::string now, std::function<void(const std::string&)> f) : fItems(std::move(items)), fNow(std::move(now)), fF(std::move(f)) {
  row().alignItems(1).gap(6);
  if (!name.empty()) add<ui::Label>(name, 1, ui::Label::Lab)->lines(1).shrink(0);
  fB = add<ui::Button>("", [this] {
    std::vector<ui::MenuItem> m;
    for (auto& [k, l] : fItems()) { ui::MenuItem i; i.label = l; i.check = true; i.checked = k == fNow; i.run = [this, k = k] { set(k); fF(k); }; m.push_back(i); }
    const SkRect r = fB->winRect();
    ui::openMenu(*window(), m, {r.left(), r.bottom() + 4});
  })->drop();
  set(fNow);
}
void Pick::set(const std::string& k) {
  fNow = k;
  for (auto& [a, l] : fItems()) if (a == k) fB->setText(l + " ▾");
}

}  // namespace fn::timing
