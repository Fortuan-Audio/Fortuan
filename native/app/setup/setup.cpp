// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the card of the setup, what it covers and what it points at (setup.h).
#include "mice/hands.h"
#include "setup/setup.h"

#include <algorithm>
#include <cmath>
#include <ctime>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "ctl/connected.h"
#include "core/safe_text.h"
#include "core/sound_page.h"
#include "core/ui/face_button.h"
#include "core/ui/menu_icons.h"
#include "devices/dock.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "frame/settings_backup.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkDashPathEffect.h"
#include "keyboard/key_piano.h"
#include "pianoroll/piano_roll.h"
#include "rest/rest_util.h"
#include "setup/example.h"
#include "setup/signs.h"
#include "setup/stage.h"
#include "yoga/Yoga.h"

namespace fn::setup {

using namespace fn::ui;
using frame::Json;

namespace {
constexpr float kCard = 412, kPad = 12, kGap = 16, kPicW = 34, kCellH = 32;
constexpr float kCol = kCard - 2 * kPad, kColGap = 8;  // a column of the card: a wide screen gets up to three side by side
constexpr float kBigW = 1150, kBigH = 720, kMostBig = 1.75f, kLeastBig = .85f;  // how large the card is drawn (stand)
Setup* gOpen = nullptr;

SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }
SkPaint lineOf(SkColor c, float w) { SkPaint p = fillOf(c); p.setStyle(SkPaint::kStroke_Style); p.setStrokeWidth(w); p.setStrokeCap(SkPaint::kRound_Cap); p.setStrokeJoin(SkPaint::kRound_Join); return p; }
SkRect onScreen(const View* v) {
  if (!v || !v->window()) return SkRect::MakeEmpty();
  for (const View* p = v; p; p = p->parent()) if (p->hidden()) return SkRect::MakeEmpty();
  SkRect r = v->winRect();
  const SkSize s = v->window()->size();
  return r.intersect(SkRect::MakeWH(s.width(), s.height())) ? r : SkRect::MakeEmpty();
}

// how far it is: a bar a question, each a step higher than the one before. A click goes there
class Bars : public View {
 public:
  explicit Bars(Setup* s) : fS(s) { width(Setup::kLast * kW - 4).height(20); cursor = Cursor::Point; }
  static constexpr float kW = 14;
  int at(SkPoint p) const { return std::clamp((int)(p.x() / kW), 0, Setup::kLast - 1); }
  void paint(SkCanvas* c, const Ctx& x) override {
    for (int i = 0; i < Setup::kLast; ++i) {
      const float h = 6 + i * 4.3f;
      const bool now = i == fS->step(), done = i < fS->step();
      c->drawRect(SkRect::MakeXYWH(i * kW, 19 - h, kW - 4, h), fillOf(now ? x.th.accent : done ? withAlpha(x.th.accent, .5f) : withAlpha(x.th.ink, i == fHot ? .34f : .16f)));
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Move) { if (const int h = at(p); h != fHot) { fHot = h; invalidate(); } return false; }
    if (e.kind == PointerEvent::Up && e.button == 0 && bounds().contains(p.x(), p.y())) fS->go(at(p));
    return e.kind == PointerEvent::Down || e.kind == PointerEvent::Up;
  }
  void hoverChanged() override { if (!hovered()) fHot = -1; invalidate(); }
  std::string hintAt(SkPoint p) const override { return steps()[(size_t)at(p)].name; }
  std::string describe() const override { return "Setup steps"; }

 private:
  Setup* fS;
  int fHot = -1;
};

class Shut : public Button {
 public:
  explicit Shut(std::function<void()> go) : Button("", std::move(go)) { width(24).height(22); tip = "Close setup"; menuMark = glows = false; label()->setHidden(true); YGNodeStyleSetMinHeight(node(), 22); }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (hovered()) c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(5), ctlCorner(5)), fillOf(withAlpha(x.th.ink, .1f)));
    const SkPoint m{bounds().centerX(), bounds().centerY()};
    const SkPaint p = lineOf(hovered() ? x.th.ink : x.th.lab, 1.4f);
    c->drawLine(m.x() - 4, m.y() - 4, m.x() + 4, m.y() + 4, p);
    c->drawLine(m.x() + 4, m.y() - 4, m.x() - 4, m.y() + 4, p);
  }
  std::string describe() const override { return "Close setup"; }
};

// says for the window what the covers hide (a layer over the whole window is asked box by box)
class Veil : public View {
 public:
  explicit Veil(Setup* s) : fS(s) { width(1).height(1); YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute); }
  bool hitSelf(SkPoint) const override { return false; }
  void covers(std::vector<SkRRect>& out) const override { fS->veils(out); }

 private:
  Setup* fS;
};

// the card tells the setup after every layout what it measures now (a layer's own laidOut() is not called)
class Card : public Box {
 public:
  explicit Card(Setup* s) : Box(Box::Panel2, kWindowCorner, true), fS(s) {}
  void laidOut() override { fS->cardLaid(); }

 private:
  Setup* fS;
};

// a question and the box around it: where the pointer is, the line to the button that changes it later starts there
class Block : public Box {
 public:
  Block(Setup* s, std::string id) : Box(Box::None, 3, true), fS(s), fId(std::move(id)) { padding(8).gap(6); }
  bool hitSelf(SkPoint) const override { return true; }
  void hoverWithin(bool in) override { if (in) fS->point(fId); }
  const std::string& id() const { return fId; }

 private:
  Setup* fS;
  std::string fId;
};
}  // namespace

// Beside Test: how loud the tone leaves and how loud the input is, from -60 to 0 dB. It moves only while the tone plays.
class TestMeters : public View {
 public:
  explicit TestMeters(SoundPage& s) : fSound(s) { width(190).height(30); shrink(1); }
  bool hitSelf(SkPoint) const override { return false; }
  void start() { fAsked = 0; animate(); invalidate(); }
  bool tick(double now) override {
    const bool on = fSound.tone();
    if (on && now - fAsked < 0.05) return true;  // the engine is asked twenty times a second
    fAsked = now;
    if (on) fSound.pollTest();
    const int out = steps(on ? fSound.testOut() : 0), in = steps(on ? fSound.testIn() : 0);
    if (out != fOut || in != fIn) { fOut = out; fIn = in; invalidate(); }
    return on;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    bar(c, x, 2, "Out", fOut);
    bar(c, x, 17, fSound.tone() && !fSound.testHears() ? "No in" : "In", fIn);
  }

 private:
  static constexpr int kSteps = 20;
  static int steps(double v) { return v > 1e-3 ? std::clamp(int((20 * std::log10(v) + 60) / 3 + 1), 0, kSteps) : 0; }
  void bar(SkCanvas* c, const Ctx& x, float y, const char* name, int lit) const {
    SkFont font = x.text.inter(500, 10);
    c->drawString(name, 0, y + 9, font, fillOf(x.th.mut));
    for (int k = 0; k < kSteps; ++k)
      c->drawRect(SkRect::MakeXYWH(36 + k * 7.5f, y + 1, 5.5f, 9), fillOf(k < lit ? (k >= kSteps - 2 ? x.th.warn : x.th.ok) : x.th.well));
  }
  SoundPage& fSound;
  double fAsked = 0;
  int fOut = 0, fIn = 0;
};

// The sound question: what plays and records now, each with why, so there is often nothing to do but Next. Under it the
// switching by rank with its two lists, or with that off the two rows of choices. It builds itself again when a device comes
// or goes.
class SoundCheck : public Box {
 public:
  SoundCheck(Setup* s, SoundPage& sound, std::function<void(View*, std::function<void()>)> lists, std::function<void(View*)> choices)
      : Box(Box::None, 3, true), fS(s), fSound(sound), fLists(std::move(lists)), fChoices(std::move(choices)) {
    gap(6);
    fSound.watchRanks([this, alive = std::weak_ptr<int>(fAlive)] {
      if (alive.expired()) return false;
      if (window()) wakeAt(window()->now());
      return true;
    });
  }
  bool hitSelf(SkPoint) const override { return true; }
  void hoverWithin(bool in) override { if (in) fS->point("output"); }
  void wake(double) override { if (said() != fSaid) show(); }
  void show() {
    fSaid = said();
    fS->drop(this);
    clearChildren();
    View* now = add<View>();
    now->padding(8, 4).gap(4);
    for (const bool out : {true, false}) add_(now, out);
    View* r = now->add<View>();
    r->row();
    r->alignItems(1).gap(10);
    TestMeters* meters = nullptr;
    auto slot = std::make_shared<TestMeters*>(nullptr);
    fLists(r, [slot] { if (*slot) (*slot)->start(); });  // the test tone
    meters = r->add<TestMeters>(fSound);
    *slot = meters;
    if (fSound.tone()) meters->start();
    View* sw = add<View>();
    sw->padding(8, 4).gap(3);
    View* row = sw->add<View>();
    row->row();
    FaceButton* on = row->add<FaceButton>(FaceButton::Tick, "", "Switch by itself, by rank", [this] { fSound.setByRank(!fSound.byRank()); });
    on->setOn(fSound.byRank());
    sw->add<Label>("Number 1 is used. Unplug it and the next one takes over.", 1, Label::Mut)->lines(2);
    if (fSound.byRank()) {
      View* l = add<View>();
      l->padding(8, 0).gap(2);
      addRankLists(l, fSound);
    } else {
      fChoices(add<View>());
    }
    relayout();
    fS->grown();
  }

