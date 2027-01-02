// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Room correction window (core/room_fix.h; docs/native-ui/room-correction.md): the room from above, whose spots
// are measured in any order after the first, and beside it the curve as it grows while the tone plays. Nothing sounds different
// before Apply; Before and After let you hear it first. Behind the question mark: which microphone does this job how well.
#include <algorithm>
#include <cmath>
#include <map>

#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "clips/clips.h"
#include "core/app_core.h"
#include "core/blind_spots.h"
#include "core/note_name.h"
#include "core/code_view.h"
#include "core/phone_mic.h"
#include "core/room_fix.h"
#include "core/sound_page.h"
#include "core/ui/face_button.h"
#include "core/ui/menu_icons.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/settings.h"
#include "frame/settings_look.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkDashPathEffect.h"
#include "rest/rest_util.h"

namespace fn {
using ui::fillP;
using ui::textAt;
using ui::textW;
using ui::withAlpha;
namespace {
// Ilja's picks, 27 Dec 2026 (IN1 LY1 LV3 OR2 GD2 RM1 TH2 AP2): input at the top left, the room left and the curve right, a line with
// the spread between spots, where you listen first and the next spot hinted, a card with a side view, three room menus, a Passes
// menu, compare first and then Apply. The room a little larger than the curve.
constexpr float kW = 1080, kRoomH = 304, kGuideH = 92, kCurveH = 378;

SkPaint stroke(SkColor c, float w) {
  SkPaint p;
  p.setColor(c); p.setStroke(true); p.setStrokeWidth(w); p.setAntiAlias(true);
  p.setStrokeCap(SkPaint::kRound_Cap); p.setStrokeJoin(SkPaint::kRound_Join);
  return p;
}
SkPaint dashed(SkColor c, float w, float on, float off) {
  SkPaint p = stroke(c, w);
  const SkScalar d[2] = {on, off};
  p.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(d, 2), 0));
  return p;
}
std::string metres(double m) { char t[24]; if (m < 1) std::snprintf(t, sizeof t, "%.0f cm", m * 100); else std::snprintf(t, sizeof t, "%.1f m", m); return t; }
std::string hertz(double hz) { char t[24]; if (hz < 1000) std::snprintf(t, sizeof t, "%.0f Hz", hz); else std::snprintf(t, sizeof t, hz < 10000 ? "%.1f kHz" : "%.0f kHz", hz / 1000); return t; }

// the kinds of microphone as the window names them: how well each does this job (5 = best), what it is like
struct MicSay { const char *id, *name; int stars; const char* like; };
const std::vector<MicSay>& micSays() {
  static const std::vector<MicSay> all = {
    {"measure", "Measurement microphone", 5, "Flat, hears all round"},
    {"omni", "Small condenser, all-round", 4, "Close to a measurement microphone"},
    {"lavalier", "Lavalier or clip-on", 3, "Hears all round. Turn noise reduction off"},
    {"phone", "Phone or tablet", 3, "Small, hears all round. Weak bass"},
    {"studio", "Studio condenser", 3, "Coloured. Set to all-round if it can"},
    {"stage", "Stage microphone", 2, "Loses bass at a distance"},
    {"shotgun", "Shotgun", 2, "Hears one way. Aimed at speakers, then away"},
    {"computer", "Computer, built in", 1, "Sound processing gets in the way"},
    {"headset", "Headset or earbuds", 1, "Narrow sound, heavy processing"},
  };
  return all;
}
const MicSay& micSay(const std::string& id) { for (const MicSay& m : micSays()) if (id == m.id) return m; return micSays()[1]; }
std::string micDoes(const MicSay& m) {
  const al::room::MicKind& k = al::room::micKind(m.id);
  if (k.from <= 20 && k.to >= 20000) return "Whole range. Add its file for the last bit";
  return "Corrects " + hertz(k.from) + " to " + hertz(k.to) + (k.strength < 1 ? ", half strength" : "");
}
void stars(SkCanvas* c, float px, float cy, int n, SkColor lit, SkColor dim) {
  for (int k = 0; k < 5; ++k) {
    SkPathBuilder b;
    for (int j = 0; j < 10; ++j) {
      const float a = -1.5708f + j * 0.62832f, r = j & 1 ? 2.1f : 5;
      const SkPoint m{px + 5 + k * 12 + r * std::cos(a), cy + r * std::sin(a)};
      if (j) b.lineTo(m); else b.moveTo(m);
    }
    b.close();
    c->drawPath(b.detach(), fillP(k < n ? lit : dim));
  }
}
constexpr float kStarsW = 62;
const char* kGroups[3] = {"Home", "Club or venue", "Open area"};
const char* kWho[3][3] = {{"Just you", "Sofa or desk group", "Whole room"}, {"Mix position", "Dance floor", "Whole room"}, {"Mix position", "Front area", "Whole crowd"}};

