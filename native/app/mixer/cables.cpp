// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Mixer's cables (see cables.h).
#include "mixer/cables.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "arrange/arrange.h"
#include "devices/mods.h"
#include "devices/track_pick.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkDashPathEffect.h"
#include "mixer/mixer.h"
#include "mixer/strip_draw.h"
#include "model/scene.h"
#include "core/safe_text.h"
#include "pianoroll/piano_roll.h"

namespace fn::ui {
using fm::Value;

namespace {
constexpr float kDotY = 8, kLegendH = 18;
constexpr float kHandleH = 4;  // along the upper edge the handle has the pointer, also over a dot
struct KindInfo { const char *name, *line, *tip; float w; float dash[2]; };
const KindInfo kKinds[] = {
    {"Send", "Send", "Send: a copy of the sound goes to a return channel", 1.5f, {0, 0}},
    {"Output to group", "Output", "Output: channel plays through a group", 1.9f, {8, 4}},
    {"Sidechain", "Sidechain", "Sidechain: the level of one channel controls another", 1.7f, {1, 5}},
    {"Magnet", "Magnet", "Harmony from song, track or Push", 2.5f, {0, 0}},
    {"Play", "Play", "Notes from a keyboard", 1.8f, {0, 0}}};

SkPaint fillP(SkColor c) { SkPaint p; p.setColor(c); p.setAntiAlias(true); return p; }
SkPaint cableP(SkColor c, Cable::Kind k, float extra = 0, bool dashed = true) {
  SkPaint p;
  p.setColor(c);
  p.setStroke(true);
  p.setAntiAlias(true);
  p.setStrokeWidth(kKinds[k].w + extra);
  p.setStrokeCap(SkPaint::kRound_Cap);
  if (dashed && kKinds[k].dash[0] > 0) p.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(kKinds[k].dash, 2), 0));
  return p;
}
void txt(SkCanvas* c, const Ctx& x, const std::string& s, float px, float py, float size, SkColor col, bool right = false) {
  SkFont f = x.text.ui();
  f.setSize(size);
  if (right) px -= utf8::width(f, s);
  utf8::draw(c, s, px, py, f, fillP(col));
}
std::string percent(double v) { return std::to_string((int)std::lround(v * 100)) + " %"; }
bool isOff(const Value& v) { return v.isBool() && !v.boolean(); }

Value withItem(const Value& arr, size_t i, const Value& v) {  // v null = without it; i past the end = one more
  std::vector<Value> xs;
  for (size_t k = 0; k < arr.size(); ++k)
    if (k != i) xs.push_back(arr.at(k));
    else if (!v.isNull()) xs.push_back(v);
  if (i >= arr.size() && !v.isNull()) xs.push_back(v);
  return fm::makeArr(std::move(xs));
}

// the source an effect listens to ("" = none): a real sidechain input, or the mark on the Sidechain pump effect
std::string sourceOf(const Value& f) {
  if (f.get("type").str() == "side") return std::string(f.get("p").get("src").str());
  return dev::sidechainOf(f);
}

// the legend's buttons: a sample of the line and its name; a click shows or hides that kind
class LegendKey : public View {
 public:
  LegendKey(int kind, std::string text, std::string brief, std::function<void()> run) : fKind(kind), fText(std::move(text)), fBrief(std::move(brief)), fRun(std::move(run)) {
    outset = 0;
    height(kLegendH);
    shrink(0);
    setMeasured();
  }
  bool on = true;
  void setText(const std::string& t) { if (t != fText) { fText = t; relayout(); } }
  // in a narrow Mixer: 1 a short name after a short sample, 2 only the sample (its tip has the name)
  void setTight(int t) { if (t != fTight) { fTight = t; relayout(); invalidate(); } }
  float wide(int tight) const {
    const std::string s = shown(tight);
    float w = 6.f * s.size();
    if (window()) { SkFont f = window()->text().ui(); f.setSize(10); w = utf8::width(f, s); }
    return w + (fKind < 0 ? 0 : sample(tight) + (s.empty() ? 0 : 6)) + (tight ? 10 : 12);
  }
  SkSize measure(float, bool, float, bool) override { return {wide(fTight), kLegendH}; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect b = bounds().makeInset(1, 1.5f);
    const Theme& th = x.th;
    if (on || hovered()) c->drawRRect(SkRRect::MakeRectXY(b, 4, 4), fillP(withAlpha(th.ink, hovered() ? 0.14f : 0.08f)));
    float tx = b.left() + (fTight ? 4 : 5);
    if (fKind >= 0) {
      SkPath p;
      p.moveTo(tx, b.centerY());
      p.lineTo(tx + sample(fTight), b.centerY());
      c->drawPath(p, cableP(on ? th.ink : th.dis, (Cable::Kind)fKind));
      tx += sample(fTight) + 6;
    }
    txt(c, x, shown(fTight), tx, b.centerY() + 3.6f, 10, on ? th.ink : th.lab);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { auto r = fRun; r(); return true; }
    return e.kind == PointerEvent::Up;
  }
  std::string describe() const override { return fText; }

 private:
  float sample(int tight) const { return tight == 1 ? 14.f : 24.f; }
  std::string shown(int tight) const { return !tight || fBrief.empty() ? fText : tight > 1 && fKind >= 0 ? std::string() : fBrief; }
  int fKind, fTight = 0;
  std::string fText, fBrief;
  std::function<void()> fRun;
};
}  // namespace

CableLane::CableLane(MixerPanel* p) : fP(p) {
  clips = true;
  outset = 0;
  justify(2);
  shrink(0);
  fLegend = add<View>();
  fLegend->row().alignItems(1).gap(2).height(kLegendH);
  for (int k = 0; k < 3; ++k)
    fLegend->add<LegendKey>(k, kKinds[k].name, k == Cable::Out ? "Output" : kKinds[k].name, [this, k] { fP->opts.cableHide ^= 1 << k; fP->optsChanged(); })->tip =
        std::string(kKinds[k].tip) + ". Click to show or hide these cables.";
  fLegend->add<LegendKey>(-1, "Selected only", "Selected", [this] { fP->opts.cableSel = !fP->opts.cableSel; fP->optsChanged(); })->tip =
      "Show just the cables that start or end at the selected channel";
  fLegend->add<LegendKey>(-1, "Tidy", "", [this] { fP->opts.cableCurved = !fP->opts.cableCurved; fP->optsChanged(); })->tip =
      "Tidy: cables into the same channel share one straight line. Curved: every cable hangs loose. Click to switch.";
  fLegend->add<Label>("", 1, Label::Lab);
}

void CableLane::refresh() {
  const auto& k = fLegend->children();
  const MixerOpts& o = fP->opts;
  for (int i = 0; i < 3; ++i) static_cast<LegendKey*>(k[i].get())->on = !(o.cableHide & (1 << i));
  static_cast<LegendKey*>(k[3].get())->on = o.cableSel;
  static_cast<LegendKey*>(k[4].get())->setText(o.cableCurved ? "Curved" : "Tidy");
  static_cast<Label*>(k[5].get())->setText(cables().empty() ? "Drag from a dot under a channel to connect it" : "Click a cable to change it");
  fitLegend();
  hover(-1);
  invalidate();
}

// The legend in the Mixer's width: without the hint at its end, then with short names, then the samples alone.
void CableLane::fitLegend() {
  const float room = bounds().width();
  if (room <= 0) return;
  const auto& k = fLegend->children();
  auto need = [&](int tight) { float w = 0; for (int i = 0; i < 5; ++i) w += static_cast<LegendKey*>(k[i].get())->wide(tight) + 2; return w; };
  const int tight = need(0) <= room ? 0 : need(1) <= room ? 1 : 2;
  for (int i = 0; i < 5; ++i) static_cast<LegendKey*>(k[i].get())->setTight(tight);
  const bool hint = need(0) + 210 <= room;
  if (k[5]->hidden() == hint) k[5]->setHidden(!hint);
}

// ============================================================================================ what the song holds

std::vector<Cable> CableLane::cables() const {
  std::vector<Cable> L;
  song::Song* S = fP->song();
  if (!S) return L;
  for (int i = 0; i < (int)S->tracks.size(); ++i) {
    const song::Track& t = S->tracks[i];
    if (t.kind != "return")
      for (auto& [rid, lv] : t.sends)
        if (int r = S->trackIndex(rid); r >= 0 && r != i && lv > 0) L.push_back({Cable::Send, i, r, lv});
    const std::string out = t.out.empty() ? t.grp : t.out;
    if (!out.empty() && out != "master")
      if (int g = S->trackIndex(out); g >= 0 && g != i) L.push_back({Cable::Out, i, g});
    const Value T = S->trackValue(i), F = T.get("fx"), M = T.get("mods");
    for (size_t k = 0; k < F.size(); ++k)
      if (int s = S->trackIndex(sourceOf(F.at(k))); s >= 0 && s != i) L.push_back({Cable::Side, s, i, 0, (int)k, -1, isOff(F.at(k).get("on"))});
    for (size_t k = 0; k < M.size(); ++k) {
      if (M.at(k).get("type").str() != "side") continue;
      const Value off = M.at(k).get("off");
      if (int s = S->trackIndex(std::string(M.at(k).get("p").get("src").str())); s >= 0 && s != i)
        L.push_back({Cable::Side, s, i, 0, -1, (int)k, off.isBool() && off.boolean()});
    }
  }
  return L;
}

bool CableLane::shows(const Cable& c) const {
  if (fP->opts.cableHide & (1 << c.kind)) return false;
  const int sel = fP->screen()->selTrack;
  return !fP->opts.cableSel || c.from == sel || c.to == sel;
}

// cables of one kind into the same channel share a line; lines that would run over each other get a level of their own
template <class X>
std::vector<CableLane::Group> CableLane::plan(const std::vector<Cable>& L, X xf, int& levels) const {
  std::vector<Group> G;
  for (size_t i = 0; i < L.size(); ++i) {
    if (!shows(L[i]) || stripOf(L[i].from) == stripOf(L[i].to)) continue;
    const float xa = xf(L[i].from), xb = xf(L[i].to);
    auto g = std::find_if(G.begin(), G.end(), [&](const Group& q) { return q.kind == L[i].kind && q.to == L[i].to; });
    if (g == G.end()) { G.push_back({L[i].kind, L[i].to, xb, xb, xb, {}}); g = G.end() - 1; }
    g->it.push_back(i);
    g->lo = std::min(g->lo, xa);
    g->hi = std::max(g->hi, xa);
  }
  std::stable_sort(G.begin(), G.end(), [](const Group& p, const Group& q) { return p.hi - p.lo < q.hi - q.lo; });
  std::vector<std::vector<std::pair<float, float>>> rows;
  for (Group& g : G)
    for (size_t n = 0;; ++n) {
      if (n == rows.size()) rows.emplace_back();
      bool free = true;
      for (auto& [lo, hi] : rows[n]) free &= g.hi < lo - 14 || g.lo > hi + 14;
      if (free) { rows[n].push_back({g.lo, g.hi}); g.level = (int)n; break; }
    }
  levels = (int)rows.size();
  return G;
}

float CableLane::need() const {
  if (fP->opts.cableCurved) return kMin;
  int n = 0;
  plan(cables(), [](int t) { return t * 100.f; }, n);
  return std::min(kMax, kMin + 12 * std::max(0, n - 1));
}
constexpr float kChannelsKeep = 300;  // the lane takes more than its least height only from what the channels have over this
float CableLane::wantedHeight(float bodyH) const { return std::clamp(need(), kMin, std::max(kMin, bodyH - kChannelsKeep)); }

// ============================================================================================ geometry

