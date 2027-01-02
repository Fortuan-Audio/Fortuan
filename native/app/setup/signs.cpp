// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the small signs page of the setup (signs.h).
#include "setup/signs.h"

#include <cmath>
#include <cstdio>

#include "core/ui/soon.h"
#include "include/core/SkPathBuilder.h"
#include "mice/hands.h"
#include "yoga/Yoga.h"

namespace fn::setup {

using namespace fn::ui;

namespace {
constexpr float kPicW = 104, kRowH = 44, kTickW = 14;

SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint lineOf(SkColor c, float w) { SkPaint p = fillOf(c); p.setStyle(SkPaint::kStroke_Style); p.setStrokeWidth(w); p.setStrokeCap(SkPaint::kRound_Cap); p.setStrokeJoin(SkPaint::kRound_Join); return p; }

// a sign: its control at the left, what it means beside it, and at the right end a tick once it was tried. The tick has
// its place from the start, so nothing moves when it comes
class Row : public View {
 public:
  explicit Row(const bool* done) : fDone(done) {
    row().alignItems(1).gap(10).padding(4, 8).shrink(0);
    YGNodeStyleSetMinHeight(node(), kRowH);
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    c->drawRRect(SkRRect::MakeRectXY(bounds(), 4, 4), fillOf(quietFace(x.th)));
    if (!fDone) return;
    const float cx = bounds().right() - 8 - kTickW / 2, cy = bounds().centerY();
    if (!*fDone) { c->drawCircle(cx, cy, 2, fillOf(withAlpha(x.th.ink, .22f))); return; }
    SkPathBuilder b;
    b.moveTo(cx - 4.5f, cy + .5f).lineTo(cx - 1.2f, cy + 3.6f).lineTo(cx + 4.8f, cy - 3.6f);
    c->drawPath(b.detach(), lineOf(x.th.ok, 1.8f));
  }
  std::string describe() const override { return fDone && *fDone ? "Tried" : ""; }

 private:
  const bool* fDone;
};

// a key as it stands on the keyboard
class KeyCap : public View {
 public:
  explicit KeyCap(const std::string& key) {
    row().alignItems(1).justify(1).padding(3, 8);
    YGNodeStyleSetMinWidth(node(), 34);
    add<Label>(key, 2, Label::Ink, 600)->oneLine();
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect r = bounds().makeInset(.5f, .5f);
    c->drawRRect(SkRRect::MakeRectXY(r, 4, 4), fillOf(withAlpha(x.th.ink, .06f)));
    c->drawRRect(SkRRect::MakeRectXY(r, 4, 4), lineOf(withAlpha(x.th.ink, .45f), 1));
    c->drawLine(r.left() + 4, r.bottom() - 2.5f, r.right() - 4, r.bottom() - 2.5f, lineOf(withAlpha(x.th.ink, .25f), 1));
  }
  bool hitSelf(SkPoint) const override { return false; }
};

// the grey line of the top bar, small: it reads what is under the pointer
class Line : public View {
 public:
  Line() {
    row().alignItems(1).padding(3, 6).shrink(0);
    YGNodeStyleSetMinHeight(node(), 34);  // two lines from the start: a long hint moves nothing
    fText = add<Label>("", 1, Label::Lab);
    fText->lines(2).grow().shrink(1);
  }
  void say(const std::string& t) { fText->setText(t); }
  void paint(SkCanvas* c, const Ctx& x) override { c->drawRRect(SkRRect::MakeRectXY(bounds(), 3, 3), fillOf(x.th.well)); }
  bool hitSelf(SkPoint) const override { return false; }