// the room from above: the speakers, and the spots to press. Where you listen comes first: levels and timing are set from it
class RoomView : public ui::View {
 public:
  explicit RoomView(RoomFix& r) : fR(r) { height(kRoomH); }
  std::string describe() const override { return "room from above"; }
  int chosen = 0;
  std::function<void(int)> onChoose;
  int count() const { return fR.place() ? fR.place()->count : 5; }
  bool locked(int i) const { return i > 0 && !fR.takes(0); }
  int next() const {  // the spot to go to next, -1 = none
    for (int i = 0; i < count(); ++i) if (!fR.takes(i)) return i;
    return -1;
  }
  // where a spot lies, inside this view: as far apart as the kind of room asks, only not to scale with the speakers
  SkPoint at(int i) const {
    const RoomPoint* q = roomKind(fR.place() ? fR.place()->kind : "").spots;
    float most = 0.01f;
    for (int k = 0; k < count(); ++k) most = std::max({most, std::fabs(q[k].x), std::fabs(q[k].y)});
    const float k = most < 0.02f ? 0 : 74 / most;
    return {bounds().centerX() + q[i].x * k * 1.5f, bounds().top() + kRoomH * 0.58f - q[i].y * k};
  }
  int hit(SkPoint p) const {
    for (int i = 0; i < count(); ++i) if (!locked(i) && SkPoint::Distance(p, at(i)) < 18) return i;
    return -1;
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down || e.button != 0 || fR.measuring()) return false;
    const int i = hit(p);
    if (i < 0) return false;
    chosen = i;
    invalidate();
    if (onChoose) onChoose(i);
    return true;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const float r = ui::ctlCorner(3);
    const SkRect b = bounds();
    c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(t.display));
    const RoomPlace* p = fR.place();
    const RoomKind& kind = roomKind(p ? p->kind : "");
    const SkRect walls = b.makeInset(13, 13);
    if (kind.group == 2) c->drawRect(walls, dashed(withAlpha(t.lab, 0.35f), 1.2f, 3, 6));  // no walls
    else c->drawRect(walls, stroke(withAlpha(t.lab, 0.55f), 1.4f));
    const int n = p ? p->speakers : 2;
    const float apart = kind.group == 0 ? 0.19f : 0.28f;
    const bool sweeps = fR.measuring() && fR.live().step == "sweep";
    for (int k = 0; k < n; ++k) {
      const float sx = b.centerX() + (n == 1 ? 0 : (k ? 1 : -1) * b.width() * apart), sy = walls.top() + 10;
      const bool plays = sweeps && (n == 1 || fR.live().speaker == k);
      SkPathBuilder w;
      w.moveTo(sx - 12, sy); w.lineTo(sx + 12, sy); w.lineTo(sx + 17, sy + 20); w.lineTo(sx - 17, sy + 20); w.close();
      c->drawPath(w.detach(), fillP(plays ? t.accent : withAlpha(t.accent, 0.6f)));
      if (plays)  // the tone going out: three arcs that move on with it
        for (int a = 0; a < 3; ++a) {
          const float ph = (float)std::fmod(fR.live().at * 14 + a / 3.0, 1.0), rad = 22 + ph * b.height() * 0.42f;
          c->drawArc(SkRect::MakeXYWH(sx - rad, sy + 20 - rad, 2 * rad, 2 * rad), 27, 126, false, stroke(withAlpha(t.accent, (1 - ph) * 0.7f), 1.4f));
        }
    }
    const int nx = fR.measuring() ? -1 : next();
    for (int i = 0; i < count(); ++i) {
      const SkPoint m = at(i);
      const int g = fR.grade(i);
      const bool half = fR.aims() && fR.takes(i, kAimSpeakers) && !fR.takes(i, kAimAway);
      const float fade = locked(i) ? 0.3f : 1;
      const SkColor col = g == 1 ? t.warn : t.ok;
      if (g && !half) c->drawCircle(m, 15, fillP(col));
      else if (i == chosen) c->drawCircle(m, 15, fillP(t.accentFill));
      else c->drawCircle(m, 15, stroke(withAlpha(t.lab, fade), 1.4f));
      if (i == chosen) c->drawCircle(m, 19.5f, stroke(t.accent, 2));
      else if (i == nx && !locked(i)) c->drawCircle(m, 19.5f, dashed(withAlpha(t.accent, 0.8f), 1.4f, 3, 4));  // go here next
      if (fR.measuring() && fR.live().spot == i) c->drawArc(SkRect::MakeXYWH(m.x() - 19.5f, m.y() - 19.5f, 39, 39), -90, (float)(360 * fR.live().at), false, stroke(t.accent, 4));
      const SkColor ink = (g && !half) || i == chosen ? t.onAccent : withAlpha(t.ink, fade);
      if (g && !half) {  // a tick
        SkPathBuilder w;
        w.moveTo(m.x() - 5, m.y() + 0.5f); w.lineTo(m.x() - 1.5f, m.y() + 4); w.lineTo(m.x() + 5.5f, m.y() - 3.5f);
        c->drawPath(w.detach(), stroke(ink, 2));
      } else {
        const std::string w = half ? "1/2" : std::to_string(i + 1);
        textAt(c, x, w, m.x() - textW(x, w, 12.5f) / 2, m.y() + 4.5f, 12.5f, ink);
      }
      if (fR.takes(i) > 1 && !fR.aims()) textAt(c, x, "×" + std::to_string(fR.takes(i)), m.x() + 17, m.y() - 11, 11, t.ink);
    }
  }

 private:
  RoomFix& fR;
};

// the microphone's level right now, beside its menu
class LevelView : public ui::View {
 public:
  explicit LevelView(RoomFix& r) : fR(r) { width(54).height(6); tip = "Microphone level"; }
  std::string describe() const override { return "microphone level"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const float v = std::clamp(((float)fR.live().peak + 60) / 60, 0.f, 1.f);
    c->drawRect(bounds(), fillP(x.th.well));
    c->drawRect(SkRect::MakeXYWH(bounds().left(), bounds().top(), bounds().width() * v, bounds().height()), fillP(fR.live().peak > -1 ? x.th.over : x.th.ok));
  }

 private:
  RoomFix& fR;
};

class StarsView : public ui::View {
 public:
  StarsView() { width(kStarsW).height(12); tip = "How well this kind of microphone measures a room"; }
  int n = 4;
  std::string describe() const override { return std::to_string(n) + " of 5 stars"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override { stars(c, bounds().left(), bounds().centerY(), n, x.th.warn, withAlpha(x.th.lab, 0.3f)); }
};

// where the microphone goes: seen from the side, and in words
class GuideView : public ui::View {
 public:
  GuideView() { height(kGuideH); }
  std::string lines[4];
  std::string high = "1.2 m";
  int aim = 2;  // RoomAim
  std::string describe() const override { return "microphone placement: " + lines[0]; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float r = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(b.makeInset(0.5f, 0.5f), r, r), stroke(t.line, 1));
    const float ox = b.left() + 12, floor = b.bottom() - 10;
    c->drawLine(ox, floor, ox + 150, floor, stroke(withAlpha(t.lab, 0.4f), 1));
    c->drawRect(SkRect::MakeXYWH(ox + 6, floor - 58, 20, 30), stroke(t.accent, 1.4f));  // a speaker on its stand
    c->drawCircle(ox + 16, floor - 38, 6, stroke(t.accent, 1));
    c->drawLine(ox + 16, floor - 28, ox + 16, floor, stroke(t.accent, 1.2f));
    c->drawLine(ox + 34, floor - 44, ox + 76, floor - 44, dashed(withAlpha(t.accent, 0.8f), 1.2f, 2, 4));
    c->drawLine(ox + 96, floor, ox + 96, floor - 44, stroke(t.ink, 1.5f));  // the microphone on its stand
    c->drawLine(ox + 86, floor, ox + 106, floor, stroke(t.ink, 1.5f));
    const SkRect mic = aim == kAimUp ? SkRect::MakeXYWH(ox + 93, floor - 60, 6, 16) : aim == kAimAway ? SkRect::MakeXYWH(ox + 96, floor - 47, 18, 6) : SkRect::MakeXYWH(ox + 78, floor - 47, 18, 6);
    c->drawRRect(SkRRect::MakeRectXY(mic, 3, 3), fillP(t.ink));
    c->drawLine(ox + 122, floor - 56, ox + 122, floor, dashed(t.lab, 1, 2, 3));
    textAt(c, x, high, ox + 128, floor - 24, 10.5f, t.lab);
    for (int k = 0; k < 4; ++k) textAt(c, x, lines[k], ox + 176, b.top() + 22 + k * 18.5f, 12.5f, k ? t.lab : t.ink, false, k == 0);
  }
};