int CableLane::stripOf(int t) const {
  const auto& st = fP->strips();
  while (t > 0 && t < (int)st.size() && st[t]->hidden()) --t;
  return t;
}
float CableLane::xOf(int t) const {
  t = stripOf(t);
  if (t < 0 || t >= (int)fP->strips().size()) return 0;
  return fP->strips()[t]->winRect().centerX() - winRect().left();
}
SkPoint CableLane::dot(int t) const {
  if (t < 0) return {fP->master() ? fP->master()->winRect().centerX() - winRect().left() : 0, kDotY};
  return {xOf(t), kDotY};
}
int CableLane::dotAt(SkPoint p) const {
  if (std::fabs(p.y() - kDotY) > 8 || p.y() < kHandleH) return -1;
  const SkRect a = fP->stripsArea()->winRect();
  if (p.x() + winRect().left() > a.right()) return -1;
  for (int i = 0; i < (int)fP->strips().size(); ++i)
    if (!fP->strips()[i]->hidden() && std::fabs(p.x() - xOf(i)) < 8) return i;
  return -1;
}
int CableLane::targetAt(SkPoint w) const {
  if (w.y() > winRect().bottom()) return -2;
  if (MixerStrip* m = fP->master(); m && w.x() >= m->winRect().left() && w.x() <= m->winRect().right()) return -1;
  if (!fP->stripsArea()->winRect().contains(w.x(), std::min(w.y(), fP->stripsArea()->winRect().bottom() - 1))) return -2;
  for (int i = 0; i < (int)fP->strips().size(); ++i) {
    const SkRect r = fP->strips()[i]->winRect();
    if (!fP->strips()[i]->hidden() && w.x() >= r.left() - 2 && w.x() <= r.right() + 2) return i;
  }
  return -2;
}
int CableLane::cableAt(SkPoint p) const {
  int best = -1;
  float bd = 5;
  for (size_t i = 0; i < fDrawn.size(); ++i)
    for (size_t k = 0; k + 1 < fDrawn[i].pts.size(); ++k) {
      const SkPoint a = fDrawn[i].pts[k], b = fDrawn[i].pts[k + 1], d = b - a;
      const float l2 = d.x() * d.x() + d.y() * d.y();
      const float t = l2 > 0 ? std::clamp(((p.x() - a.x()) * d.x() + (p.y() - a.y()) * d.y()) / l2, 0.f, 1.f) : 0;
      const float q = std::hypot(p.x() - a.x() - t * d.x(), p.y() - a.y() - t * d.y());
      if (q < bd) { bd = q; best = (int)i; }
    }
  return best;
}
SkPoint CableLane::onCable(size_t i) const {  // the middle of its first stretch: the part no other cable shares
  if (i >= fDrawn.size() || fDrawn[i].pts.size() < 2) return {0, 0};
  const auto& p = fDrawn[i].pts;
  return {(p[0].x() + p[1].x()) / 2, p[0].y() + (p[1].y() - p[0].y()) * 0.8f};
}

// ============================================================================================ drawing

void CableLane::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const Theme& th = x.th;
  song::Song* S = fP->song();
  fDrawn.clear();
  c->drawRect(b, fillP(mix(th.panel, SK_ColorBLACK, 0.8f)));
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(b.centerX() - 16, 0.5f, 32, 2), 1, 1), fillP(withAlpha(th.mut, fSizing ? 1.f : 0.6f)));
  if (!S) return;
  const SkRect a = fP->stripsArea()->winRect().makeOffset(-winRect().left(), 0);
  c->save();
  c->clipRect(SkRect::MakeLTRB(a.left(), 0, a.right(), b.bottom() - kLegendH));
  const std::vector<Cable> L = cables();
  if (fP->opts.cableCurved) drawCurved(c, x, L);
  else drawTidy(c, x, L);
  if (fHover >= 0 && fHover < (int)fDrawn.size()) {
    const Drawn& d = fDrawn[fHover];
    c->drawPath(d.path, cableP(withAlpha(strip::shownCol(S->tracks[d.c.from].color), 0.35f), d.c.kind, 5, false));
    c->drawPath(d.path, cableP(strip::shownCol(S->tracks[d.c.from].color), d.c.kind, 0.8f));
  }
  auto sock = [&](SkPoint p, SkColor col) {
    c->drawCircle(p, 5, fillP(th.panel));
    SkPaint s = fillP(col);
    s.setStroke(true);
    s.setStrokeWidth(1.6f);
    c->drawCircle(p, 4.2f, s);
  };
  for (int i = 0; i < (int)S->tracks.size() && i < (int)fP->strips().size(); ++i)
    if (!fP->strips()[i]->hidden()) sock(dot(i), strip::shownCol(S->tracks[i].color));
  c->restore();
  sock(dot(-1), th.ink);
}

void CableLane::drawTidy(SkCanvas* c, const Ctx& x, const std::vector<Cable>& L) {
  song::Song* S = fP->song();
  const float sy = kDotY, top = sy + 7, y0 = sy + 18, H = bounds().height() - kLegendH;
  std::vector<Group> G = plan(L, [this](int t) { return xOf(t); }, fLevels);
  const float gap = fLevels > 1 ? std::clamp((H - 5 - y0) / (fLevels - 1), 3.f, 44.f) : 0;
  std::map<int, int> into, intoAt, outOf, outAt;
  for (const Group& g : G) {
    ++into[g.to];
    for (size_t i : g.it) ++outOf[stripOf(L[i].from)];
  }
  const SkColor under = mix(x.th.panel, SK_ColorBLACK, 0.8f);
  for (const Group& g : G) {
    const float xT = g.x + (intoAt[g.to]++ - (into[g.to] - 1) / 2.f) * 8, y = y0 + g.level * gap;
    const SkColor tc = strip::shownCol(S->tracks[g.to].color);
    const float r = std::max(0.f, std::min(5.f, y - top - 1));
    std::vector<std::pair<size_t, float>> xs;
    float lo = xT, hi = xT;
    for (size_t i : g.it) {
      const int s = stripOf(L[i].from), n = outOf[s];
      const float w = fP->strips()[s]->frame().width();
      const float x1 = xOf(L[i].from) + (outAt[s]++ - (n - 1) / 2.f) * std::min(5.f, w * 0.3f / std::max(1, n));
      xs.push_back({i, x1});
      lo = std::min(lo, x1);
      hi = std::max(hi, x1);
    }
    // the shared line, in the colour of the channel it goes into
    SkPath t;
    if (xT <= lo + 0.5f) { t.moveTo(xT, top); t.lineTo(xT, y - r); t.quadTo(xT, y, xT + r, y); }
    else t.moveTo(lo + r, y);
    if (xT >= hi - 0.5f) { t.lineTo(xT - r, y); t.quadTo(xT, y, xT, y - r); t.lineTo(xT, top); }
    else t.lineTo(hi - r, y);
    if (xT > lo + 0.5f && xT < hi - 0.5f) { t.moveTo(xT, y); t.lineTo(xT, top); }
    c->drawPath(t, cableP(under, g.kind, 2.6f, false));
    c->drawPath(t, cableP(tc, g.kind));
    SkPath arrow;
    arrow.moveTo(xT - 4, sy + 12); arrow.lineTo(xT, sy + 5); arrow.lineTo(xT + 4, sy + 12); arrow.close();
    c->drawPath(arrow, fillP(tc));
    if (gap >= 11 || fLevels == 1) {
      const bool right = xT >= hi - 0.5f;
      txt(c, x, std::string(kKinds[g.kind].line) + " to " + S->tracks[g.to].name, right ? xT - 9 : xT + 9, y - 3.5f, 9, tc, right);
    }
    for (auto& [i, x1] : xs) {
      const Cable& k = L[i];
      const float s = x1 < xT ? 1 : -1, rr = std::min(r, std::fabs(xT - x1) / 2);
      const float op = k.kind == Cable::Send ? 0.55f + 0.45f * std::min(1., k.level / 0.7) : k.off ? 0.4f : 1;
      SkPath d, full;
      d.moveTo(x1, sy); d.lineTo(x1, y - rr); d.quadTo(x1, y, x1 + s * rr, y);
      full = d;
      full.lineTo(xT - s * rr, y); full.quadTo(xT, y, xT, y - rr); full.lineTo(xT, top);
      c->drawPath(d, cableP(under, k.kind, 2.6f, false));
      c->drawPath(d, cableP(withAlpha(strip::shownCol(S->tracks[k.from].color), op), k.kind));
      fDrawn.push_back({k, full, {{x1, sy}, {x1, y}, {xT, y}, {xT, top}}});
    }
  }
}

void CableLane::drawCurved(SkCanvas* c, const Ctx& x, const std::vector<Cable>& L) {
  song::Song* S = fP->song();
  const float sy = kDotY, maxSag = std::max(6.f, bounds().height() - kLegendH - sy - 5);
  fLevels = 1;
  std::map<int, int> into, intoAt, outOf, outAt;
  auto ok = [&](const Cable& k) { return shows(k) && stripOf(k.from) != stripOf(k.to); };
  for (const Cable& k : L) if (ok(k)) { ++into[stripOf(k.to)]; ++outOf[stripOf(k.from)]; }
  const SkColor under = mix(x.th.panel, SK_ColorBLACK, 0.8f);
  for (const Cable& k : L) {
    if (!ok(k)) continue;
    const int a = stripOf(k.from), b = stripOf(k.to);
    const float wa = fP->strips()[a]->frame().width(), wb = fP->strips()[b]->frame().width();
    const float x1 = xOf(a) + (outAt[a]++ - (outOf[a] - 1) / 2.f) * std::min(4.f, wa * 0.3f / outOf[a]);
    const float x2 = xOf(b) + (intoAt[b]++ - (into[b] - 1) / 2.f) * std::min(9.f, wb * 0.5f / into[b]);
    const float dx = std::fabs(x2 - x1);
    const float sag = std::clamp(maxSag * (1 - std::exp(-dx / 240)) + 5 - (dx > 160 ? (k.from % 4) * 3 : 0) + (k.kind == Cable::Out ? -2 : k.kind == Cable::Side ? 3 : 0), 5.f, maxSag);
    const float op = k.kind == Cable::Send ? 0.5f + 0.5f * std::min(1., k.level / 0.7) : k.off ? 0.4f : 1;
    const float s = sag * 1.33f;
    SkPath d;
    d.moveTo(x1, sy);
    d.cubicTo(x1, sy + s, x2, sy + s, x2, sy);
    const SkColor col = strip::shownCol(S->tracks[k.from].color);
    c->drawPath(d, cableP(under, k.kind, 2.6f, false));
    c->drawPath(d, cableP(withAlpha(col, op), k.kind));
    c->drawCircle(x2, sy, 2.6f, fillP(col));
    std::vector<SkPoint> pts;
    for (int i = 0; i <= 20; ++i) {
      const float t = i / 20.f, u = 1 - t;
      pts.push_back({x1 * (u * u * u + 3 * u * u * t) + x2 * (3 * u * t * t + t * t * t), sy + s * 3 * u * t});
    }
    fDrawn.push_back({k, d, std::move(pts)});
  }
}

// ============================================================================================ the hand

void CableLane::hover(int i) {
  if (i == fHover) return;
  fHover = i;
  song::Song* S = fP->song();
  if (i >= 0 && S) {
    const Cable& c = fDrawn[i].c;
    std::string what = c.kind == Cable::Send ? "send at " + percent(c.level) : c.kind == Cable::Out ? "plays through it" : c.mod >= 0 ? "sidechain follower" : "sidechain of an effect";
    if (c.off) what += " (switched off)";
    tip = S->tracks[c.from].name + " to " + S->tracks[c.to].name + ": " + what + ". Click to change or remove.";
    fP->markStrips(stripOf(c.from), stripOf(c.to), strip::shownCol(S->tracks[c.from].color));
  } else {
    tip.clear();
    fP->markStrips(-2, -2, 0);
  }
  invalidate();
}

void CableLane::hoverChanged() { if (!hovered() && fDragFrom < 0) hover(-1); }

// the handle has the upper edge to itself, then a dot, then a cable; where nothing else is the handle reaches a little further
CableLane::Takes CableLane::takes(SkPoint p) const {
  if (p.y() < kHandleH) return Takes::Handle;
  if (dotAt(p) >= 0) return Takes::Dot;
  if (cableAt(p) >= 0) return Takes::Cable;
  return p.y() < 7 ? Takes::Handle : Takes::Nothing;
}

Cursor CableLane::cursorAt(SkPoint p, uint32_t) const {
  if (fSizing) return Cursor::SizeV;
  if (fDragFrom >= 0) return Cursor::None;
  switch (takes(p)) {
    case Takes::Handle: return Cursor::SizeV;
    case Takes::Dot: case Takes::Cable: return Cursor::Point;
    default: return Cursor::None;
  }
}
std::string CableLane::hintAt(SkPoint p) const { return takes(p) == Takes::Handle ? "Channels' height \xC2\xB7 Drag: the levels, faders and pictures get taller or shorter" : ""; }

bool CableLane::scroll(const ScrollEvent& e, SkPoint) {
  fP->scrollStrips(std::fabs(e.dx) > std::fabs(e.dy) ? e.dx : e.dy);
  return true;
}

