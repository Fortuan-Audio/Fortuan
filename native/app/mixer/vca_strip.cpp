// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a VCA's own strip in the Mixer, behind the channels (roast r14-dark). It carries no sound: no meter, no
// effects. A fader that moves its tracks together, its level, Mute, and how many tracks are on it. The VCA faders window
// makes them, names them and puts tracks on them: a click on the name opens it.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "mixer/mixer.h"
#include "mixer/strip_draw.h"

namespace fn::ui {
namespace {
using namespace strip;
constexpr float kVcaW = 66;
constexpr double kLow = -60, kHigh = 6;  // as the fader in its window

class VcaStrip : public View {
 public:
  VcaStrip(MixerPanel* p, int i) : fP(p), fI(i) {
    width(kVcaW).shrink(0);
    YGNodeStyleSetMargin(node(), YGEdgeTop, 6);
    YGNodeStyleSetMargin(node(), YGEdgeLeft, 3);
    YGNodeStyleSetMargin(node(), YGEdgeRight, 3);
  }
  std::string describe() const override {
    const auto* v = vca();
    return v ? "VCA " + v->name + ", " + level(v->db) + (v->mute ? ", muted" : "") : "VCA";
  }
  std::string hintAt(SkPoint p) const override {
    if (name().contains(p.x(), p.y())) return "VCA: moves its tracks together, their own faders stay. Click for its tracks.";
    if (mute().contains(p.x(), p.y())) return "Mute everything on this VCA";
    return "Level of the whole VCA. Shift: finer. Double-click: 0 dB.";
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    const auto* v = vca();
    if (!v) return true;
    if (e.kind == PointerEvent::Down && e.button == 1) { fP->openVca(); return true; }
    if (e.kind == PointerEvent::Down && e.button == 0) {
      if (name().contains(p.x(), p.y())) fP->openVca();
      else if (mute().contains(p.x(), p.y())) fP->vcaMute(v->id);
      else if (e.clicks == 2) fP->vcaDb(v->id, 0);
      else { fDrag = true; fAt = p.y(); fPos = pos(v->db); }
      invalidate();
    } else if (e.kind == PointerEvent::Move && fDrag) {
      fPos = std::clamp(fPos + (fAt - p.y()) / std::max(20.f, rail().height()) * (e.mods & kShift ? 0.2f : 1.f), 0.f, 1.f);
      fAt = p.y();
      const double db = std::round((kLow + fPos * (kHigh - kLow)) * 10) / 10;
      if (std::fabs(db - v->db) > 0.04) fP->vcaDb(v->id, db);
      invalidate();
    } else if (e.kind == PointerEvent::Up) fDrag = false;
    return true;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const auto* v = vca();
    if (!v) return;
    const SkColor amber = x.th.warn, ink = inkC(), lab = labC();
    const SkRect n = name(), r = rail(), m = mute();
    // an outline in the amber of the V its tracks carry, instead of a channel's filled key: it is a hand on others, no channel
    c->drawPath(roundBox(n, corner(6, kCtlR)), fillP(mix(amber, pageC(kSlate), 0.16f)));
    c->drawPath(roundBox(n.makeInset(0.5f, 0.5f), corner(6, kCtlR)), strokeP(amber));
    drawFit(c, x, v->name, n.centerX(), n.centerY() + 3.6f, 10, 8, ink, n.width() - 8, true, true);
    int k = 0;
    for (const song::Track& t : fP->song()->tracks) k += t.vca == v->id;
    drawTxt(c, x, "VCA", bounds().centerX(), n.bottom() + 14, 9, amber, 99, true, false, true);
    drawTxt(c, x, k == 0 ? "no tracks" : std::to_string(k) + (k == 1 ? " track" : " tracks"), bounds().centerX(), n.bottom() + 26, 9, lab, bounds().width() - 4, true);
    if (r.height() > 24) {
      const float cx = r.centerX(), y0 = r.bottom() - pos(0) * r.height(), y = r.bottom() - pos(v->db) * r.height();
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(cx - 2, r.top(), cx + 2, r.bottom()), 2, 2), fillP(pageC(kWell)));
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(cx - 2, std::min(y, y0), cx + 2, std::max(y, y0)), 2, 2), fillP(withAlpha(amber, v->mute ? 0.3f : 0.9f)));
      c->drawRect(SkRect::MakeLTRB(cx - 14, std::round(y0) - 0.5f, cx - 5, std::round(y0) + 0.5f), fillP(lab));
      drawTxt(c, x, "0", cx - 20, y0 + 3, 8, lab, 99, true);
      const SkRect cap = SkRect::MakeLTRB(cx - 12, y - 5, cx + 12, y + 5);
      c->drawRRect(SkRRect::MakeRectXY(cap, corner(3, kMarkR), corner(3, kMarkR)), fillP(pageC(0xffc9ccd6)));
      c->drawRect(SkRect::MakeLTRB(cap.left() + 2, y - 0.5f, cap.right() - 2, y + 0.5f), fillP(pageC(kSlate)));
    }
    drawTxt(c, x, level(v->db), bounds().centerX(), m.top() - 7, 10, ink, bounds().width() - 4, true, true);
    c->drawRRect(SkRRect::MakeRectXY(m, corner(3, kCtlR), corner(3, kCtlR)), fillP(v->mute ? amber : pageC(kSlateLine)));
    drawTxt(c, x, "M", m.centerX(), m.centerY() + 3.6f, 10, v->mute ? pageC(kWell) : x.th.ink, 99, true, false, true);
  }

 private:
  const song::Song::Vca* vca() const {
    const song::Song* S = fP->song();
    return S && fI < (int)S->vcas.size() ? &S->vcas[(size_t)fI] : nullptr;
  }
  static float pos(double db) { return (float)std::clamp((db - kLow) / (kHigh - kLow), 0.0, 1.0); }
  static std::string level(double db) {
    if (db <= kLow) return "-inf";
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f dB", db == 0 ? 0.0 : db);
    return b;
  }
  SkRect name() const { const SkRect b = bounds(); return SkRect::MakeLTRB(3, 0, b.right() - 3, 20); }
  SkRect mute() const { const SkRect b = bounds(); return SkRect::MakeLTRB(b.centerX() - 13, b.bottom() - 24, b.centerX() + 13, b.bottom() - 6); }
  SkRect rail() const { const SkRect b = bounds(); return SkRect::MakeLTRB(6, name().bottom() + 38, b.right() - 6, std::max(name().bottom() + 38, mute().top() - 24)); }

  MixerPanel* fP;
  int fI;
  bool fDrag = false;
  float fAt = 0, fPos = 0;
};
}  // namespace

std::unique_ptr<View> makeVcaStrip(MixerPanel* p, int i) { return std::make_unique<VcaStrip>(p, i); }

float MixerPanel::vcaRow() const { return wideView() ? 0 : (float)fVcas.size() * (kVcaW + 6); }

}  // namespace fn::ui