 private:
  // a green tick or an amber mark, the side, the device and why
  class Mark : public View {
   public:
    explicit Mark(bool ok) : fOk(ok) { width(16).height(16); }
    void paint(SkCanvas* c, const Ctx& x) override {
      const SkColor col = fOk ? x.th.ok : x.th.warn;
      c->drawCircle(8, 8, 7.5f, fillOf(withAlpha(col, .22f)));
      const SkPaint p = lineOf(col, 1.8f);
      if (fOk) { c->drawLine(4.5f, 8.2f, 7, 10.6f, p); c->drawLine(7, 10.6f, 11.6f, 5.6f, p); }
      else { c->drawLine(8, 4.2f, 8, 9, p); c->drawCircle(8, 11.8f, 1.1f, fillOf(col)); }
    }
    bool hitSelf(SkPoint) const override { return false; }

   private:
    bool fOk;
  };
  void add_(View* to, bool out) {
    const SoundPage::Heard h = fSound.heard(out);
    View* v = to->add<View>();
    v->row().alignItems(1).gap(8);
    v->add<Mark>(h.fine);
    v->add<Label>(out ? "Speakers" : "Microphone", 1, Label::Mut)->width(70);
    View* t = v->add<View>();
    t->shrink(1).grow();
    t->add<Label>(h.name, 2, Label::Ink, 600)->oneLine();
    t->add<Label>(h.why, 1, Label::Mut)->oneLine();
  }
  std::string said() const {
    std::string s = fSound.byRank() ? "1" : "0";
    for (const bool out : {true, false}) {
      const SoundPage::Heard h = fSound.heard(out);
      s += h.name + "|" + h.why + "|";
      for (auto& r : fSound.ranks(out)) s += r.uid + (r.on ? "+" : "-") + (r.here ? "h" : "") + (r.now ? "n" : "") + ";";
    }
    for (const char* id : {"audio.output", "audio.input"})
      for (auto& c : frame::settingChoices()[id]) s += c + ";";
    return s;
  }
  Setup* fS;
  SoundPage& fSound;
  std::function<void(View*, std::function<void()>)> fLists;
  std::function<void(View*)> fChoices;
  std::string fSaid;
  std::shared_ptr<int> fAlive = std::make_shared<int>(0);
};

// The options of a question side by side in one dark well, each with its small drawing. Under the pointer the drawing of the
// answer now slides out and the pointed one slides in, so the difference is seen before the click.
class Tiles : public View {
 public:
  Tiles(std::string item, std::vector<Option> all, int shown, std::function<std::string()> value, std::function<void(const std::string&)> pick)
      : fItem(std::move(item)), fAll(std::move(all)), fShown(std::min((size_t)shown, fAll.size())), fValue(std::move(value)), fPick(std::move(pick)) {
    setMeasured();
    cursor = Cursor::Point;
    fPics = std::any_of(fAll.begin(), fAll.end(), [&](const Option& o) { return hasPic(fItem, o.value); });
  }
  const std::string& item() const { return fItem; }
  std::function<void(const std::string&)> onPoint;  // the option under the pointer, "" = none
  int count() const { return (int)fShown + (fShown < fAll.size() ? 1 : 0); }
  std::string now() const { return fValue(); }
  std::string said(int i) const {
    if (i < (int)fShown) return fAll[(size_t)i].label;
    for (size_t k = fShown; k < fAll.size(); ++k) if (fAll[k].value == now()) return fAll[k].label;
    return "All…";
  }
  SkPoint placeOf(const std::string& v) const {  // the middle of that option, window points
    for (size_t i = 0; i < fShown; ++i) if (fAll[i].value == v) return middle((int)i);
    return middle(count() - 1);
  }
  SkSize measure(float maxW, bool, float, bool) override {
    const float w = std::isfinite(maxW) && maxW > 0 ? maxW : kCard - 2 * kPad;
    return {w, rowsIn(w) * (kCellH + 2) + 2};
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float q = std::min(x.th.radius, 3.f);
    c->drawRRect(SkRRect::MakeRectXY(bounds(), q, q), fillOf(fieldBg(x.th)));
    const std::string v = now();
    const SkFont f = x.text.inter(400, 11.5f);
    for (int i = 0; i < count(); ++i) {
      const SkRect r = cell(i);
      const bool more = i == (int)fShown, on = more ? std::any_of(fAll.begin() + (long)fShown, fAll.end(), [&](const Option& o) { return o.value == v; }) : fAll[(size_t)i].value == v;
      const bool hot = i == fHot && (hovered() || focused());
      drawChoiceCell(c, x.th, r, x.th.accent, on, hot);
      const SkColor ink = on || hot ? x.th.ink : x.th.lab;
      float left = r.left() + 7;
      const float cy = r.centerY() - kChoiceLift;
      if (fPics) {
        const float cx = r.left() + 5 + kPicW / 2;
        const std::string mine = more ? (on ? v : "") : fAll[(size_t)i].value;
        const float k = hot && !on ? fSlide.at(x.now) : 1;
        if (k < 1 && !mine.empty()) {
          c->save();
          c->clipRect(SkRect::MakeXYWH(cx - kPicW / 2, r.top() + 2, kPicW, r.height() - 6));
          if (hasPic(fItem, v)) drawPic(c, x.th, x.text, fItem, v, cx - k * kPicW, cy, withAlpha(ink, 1 - k), .9f);
          drawPic(c, x.th, x.text, fItem, mine, cx + (1 - k) * kPicW, cy, ink, .9f);
          c->restore();
        } else if (more && !on) {
          for (int d = -1; d <= 1; ++d) c->drawCircle(cx + d * 6.f, cy, 1.5f, fillOf(ink));
        } else {
          drawPic(c, x.th, x.text, fItem, mine, cx, cy, ink, .9f);
        }
        left += kPicW;
      }
      std::string t = said(i);
      const float room = r.right() - 5 - left - (more ? 9 : 0);
      if (utf8::width(f, t) > room) {
        while (!t.empty() && utf8::width(f, t + "…") > room) utf8::pop(t);
        t += "…";
      }
      const float tx = fPics ? left : r.centerX() - (more ? 5 : 0) - utf8::width(f, t) / 2;
      utf8::draw(c, t, tx, cy + 4, f, fillOf(ink));
      if (more) drawListArrow(c, {r.right() - 9, cy}, ink);
      if (focused() && i == fHot) c->drawRRect(SkRRect::MakeRectXY(r.makeInset(.5f, .5f), 2, 2), lineOf(x.th.accent, 1));
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Move) { heat(at(p)); return false; }
    if (e.kind == PointerEvent::Down && e.button == 0) { fDown = at(p); return fDown >= 0; }
    if (e.kind == PointerEvent::Up && e.button == 0) { if (fDown >= 0 && at(p) == fDown) take(fDown); fDown = -1; return true; }
    return false;
  }
  void hoverChanged() override { if (!hovered() && !focused()) fHot = -1; invalidate(); }
  bool canFocus() const override { return true; }
  bool enterPresses() const override { return true; }
  void focusChanged() override {
    if (focused() && fHot < 0) { fHot = 0; for (int i = 0; i < (int)fShown; ++i) if (fAll[(size_t)i].value == now()) fHot = i; }
    invalidate();
  }
  bool key(const KeyEvent& e) override {
    const int n = count(), at = std::max(0, fHot);
    if (e.key == Key::Left || e.key == Key::Up) { heat((at + n - 1) % n); return true; }
    if (e.key == Key::Right || e.key == Key::Down) { heat((at + 1) % n); return true; }
    if ((e.key == Key::Enter || e.key == Key::Space) && fHot >= 0) { take(fHot); return true; }
    return false;
  }
  bool ownsSpace() const override { return true; }
  bool tick(double now) override { const bool on = fSlide.step(now); invalidate(); return on; }
  std::string describe() const override { return "choice " + fItem; }