bool CableLane::pointer(const PointerEvent& e, SkPoint p) {
  const SkRect w = winRect();
  const SkPoint win{w.left() + p.x(), w.top() + p.y()};
  if (e.kind == PointerEvent::Down) {
    if (e.button != 0) return true;
    fDown = win;
    fMoved = false;
    const Takes what = takes(p);
    if (what == Takes::Dot) { hover(-1); fDragFrom = dotAt(p); return true; }
    if (what == Takes::Cable) { openCable(Cable(fDrawn[(size_t)cableAt(p)].c), win); return true; }
    if (what == Takes::Handle) {  // the handle between the channels and the lane: the channels' height
      fSizing = true;
      fPanelH0 = fP->panelHeight();
      fBody0 = fP->channelsHeight();
      fLane0 = bounds().height();
      invalidate();
    }
    return true;
  }
  if (fSizing) {
    // Ilja, 24 Dec 2026: this handle resizes "the levels and everything", not the cables. The channels' foot follows the
    // pointer, the Mixer grows or shrinks with it, and the lane under them stays as tall as its cables need.
    if (e.kind == PointerEvent::Move) {
      const float to = std::max(60.f, fBody0 + std::round(win.y() - fDown.y()));
      const float around = fPanelH0 - fBody0 - fLane0;  // what is neither channels nor lane
      fP->setPanelHeight(to + around + (to >= kChannelsKeep ? need() : kMin));
    } else {
      fSizing = false;
      fP->optsChanged();
      if (fP->onPlace && !fP->onDesk() && !fP->filled()) fP->onPlace(fP->place().x(), fP->place().y(), fP->savedWidth(), fP->panelHeight());
    }
    return true;
  }
  if (fDragFrom >= 0) {
    song::Song* S = fP->song();
    if (e.kind == PointerEvent::Move) {
      if (!fMoved && std::hypot(win.x() - fDown.x(), win.y() - fDown.y()) < 4) return true;
      fMoved = true;
      const SkRect a = fP->stripsArea()->winRect();
      if (win.x() < a.left() + 36) fP->scrollStrips(14);
      else if (win.x() > a.right() - 36 && win.x() < a.right()) fP->scrollStrips(-14);
      const SkPoint d = dot(fDragFrom);
      fP->dragCable({w.left() + d.x(), w.top() + d.y()}, win, strip::shownCol(S->tracks[fDragFrom].color));
      const int t = targetAt(win);
      bool any = false;
      if (t != -2 && t != fDragFrom) for (const MenuItem& m : connectItems(fDragFrom, t)) any |= m.run && !m.disabled;
      if (t == -2 || t == fDragFrom) fP->markStrips(-2, -2, 0);
      else fP->markStrips(t, -2, any ? fP->window()->theme().ok : fP->window()->theme().rec);
      return true;
    }
    if (e.kind == PointerEvent::Up) {
      const int from = std::exchange(fDragFrom, -1);
      fP->dragCable({0, 0}, {0, 0}, 0);
      fP->markStrips(-2, -2, 0);
      if (!S || from >= (int)S->tracks.size()) return true;
      const std::string A = S->tracks[from].name;
      if (!fMoved) { window()->notify("Drag from this dot to another channel to connect " + A, 0); return true; }
      const int t = targetAt(win);
      if (t == -2 || t == from) return true;
      std::vector<MenuItem> it = connectItems(from, t);
      if (it.empty()) { window()->notify(t < 0 ? A + " already plays into the Master" : "Nothing to connect here", 0); return true; }
      MenuItem head{"Connect " + A + " to " + (t < 0 ? "Master" : S->tracks[t].name)};
      head.head = true;
      it.insert(it.begin(), head);
      fP->lastLayer = openMenu(*window(), it, win);
    }
    return true;
  }
  if (e.kind == PointerEvent::Move) { hover(takes(p) == Takes::Cable ? cableAt(p) : -1); return true; }
  return e.kind == PointerEvent::Up;
}

// ============================================================================================ changes

std::vector<MenuItem> CableLane::connectItems(int a, int b) {
  std::vector<MenuItem> it;
  song::Song* S = fP->song();
  if (!S || a < 0 || a == b || a >= (int)S->tracks.size() || b >= (int)S->tracks.size()) return it;
  const song::Track A = S->tracks[a];
  const std::string out = A.out.empty() ? A.grp : A.out;
  MixerPanel* P = fP;
  auto grey = [](std::string s) { MenuItem m{std::move(s)}; m.disabled = true; return m; };
  if (b < 0) {
    if (!out.empty() && out != "master")
      it.push_back({"Output to Master", [P, a] { P->song()->label("Output to Master"); P->song()->setOut(a, "master"); ++P->cablesMade; P->commit(true); }});
    return it;
  }
  const song::Track B = S->tracks[b];
  if (B.kind == "return" && A.kind != "return") {
    Cable have{Cable::Send, a, b};
    for (auto& [r, lv] : A.sends) if (r == B.id) have.level = lv;
    if (have.level > 0) it.push_back({"Change send to " + B.name + "…", [this, have] { openCable(have, {-1, -1}); }});
    else it.push_back({"Send to " + B.name, [P, a, B] {
      song::Song* s = P->song();
      s->label("Send to " + B.name);
      s->setSend(a, B.id, 0.5);
      if (P->opts.sendPre) { s->amendNext(); s->setSendPre(a, B.id, true); }
      ++P->cablesMade;
      P->commit(true);
    }});
  }
  if (B.kind == "group" && A.kind != "return") {
    if (out == B.id) it.push_back(grey("Already plays through " + B.name));
    else if (!S->outLoops(a, B.id))
      it.push_back({"Output to " + B.name, [P, a, B] { P->song()->label("Output to " + B.name); P->song()->setOut(a, B.id == P->song()->tracks[a].grp ? "" : B.id); ++P->cablesMade; P->commit(true); }});
  }
  // sidechains: what is there on B can listen to A, or something new
  if (!it.empty()) it.push_back({"-"});
  it.push_back(grey("Sidechain into " + B.name));
  auto edit = [P, b](const std::string& label, std::function<bool(Value&)> f, bool reload) {
    P->song()->editTrack(b, label.c_str(), f);
    ++P->cablesMade;
    P->screen()->edited(reload);
  };
  const Value T = S->trackValue(b), F = T.get("fx"), M = T.get("mods");
  for (size_t j = 0; j < M.size(); ++j) {
    if (M.at(j).get("type").str() != "side") continue;
    const bool cur = M.at(j).get("p").get("src").str() == A.id;
    MenuItem m{"Modulator " + std::to_string(j + 1) + " (sidechain follower) follows " + A.name};
    m.check = true;
    m.checked = m.disabled = cur;
    m.run = [edit, j, A] {
      edit("Sidechain from " + A.name, [j, A](Value& t) {
        Value ms = t.get("mods"), mo = ms.at(j);
        t = fm::objWith(t, fm::key("mods"), withItem(ms, j, fm::objWith(mo, fm::key("p"), fm::objWith(mo.get("p"), fm::key("src"), Value::str(A.id)))));
        return true;
      }, true);
    };
    it.push_back(m);
  }
  const bool loops = dev::feeds(S->value().get("tracks"), B.id, A.id);
  for (size_t j = 0; j < F.size(); ++j) {
    const std::string ty(F.at(j).get("type").str());
    if (ty != "side" && !dev::hasSidechain(ty)) continue;
    const FxInfo* fi = fxInfo(ty);
    const bool cur = sourceOf(F.at(j)) == A.id;
    MenuItem m{std::string(fi ? fi->name : "Effect") + " in slot " + std::to_string(j + 1) + (ty == "side" ? ": mark " + A.name + " as its source" : " listens to " + A.name)};
    m.check = true;
    m.checked = cur;
    m.disabled = cur || (ty != "side" && loops);
    m.run = [edit, j, A] {
      edit("Sidechain from " + A.name, [j, A](Value& t) {
        Value fs = t.get("fx");
        t = fm::objWith(t, fm::key("fx"), withItem(fs, j, dev::withSidechain(fs.at(j), A.id)));
        return true;
      }, true);
    };
    it.push_back(m);
  }
  it.push_back({"New sidechain follower that ducks " + B.name, [edit, A, B] {
    edit("Duck " + B.name + " with " + A.name, [A, B](Value& t) {
      Value mo = dev::newModulator("side");
      fm::ObjBuilder r;
      r.set(fm::key("pid"), Value::str("t:" + B.id + ":vol"));
      r.set(fm::key("d"), Value::num(0.5));
      mo = fm::objWith(mo, fm::key("p"), fm::objWith(mo.get("p"), fm::key("src"), Value::str(A.id)));
      mo = fm::objWith(mo, fm::key("routes"), fm::makeArr({r.build()}));
      Value ms = t.get("mods").isArr() ? t.get("mods") : fm::emptyArr();
      t = fm::objWith(t, fm::key("mods"), withItem(ms, ms.size(), mo));
      return true;
    }, true);
  }});
  it.push_back({"Add a Sidechain effect to " + B.name, [P, edit, A, b] {
    const FxInfo* fi = fxInfo("side");
    if (!fi) return;
    P->song()->label("Add Sidechain");
    P->song()->addFx(b, "side", fi->defaults);
    P->song()->amendNext();
    edit("Add Sidechain", [A](Value& t) {
      Value fs = t.get("fx");
      if (!fs.size()) return false;
      t = fm::objWith(t, fm::key("fx"), withItem(fs, fs.size() - 1, dev::withSidechain(fs.at(fs.size() - 1), A.id)));
      return true;
    }, true);
  }});
  return it;
}

void CableLane::remove(const Cable& c) {
  song::Song* S = fP->song();
  if (!S || c.from >= (int)S->tracks.size() || c.to >= (int)S->tracks.size()) return;
  const std::string B = S->tracks[c.to].id;
  if (c.kind == Cable::Send) { S->label("Stop sending to " + S->tracks[c.to].name); S->removeSend(c.from, B); fP->commit(true); return; }
  if (c.kind == Cable::Out) {  // on to the group around it, else straight to the Master
    const std::string up = S->tracks[c.to].grp;
    S->label("Take out of " + S->tracks[c.to].name);
    S->setOut(c.from, up.empty() ? "master" : up);
    fP->commit(true);
    return;
  }
  S->editTrack(c.to, "Remove sidechain", [c](Value& t) {
    const char* key = c.mod >= 0 ? "mods" : "fx";
    Value xs = t.get(key);
    const size_t i = (size_t)(c.mod >= 0 ? c.mod : c.fx);
    if (i >= xs.size()) return false;
    t = fm::objWith(t, fm::key(key), withItem(xs, i, c.mod >= 0 ? Value() : dev::withSidechain(xs.at(i), "")));
    return true;
  });
  fP->screen()->edited(true);
}

View* CableLane::openCable(const Cable& c, SkPoint win) {
  song::Song* S = fP->song();
  Window* W = window();
  if (!S || !W) return nullptr;
  const song::Track A = S->tracks[c.from], B = S->tracks[c.to];
  if (c.kind == Cable::Side && c.mod < 0 && c.fx >= 0 && c.fx < (int)B.fx.size() && B.fx[c.fx].type == "duck" && fP->openDuck) {
    fP->openDuck(B.id, B.fx[c.fx].id);  // a Ducker has a window of its own for this, with its source and a way to remove it
    return nullptr;
  }
  if (win.x() < 0) win = {winRect().left() + dot(c.from).x(), winRect().top() + kDotY};
  auto box = std::make_unique<Box>(Box::Panel, 8, true);
  View* P = box.get();
  P->padding(10).gap(7).width(300);
  P->add<Label>(A.name + " to " + B.name, 3, Label::Ink, 700);
  P->add<Label>(kKinds[c.kind].name, 1, Label::Lab);
  MixerPanel* M = fP;
  std::string rm;
  if (c.kind == Cable::Send) {
    P->add<Label>("A copy of " + A.name + " goes to the return " + B.name + ". This is the same amount as its bar under Sends.", 2)->width(280);
    View* r = P->add<View>();
    r->row().gap(8).alignItems(1);
    r->add<Label>("Send level", 2);
    Slider* s = r->add<Slider>(150);
    Label* n = r->add<Label>(percent(c.level), 2, Label::Ink);
    s->defaultValue = 0.5f;
    s->onRelease = true;
    s->setValue((float)c.level);
    s->onDrag = [M, n, A, B](float v) { n->setText(percent(v)); M->live(B.id, "send", v, A.id); };
    s->onChange = [M, n, A, B](float v) {
      song::Song* q = M->song();
      const int a = q ? q->trackIndex(A.id) : -1;
      if (a < 0) return;
      n->setText(percent(v));
      bool had = false;
      for (auto& [id, lv] : q->tracks[a].sends) had |= id == B.id && lv > 0;
      q->label("Send to " + B.name);
      q->setSend(a, B.id, v);
      M->commit(!had || v <= 0);
    };
    rm = "Stop sending";
  } else if (c.kind == Cable::Out) {
    P->add<Label>(A.name + " plays through the group " + B.name + ": its sound goes through the effects and fader of " + B.name + ".", 2)->width(280);
    const int up = S->trackIndex(B.grp);
    rm = "Take out of " + B.name + " (to " + (up >= 0 ? S->tracks[up].name : "Master") + ")";
  } else if (c.mod >= 0) {
    P->add<Label>("A sidechain follower on " + B.name + " follows the level of " + A.name + (c.off ? " (switched off)." : "."), 2)->width(280);
    if (!S->trackValue(c.to).get("mods").at((size_t)c.mod).get("routes").size())
      P->add<Label>("It moves nothing yet: open it in the devices and pick a knob.", 1, Label::Lab)->width(280);
    rm = "Remove follower";
  } else {
    const std::string ty = c.fx < (int)B.fx.size() ? B.fx[c.fx].type : "";
    const FxInfo* fi = fxInfo(ty);
    P->add<Label>(ty == "side" ? "Sidechain effect on " + B.name + " has " + A.name + " marked as its source. It pumps in time with the song."
                               : std::string(fi ? fi->name : "An effect") + " on " + B.name + " listens to " + A.name + (c.off ? " (switched off)." : "."), 2)->width(280);
    rm = "Remove source";
  }
  View* row = P->add<View>();
  row->row().gap(6);
  if (c.kind != Cable::Send)
    row->add<Button>("Show " + B.name, [W, P, M, B] {
      const int b = M->song() ? M->song()->trackIndex(B.id) : -1;
      W->closeLayer(P);
      if (b < 0) return;
      M->screen()->selectTrack(b);
      if (M->goDevice) M->goDevice(b, "");
    });
  row->add<Button>(rm, [this, W, P, c] { W->closeLayer(P); remove(c); });
  const float h = 150;
  const float px = std::clamp(win.x() + 10, 4.f, std::max(4.f, W->size().width() - 306)), py = std::clamp(win.y() - h - 10, 4.f, std::max(4.f, W->size().height() - h - 6));
  return fP->lastLayer = W->openLayer(std::move(box), {px, py});
}

