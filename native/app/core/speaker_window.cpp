// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Speakers window (core/speaker_set.h; docs/native-ui/speaker-setups.md, "The window"): the room from above, where
// speakers and the seat are dragged to where they stand, the list with what each one is and plays, and the one move that helps most.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../dsp/al_roomsolve.h"
#include "arrange/draw_util.h"
#include "clips/clips.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "core/speaker_set.h"
#include "core/ui/face_button.h"
#include "core/ui/widgets.h"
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
constexpr float kW = 1040, kMapH = 412;

SkPaint stroke(SkColor c, float w) {
  SkPaint p;
  p.setColor(c); p.setStroke(true); p.setStrokeWidth(w); p.setAntiAlias(true);
  p.setStrokeCap(SkPaint::kRound_Cap); p.setStrokeJoin(SkPaint::kRound_Join);
  return p;
}
SkPaint dashed(SkColor c, float w) {
  SkPaint p = stroke(c, w);
  const SkScalar d[2] = {3, 4};
  p.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(d, 2), 0));
  return p;
}
std::string say(const char* f, double v) { char t[80]; std::snprintf(t, sizeof t, f, v); return t; }
std::string metres(double m) { return m < 1 ? say("%.0f cm", m * 100) : say("%.2f m", m); }

// the room to scale, the wall you look at above. Speakers, the seat and the chosen speaker's turn are dragged
class MapView : public ui::View {
 public:
  explicit MapView(SpeakerSet& s) : fS(s) { height(kMapH); }
  std::string describe() const override { return "speakers in the room"; }
  int chosen = 0;
  std::function<void()> onChoose;
  float scale() const { const auto& r = fS.setup().room; return std::min((bounds().width() - 70) / (float)r.w, (bounds().height() - 50) / (float)r.d); }
  SkPoint at(const place::Spot& p) const {
    const auto& r = fS.setup().room;
    const float k = scale();
    return {bounds().centerX() + (float)(p.x - r.w / 2) * k, bounds().centerY() + (float)(p.y - r.d / 2) * k};
  }
  SkPoint handle(int i) const {
    const place::Speaker& s = fS.setup().room.speakers[(size_t)i];
    const SkPoint m = at(s.at);
    const float a = (float)(s.turn * place::kPi / 180);
    return {m.x() + 36 * std::sin(a), m.y() + 36 * std::cos(a)};
  }
  bool holds(SkPoint p) const { return what(p) != None; }
  Cursor cursorAt(SkPoint p, uint32_t) const override { return fDrag != None ? Cursor::Grabbing : holds(p) ? Cursor::Grab : Cursor::Arrow; }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down) {
      if (e.button != 0 || fS.busy()) return false;
      int who = -1;
      fDrag = what(p, &who);
      if (fDrag == None) return false;
      if (fDrag == Speaker && who != chosen) { chosen = who; if (onChoose) onChoose(); }
      fMoved = false;
      fFrom = p;
      const auto& r = fS.setup().room;
      fOff = (fDrag == Seat ? at(r.seat) : fDrag == Turn ? handle(chosen) : at(r.speakers[(size_t)chosen].at)) - p;
      invalidate();
      return true;
    }
    if (fDrag == None) return false;
    if (e.kind == PointerEvent::Move) {
      if (!fMoved && SkPoint::Distance(p, fFrom) < 3) return true;
      if (!fMoved) fS.mark();
      fMoved = true;
      const SkPoint q = p + fOff;
      fS.edit([&](SpeakerSetup& s) {
        place::Room& r = s.room;
        const double x = r.w / 2 + (q.x() - bounds().centerX()) / scale(), y = r.d / 2 + (q.y() - bounds().centerY()) / scale();
        const auto cm = [](double v) { return std::round(v * 100) / 100; };
        if (fDrag == Seat) { r.seat.x = cm(x), r.seat.y = cm(y); return; }
        place::Speaker& k = r.speakers[(size_t)chosen];
        if (fDrag == Turn) {
          k.turn = std::round(std::atan2(x - k.at.x, y - k.at.y) * 180 / place::kPi);
          const double to = place::aimed(r, k.at);
          if (std::fabs(std::remainder(k.turn - to, 360)) < 4) k.turn = std::round(to);  // at you: it holds on there
        } else k.at.x = cm(x), k.at.y = cm(y);
      }, false);
      return true;
    }
    if (e.kind == PointerEvent::Up) {
      fDrag = None;
      if (fMoved) fS.edit([](SpeakerSetup&) {});
      invalidate();
      return true;
    }
    return true;
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SpeakerSetup& s = fS.setup();
    const place::Room& r = s.room;
    const float k = scale(), round = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), round, round), fillP(t.display));
    const SkPoint a = at({0, 0}), b = at({r.w, r.d});
    for (int m = 1; m < r.w; ++m) c->drawRect(SkRect::MakeXYWH(std::round(a.x() + m * k), a.y(), 1, b.y() - a.y()), fillP(withAlpha(t.ink, 0.05f)));  // a line every metre
    for (int m = 1; m < r.d; ++m) c->drawRect(SkRect::MakeXYWH(a.x(), std::round(a.y() + m * k), b.x() - a.x(), 1), fillP(withAlpha(t.ink, 0.05f)));
    c->drawRect(SkRect::MakeLTRB(a.x(), a.y(), b.x(), b.y()), stroke(withAlpha(t.lab, 0.55f), 1.4f));
    c->drawLine(a.x(), a.y(), b.x(), a.y(), stroke(t.lab, 3));
    const std::string front = "Front wall";
    textAt(c, x, front, bounds().centerX() - textW(x, front, 10.5f) / 2, a.y() - 8, 10.5f, t.mut);
    const bool some = chosen >= 0 && chosen < (int)r.speakers.size(), pulling = fDrag != None && fMoved;
    const SkPoint seat = at(r.seat);
    const place::Move m = fS.advice();
    place::Room to = place::moved(r, m);
    if (m && !pulling) ghosts(c, t, r, to, m);
    if (pulling && fGhost.speakers.size() == r.speakers.size()) for (size_t i = 0; i < r.speakers.size(); ++i) if (fGhostMove.what != place::Move::Turn && place::apart(fWas.speakers[i].at, fGhost.speakers[i].at) > 0.01) box(c, fGhost.speakers[i], dashed(withAlpha(t.ok, 0.9f), 1.4f));
    if (!pulling) fWas = r, fGhost = to, fGhostMove = m;
    if (r.wide > 0 || r.deep > 0) {  // the audience around it
      const float w = std::max(6.f, (float)r.wide * k), h = std::max(6.f, (float)r.deep * k);
      const SkRect q = SkRect::MakeXYWH(seat.x() - w / 2, seat.y() - h / 2, w, h);
      c->drawRRect(SkRRect::MakeRectXY(q, round, round), fillP(withAlpha(t.ink, 0.07f)));
      c->drawRRect(SkRRect::MakeRectXY(q, round, round), stroke(withAlpha(t.ink, 0.3f), 1));
    }
    // the seat: a head and its shoulders, looking at the front wall
    const bool sits = pulling && fDrag != Seat;
    const SkColor person = withAlpha(pulling && fDrag == Seat && nearby(r.seat, fGhost.seat, fGhostMove.what == place::Move::Seat) ? t.ok : t.ink, sits ? 0.45f : 1);
    c->drawArc(SkRect::MakeXYWH(seat.x() - 15, seat.y() - 9, 30, 24), 190, 160, false, stroke(person, 2.2f));
    c->drawCircle(seat, 7, fillP(person));
    for (size_t i = 0; i < r.speakers.size(); ++i) {
      const bool mine = (int)i == chosen, right = pulling && mine && fDrag == Speaker && nearby(r.speakers[i].at, fGhost.speakers[i].at, place::apart(fWas.speakers[i].at, fGhost.speakers[i].at) > 0.01);
      const SkColor col = withAlpha(right ? t.ok : !fS.error(s.speakers[i].id).empty() && fS.on() ? t.warn : t.accent, pulling && !(mine && fDrag != Seat) ? 0.3f : mine ? 1 : 0.65f);
      box(c, r.speakers[i], fillP(col));
      const std::string n = std::to_string(i + 1);
      const SkPoint q = at(r.speakers[i].at);
      textAt(c, x, n, q.x() - textW(x, n, 11) / 2, q.y() + 4, 11, t.onAccent);
      if (mine) c->drawCircle(q, 19, stroke(t.accent, 1.4f));
    }
    if (some) {
      const place::Speaker& q = r.speakers[(size_t)chosen];
      const SkPoint h = handle(chosen), p = at(q.at);
      if (q.kind != "sub") { c->drawLine(p.x(), p.y(), h.x(), h.y(), stroke(withAlpha(t.accent, 0.6f), 1.2f)); c->drawCircle(h, 5, fillP(t.accent)); }
      // how far: to the nearer side wall, to the front wall, to you
      const bool left = q.at.x < r.w / 2;
      const SkColor line = withAlpha(t.lab, pulling ? 0.9f : 0.45f), ink = pulling ? t.ink : t.lab;
      const float wall = left ? a.x() : b.x(), out = left ? p.x() - 20 : p.x() + 20;
      if (std::fabs(out - wall) > 2 && (out > wall) == left) c->drawLine(wall, p.y(), out, p.y(), dashed(line, 1));
      const std::string side = metres(left ? q.at.x : r.w - q.at.x), up = metres(q.at.y), you = metres(place::apart(q.at, r.seat));
      textAt(c, x, side, left ? std::max(bounds().left() + 3, wall - textW(x, side, 11) - 5) : std::min(bounds().right() - textW(x, side, 11) - 3, wall + 5), p.y() + 4, 11, ink);
      if (p.y() - 20 > a.y()) c->drawLine(p.x(), a.y(), p.x(), p.y() - 20, dashed(line, 1));
      textAt(c, x, up, p.x() - textW(x, up, 11) / 2, a.y() - 8 - (std::fabs(p.x() - bounds().centerX()) < 60 ? 11 : 0), 11, ink);
      const SkPoint mid{(p.x() + seat.x()) / 2, (p.y() + seat.y()) / 2};
      if (SkPoint::Distance(p, seat) > 70) { c->drawLine(p.x(), p.y(), seat.x(), seat.y(), dashed(withAlpha(line, pulling ? 0.5f : 0.25f), 1)); textAt(c, x, you, mid.x() + 7, mid.y() + 4, 11, ink); }
    }
    if (r.speakers.empty()) {
      const std::string w = "Add your speakers, then drag them to where they stand";
      textAt(c, x, w, bounds().centerX() - textW(x, w, 12.5f) / 2, bounds().centerY(), 12.5f, t.lab);
    }
  }

 private:
  enum What { None, Speaker, Seat, Turn };
  static bool nearby(const place::Spot& p, const place::Spot& q, bool wanted) { return wanted && place::apart(p, q) < 0.05; }
  What what(SkPoint p, int* who = nullptr) const {
    const auto& r = fS.setup().room;
    if (chosen >= 0 && chosen < (int)r.speakers.size() && r.speakers[(size_t)chosen].kind != "sub" && SkPoint::Distance(p, handle(chosen)) < 11) return Turn;
    int best = -1;
    float d = 20;
    for (int i = 0; i < (int)r.speakers.size(); ++i) { const float q = SkPoint::Distance(p, at(r.speakers[(size_t)i].at)) - (i == chosen ? 4 : 0); if (q < d) d = q, best = i; }
    if (best >= 0) { if (who) *who = best; return Speaker; }
    return SkPoint::Distance(p, at(r.seat)) < 20 ? Seat : None;
  }
  void box(SkCanvas* c, const place::Speaker& s, const SkPaint& p) const {
    const SkPoint q = at(s.at);
    c->save();
    c->translate(q.x(), q.y());
    c->rotate(-(float)s.turn);
    SkPathBuilder w;
    if (s.kind == "sub") w.addRect(SkRect::MakeLTRB(-13, -13, 13, 13));
    else if (s.kind == "panel" || s.kind == "ribbon") w.addRect(SkRect::MakeLTRB(-16, -7, 16, 7));
    else { w.moveTo(-9, -11); w.lineTo(9, -11); w.lineTo(13, 11); w.lineTo(-13, 11); w.close(); }
    c->drawPath(w.detach(), p);
    c->restore();
  }
  void arrow(SkCanvas* c, SkPoint p, SkPoint q, const SkPaint& ink) const {
    const float a = std::atan2(q.y() - p.y(), q.x() - p.x());
    c->drawLine(p, q, ink);
    for (float s : {-0.5f, 0.5f}) c->drawLine(q.x(), q.y(), q.x() - 7 * std::cos(a + s), q.y() - 7 * std::sin(a + s), ink);
  }
  void ghosts(SkCanvas* c, const ui::Theme& t, const place::Room& r, const place::Room& to, const place::Move& m) const {
    for (size_t i = 0; i < r.speakers.size(); ++i) {
      if (place::apart(r.speakers[i].at, to.speakers[i].at) < 0.01 && r.speakers[i].turn == to.speakers[i].turn) continue;
      box(c, to.speakers[i], dashed(t.ok, 1.4f));
      if (m.what != place::Move::Turn) arrow(c, at(r.speakers[i].at), at(to.speakers[i].at), stroke(t.ok, 1.8f));
    }
    if (m.what == place::Move::Seat) { c->drawCircle(at(to.seat), 11, dashed(t.ok, 1.4f)); arrow(c, at(r.seat), at(to.seat), stroke(t.ok, 1.8f)); }
  }
  SpeakerSet& fS;
  What fDrag = None;
  bool fMoved = false;
  SkPoint fFrom{0, 0};
  SkVector fOff{0, 0};
  place::Room fWas, fGhost;  // before the hand took something: what was advised stays in sight
  place::Move fGhostMove;
};