 private:
  SkPoint middle(int i) const { const SkRect r = cell(i), w = winRect(); return {w.left() + r.centerX() * winScale(), w.top() + r.centerY() * winScale()}; }
  int columns(float w) const {
    const int n = std::max(1, count());
    float most = 40;
    if (const Window* W = window()) {
      const SkFont f = W->text().inter(400, 11.5f);
      for (int i = 0; i < n; ++i) most = std::max(most, std::min(150.f, utf8::width(f, i < (int)fShown ? said(i) : "All… ▾") + (fPics ? kPicW : 0) + 13));
    }
    int k = std::clamp((int)((w - 2) / (most + 2)), 1, n);
    while (k > 1 && (n + k - 2) / (k - 1) == (n + k - 1) / k) --k;  // no lonely one in the last row
    return k;
  }
  int rowsIn(float w) const { const int k = columns(w); return (count() + k - 1) / k; }
  SkRect cell(int i) const {
    const float w = bounds().width();
    const int k = columns(w);
    const float cw = (w - 2) / k;
    return SkRect::MakeXYWH(2 + (i % k) * cw, 2 + (i / k) * (kCellH + 2), cw - 2, kCellH);
  }
  int at(SkPoint p) const {
    for (int i = 0; i < count(); ++i) if (cell(i).contains(p.x(), p.y())) return i;
    return -1;
  }
  void heat(int i) {
    if (i == fHot) return;
    fHot = i;
    fSlide = Glide();
    if (i >= 0 && !standing()) { fSlide.aim(1, .22); animate(); } else fSlide.w.jump(1);
    if (onPoint) onPoint(i >= 0 && i < (int)fShown ? fAll[(size_t)i].value : std::string());
    invalidate();
  }
  void take(int i) {
    if (i < (int)fShown) { const std::string v = fAll[(size_t)i].value; fPick(v); invalidate(); return; }
    std::vector<ui::MenuItem> m;
    for (size_t k = fShown; k < fAll.size(); ++k) {
      ui::MenuItem e{fAll[k].label, [pick = fPick, v = fAll[k].value] { pick(v); }};
      e.check = true;
      e.checked = fAll[k].value == now();
      m.push_back(std::move(e));
    }
    const SkRect w = winRect(), r = cell(i);
    View* top = this;
    while (top->parent()) top = top->parent();
    openMenu(*window(), std::move(m), {w.left() + r.left() * winScale(), w.top() + r.bottom() * winScale() + 2}, top);
  }
  std::string fItem;
  std::vector<Option> fAll;
  size_t fShown;
  std::function<std::string()> fValue;
  std::function<void(const std::string&)> fPick;
  bool fPics = false;
  int fHot = -1, fDown = -1;
  Glide fSlide;
};

namespace {
// eight large pads of the sound page: pressing one is the newcomer's first sound
class Pads : public View {
 public:
  explicit Pads(Setup* s) : fS(s) { height(2 * kPadH + kPadGap); cursor = Cursor::Point; }
  static constexpr float kPadH = 54, kPadGap = 6;
  void paint(SkCanvas* c, const Ctx& x) override {
    for (int i = 0; i < 8; ++i) {
      const SkRect r = cell(i);
      c->drawRRect(SkRRect::MakeRectXY(r, 4, 4), fillOf(i == fDown ? x.th.accent : withAlpha(x.th.accent, i == fHot ? .42f : .24f)));
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Move) { if (const int h = at(p); h != fHot) { fHot = h; invalidate(); } return false; }
    if (e.kind == PointerEvent::Down && e.button == 0) { fDown = at(p); if (fDown >= 0) fS->pad(fDown, true); invalidate(); return fDown >= 0; }
    if (e.kind == PointerEvent::Up && e.button == 0) { if (fDown >= 0) fS->pad(fDown, false); fDown = -1; invalidate(); return true; }
    return false;
  }
  void hoverChanged() override { if (!hovered()) fHot = -1; invalidate(); }
  std::string describe() const override { return "Pads"; }

 private:
  SkRect cell(int i) const {
    const float w = (bounds().width() - 3 * kPadGap) / 4;
    return SkRect::MakeXYWH((i % 4) * (w + kPadGap), (i < 4 ? 1 : 0) * (kPadH + kPadGap), w, kPadH);
  }
  int at(SkPoint p) const {
    for (int i = 0; i < 8; ++i) if (cell(i).contains(p.x(), p.y())) return i;
    return -1;
  }
  Setup* fS;
  int fHot = -1, fDown = -1;
};

// over the two choices of "Set up again": whose is which
constexpr float kName = 112;
class Columns : public View {
 public:
  explicit Columns(const int& n) : fN(n) { height(16); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkFont f = x.text.inter(600, 11);
    for (int n = 0; n < fN; ++n) {
      const float l = n * (kCol + kColGap) + 8 + kName + 8, half = (kCol - 16 - kName - 8) / 2;
      int i = 0;
      for (const char* t : {"Yours", "Standard"}) utf8::draw(c, t, l + half * (i++ + .5f) - utf8::width(f, t) / 2, 12, f, fillOf(x.th.mut));
    }
  }
  bool hitSelf(SkPoint) const override { return false; }

 private:
  const int& fN;
};

// an answer on the last page: its drawing, what it is, where it is changed
class Answer : public View {
 public:
  Answer(AppCore& a, const Item& i) : fApp(a), fI(i) { height(32); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const std::string v = valueOf(fApp, fI);
    const float y = bounds().height() / 2;
    if (hasPic(fI.id, v)) drawPic(c, x.th, x.text, fI.id, v, 18, y, x.th.ink, .95f);
    const SkFont f = x.text.inter(400, 11.5f), b = x.text.inter(600, 11.5f), s = x.text.inter(400, 11);
    utf8::draw(c, fI.name, 42, y + 4, f, fillOf(x.th.lab));
    std::string t = labelOf(fApp, fI, v);
    const float l = 42 + utf8::width(f, fI.name) + 6, w = utf8::width(s, fI.later);
    while (!t.empty() && utf8::width(b, t) > bounds().width() - l - w - 10) utf8::pop(t);
    utf8::draw(c, t, l, y + 4, b, fillOf(x.th.ink));
    utf8::draw(c, fI.later, bounds().width() - w, y + 4, s, fillOf(x.th.mut));
  }
  bool hitSelf(SkPoint) const override { return false; }

 private:
  AppCore& fApp;
  const Item& fI;
};

// the line from the card to the part, and the ring around it: over the app, under the card
void pathTo(SkPathBuilder& b, const SkRect& card, SkPoint from, const SkRect& to) {
  const SkPoint end{std::clamp(from.x(), to.left(), to.right()), std::clamp(from.y(), to.top(), to.bottom())};
  SkPoint a = from;
  if (to.left() >= card.right()) a.fX = card.right();
  else if (to.right() <= card.left()) a.fX = card.left();
  else if (to.top() >= card.bottom()) a = {std::clamp(to.centerX(), card.left() + 14, card.right() - 14), card.bottom()};
  else if (to.bottom() <= card.top()) a = {std::clamp(to.centerX(), card.left() + 14, card.right() - 14), card.top()};
  const bool side = a.x() == card.right() || a.x() == card.left();
  const SkPoint e = side ? SkPoint{to.left() >= card.right() ? to.left() : to.right(), end.y()} : SkPoint{std::clamp(a.x(), to.left(), to.right()), to.top() >= card.bottom() ? to.top() : to.bottom()};
  b.moveTo(a);
  if (side) { const float m = (a.x() + e.x()) / 2; b.cubicTo({m, a.y()}, {m, e.y()}, e); }
  else { const float m = (a.y() + e.y()) / 2; b.cubicTo({a.x(), m}, {e.x(), m}, e); }
}
}  // namespace

Setup* current() { return gOpen; }