// 20 Hz to 20 kHz: what the microphone hears while it measures; else the room as it is, how far the spots differ, and as it will be
class CurveView : public ui::View {
 public:
  explicit CurveView(RoomFix& r) : fR(r) { height(kCurveH); }
  bool after = false;  // the correction is what you hear now
  std::string describe() const override { return "room before and after"; }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float r = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(t.display));
    const SkRect g = SkRect::MakeLTRB(b.left() + 30, b.top() + 8, b.right() - 8, b.bottom() - 18);
    const auto X = [&](double hz) { return g.left() + g.width() * (float)(std::log10(std::clamp(hz, 20.0, 20000.0) / 20) / 3); };
    const auto Y = [&](double db) { return g.top() + g.height() * (float)((15 - std::clamp(db, -30.0, 15.0)) / 45); };
    const RoomPlace* p = fR.place();
    const al::room::MicKind& mic = al::room::micKind(p ? p->mic : "omni");
    const double from = p && p->micName.empty() ? mic.from : 20, to = p && p->micName.empty() ? mic.to : 20000;
    if (from > 21) c->drawRect(SkRect::MakeLTRB(g.left(), g.top(), X(from), g.bottom()), fillP(withAlpha(t.ink, 0.05f)));  // what this microphone cannot judge
    if (to < 19000) c->drawRect(SkRect::MakeLTRB(X(to), g.top(), g.right(), g.bottom()), fillP(withAlpha(t.ink, 0.05f)));
    for (int hz : {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000}) {
      const float px = std::round(X(hz));
      c->drawRect(SkRect::MakeXYWH(px, g.top(), 1, g.height()), fillP(withAlpha(t.ink, 0.06f)));
      const std::string w = hz < 1000 ? std::to_string(hz) : std::to_string(hz / 1000) + "k";
      textAt(c, x, w, std::min(px - textW(x, w, 10) / 2, b.right() - textW(x, w, 10) - 2), b.bottom() - 5, 10, t.mut);
    }
    for (int db : {12, 6, 0, -6, -12, -18, -24}) {
      const float py = std::round(Y(db));
      c->drawRect(SkRect::MakeXYWH(g.left(), py, g.width(), 1), fillP(withAlpha(t.ink, db ? 0.06f : 0.16f)));
      const std::string w = (db > 0 ? "+" : "") + std::to_string(db);
      textAt(c, x, w, g.left() - 5 - textW(x, w, 10), py + 3.5f, 10, t.mut);
    }
    if (from > 21 && !fR.measuring()) textAt(c, x, "Not corrected with this microphone", g.left() + 6, g.bottom() - 6, 10, t.mut);
    double middle = 0;
    const auto line = [&](const std::vector<double>& v, const SkPaint& q, SkPoint* last = nullptr) {
      SkPathBuilder w;
      bool pen = false;
      for (int i = 0; i < (int)v.size(); ++i) {
        if (!std::isfinite(v[(size_t)i])) { pen = false; continue; }
        const SkPoint m{X(al::room::pointHz(i)), Y(v[(size_t)i] - middle)};
        if (pen) w.lineTo(m); else w.moveTo(m);
        pen = true;
        if (last) *last = m;
      }
      c->drawPath(w.detach(), q);
    };
    c->save();
    c->clipRect(g);
    std::vector<std::pair<std::string, SkColor>> key;
    const SkColor sides[2] = {t.warn, t.ok};
    const RoomLive& l = fR.live();
    if (fR.measuring() && l.step != "listen") {
      double top = -200;
      for (const auto& v : l.db) for (double d : v) if (std::isfinite(d)) top = std::max(top, d);
      middle = std::max(top, -60.0) - 9;  // room above it, and it hardly moves
      line(l.noise, dashed(withAlpha(t.lab, 0.7f), 1, 1, 3));
      for (size_t k = 0; k < l.db.size(); ++k) {
        SkPoint head{0, 0};
        const bool now = l.step == "sweep" && (int)k == l.speaker;
        line(l.db[k], stroke(sides[k & 1], 2.2f), now ? &head : nullptr);
        if (now && !l.rush && head.x() > 0) {  // where the tone is
          c->drawRect(SkRect::MakeXYWH(head.x(), g.top(), 1, g.height()), fillP(withAlpha(t.ink, 0.2f)));
          c->drawCircle(head, 3.5f, fillP(t.ink));
        }
      }
      if (l.db.size() == 2) key = {{"Left", sides[0]}, {"Right", sides[1]}};
      else for (size_t k = 0; k < l.db.size() && k < 4 && l.db.size() > 1; ++k) key.push_back({"Speaker " + std::to_string(k + 1), sides[k & 1]});
    } else if (p && p->fit.ok && !p->fit.side.empty()) {
      const size_t n = al::room::kPoints;
      const double sn = (double)p->fit.side.size();
      std::vector<double> before(n, 0.0), then(n, 0.0), wide(n, 0.0);
      for (const al::room::FitSide& f : p->fit.side)
        for (size_t i = 0; i < n && i < f.before.size(); ++i) {
          before[i] += f.before[i] / sn, then[i] += (f.before[i] + f.correction[i] * p->amount) / sn;
          if (i < f.spread.size()) wide[i] += f.spread[i] / sn;
        }
      if (fR.measured() > 1) {  // how far the spots differ: a band that narrows where they agree
        SkPathBuilder w;
        for (size_t i = 0; i < n; ++i) { const SkPoint m{X(al::room::pointHz((int)i)), Y(before[i] + wide[i] / 2)}; if (i) w.lineTo(m); else w.moveTo(m); }
        for (size_t i = n; i-- > 0;) w.lineTo({X(al::room::pointHz((int)i)), Y(before[i] - wide[i] / 2)});
        w.close();
        c->drawPath(w.detach(), fillP(withAlpha(t.lab, 0.16f)));
      }
      line(p->fit.target, dashed(t.mut, 1, 4, 4));
      line(before, stroke(after ? withAlpha(t.ink, 0.5f) : t.ink, after ? 1.3f : 2));
      if (after) line(then, stroke(t.accent, 2.3f)); else line(then, dashed(t.accent, 1.4f, 2, 3));
      key = {{"Heard", t.ink}, {"After", t.accent}, {"Aim", t.mut}};
      if (fR.checked().ok() && fR.applied() && !fR.canApply()) {  // measured once more, through the correction
        std::vector<double> got(n, 0.0);
        const auto& cs = fR.checked().side;
        for (const auto& s : cs) for (size_t i = 0; i < n && i < s.db.size(); ++i) got[i] += s.db[i] / (double)cs.size();
        double a = 0, w = 0;
        int m = 0;
        for (size_t i = 0; i < n; ++i) if (al::room::pointHz((int)i) > 300 && al::room::pointHz((int)i) < 3000) a += got[i], w += then[i], ++m;
        if (m) { for (double& d : got) d += (w - a) / m; line(got, stroke(t.ok, 1.6f)); key.push_back({"Checked", t.ok}); }
      }
    } else {
      const std::string w = "Curve grows here while tone plays";
      textAt(c, x, w, g.centerX() - textW(x, w, 12) / 2, g.centerY(), 12, t.mut);
    }
    c->restore();
    float px = g.left() + 8;
    for (const auto& k : key) {
      c->drawRect(SkRect::MakeXYWH(px, g.top() + 9, 14, 2), fillP(k.second));
      textAt(c, x, k.first, px + 19, g.top() + 14, 11, t.lab);
      px += 27 + textW(x, k.first, 11);
    }
  }

 private:
  RoomFix& fR;
};

