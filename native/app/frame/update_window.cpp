// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the one update window (Ilja, 28 Dec 2026): it keeps its size and place while the steps come and go in it: a new
// version found, downloaded, installed, and after the restart what is new in it. Help > What Is New is the same window.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

#include "arrange/fortuan_logo.h"
#include "core/ui/anim.h"
#include "core/ui/flat.h"
#include "core/ui/live_sign.h"
#include "core/ui/materials.h"
#include "core/ui/win_tab.h"
#include "frame/changes.h"
#include "frame/store.h"
#include "frame/updater.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkGradientShader.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;

static const char* const kDownloadPage = "https://github.com/Fortuan421/Fortuan/releases/latest";

// ---- window

namespace {
// a line of the notes without its end, cut between words
std::string shortLine(const std::string& l, size_t n = 90) {
  if (l.size() <= n) return l;
  size_t k = l.rfind(' ', n);
  if (k == std::string::npos) for (k = n; k > 0 && ((unsigned char)l[k] & 0xC0) == 0x80;) --k;
  return l.substr(0, k) + "…";
}

// "v1.829 The devices panel…" without its number
std::string bareLine(const std::string& l) {
  const size_t k = l.find(' ');
  return l.size() > 1 && l[0] == 'v' && l[1] >= '0' && l[1] <= '9' && k != std::string::npos ? l.substr(k + 1) : l;
}

// a note as a short point: its first sentence, or as many whole parts of it as fit
std::string pointOf(const std::string& l, size_t n = 76) {
  std::string t = bareLine(l);
  size_t end = std::string::npos;
  for (const char* stop : {". ", ": ", "; "}) end = std::min(end, t.find(stop));
  if (end != std::string::npos) t.resize(end);
  while (!t.empty() && t.back() == '.') t.pop_back();
  if (t.size() <= n) return t;
  const size_t k = t.rfind(", ", n);
  return k != std::string::npos && k > 24 ? t.substr(0, k) : shortLine(t, n);
}

// "2026-12-22" as "22 Dec 2026"
std::string dayText(const std::string& d) {
  static const char* const mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int y = 0, m = 0, n = 0;
  if (std::sscanf(d.c_str(), "%4d-%2d-%2d", &y, &m, &n) != 3 || m < 1 || m > 12) return "";
  return std::to_string(n) + " " + mon[m - 1] + " " + std::to_string(y);
}

std::string megabytes(double b) { return std::to_string((long long)(b / 1e6 + 0.5)) + " MB"; }

// "Today 14:05", "Yesterday 09:10", "20 Dec 2026"
std::string checkedText(double t) {
  if (t <= 0) return "Never";
  auto day = [](std::time_t s) { std::tm m = *std::localtime(&s); return m; };
  const std::time_t now = std::time(nullptr);
  const std::tm a = day((std::time_t)t), b = day(now), y = day(now - 86400);
  auto same = [](const std::tm& p, const std::tm& q) { return p.tm_year == q.tm_year && p.tm_yday == q.tm_yday; };
  char s[40];
  if (same(a, b) || same(a, y)) std::snprintf(s, sizeof s, "%s %02d:%02d", same(a, b) ? "Today" : "Yesterday", a.tm_hour, a.tm_min);
  else {
    std::snprintf(s, sizeof s, "%04d-%02d-%02d", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday);
    return dayText(s);
  }
  return s;
}

// The way of an update in four pictures on one line: found, download, install, what's new. The line fills with the download.
class StepStrip : public View {
 public:
  StepStrip() {
    row();
    height(48).shrink(0);
    for (const char* n : {"Found", "Download", "Install", "What's new"}) {
      View* col = add<View>();
      col->grow().shrink(1).alignItems(1).justify(2);
      col->width(0);
      fNames.push_back(col->add<Label>(n, 1, Label::Dis, 500));
      fNames.back()->oneLine();
    }
  }
  // at = the step it is in (all before it are done), share = how far the line is on its way to the next one
  void set(int at, float share, bool failed = false) {
    share = std::round(std::clamp(share, 0.f, 1.f) * 100) / 100;
    if (at == fAt && share == fShare && failed == fFailed) return;
    if (at != fAt)
      for (int i = 0; i < 4; ++i) {
        fNames[i]->setRole(i < at ? Label::Lab : i == at ? Label::Ink : Label::Dis);
        fNames[i]->setWeight(i == at ? 600 : 500);
      }
    fAt = at; fShare = share; fFailed = failed;
    invalidate();
  }
  int at() const { return fAt; }
  float share() const { return fShare; }
  std::string describe() const override { return "update steps"; }
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float w = bounds().width() / 4, y = 15, r = 13;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStrokeCap(SkPaint::kRound_Cap);
    p.setStrokeJoin(SkPaint::kRound_Join);
    for (int i = 0; i < 3; ++i) {
      const float x0 = w * (i + 0.5f) + r + 6, x1 = w * (i + 1.5f) - r - 6;
      p.setStrokeWidth(3);
      p.setColor(x.th.line);
      c->drawLine(x0, y, x1, y, p);
      const float k = i < fAt ? 1 : i == fAt ? fShare : 0;
      if (k <= 0) continue;
      p.setColor(x.th.accent);
      c->drawLine(x0, y, x0 + (x1 - x0) * k, y, p);
    }
    for (int i = 0; i < 4; ++i) {
      const float X = w * (i + 0.5f);
      const bool now = i == fAt, done = i < fAt;
      const SkColor tint = now && fFailed ? x.th.warn : x.th.accent;
      p.setStyle(SkPaint::kFill_Style);
      p.setColor(now ? (fFailed ? x.th.warn : x.th.accentFill) : x.th.display);
      c->drawCircle(X, y, r, p);
      p.setStyle(SkPaint::kStroke_Style);
      p.setStrokeWidth(1.4f);
      p.setColor(now || done ? tint : x.th.line);
      c->drawCircle(X, y, r - 0.7f, p);
      p.setStrokeWidth(1.8f);
      p.setColor(now ? x.th.onAccent : done ? x.th.accent : x.th.dis);
      SkPathBuilder b;
      if (i == 0) {  // a looking glass
        c->drawCircle(X - 1.2f, y - 1.2f, 4, p);
        b.moveTo(X + 1.9f, y + 1.9f).lineTo(X + 5, y + 5);
      } else if (i == 1) {  // an arrow into a tray
        b.moveTo(X, y - 6).lineTo(X, y + 1.5f).moveTo(X - 3.2f, y - 1.6f).lineTo(X, y + 1.6f).lineTo(X + 3.2f, y - 1.6f);
        b.moveTo(X - 5.5f, y + 2.5f).lineTo(X - 5.5f, y + 5.5f).lineTo(X + 5.5f, y + 5.5f).lineTo(X + 5.5f, y + 2.5f);
      } else if (i == 2) {  // one takes the other's place
        b.moveTo(X - 5, y - 2.8f).lineTo(X + 5, y - 2.8f).moveTo(X + 2.4f, y - 5.4f).lineTo(X + 5, y - 2.8f).lineTo(X + 2.4f, y - 0.2f);
        b.moveTo(X + 5, y + 2.8f).lineTo(X - 5, y + 2.8f).moveTo(X - 2.4f, y + 0.2f).lineTo(X - 5, y + 2.8f).lineTo(X - 2.4f, y + 5.4f);
      } else {  // a star of light
        b.moveTo(X, y - 6.5f).lineTo(X + 1.7f, y - 1.7f).lineTo(X + 6.5f, y).lineTo(X + 1.7f, y + 1.7f).lineTo(X, y + 6.5f).lineTo(X - 1.7f, y + 1.7f)
            .lineTo(X - 6.5f, y).lineTo(X - 1.7f, y - 1.7f).close();
      }
      c->drawPath(b.detach(), p);
      p.setStyle(SkPaint::kStroke_Style);
    }
  }