Setup::Setup(AppCore& app, bool first) : fApp(app), fFirst(first), fStep(first ? 0 : kAgain) {
  ownSize = wholeWindow = true;
  movable = dimsUnder = false;
  onTop = stays = true;
  outset = 0;
  winId = "setup";
  hands::refresh(app.host(), app.frame().prefs);  // the choices and drawings fit this mouse or trackpad
  add<Veil>(this);
  fCard = add<Card>(this);
  fCard->width(kCard).padding(kPad).gap(9);
  YGNodeStyleSetPositionType(fCard->node(), YGPositionTypeAbsolute);
  fCard->alpha = 0;  // until it has its place
  fObs = fApp.frame().prefs.observe([this](const std::string&) { if (window()) { invalidate(); fFresh = window()->now(); wakeAt(window()->now()); } });
}
Setup::~Setup() {
  fApp.frame().prefs.unobserve(fObs);
  if (gOpen == this) gOpen = nullptr;
}

Setup* openSetup(AppCore& app, bool first, bool unasked) {
  if (gOpen) { app.ui().raise(gOpen); return gOpen; }
  app.showArrangement(true);
  if (first) app.openExample(exampleSong());
  if (first && app.sound()) app.sound()->autoPick();  // the likely speakers and microphone, before the question comes
  auto v = std::make_unique<Setup>(app, first);
  Setup* s = v.get();
  s->fUnasked = unasked;
  gOpen = s;
  app.ui().openLayer(std::move(v), {0, 0}, false, false);
  app.ui().focus(s);
  if (!first && differing(app).empty()) s->go(0); else s->go(s->step());  // nothing to keep: the questions at once
  s->wake(app.ui().now());
  return s;
}

// ---- the parts of the app
SkRect Setup::coverRect(Cover c) const {
  const ArrangeScreen* A = fApp.arrangement();
  const SkSize W = window() ? window()->size() : SkSize{0, 0};
  if (!A) return SkRect::MakeEmpty();
  switch (c) {
    case Middle: {
      SkRect r = SkRect::MakeWH(W.width(), W.height());
      if (const SkRect t = onScreen(A->topRow()); !t.isEmpty() && t.top() < 4) r.fTop = t.bottom();  // the song tabs and the window's own buttons stay
      return r;
    }
    case Heads: { SkRect r = onScreen(A->headers()); if (!r.isEmpty()) r.outset(1, 0); return r; }
    case Top: {  // the small bar with Snap and the tools
      const BarControl* b = A->findControl("top.toolLeft");
      const View* v = b ? b->view : nullptr;
      while (v && v->parent() && v->parent()->winRect().width() < W.width() * .6f) v = v->parent();
      return onScreen(v);
    }
    case Foot: {
      SkRect r = onScreen(A->bottom());
      r.join(onScreen(fApp.devicesDock()));
      r.join(onScreen(A->mapPanel()));
      r.outset(0, 1);
      return r;
    }
    default: return SkRect::MakeEmpty();
  }
}

SkRect Setup::part() const {
  ArrangeScreen* A = fApp.arrangement();
  if (!A || fStep < 0 || fStep >= kLast) return SkRect::MakeEmpty();
  auto control = [&](const char* id) { const BarControl* b = A->findControl(id); return b ? onScreen(b->view) : SkRect::MakeEmpty(); };
  const std::string& id = now().id;
  if (id == "tracks" && A->song() && !A->song()->tracks.empty()) {
    const SkRect w = onScreen(A->headers());
    if (w.isEmpty()) return w;
    const SkRect last = A->headers()->card((int)A->song()->tracks.size() - 1);
    return SkRect::MakeLTRB(w.left(), w.top(), w.right(), std::clamp(w.top() + last.bottom(), w.top() + 40, w.bottom()));
  }
  if (id == "tools") { SkRect r = control("top.toolLeft"); r.join(control("top.toolRight")); return r; }
  if (id == "tools" && fPointed == "noteplace" && fFirst && A->pianoRoll() && A->pianoRoll()->isOpen()) return onScreen(A->pianoRoll());
  if (id == "sound") {  // the transport bar alone: all that is not taller than a bar around Play
    const BarControl* b = A->findControl("transport.play");
    const View* v = b ? b->view : nullptr;
    while (v && v->parent() && v->parent()->winRect().height() < 90) v = v->parent();
    return onScreen(v);
  }
  return SkRect::MakeEmpty();
}

SkRect Setup::later() const {
  ArrangeScreen* A = fApp.arrangement();
  if (!A || fPointed.empty() || fStep < 0 || fStep >= kLast) return SkRect::MakeEmpty();
  const Item& i = item(fPointed);
  if (i.id == "noteplace" || i.id == "browser" || i.id == "density") return SkRect::MakeEmpty();  // these stand on the thing itself
  const BarControl* b = A->findControl(i.spot.empty() ? "transport.logo" : i.spot);
  return b ? onScreen(b->view) : SkRect::MakeEmpty();
}

bool Setup::hitSelf(SkPoint p) const {  // the song tabs' row stays free: the window can be moved and closed
  const SkRect m = coverRect(Middle);
  return m.isEmpty() || p.y() >= m.top();
}

// what is covered hides the playhead and other moving lines too, but not around the button that shows through
void Setup::veils(std::vector<SkRRect>& out) const {
  const SkRect hole = later().makeOutset(2, 2);
  auto put = [&](const SkRect& r) { if (!r.isEmpty()) out.push_back(SkRRect::MakeRect(r)); };
  for (int i = 0; i < kCovers; ++i) {
    if (fCover[i].at(window()->now()) < .5f) continue;
    const SkRect r = coverRect((Cover)i);
    SkRect h = hole;
    if (later().isEmpty() || !h.intersect(r)) { put(r); continue; }
    put(SkRect::MakeLTRB(r.left(), r.top(), r.right(), h.top()));
    put(SkRect::MakeLTRB(r.left(), h.bottom(), r.right(), r.bottom()));
    put(SkRect::MakeLTRB(r.left(), h.top(), h.left(), h.bottom()));
    put(SkRect::MakeLTRB(h.right(), h.top(), r.right(), h.bottom()));
  }
}

void Setup::uncover(bool atOnce) {
  fReached = std::max(fReached, fStep);
  constexpr int at[kCovers] = {1, 1, 2, 3};
  for (int i = 0; i < kCovers; ++i) {
    const float to = fFirst && fReached < at[i] ? 1.f : 0.f;
    if (atOnce || standing()) { fCover[i].to = to; fCover[i].pend = false; fCover[i].w.jump(to); }
    else fCover[i].aim(to, .35);
  }
}

// ---- the card
// what lies in `v` goes into the card's columns; `pad` = what v's own padding takes of a column
void Setup::flowIn(View* v, float pad) {
  fFlow = v;
  fFlowPad = pad;
  v->row().wrap().alignItems(0);
}

void Setup::columns(int n) {
  fCols = n;
  fCard->width(n * kCol + (n - 1) * kColGap + 2 * kPad);
  if (fFlow == fScroll->content()) fFlow->row().wrap().alignItems(0);
  for (auto& k : fFlow->children()) k->width(k.get() == fStage ? n * kCol + (n - 1) * kColGap : kCol - fFlowPad);
  if (fFlow == fScroll->content()) return;
  // the headings and the box around the rows span every column
  for (auto& k : fScroll->content()->children()) k->width(n * kCol + (n - 1) * kColGap);
}

void Setup::addItem(View* to, const std::string& id) {
  const Item& i = item(id);
  Block* b = to->add<Block>(this, id);
  View* head = b->add<View>();
  head->row().alignItems(1).gap(8);
  head->add<Label>(i.name, 2, Label::Ink, 600)->oneLine();
  head->add<View>()->grow();
  head->add<Label>("Later: " + i.later, 1, Label::Mut)->oneLine();
  std::vector<Option> options = optionsOf(fApp, i);
  int shown = i.shown;
  if (id == "noteplace") { options.resize(2); shown = 2; }  // "as last time" is the tick under it
  Tiles* tiles = b->add<Tiles>(id, options, shown, [this, &i] { return valueOf(fApp, i); }, [this, id](const std::string& v) { chosen(id, v); });
  tiles->onPoint = [this, id](const std::string& v) {
    if (fStage) fStage->show(id, v.empty() ? valueOf(fApp, item(id)) == "last" ? "clip" : valueOf(fApp, item(id)) : v);
  };
  fTiles.push_back(tiles);
  if (id == "noteplace") {
    View* r = b->add<View>();
    r->row().alignItems(1).gap(7);
    fRemember = r->add<Toggle>(valueOf(fApp, i) == "last", [this](bool on) { chosen("noteplace", on ? "last" : "window"); });
    r->add<Label>("Remember where I wrote last", 2, Label::Lab)->oneLine();
  }
  if (id == "keys" && !lookOf(valueOf(fApp, i)).empty()) {
    View* r = b->add<View>();
    r->row().alignItems(1).gap(7);
    r->add<Toggle>(lookToo(), [this](bool on) {
      fLookAsked = on;
      wearLook(fApp.frame().prefs.text("keys.set"));
    });
    r->add<Label>("Its look and mixer too", 2, Label::Lab)->oneLine();
  }
  if (id == "output" && !fApp.sound()) addTest(b);
}