// behind the question mark: which microphone does this job how well, and what Fortuan does with each
class MicTable : public ui::View {
 public:
  explicit MicTable(RoomFix& r) : fR(r) { height(kHead + kRow * (float)micSays().size()); }
  std::function<void()> onPick;
  std::string describe() const override { return "microphone kinds"; }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Move) { const int h = row(p); if (h != fHot) fHot = h, invalidate(); return false; }
    if (e.kind != PointerEvent::Down || e.button != 0) return false;
    const int i = row(p);
    if (i < 0) return false;
    if (!fR.place()) fR.add();
    fR.setMic(micSays()[(size_t)i].id);
    if (onPick) onPick();
    return true;
  }
  void hoverChanged() override { if (!hovered()) fHot = -1; invalidate(); }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float cols[4] = {b.left() + 6, b.left() + 226, b.left() + 306, b.left() + 590};
    const char* heads[4] = {"Type", "Rating", "What it is like", "What Fortuan does"};
    for (int k = 0; k < 4; ++k) textAt(c, x, heads[k], cols[k], b.top() + 14, 11, t.mut);
    const std::string now = fR.place() ? fR.place()->mic : "omni";
    for (size_t i = 0; i < micSays().size(); ++i) {
      const MicSay& m = micSays()[i];
      const float top = b.top() + kHead + kRow * (float)i;
      c->drawRect(SkRect::MakeXYWH(b.left(), top, b.width(), 1), fillP(t.line));
      if ((int)i == fHot) c->drawRect(SkRect::MakeXYWH(b.left(), top + 1, b.width(), kRow - 1), fillP(withAlpha(t.ink, 0.05f)));
      const SkColor ink = now == m.id ? t.accent : t.ink;
      ui::drawGlyph(c, ui::glyphNamed(std::string("mic.") + m.id), {cols[0] + 10, top + 15}, ink, 18);
      textAt(c, x, m.name, cols[0] + 30, top + 19, 12.5f, ink);
      stars(c, cols[1], top + 15, m.stars, t.warn, withAlpha(t.lab, 0.3f));
      textAt(c, x, m.like, cols[2], top + 19, 12, t.lab);
      textAt(c, x, micDoes(m), cols[3], top + 19, 12, t.lab);
    }
  }

 private:
  static constexpr float kHead = 22, kRow = 30;
  int row(SkPoint p) const { const int i = (int)std::floor((p.y() - bounds().top() - kHead) / kRow); return i >= 0 && i < (int)micSays().size() ? i : -1; }
  RoomFix& fR;
  int fHot = -1;
};
// the small window with the code; it goes by itself once the phone is there
class PhoneSheet : public rest::Sheet {
 public:
  static constexpr float kW = 300;
  explicit PhoneSheet(AppCore& a) : Sheet("Use your phone", kW), fA(a) {
    body->gap(12).alignItems(1);
#if defined(FN_PHONE_CODE)
    body->add<ui::CodeView>(a.room().phone()->address());
#endif
    body->add<ui::Label>("1. Point phone camera at code\n2. Tap link\n3. Allow microphone", 2, ui::Label::Ink)->lines(3);
    fSay = body->add<ui::Label>("", 2, ui::Label::Lab);
    note->setHidden(true);
    sync();
  }
  ~PhoneSheet() override {
    if (RoomFix* r = fA.roomIf()) if (r->phone() && !r->phone()->here()) r->usePhone(false);
  }
  void sync() {
    const std::string s = fA.room().phone() && fA.room().phone()->lost() ? "No internet connection" : "Waiting for phone";
    if (fSay->text() != s) fSay->setText(s);
  }