 private:
  std::vector<Label*> fNames;
  int fAt = -2;
  float fShare = 0;
  bool fFailed = false;
};

// The logo as Ilja wants it here (28 Dec 2026): the pill and its gold line. It stands still; while something is being
// downloaded or installed it morphs into the version he kept for later, with even gold waves that run, and then back.
class LogoView : public View {
 public:
  LogoView() { width(84).height(50); shrink(0); }
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return fWork ? "logo at work" : "logo"; }
  void work(bool on) {
    if (on == fWork) return;
    fWork = on;
    if (!fMoves) fPhase.rest();
    fRun.start(fRun.at(fNow), on ? 1.f : 0.f, -1, standing() ? 0 : 0.6);  // its first frame knows the time
    fMoves = true;
    animate();
  }
  void stilled() override { fMoves = false; fRun.jump(fWork ? 1.f : 0.f); }
  bool tick(double now) override {
    fNow = now;
    if (fRun.t0 < 0) fRun.t0 = now;
    if (fPhase.step(now) && !Tween::instant) invalidate();
    fMoves = fWork || fRun.running(now);
    if (!fMoves) { fRun.jump(0); invalidate(); }
    return fMoves;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    LogoLook k = logoLook(x.th.flat ? x.th.panel : x.th.panel2);
    const float t = fRun.t0 < 0 && fMoves ? fRun.from : std::clamp(fRun.at(fNow), 0.f, 1.f);
    k.other = t * t * (3 - 2 * t);
    k.otherWave = k.bar;
    k.phase = (float)std::remainder(fPhase.turned() * 3, 2 * 3.14159265358979);
    k.line = 38;
    drawFortuanLogo(c, bounds(), k);
  }

 private:
  bool fWork = false, fMoves = false;
  double fNow = 0;
  Tween fRun;
  SignRun fPhase;
};

