// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/scale_lab.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "arrange/song_grid.h"
#include "core/safe_text.h"
#include "core/ui/menu_icons.h"
#include "core/ui/sharp.h"
#include "core/ui/sharp_hand.h"
#include "core/ui/widgets.h"
#include "core/ui/win_tab.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkSurface.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;
namespace {

constexpr const char* kVotes = "scalelab.votes";  // {"IC":[{"c":"IC1","size":1.85}, ...], ...}; c "" = not sure; "DL" = the old dial question, decided 30 Dec 2026

struct Look { Sharp s; float grid = 18; };
struct Opt { const char *code, *name; void (*put)(Look&); };
// a question; `after` = it is only asked when that question was answered with one of those codes ("" = not sure)
struct Ask { const char *id, *name, *text; std::vector<Opt> o; bool moves = false; const char* after = nullptr; std::vector<std::string> codes = {}; const char* like = nullptr; };

const std::vector<Ask>& asks() {
  static const std::vector<Ask> v = {
      {"IC", "Icons", "Which icons look sharpest?", {{"IC1", "Fitted", [](Look& l) { l.s.icons = true; }}, {"IC3", "Enlarged", [](Look& l) { l.s.icons = false; }}}},
      {"IW", "Icon lines", "How thick should icon lines be?", {{"IW1", "Thin", [](Look& l) { l.s.iconLine = -1; }}, {"IW2", "Medium", [](Look& l) { l.s.iconLine = 0; }}, {"IW3", "Bold", [](Look& l) { l.s.iconLine = 1; }}}},
      {"LN", "Thin lines", "How thick should thin lines be?", {{"LN1", "One pixel", [](Look& l) { l.s.line = 0; }}, {"LN3", "Two pixels", [](Look& l) { l.s.line = 2; }}}},
      {"GV", "Grid", "How clear should grid lines be?", {{"GV1", "Faint", [](Look& l) { l.grid = 18; }}, {"GV0", "Medium", [](Look& l) { l.grid = 30; }}, {"GV2", "Clear", [](Look& l) { l.grid = 60; }}}},
      {"WV", "Wave", "How should a wave end?", {{"WV1", "Sharp", [](Look& l) { l.s.wave = true; }}, {"WV2", "Soft", [](Look& l) { l.s.wave = false; }}}},
      {"DH", "Dials", "Which dial hands look best?", {{"DH1", "Softer", [](Look& l) { l.s.hand = 1.4f; }}, {"DH2", "Balanced", [](Look& l) { l.s.hand = 2; }}, {"DH3", "Harder", [](Look& l) { l.s.hand = 3; }}}, true},
      {"MX", "Scrolling", "How should song move?", {{"MV2", "Whole pixels", [](Look& l) { l.s.scroll = true, l.s.detail = false; }}, {"MV4", "Mix", [](Look& l) { l.s.scroll = l.s.detail = true; }}, {"MV3", "In between", [](Look& l) { l.s.scroll = l.s.detail = false; }}}, true},
      // follow-ups: only where the choices can really be told apart, and only what the pick before left open. `like` = whose example
      {"GF", "Faint grid", "How faint should grid lines be?", {{"GF1", "Fainter", [](Look& l) { l.grid = 10; }}, {"GF2", "Faint", [](Look& l) { l.grid = 18; }}, {"GF3", "Less faint", [](Look& l) { l.grid = 24; }}}, false, "GV", {"GV1"}, "GV"},
      {"GC", "Clear grid", "How clear should grid lines be?", {{"GC1", "Less clear", [](Look& l) { l.grid = 44; }}, {"GC2", "Clear", [](Look& l) { l.grid = 60; }}, {"GC3", "Clearer", [](Look& l) { l.grid = 85; }}}, false, "GV", {"GV2"}, "GV"},
      {"IX", "Icon lines", "Only these two: which is better?", {{"IX1", "Thin", [](Look& l) { l.s.iconLine = -1; }}, {"IX2", "Bold", [](Look& l) { l.s.iconLine = 1; }}}, false, "IW", {""}, "IW"},
      {"DX", "Dials", "Only these two: which is better?", {{"DX1", "Softer", [](Look& l) { l.s.hand = 1.4f; }}, {"DX2", "Harder", [](Look& l) { l.s.hand = 3; }}}, true, "DH", {""}, "DH"},
  };
  return v;
}
// What Ilja picked in the preview on 30 Dec 2026, three times each, all the same. It counts as answered, so the Lab begins with
// what is new; "Go through it again" asks these too.
const char* pickedBefore(const std::string& id) {
  static constexpr std::pair<const char*, const char*> k[] = {{"IC", "IC1"}, {"IW", "IW1"}, {"LN", "LN1"}, {"GV", "GV1"}, {"WV", "WV1"}};
  for (auto& [q, code] : k) if (id == q) return code;
  return nullptr;
}
const Ask* askOf(const std::string& id) {
  for (auto& a : asks()) if (id == a.id) return &a;
  return nullptr;
}
bool aGrid(const Ask& a) { return a.id[0] == 'G'; }
bool asked(const Prefs& p, const Ask& a) {  // whether this question is asked at all, after the picks so far
  if (!a.after) return true;
  const ScaleVotes v = scaleVotes(p, a.after);
  return v.votes && std::find(a.codes.begin(), a.codes.end(), v.last) != a.codes.end();
}
bool answered(const Prefs& p, const Ask& a) { return scaleVotes(p, a.id).votes > (int)p.get("scalelab.from").getNum(a.id); }
std::vector<int> openAsks(const Prefs& p) {
  std::vector<int> r;
  for (size_t i = 0; i < asks().size(); ++i) if (asked(p, asks()[i]) && !answered(p, asks()[i])) r.push_back((int)i);
  return r;
}
Look picked(const Prefs& p) {
  Look l;
  l.grid = (float)p.number("look.gridBright");
  for (auto& a : asks()) {
    if (aGrid(a) || !asked(p, a)) continue;  // the grid has its own setting, which can also be moved by hand
    const std::string b = scaleVotes(p, a.id).best;
    for (auto& o : a.o) if (b == o.code) o.put(l);
  }
  return l;
}
void use(const Look& l) { sharp = l.s; songGridLook.bright = l.grid; }

// ---- the examples, drawn in device pixels with the app's own rules; k = device pixels a point
constexpr SkColor kBack = 0xff17191c;   // colour: the examples stay the same in every theme, so rounds can be compared
constexpr SkColor kInk = 0xffe8eaed;    // colour: as above
constexpr SkColor kClip = 0xff2f63c9;   // colour: as above
constexpr SkColor kSound = 0xff0b6d86;  // colour: as above
constexpr SkColor kWave = 0xffb5e9ff;   // colour: as above
constexpr SkColor kRing = 0xff43474e;   // colour: as above
constexpr SkColor kValue = 0xffff9f43;  // colour: as above
SkPaint paintOf(SkColor c, bool aa = false) { SkPaint p; p.setColor(c); p.setAntiAlias(aa); return p; }

float loud(double at) {  // a wave: a hit on every beat that dies away
  const double q = at - std::floor(at);
  return float(0.12 + 0.84 * std::exp(-5 * q)) * float(0.75 + 0.25 * std::sin(at * 91.7) * std::sin(at * 37.1));
}
void drawWave(SkCanvas* c, float x, float y, float w, float h, double from, double perPx, SkColor col, bool crisp) {
  SkPathBuilder b;
  const int n = (int)w;
  if (crisp && sharp.detail) {  // a column a pixel with hard sides, its top and bottom where the sound really is
    b.moveTo(x, y + h / 2);
    for (int i = 0; i < n; ++i) { const float v = y + h / 2 - h / 2 * loud(from + i * perPx); b.lineTo(x + i, v); b.lineTo(x + i + 1, v); }
    for (int i = n - 1; i >= 0; --i) { const float v = y + h / 2 + h / 2 * loud(from + i * perPx); b.lineTo(x + i + 1, v); b.lineTo(x + i, v); }
    b.close();
    c->drawPath(b.detach(), paintOf(col, true));
    return;
  }
  for (int i = 0; i <= n; ++i) { const SkPoint p{x + i, y + h / 2 - h / 2 * loud(from + i * perPx)}; i ? b.lineTo(p) : b.moveTo(p); }
  for (int i = n; i >= 0; --i) b.lineTo({x + i, y + h / 2 + h / 2 * loud(from + i * perPx)});
  b.close();
  c->drawPath(b.detach(), paintOf(col, !crisp));
}
void example(SkCanvas* c, const std::string& q, const Look& l, float k, float W, float H, double t) {
  const Sharp was = sharp;
  sharp = l.s;
  c->clear(kBack);
  const float mid = std::round(H / 2);
  auto grid = [&](float shift, float alpha) {
    const float step = 11.3f * k, w = hairline();
    int i = (int)std::floor(shift / step);
    for (float x = i * step - shift; x < W; x += step, ++i) c->drawRect(SkRect::MakeXYWH(l.s.scroll ? std::round(x) : x, 0, w, H), paintOf(SkColorSetA(SK_ColorWHITE, U8CPU(std::min(1.f, alpha * (i % 4 == 0 ? 2.4f : 1)) * 255)), !l.s.scroll));
  };
  if (q == "IC" || q == "IW") {
    c->save();
    c->scale(k, k);
    float x = 13;
    for (const char* n : {"scissors", "paste", "bin", "minus", "plus", "back", "eye", "split", "folder", "note", "loop", "grid", "sliders", "lock", "window", "copy", "find", "target", "save", "keys"}) {
      if (x * k > W + 10 * k) break;
      drawGlyph(c, glyphNamed(n), {x, H / k / 2}, kInk, 16);
      x += 23;
    }
    c->restore();
  } else if (q == "LN" || q == "GV") {
    grid(0, l.grid / 50 * 0.3f);
    const float w = hairline(), y = std::round(H * 0.3f), h = std::round(H * 0.45f), x0 = std::round(std::min(26 * k, W * 0.2f)), x1 = std::round(W * 0.8f);
    c->drawRect(SkRect::MakeLTRB(x0, y, x1, y + h), paintOf(kClip));
    for (float x = x0 + 22.6f * k; x < x1; x += 22.6f * k) c->drawRect(SkRect::MakeXYWH(std::round(x), y, w, h), paintOf(0x55000000));
    c->drawRect(SkRect::MakeXYWH(x0, y + std::round(h / 2), x1 - x0, w), paintOf(0xaaffffff));
    c->drawRect(SkRect::MakeXYWH(0, H - std::round(5 * k), W, w), paintOf(0x50ffffff));
  } else if (q == "WV") {
    c->drawRect(SkRect::MakeXYWH(0, 0, W, H), paintOf(kSound));
    drawWave(c, 0, std::round(H * 0.08f), W, std::round(H * 0.84f), 0.7, 1 / (46.0 * k), kWave, l.s.wave);
  } else if (q == "DH") {
    // real dials at 30 points: each turns for a second, then stands still for three
    const float r = 12.6f * k, w = 1.8f * k;
    int n = 0;
    for (float x = 19 * k; x < W + r; x += 36 * k, ++n) {
      const SkPoint hub = handHub(c, {x, mid}, w);
      const double at = t / 4 + n * 0.23, turn = std::floor(at), part = std::min(1.0, (at - turn) * 4);
      auto stop = [&](double i) { return 135 + 270 * float(0.5 + 0.46 * std::sin(i * 2.4 + n * 1.3)); };
      const float ease = float(part * part * (3 - 2 * part)), rest = (float)std::clamp((at - turn) * 4 - 1.05, 0.0, 0.12) / 0.12f;
      const float free = stop(turn) + (stop(turn + 1) - stop(turn)) * ease, a = free + (handPlace(free) - free) * rest;
      SkPaint p = paintOf(kRing, true);
      p.setStyle(SkPaint::kStroke_Style);
      p.setStrokeWidth(w);
      p.setStrokeCap(SkPaint::kRound_Cap);
      const SkRect box = SkRect::MakeLTRB(hub.x() - r, hub.y() - r, hub.x() + r, hub.y() + r);
      c->drawArc(box, 135, 270, false, p);
      p.setColor(kValue);
      c->drawArc(box, 135, a - 135, false, p);
      drawHand(c, hub, a, 4 * k, 8.5f * k, w, kInk, kBack, rest >= 1);
    }
  } else {  // MX
    const float shift = float(std::fmod(t * 9 * k, 45.2 * 40 * k)), at = l.s.scroll ? std::round(shift) : shift;
    grid(at, 0.14f);
    const float y = std::round(H * 0.18f), h = std::round(H * 0.64f);
    for (float x = 0; x < W + at; x += 90.4f * k) {
      const float a = l.s.scroll ? std::round(x) - at : x - at, b = a + std::round(80 * k);
      if (b < 0 || a > W) continue;
      c->drawRect(SkRect::MakeLTRB(a, y, b, y + h), paintOf(kClip, !l.s.scroll));
      c->save();
      c->translate(a, 0);
      drawWave(c, 0, y + std::round(2 * k), b - a, h - std::round(4 * k), 0, 1 / (22.6 * k), kWave, l.s.scroll);
      c->restore();
    }
  }
  sharp = was;
}

// ---- one answer: the real pixels on top, the same enlarged under them
class Card : public View {
 public:
  Card(const Ask& a, const Opt& o, const Look& l, float size) : fA(a), fO(o), fL(l), fSize(size) {
    height(kH).minWidth(0);
    grow();
    YGNodeStyleSetFlexBasis(node(), 0);
    cursor = Cursor::Point;
  }
  static constexpr float kH = 236;
  std::function<void()> onPick;
  std::function<void(bool)> onLook;
  bool chosen = false;
  const Opt& opt() const { return fO; }
  std::string describe() const override { return fO.name; }
  bool canFocus() const override { return true; }
  bool enterPresses() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Enter && e.key != Key::Space) return false;
    if (onPick) onPick();
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { if (onPick) onPick(); return true; }
    return false;
  }
  void hoverChanged() override { if (onLook) onLook(hovered()); invalidate(); }
  void laidOut() override { if (fA.moves) animate(); }
  bool tick(double) override { invalidate(SkRect::MakeLTRB(1, 1, bounds().width() - 1, kH - 28)); return fA.moves; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const float dev = pixelScale(), W = std::floor((bounds().width() - 2) * dev), small = std::round(52 * dev), z = std::max(3.f, std::round(3.4f * dev)), big = std::round((kH - 84) * dev);
    c->drawRect(bounds(), paintOf(x.th.panel2));
    if (W > 8) {
      const float k = std::max(0.75f, std::round(dev * fSize * 8) / 8);  // the interface size now, and other sizes in later rounds
      SkMatrix m = c->getTotalMatrix();
      const float X = std::round(m.getTranslateX() + m.getScaleX()), Y = std::round(m.getTranslateY() + m.getScaleY());
      auto put = [&](float w, float h, float at, float zoom) {
        auto s = SkSurfaces::Raster(SkImageInfo::MakeN32Premul((int)w, (int)h));
        if (!s) return;
        example(s->getCanvas(), fA.like ? fA.like : fA.id, fL, k, w, h, x.now);
        c->save();
        c->clipRect(SkRect::MakeXYWH(1, 1, bounds().width() - 2, kH - 28));
        c->setMatrix(SkMatrix::Translate(X, Y + at));
        c->drawImageRect(s->makeImageSnapshot(), SkRect::MakeWH(std::ceil(w) * zoom, std::ceil(h) * zoom), SkSamplingOptions(SkFilterMode::kNearest));
        c->restore();
      };
      put(W, small, 0, 1);
      put(std::ceil(W / z), std::ceil(big / z), small + std::round(4 * dev), z);
    }
    SkPaint e = paintOf(chosen ? x.th.ink : hovered() ? x.th.mut : x.th.line, true);
    e.setStyle(SkPaint::kStroke_Style);
    e.setStrokeWidth(chosen ? 2 : 1);
    c->drawRect(bounds().makeInset(chosen ? 1 : 0.5f, chosen ? 1 : 0.5f), e);
    fn::utf8::draw(c, fO.name, 10, kH - 9, x.text.inter(600, 12.5f), paintOf(x.th.ink, true));
  }

 private:
  const Ask& fA;
  const Opt& fO;
  Look fL;
  float fSize;
};