// ============================================================================================ arrangement rail

namespace {
// from the top: the bar, "Follow" over the harmony sources, "Play" over the keyboards. The names and the key stand left of the dots,
// the cables run right of them
constexpr float kTop = 28, kSourceX = 112, kSongY = 55, kPushY = 73, kInputY = 111, kSourceStep = 18, kLaneGap = 7;
constexpr int kRailLanes = 11;
constexpr float kListHead = 22, kListRow = 18;
constexpr SkColor kGold = 0xffffc94d, kViolet = 0xffc58bff;   // colour: a cable keeps its colour in every theme, it says what runs through it

Value field(const Value& object, const char* name, Value value) {
  return fm::objWith(object.isObj() ? object : fm::emptyObj(), fm::key(name), std::move(value));
}

bool cableTrack(const song::Song* s, int t) {
  return s && t >= 0 && t < (int)s->tracks.size() && s->tracks[t].sound() && s->tracks[t].inst && !s->tracks[t].frozen;
}

bool magnetTrack(const song::Song* s, int t) {
  return cableTrack(s, t) && fm::scene::magnetPitched(s->trackValue(t).get("inst"));
}

size_t playSlot(const Value& inputs, const std::string& id) {
  for (size_t i = 0; i < inputs.size(); ++i)
    if (inputs.at(i).get("source").str() == id) return i;
  return inputs.size();
}

float distanceTo(SkPoint p, SkPoint a, SkPoint b) {
  const float dx = b.x() - a.x(), dy = b.y() - a.y(), d = dx * dx + dy * dy;
  const float t = d > 0 ? std::clamp(((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / d, 0.f, 1.f) : 0;
  return std::hypot(p.x() - a.x() - t * dx, p.y() - a.y() - t * dy);
}

void appendPoint(std::vector<SkPoint>& path, SkPoint p) {
  if (!path.empty() && path.back() == p) return;
  if (path.size() > 1) {
    const SkPoint a = path[path.size() - 2], b = path.back();
    if ((a.x() == b.x() && b.x() == p.x()) || (a.y() == b.y() && b.y() == p.y())) {
      if (distanceTo(b, a, p) == 0) { path.back() = p; return; }
    }
  }
  path.push_back(p);
}

void squareTo(std::vector<SkPoint>& path, SkPoint p) {
  const SkPoint a = path.back();
  if (a.x() != p.x() && a.y() != p.y()) appendPoint(path, {p.x(), a.y()});
  appendPoint(path, p);
}

void simplifyStroke(const std::vector<SkPoint>& stroke, size_t a, size_t b, std::vector<SkPoint>& points) {
  float error = 10;
  size_t furthest = a;
  for (size_t i = a + 1; i < b; ++i) {
    const float d = distanceTo(stroke[i], stroke[a], stroke[b]);
    if (d > error) { error = d; furthest = i; }
  }
  if (furthest == a) return;
  simplifyStroke(stroke, a, furthest, points);
  points.push_back({std::round(stroke[furthest].x() / 8) * 8, std::round(stroke[furthest].y() / 8) * 8});
  simplifyStroke(stroke, furthest, b, points);
}

std::string fitName(const Ctx& x, std::string name, float room) {  // a long name ends in ..., never mid letter
  SkFont f = x.text.ui();
  f.setSize(10);
  if (utf8::width(f, name) <= room) return name;
  while (!name.empty() && utf8::width(f, name + "\xE2\x80\xA6") > room) {
    do name.pop_back(); while (!name.empty() && ((unsigned char)name.back() & 0xC0) == 0x80);
    if (!name.empty() && (unsigned char)name.back() >= 0xC0) name.pop_back();
  }
  return name + "\xE2\x80\xA6";
}

SkColor cableColour(Cable::Kind kind) { return kind == Cable::Magnet ? kGold : kViolet; }

// a device on a cable: a small box with its range in it
void deviceSign(SkCanvas* c, SkPoint at, SkColor ground, SkColor colour) {
  const SkRect box = SkRect::MakeXYWH(at.x() - 5, at.y() - 5, 10, 10);
  c->drawRect(box, fillP(ground));
  SkPaint edge = fillP(colour);
  edge.setStroke(true);
  edge.setStrokeWidth(1.2f);
  c->drawRect(box, edge);
  c->drawRect(SkRect::MakeXYWH(at.x() - 2.5f, at.y() - 1, 5, 2), fillP(colour));
}
}  // namespace

TrackCableRail::TrackCableRail(ArrangeScreen* screen) : fScreen(screen) {
  width(kWidth).shrink(0);
  clips = true;
  outset = 0;
  auto* bar = add<View>();
  bar->row().height(20).shrink(0).gap(3);
  fTidyButton = bar->add<Button>("Tidy", [this] { tidy(); });
  fTidyButton->width(62);
  fTidyButton->tip = "Clear pencil bends and pack cable lanes";
#ifdef __EMSCRIPTEN__
  fTidyButton->setEnabled(false);
  fTidyButton->tip = "Tidy needs the desktop app";
#endif
  auto* menu = bar->add<Button>("Options")->drop();
  menu->grow();
  menu->onClick = [this, menu] { const SkRect r = menu->winRect(); options({r.left(), r.bottom()}); };
  auto* close = bar->add<Button>("\xC3\x97", [this] { fScreen->showTrackCables(false); });
  close->width(22);
  close->tip = "Close cables";
}

std::optional<std::vector<std::string>> TrackCableRail::playTargets(const ArrangeScreen& screen, const std::string& source) {
  std::optional<std::vector<std::string>> result;
  const auto* s = screen.song();
  if (!s || source.empty()) return result;
  for (int t = 0; t < (int)s->tracks.size(); ++t) {
    const Value inputs = s->trackValue(t).get("playCables");
    const size_t slot = playSlot(inputs, source);
    if (slot == inputs.size()) continue;
    if (!result) result.emplace();
    if (!isOff(inputs.at(slot).get("on")) && cableTrack(s, t)) result->push_back(s->tracks[t].id);
  }
  return result;
}

song::CableGate TrackCableRail::gate(const ArrangeScreen& screen, const std::string& source, const std::string& track) {
  const auto* s = screen.song();
  const int t = s ? s->trackIndex(track) : -1;
  if (t < 0) return {};
  const Value inputs = s->trackValue(t).get("playCables");
  return song::CableGate::read(inputs.at(playSlot(inputs, source)));
}

song::CableGate TrackCableRail::gateOf(const TrackCable& cable) const {
  if (cable.kind == Cable::Play) return gate(*fScreen, cable.source, cable.target);
  const auto* s = fScreen->song();
  const int t = s ? s->trackIndex(cable.target) : -1;
  return t < 0 ? song::CableGate{} : song::CableGate::read(s->trackValue(t).get("kmag"));
}

bool TrackCableRail::setGate(const TrackCable& cable, const song::CableGate& gate) {
  auto* s = fScreen->song();
  const int t = s ? s->trackIndex(cable.target) : -1;
  if (t < 0) return false;
  const bool magnet = cable.kind == Cable::Magnet;
  auto with = [](Value v, const char* name, bool open, int from, int to) {
    return open ? fm::objWithout(v, fm::key(name)) : field(v, name, fm::makeArr({Value::num(from), Value::num(to)}));
  };
  const bool changed = s->editTrack(t, "Cable device", [&](Value& track) {
    if (magnet) {
      if (!track.get("kmag").isObj()) return false;
      track = field(track, "kmag", with(track.get("kmag"), "keys", gate.anyKey(), gate.low, gate.high));
      return true;
    }
    const Value inputs = track.get("playCables");
    const size_t i = playSlot(inputs, cable.source);
    if (i == inputs.size()) return false;
    const Value route = with(with(inputs.at(i), "keys", gate.anyKey(), gate.low, gate.high), "touch", gate.anyTouch(), gate.soft, gate.hard);
    track = field(track, "playCables", withItem(inputs, i, route));
    return true;
  });
  if (changed) { fScreen->edited(magnet); refresh(); }
  return changed;
}

std::string TrackCableRail::gateText(const song::CableGate& g) {
  std::string r;
  if (!g.anyKey()) r = pr::noteName(g.low) + " to " + pr::noteName(g.high);
  if (!g.anyTouch()) r += (r.empty() ? "Touch " : ", touch ") + std::to_string(g.soft) + " to " + std::to_string(g.hard);
  return r;
}

// Key Range or Touch Range: from, to, and for keys the two hands in one click
View* TrackCableRail::openGate(const TrackCable& cable, bool touch, SkPoint win) {
  Window* W = window();
  const auto* s = fScreen->song();
  const int t = s ? s->trackIndex(cable.target) : -1;
  if (!W || t < 0) return nullptr;
  auto box = std::make_unique<Box>(Box::Panel, 8, true);
  View* P = box.get();
  P->padding(10).gap(7).width(286);
  P->add<Label>(touch ? "Touch Range" : "Key Range", 3, Label::Ink, 700);
  P->add<Label>(sourceName(cable) + " to " + s->tracks[t].name, 1, Label::Lab);
  P->add<Label>(cable.kind == Cable::Magnet ? "Keys in this range follow chords. Others play as pressed."
                : touch ? "Only keys struck this hard play this track." : "Only these keys play this track.", 2)->width(266);
  const int first = touch ? 1 : 0;
  auto say = [touch](int v) { return touch ? std::to_string(v) : pr::noteName(v); };
  const auto now = gateOf(cable);
  Slider* ends[2];
  Label* reads[2];
  for (int i = 0; i < 2; ++i) {
    View* row = P->add<View>();
    row->row().gap(8).alignItems(1);
    row->add<Label>(i ? "To" : "From", 2)->width(34);
    ends[i] = row->add<Slider>(170);
    const int v = touch ? (i ? now.hard : now.soft) : (i ? now.high : now.low);
    reads[i] = row->add<Label>(say(v), 2, Label::Ink);
    reads[i]->width(36);
    ends[i]->steps = 128 - first;
    ends[i]->defaultValue = i ? 1.f : 0.f;
    ends[i]->onRelease = true;
    ends[i]->setValue(float(v - first) / (127 - first));
  }
  const size_t serial = fSongSerial;
  auto value = [first](float v) { return first + (int)std::lround(v * (127 - first)); };
  auto put = [=, this](int from, int to) {  // and what the song holds afterwards is what the window shows
    if (fSongSerial != serial) return;
    song::CableGate g = gateOf(cable);
    (touch ? g.soft : g.low) = from;
    (touch ? g.hard : g.high) = to;
    setGate(cable, g);
    const int v[] = {from, to};
    for (int i = 0; i < 2; ++i) { ends[i]->setValue(float(v[i] - first) / (127 - first)); reads[i]->setText(say(v[i])); }
  };
  for (int i = 0; i < 2; ++i) {
    ends[i]->onDrag = [=](float v) { reads[i]->setText(say(value(v))); };
    ends[i]->onChange = [=, this](float v) {  // the two ends never pass each other: the one that moves takes the other along
      const auto g = gateOf(cable);
      const int x = value(v), other = touch ? (i ? g.soft : g.hard) : (i ? g.low : g.high);
      i ? put(std::min(x, other), x) : put(x, std::max(x, other));
    };
  }
  View* row = P->add<View>();
  row->row().gap(6);
  if (!touch) {
    row->add<Button>("Below " + pr::noteName(60), [put] { put(0, 59); })->tip = "Left hand";
    row->add<Button>("From " + pr::noteName(60), [put] { put(60, 127); })->tip = "Right hand";
  } else {
    row->add<Button>("Soft", [put] { put(1, 79); })->tip = "Touch 1 to 79";
    row->add<Button>("Hard", [put] { put(80, 127); })->tip = "Touch 80 to 127";
  }
  row->add<Button>("All", [put, first] { put(first, 127); })->tip = "Takes device off cable";
  const float h = 170;
  return W->openLayer(std::move(box), {std::clamp(win.x() + 10, 4.f, std::max(4.f, W->size().width() - 292)),
                                       std::clamp(win.y() - 20, 4.f, std::max(4.f, W->size().height() - h - 6))});
}

bool TrackCableRail::followsInLoop(const TrackCable& cable) const {
  const auto* s = fScreen->song();
  std::string id = cable.source;
  // Follow saved links, including paused ones. A paused link must be safe to switch back on.
  for (size_t n = 0; !id.empty() && n < s->tracks.size(); ++n) {
    if (id == cable.target) return true;
    const int t = s->trackIndex(id);
    if (t < 0) return false;
    id = fm::scene::magnetLeader(s->trackValue(t));
  }
  return !id.empty();
}

bool TrackCableRail::connect(const TrackCable& cable) { return change(cable, true, true); }
bool TrackCableRail::setOn(const TrackCable& cable, bool on) { return change(cable, on); }
bool TrackCableRail::remove(const TrackCable& cable) { return change(cable, std::nullopt); }

bool TrackCableRail::change(const TrackCable& cable, std::optional<bool> on, bool create, const char* source) {
  auto* s = fScreen->song();
  const int t = s ? s->trackIndex(cable.target) : -1;
  if (t < 0 || (create && !cableTrack(s, t))) return false;
  if (create && cable.kind == Cable::Magnet &&
      (!magnetTrack(s, t) || (!cable.source.empty() && !al::magnet::isPushSource(cable.source) &&
                             !magnetTrack(s, s->trackIndex(cable.source))))) {
    if (window()) window()->notify("Magnet needs a pitched instrument", 0);
    return false;
  }
  if (cable.kind == Cable::Magnet && on.value_or(false) && followsInLoop(cable)) {
    if (window()) window()->notify("Magnet cable would make a loop", 0);
    return false;
  }
  const auto input = std::find_if(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) { return k.id == cable.source; });
  if (create && cable.kind == Cable::Play && (cable.source.empty() || input == fKeyboards.end())) return false;
  const bool pushPin = cable.kind == Cable::Play && input != fKeyboards.end() && input->push;
  const Value savedPins = s->trackValue(t).get("playCables");
  const bool changesHarmony = cable.kind == Cable::Magnet || pushPin ||
      savedPins.at(playSlot(savedPins, cable.source)).get("push").boolean();
  const char* label = source ? "Change harmony source" : create ? "Connect cable" : on ? (*on ? "Enable cable" : "Disable cable") : "Remove cable";
  const bool changed = s->editTrack(t, label, [&](Value& track) {
    if (cable.kind == Cable::Play) {
      const auto inputs = track.get("playCables");
      const size_t i = playSlot(inputs, cable.source);
      if (!create && i == inputs.size()) return false;
      Value route = inputs.at(i);
      if (on) {
        route = field(route, "source", Value::str(cable.source));
        if (input != fKeyboards.end()) route = field(route, "name", Value::str(input->name));
        if (pushPin) route = field(route, "push", Value::boolean(true));
        route = field(route, "on", Value::boolean(*on));
      } else route = {};
      track = field(track, "playCables", withItem(inputs, i, route));
      return true;
    }
    if (cable.kind != Cable::Magnet) return false;
    Value magnet = track.get("kmag");
    if (!create && (!magnet.isObj() || fm::scene::magnetLeader(track) != cable.source ||
                    (cable.source.empty() && magnet.get("source").str().empty() && !magnet.get("on").boolean()))) return false;
    if (source || create || (on && !cable.source.empty() && magnet.get("leader").str().empty())) {
      magnet = field(magnet, "source", Value::str(source ? source : cable.source.empty() ? "song" : "auto"));
      magnet = field(magnet, "leader", Value::str(cable.source));
      if (magnet.get("strength").isNull()) magnet = field(magnet, "strength", Value::str("gentle"));
    }
    if (!on) magnet = fm::objWithout(fm::objWithout(fm::objWithout(magnet, fm::key("source")), fm::key("leader")), fm::key("keys"));
    track = field(track, "kmag", field(magnet, "on", Value::boolean(on.value_or(false))));
    return true;
  });
  if (changed) {
    if (!on) { fManual.assigned.erase(cable); if (fSelected == cable) fSelected.reset(); }
    else fSelected = cable;
    // The usual song edit keeps these in undo and in the project file. The cable screen never sends notes.
    fScreen->edited(changesHarmony);
    refresh();
  }
  return changed;
}

std::vector<TrackCableRail::Link> TrackCableRail::links() const {
  std::vector<Link> result;
  const auto* s = fScreen->song();
  if (!s) return result;
  // These are the sounding routes while Play pins are still assignments.
  std::vector<std::vector<const CableKeyboard*>> automatic(s->tracks.size());
  for (const auto& k : fKeyboards)
    for (const auto& to : k.automatic)
      if (const int t = fScreen->trackRowOf(to); t >= 0) automatic[t].push_back(&k);

  for (int t = 0; t < (int)s->tracks.size(); ++t) {
    const auto& id = s->tracks[t].id;
    const Value track = s->trackValue(t), magnet = track.get("kmag");
    const std::string leader = fm::scene::magnetLeader(track);
    const bool missing = al::magnet::isPushSource(leader) ?
        std::none_of(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) {
          return k.push && (leader == al::magnet::pushSource || al::magnet::pushSourceFor(k.id) == leader);
        }) :
        !leader.empty() && !magnetTrack(s, fScreen->trackRowOf(leader));
    if (magnet.get("on").boolean() || magnet.get("source").str() == "song" || !leader.empty()) {
      const bool automatic = leader.empty() ? magnet.get("source").str().empty() : magnet.get("leader").str().empty();
      result.push_back({{Cable::Magnet, leader, id}, !magnet.get("on").boolean(), automatic, missing, !song::CableGate::read(magnet).anyKey()});
    }
    const size_t firstPlay = result.size();
    const Value play = track.get("playCables");
    auto& live = automatic[t];
    for (size_t i = 0; i < play.size(); ++i) {
      const std::string input(play.at(i).get("source").str());
      if (input.empty()) continue;
      const bool missing = std::none_of(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) { return k.id == input; });
      result.push_back({{Cable::Play, input, id}, isOff(play.at(i).get("on")), false, missing, !song::CableGate::read(play.at(i)).open()});
      // Place matching routes consecutively so they get different ports even when ports are shared.
      const auto match = std::find_if(live.begin(), live.end(), [&](const auto* k) { return k && k->id == input; });
      if (match != live.end()) {
        if (isOff(play.at(i).get("on"))) result.push_back({{Cable::Play, input, id}, false, true});  // paused: what plays meanwhile
        *match = nullptr;
      }
    }
    for (const auto* k : live) if (k) result.push_back({{Cable::Play, k->id, id}, false, true});
    for (size_t i = firstPlay; i < result.size(); ++i) {
      result[i].playIndex = int(i - firstPlay);
      result[i].playCount = int(result.size() - firstPlay);
    }
  }
  return result;
}