 private:
  AppCore& fA;
  ui::Label* fSay = nullptr;
};
class RoomSheet : public rest::Sheet {
 public:
  explicit RoomSheet(AppCore& a) : Sheet("Room correction", kW), fA(a), fR(a.room()) {
    using Rows = std::vector<std::pair<std::string, std::string>>;
    body->gap(10);
    const auto row = [](ui::View* in) { ui::View* v = in->add<ui::View>(); v->row().alignItems(1).gap(8); return v; };
    ui::View* top = row(body);
    fInput = drop(top, "Input", [this] { inputs(); });
    fLevel = top->add<LevelView>(fR);
    fMic = drop(top, "Microphone type", [this] { mics(); }, "mic.omni");
    fStars = top->add<StarsView>();
    fHelp = top->add<ui::FaceButton>(ui::FaceButton::Key, "", "?", [this] { help(); }, 0, "Which microphone");
    fHelp->tip = "Which microphone works best";
    top->add<ui::View>()->grow();
    fSpeakers = drop(top, "Speakers", [this] { speakers(); });
    fGroup = drop(top, "Place", [this] { groups(); });
    fKind = drop(top, "Room", [this] { kinds(); });
    fWho = drop(top, "Who should hear it best", [this] { whos(); });
    fName = drop(top, "Another place, its name", [this] { places(); });
    fTable = body->add<ui::View>();  // behind the question mark, in the place of the room and the curve
    fTable->gap(8);
    fTable->add<ui::Label>("Any works: Fortuan adapts to its kind. Best is a measurement microphone with its calibration file. A phone or a clip-on is good enough. Laptop or headset only allow a rough correction.", 2, ui::Label::Lab)->lines(3);
    fTable->add<MicTable>(fR)->onPick = [this] { help(); };
    fTable->add<ui::Label>("Click a row to use that kind. Ranges are typical for each kind, not measured on yours. Always turn off noise reduction, voice isolation and direct monitoring.", 1, ui::Label::Mut)->lines(2);
    fTable->setHidden(true);
    ui::View* page = fPage = body->add<ui::View>();
    page->row().gap(12);
    ui::View* left = page->add<ui::View>();
    left->grow(1.12f).shrink(1).gap(10);
    ui::View* right = page->add<ui::View>();
    right->grow(1).shrink(1).gap(10);
    fRoom = left->add<RoomView>(fR);
    fRoom->onChoose = [this](int) { sync(); };
    ui::View* go = row(left);
    fGo = go->add<ui::FaceButton>(ui::FaceButton::Main, "play", "Measure", [this] { measure(); });
    fStop = go->add<ui::FaceButton>(ui::FaceButton::Key, "stop", "Stop", [this] { fR.stop(); });
    fPass = drop(go, "Passes after each other: steadier, takes longer", [this] { passes(); });
    fLoud = go->add<frame::SegRow>(Rows{{"-32", "Quiet"}, {"-20", "Normal"}, {"-12", "Loud"}}, "sweep level", [this](const std::string& v) { fR.level = std::atof(v.c_str()); sync(); });
    go->add<ui::View>()->grow();
    fReset = go->add<ui::FaceButton>(ui::FaceButton::Key, "", "Clear spot", [this] { fR.resetSpot(fRoom->chosen); });
    fGuide = left->add<GuideView>();
    ui::View* head = row(right);
    head->height(28);
    fBig = head->add<ui::Label>("", 3, ui::Label::Ink, 500);
    fBig->oneLine();
    fSay = head->add<ui::Label>("", 2, ui::Label::Lab);
    fSay->oneLine().grow().shrink(1);
    fCurve = right->add<CurveView>(fR);
    ui::View* end = row(right);
    fTarget = end->add<frame::SegRow>(Rows{{"0", "Even"}, {"1", "Warm"}, {"2", "More bass"}}, "room target", [this](const std::string& v) { fR.setTarget(std::atoi(v.c_str())); });
    fAmount = end->add<ui::Slider>(120.f);
    fAmount->setLook(ui::Slider::Named, "Amount");
    fAmount->defaultValue = 1;
    fAmount->onChange = [this](float v) { fR.setAmount(v, false); };
    fAmount->onDone = [this] { fR.setAmount(fAmount->value()); };
    fTiming = end->add<ui::Toggle>(false, [this](bool on) { fR.setTiming(on); });
    fTiming->tip = "Lines up bass and middle in time. Sound comes 25 ms later";
    end->add<ui::Label>("Timing", 2, ui::Label::Lab);
    ui::View* foot = fFootRow = row(body);
    fResetAll = foot->add<ui::FaceButton>(ui::FaceButton::Key, "", "Reset all", [this] { fR.resetAll(); fRoom->chosen = 0; sync(); });
    fFoot = foot->add<ui::Label>("", 2, ui::Label::Lab);
    fFoot->oneLine().grow().shrink(1);
    fHear = foot->add<frame::SegRow>(Rows{{"0", "Before"}, {"1", "After"}}, "hear correction", [this](const std::string& v) { hear(v == "1"); });
    fHear->tip = "Compare, equally loud";
    fCheck = foot->add<ui::FaceButton>(ui::FaceButton::Key, "", "Check", [this] { fR.check(fRoom->chosen); });
    fCheck->tip = "Measures once more, through correction";
    fApply = foot->add<ui::FaceButton>(ui::FaceButton::Main, "", "Apply", [this] { fR.apply(); sync(); });
    note->setHidden(true);
    fR.onChanged = [this] { sync(); };
    fR.onLive = [this] { live(); };
    fR.listen(true);
    sync();
  }
  void openPhone() {
    if (!fR.usePhone(true)) return;
    if (fR.phone()->here()) return;
    if (!rest::findSheet("room phone")) {
      rest::Sheet* s = rest::openSheet(fA, "room phone", std::make_unique<PhoneSheet>(fA));
      const SkRect r = winRect();
      fA.ui().placeLayer(s, {r.centerX() - PhoneSheet::kW / 2, r.top() + 90});
    }
    sync();
  }
  ~RoomSheet() override {
    if (RoomFix* r = fA.roomIf()) { r->onChanged = r->onLive = nullptr; r->stop(); r->listen(false); r->preview(false); r->compare(false); r->usePhone(false); }
    if (rest::Sheet* s = rest::findSheet("room phone")) s->close();
  }
  void sync() {
    const RoomPlace* p = fR.place();
    const RoomKind& k = roomKind(p ? p->kind : "");
    const bool run = fR.measuring();
    fRoom->chosen = std::min(fRoom->chosen, fRoom->count() - 1);
    if (fRoom->locked(fRoom->chosen)) fRoom->chosen = 0;
    const int i = fRoom->chosen, n = fR.takes(i), who = p ? p->who : 0;
    const MicSay& mic = micSay(p ? p->mic : "omni");
    fInput->setText(inputName());
    fMic->setText(p && !p->micName.empty() ? cut(p->micName) : mic.name);
    fMic->setPic(std::string("mic.") + mic.id);
    fStars->n = p && !p->micName.empty() ? 5 : mic.stars;
    fSpeakers->setText(p && p->speakers == 1 ? "1 small speaker" : "2 speakers");
    fGroup->setText(kGroups[k.group]);
    fKind->setText(k.name);
    fWho->setText(std::string("For ") + kWho[k.group][who]);
    fName->setText(p ? p->name : "Room 1");
    fPass->setText(std::to_string(fPasses) + (fPasses == 1 ? " pass" : " passes"));
    // where the microphone goes
    const RoomPoint q = k.spots[i];
    const RoomAim a = aim();
    const std::string where = way(i);
    const bool one = mic.id == std::string("shotgun"), speakersWay = one || mic.id == std::string("studio") || mic.id == std::string("stage") || k.group > 0;
    fGuide->aim = one ? a : speakersWay ? kAimSpeakers : kAimUp;
    fGuide->high = metres(q.z);
    fGuide->lines[0] = where;
    fGuide->lines[1] = std::string(i ? "" : "Ear height, ") + metres(q.z) + " high. Point mic " + (fGuide->aim == kAimUp ? "at ceiling" : fGuide->aim == kAimAway ? "away from speakers" : "at speakers");
    if (fR.phone()) fGuide->lines[1] = std::string(i ? "" : "Ear height, ") + metres(q.z) + " high. Keep hand off bottom edge";
    fGuide->lines[2] = k.group == 0 ? (fR.phone() ? "Keep nothing between phone and speakers" : "Keep nothing between mic and speakers") : "Stay 1 m from walls, off centre line";
    fGuide->lines[3] = k.group == 2 ? "Wind changes results. Stand back while tone plays" : "Stand back while tone plays";
    fGuide->invalidate();
    // the buttons
    fGo->setText(fR.aims() && a == kAimAway ? "Measure away" : n ? "Measure again" : "Measure");
    fGo->setHidden(run);
    fGo->setEnabled(!fR.phone() || fR.phone()->here());
    fStop->setHidden(!run);
    fReset->setEnabled(n > 0 && !run);
    fResetAll->setEnabled(fR.measured() > 0 && !run);
    char t[16];
    std::snprintf(t, sizeof t, "%.0f", fR.level);
    fLoud->setValue(t);
    fTarget->setValue(std::to_string(p ? p->target : 1));
    if (!fAmount->dragging()) fAmount->setValue(p ? (float)p->amount : 1);
    fTiming->setOn(p && p->timing, false);
    const bool fit = p && p->fit.ok, after = fR.previews() || (fR.heard() && !fR.compares());
    fHear->setHidden(!fit);
    fHear->setValue(after ? "1" : "0");
    fCurve->after = after;
    fCheck->setHidden(!fR.applied() || fR.canApply());
    fCheck->setEnabled(!run);
    fApply->setText(fR.stale() ? "Apply changes" : fR.applied() && !fR.canApply() ? "Applied" : "Apply");
    fApply->setEnabled(fR.canApply() && !run);
    double was = 0;
    const double holds = fR.worth(&was);
    char w[96];
    std::snprintf(w, sizeof w, "Holds within %.1f dB elsewhere. Fixes tone, not echo", holds);
    say(fFoot, !fR.why().empty() ? fR.why() : !fit ? "Nothing sounds different before Apply" : holds > 0 ? w : fR.measured() < 3 ? "3 spots are enough. More is better" : "Fixes tone, not echo");
    words();
    phone();
    fRoom->invalidate();
    fCurve->invalidate();
    fStars->invalidate();
    body->relayout();
  }