// only writing in the accent, as on the About page
class LinkButton : public Button {
 public:
  LinkButton(std::string text, std::function<void()> click) : Button(std::move(text), std::move(click)) {
    glows = false;
    padding(3, 0);
    label()->colorFn = [this](const Theme& t) { return hovered() ? t.ink : t.accent; };
  }
  void paint(SkCanvas*, const Ctx&) override {}
  void hoverChanged() override { label()->refresh(); invalidate(); }
};

// the news: where lines go on beyond an edge they fade into the window instead of being cut through
class SoftScroll : public ScrollView {
 public:
  void paintOver(SkCanvas* c, const Ctx& x) override {
    const float h = bounds().height(), w = bounds().width() - 10, more = content()->frame().height() - h - offset();
    const SkColor body = winBody(x.th.panel2);
    auto soft = [&](float edge, float inner, float amount) {
      if (amount <= 0.5f) return;
      const float k = std::min(1.f, amount / 24);
      SkPaint p;
      if (SkColorGetA(body) == 0) {  // glass: a hair line says where the list goes on
        p.setColor(withAlpha(x.th.line, k));
        c->drawRect(SkRect::MakeXYWH(0, std::min(edge, edge + (inner > edge ? 0.f : -1.f)), w, 1), p);
        return;
      }
      const SkPoint ends[2] = {{0, edge}, {0, inner}};
      const SkColor cols[2] = {withAlpha(body, k), withAlpha(body, 0.f)};
      p.setShader(SkGradientShader::MakeLinear(ends, cols, nullptr, 2, SkTileMode::kClamp));
      c->drawRect(SkRect::MakeLTRB(0, std::min(edge, inner), w, std::max(edge, inner)), p);
    };
    std::vector<const View*> stuck;  // column names whose list goes on above the top edge
    stuckHeads(content(), stuck);
    float band = 0;
    for (const View* head : stuck) band = std::max(band, head->bounds().height());
    if (stuck.empty()) soft(0, 28, offset());
    else soft(band, band + 20, offset());
    soft(h, h - 28, more);
    const SkRect me = winRect();
    const float k = std::max(0.01f, winScale());
    for (const View* head : stuck) {
      const View* col = head->parent();
      const float left = (head->winRect().left() - me.left()) / k, wide = head->winRect().width() / k;
      // it leaves with the foot of its column
      const float top = std::min(0.f, (col->winRect().bottom() - me.top()) / k - head->bounds().height());
      SkPaint p;
      p.setColor(SkColorSetA(x.th.panel2, 255));
      c->drawRect(SkRect::MakeXYWH(left, top, wide, head->bounds().height()), p);
      for (auto& word : head->children()) {
        SkAutoCanvasRestore keep(c, true);
        c->translate(left + word->frame().x(), top + word->frame().y());
        word->paint(c, x);
      }
    }
    ScrollView::paintOver(c, x);
  }
  bool scroll(const ScrollEvent& e, SkPoint p) override {
    const bool used = ScrollView::scroll(e, p);
    if (used) invalidate();
    return used;
  }
  // Yoga gives a scrolling view no height of its own: it asks for its lines', and shrinks when the window is at its limit
  void laidOut() override {
    const float lines = YGNodeLayoutGetHeight(content()->node());
    if (lines == fAsked) return;
    fAsked = lines;
    YGNodeStyleSetFlexBasis(node(), lines);
    relayout();
  }

 private:
  float fAsked = -1;
  void stuckHeads(const View* v, std::vector<const View*>& out) const {
    for (auto& kid : v->children()) {
      if (kid->hidden()) continue;
      if (kid->describe() != "column head") { stuckHeads(kid.get(), out); continue; }
      const float top = winRect().top();
      if (kid->winRect().top() < top - 0.5f && v->winRect().bottom() > top + 1) out.push_back(kid.get());
    }
  }
};