void TrackCableRail::refresh() {
  if (hidden() || fScreen->hidden() || fScreen->mode() == ArrangeScreen::Mode::Clips) return;
  bool changed = false;
  if (keyboards) {
    auto inputs = keyboards();
    if (fKeyboards != inputs) {
      fKeyboards = std::move(inputs);
      fFirstKeyboard = std::clamp(fFirstKeyboard, 0, std::max(0, (int)fKeyboards.size() - 1));
      changed = true;
    }
  }
  auto next = links();
  if (fLinks != next) {
    fLinks = std::move(next);
    fLanes.clear();
    changed = true;
  }
  if (changed) { ++fRevision; invalidate(); }
}

void TrackCableRail::moved() {
  if (hidden()) return;
  invalidate();
}

void TrackCableRail::newSong() {
  cancel();
  fSelected.reset();
  fManual = {};
  fLanes.clear();
  fLinks.clear();
  fDrawn.clear();
  fSources.clear();
  fFirstKeyboard = 0;
  ++fSongSerial;
  ++fRevision;
  invalidate();
}

TrackCableRail::Bends TrackCableRail::takeBends() { return std::exchange(fManual, Bends{}); }

void TrackCableRail::restoreBends(Bends bends) {
  fManual = std::move(bends);
  ++fRevision;
  moved();
}

TrackCableRail::Paths& TrackCableRail::bendsFor(const Link& link) {
  return link.cable.kind == Cable::Play && link.automatic ? fManual.automaticPlay : fManual.assigned;
}

bool TrackCableRail::cancel() {
  if (!fPencil && !fCablePress) return false;
  fPencil.reset();
  fCablePress.reset();
  fStroke.clear();
  invalidate();
  return true;
}

void TrackCableRail::stilled() { cancel(); ++fRevision; }

float TrackCableRail::trackY(const std::string& id, Cable::Kind kind, bool output, int playIndex, int playCount) const {
  const auto* s = fScreen->song();
  const int t = s ? fScreen->trackRowOf(id) : -1;
  if (t < 0 || t >= (int)s->tracks.size() || !fScreen->rowShown(t)) return std::numeric_limits<float>::quiet_NaN();
  const float row = fScreen->rowTop(t) + fScreen->shiftOf(t) - fScreen->view().y0;
  const float h = fScreen->rowHeight(t);
  if (h <= 0) return std::numeric_limits<float>::quiet_NaN();
  if (output || kind != Cable::Play) return row + h * (output ? 0.22f : 0.48f);
  const float margin = std::min(h / 2, fLook == Look::Tags ? 6.f : 3.f);
  const float gap = fLook == Look::Tags ? 12.f : 4.f;
  const int ports = std::min(playCount, 1 + int((h - 2 * margin) / gap));
  const float spread = (ports - 1) * gap;
  const float first = std::clamp(h * .76f - spread / 2, margin, h - margin - spread);
  return row + first + (playIndex % ports) * gap;
}

float TrackCableRail::targetY(const Link& link) const {
  const auto& cable = link.cable;
  return trackY(cable.target, cable.kind, false, link.playIndex, link.playCount);
}

SkPoint TrackCableRail::plug(Cable::Kind kind, const std::string& id) const {
  if (kind == Cable::Magnet && id.empty()) return {kSourceX, kSongY};
  if (kind == Cable::Magnet && id == al::magnet::pushSource) return {kSourceX, kPushY};
  if (kind == Cable::Magnet && al::magnet::isPushSource(id)) {
    const auto it = std::find_if(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) {
      return k.push && al::magnet::pushSourceFor(k.id) == id;
    });
    if (it == fKeyboards.end()) return {kSourceX, kPushY};
    return {kSourceX + 13, kInputY + (it - fKeyboards.begin() - fFirstKeyboard) * kSourceStep};
  }
  if (kind == Cable::Magnet) return {bounds().right() - 7, trackY(id, kind, true)};
  const auto it = std::find_if(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) { return k.id == id; });
  if (it == fKeyboards.end()) return {kSourceX, kInputY};
  return {kSourceX, kInputY + (it - fKeyboards.begin() - fFirstKeyboard) * kSourceStep};
}

std::vector<TrackCableRail::Source> TrackCableRail::plugs() const {
  std::vector<Source> result;
  if (kSongY < bounds().bottom()) result.push_back({Cable::Magnet, {}, "Song chords", plug(Cable::Magnet, {})});
  if (kPushY < bounds().bottom()) result.push_back({Cable::Magnet, al::magnet::pushSource, "Push", plug(Cable::Magnet, al::magnet::pushSource)});
  for (int i = fFirstKeyboard; i < (int)fKeyboards.size(); ++i) {
    const auto& k = fKeyboards[i];
    const SkPoint p = plug(Cable::Play, k.id);
    if (p.y() > bounds().bottom() - 6) break;
    result.push_back({Cable::Play, k.id, k.name, p});
    if (k.push) {
      const auto id = al::magnet::pushSourceFor(k.id);
      result.push_back({Cable::Magnet, id, k.name, plug(Cable::Magnet, id)});
    }
  }
  if (const auto* s = fScreen->song()) {
    for (int t = 0; t < (int)s->tracks.size(); ++t) if (magnetTrack(s, t)) {
      const auto& track = s->tracks[t];
      const SkPoint p = plug(Cable::Magnet, track.id);
      if (p.y() > kTop && p.y() < bounds().bottom()) result.push_back({Cable::Magnet, track.id, track.name, p});
    }
  }
  return result;
}