// ---- five centimetres on the glass
class RulerView : public View {
 public:
  explicit RulerView(std::function<double()> mm) : fMm(std::move(mm)) { height(kH); alignSelf(3); }
  static constexpr float kH = 58;
  std::string describe() const override { return "Ruler"; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const double q = fMm();  // device pixels a millimetre
    const float dev = pixelScale();
    const SkMatrix m = c->getTotalMatrix();
    const float X = std::round(m.getTranslateX() + 8 * dev), Y = std::round(m.getTranslateY());
    c->drawRect(bounds(), paintOf(x.th.display));
    c->save();
    c->clipRect(bounds());
    c->setMatrix(SkMatrix::Translate(X, Y));
    const float right = bounds().width() * dev - 16 * dev;
    for (int i = 0; std::round(i * q) <= right; ++i)
      c->drawRect(SkRect::MakeXYWH((float)std::round(i * q), 0, 1, std::round((i % 10 == 0 ? 30 : i % 5 == 0 ? 22 : 14) * dev)), paintOf(x.th.ink));
    c->drawRect(SkRect::MakeXYWH(0, 0, (float)std::round(50 * q) + 1, std::round(4 * dev)), paintOf(x.th.ink));
    c->restore();
    for (int i = 0; ; ++i) {
      const float at = 8 + float(std::round(i * 10 * q)) / dev + 4;
      if (at + 22 > bounds().width()) break;
      fn::utf8::draw(c, std::to_string(i), at, 45, x.text.inter(i == 5 ? 700 : 500, 12), paintOf(x.th.ink, true));
    }
  }