// a line of the version menu: number, day, and the first thing that was new in it
class VersionRow : public View {
 public:
  VersionRow(const Manifest& m, std::function<void(int clicks)> click) : fClick(std::move(click)) {
    cursor = Cursor::Point;
    row().alignItems(1).gap(12).padding(0, 10);
    height(kHeight).shrink(0);
    fV = add<Label>(m.version, 3, Label::Ink, 600);
    fV->width(46).shrink(0);
    fV->oneLine();
    fD = add<Label>(dayText(m.date), 1, Label::Mut);
    fD->width(74).shrink(0);
    fD->oneLine();
    fW = add<Label>(pointOf(m.notes.substr(0, m.notes.find('\n'))), 2, Label::Lab);
    fW->grow().shrink(1);
    fW->width(0);
    fW->oneLine();
  }
  static constexpr float kHeight = 28;
  void setPicked(bool on) {
    if (on == fOn) return;
    fOn = on;
    fD->setRole(on ? Label::Ink : Label::Mut);  // grey is hard to read on the blue line
    fW->setRole(on ? Label::Ink : Label::Lab);
    invalidate();
  }
  bool picked() const { return fOn; }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (!fOn && !hovered()) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(fOn ? x.th.accentFill : ui::faceBody(withAlpha(x.th.accentFill, 0.4f)));
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ui::ctlCorner(x.th.radius), ui::ctlCorner(x.th.radius)), p);
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.kind == PointerEvent::Up && e.button == 0) { fClick(e.clicks); return true; }
    return e.kind == PointerEvent::Down;
  }
  std::string describe() const override { return "version " + fV->text(); }

 private:
  std::function<void(int)> fClick;
  Label *fV, *fD, *fW;
  bool fOn = false;
};