void Setup::addTest(View* to, std::function<void()> after) {
  auto said = [] { auto& l = frame::settingLive()["audio.tone"]; return l.button && l.button() == "Stop" ? std::string("Stop") : std::string("Test"); };
  Button* t = to->add<Button>(said());
  t->glows = t->menuMark = false;
  t->onClick = [this, t, said, after] {
    fApp.frame().cmds.run("audio.tone");
    t->setText(said());
    if (after && fApp.sound()) { fApp.sound()->testInput(fApp.sound()->tone()); after(); }  // the input is heard with it
  };
}

void Setup::drop(const View* in) {
  std::erase_if(fTiles, [&](const Tiles* k) {
    for (const View* p = k; p; p = p->parent()) if (p == in) return true;
    return false;
  });
}

void Setup::grown() {
  if (!window()) return;
  fFresh = window()->now();
  animate();
  invalidate();
}

void Setup::buildStep() {
  const Step& s = now();
  View* t = fScroll->content();
  if (s.id != "sound") {
    fStage = t->add<Stage>(fApp);
    fStage->show(s.items.front() == "keys" ? "keys" : s.items.front(), valueOf(fApp, item(s.items.front())));
  }
  if (s.id == "sound" && fApp.sound()) {
    fApp.sound()->findDevices(false);
    t->add<SoundCheck>(this, *fApp.sound(), [this](View* r, std::function<void()> after) { addTest(r, std::move(after)); },
                       [this](View* to) { to->gap(8); for (auto& id : now().items) addItem(to, id); })->show();
    t->add<ctl::Connected>(fApp, [this] { grown(); });  // under the audio devices: what is connected plays by itself
  } else
  for (auto& id : s.items) if (counts(fApp, item(id))) addItem(t, id);
  if (!fMore) return;
  std::vector<std::pair<std::string, std::vector<std::string>>> groups;
  for (auto& chapter : s.more)
    for (auto& ch : chapterList()) {
      if (ch.id != chapter) continue;
      std::vector<std::string> in;
      for (auto& id : ch.items) if (counts(fApp, item(id))) in.push_back(id);
      if (!in.empty()) groups.push_back({std::string(ch.id) == "mouse" && hands::current().padOnly() ? "Trackpad" : ch.name, std::move(in)});
    }
  if (groups.empty()) return;
  fChapter = std::clamp(fChapter, 0, (int)groups.size() - 1);
  View* bar = t->add<View>();
  bar->row().alignItems(1).gap(6).padding(4, 0);
  bar->add<Label>("More choices", 2, Label::Accent, 600)->oneLine();
  bar->add<View>()->grow();
  if (groups.size() > 1)
    for (int i = 0; i < (int)groups.size(); ++i) {
      Button* b = bar->add<Button>(groups[(size_t)i].first, [this, i] { fChapter = i; act(Rebuild); });
      b->glows = b->menuMark = false;
      b->setOn(i == fChapter);
    }
  for (auto& id : groups[(size_t)fChapter].second) addItem(t, id);
}

// every setting that is not as in a new app, by name: yours beside the standard one, each with its drawing and word
void Setup::buildAgain() {
  View* t = fScroll->content();
  t->add<Columns>(fCols);
  Box* list = t->add<Box>(Box::None, 3, true);
  list->padding(8, 6).gap(6);
  flowIn(list, 16);
  for (auto& id : differing(fApp)) {
    const Item& i = item(id);
    View* r = list->add<View>();
    r->row().alignItems(1).gap(8);
    r->add<Label>(i.name, 2, Label::Ink, 600)->lines(2).width(kName);
    const std::string mine = valueOf(fApp, i), theirs = defOf(i);
    std::vector<Option> two = {{mine, labelOf(fApp, i, mine), {}}, {theirs, labelOf(fApp, i, theirs), {}}};
    Tiles* k = r->add<Tiles>(id, two, 2, [this, id, mine, theirs] { return keeps(id) ? mine : theirs; },
                             [this, id, mine](const std::string& v) { keep(id, v == mine); });
    k->grow().shrink(1);
    fTiles.push_back(k);
  }
}

void Setup::buildLast() {
  Block* b = fScroll->content()->add<Block>(this, "");
  b->gap(0);
  flowIn(b, 16);
  for (auto& s : steps()) for (auto& id : s.items) if (const Item& i = item(id); counts(fApp, i)) b->add<Answer>(fApp, i);
  fScroll->content()->add<Label>("Sharing sends counts of your timing and touch, by itself while small. Never your music or name", 1, Label::Lab)->lines(2);
}

void Setup::level(const std::string& v) {
  fApp.frame().prefs.set("you.level", Json(v));
  if (v == "daw") fSignsFrom = kWho;
  go(v == "daw" ? kSigns : kKnow);  // a DAW user: what differs here first, then the questions
}

void Setup::knows(const std::string& what, bool on) {
  frame::Prefs& P = fApp.frame().prefs;
  std::string s = " " + P.text("you.knows") + " ";
  const std::string word = " " + what + " ";
  if (const size_t at = s.find(word); at != std::string::npos) s.erase(at, what.size() + 1);
  if (on) s += what;
  const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
  P.set("you.knows", Json(a == std::string::npos ? std::string() : s.substr(a, b - a + 1)));
}

void Setup::pad(int i, bool down) {
  ui::KeyPiano* K = fApp.keyPiano();
  ArrangeScreen* A = fApp.arrangement();
  if (!K || !A || i < 0 || i > 7) return;
  // kick, snare, closed hat, clap, then the toms and the open hat
  static constexpr int kDrum[8] = {36, 38, 42, 39, 41, 45, 48, 46};
  if (down) { A->selTrack = 0; K->press(9000 + i, kDrum[i], .85f, false); ++fPads; }
  else K->release(9000 + i);
}

void Setup::buildWelcome() {
  View* t = fScroll->content();
  if (fStep == kWho) {
    const std::vector<Option> three = {{"never", "Never", {}}, {"little", "A little", {}}, {"daw", "Yes, I use a DAW", {}}};
    Tiles* k = t->add<Tiles>("you.level", three, 3, [this] { return fApp.frame().prefs.text("you.level"); }, [this](const std::string& v) { level(v); });
    fTiles.push_back(k);
  } else if (fStep == kKnow) {
    t->add<Label>("Pick all that fit, or none", 1, Label::Lab)->oneLine();
    const std::string has = " " + fApp.frame().prefs.text("you.knows") + " ";
    for (auto& [id, name] : {std::pair{"play", "I play an instrument or sing"}, {"read", "I read music"}, {"tech", "I am good with computers"}, {"dj", "I DJ"}}) {
      View* r = t->add<View>();
      r->row().alignItems(1).gap(8).padding(4, 2);
      r->add<Toggle>(has.find(" " + std::string(id) + " ") != std::string::npos, [this, id = std::string(id)](bool on) { knows(id, on); });
      r->add<Label>(name, 2, Label::Ink)->oneLine();
    }
  } else if (fStep == kSigns) {
    t->add<Label>("Try them here. They work like this everywhere", 1, Label::Lab)->oneLine();
    fSigns = t->add<Signs>(*window());
  } else {
    t->add<Label>("Click the pads, or press any letter", 1, Label::Lab)->oneLine();
    t->add<Pads>(this);
    if (!fNoSound) return;
    if (fApp.sound()) addItem(t, "output");
    addTest(t);
  }
}