 private:
  std::function<double()> fMm;
};

class ScaleLab : public Box {
 public:
  ScaleLab(AppFrame& f, Host& h, Window& w) : Box(Box::Panel2, 8, true), fF(f), fHost(h), fW(w) {
    width(fWide).padding(14).gap(10);
    outset = 14;
    dimsUnder = false;
    winId = "scalelab";
    View* top = add<View>();
    top->row().alignItems(1).gap(6);
    fTabs[0] = top->add<Button>("Picks", [this] { show(0); });
    fTabs[1] = top->add<Button>("Ruler and size", [this] { show(1); });
    top->add<View>()->grow();
    addWinTab(this, top, "Scaling Lab");
    fBody = add<View>();
    fBody->gap(10);
    fTab = f.prefs.get("scalelab.fits." + screen()).isNull() ? 1 : 0;  // the ruler first on a screen that was not measured yet
    fNow = nextAsk();
    fill();
  }
  ~ScaleLab() override { use(picked(fF.prefs)); fW.invalidateAll(); }
  void fitTo(SkSize s) override { if (const float w = std::min(760.f, s.width() - 16); w != fWide) width(fWide = w); }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }
  void wake(double) override {
    if (fPending.empty()) return;
    fPending.clear();
    fNow = fNext >= 0 ? fNext : nextAsk();
    fNext = -1;
    fill();
  }

 private:
  std::string screen() const { const std::string n = fHost.displayName(); return n.empty() ? "screen" : n; }
  float device() const { return fW.devicePixels(); }  // device pixels a point at 100 %
  double mm() const {  // device pixels a millimetre: Ilja's own ruler, else what the screen says, else a guess
    if (const double v = fF.prefs.number("scalelab.mm." + screen()); v > 0) return v;
    if (const double v = fHost.pixelsPerMm(); v > 0) return v;
    return 110 / 25.4 * device();
  }
  int nextAsk() const { const std::vector<int> o = openAsks(fF.prefs); return o.empty() ? -1 : o[0]; }  // -1 = done
  void show(int t) { fPending.clear(); fTab = t; fill(); }
  void look(const Look& l) { use(l); fW.invalidateAll(); }

  void fill() {
    for (int i = 0; i < 2; ++i) fTabs[i]->setOn(i == fTab);
    fCards.clear();
    fBody->clearChildren();
    look(picked(fF.prefs));
    fTab ? ruler() : picks();
    relayout();
  }
  void picks() {
    const std::vector<int> open = openAsks(fF.prefs);
    if (fNow < 0) { done(); return; }
    const Ask& a = asks()[(size_t)fNow];
    const ScaleVotes v = scaleVotes(fF.prefs, a.id);
    View* head = fBody->add<View>();
    head->row().alignItems(1).gap(8).wrap();
    head->add<Label>(a.text, 4, Label::Ink, 600);
    head->add<View>()->grow();
    head->add<Label>(answered(fF.prefs, a) ? "Picked before" : open.size() == 1 ? "Last question" : std::to_string(open.size()) + " questions left", 2, Label::Mut)->oneLine();
    View* row = fBody->add<View>();
    row->row().gap(8);
    // gone through again: another size and another order, so a pick is not only right for one example
    static constexpr float kSizes[] = {1, 1.25f, 0.8f, 1.5f, 0.67f};
    const size_t n = a.o.size();
    for (size_t i = 0; i < n; ++i) {
      const Opt& o = a.o[(i + (size_t)v.votes) % n];
      Look l = picked(fF.prefs);
      o.put(l);
      Card* c = row->add<Card>(a, o, l, kSizes[v.votes % 5]);
      c->onLook = [this, l](bool on) { if (fPending.empty()) look(on ? l : picked(fF.prefs)); };
      c->onPick = [this, &a, &o] { pick(a, o.code); };
      fCards.push_back(c);
    }
    View* foot = fBody->add<View>();
    foot->row().alignItems(1).gap(6).wrap();
    Label* say = foot->add<Label>("Point at one: all of Fortuan shows it. Press to pick.", 1, Label::Mut);
    say->grow().shrink(1);
    if (fBack >= 0) foot->add<Button>("Back", [this] { fNext = std::exchange(fBack, -1); fPending = "go"; wakeAt(fW.now()); });
    foot->add<Button>("Not sure", [this, &a] { pick(a, ""); });
    fNote = fBody->add<TextField>(fF.prefs.get("scalelab.notes").get(a.id), "Say something about this", 300);
    fNote->onChange = [this, id = std::string(a.id)](const std::string& t) {
      Json n = fF.prefs.get("scalelab.notes");
      if (n.type != Json::Obj) n = Json::object();
      n.set(id, Json(t));
      fF.prefs.set("scalelab.notes", std::move(n));
    };
    saved();
    list();
  }
  void saved() { fBody->add<Label>("Picks and words are saved by themselves, nothing to copy. Claude reads them on the Mac mini.", 1, Label::Mut); }
  // every question was answered: it ends here, until there are new ones
  void done() {
    fBody->add<Label>("Done. No questions left", 4, Label::Ink, 600);
    fBody->add<Label>("Your picks are in use everywhere. New questions come with an update.", 1, Label::Mut);
    saved();
    View* row = fBody->add<View>();
    row->row();
    row->add<Button>("Go through it again", [this] {
      Json from = Json::object();
      for (const Ask& a : asks()) from.set(a.id, Json((double)scaleVotes(fF.prefs, a.id).votes));
      fF.prefs.set("scalelab.from", std::move(from));
      fBack = fNext = -1;
      fPending = "go";
      wakeAt(fW.now());
    });
    list();
  }
  void list() {  // any question again
    View* all = fBody->add<View>();
    all->row().gap(6).wrap();
    for (size_t i = 0; i < asks().size(); ++i) {
      if (!asked(fF.prefs, asks()[i])) continue;
      const bool ok = answered(fF.prefs, asks()[i]);
      Button* b = all->add<Button>(std::string(ok ? "\u2713 " : "") + asks()[i].name, [this, i] { fNext = (int)i; fPending = "go"; wakeAt(fW.now()); });
      b->setOn((int)i == fNow);
      b->tip = ok ? "Pick it again" : "Not picked yet";
    }
  }
  void pick(const Ask& a, const std::string& code) {
    if (!fPending.empty()) return;
    fPending = "pick";
    fNext = -1;
    scaleVote(fF.prefs, a.id, code, fW.zoom());
    for (Card* c : fCards) if (c->chosen = code == c->opt().code; c->chosen) c->invalidate();
    fBack = fNow;
    if (openAsks(fF.prefs).empty()) fF.prefs.set("scalelab.done", Json(fF.prefs.number("scalelab.done") + 1));  // what waits for it sees the end
    if (aGrid(a))
      for (auto& o : a.o) if (code == o.code) { Look l; o.put(l); fF.prefs.set("look.gridBright", Json((double)l.grid)); }
    look(picked(fF.prefs));
    wakeAt(fW.now() + 0.45);
  }

  void ruler() {
    fBody->add<Label>("Lay your ruler on screen", 4, Label::Ink, 600);
    RulerView* r = fBody->add<RulerView>([this] { return mm(); });
    fBody->add<Label>("Its 0 mark goes on this 0. The thick line has to be 5 cm long.", 1, Label::Mut);
    View* row = fBody->add<View>();
    row->row().alignItems(1).gap(6).wrap();
    auto size = [this, r](double px) {  // px = how much the five centimetres change
      fF.prefs.set("scalelab.mm." + screen(), Json(std::clamp(mm() + px / 50, 1.0, 40.0)));
      r->invalidate();
    };
    row->add<Button>("Much shorter", [size] { size(-5); });
    row->add<Button>("Shorter", [size] { size(-1); });
    row->add<Button>("Longer", [size] { size(1); });
    row->add<Button>("Much longer", [size] { size(5); });
    fFits = row->add<Button>("It matches", [this] {
      fF.prefs.set("scalelab.mm." + screen(), Json(mm()));
      fF.prefs.set("scalelab.fits." + screen(), Json(true));
      fFits->setOn(true);
    });
    fFits->setOn(fF.prefs.flag("scalelab.fits." + screen()));
    fBody->add<Label>("Interface size", 4, Label::Ink, 600);
    View* z = fBody->add<View>();
    z->row().alignItems(1).gap(6).wrap();
    z->add<Button>("Smaller", [this] { step(-1); });
    z->add<Button>("Bigger", [this] { step(1); });
    fSay = z->add<Label>("", 2, Label::Lab);
    fSay->shrink(1);
    say();
  }
  // a step is an eighth of a pixel a point: eight points are always a whole number of pixels, so equal parts stay equal
  void step(int d) {
    const float dev = device(), k = fW.zoom() * dev * 8, to = d > 0 ? std::floor(k + 1.001f) : std::ceil(k - 1.001f), z = to / 8 / dev;
    if (z < Window::kZoomMin || z > Window::kZoomMax) return;
    fF.prefs.set("look.zoom", Json((double)z));
    say();
  }
  void say() {
    char b[120];
    const float k = fW.zoom() * device();
    std::snprintf(b, sizeof b, "%.4g %%. A 30 point button is %.1f mm high%s", fW.zoom() * 100, 30 * k / mm(), std::fabs(k * 8 - std::round(k * 8)) < 0.01f ? ", on whole pixels" : "");
    fSay->setText(b);
  }

  AppFrame& fF;
  Host& fHost;
  Window& fW;
  Button* fTabs[2] = {};
  Button* fFits = nullptr;
  Label* fSay = nullptr;
  View* fBody = nullptr;
  std::vector<Card*> fCards;
  std::string fPending;
  int fTab = 0, fNow = 0, fNext = -1, fBack = -1;
  TextField* fNote = nullptr;
  float fWide = 760;
};

}  // namespace