 private:
  static void say(ui::Label* l, const std::string& s) { if (l->text() != s) l->setText(s); }
  // the song's bass notes that the room hides at the seat: "Hard to hear here: F1, F#1 in Bass"
  std::string hidden() const {
    const song::Song* s = fA.arrangement() ? fA.arrangement()->song() : nullptr;
    const auto m = blind::here();
    if (!s || !m) return {};
    std::map<int, int> n;
    std::map<std::string, int> who;
    for (const song::Track& t : s->tracks)
      for (const song::Clip& c : t.clips)
        if (c.midi && !c.mute)
          for (const song::Note& x : c.notes)
            if (x.p >= 24 && x.p <= 55 && blind::noteDb(*m, blind::pitchHz(x.p)) < blind::kNote) ++n[x.p], ++who[t.name];
    if (n.empty()) return {};
    std::vector<std::pair<int, int>> v;
    for (auto& [p, k] : n) v.push_back({k, p});
    std::sort(v.rbegin(), v.rend());
    std::string o;
    for (size_t i = 0; i < v.size() && i < 3; ++i) o += (i ? ", " : "") + noteName(v[i].second);
    return "Hard to hear here: " + o + " in " + std::max_element(who.begin(), who.end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
  }
  // the two lines over the curve
  void words() {
    const RoomLive& l = fR.live();
    const int i = fRoom->chosen, n = fR.takes(i), sp = fR.place() ? fR.place()->speakers : 2;
    std::string big, below;
    if (fR.measuring()) {
      if (l.step == "sweep") {
        big = sp == 1 ? "Speaker" : sp == 2 ? (l.speaker ? "Right speaker" : "Left speaker") : "Speaker " + std::to_string(l.speaker + 1);
        below = (l.rush ? std::string("All pitches at once") : hertz(std::max(20.0, l.hz))) + (l.passes > 1 ? ", pass " + std::to_string(l.pass + 1) + " of " + std::to_string(l.passes) : "");
      } else if (l.step == "work") big = "Working";
      else big = "Quiet, please", below = l.rush && !al::room::micKind(fR.place()->mic).sways ? "Microphone changes loudness, using noise" : "Listening to room";
    } else if (!fR.trouble().empty()) big = "Not measured", below = fR.trouble();
    else if (n) {
      static const char* grades[4] = {"", "Noisy", "Fair", "Good"};
      big = "Spot " + std::to_string(i + 1) + ": " + grades[fR.grade(i)];
      below = !fR.hint(i).empty() ? fR.hint(i) : i == 0 && !hidden().empty() ? hidden() : n > 1 ? std::to_string(n) + " passes" : "";
    } else if (fR.measured()) big = std::to_string(fR.measured()) + " of " + std::to_string(fRoom->count()) + " measured", below = "Microphone to spot " + std::to_string(i + 1);
    else big = "Nothing measured yet", below = fR.phone() && !fR.phone()->here() ? "Phone is not connected" : fR.phone() ? "Press Measure here or on phone" : "Choose a spot, press Measure";
    say(fBig, big);
    say(fSay, below);
  }
  void live() {
    words();
    if (fR.phone() && fR.live().step == "sweep") fR.phone()->progress(fR.live().at);
    fCurve->invalidate();
    fRoom->invalidate();
    fLevel->invalidate();
  }
  RoomAim aim() const { return fR.aims() && fR.takes(fRoom->chosen, kAimSpeakers) && !fR.takes(fRoom->chosen, kAimAway) ? kAimAway : kAimSpeakers; }
  // where a spot is, seen from the first
  std::string way(int i) const {
    if (!i) return "Start where you listen";
    const RoomPoint q = roomKind(fR.place() ? fR.place()->kind : "").spots[i];
    std::string s = metres(std::fabs(q.x)) + " " + (q.x < 0 ? "left" : "right") + (q.y == 0 ? "" : ", " + metres(std::fabs(q.y)) + (q.y > 0 ? " forward" : " back")) + " of spot 1";
    if (q.x == 0) s = metres(std::fabs(q.y)) + (q.y > 0 ? " in front of" : " behind") + " spot 1";
    return "Spot " + std::to_string(i + 1) + ": " + s;
  }
  // ---- a phone as microphone: it shows the same spots, and its buttons do what the ones here do
  int phoneSpot() const { return !fR.takes(fRoom->chosen) ? fRoom->chosen : fRoom->next(); }
  void phone() {
    PhoneMic* p = fR.phone();
    if (rest::Sheet* s = rest::findSheet("room phone")) {
      if (!p || p->here()) s->close();
      else static_cast<PhoneSheet*>(s)->sync();
    }
    if (!p) return;
    p->onDo = [this](const std::string& what) {
      if (what == "stop") fR.stop();
      else if (what == "apply" && fR.canApply()) fR.apply();
      else if (!fR.measuring() && (what == "measure" || what == "again")) {
        const int i = what == "again" ? fLast : phoneSpot();
        if (i < 0) return;
        fRoom->chosen = i;
        measure();
      }
      sync();
    };
    const bool run = fR.measuring();
    if (run) fLast = fR.live().spot;
    if (fLast >= fRoom->count() || (fLast >= 0 && !run && !fR.takes(fLast))) fLast = -1;
    const int i = run ? fR.live().spot : phoneSpot();
    frame::Json j = frame::Json::object(), ok = frame::Json::array(), at = frame::Json::array();
    const SkRect b = fRoom->bounds();
    for (int k = 0; k < fRoom->count(); ++k) {
      ok.push(fR.takes(k) > 0);
      frame::Json q = frame::Json::array();
      const SkPoint s = fRoom->at(k);
      q.push(std::round((s.x() - b.left()) / std::max(1.f, b.width()) * 1000) / 1000.0);
      q.push(std::round((s.y() - b.top()) / std::max(1.f, b.height()) * 1000) / 1000.0);
      at.push(std::move(q));
    }
    std::string title, text;
    const bool bad = !run && !fR.trouble().empty();
    if (run) title = "Measuring", text = "Keep phone still";
    else if (bad) title = "Not measured", text = fR.trouble();
    else if (i < 0) title = "All spots measured", text = fR.canApply() ? "Apply, then listen" : "Correction is on";
    else title = i ? "Move phone to spot " + std::to_string(i + 1) : "Phone to where you listen", text = (i ? way(i).substr(way(i).find(": ") + 2) + ", " : "Ear height, ") + metres(roomKind(fR.place() ? fR.place()->kind : "").spots[i].z) + " high";
    j.set("step", run ? "run" : i < 0 ? "done" : "ready").set("spot", std::max(0, i)).set("ok", std::move(ok)).set("at", std::move(at)).set("speakers", fR.place() ? fR.place()->speakers : 2);
    j.set("title", title).set("text", text).set("bad", bad).set("again", !run && fLast >= 0).set("apply", !run && fR.canApply() && (i < 0 || fR.measured() >= 3));
    p->show(j);
  }
  void measure() { fR.measure(fRoom->chosen, fPasses, false, aim()); sync(); }
  // Before and After, equally loud: what is on screen before Apply, what was applied after it
  void hear(bool after) {
    if (after) {
      fR.compare(false);
      if (fR.canApply()) fR.preview(true);
      else if (fR.applied() && !fR.on()) fR.setOn(true);
    } else if (fR.previews() && !fR.applied()) fR.preview(false);
    else fR.compare(true);
    sync();
  }
  void help() {
    const bool show = fTable->hidden();
    fTable->setHidden(!show);
    fPage->setHidden(show);
    fFootRow->setHidden(show);
    body->relayout();
  }
  ui::FaceButton* drop(ui::View* in, const char* tip, std::function<void()> f, const char* pic = "") {
    auto* b = in->add<ui::FaceButton>(ui::FaceButton::Drop, pic, "-", std::move(f));  // sync() writes its words; without any it would have no room for them
    b->tip = tip;
    return b;
  }
  static std::string cut(const std::string& s) { return s.size() > 24 ? utf8::cut(s, 22) + "…" : s; }
  std::string inputName() const {
    if (fR.phone()) return "Your phone";
    const std::string uid = fA.frame().prefs.text("audio.input");
    for (const std::string& c : frame::settingChoices()["audio.input"]) if (c.compare(0, uid.size() + 1, uid + "|") == 0) return cut(c.substr(uid.size() + 1));
    return "System default";
  }
  void menu(ui::View* under, std::vector<ui::MenuItem> v) {
    const SkRect r = under->winRect();
    ui::openMenu(fA.ui(), std::move(v), {r.left(), r.bottom() + 2}, this);
  }
  static ui::MenuItem item(const std::string& name, bool on, std::function<void()> f) {
    ui::MenuItem m{name, std::move(f)};
    m.check = true;
    m.checked = on;
    return m;
  }
  static ui::MenuItem heading(const std::string& name) { ui::MenuItem m{name}; m.head = true; return m; }
  void need() { if (!fR.place()) fR.add(); }
  void inputs() {
    std::vector<ui::MenuItem> v;
    AppCore* a = &fA;
    const std::string now = a->frame().prefs.text("audio.input");
    for (const std::string& c : frame::settingChoices()["audio.input"]) {
      const size_t bar = c.find('|');
      if (bar != std::string::npos) v.push_back(item(c.substr(bar + 1), !fR.phone() && c.substr(0, bar) == now, [this, a, uid = c.substr(0, bar)] { fR.usePhone(false); a->frame().prefs.set("audio.input", frame::Json(uid)); fR.listen(false); fR.listen(true); sync(); }));
    }
    if (v.empty()) { ui::MenuItem m{"No microphone found"}; m.disabled = true; v.push_back(std::move(m)); }
    if (PhoneMic::possible()) {
      v.push_back({"-"});
      ui::MenuItem m = item("Your Phone…", !!fR.phone(), [this] { openPhone(); });
      m.icon = [](SkCanvas* c, SkPoint at, SkColor ink) { ui::drawGlyph(c, ui::glyphNamed("mic.phone"), at, ink); };
      m.tip = "Scan a code. No cable, nothing to install";
      v.push_back(std::move(m));
    }
    menu(fInput, std::move(v));
  }
  void mics() {
    std::vector<ui::MenuItem> v;
    need();
    for (const MicSay& m : micSays()) {
      ui::MenuItem it = item(m.name, fR.place()->mic == m.id && fR.place()->micName.empty(), [this, id = std::string(m.id)] { fR.setMic(id); });
      it.tip = std::string(m.like) + ". " + micDoes(m);
      it.icon = [id = std::string("mic.") + m.id](SkCanvas* c, SkPoint at, SkColor ink) { ui::drawGlyph(c, ui::glyphNamed(id), at, ink); };
      it.sideW = kStarsW;
      it.side = [n = m.stars](SkCanvas* c, const ui::Ctx& x, const SkRect& r, bool lit) { stars(c, r.left(), r.centerY(), n, lit ? x.th.onAccent : x.th.warn, withAlpha(lit ? x.th.onAccent : x.th.lab, 0.3f)); };
      v.push_back(std::move(it));
    }
    v.push_back({"-"});
    const std::string file = fR.place()->micName;
    v.push_back({file.empty() ? "Calibration File…" : file, [this] { fA.host().openFileDialog([this](std::vector<std::string> f) { if (!f.empty() && !fR.setMicFile(f[0])) say(fSay, "No microphone curve in this file"); }); }});
    if (!file.empty()) v.push_back({"Remove Calibration File", [this] { fR.setMicFile(""); }});
    menu(fMic, std::move(v));
  }
  void speakers() {
    std::vector<ui::MenuItem> v;
    need();
    v.push_back(item("2 Speakers", fR.place()->speakers == 2, [this] { fR.setSpeakers(2); }));
    ui::MenuItem one = item("1 Small Speaker", fR.place()->speakers == 1, [this] { fR.setSpeakers(1); });
    one.tip = "A portable box, also low or behind a screen. Bass it cannot play is never lifted";
    v.push_back(std::move(one));
    menu(fSpeakers, std::move(v));
  }
  void groups() {
    std::vector<ui::MenuItem> v;
    need();
    const int now = roomKind(fR.place()->kind).group;
    for (int g = 0; g < 3; ++g)
      v.push_back(item(kGroups[g], g == now, [this, g, now] {
        if (g == now) return;
        for (const RoomKind& k : roomKinds()) if (k.group == g) { fR.setKind(k.id); break; }
      }));
    menu(fGroup, std::move(v));
  }
  void kinds() {
    std::vector<ui::MenuItem> v;
    need();
    const int g = roomKind(fR.place()->kind).group;
    for (const RoomKind& k : roomKinds()) if (k.group == g) v.push_back(item(k.name, fR.place()->kind == k.id, [this, id = std::string(k.id)] { fR.setKind(id); }));
    menu(fKind, std::move(v));
  }
  void whos() {
    std::vector<ui::MenuItem> v;
    need();
    const int g = roomKind(fR.place()->kind).group;
    v.push_back(heading("Who should hear it best?"));
    for (int w = 0; w < 3; ++w) {
      ui::MenuItem m = item(kWho[g][w], fR.place()->who == w, [this, w] { fR.setWho(w); });
      m.value = std::to_string(5 + 2 * w) + " spots";
      v.push_back(std::move(m));
    }
    menu(fWho, std::move(v));
  }
  void passes() {
    std::vector<ui::MenuItem> v;
    for (int n : {1, 2, 4}) {
      ui::MenuItem m = item(n == 1 ? "1 Pass" : std::to_string(n) + " Passes", fPasses == n, [this, n] { fPasses = n; sync(); });
      if (n > 1) m.value = "Steadier, takes longer";
      v.push_back(std::move(m));
    }
    if (fR.takes(fRoom->chosen)) {
      v.push_back({"-"});
      v.push_back({"Add a Pass to This Spot", [this] { fR.measure(fRoom->chosen, 1, true, kAimSpeakers); sync(); }});
    }
    menu(fPass, std::move(v));
  }
  void places() {
    std::vector<ui::MenuItem> v;
    RoomFix* r = &fR;
    need();
    for (int i = 0; i < (int)r->places().size(); ++i) {
      ui::MenuItem m = item(r->places()[(size_t)i].name, i == r->now(), [r, i] { r->pick(i); });
      m.sub = r->places()[(size_t)i].output;
      v.push_back(std::move(m));
    }
    v.push_back({"-"});
    v.push_back({"New Place", [r] { r->add(); }});
    v.push_back({"Rename…", [this, r] { ui::askText(fA.ui(), "Rename place", r->place()->name, [r](const std::string& n) { r->rename(n); }); }});
    v.push_back(item("Correction On", r->on(), [r] { r->setOn(!r->on()); }));
    ui::MenuItem d{"Delete This Place", [this, r] {
      ui::openDialog(fA.ui(), "Delete “" + r->place()->name + "”?", "To get it back, you have to measure again.", {"Cancel", "Delete"}, [r](int i) { if (i == 1) r->remove(); });
    }};
    d.danger = true;
    v.push_back(std::move(d));
    menu(fName, std::move(v));
  }
  AppCore& fA;
  RoomFix& fR;
  RoomView* fRoom = nullptr;
  CurveView* fCurve = nullptr;
  GuideView* fGuide = nullptr;
  ui::View *fTable = nullptr, *fPage = nullptr, *fFootRow = nullptr;
  LevelView* fLevel = nullptr;
  StarsView* fStars = nullptr;
  ui::Label *fSay = nullptr, *fBig = nullptr, *fFoot = nullptr;
  ui::FaceButton *fInput = nullptr, *fMic = nullptr, *fHelp = nullptr, *fSpeakers = nullptr, *fGroup = nullptr, *fKind = nullptr, *fWho = nullptr, *fPass = nullptr, *fName = nullptr,
      *fGo = nullptr, *fStop = nullptr, *fReset = nullptr, *fResetAll = nullptr, *fCheck = nullptr, *fApply = nullptr;
  frame::SegRow *fLoud = nullptr, *fTarget = nullptr, *fHear = nullptr;
  ui::Slider* fAmount = nullptr;
  ui::Toggle* fTiming = nullptr;
  int fPasses = 1, fLast = -1;
};
}  // namespace

void openRoomPhone() { if (rest::Sheet* s = rest::findSheet("room correction")) static_cast<RoomSheet*>(s)->openPhone(); }

void openRoomWindow(AppCore& app) {
  if (rest::Sheet* s = rest::findSheet("room correction")) { s->close(); return; }
  if (app.sound()) app.sound()->findDevices(false);
  rest::Sheet* s = rest::openSheet(app, "room correction", std::make_unique<RoomSheet>(app));
  app.ui().placeLayer(s, {std::max(8.f, (app.ui().size().width() - kW) / 2), 96});
}

}  // namespace fn