// every speaker: its number, its name, what it plays, its output
class ListView : public ui::View {
 public:
  explicit ListView(SpeakerSet& s) : fS(s) { height(kRow); }
  std::string describe() const override { return "speaker list"; }
  std::function<void(int)> onPick;
  int chosen = 0;
  void sync(int now) {
    chosen = now;
    const int n = (int)fS.setup().speakers.size();
    fTwo = n > 6;
    const float h = kRow * (float)std::max(1, fTwo ? (n + 1) / 2 : n);
    if (h != fH) { fH = h; height(h); relayout(); }
    invalidate();
  }
  SkRect cell(int i) const {
    const int rows = fTwo ? ((int)fS.setup().speakers.size() + 1) / 2 : 99;
    const float w = fTwo ? bounds().width() / 2 : bounds().width();
    return SkRect::MakeXYWH(bounds().left() + (float)(i / rows) * w, bounds().top() + kRow * (float)(i % rows), w, kRow);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down || e.button != 0) return false;
    for (int i = 0; i < (int)fS.setup().speakers.size(); ++i) if (cell(i).contains(p.x(), p.y())) { if (onPick) onPick(i); return true; }
    return false;
  }
  std::string hintAt(SkPoint p) const override {
    const auto& v = fS.setup().speakers;
    for (size_t i = 0; i < v.size(); ++i) if (cell((int)i).contains(p.x(), p.y())) return fS.on() && !fS.error(v[i].id).empty() ? "Silent: " + fS.error(v[i].id) : fS.clash((int)i) ? "Another speaker has the same output" : fS.outputName((int)i);
    return {};
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const auto& v = fS.setup().speakers;
    if (v.empty()) textAt(c, x, "No speakers yet", bounds().left() + 8, bounds().top() + 16, 12.5f, x.th.mut);
    for (size_t i = 0; i < v.size(); ++i) {
      const SkRect b = cell((int)i);
      const float r = ui::ctlCorner(3);
      if ((int)i == chosen) c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(withAlpha(x.th.accent, 0.18f)));
      const bool bad = fS.clash((int)i) || (fS.on() && !fS.error(v[i].id).empty());
      textAt(c, x, std::to_string(i + 1), b.left() + 8, b.top() + 16, 12, x.th.lab);
      c->save();
      c->clipRect(SkRect::MakeLTRB(b.left(), b.top(), b.right() - 4, b.bottom()));
      textAt(c, x, fS.title((int)i), b.left() + 28, b.top() + 16, 12.5f, bad ? x.th.warn : x.th.ink);
      c->restore();
      if (!fTwo) {
        const std::string o = fS.outputName((int)i);
        const float w = textW(x, o, 11);
        if (textW(x, fS.title((int)i), 12.5f) + w + 48 < b.width()) textAt(c, x, o, b.right() - 8 - w, b.top() + 16, 11, x.th.lab);
      }
    }
  }

 private:
  static constexpr float kRow = 23;
  SpeakerSet& fS;
  float fH = kRow;
  bool fTwo = false;
};