std::string TrackCableRail::sourceName(const TrackCable& cable) const {
  const auto* s = fScreen->song();
  if (cable.kind == Cable::Magnet) {
    if (cable.source.empty()) return "Song chords";
    if (cable.source == al::magnet::pushSource) return "Push chords";
    if (al::magnet::isPushSource(cable.source)) {
      for (const auto& k : fKeyboards)
        if (k.push && al::magnet::pushSourceFor(k.id) == cable.source) return k.name;
      return "Missing Push";
    }
    const int i = s ? fScreen->trackRowOf(cable.source) : -1;
    return i < 0 ? "Missing leader" : s->tracks[i].name;
  }
  for (const auto& k : fKeyboards) if (k.id == cable.source) return k.name;
  const int t = s ? fScreen->trackRowOf(cable.target) : -1;
  if (t < 0) return "Missing keyboard";
  const Value inputs = s->trackValue(t).get("playCables");
  const auto name = inputs.at(playSlot(inputs, cable.source)).get("name").str();
  return name.empty() ? "Missing keyboard" : std::string(name);
}

std::vector<SkPoint> TrackCableRail::cleanStroke(SkPoint from, SkPoint to, const std::vector<SkPoint>& stroke) {
  std::vector<SkPoint> points, path{from};
  if (stroke.size() > 1) simplifyStroke(stroke, 0, stroke.size() - 1, points);
  for (SkPoint p : points) squareTo(path, p);
  squareTo(path, to);
  return path;
}

void TrackCableRail::tidy() {
#ifndef __EMSCRIPTEN__
  if (hidden() || fTidy.valid()) return;
  // Only ids and numbers go to the worker. Pack whole source trunks in the same lane when their ranges don't overlap.
  struct Span {
    float top, bottom, source;
    bool fromLeft;
    std::vector<float> branches;
  };
  std::map<Trunk, Span> spans;
  for (const Link& link : fLinks) {
    const TrackCable& cable = link.cable;
    const float y = targetY(link);
    if (!std::isfinite(y)) continue;
    const SkPoint source = plug(cable.kind, cable.source);
    if (!std::isfinite(source.y()) && !link.missing) continue;
    const float from = std::isfinite(source.y()) ? source.y() : kSongY + 9;
    const auto [it, added] = spans.try_emplace({cable.kind, cable.source},
                                               Span{std::min(from, y), std::max(from, y), from, link.missing || source.x() == kSourceX, {}});
    if (!added) {
      it->second.top = std::min(it->second.top, y);
      it->second.bottom = std::max(it->second.bottom, y);
    }
    it->second.branches.push_back(y);
  }
  fTidyRevision = fRevision;
  fTidy = std::async(std::launch::async, [spans = std::move(spans)]() mutable {
    std::vector<std::pair<Trunk, Span>> order(std::make_move_iterator(spans.begin()), std::make_move_iterator(spans.end()));
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.second.top < b.second.top; });
    std::array<float, kRailLanes> until;
    until.fill(-std::numeric_limits<float>::infinity());
    struct Placed { const Span* span; int lane; };
    std::vector<Placed> placed;
    auto crossings = [](const Span& a, const Span& b, int laneA, int laneB) {
      if (laneA == laneB) return 0;
      const auto lo = std::upper_bound(a.branches.begin(), a.branches.end(), b.top + 4);
      const auto hi = std::lower_bound(lo, a.branches.end(), b.bottom - 4);
      const int branches = laneA < laneB ? int(hi - lo) : 0;
      const bool stem = (a.fromLeft ? laneA > laneB : laneA < laneB) && a.source > b.top + 4 && a.source < b.bottom - 4;
      return branches + stem;
    };
    Lanes lanes;
    for (auto& [trunk, span] : order) {
      std::sort(span.branches.begin(), span.branches.end());
      int bestLane = kRailLanes - 1;
      float best = std::numeric_limits<float>::infinity();
      for (int lane = kRailLanes - 1; lane >= 0; --lane) {
        const float overlap = std::max(0.f, std::min(until[lane], span.bottom) - span.top);
        float score = overlap > 0 ? 24 + overlap : 0;
        // The last few nearby trunks are enough to guide a greedy placement. Keep work bounded in dense sessions.
        const size_t first = placed.size() > 48 ? placed.size() - 48 : 0;
        for (size_t i = first; i < placed.size(); ++i) {
          const auto& [other, slot] = placed[i];
          if (other->bottom <= span.top) continue;
          score += crossings(span, *other, lane, slot) + crossings(*other, span, slot, lane);
        }
        if (score < best) { best = score; bestLane = lane; }
      }
      until[bestLane] = std::max(until[bestLane], span.bottom);
      lanes.emplace(trunk, bestLane);
      placed.push_back({&span, bestLane});
    }
    return lanes;
  });
  fTidyButton->setText("Tidying…");
  fTidyButton->setEnabled(false);
  wakeAt(now() + 0.05);
  invalidate();
#endif
}

void TrackCableRail::wake(double t) {
  if (!fTidy.valid()) return;
  if (fTidy.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { wakeAt(t + 0.05); return; }
  Lanes result = fTidy.get();
  fTidyButton->setText("Tidy");
  fTidyButton->setEnabled(true);
  if (fRevision == fTidyRevision) {
    fLanes = std::move(result);
    fManual = {};
  }
  invalidate();
}

void TrackCableRail::paint(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const SkColor ground = mix(x.th.panel, SK_ColorBLACK, 0.79f);
  c->drawRect(b, fillP(ground));
  fDrawn.clear();
  fSources = plugs();
  if (fTidy.valid()) wakeAt(x.now + 0.05);
  const auto* s = fScreen->song();
  if (!s || b.width() < 70 || b.height() < 20) return;
  if (fLook == Look::List) { paintList(c, x); return; }

  const float edge = b.right() - 3;
  const float lastLane = edge - 5, firstLane = std::max(kSourceX + 6, lastLane - (kRailLanes - 1) * kLaneGap);
  const float gap = (lastLane - firstLane) / (kRailLanes - 1);
  std::map<Trunk, int> local;
  c->save();
  c->clipRect(SkRect::MakeLTRB(0, kTop, b.right(), b.bottom()));
  for (const Link& link : fLinks) {
    const auto& cable = link.cable;
    if (fHide & (1 << cable.kind)) continue;
    const float y = targetY(link);
    if (!std::isfinite(y)) continue;
    const SkPoint to{edge, y};
    SkPoint from = plug(cable.kind, cable.source);
    if (!std::isfinite(from.y())) {
      if (!link.missing) continue;
      from = {kSourceX, kSongY + 9};
    }
    if (link.missing && cable.kind == Cable::Play) from = {kSourceX + 6, kSongY + 9};
    if (cable.kind == Cable::Play) from.fY = std::clamp(from.y(), kSongY + 9, std::max(kSongY + 9, b.bottom() - 7));
    if (std::max(from.y(), y) < kTop || std::min(from.y(), y) > b.bottom()) continue;

    std::vector<SkPoint> path{from};
    const auto& bends = bendsFor(link);
    const auto m = bends.find(cable);
    if (fLook == Look::Tags) path = {{edge - 55, y}, to};
    else if (m != bends.end()) {
      for (SkPoint p : m->second) {
        p.fY -= fScreen->view().y0;
        squareTo(path, p);
      }
      squareTo(path, {edge - 7, y});
      appendPoint(path, to);
    } else {
      const Trunk key{cable.kind, cable.source};
      const auto lane = fLanes.find(key);
      const int slot = lane != fLanes.end() ? lane->second : local.try_emplace(key, int(local.size()) % kRailLanes).first->second;
      const float laneX = firstLane + slot * gap;
      appendPoint(path, {laneX, from.y()});
      appendPoint(path, {laneX, y});
      appendPoint(path, to);
    }
    fDrawn.push_back({link, std::move(path)});
  }

  // Vertical pieces are indexed by x so a horizontal branch only checks its own crossing range.
  using Vertical = std::tuple<float, float, float, Trunk>;
  std::set<Vertical> vertical;
  for (const Drawn& d : fDrawn) {
    const Trunk trunk{d.link.cable.kind, d.link.cable.source};
    for (size_t i = 1; i < d.path.size(); ++i) {
      const SkPoint a = d.path[i - 1], z = d.path[i];
      if (a.x() == z.x()) vertical.emplace(a.x(), std::min(a.y(), z.y()), std::max(a.y(), z.y()), trunk);
    }
  }
  auto bright = [&](const TrackCable& cable) {
    if (fBright || cable == fSelected) return true;
    if (fScreen->trackShown(fScreen->trackRowOf(cable.target))) return true;
    return cable.kind == Cable::Magnet && !cable.source.empty() && fScreen->trackShown(fScreen->trackRowOf(cable.source));
  };
  struct Bridge { float x, y; SkPaint line; };
  std::vector<Bridge> bridges;
  auto draw = [&](const Drawn& d, bool lit) {
    const TrackCable& cable = d.link.cable;
    const bool dashed = d.link.missing || d.link.off;
    const SkColor colour = mix(ground, cableColour(cable.kind), dashed ? (lit ? .65f : .45f) : (lit ? 1.f : .62f));
    if (d.path.size() < 2) return;
    SkPaint line = cableP(colour, cable.kind, lit ? .7f : 0);
    if (dashed) {
      constexpr float dash[] = {4, 3};
      line.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(dash, 2), 0));
    }
    if (fLook == Look::Tags) {
      const SkRect tag = SkRect::MakeLTRB(d.path.front().x(), d.path.back().y() - 6, d.path.back().x() - 2, d.path.back().y() + 6);
      c->drawRect(tag, fillP(ground));
      c->drawRect(tag, line);
      c->save();
      c->clipRect(tag.makeInset(2, 0));
      txt(c, x, sourceName(cable), tag.left() + 3, tag.centerY() + 3, 9, colour);
      if (d.link.device) deviceSign(c, {tag.right() - 7, tag.centerY()}, ground, colour);
      c->restore();
      return;
    }
    SkPath p;
    p.moveTo(d.path.front());
    const Trunk trunk{cable.kind, cable.source};
    for (size_t i = 1; i < d.path.size(); ++i) {
      const SkPoint a = d.path[i - 1], z = d.path[i];
      if (a.y() == z.y()) {
        const float lo = std::min(a.x(), z.x()), hi = std::max(a.x(), z.x()), dir = a.x() < z.x() ? 1 : -1;
        std::vector<float> crossings;
        for (auto v = vertical.lower_bound({lo + 5, -std::numeric_limits<float>::infinity(), 0, {}});
             v != vertical.end() && std::get<0>(*v) < hi - 5; ++v) {
          const auto& [at, top, bottom, other] = *v;
          if (other != trunk && top < a.y() - 4 && bottom > a.y() + 4 &&
              (crossings.empty() || at - crossings.back() >= 7)) crossings.push_back(at);
        }
        if (dir < 0) std::reverse(crossings.begin(), crossings.end());
        for (float at : crossings) {
          p.lineTo(at - dir * 3, a.y());
          p.moveTo(at + dir * 3, a.y());
          bridges.push_back({at, a.y(), line});
        }
      }
      if (fLook == Look::Curved && a.x() != z.x() && a.y() == z.y() && i + 1 < d.path.size()) {
        const SkPoint next = d.path[i + 1];
        const float r = std::min({4.f, std::abs(z.x() - a.x()) / 2, std::abs(next.y() - z.y()) / 2});
        if (r > 0) {
          p.lineTo(z.x() - std::copysign(r, z.x() - a.x()), z.y());
          p.quadTo(z.x(), z.y(), z.x(), z.y() + std::copysign(r, next.y() - z.y()));
          continue;
        }
      }
      p.lineTo(z);
    }
    c->drawPath(p, line);
    const SkPoint end = d.path.back();
    SkPath arrow;
    arrow.moveTo(end); arrow.lineTo(end.x() - 6, end.y() - 3);
    arrow.lineTo(end.x() - 6, end.y() + 3); arrow.close();
    c->drawPath(arrow, fillP(colour));
    if (d.link.device) deviceSign(c, {end.x() - 15, end.y()}, ground, colour);
  };
  for (const Drawn& d : fDrawn) if (!bright(d.link.cable)) draw(d, false);
  for (const Drawn& d : fDrawn) if (bright(d.link.cable)) draw(d, true);
  for (const Bridge& bridge : bridges) {
    SkPath p;
    p.moveTo(bridge.x - 3, bridge.y);
    p.quadTo(bridge.x, bridge.y - 7, bridge.x + 3, bridge.y);
    SkPaint gap = bridge.line;
    gap.setColor(ground);
    gap.setStrokeWidth(bridge.line.getStrokeWidth() + 3);
    gap.setPathEffect(nullptr);
    c->drawPath(p, gap);
    c->drawPath(p, bridge.line);
  }

  auto fit = [&](std::string name, float room) { return fitName(x, std::move(name), room); };
  if (!(fHide & (1 << Cable::Magnet))) txt(c, x, "MAGNET \xC2\xB7 FOLLOW", 5, kSongY - 13, 9, kGold);
  if (!(fHide & (1 << Cable::Play))) txt(c, x, "PLAY \xC2\xB7 KEYBOARDS", 5, kInputY - 13, 9, kViolet);
  float lowest = kInputY - kSourceStep;
  for (const Source& from : fSources) {
    if (fHide & (1 << from.kind)) continue;
    const SkColor colour = cableColour(from.kind);
    if (from.at.x() == kSourceX) {
      txt(c, x, fit(from.id.empty() ? "Song" : from.name, kSourceX - 14), 5, from.at.y() + 3, 10, x.th.ink);
      lowest = std::max(lowest, from.at.y());
    }
    c->drawCircle(from.at, 5, fillP(ground));
    SkPaint ring = cableP(colour, from.kind);
    ring.setStrokeWidth(1.5f);
    c->drawCircle(from.at, 3.8f, ring);
  }
  legend(c, x, lowest + 24);
  if (fPencil && !fStroke.empty()) {
    const SkColor colour = cableColour(fPencil->kind);
    SkRect row;
    const int t = dropTrack(fDropAt, row);
    if (t >= 0 && fStroke.size() > 1) {  // where it would land, and whether it can
      const SkRect w = winRect();
      const float k = winScale(), top = (row.top() - w.top()) / k, h = row.height() / k;
      const bool ok = fPencil->kind == Cable::Magnet ? magnetTrack(s, t) && s->tracks[t].id != fPencil->id : cableTrack(s, t);
      const SkColor tone = ok ? colour : x.th.dis;
      c->drawRect(SkRect::MakeLTRB(kSourceX + 6, top + 1, b.right(), top + h - 1), fillP(withAlpha(tone, 0.18f)));
      const std::string say = ok ? fit(s->tracks[t].name, 74) : std::string(fPencil->kind == Cable::Magnet && s->tracks[t].id == fPencil->id ? "Same track" : "No notes here");
      const SkRect tag = SkRect::MakeXYWH(b.right() - 84, top + 3, 81, 15);
      c->drawRRect(SkRRect::MakeRectXY(tag, 3, 3), fillP(ground));
      txt(c, x, say, tag.left() + 4, tag.bottom() - 4, 10, ok ? x.th.ink : x.th.dis);
    }
    SkPath p;
    p.moveTo(plug(fPencil->kind, fPencil->id));
    for (SkPoint at : fStroke) p.lineTo(at);
    c->drawPath(p, cableP(colour, fPencil->kind));
  }
  if (fCablePress && fCablePress->moved) {
    const Drawn& d = fCablePress->cable;
    SkPath p;
    p.moveTo(d.path.front());
    for (size_t i = 1; i < d.path.size(); ++i) p.lineTo(d.path[i]);
    c->drawPath(p, cableP(cableColour(d.link.cable.kind), d.link.cable.kind, 1));
  }
  c->restore();
}