// the simple app (few track controls, a tool bar to see, notes in the clip), the example song kept as theirs, and round 1
void Setup::newcomer() {
  AppCore& app = fApp;
  ui::KeyPiano* K = app.keyPiano();
  if (K) for (int i = 0; i < 8; ++i) K->release(9000 + i);
  toneOff();
  choose(app, item("hdr"), "min");
  choose(app, item("picker"), "bar");
  choose(app, item("noteplace"), "clip");
  frame::AppFrame& F = app.frame();
  F.prefs.set("setup.done", Json("done"));
  gOpen = nullptr;
  app.ui().closeLayer(this);  // from here on only what is above
  F.screens.asked();
  F.cmds.run("lm.firstSound");
}

void Setup::build() {
  window()->focus(this);  // what had the keys on the card goes away
  fTiles.clear();
  fCard->clearChildren();
  const bool ask = fStep >= 0 && fStep < kLast;
  View* head = fCard->add<View>();
  head->row().alignItems(1).gap(8);
  if (fStep >= 0) head->add<Bars>(this); else head->add<Label>(welcome() ? "Welcome" : "Setup", 1, Label::Mut, 600)->oneLine();
  head->add<View>()->grow();
  head->add<Shut>([this] { act(Close); });
  View* title = fCard->add<View>();
  title->row().alignItems(1).gap(7);
  if (ask) title->add<Label>(std::to_string(fStep + 1), 1, Label::Mut, 600)->oneLine();
  title->add<Label>(ask ? now().ask : fStep == kAgain ? "Keep your settings?" : fStep == kWho ? "Made music on a computer before?" : fStep == kKnow ? "What do you already know?"
                    : fStep == kHear ? "Press a pad. Do you hear it?" : fStep == kSigns ? "Small signs to know" : "Ready", 4, Label::Ink, 600)->oneLine();
  if (fStep == kAgain) fCard->add<Label>("These differ from standard", 2, Label::Lab)->oneLine();
  fScroll = fCard->add<ScrollView>();
  fScroll->shrink(1);
  YGNodeStyleSetMinHeight(fScroll->node(), 0);
  fScroll->content()->gap(8);
  if (fByHand) {  // where the hand left it, but wholly on the screen
    const SkSize W = window()->size();
    fHand = {std::clamp(fHand.x(), 12.f, std::max(12.f, W.width() - fStands.width() - 12)), std::clamp(fHand.y(), 4.f, std::max(4.f, W.height() - fStands.height() - 4))};
  }
  fStage = nullptr;
  fSigns = nullptr;
  fRemember = nullptr;
  fCols = 1;
  fFlow = fScroll->content();
  fFlowPad = 0;
  if (ask) buildStep(); else if (fStep == kAgain) buildAgain(); else if (welcome()) buildWelcome(); else buildLast();
  columns(1);
  View* foot = fCard->add<View>();
  foot->row().alignItems(1).gap(6);
  auto button = [&](const std::string& text, Do a) {
    Button* q = foot->add<Button>(text, [this, a] { act(a); });
    q->glows = q->menuMark = false;
    return q;
  };
  auto lead = [&](const char* text, Do a) { foot->add<FaceButton>(FaceButton::Main, "", text, [this, a] { act(a); }); };
  if (welcome()) {
    if (fStep == kWho) button("Skip", Close); else if (fStep != kSigns || fSignsFrom != kLast) button("Back", Back);
    if (fStep == kHear) button("No sound", Rebuild)->onClick = [this] { fNoSound = true; act(Rebuild); };
    foot->add<View>()->grow();
    if (fStep == kKnow) lead("Next", Next);
    if (fStep == kHear) lead("I hear it", Heard);
    if (fStep == kSigns) lead(fSignsFrom == kHear ? "Start" : fSignsFrom == kLast ? "Back" : "Next", Next);
  }
  else if (fStep == kAgain) {  // opened by itself: one button and done; asked for: on to the questions
    foot->add<View>()->grow();
    if (fUnasked) lead("Done", Next); else { button("Cancel", Close); lead("Next", Next); }
  }
  else if (!ask) {
    button("Back", Back); button("Look around", Tour); button("Small signs", SeeSigns); foot->add<View>()->grow();
    // sharing what is learned (share/learned.h): a small tick beside Done that starts ticked (Ilja, 31 Dec); Done is what says yes
    foot->add<Toggle>(shareTicked(), [this](bool on) { fShare = on; });
    foot->add<Label>("Share what it learns", 1, Label::Ink)->oneLine();
    lead("Done", Finish);
  }
  else {
    if (fStep > 0) button("Back", Back); else button("Skip", Close);
    const size_t n = moreOf(fApp, now()).size();
    if (n) button(fMore ? "Fewer choices" : "More choices", More)->setOn(fMore);
    foot->add<View>()->grow();
    lead("Next", Next);
  }
  fPointed = ask ? now().items.front() : "";
  if (fStep != fCued) {
    fCued = fStep;
    fCue = Glide();
    fCue.to = 1;
    fCue.end();
    fCueAt = window()->now() + 1.1;
    wakeAt(fCueAt);
  }
  uncover(fStands.isEmpty());
  showNotes(false);
  fFresh = window()->now();
  invalidate();
  animate();
}

void Setup::showNotes(bool on) {
  PianoRoll* R = fApp.arrangement() ? fApp.arrangement()->pianoRoll() : nullptr;
  if (!fFirst || !R) return;
  if (!on) { if (R->isOpen()) R->close(); return; }
  if (!R->isOpen()) fApp.arrangement()->openPianoRoll(kExampleClip);
}

// Until the switch is touched it stands on only where the user has no colours of their own: a theme they picked stays
bool Setup::lookToo() const {
  if (fLookAsked >= 0) return fLookAsked == 1;
  const std::string theme = fApp.frame().prefs.text("look.theme");
  return theme == ui::Theme::kDefault || theme.rfind("studio-", 0) == 0;
}

// The colours, buttons and fader of a program. Switched off, or Fortuan picked: only what a program brought is taken back
void Setup::wearLook(const std::string& program) {
  frame::Prefs& P = fApp.frame().prefs;
  const std::string look = lookToo() ? lookOf(program) : std::string();
  if (!look.empty()) {
    P.set("look.theme", Json(look));
    P.set("mixer.like", Json(program));
    return;
  }
  const std::string was = P.text("mixer.like");
  if (was == "fortuan" || P.text("look.theme") != lookOf(was)) return;
  P.reset("look.theme");
  P.reset("mixer.like");
  P.reset("mixer.fader");
}

void Setup::chosen(const std::string& id, const std::string& value) {
  fPointed = id;
  const std::string was = valueOf(fApp, item(id));
  choose(fApp, item(id), value);
  if (id == "keys") {
    if (lookToo()) wearLook(value);
    act(Rebuild);
  }
  if (id == "picker" && was != value) act(Rebuild);  // what belongs to the half circle comes and goes
  if (id == "noteplace" && fFirst) { showNotes(false); showNotes(true); }
  if (id == "noteplace" && fRemember) fRemember->setOn(value == "last");
  if (fStage) fStage->show(id, value == "last" ? "clip" : value);
  fFresh = window()->now();
  animate();
  invalidate();
}

void Setup::point(const std::string& id) {
  if (id.empty() || id == fPointed) return;
  fPointed = id;
  invalidate();
}