// what the chosen speaker's own curve takes away, 20 Hz to 20 kHz
class CutView : public ui::View {
 public:
  explicit CutView(SpeakerSet& s) : fS(s) { height(64); }
  std::string describe() const override { return "curve of this speaker"; }
  int chosen = 0;
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Theme& t = x.th;
    const SkRect b = bounds();
    const float r = ui::ctlCorner(3);
    c->drawRRect(SkRRect::MakeRectXY(b, r, r), fillP(t.display));
    if (chosen >= (int)fS.setup().speakers.size()) return;
    const SpeakerSetup::One& o = fS.setup().speakers[(size_t)chosen];
    if (o.cuts.empty()) {
      const std::string w = o.curved ? "Measured: nothing to take away here" : "Its own curve comes here once it is measured";
      textAt(c, x, w, b.centerX() - textW(x, w, 11) / 2, b.centerY() + 4, 11, t.mut);
      return;
    }
    const auto X = [&](double hz) { return b.left() + b.width() * (float)(std::log10(hz / 20) / 3); };
    const auto Y = [&](double db) { return b.top() + 12 - (float)db * 6; };
    for (int hz : {100, 1000, 10000}) {
      c->drawRect(SkRect::MakeXYWH(std::round(X(hz)), b.top(), 1, b.height()), fillP(withAlpha(t.ink, 0.07f)));
      textAt(c, x, hz == 100 ? "100" : hz == 1000 ? "1k" : "10k", X(hz) + 4, b.bottom() - 4, 10, t.mut);
    }
    for (int db : {0, -3, -6}) c->drawRect(SkRect::MakeXYWH(b.left(), std::round(Y(db)), b.width(), 1), fillP(withAlpha(t.ink, db ? 0.07f : 0.2f)));
    textAt(c, x, "-3 dB", b.right() - 34, Y(-3) + 4, 10, t.mut);
    SkPathBuilder w;
    for (int i = 0; i <= 200; ++i) {
      const double hz = 20 * std::pow(10, 3 * i / 200.0);
      double db = 0;
      for (const auto& q : o.cuts) db += al::room::bellDb({q[0], q[1], q[2]}, hz);
      if (i) w.lineTo(X(hz), Y(db)); else w.moveTo(X(hz), Y(db));
    }
    const bool heard = fS.on() && fS.setup().curves && fS.curvesWhy().empty();
    c->drawPath(w.detach(), heard ? stroke(t.accent, 2) : dashed(t.accent, 1.4f));
  }

 private:
  SpeakerSet& fS;
};