// The list: "Song -> Keys", first who follows which harmony, then which keyboard plays what, in the order of the tracks
float TrackCableRail::listTall() const {
  float h = kListRow;  // Add Cable
  for (auto kind : {Cable::Magnet, Cable::Play}) {
    if (fHide & (1 << kind)) continue;
    h += kListHead + kListRow * std::max<int>(1, (int)std::count_if(fLinks.begin(), fLinks.end(), [&](const Link& l) { return l.cable.kind == kind; }));
  }
  return h;
}

void TrackCableRail::paintList(SkCanvas* c, const Ctx& x) {
  const SkRect b = bounds();
  const auto* s = fScreen->song();
  fSources.clear();
  fListTop = std::clamp(fListTop, 0.f, std::max(0.f, listTall() - (b.bottom() - kTop)));
  c->save();
  c->clipRect(SkRect::MakeLTRB(0, kTop, b.right(), b.bottom()));
  float y = kTop - fListTop;
  for (auto kind : {Cable::Magnet, Cable::Play}) {
    if (fHide & (1 << kind)) continue;
    txt(c, x, kind == Cable::Magnet ? "MAGNET \xC2\xB7 FOLLOW" : "PLAY \xC2\xB7 KEYBOARDS", 5, y + 15, 9, cableColour(kind));
    y += kListHead;
    bool any = false;
    for (const Link& link : fLinks) {
      if (link.cable.kind != kind) continue;
      any = true;
      const float mid = y + kListRow / 2;
      y += kListRow;
      if (mid < kTop || mid > b.bottom()) continue;
      const int t = fScreen->trackRowOf(link.cable.target);
      const bool dim = link.off || link.missing;
      if (fSelected == link.cable || (t >= 0 && fScreen->trackShown(t)))
        c->drawRect(SkRect::MakeLTRB(2, mid - kListRow / 2 + 1, b.right() - 2, mid + kListRow / 2 - 1), fillP(withAlpha(x.th.ink, 0.07f)));
      const SkColor ink = dim ? x.th.lab : x.th.ink;
      txt(c, x, fitName(x, link.cable.source.empty() ? "Song" : sourceName(link.cable), 78), 5, mid + 3.5f, 10, ink);
      SkPaint line = cableP(dim ? withAlpha(cableColour(kind), .55f) : cableColour(kind), kind);
      if (dim) {
        constexpr float dash[] = {4, 3};
        line.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(dash, 2), 0));
      }
      SkPath p;
      p.moveTo(88, mid);
      p.lineTo(103, mid);
      c->drawPath(p, line);
      if (link.device) deviceSign(c, {95.5f, mid}, mix(x.th.panel, SK_ColorBLACK, 0.79f), dim ? withAlpha(cableColour(kind), .55f) : cableColour(kind));
      txt(c, x, fitName(x, t >= 0 ? s->tracks[t].name : "Missing track", b.right() - 114), 109, mid + 3.5f, 10, ink);
      fDrawn.push_back({link, {{0, mid}, {b.right(), mid}}});
    }
    if (!any) { txt(c, x, "None", 5, y + kListRow / 2 + 3.5f, 10, x.th.lab); y += kListRow; }
  }
  fAddRow = SkRect::MakeLTRB(2, std::max(kTop, y), b.right() - 2, std::max(kTop, y + kListRow));
  txt(c, x, "+ Add Cable", 5, y + kListRow / 2 + 3.5f, 10, x.th.ink);
  c->restore();
}

void TrackCableRail::addMenu(SkPoint win) {
  const auto* s = fScreen->song();
  if (!s || !window()) return;
  const size_t serial = fSongSerial;
  std::vector<MenuItem> items;
  auto source = [&](Cable::Kind kind, const std::string& id, const std::string& name) {
    MenuItem from{name};
    from.typed = true;
    for (int t = 0; t < (int)s->tracks.size(); ++t) {
      const auto& to = s->tracks[t];
      if (to.id == id || !(kind == Cable::Magnet ? magnetTrack(s, t) : cableTrack(s, t))) continue;
      const TrackCable cable{kind, id, to.id};
      MenuItem item{to.name, [this, serial, cable] { if (fSongSerial == serial) connect(cable); }};
      item.typed = item.check = true;
      item.checked = item.disabled = std::any_of(fLinks.begin(), fLinks.end(), [&](const Link& l) { return !l.automatic && !l.off && l.cable == cable; });
      from.kids.push_back(std::move(item));
    }
    if (!from.kids.empty()) items.push_back(std::move(from));
  };
  auto head = [&](const char* name) { MenuItem h{name}; h.head = true; items.push_back(std::move(h)); };
  head("Magnet: Track Follows");
  source(Cable::Magnet, {}, "Song");
  source(Cable::Magnet, al::magnet::pushSource, "Push");
  for (const auto& k : fKeyboards) if (k.push) source(Cable::Magnet, al::magnet::pushSourceFor(k.id), k.name);
  for (int t = 0; t < (int)s->tracks.size(); ++t) if (magnetTrack(s, t)) source(Cable::Magnet, s->tracks[t].id, s->tracks[t].name);
  if (items.size() == 1) items.clear();
  const size_t n = items.size();
  head("Play: Keyboard Plays");
  for (const auto& k : fKeyboards) source(Cable::Play, k.id, k.name);
  if (items.size() == n + 1) items.pop_back();
  if (items.empty()) { window()->notify("Add an instrument track first", 0); return; }
  openMenu(*window(), std::move(items), win);
}

// The key, under the sources: what the two colours, the dots and a dashed line mean (Ilja, 2 Jan 2027)
void TrackCableRail::legend(SkCanvas* c, const Ctx& x, float top) const {
  struct Line { int mark; const char* text; };  // mark: 0 none, 1 gold cable, 2 violet cable, 3 gold ring, 4 dashed
  static constexpr Line lines[] = {{0, "Drag a dot onto"}, {0, "a track."}, {1, "Magnet"}, {0, "Track follows"}, {0, "its harmony."},
                                   {2, "Play"}, {0, "Keyboard plays"}, {0, "the track."}, {3, "Dot on a track:"}, {0, "others can"},
                                   {0, "follow it."}, {4, "Off or missing"}, {0, "Click a cable to"}, {0, "change it."}};
  float y = top;
  for (const Line& l : lines) {
    if (l.mark) y += 6;
    if (y > bounds().bottom() - 4) return;
    float tx = 5;
    if (l.mark == 3) {
      SkPaint ring = cableP(kGold, Cable::Magnet);
      ring.setStrokeWidth(1.5f);
      c->drawCircle(9, y - 3.5f, 3.8f, ring);
      tx = 18;
    } else if (l.mark) {
      SkPaint p = cableP(l.mark == 1 ? kGold : l.mark == 2 ? kViolet : x.th.lab, l.mark == 2 ? Cable::Play : Cable::Magnet);
      if (l.mark == 4) {
        constexpr float dash[] = {4, 3};
        p.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(dash, 2), 0));
        p.setStrokeWidth(1.8f);
      }
      SkPath s;
      s.moveTo(5, y - 3.5f);
      s.lineTo(19, y - 3.5f);
      c->drawPath(s, p);
      tx = 24;
    }
    txt(c, x, l.text, tx, y, 10, l.mark ? x.th.ink : x.th.lab);
    y += 13;
  }
}

// A cable lands on a track's header or lanes, and in the rail itself beside that track: there the drawn line and the track's
// dot are, so that is where people let go (Ilja, 2 Jan 2027: the cables were gone on letting go)
int TrackCableRail::dropTrack(SkPoint win, SkRect& row) const {
  const SkRect w = winRect();
  if (w.contains(win.x(), win.y())) {
    const float k = winScale();
    if ((win.x() - w.left()) / k < kSourceX + 6 || (win.y() - w.top()) / k < kTop) return -2;
    win.fX = fScreen->headers()->winRect().centerX();
  }
  const int t = fScreen->trackUnder(win, row);
  return t >= 0 && row.contains(win.x(), win.y()) ? t : -2;
}

int TrackCableRail::sourceAt(SkPoint p) const {
  if (p.y() < kTop) return -1;
  for (int i = (int)fSources.size() - 1; i >= 0; --i) {
    const Source& from = fSources[i];
    if (!(fHide & (1 << from.kind)) && distanceTo(p, from.at, from.at) <= 8) return i;
  }
  return -1;
}

int TrackCableRail::cableAt(SkPoint p) const {
  if (!bounds().contains(p.x(), p.y()) || p.y() < kTop) return -1;
  float best = fLook == Look::List ? kListRow / 2 + .1f : 6, end = std::numeric_limits<float>::infinity();
  int found = -1;
  for (int i = 0; i < (int)fDrawn.size(); ++i) {
    const auto& path = fDrawn[i].path;
    const float dy = std::abs(p.y() - path.back().y());
    for (size_t j = 1; j < path.size(); ++j) {
      const float d = distanceTo(p, path[j - 1], path[j]);
      if (d < best || (d == best && found >= 0 && dy < end)) { found = i; best = d; end = dy; }
    }
  }
  return found;
}