class UpdateView : public Box {
 public:
  enum Page { Now, Older, Changes, Updated };
  UpdateView(Updater& u, Page page, const std::string& since) : Box(Box::Panel2, 8, true), fU(u), fSince(since) {
    width(640).padding(18).gap(12);
    outset = 14;
    if (fU.windowHeight) fTall = fU.windowHeight();
    if (fTall <= 0) fTall = kTall;
    addFloatPill(this, "Updates", [this] { later(); });
    View* top = add<View>();
    top->row().gap(16).alignItems(1);
    top->height(66).shrink(0);
    fLogo = top->add<LogoView>();
    View* words = top->add<View>();
    words->grow().shrink(1).gap(5);
    words->width(0);
    fTitle = words->add<Label>("", 4, Label::Ink, 600);
    fBody = words->add<Label>("", 2, Label::Lab);
    fBody->lines(3);
    fSteps = add<StepStrip>();
    fHave = add<Label>("", 1, Label::Mut);
    fHave->oneLine().shrink(0);
    fNews = add<SoftScroll>();
    fNews->grow().shrink(1);  // as tall as its lines; the window's limit makes it scroll
    YGNodeStyleSetPadding(fNews->content()->node(), YGEdgeRight, 12);  // the scroll bar stands beside the rows
    fScroll = add<ScrollView>();
    fScroll->height(VersionRow::kHeight * 8);
    YGNodeStyleSetPadding(fScroll->content()->node(), YGEdgeRight, 12);
    fPicked = add<View>();
    fPicked->gap(5);
    fPicked->height(98);  // always the same, so the list stays under the pointer when another line is picked
    fPicked->grow();
    View* quiet = add<View>();
    quiet->row().justify(2).shrink(0);
    fAuto = quiet->add<QuietButton>("Turn on automatic updates", [this] { fU.setAutomatic(!fU.automatic()); fAutoSaid = true; refresh(); });
    fAuto->tip = "New versions install when you close Fortuan";
    View* hair = add<Box>(Box::Line);
    hair->height(1).shrink(0);
    View* row = add<View>();
    row->row().gap(16).alignItems(1).shrink(0);
    fBack = row->add<LinkButton>("‹ Back", [this] { turn(Front); });
    fAll = row->add<LinkButton>("All changes ›", [this] { turn(All); });
    fOlder = row->add<LinkButton>("Revert to older version…", [this] { showOlder(true); });
    row->add<View>()->grow();
    fCopy = row->add<Button>("Copy", [this] {
      std::string all;
      for (auto& n : fLines) all += n.version + "  " + n.text + "\n";
      window()->host().setClipboardText(all);
      window()->notify("Copied", 1);
    });
    fLater = row->add<Button>("Later", [this] { later(); });
    fGo = row->add<Button>("Update and restart", [this] { act(); });
    fGo->setOn(true);
    fU.view = this;
    fU.onChange = [this] { refresh(); };
    fU.measure();
    show(page);
  }
  ~UpdateView() override { if (fU.view == this) { fU.view = nullptr; fU.onChange = nullptr; } }
  std::string describe() const override { return "updates"; }
  // Ilja, 2 Jan 2027: as tall as the news need and no taller, up to a limit the bottom edge is dragged to change
  void fitTo(SkSize space) override {
    fSpace = space.height() - 8 - headRoom;
    size();
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    Box::paint(c, x);
    if (fPage == Older) return;
    SkPaint p;  // the grip: a short line on the bottom edge
    p.setAntiAlias(true);
    const bool hot = fHeld || fOnEdge;
    p.setColor(hot ? x.th.accent : x.th.line);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(bounds().centerX() - 22, bounds().bottom() - 8, 44, 4), 2, 2), p);
  }
  Cursor cursorAt(SkPoint at, uint32_t) const override { return fHeld || onEdge(at) ? Cursor::SizeV : Cursor::None; }
  bool dragsLayer(SkPoint at) const override { return !onEdge(at); }
  bool pointer(const PointerEvent& e, SkPoint at) override {
    if (e.kind == PointerEvent::Down && e.button == 0 && onEdge(at)) {
      window()->placeLayer(this, {frame().x(), frame().y()}, true);  // the top stays where it is while the foot is dragged
      fHeld = true;
      fGrabY = at.y();
      fGrabTall = fTall = bounds().height();
      return true;
    }
    if (fHeld && e.kind == PointerEvent::Move) {
      fTall = std::clamp(fGrabTall + at.y() - fGrabY, kShort, std::max(kShort, fSpace));
      if (fHold > 0) fHold = fTall;
      size();
      relayout();
      invalidate();
      return true;
    }
    if (fHeld && e.kind == PointerEvent::Up) {
      fHeld = false;
      if (fU.keepWindowHeight && std::abs(fTall - fGrabTall) > 1) fU.keepWindowHeight(fTall);
      invalidate();
      return true;
    }
    const bool edge = e.kind == PointerEvent::Move && onEdge(at);
    if (edge != fOnEdge) { fOnEdge = edge; invalidate(); }
    return false;
  }
  void hoverChanged() override {
    if (!hovered() && fOnEdge) { fOnEdge = false; invalidate(); }
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) {
      if (fPage != Older && fSub != Front) turn(Front);
      else later();
      return true;
    }
    if (fPage == Older) {
      if (e.key == Key::Up || e.key == Key::Down) pick(fPick + (e.key == Key::Down ? 1 : -1));
      else if (e.key == Key::Enter) act();
      return e.key != Key::Tab;
    }
    if (e.key == Key::Enter) { act(); return true; }
    return e.key != Key::Tab;
  }

  // the window is open already: the menu bar can still switch it to another page
  void show(Page p) {
    fSub = Front;
    if (p == Older) showOlder(true, true);
    else { fPage = p; refresh(); }
  }
  void showOlder(bool on, bool direct = false) {
    fDirect = on && direct;
    if (on && busy()) on = false;  // a download is on its way: its progress is what counts
    fPage = on ? Older : Now;
    fPick = 0;
    size();
    if (on) fU.findOlder();
    refresh();
  }

 private:
  static constexpr float kShort = 320, kTall = 760, kOlder = 590;  // least height, limit until dragged, the list of versions
  bool onEdge(SkPoint at) const { return fPage != Older && at.y() >= bounds().height() - 14 && at.y() <= bounds().height() + 4; }
  void size() {
    if (filled) return;  // the window's own buttons have it at full size
    const float most = fSpace > 0 ? fSpace : 10000;
    if (fPage == Older) {  // the list stays under the pointer: one height
      height(std::min(kOlder, most));
      YGNodeStyleSetMaxHeight(node(), YGUndefined);
      return;
    }
    // while an update is on its way the window keeps the height it has, so the steps come and go in place (Ilja, 28 Dec 2026)
    if (fPage == Now && fU.state() >= Updater::Downloading && bounds().height() > 0) {
      if (fHold <= 0) fHold = bounds().height();
      height(std::min(fHold, most));
      YGNodeStyleSetMaxHeight(node(), YGUndefined);
    } else {
      fHold = 0;
      YGNodeStyleSetHeightAuto(node());
      YGNodeStyleSetMaxHeight(node(), std::min(fTall, most));
    }
  }
  enum Sub { Front, All, One };  // the news: the big changes, the whole list, one big change
  void turn(Sub s) {
    fSub = s;
    refresh();
    relayout();
  }
  bool busy() const { return fU.state() == Updater::Downloading || fU.state() == Updater::Preparing; }
  bool telling() const { return fPage == Changes || fPage == Updated; }
  bool canRevert() const { return !busy() && fU.state() != Updater::Checking && fPick < (int)fU.older().size() && fU.whyNot().empty(); }
  void later() {
    if (telling()) { window()->closeLayer(this); return; }
    if (fPage == Older && !fDirect) { showOlder(false); return; }
    if (fU.reverting()) fU.cancelRevert();
    else if (fU.state() == Updater::Available && fU.onLater) fU.onLater();
    else if (fU.state() == Updater::Ready) fU.stay();
    window()->closeLayer(this);
  }
  void act() {
    if (telling()) { window()->closeLayer(this); return; }
    if (fPage == Older) {
      if (!canRevert()) return;
      const Manifest m = fU.older()[fPick];
      fPage = Now;
      fU.revert(m);
      refresh();
      return;
    }
    switch (fU.state()) {
      case Updater::Available:
        if (fU.whyNot().empty()) fU.download(true);
        else {
          window()->host().setClipboardText(kDownloadPage);
          window()->notify("Address of download page copied", 1);
        }
        break;
      case Updater::Ready: fU.installNow(); break;
      case Updater::Failed:
        if (fU.reverting()) fU.revert(fU.manifest());
        else fU.check();
        break;
      case Updater::Idle: case Updater::UpToDate: fU.check(); break;
      default: break;
    }
  }
  // the menu: one line per version, the picked one with what was new in it below
  void fillList() {
    View* c = fScroll->content();
    c->clearChildren();
    fRows.clear();
    fScroll->scrollTo(0);
    for (size_t i = 0; i < fU.older().size(); ++i)
      fRows.push_back(c->add<VersionRow>(fU.older()[i], [this, i](int clicks) { pick((int)i); if (clicks > 1) act(); }));
    pick(fPick);
  }
  void pick(int i) {
    if (fRows.empty()) return;
    fPick = std::clamp(i, 0, (int)fRows.size() - 1);
    for (size_t k = 0; k < fRows.size(); ++k) fRows[k]->setPicked((int)k == fPick);
    const float top = fPick * VersionRow::kHeight, page = VersionRow::kHeight * 8;
    if (top < fScroll->offset()) fScroll->scrollTo(top);
    else if (top + VersionRow::kHeight > fScroll->offset() + page) fScroll->scrollTo(top + VersionRow::kHeight - page);
    const Manifest& m = fU.older()[fPick];
    fPicked->clearChildren();
    fPicked->add<Label>("New in " + m.version, 2, Label::Ink, 600);
    std::istringstream is(m.notes);
    int n = 0;
    for (std::string l; std::getline(is, l);)
      if (++n <= 3) fPicked->add<Label>("• " + pointOf(l), 2, Label::Lab)->oneLine();
    if (n > 3) fPicked->add<Label>("and " + std::to_string(n - 3) + " more", 1, Label::Mut);
    fGo->setText("Revert to " + m.version);
    relayout();
  }
  void refreshList() {
    const auto st = fU.olderState();
    std::string b = "You have version " + fU.current() + ". ";
    if (st == Updater::Asking) b += "Looking for older versions…";
    else if (st != Updater::Listed) b = "The list of older versions could not be reached. Are you online?";
    else if (fU.older().empty()) b += "There is no older version to go back to yet.";
    else if (const std::string why = fU.whyNot(); !why.empty()) b = why;
    else b += "Pick the version you want back. It replaces this one, so there is only ever one Fortuan. A song you saved in " + fU.current() +
              " may not open completely in it.";
    fTitle->setText("Revert to older version");
    fBody->setText(b);
    for (View* v : {(View*)fHave, (View*)fNews, (View*)fSteps, (View*)fOlder, (View*)fCopy, (View*)fAuto, (View*)fBack, (View*)fAll}) v->setHidden(true);
    fLogo->work(false);
    const bool any = st == Updater::Listed && !fU.older().empty();
    fGo->setHidden(!any);
    fGo->setEnabled(canRevert());
    fLater->setHidden(false);
    fLater->setText(fDirect ? "Close" : "Back");
    fScroll->setHidden(!any);
    fPicked->setHidden(!any);
    if (fListShown != (int)st) { fillList(); relayout(); }
    fListShown = st;
    fShown = -1;
  }
  // what is new: in the version that is found, in the one that runs, or since the one before the update
  void fillNews() {
    const bool coming = fPage == Now && fU.manifest().valid && !fU.reverting() && fU.state() >= Updater::Available && fU.newer(fU.manifest());
    const std::string key = coming ? fU.manifest().label() : fPage == Now ? "own" : fPage == Changes ? "menu" : "updated";
    if (key != fNewsOf) {
      fNewsOf = key;
      fSub = Front;
      fShownSub = -1;
      fFrom = fU.current();
      if (coming) {
        std::string all;
        for (auto& l : fU.newSince()) all += l + "\n";
        fLines = forThisSystem(parseUpdateNotes(all));
      } else {
        const auto own = forThisSystem(parseUpdateNotes(embeddedUpdateNotes()));
        if (fPage == Updated && !fSince.empty()) fLines = notesBetween(own, fSince, fU.current());
        else {
          fLines.clear();
          for (auto& n : own) if (compareVersions(n.version, fU.current()) == 0) fLines.push_back(n);
        }
        // a version without notes of its own: the newest one that has some
        if (fPage == Changes && fLines.empty() && !own.empty()) { fFrom = own[0].version; for (auto& n : own) if (n.version == fFrom) fLines.push_back(n); }
      }
    }
    const bool big = std::any_of(fLines.begin(), fLines.end(), [](const NoteLine& n) { return n.big; });
    // without a big change there is no first page to make: the list stands there at once
    fBack->setHidden(fSub == Front);
    fAll->setHidden(fSub != Front || !big);
    fCopy->setHidden(!(fSub == All || (fSub == Front && !big)));
    if (fShownSub == (int)fSub) return;
    fShownSub = fSub;
    fNews->scrollTo(0);
    View* c = fNews->content();
    c->clearChildren();
    c->gap(10);
    if (fSub == One) fillFeature(c, fOne);
    else if (fSub == Front && big) fillHighlights(c, fLines, [this](const NoteLine& n) { fOne = n; turn(One); });
    else {
      std::vector<NoteLine> rest;  // the big ones stand on the first page
      for (auto& n : fLines) if (!big || !n.big) rest.push_back(n);
      fillChanges(c->add<View>(), std::move(rest));
      if (fPage == Changes) addEarlier(c, forThisSystem(parseUpdateNotes(embeddedUpdateNotes())), fFrom);
    }
    relayout();
  }
  // one quiet line: what runs here and when it last looked
  void refreshHave() {
    std::string when = checkedText(fU.lastCheck), s = "You have " + fU.current();
    if (when == "Never") s += " · not checked yet";
    else {
      if (when.rfind("Today", 0) == 0 || when.rfind("Yesterday", 0) == 0) when[0] = (char)std::tolower((unsigned char)when[0]);
      s += " · checked " + when;
    }
    const auto st = fU.state();
    if ((st == Updater::Available || st == Updater::Downloading) && fU.manifest().size > 5e5) s += " · download " + megabytes(fU.manifest().size);
    fHave->tip = fU.build() ? "Build " + std::to_string(fU.build()) : "Built by hand";
    if (fU.appSize() > 0) fHave->tip += ", " + megabytes(fU.appSize()) + " on this computer";
    if (s != fHave->text()) { fHave->setText(s); relayout(); }
  }
  void refreshAuto() {
    const bool can = fU.automatic && fU.setAutomatic && fU.hasIO() && fU.whyNot().empty() && !fU.reverting();
    const bool on = can && fU.automatic();
    fAuto->setHidden(!can || (on && !fAutoSaid));
    const std::string t = on ? "Automatic updates are on" : "Turn on automatic updates";
    fAuto->setTicked(on);
    if (t != fAuto->label()->text()) { fAuto->setText(t); relayout(); }
  }
  void refreshTelling() {
    fillNews();
    const bool up = fPage == Updated;
    fTitle->setText(up ? "Updated to Fortuan " + fU.current() : "What is new");
    fBody->setText(up ? (fSince.empty() ? "Here is what changed." : "Here is what changed since " + fSince + ".") : "Fortuan " + fFrom);
    for (View* v : {(View*)fHave, (View*)fScroll, (View*)fPicked, (View*)fOlder, (View*)fLater, (View*)fSteps, (View*)fAuto}) v->setHidden(true);
    fNews->setHidden(false);
    fLogo->work(false);
    fGo->setHidden(false);
    fGo->setEnabled(true);
    fGo->setText("Done");
    fShown = fListShown = -1;
    relayout();
  }
  void refresh() {
    size();
    if (fPage == Older) { refreshList(); return; }
    if (telling()) { refreshTelling(); return; }
    fHave->setHidden(false);
    fNews->setHidden(false);
    fLater->setHidden(false);
    refreshHave();
    fillNews();
    refreshAuto();
    fListShown = -1;
    fScroll->setHidden(true);
    fPicked->setHidden(true);
    fGo->setHidden(false);
    const bool back = fU.reverting();
    std::string t, b, g = "Update and restart", l = "Later";
    const auto st = fU.state();
    switch (st) {
      case Updater::Idle: t = "Check for updates"; b = "See whether there is a newer Fortuan."; g = "Check now"; break;
      case Updater::Checking: t = "Looking for a new version…"; g = "Checking"; l = "Close"; break;
      case Updater::UpToDate:
        t = "Fortuan is up to date";
        b = fU.error().empty() ? "You have newest version." : fU.error();
        g = "Check again"; l = "Close";
        break;
      case Updater::Available: {
        t = "New update available";
        b = "Fortuan " + fU.manifest().version + " is out. One click downloads it and restarts Fortuan.";
        const std::string why = fU.whyNot();
        if (!why.empty()) { b = why; g = "Copy download address"; }
        break;
      }
      case Updater::Downloading:
        t = "Downloading " + fU.manifest().version + "… " + std::to_string((int)(fU.progress() * 100)) + " %";
        b = fU.going() ? "Fortuan restarts by itself when done. You can keep working." : "You can keep working.";
        g = "Downloading"; l = "Hide";
        break;
      case Updater::Preparing: t = "Checking download…"; b = fU.going() ? "Fortuan restarts in a moment." : "You can keep working."; g = "Checking"; l = "Hide"; break;
      case Updater::Ready:
        t = (back ? "Ready to go back to " : "Ready to install ") + fU.manifest().version;
        b = !fU.error().empty() ? fU.error()
            : back ? "Fortuan closes, version " + fU.manifest().version + " takes its place and opens by itself. Nothing happens until you click."
                   : "Fortuan closes, the new version takes its place and opens by itself. Nothing happens until you click.";
        g = back ? "Restart and go back" : "Restart and update";
        if (fU.installsOnClose() && fU.error().empty()) b = "It installs when you close Fortuan. Or restart now.";
        if (back) l = "Cancel";
        if (fU.going()) { b = fU.wait().empty() ? "Fortuan restarts now." : fU.wait(); g = "Restart now"; }
        break;
      case Updater::Failed: t = back ? "Going back did not work" : "Update did not work"; b = fU.error() + "\nYour Fortuan was not changed."; g = "Try again"; l = "Close"; break;
    }
    fTitle->setText(t);
    fBody->setText(b);
    const bool way = st >= Updater::Downloading;  // the line on top only while an update is on its way (Ilja, 31 Dec 2026)
    fSteps->setHidden(!way);
    if (way) {
      const int at = st == Updater::Downloading || st == Updater::Failed ? 1 : 2;
      fSteps->set(at, st == Updater::Downloading ? (float)fU.progress() : 0, st == Updater::Failed);
    }
    fLogo->work(st == Updater::Downloading || st == Updater::Preparing);
    fOlder->setHidden(st == Updater::Checking || st == Updater::Downloading || st == Updater::Preparing || st == Updater::Ready);
    fLater->setText(l);
    fGo->setText(g);
    fGo->setEnabled(st != Updater::Checking && st != Updater::Downloading && st != Updater::Preparing);
    if (st != fShown || t.size() != fLen) relayout();
    fShown = st;
    fLen = t.size();
  }
  Updater& fU;
  Page fPage = Now;
  std::string fSince, fFrom;     // Updated: the version before; Changes: the version whose changes stand on top
  std::vector<NoteLine> fLines;  // what the list shows, for Copy
  std::string fNewsOf;
  Sub fSub = Front;
  int fShownSub = -1;
  NoteLine fOne;  // the big change that is open
  Label *fTitle, *fBody, *fHave;
  LogoView* fLogo;
  StepStrip* fSteps;
  View* fPicked;
  LinkButton *fBack, *fAll, *fOlder;
  ScrollView *fNews, *fScroll;
  std::vector<VersionRow*> fRows;
  QuietButton* fAuto;
  bool fAutoSaid = false;  // switched here: it says so until the window closes
  float fTall = 0, fHold = 0, fSpace = 0, fGrabY = 0, fGrabTall = 0;  // its height limit, the room on screen, the drag on its bottom edge
  bool fHeld = false, fOnEdge = false;
  bool fDirect = false;  // opened from the menu bar as the list of versions: closing it does not lead to the update page
  int fPick = 0;  // the line of the older versions that is picked
  Button *fLater, *fGo, *fCopy;
  int fShown = -1, fListShown = -1;
  size_t fLen = 0;
};

View* openPage(Window& w, Updater& u, UpdateView::Page p, const std::string& since) {
  for (View* l : w.layers())
    if (l->describe() == "updates") {
      static_cast<UpdateView*>(l)->show(p);
      return l;
    }
  return w.openLayer(std::make_unique<UpdateView>(u, p, since), {0, 0}, true);
}
}  // namespace

View* openUpdates(Window& w, Updater& u, bool older) { return openPage(w, u, older ? UpdateView::Older : UpdateView::Now, {}); }

View* openChanges(Window& w, Updater& u, bool updated, const std::string& since) {
  return openPage(w, u, updated ? UpdateView::Updated : UpdateView::Changes, since);
}

}  // namespace fn::frame