ScaleVotes scaleVotes(const Prefs& p, const std::string& q) {
  ScaleVotes r;
  const Ask* a = askOf(q);
  if (!a) return r;
  if (const char* c = pickedBefore(q)) { r.best = r.last = c; r.votes = 1; }
  const Json all = p.get(kVotes);
  const Json* l = all.find(q);
  if (!l) return r;
  r.votes += (int)l->a.size();
  for (auto& v : l->a) {
    r.last = v.get("c");
    for (auto& o : a->o) if (r.last == o.code) r.best = r.last;
  }
  return r;
}

void scaleVote(Prefs& p, const std::string& q, const std::string& code, double size) {
  Json all = p.get(kVotes);
  if (all.type != Json::Obj) all = Json::object();
  Json l = all.find(q) ? *all.find(q) : Json::array();
  Json v = Json::object();
  v.set("c", Json(code)).set("size", Json(size));
  l.push(std::move(v));
  if (l.a.size() > 60) l.a.erase(l.a.begin());
  all.set(q, std::move(l));
  p.set(kVotes, std::move(all));
}

int scaleOpen(const Prefs& p) { return (int)openAsks(p).size(); }

void applyScalePicks(const Prefs& p) { sharp = picked(p).s; }

void openScaleLab(AppFrame& f, Host& host, Window& w) {
  for (View* v : w.layers()) if (v->winId == "scalelab") return;
  if (f.labs) f.labs->note("scalelab", "opened");
  w.openLayer(std::make_unique<ScaleLab>(f, host, w), {std::max(8.f, w.size().width() - 776), std::max(8.f, w.size().height() * 0.42f)}, false, false);
}

void addScaleLab(AppFrame& f, Host& host, Window& w) {
  applyScalePicks(f.prefs);
  CommandDef d;
  d.id = "view.scaleLab"; d.title = "Scaling Lab…"; d.group = "Developer"; d.keywords = "ruler size sharp pixel centimetre developer picks";
  d.run = [&f, &host, &w] { openScaleLab(f, host, w); };
  f.cmds.add(std::move(d));
}
}  // namespace fn::frame