class SpeakerSheet : public rest::Sheet {
 public:
  explicit SpeakerSheet(AppCore& a) : Sheet("Speakers", kW), fA(a), fS(a.speakers()) {
    using Face = ui::FaceButton;
    body->gap(10);
    note->setHidden(true);
    const auto row = [](ui::View* in) { ui::View* v = in->add<ui::View>(); v->row().alignItems(1).gap(8); return v; };
    const auto number = [](ui::View* in, const char* name, const char* tip, double lo, double hi, const char* unit, int places, double step, float w, std::function<void(double)> f) {
      in->add<ui::Label>(name, 2, ui::Label::Lab)->oneLine();
      auto* n = in->add<ui::NumberField>(lo, lo, hi, unit, places);
      n->width(w);
      n->step = step;
      n->tip = tip;
      n->onChange = std::move(f);
      return n;
    };
    const auto room = [this](double place::Room::*m) { return [this, m](double v) { fS.edit([&](SpeakerSetup& s) { s.room.*m = v; }); }; };
    ui::View* top = row(body);
    fName = drop(top, "Your setups", [this] { setups(); });
    fWide = number(top, "Width", "Left wall to right wall", 1.5, 60, "m", 2, 0.05, 78, room(&place::Room::w));
    fDeep = number(top, "Depth", "Front wall to back wall", 1.5, 60, "m", 2, 0.05, 78, room(&place::Room::d));
    fHigh = number(top, "Height", "Floor to ceiling", 1.8, 30, "m", 2, 0.05, 78, room(&place::Room::h));
    fWideA = number(top, "Audience", "How wide your audience stands, around the seat. 0 = you alone", 0, 59, "m", 1, 0.5, 66, room(&place::Room::wide));
    fDeepA = number(top, "x", "First row to last row", 0, 59, "m", 1, 0.5, 66, room(&place::Room::deep));
    fSits = top->add<Face>(Face::Tick, "", "Seat stays", [this] { fS.edit([](SpeakerSetup& s) { s.room.seatStays = !s.room.seatStays; }); });
    fSits->tip = "Never suggests to move your seat";
    top->add<ui::View>()->grow();
    fOn = top->add<Face>(Face::Switch, "", "Use these speakers", [this] { fS.setOn(!fS.on()); });
    fOn->tip = "Every speaker gets its own share of song on its own output";

    ui::View* page = body->add<ui::View>();
    page->row().gap(14);
    ui::View* left = page->add<ui::View>();
    left->grow(1).shrink(1);
    fMap = left->add<MapView>(fS);
    fMap->onChoose = [this] { sync(); };
    ui::View* right = page->add<ui::View>();
    right->width(392).gap(9);
    ui::View* add = row(right);
    fAdd = drop(add, "Add speakers", [this] { adds(); });
    fAdd->setText("Add");
    add->add<ui::View>()->grow();
    fFind = add->add<Face>(Face::Key, "", "Which one?", [this] { fS.find(fNow); });
    fFind->tip = "Soft noise from this speaker alone, for 3 seconds";
    fGone = add->add<Face>(Face::Key, "", "Remove", [this] { fS.removeSpeaker(fNow); });
    fList = right->add<ListView>(fS);
    fList->onPick = [this](int i) { fNow = fMap->chosen = i; sync(); };
    fOne = right->add<ui::View>();
    fOne->gap(9);
    ui::View* l = row(fOne);
    fTitle = l->add<Face>(Face::Key, "", "Name", [this] { ui::askText(fA.ui(), "Name or model", fS.setup().speakers[(size_t)fNow].name, [this, i = fNow](const std::string& n) { change(i, [&](SpeakerSetup::One& o, place::Speaker&) { o.name = n; }); }); });
    fKind = drop(l, "What kind of speaker", [this] { kinds(); });
    fJob = drop(l, "What it plays", [this] { jobs(); });
    l = row(fOne);
    fOut = drop(l, "Its output", [this] { outputs(); });
    fStays = l->add<Face>(Face::Tick, "", "Stays put", [this] { change(fNow, [](SpeakerSetup::One&, place::Speaker& p) { p.stays = !p.stays; }); });
    fStays->tip = "Never suggests to move this one";
    const auto one = [this](double SpeakerSetup::One::*m) { return [this, m](double v) { change(fNow, [&](SpeakerSetup::One& o, place::Speaker&) { o.*m = v; }); }; };
    l = row(fOne);
    fWatts = number(l, "Speaker", "How much power it takes. 0 = not known", 0, 20000, "W", 0, 5, 82, one(&SpeakerSetup::One::watts));
    fAmp = number(l, "Amplifier", "How much power drives it. 0 = not known", 0, 20000, "W", 0, 5, 82, one(&SpeakerSetup::One::amp));
    l = row(fOne);
    fSens = number(l, "Sensitivity", "Loudness at 1 W and 1 m, from its data sheet. 0 = not known", 0, 130, "dB", 0, 1, 72, one(&SpeakerSetup::One::sens));
    fUp = number(l, "Height", "Floor to its tweeter", 0, 30, "m", 2, 0.05, 72, [this](double v) { change(fNow, [&](SpeakerSetup::One&, place::Speaker& p) { p.at.z = v; }); });
    fTurn = number(l, "Turn", "0 = straight into room, above 0 = to the right", -180, 180, "°", 0, 1, 66, [this](double v) { change(fNow, [&](SpeakerSetup::One&, place::Speaker& p) { p.turn = v; }); });
    l = row(fOne);
    fFrom = number(l, "From", "Its output gets nothing lower. 0 = no end. A tweeter never gets less than 1000 Hz: keep its protection capacitor, too", 0, 12000, "Hz", 0, 10, 82, one(&SpeakerSetup::One::from));
    fUpto = number(l, "Up to", "Its output gets nothing higher. 0 = no end", 0, 20000, "Hz", 0, 10, 82, one(&SpeakerSetup::One::upto));
    fTrim = number(l, "Level", "Against the others. Line them up sets it", -40, 0, "dB", 1, 0.5, 72, one(&SpeakerSetup::One::trim));
    fLoud = fOne->add<ui::Label>("", 1, ui::Label::Mut);
    fLoud->lines(3);
    fCut = fOne->add<CutView>(fS);

    ui::View* best = row(body);
    best->height(40);
    ui::View* words = best->add<ui::View>();
    words->grow().shrink(1).gap(3);
    fMove = words->add<ui::Label>("", 3, ui::Label::Ink, 500);
    fMove->oneLine();
    fWhy = words->add<ui::Label>("", 1, ui::Label::Mut);
    fWhy->oneLine();
    fUndo = best->add<Face>(Face::Key, "", "Undo move", [this] { fS.undo(); });
    fOther = best->add<Face>(Face::Key, "", "Another idea", [this] { fS.refuse(); });
    fDone = best->add<Face>(Face::Main, "", "I moved it", [this] { fS.accept(); });
    ui::View* end = row(body);
    fLevel = number(end, "Level limit", "No speaker ever gets more than this", -40, 0, "dB", 0, 1, 74, [this](double v) { fS.edit([&](SpeakerSetup& s) { s.level = v; }); });
    fLine = end->add<Face>(Face::Key, "", "Line them up", [this] { fS.lineUp(); });
    fLine->tip = "A short sweep from each speaker in turn. Put microphone where you sit";
    fMeasure = end->add<Face>(Face::Key, "", "Measure curves", [this] { fS.measure(); });
    fMeasure->tip = "A quiet sweep from each speaker alone, then a curve of its own. Only takes away, 3 dB at most";
    fCurves = end->add<Face>(Face::Switch, "", "Curves", [this] { fS.edit([](SpeakerSetup& s) { s.curves = !s.curves; }); });
    fCurves->tip = "With and without each speaker's own curve";
    fStop = end->add<Face>(Face::Key, "stop", "Stop", [this] { fS.stop(); });
    fSay = end->add<ui::Label>("", 1, ui::Label::Lab);
    fSay->lines(3).grow().shrink(1);
    fS.onChanged = [this] { sync(); };
    sync();
    fS.ask();
  }
  ~SpeakerSheet() override { if (SpeakerSet* s = fA.speakersIf()) { s->onChanged = nullptr; s->stop(); } }
  void look() { fS.ask(); wakeAt(fA.ui().now() + 1); }
  void wake(double) override { look(); }
  void sync() {
    const SpeakerSetup& s = fS.setup();
    const place::Room& r = s.room;
    const int n = (int)s.speakers.size();
    const bool busy = fS.busy();
    if (n > fCount && fCount >= 0) fMap->chosen = fCount;  // the one that was just added
    fCount = n;
    fNow = fMap->chosen = std::clamp(fMap->chosen, 0, std::max(0, n - 1));
    const auto put = [](ui::NumberField* f, double v, double nearest) { if (!f->editing() && std::fabs(f->value() - v) > nearest) f->setValue(v); };
    fName->setText(cut(s.name));
    put(fWide, r.w, 0.004); put(fDeep, r.d, 0.004); put(fHigh, r.h, 0.004); put(fWideA, r.wide, 0.04); put(fDeepA, r.deep, 0.04); put(fLevel, s.level, 0.04);
    fSits->setOn(r.seatStays);
    fOn->setOn(fS.on());
    fOn->setEnabled(n > 0 && !busy);
    fList->sync(fNow);
    fOne->setHidden(!n);
    fFind->setHidden(!n);
    fFind->setEnabled(fS.on() && !busy);
    fGone->setHidden(!n);
    for (ui::FaceButton* b : {fAdd, fGone, fName, fTitle, fKind, fJob, fOut, fStays, fSits}) b->setEnabled(!busy);
    fAdd->setEnabled(!busy && n < SpeakerSet::kMost);
    for (ui::NumberField* f : {fWide, fDeep, fHigh, fWideA, fDeepA, fLevel, fWatts, fAmp, fSens, fUp, fTurn, fFrom, fUpto, fTrim}) f->setEnabled(!busy);
    if (n) {
      const SpeakerSetup::One& o = s.speakers[(size_t)fNow];
      const place::Speaker& p = r.speakers[(size_t)fNow];
      fTitle->setText(o.name.empty() ? "Name…" : cut(o.name));
      fKind->setText(place::kind(p.kind).name);
      fJob->setText(SpeakerSet::jobName(p.job));
      fOut->setText(cut(fS.outputName(fNow), 34));
      fStays->setOn(p.stays);
      put(fWatts, o.watts, 0.4); put(fAmp, o.amp, 0.4); put(fSens, o.sens, 0.4); put(fUp, p.at.z, 0.004); put(fTurn, p.turn, 0.4); put(fFrom, o.from, 0.4); put(fUpto, o.upto, 0.4); put(fTrim, o.trim, 0.04);
      const double top = fS.loudest(fNow);
      const bool crowd = r.wide > 0 || r.deep > 0;
      std::string w = top > 0 ? say(crowd ? "Up to about %.0f dB for who stands nearest, worked out from these numbers" : "Up to about %.0f dB at your seat, worked out from these numbers", top) : "With watts and sensitivity: how loud it can get at your seat";
      if (o.later > 0 || o.trim < 0) w += say("\nLined up: %.1f ms later", o.later) + say(", %.1f dB", o.trim);
      if (const std::string t = fS.sentTo(fNow); !t.empty()) w += "\nAlone here: " + t;
      set(fLoud, w);
    }
    const place::Move m = fS.advice();
    set(fMove, !n ? "" : m ? fS.advised() : "No better place found within 60 cm");
    set(fWhy, !n ? "" : m.what == place::Move::Turn ? "Its highs go past you now. From your map, not measured" : m ? say(r.wide > 0 || r.deep > 0 ? "Bass for your audience: %.1f dB uneven now, " : "Bass at your seat: %.1f dB uneven now, ", m.before) + say("about %.1f dB then. Estimated from your map, not measured", m.after) : "Estimated from your map. Measure with Room Correction to be sure");
    fUndo->setHidden(!fS.canUndo());
    fOther->setHidden(!m);
    fDone->setHidden(!m);
    for (ui::FaceButton* b : {fUndo, fOther, fDone}) b->setEnabled(!busy);
    fLine->setHidden(busy || n < 2);
    fLine->setEnabled(fS.on());
    fStop->setHidden(!busy);
    fMeasure->setHidden(busy || !n);
    fMeasure->setEnabled(fS.on());
    fCurves->setHidden(busy || !fS.curved());
    fCurves->setOn(s.curves);
    fCut->chosen = fNow;
    fCut->invalidate();
    std::string w = busy ? "Quiet, please" : !fS.why().empty() ? fS.why() : fS.note();
    const auto notes = fS.notes();
    if (!busy) for (size_t i = 0, lines = w.empty() ? 0 : 1; i < notes.size() && lines < 3; ++i, ++lines) w += (w.empty() ? "" : "\n") + notes[i];
    set(fSay, w);
    fMap->invalidate();
    body->relayout();
  }