// ---- where the card stands: beside its part, never over it
void Setup::stand() {
  // Everything at once and large (Ilja, 31 Dec 2026): more columns before anything would be cut or drawn small, and it only
  // scrolls on a screen that is too small for all of it
  const SkSize W = window()->size();
  const float k = fCard->fitScale();
  // The card is never taller than the window: the layout itself takes what is over from the questions, which scroll, so Back
  // and Next are on the screen whatever a question grows to, at once and without this being run
  if (const float most = std::floor((W.height() - 24) / k); most != fMost) { fMost = most; YGNodeStyleSetMaxHeight(fCard->node(), most); fCard->relayout(); fFresh = window()->now(); return; }
  const float chrome = fCard->frame().height() / k - fScroll->frame().height(), want = fScroll->content()->frame().height();
  const float wide = fCard->frame().width() / k;
  if (want <= 0 || wide < 10) return;
  const float availW = std::max(100.f, W.width() - 24), availH = std::max(100.f, W.height() - 24);
  const float big = std::clamp(std::min(W.width() / kBigW, W.height() / kBigH), 1.f, kMostBig);
  const float tall = availH / (chrome + want);
  if (tall < big && fCols < 3 && (int)fFlow->children().size() > fCols + (fStage ? 1 : 0) && availW / (wide + kCol + kColGap) > std::max(tall, kLeastBig)) {
    columns(fCols + 1);
    fFresh = window()->now();
    return;
  }
  const float to = std::max(kLeastBig, std::min({big, tall, availW / wide}));
  if (std::fabs(to - k) > .005f) { fCard->drawAt(to); fFresh = window()->now(); return; }
  const float high = std::min(want, std::max(80.f, fMost - chrome));  // fMost, or the layout would take off a fraction and this never rests
  if (std::fabs(fScroll->frame().height() - high) > 1.5f) { fScroll->height(high); fFresh = window()->now(); return; }
  const float w = fCard->frame().width(), h = fCard->frame().height();
  if (w < 10 || h < 10) return;
  const SkRect p = part(), top = coverRect(Middle);
  const float lo = std::max(12.f, top.top() + 8);
  auto inX = [&](float x) { return std::clamp(x, 12.f, std::max(12.f, W.width() - w - 12)); };
  auto inY = [&](float y) { return std::clamp(y, std::min(lo, std::max(4.f, W.height() - h - 12)), std::max(4.f, W.height() - h - 12)); };
  // It stays near the middle: only as far off it as keeps its part in sight, and a little towards it (Ilja, 31 Dec 2026: it
  // should not move much, but show what it is about)
  SkRect r = SkRect::MakeXYWH(inX((W.width() - w) / 2), inY((W.height() - h) / 2), w, h);
  if (!p.isEmpty()) {
    const float nx = std::clamp((p.centerX() - W.width() / 2) * .12f, -70.f, 70.f), ny = std::clamp((p.centerY() - W.height() / 2) * .12f, -50.f, 50.f);
    r = SkRect::MakeXYWH(inX(r.left() + nx), inY(r.top() + ny), w, h);
    SkRect o = r;
    if (o.intersect(p)) {
      const float gap = 2 * kGap;
      const SkRect all[4] = {SkRect::MakeXYWH(p.right() + gap, r.top(), w, h), SkRect::MakeXYWH(p.left() - gap - w, r.top(), w, h),
                             SkRect::MakeXYWH(r.left(), p.bottom() + gap, w, h), SkRect::MakeXYWH(r.left(), p.top() - gap - h, w, h)};
      const SkRect screen = SkRect::MakeLTRB(8, 4, W.width() - 8, W.height() - 8);
      float closest = 1e12f, least = o.width() * o.height();
      SkRect to = r;
      bool clear = false;
      for (auto& k : all) {
        if (!screen.contains(k)) continue;
        const float d = std::fabs(k.left() - r.left()) + std::fabs(k.top() - r.top());
        if (d < closest) { closest = d; to = k; clear = true; }
      }
      if (!clear)  // no side is free: the corner that hides least of it
        for (const SkPoint c : {SkPoint{W.width() - w - 12, lo}, SkPoint{12, lo}, SkPoint{W.width() - w - 12, W.height() - h - 12}, SkPoint{12, W.height() - h - 12}}) {
          SkRect k = SkRect::MakeXYWH(inX(c.x()), inY(c.y()), w, h), in = k;
          const float area = in.intersect(p) ? in.width() * in.height() : 0;
          if (area < least) { least = area; to = k; }
        }
      r = to;
    }
  }
  // moved by hand: it stands where it was put. Placed by the app, at a new page or size, it is all on the screen again, so its
  // buttons are never out of reach (Ilja, 31 Dec 2026)
  if (fByHand) r.offsetTo(fHand.x(), fHand.y());
  if (!fByHand) r.offsetTo(inX(r.left()), std::clamp(r.top(), 4.f, std::max(4.f, W.height() - h - 4)));
  else if (!fDrag) r.offsetTo(r.left(), std::clamp(r.top(), 4.f, std::max(4.f, W.height() - h - 4)));  // its foot, with the buttons, stays up
  r = SkRect::MakeXYWH(std::round(r.left()), std::round(r.top()), w, h);
  if (p != fPart || later() != fLater) { fPart = p; fLater = later(); invalidate(); }
  // a new place is glided to, not jumped to; under the hand and on first sight it is there at once
  const double now = window()->now();
  if (fCard->alpha <= 0 || fDrag || standing()) { fMoveX.to = r.left(); fMoveY.to = r.top(); fMoveX.end(); fMoveY.end(); }
  else { fMoveX.aim(r.left(), .45); fMoveY.aim(r.top(), .45); }
  const bool moving = fMoveX.step(now) | fMoveY.step(now);
  if (moving) { r = SkRect::MakeXYWH(std::round(fMoveX.at(now)), std::round(fMoveY.at(now)), w, h); fFresh = now; invalidate(); }
  // on its way too the foot stays on the screen: a card that just grew must not glide with Next below the edge
  if (moving && !fDrag) r.offsetTo(fByHand ? r.left() : inX(r.left()), std::clamp(r.top(), 4.f, std::max(4.f, W.height() - h - 4)));
  if (r == fStands && fCard->alpha > 0) return;
  fStands = r;
  YGNodeStyleSetPosition(fCard->node(), YGEdgeLeft, r.left());
  YGNodeStyleSetPosition(fCard->node(), YGEdgeTop, r.top());
  fCard->alpha = 1;
  fCard->relayout();
  invalidate();
}
// after every layout: a window of another size, or a card that grew or shrank by itself (devices that came), is stood anew
void Setup::cardLaid() {
  if (!window() || !fCard) return;
  const SkSize W = window()->size(), card{fCard->frame().width(), fCard->frame().height()};
  if (W == SkSize{fSeen.width(), fSeen.height()} && (fStands.isEmpty() || (std::fabs(card.width() - fStands.width()) < 1 && std::fabs(card.height() - fStands.height()) < 1))) return;
  fSeen = SkRect::MakeWH(W.width(), W.height());
  wakeAt(window()->now());
}

// the card is dragged by any part of it that is not a choice or a button
bool Setup::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Down && e.button == 0 && fStands.contains(p.x(), p.y())) {
    fDrag = true;
    fGrab = {p.x() - fStands.left(), p.y() - fStands.top()};
  } else if (e.kind == PointerEvent::Move && fDrag) {
    fByHand = true;
    const SkSize W = window()->size();
    fHand = {std::clamp(p.x() - fGrab.x(), 40 - fStands.width(), W.width() - 40), std::clamp(p.y() - fGrab.y(), 4.f, W.height() - 40)};
    stand();
  } else if (e.kind == PointerEvent::Up) {
    fDrag = false;  // it stays where the hand left it, part of it off the screen too
  }
  return e.kind == PointerEvent::Down || fDrag || e.kind == PointerEvent::Up;
}

bool Setup::tick(double t) {
  if (!fScroll) return false;
  stand();
  bool on = t - fFresh < .3;
  for (auto& g : fCover) if (g.pend || g.w.running(t)) { on = g.step(t) || on; invalidate(); }
  if (fCue.pend || fCue.w.running(t)) { on = fCue.step(t) || on; invalidate(); }
  return on;
}

void Setup::wake(double t) {
  if (fCueAt > 0 && t >= fCueAt - .001 && fDo == None) {  // the bright line has been seen: it goes quiet
    fCueAt = 0;
    fCue.aim(0, .7);
    animate();
    return;
  }
  if (fCueAt > 0) wakeAt(fCueAt);
  const Do a = fDo;
  fDo = None;
  const int to = std::exchange(fTo, kNone);
  if (to != kNone) { if (to != fStep) fChapter = 0; fMore = fMore && to == fStep; fStep = to; if (!fTiles.empty()) toneOff(); }
  switch (a) {
    case None: break;
    case Rebuild: build(); return;
    case More: fMore = !fMore; build(); return;
    case Close: end(false); return;
    case Heard:  // their first sound is made: the small signs, then round 1
      if (ui::KeyPiano* K = fApp.keyPiano()) for (int i = 0; i < 8; ++i) K->release(9000 + i);
      fSignsFrom = kHear; fStep = kSigns; build(); return;
    case SeeSigns: fSignsFrom = kLast; fStep = kSigns; build(); return;
    case Finish: shareChosen(); end(false); return;
    case Tour: shareChosen(); end(true); return;
    case Next: case Back:
      toneOff();
      if (fStep == kSigns) {
        if (a == Next && fSignsFrom == kHear) { newcomer(); return; }
        fStep = fSignsFrom == kLast ? (int)kLast : a == Next ? 0 : fSignsFrom;
        build();
        return;
      }
      if (welcome()) {
        fStep = fStep == kKnow ? (a == Next ? kHear : kWho) : kKnow;
        build();
        return;
      }
      if (fStep == kAgain) {
        frame::AppFrame& F = fApp.frame();
        std::vector<std::string> back;
        for (auto& id : differing(fApp)) if (!keeps(id)) back.push_back(id);
        if (!back.empty() && !frame::SettingsBackups(F.prefs, F.info.product.empty() ? F.info.version : F.info.product).keep("before Set up again", (long long)std::time(nullptr))) {
          fApp.ui().notify("The backup could not be saved, so nothing was reset", 3);
          return;
        }
        for (auto& id : back) putBack(fApp, item(id));
        if ((!keeps("output") || !keeps("input")) && fApp.sound()) fApp.sound()->autoPick(true);
        fBackTo.clear();
        if (fUnasked) { end(false); return; }
      }
      fStep = std::clamp(fStep + (a == Next ? 1 : -1), 0, (int)kLast);
      fMore = false;
      fChapter = 0;
      build();
      return;
  }
  fFresh = t;
  animate();
}