 private:
  Label* fText;
};

// the pointer, as it rests on something
class PointerPic : public View {
 public:
  PointerPic() { width(22).height(26); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float l = bounds().centerX() - 6, t = bounds().centerY() - 10;
    SkPathBuilder b;
    b.moveTo(l, t).lineTo(l, t + 17).lineTo(l + 4.4f, t + 13.2f).lineTo(l + 7.4f, t + 20).lineTo(l + 10, t + 18.8f).lineTo(l + 7.1f, t + 12.2f).lineTo(l + 12.6f, t + 12.2f).close();
    c->drawPath(b.detach(), lineOf(withAlpha(x.th.ink, .85f), 1.4f));
  }
  bool hitSelf(SkPoint) const override { return false; }
};

// something planned: the dashed line and the word, as everywhere (soon.h)
class SoonPic : public View {
 public:
  SoonPic() { width(kPicW - 8).height(24); }
  void paint(SkCanvas* c, const Ctx& x) override {
    drawSoonLine(c, x.th, bounds(), 4);
    drawSoonWord(c, x, bounds().right() - 6, bounds().centerY());
  }
  bool hitSelf(SkPoint) const override { return false; }
};

Signs* gHooked = nullptr;  // whose hint hook is the window's now
std::string secondClick() { return hands::current().padOnly() ? "Two-finger click" : "Right-click"; }
}  // namespace

int Signs::rows() { return 6; }

Signs::Signs(Window& w) : fWin(w) {
  gap(5);
  View* words = nullptr;  // the row's text column
  auto sign = [this, &words](int tried, const std::string& name, const std::string& what) {
    Row* r = add<Row>(tried >= 0 ? &fTried[tried] : nullptr);
    fRows.push_back(r);
    View* pic = r->add<View>();
    pic->row().alignItems(1).justify(1).width(kPicW).shrink(0);
    View* t = r->add<View>();
    t->grow().shrink(1).gap(1);
    t->add<Label>(name, 2, Label::Ink, 600)->oneLine();
    if (!what.empty()) t->add<Label>(what, 1, Label::Lab)->lines(2);
    words = t;
    r->add<View>()->width(kTickW).shrink(0);
    return pic;
  };

  // 1. the corner mark: a real button with a real menu
  View* p = sign(Corner, "Corner mark", secondClick() + ": its menu opens");
  fCorner = p->add<Button>("Snap");
  fCorner->toggles();
  fCorner->glows = false;
  fCorner->quiet = true;
  fCorner->tip = "Example button. " + secondClick() + ": its menu";
  fCorner->onRightClick = [this] {
    done(Corner);
    const SkRect r = fCorner->winRect();
    openMenu(fWin, cornerMenu(), {r.left(), r.bottom() + 2});
  };

  // 2. the arrow: a click opens a list
  p = sign(Arrow, "Small arrow", "Click: a list opens");
  fArrow = p->add<Button>("Grid " + fGrid);
  fArrow->drop();
  fArrow->glows = fArrow->menuMark = false;
  fArrow->quiet = true;
  fArrow->tip = "Example list. Click: pick one";
  fArrow->onClick = [this] {
    done(Arrow);
    const SkRect r = fArrow->winRect();
    openMenu(fWin, arrowList(), {r.left(), r.bottom() + 2});
  };

  // 3. a dial: up and down, fine with Shift, back with a double-click, typed on its number
  p = sign(Turn, "Dials and numbers", "Drag up or down. Shift: fine. Double-click: back");
  fDial = p->add<Dial>("Level", Dial::kStd);
  fDial->defaultValue = .5f;
  fDial->setValue(.5f);
  fDial->format = [](float v) { char b[16]; std::snprintf(b, sizeof b, "%d %%", (int)std::lround(v * 100)); return std::string(b); };
  fDial->refresh();
  fDial->tip = "Example dial";
  fDial->onChange = [this](float) { done(Turn); };

  // 4. the hint line: it reads what the pointer is on, here as in the top bar
  static const char* const kRest = "Point at a sign. It says what that does";
  p = sign(Hint, "Hint line, in top bar", "");
  p->add<PointerPic>();
  words->gap(3);
  Line* line = words->add<Line>();
  fLine = line;
  fHint = kRest;
  line->say(fHint);
  fWas = gHooked ? gHooked->fWas : fWin.onHint;  // never a hook of a page that is going away
  gHooked = this;
  fWin.onHint = [this, line](const std::string& h, uint32_t mods) {
    if (fWas) fWas(h, mods);
    const std::string said = h.empty() ? std::string(kRest) : h;
    if (said == fHint) return;
    fHint = said;
    line->say(said);
    if (!h.empty()) done(Hint);
  };

  // 5. what is planned
  p = sign(-1, "Dashed and grey", "Planned, not built yet");
  p->add<SoonPic>();

  // 6. nothing breaks
  const std::string undo = fWin.keyOf ? fWin.keyOf("edit.undo") : std::string();
  p = sign(-1, "Undo", "Takes back any step. Try things");
  p->add<KeyCap>(undo.empty() ? std::string("Undo") : undo);
}

Signs::~Signs() {
  if (gHooked != this) return;  // a newer page took over
  gHooked = nullptr;
  fWin.onHint = fWas;
}

void Signs::done(Sign s) {
  if (fTried[s]) return;
  fTried[s] = true;
  if ((size_t)s < fRows.size()) fRows[(size_t)s]->invalidate();
}

std::vector<ui::MenuItem> Signs::cornerMenu() {
  std::vector<ui::MenuItem> m;
  ui::MenuItem head;
  head.label = "A button's own menu";
  head.head = true;
  head.sub = "Clips, tracks and dials have one too";
  m.push_back(head);
  ui::MenuItem ex;
  ex.label = "Example setting";
  ex.check = ex.keep = true;
  ex.checked = fExample;
  ex.run = [this] { fExample = !fExample; };
  m.push_back(ex);
  ui::MenuItem two;
  two.label = "Another setting";
  two.check = two.keep = true;
  two.checked = fOther;
  two.run = [this] { fOther = !fOther; };
  m.push_back(two);
  return m;
}

std::vector<ui::MenuItem> Signs::arrowList() {
  std::vector<ui::MenuItem> m;
  for (const char* g : {"1/4", "1/8", "1/16", "1/32"}) {
    ui::MenuItem i;
    i.label = g;
    i.check = true;
    i.checked = fGrid == g;
    i.run = [this, v = std::string(g)] { fGrid = v; fArrow->setText("Grid " + v); };
    m.push_back(i);
  }
  return m;
}

}  // namespace fn::setup