 private:
  static void set(ui::Label* l, const std::string& s) { if (l->text() != s) l->setText(s); }
  static std::string cut(const std::string& s, size_t most = 20) { return s.size() > most ? utf8::cut(s, most - 2) + "…" : s; }
  ui::FaceButton* drop(ui::View* in, const char* tip, std::function<void()> f) {
    auto* b = in->add<ui::FaceButton>(ui::FaceButton::Drop, "", "-", std::move(f));
    b->tip = tip;
    return b;
  }
  void change(int i, const std::function<void(SpeakerSetup::One&, place::Speaker&)>& f) {
    fS.edit([&](SpeakerSetup& s) { if (i >= 0 && i < (int)s.speakers.size()) f(s.speakers[(size_t)i], s.room.speakers[(size_t)i]); });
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
  void adds() {
    std::vector<ui::MenuItem> v;
    v.push_back({"Left and Right Pair", [this] { fS.addPair(); }});
    v.push_back({"Pair Behind You", [this] { fS.addOne(place::BackLeft); fS.addOne(place::BackRight); }});
    v.push_back({"Subwoofer", [this] { fS.addOne(place::Bass); }});
    v.push_back({"-"});
    for (place::Job j : {place::Left, place::Right, place::Both, place::BackLeft, place::BackRight, place::Alone}) v.push_back({"One: " + SpeakerSet::jobName(j), [this, j] { fS.addOne(j); }});
    menu(fAdd, std::move(v));
  }
  void kinds() {
    std::vector<ui::MenuItem> v;
    const int i = fNow;
    for (const place::Kind& k : place::kinds()) v.push_back(item(k.name, fS.setup().room.speakers[(size_t)i].kind == k.id, [this, i, id = std::string(k.id)] { change(i, [&](SpeakerSetup::One&, place::Speaker& p) { p.kind = id; }); }));
    menu(fKind, std::move(v));
  }
  void jobs() {
    std::vector<ui::MenuItem> v;
    const int i = fNow;
    for (int j = 0; j < 7; ++j) v.push_back(item(SpeakerSet::jobName((place::Job)j), fS.setup().room.speakers[(size_t)i].job == j, [this, i, j] { change(i, [&](SpeakerSetup::One&, place::Speaker& p) { p.job = (place::Job)j; }); }));
    menu(fJob, std::move(v));
  }
  void outputs() {
    std::vector<ui::MenuItem> v;
    const int i = fNow;
    const SpeakerSetup::One& o = fS.setup().speakers[(size_t)i];
    std::string card = "-";
    for (const SpeakerSet::Output& q : fS.outputs()) {
      if (q.card != card) { ui::MenuItem h{q.name}; h.head = true; v.push_back(std::move(h)); card = q.card; }
      v.push_back(item("Output " + std::to_string(q.out + 1), q.card == o.card && q.out == o.out, [this, i, q] { change(i, [&](SpeakerSetup::One& k, place::Speaker&) { k.card = q.card; k.out = q.out; }); }));
    }
    menu(fOut, std::move(v));
  }
  void setups() {
    std::vector<ui::MenuItem> v;
    for (int i = 0; i < (int)fS.setups().size(); ++i) v.push_back(item(fS.setups()[(size_t)i].name, i == fS.now(), [this, i] { fS.pick(i); }));
    v.push_back({"-"});
    v.push_back({"New Setup", [this] { fS.addSetup(); }});
    v.push_back({"Rename…", [this] { ui::askText(fA.ui(), "Rename setup", fS.setup().name, [this](const std::string& n) { fS.rename(n); }); }});
    ui::MenuItem d{"Delete This Setup", [this] {
      SpeakerSet* s = &fS;
      ui::openDialog(fA.ui(), "Delete “" + s->setup().name + "”?", "Its speakers and their places go with it.", {"Cancel", "Delete"}, [s](int i) { if (i == 1) s->remove(); });
    }};
    d.danger = true;
    v.push_back(std::move(d));
    menu(fName, std::move(v));
  }
  AppCore& fA;
  SpeakerSet& fS;
  MapView* fMap = nullptr;
  ListView* fList = nullptr;
  CutView* fCut = nullptr;
  ui::View* fOne = nullptr;
  ui::FaceButton *fName = nullptr, *fSits = nullptr, *fOn = nullptr, *fAdd = nullptr, *fFind = nullptr, *fGone = nullptr, *fTitle = nullptr, *fKind = nullptr, *fJob = nullptr, *fOut = nullptr, *fStays = nullptr,
      *fUndo = nullptr, *fOther = nullptr, *fDone = nullptr, *fLine = nullptr, *fStop = nullptr, *fMeasure = nullptr, *fCurves = nullptr;
  ui::NumberField *fWide = nullptr, *fDeep = nullptr, *fHigh = nullptr, *fLevel = nullptr, *fWatts = nullptr, *fAmp = nullptr, *fSens = nullptr, *fUp = nullptr, *fTurn = nullptr, *fFrom = nullptr, *fUpto = nullptr, *fTrim = nullptr, *fWideA = nullptr, *fDeepA = nullptr;
  ui::Label *fLoud = nullptr, *fMove = nullptr, *fWhy = nullptr, *fSay = nullptr;
  int fNow = 0, fCount = -1;
};
}  // namespace

void openSpeakersWindow(AppCore& app) {
  if (rest::Sheet* s = rest::findSheet("speakers")) { s->close(); return; }
  if (app.sound()) app.sound()->findDevices(false, [] { if (rest::Sheet* s = rest::findSheet("speakers")) static_cast<SpeakerSheet*>(s)->sync(); });
  auto* s = static_cast<SpeakerSheet*>(rest::openSheet(app, "speakers", std::make_unique<SpeakerSheet>(app)));
  app.ui().placeLayer(s, {std::max(8.f, (app.ui().size().width() - kW) / 2), 96});
  s->look();
}
}  // namespace fn