void Setup::toneOff() {
  if (fApp.sound() && fApp.sound()->tone()) fApp.sound()->testInput(false);
  auto& l = frame::settingLive()["audio.tone"];
  if (l.button && l.button() == "Stop") fApp.frame().cmds.run("audio.tone");
}

// Ticked from the start until the card was once answered; after that it shows what was chosen
bool Setup::shareTicked() const {
  if (fShare >= 0) return fShare == 1;
  const frame::Prefs& P = fApp.frame().prefs;
  const std::string how = P.text("share.how");
  return how == "always" || (how != "never" && !P.flag("share.chosen"));
}

void Setup::shareChosen() {
  frame::Prefs& P = fApp.frame().prefs;
  const bool on = shareTicked(), never = P.text("share.how") == "never";
  P.set("share.how", Json(std::string(on ? "always" : never ? "never" : "ask")));
  P.set("share.chosen", Json(true));
}

void Setup::end(bool tour) {
  AppCore& app = fApp;
  const bool first = fFirst, early = fStep != kLast && fStep != kAgain, unasked = fUnasked;
  toneOff();
  showNotes(false);
  frame::AppFrame& F = app.frame();
  F.prefs.set("setup.done", Json("done"));
  gOpen = nullptr;
  app.ui().closeLayer(this);  // from here on only what is above
  if (first) {
    app.newDefault();  // in place of the example
    if (early) app.ui().notify("Help > Set Up Again brings it back", 0);
    if (!tour && F.prefs.flag("general.startScreen")) F.cmds.run("file.start");
  }
  if (!early && !unasked) F.screens.asked();  // "Not sure" is an answer too
  if (tour) F.cmds.run("help.tour");
  else if (first && !early && F.prefs.text("you.level") == "daw") F.cmds.run("help.coming");  // their door (lessons/coming.h)
}

bool Setup::key(const KeyEvent& e) {
  if (e.key == Key::Escape) { act(Close); return true; }
  if (fStep == kHear) {  // any letter or number plays a pad
    if (const int p = ui::kp::placeOf(e); p > 0 && !(e.mods & (kCmd | kCtrl | kAlt))) { if (!e.repeat) pad(p % 8, e.down); return true; }
  }
  if (e.key == Key::Enter) { if (!welcome()) act(fStep == kLast ? Finish : Next); else if (fStep == kKnow || fStep == kSigns) act(Next); return true; }
  return !(e.mods & (kCmd | kCtrl));  // the song under it gets no keys; quitting, the size and the like still work
}

// ---- over the app, under the card
void Setup::paint(SkCanvas* c, const Ctx& x) {
  const Theme& t = x.th;
  const SkRect p = part(), l = later(), all = coverRect(Middle);
  auto around = [](const SkRect& r, float by) { const SkRect o = r.makeOutset(by, by); return SkRRect::MakeRectXY(o, 3, 3); };
  c->save();
  c->clipRect(all);
  if (!l.isEmpty()) c->clipRRect(around(l, 2), SkClipOp::kDifference, true);  // the button of later shows through
  if (!p.isEmpty()) c->clipRRect(around(p, 4), SkClipOp::kDifference, true);  // the part is always seen, also a note window over what is still covered
  for (int i = 0; i < kCovers; ++i)
    if (const float k = fCover[i].at(x.now); k > .004f)
      c->drawRect(coverRect((Cover)i), fillOf(withAlpha(t.bg, k)));
  if (!p.isEmpty()) c->drawRect(all, fillOf(withAlpha(SK_ColorBLACK, t.light ? .14f : .28f)));
  c->restore();
  const SkRect card = fCard->frame();
  if (fCard->alpha <= 0) return;
  if (!p.isEmpty()) {
    const float cue = fCue.at(x.now);
    const SkColor col = withAlpha(t.accent, .45f + .55f * cue);
    const float wide = 1.5f + 2 * cue;
    c->drawRRect(around(p, 4), lineOf(col, wide));
    SkRect in = card, q = p.makeOutset(4, 4);
    if (!in.intersect(q)) {
      SkPathBuilder b;
      pathTo(b, card, {card.centerX(), std::clamp(card.top() + 48, card.top(), card.bottom())}, q);
      c->drawPath(b.detach(), lineOf(col, wide));
    }
  }
  if (!l.isEmpty()) {
    SkRect in = card, q = l.makeOutset(2, 2);
    c->drawRRect(around(l, 2), lineOf(withAlpha(t.ink, .8f), 1.2f));
    if (!in.intersect(q)) {
      float y = card.centerY();
      for (Tiles* k : fTiles) if (k->item() == fPointed) y = std::clamp(k->winRect().top() - 12, card.top() + 20, card.bottom() - 20);
      SkPathBuilder b;
      pathTo(b, card, {card.centerX(), y}, q);
      SkPaint d = lineOf(withAlpha(t.ink, .55f), 1.1f);
      const SkScalar iv[2] = {3, 4};
      d.setPathEffect(SkDashPathEffect::Make(SkSpan<const SkScalar>(iv, 2), 0));
      c->drawPath(b.detach(), d);
    }
  }
}

// ---- the commands, and the first start
void install(AppCore& app) {
  frame::AppFrame& F = app.frame();
  F.prefs.define("setup.done", Json(""));  // "open" = begun, "done" = finished or skipped
  F.prefs.define("you.level", Json(""));  // made music on a computer before: "never", "little", "daw"
  F.prefs.define("you.knows", Json(""));  // words of "play read tech dj"
  F.prefs.define("you.corner", Json(false));  // right-clicked a button with a corner mark once: the hint line stops saying what it means
  AppCore* ap = &app;
  ui::cornerHint = F.prefs.flag("you.corner") ? "" : hands::current().padOnly() ? "Two-finger click: menu" : "Right-click: menu";
  ui::cornerLearned = [ap] { ap->frame().prefs.set("you.corner", Json(true)); };
  frame::CommandDef d;
  d.id = "help.setup";
  d.title = "Set up again…";
  d.group = "Help";
  d.keywords = "setup first start welcome wizard questions default shortcuts theme tools";
  d.run = [ap] { if (!gOpen) openSetup(*ap, false); };
  F.cmds.add(std::move(d));
  F.firstSetup = [ap] {
    frame::Prefs& P = ap->frame().prefs;
    const std::string s = P.text("setup.done");
    if (s == "done" || (s != "open" && !ap->frame().newcomer())) return false;  // somebody who has the app already is not asked
    P.set("setup.done", Json("open"));
    openSetup(*ap, true)->go(Setup::kWho);
    if (View* v = rest::findSheet("first")) ap->ui().raise(v);  // Fortuan OS asks for the keyboard and the place first
    return true;
  };
  // somebody who has the app already sees what differs from a new app once, on keeping it; nothing differs: nothing opens
  F.seeSetupOnce = [ap] {
    frame::Prefs& P = ap->frame().prefs;
    if (P.text("setup.done") != "" || ap->frame().newcomer()) return false;
    P.set("setup.done", Json("done"));
    if (differing(*ap).empty()) return false;
    openSetup(*ap, false, true);
    return true;
  };
}

}  // namespace fn::setup