Cursor TrackCableRail::cursorAt(SkPoint p, uint32_t) const {
  if (fPencil || sourceAt(p) >= 0) return Cursor::Pen;
  if (fCablePress && fCablePress->moved) return Cursor::Grabbing;
  if (cableAt(p) >= 0 || (fLook == Look::List && fAddRow.contains(p.x(), p.y()))) return Cursor::Point;
  return Cursor::Arrow;
}

std::string TrackCableRail::hintAt(SkPoint p) const {
  if (const int i = sourceAt(p); i >= 0)
    return fSources[i].name + (fSources[i].kind == Cable::Play ? " · Drag onto a track: it plays that track" : " · Drag onto a track: it follows this harmony");
  if (const int i = cableAt(p); i >= 0) return sourceName(fDrawn[i].link.cable) + (fDrawn[i].link.device ? " · " + gateText(gateOf(fDrawn[i].link.cable)) : "") + (fLook == Look::List ? " · Click to open" : " · Click to open, drag to move");
  if (fLook == Look::List && fAddRow.contains(p.x(), p.y())) return "Click: choose a source, then a track";
  return {};
}

bool TrackCableRail::scroll(const ScrollEvent& e, SkPoint p) {
  if (fLook == Look::List) { fListTop -= e.dy * (e.precise ? 1.f : 40.f); invalidate(); }
  else if (p.x() < kSourceX + 7 && p.y() >= kInputY - 8 && !fPencil && fKeyboards.size() > 1) {
    fFirstKeyboard = std::clamp(fFirstKeyboard + (e.dy < 0 ? 1 : e.dy > 0 ? -1 : 0), 0, (int)fKeyboards.size() - 1);
    moved();
  } else fScreen->timeline()->wheelPan(0, e.dy, e.precise);
  return true;
}

bool TrackCableRail::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Down) {
    if (e.button > 1) return false;
    cancel();
    if (const int i = sourceAt(p); i >= 0 && e.button == 0) {
      fPencil = fSources[i];
      fStroke = {fPencil->at};
      fDropAt = {e.x, e.y};
      ++fRevision;
      invalidate();
    } else if (const int i = cableAt(p); i >= 0) {
      const auto& d = fDrawn[i];
      if (e.button == 1) inspect(d.link, {e.x, e.y});
      else {
        fCablePress = CablePress{d, p};
        for (size_t j = 1; j + 2 < d.path.size(); ++j)
          if (distanceTo(p, d.path[j], d.path[j + 1]) < 5) { fCablePress->segment = j; break; }
      }
    } else if (e.button == 1) options({e.x, e.y});
    else if (fLook == Look::List && fAddRow.contains(p.x(), p.y())) addMenu({e.x, e.y});
    return true;
  }
  if (fCablePress) {
    auto& press = *fCablePress;
    if (e.kind == PointerEvent::Move && press.segment && distanceTo(p, press.at, press.at) > 4) {
      auto& a = press.cable.path[press.segment];
      auto& b = press.cable.path[press.segment + 1];
      if (a.x() == b.x()) a.fX = b.fX = std::clamp(std::round(p.x() / 7) * 7, kSourceX + 6, bounds().right() - 9);
      else a.fY = b.fY = std::clamp(std::round(p.y() / 8) * 8, kTop + 1, std::max(kTop + 1, bounds().bottom()));
      press.moved = true;
      invalidate();
    }
    if (e.kind == PointerEvent::Up) {
      const auto saved = std::move(*fCablePress);
      fCablePress.reset();
      if (saved.moved) {
        auto& manual = bendsFor(saved.cable.link)[saved.cable.link.cable];
        manual.assign(saved.cable.path.begin() + 1, saved.cable.path.end() - 1);
        for (SkPoint& at : manual) at.fY += fScreen->view().y0;
        ++fRevision;
        invalidate();
      } else inspect(saved.cable.link, {e.x, e.y});
    }
    return true;
  }
  if (fPencil && e.kind == PointerEvent::Move) {
    const SkPoint at{std::clamp(p.x(), kSourceX + 6, bounds().right() - 9), std::clamp(p.y(), kTop + 1, std::max(kTop + 1, bounds().bottom()))};
    fDropAt = {e.x, e.y};
    invalidate();
    if (distanceTo(at, fStroke.back(), fStroke.back()) >= 5) {
      if (fStroke.size() >= 64) {  // keep sampling the whole gesture, including its tail
        for (size_t i = 1; i < 32; ++i) fStroke[i] = fStroke[2 * i];
        fStroke.resize(32);
      }
      fStroke.push_back(at);
      invalidate();
    }
    return true;
  }
  if (!fPencil || e.kind != PointerEvent::Up) return false;
  const Source from = *fPencil;
  auto stroke = std::move(fStroke);
  cancel();
  if (distanceTo(p, from.at, from.at) < 5) {
    if (window()) window()->notify("Draw from plug to a track", 0);
    return true;
  }
  SkRect row;
  const int t = dropTrack({e.x, e.y}, row);
  const auto* s = fScreen->song();
  if (!cableTrack(s, t)) {
    if (window()) window()->notify("Drop cable on an instrument track", 0);
    return true;
  }
  const TrackCable cable{from.kind, from.id, s->tracks[t].id};
  if (!connect(cable)) return true;
  const auto link = std::find_if(fLinks.begin(), fLinks.end(), [&](const Link& l) { return !l.automatic && l.cable == cable; });
  const SkPoint to{bounds().right() - 3, link == fLinks.end() ? trackY(cable.target, cable.kind) : targetY(*link)};
  stroke.push_back(to);
  auto path = cleanStroke(from.at, to, stroke);
  if (path.size() > 2 && stroke.size() > 2) {
    for (SkPoint& at : path) at.fY += fScreen->view().y0;
    // Keep only the interior. Track plugs follow their rows on scroll, resize and reorder.
    fManual.assigned[cable] = std::vector<SkPoint>(path.begin() + 1, path.end() - 1);
  }
  invalidate();
  return true;
}

void TrackCableRail::inspect(const Link& link, SkPoint win) {
  const TrackCable cable = link.cable;
  const auto* s = fScreen->song();
  const int t = s ? s->trackIndex(cable.target) : -1;
  if (t < 0 || !window()) return;
  fSelected = cable;
  invalidate();
  const size_t serial = fSongSerial;
  auto edit = [this, serial, cable](std::optional<bool> on, bool create = false, const char* source = nullptr) {
    if (fSongSerial != serial) return;
    change(cable, on, create, source);
  };
  MenuItem head{sourceName(cable) + " → " + s->tracks[t].name};
  head.head = head.typed = true;
  head.sub = kKinds[cable.kind].tip;
  std::vector<MenuItem> items{std::move(head)};
  auto info = [&](std::string text, bool soon = false) {
    MenuItem item{std::move(text)};
    item.soon = soon;
    item.head = !soon;
    items.push_back(std::move(item));
  };
  if (cable.kind == Cable::Magnet) {
    const Value magnet = s->trackValue(t).get("kmag");
    const auto source = magnet.get("source").str();
    const auto strength = magnet.get("strength").str();
    info("Strength · " + std::string(strength.empty() ? "Gentle" : strength));
    MenuItem songOnly{"Song Only", [this, serial, target = cable.target, on = !link.off] {
      if (fSongSerial == serial) change({Cable::Magnet, {}, target}, on, true);
    }};
    songOnly.check = true;
    songOnly.checked = cable.source.empty();
    items.push_back(std::move(songOnly));
    if (!cable.source.empty()) {
      if (link.missing) info(al::magnet::isPushSource(cable.source) ? "Push disconnected" : "Leader missing");
      else info("Live chord", true);
      if (link.automatic) info("Automatic route");
      MenuItem both{"Song and Leader", [edit, on = !link.off] { edit(on, false, "auto"); }};
      both.check = true;
      both.checked = !al::magnet::leaderOnly(al::magnet::followMode(source));
      items.push_back(std::move(both));
      MenuItem leader{"Leader Only", [edit, on = !link.off] { edit(on, false, "track"); }};
      leader.check = true;
      leader.checked = source == "track";
      leader.sub = "Follow pitches played by leader";
      items.push_back(std::move(leader));
      MenuItem chords{"Leader Chords", [edit, on = !link.off] { edit(on, false, "chord"); }};
      chords.check = true;
      chords.checked = source == "chord";
      chords.sub = "Recognise chords across closely spaced notes";
      items.push_back(std::move(chords));
    }
    if (cable.source.empty() || !al::magnet::leaderOnly(al::magnet::followMode(source))) {
      const auto* piano = fScreen->pianoRoll();
      std::string chord = piano && piano->scale > 0 ? piano->keyName() : "No song key";
      const auto lane = s->chords();
      if (const auto* k = pr::chordAt(lane, fScreen->playing() ? fScreen->beatNow() : fScreen->cursor())) chord = pr::chordName(k->r, k->q);
      info("Song harmony · " + chord);
    }
  } else {
    if (link.missing) info("Keyboard disconnected");
    if (link.automatic) info("Automatic route");
    const Value pins = s->trackValue(t).get("playCables");
    const bool push = pins.at(playSlot(pins, cable.source)).get("push").boolean() ||
        std::any_of(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) { return k.push && k.id == cable.source; });
  }
  if (cable.kind == Cable::Play && link.automatic) {
    const Value pins = s->trackValue(t).get("playCables");
    if (playSlot(pins, cable.source) == pins.size()) items.push_back({"Pin Cable", [edit] { edit(true, true); }});
  } else {
    items.push_back({link.off ? "Enable Cable" : "Disable Cable", [edit, off = link.off] { edit(off); }});
    if (!link.missing || link.device) {
      const auto gate = gateOf(cable);
      auto device = [&](const char* name, bool on, std::string text, bool touch) {
        MenuItem item{name, [this, serial, cable, touch, win] { if (fSongSerial == serial) openGate(cable, touch, win); }};
        item.check = true;
        item.checked = on;
        item.sub = std::move(text);
        items.push_back(std::move(item));
      };
      info("Devices");
      song::CableGate keys = gate, touch = gate;
      keys.soft = 1, keys.hard = 127, touch.low = 0, touch.high = 127;
      const bool push = al::magnet::isPushSource(cable.source) || std::any_of(fKeyboards.begin(), fKeyboards.end(), [&](const CableKeyboard& k) { return k.push && k.id == cable.source; });
      if (cable.kind == Cable::Magnet) device("Key Range…", !keys.open(), keys.open() ? "All keys follow chords" : gateText(keys), false);
      else if (!push) {  // a Push's pads play chords and steps of its own
        device("Key Range…", !keys.open(), keys.open() ? "All keys play" : gateText(keys), false);
        device("Touch Range…", !touch.open(), touch.open() ? "Soft and hard" : gateText(touch), true);
      }
      items.push_back({"-"});
    }
    items.push_back({"Remove Cable", [edit] { edit(std::nullopt); }});
  }
  openMenu(*window(), std::move(items), win);
}

void TrackCableRail::options(SkPoint win) {
  if (!window()) return;
  std::vector<MenuItem> items;
  auto toggle = [&](const char* name, bool on, std::function<void()> run) {
    MenuItem item{name, std::move(run)};
    item.check = true;
    item.checked = on;
    items.push_back(std::move(item));
  };
  for (auto kind : {Cable::Magnet, Cable::Play})
    toggle(kKinds[kind].name, !(fHide & (1 << kind)), [this, kind] { fHide ^= 1 << kind; invalidate(); });
  toggle("All Cables Bright", fBright, [this] { fBright = !fBright; invalidate(); });
  items.push_back({"-"});
  const std::pair<Look, const char*> styles[] = {{Look::Square, "Square"}, {Look::Curved, "Curved"}, {Look::Tags, "Tags Only"}, {Look::List, "List"}};
  for (const auto& [look, name] : styles)
    toggle(name, look == fLook, [this, look] { cancel(); fLook = look; fDrawn.clear(); invalidate(); });
  if (!fKeyboards.empty()) {
    MenuItem sources{"Scroll to Keyboard"};
    for (const auto& k : fKeyboards) {
      MenuItem input{k.name, [this, id = k.id] {
        for (int i = 0; i < (int)fKeyboards.size(); ++i) if (fKeyboards[i].id == id) { fFirstKeyboard = i; moved(); break; }
      }};
      input.typed = true;
      sources.kids.push_back(std::move(input));
    }
    items.push_back(std::move(sources));
  }
  items.push_back({"Hide Cables", [this] { fScreen->showTrackCables(false); }});
  openMenu(*window(), std::move(items), win);
}

}  // namespace fn::ui
