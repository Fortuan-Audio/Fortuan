// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "touchbar/bar.h"

#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "ctl/model.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::tbar {
using ui::fillP;
namespace {
constexpr SkColor kOnAir = 0xffe5322d, kPlays = 0xff3fbf6b, kWarns = 0xffffc233, kOnLit = 0xff101113;  // colour: black glass in every theme
constexpr const char* kLiveSign = "LIVE";     // the sign of Live, its words and colour (kOnAir) in this one place
constexpr double kUnlock = 1;                 // seconds a finger holds the lock to open it, and the sign of Live for Escape
constexpr float kRound = 3;
constexpr SkColor kDead = 0xff4f535b;         // colour: a sign that does nothing while the lock is shut
constexpr double kOften = 1 / 60.0;       // pictures a second at most: the strip shows no more
constexpr double kListStays = 6;         // seconds without a finger, then the page has its place back
constexpr double kStays = 0.35;           // a finger that stays this long on volume or a light opens its slider
constexpr float kMoves = 3;               // points: a finger that went this far slides
constexpr float kLine = 240;              // the slider's length
constexpr float kSteps = 16;              // from dark to full, as on a Mac

void sun(SkCanvas* c, float x, float y, float r) {
  c->drawCircle(x, y, r * 0.5f, fillP(kSign));
  SkPaint p = ui::lineP(kSign, 1.4f);
  p.setAntiAlias(true);
  for (int i = 0; i < 8; ++i) {
    const float a = (float)i * 0.7853982f, dx = std::cos(a), dy = std::sin(a);
    c->drawLine(x + dx * r * 0.78f, y + dy * r * 0.78f, x + dx * r * 1.15f, y + dy * r * 1.15f, p);
  }
}
void keyLight(SkCanvas* c, float x, float y, float r) {  // a key with its light over it
  SkPaint p = ui::lineP(kSign, 1.4f);
  p.setAntiAlias(true);
  c->drawRect(SkRect::MakeXYWH(x - r, y + r * 0.35f, r * 2, r * 0.55f), fillP(kSign));
  for (int i = -1; i <= 1; ++i) c->drawLine((float)i * r * 0.5f + x, y, (float)i * r * 0.95f + x, y - r * 0.8f, p);
}
void speaker(SkCanvas* c, float x, float y, int waves) {
  SkPathBuilder b;
  b.moveTo(x - 7, y - 2.5f).lineTo(x - 4, y - 2.5f).lineTo(x, y - 6).lineTo(x, y + 6).lineTo(x - 4, y + 2.5f).lineTo(x - 7, y + 2.5f).close();
  c->drawPath(b.detach(), fillP(kSign));
  SkPaint p = ui::lineP(kSign, 1.4f);
  p.setAntiAlias(true);
  for (int i = 0; i < waves; ++i) { const float r = 3.5f + 3.2f * (float)i; c->drawArc(SkRect::MakeLTRB(x + 1 - r, y - r, x + 1 + r, y + r), -45, 90, false, p); }
}
void sign(SkCanvas* c, float x, float y, bool plus) {
  c->drawRect(SkRect::MakeXYWH(x - 3.5f, y - 0.75f, 7, 1.5f), fillP(kQuiet));
  if (plus) c->drawRect(SkRect::MakeXYWH(x - 0.75f, y - 3.5f, 1.5f, 7), fillP(kQuiet));
}
void lampSign(SkCanvas* c, int which, float x, float y, float v) {  // 0 volume, 1 the screen, 2 the keys
  if (which == 0) speaker(c, x - 2, y, v <= 0 ? 0 : v < 0.5f ? 1 : 2);
  else if (which == 1) sun(c, x, y, 6);
  else keyLight(c, x, y, 7);
}
void padlock(SkCanvas* c, float x, float y, bool shut, SkColor col) {
  SkPaint p = ui::lineP(col, 1.6f);
  p.setAntiAlias(true);
  const float up = shut ? 0 : 5;  // an open one: the bow stands beside the body
  c->drawArc(SkRect::MakeLTRB(x - 3.5f + up, y - 7.5f, x + 3.5f + up, y - 0.5f), 180, 180, false, p);
  c->drawLine(x - 3.5f + up, y - 4, x - 3.5f + up, y - 1, p);
  if (shut) c->drawLine(x + 3.5f, y - 4, x + 3.5f, y - 1, p);
  c->drawRect(SkRect::MakeLTRB(x - 6, y - 1, x + 6, y + 7), fillP(col));
}
void cross(SkCanvas* c, float x, float y) {
  SkPaint p = ui::lineP(kSign, 1.6f);
  p.setAntiAlias(true);
  c->drawLine(x - 4.5f, y - 4.5f, x + 4.5f, y + 4.5f, p);
  c->drawLine(x + 4.5f, y - 4.5f, x - 4.5f, y + 4.5f, p);
}
}  // namespace

void face(SkCanvas* c, const SkRect& r, bool down) { c->drawRRect(SkRRect::MakeRectXY(r, kRound, kRound), fillP(down ? kFaceDown : kFace)); }
void word(SkCanvas* c, const ui::Ctx& x, const std::string& s, float px, float height, float size, SkColor col) {
  ui::textAt(c, x, s, px - ui::textW(x, s, size) / 2, height / 2 + size * 0.36f, size, col);
}

class Bar::Wake : public ui::View {
 public:
  Bar* b = nullptr;
  void wake(double) override { if (b) { b->fWakeAt = 0; b->frame(); } }
};

Bar::Bar(ui::Window& w, App a, std::unique_ptr<Strip> s, std::function<void()> wake)
    : fWin(w), fApp(std::move(a)), fStrip(std::move(s)), fWake(std::make_unique<Wake>()), fPlain(fStrip->plain()) {
  fWake->b = this;
  fApp.cue = std::make_shared<Cue>();
  fPage = makePage(fKind, fApp);
  fStrip->tell = std::move(wake);
  fStrip->start();
}
Bar::~Bar() {
  fPage.reset();   // a note that sounds ends
  fStrip.reset();  // its thread is gone before what it calls
  fWin.forget(fWake.get());
}

double Bar::now() const { return fWin.now(); }
void Bar::later(double t) {
  if (fWakeAt && fWakeAt <= t) return;
  fWin.wakeAt(fWake.get(), fWakeAt = t);
}

// what Fn brings: the things of Fortuan that have no button on the keyboard itself, and in Live the ones for the stage
const std::vector<Bar::Doing>& Bar::doings(bool live) {
  static const std::vector<Doing> kWork{{"edit.undo", "Undo"}, {"edit.redo", "Redo"}, {"project.save", "Save"}, {"transport.loop", "Loop"},
                                        {"transport.metronome", "Metronome"}, {"transport.tapTempo", "Tap"}, {"transport.capture", "Capture"},
                                        {"clip.split", "Split"}, {"clip.duplicate", "Duplicate"}, {"clip.quantize16", "Quantize"}, {"view.follow", "Follow"}};
  static const std::vector<Doing> kStage{{"live.prev", "Part Before"}, {"live.next", "Next Part"}, {"live.cancel", "Stay"}, {"live.fill", "Fill"},
                                         {"live.hold", "Hold Track"}, {"live.release", "Let Go"}, {"transport.metronome", "Metronome"},
                                         {"transport.tapTempo", "Tap"}, {"transport.panic", "Stop Sound"}};
  return live ? kStage : kWork;
}
std::string Bar::words(int what) const {
  if (what >= Do) return doings(fLive)[(size_t)(what - Do)].name;
  if (what >= Pick) return pageName((Kind)(what - Pick));
  if (what >= F1) return "F" + std::to_string(what - F1 + 1);
  return what == Esc ? "esc" : what == FKeys ? "F1\u2013F12" : what == Tools ? "Commands" : what == Left ? fLeft : what == LiveSign ? kLiveSign : "";
}
bool Bar::lit(int what) const {
  if (what >= Do) return fApp.m->commandOn(doings(fLive)[(size_t)(what - Do)].id);
  if (what >= Pick) return what - Pick == (int)fKind;
  return what == Play ? fApp.arr->playing() : what == Record ? fApp.recording && fApp.recording() : what == Lock && fLocked;
}

float Bar::left() const { return !fPlain ? kEscW + kGap : fLive && !fSigned ? kLiveW + kGap : 0; }
float Bar::right() const { return fWide - (fLive ? kMoreW + kGap : 0) - (float)lamps() * (kLampW + kGap) - (counts() ? kLeftW + kGap : 0); }
int Bar::fits(float w) const { return std::clamp((int)((w + kGap) / (62 + kGap)), 1, (int)doings(fLive).size()); }
SkRect Bar::room() const {
  return SkRect::MakeLTRB(left() + 3 * (kMoreW + kGap), 0, right(), kHigh);
}

std::vector<Bar::Button> Bar::buttons() const {
  std::vector<Button> v;
  if (left() > 0) v.push_back({fLive ? LiveSign : Esc, SkRect::MakeWH(left() - kGap, kHigh)});  // no Esc in Live: holding the sign is one
  float l = left();
  const auto add = [&](int what, float w) { v.push_back({what, SkRect::MakeXYWH(l, 0, w, kHigh)}); l += w + kGap; };
  const auto row = [&](int first, int n, float to) { const float w = (to - l - (float)(n - 1) * kGap) / (float)n; for (int i = 0; i < n; ++i) add(first + i, w); };
  if (fFn && fKeys) { row(F1, 12, fWide); return v; }
  add(Play, kMoreW);
  add(Record, kMoreW);
  if (fFn) {
    const int n = fits(fWide - l - 62 - kGap);
    const float last = fWide - (fWide - l + kGap) / (float)(n + 1) + kGap;
    row(Do, n, last - kGap);
    add(FKeys, fWide - l);
    return v;
  }
  add(Pages, kMoreW);
  if (fList) {
    const float to = room().right(), more = fPlain ? 74 + kGap : 0;
    row(Pick, kKinds, to - more);
    if (fPlain) add(Tools, to - l);
  } else if (fTools) row(Do, fits(right() - l), right());
  if (counts()) v.push_back({Left, SkRect::MakeXYWH(right() + kGap, 0, kLeftW, kHigh)});
  if (fLive) v.push_back({Lock, SkRect::MakeXYWH(right() + kGap + (counts() ? kLeftW + kGap : 0), 0, kMoreW, kHigh)});
  if (fPlain) return v;
  float x = fWide - (float)lamps() * (kLampW + kGap) + kGap;
  for (int w : {Volume, Screen, Keys}) {
    if (w != Volume && !fStrip->has(w == Screen ? Light::Screen : Light::Keys)) continue;
    v.push_back({w, SkRect::MakeXYWH(x, 0, kLampW, kHigh)});
    x += kLampW + kGap;
  }
  return v;
}

// ============================================================================================ volume and the two lights
float Bar::level(int what) const { return what == Volume ? (fApp.volume ? (float)fApp.volume() : 1) : fStrip->level(what == Screen ? Light::Screen : Light::Keys); }
void Bar::setLevel(int what, float v) {
  v = std::clamp(v, 0.f, 1.f);
  if (what != Volume) fStrip->setLevel(what == Screen ? Light::Screen : Light::Keys, v);
  else if (fApp.setVolume) fApp.setVolume(v);
}
void Bar::open(int what, int finger, float px) {
  const float at = std::clamp(px, 8.f, fWide - 12), v = std::clamp(level(what), 0.f, 1.f);
  fSlide = {finger, what == Volume ? -1 : (int)(what == Screen ? Light::Screen : Light::Keys), at * fScale, v, (at - v * kLine) * fScale,
            std::max(at + 1, std::min(at + (1 - v) * kLine, fWide - 8)) * fScale, (float)fSurf->height(), fScale};
  fSlideX = px * fScale;
  fSlideOf = what;
  fSliding = true;
  fTheirs = fStrip->slide(&fSlide);
  again(over());
}
void Bar::shut() {
  if (!fSliding) return;
  again(over());
  fSliding = false;
  fStrip->slide(nullptr);
}
SkRect Bar::over() const {
  return SkRect::MakeLTRB(std::min(fSlide.left / fScale - 34, fWide - (float)lamps() * (kLampW + kGap) + kGap) - kGap, 0, fWide, kHigh);
}

// ============================================================================================ what is drawn
uint64_t Bar::look(const Button& b) const {
  uint64_t h = 1469598103934665603ull;
  const auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
  mix((uint64_t)std::lround(b.r.left() * 4));
  mix((uint64_t)lit(b.what) * 2 + dead(b.what));
  for (auto& [id, t] : fOn) if (t.what == b.what) mix(lamp(b.what) ? 2 + (t.x0 >= b.r.centerX()) : 1);
  if (lamp(b.what)) mix((uint64_t)std::lround(level(b.what) * (b.r.width() - 2 * kRound) * fScale));
  if (b.what == Left) { mix(fWaits); for (char c : fLeft) mix((uint8_t)c); }
  if (const double t = b.what == Lock ? fLockT : b.what == LiveSign ? fSignT : 0) mix((uint64_t)std::lround((now() - t) / kUnlock * b.r.width() * fScale) + 1);
  return h;
}
void Bar::again(const SkRect& r) {
  SkIRect px = SkRect::MakeLTRB(r.left() * fScale, r.top() * fScale, r.right() * fScale, r.bottom() * fScale).roundOut();
  if (fSurf && px.intersect(SkIRect::MakeWH(fSurf->width(), fSurf->height()))) fDirty.op(px, SkRegion::kUnion_Op);
}
bool Bar::dirtyAt(const SkRect& r) const {
  return fDirty.intersects(SkRect::MakeLTRB(r.left() * fScale, 0, r.right() * fScale, kHigh * fScale).makeOutset(1, 1).roundOut());
}

void Bar::button(SkCanvas* c, const ui::Ctx& x, const Button& b) {
  const bool down = std::any_of(fOn.begin(), fOn.end(), [&](auto& t) { return t.second.what == b.what; });
  const float mx = b.r.centerX(), my = b.r.centerY();
  const bool on = lit(b.what);
  const SkColor ink = dead(b.what) ? kDead : on && b.what != Play && b.what != Record ? kOnLit : kSign;
  if (b.what == LiveSign || (on && b.what != Play && b.what != Record))
    c->drawRRect(SkRRect::MakeRectXY(b.r, kRound, kRound), fillP(b.what == LiveSign ? kOnAir : b.what == Lock ? kWarns : x.th.accent));
  else if (b.what != Left) face(c, b.r, down && !lamp(b.what));
  switch (b.what) {
    case Play: {
      SkPathBuilder t;
      t.moveTo(mx - 5, my - 7).lineTo(mx + 7, my).lineTo(mx - 5, my + 7).close();
      SkPaint p = fillP(dead(Play) ? kDead : on ? kPlays : kSign);
      p.setAntiAlias(true);
      c->drawPath(t.detach(), p);
      break;
    }
    case Record: { SkPaint p = fillP(dead(Record) ? kDead : on ? kOnAir : kSign); p.setAntiAlias(true); c->drawCircle(mx, my, 6, p); break; }
    case Pages:
      if (fList) { cross(c, mx, my); break; }
      for (int i = -1; i <= 1; ++i) c->drawRect(SkRect::MakeXYWH(mx - 3.5f + (float)i * 10, my - 5, 7, 10), fillP(ink));
      break;
    case Lock:
      padlock(c, mx, my, fLocked, ink);
      if (fLockT) c->drawRect(SkRect::MakeXYWH(b.r.left(), kHigh - 3, b.r.width() * (float)std::clamp((now() - fLockT) / kUnlock, 0.0, 1.0), 3), fillP(kOnLit));
      break;
    case Volume: case Screen: case Keys: {
      for (auto& [id, t] : fOn) {  // the half that is touched
        if (t.what != b.what) continue;
        c->save();
        c->clipRect(t.x0 < mx ? SkRect::MakeLTRB(b.r.left(), 0, mx, kHigh) : SkRect::MakeLTRB(mx, 0, b.r.right(), kHigh));
        face(c, b.r, true);
        c->restore();
      }
      const float v = std::clamp(level(b.what), 0.f, 1.f), l = b.r.left() + kRound, w = b.r.width() - 2 * kRound;
      sign(c, b.r.left() + 12, my - 1, false);
      sign(c, b.r.right() - 12, my - 1, true);
      lampSign(c, b.what - Volume, mx, my - 1, v);
      c->drawRect(SkRect::MakeXYWH(l, kHigh - 3, w, 1.5f), fillP(kGroove));
      c->drawRect(SkRect::MakeXYWH(l, kHigh - 3, std::round(w * v * fScale) / fScale, 1.5f), fillP(kSign));
      break;
    }
    default: {
      const std::string s = words(b.what);
      const float w = ui::textW(x, s, 13);
      word(c, x, s, mx, kHigh, std::min(13.f, 13 * (b.r.width() - 6) / std::max(1.f, w)), b.what == LiveSign ? SK_ColorWHITE : b.what == Left && fWaits ? kWarns : ink);
      if (b.what == LiveSign && fSignT) c->drawRect(SkRect::MakeXYWH(b.r.left(), kHigh - 3, b.r.width() * (float)std::clamp((now() - fSignT) / kUnlock, 0.0, 1.0), 3), fillP(kSign));
    }
  }
}

void Bar::draw() {
  SkCanvas* c = fSurf->getCanvas();
  c->save();
  c->clipRegion(fDirty);
  c->clear(SK_ColorBLACK);
  if (!fDark) {
    c->scale(fScale, fScale);
    const ui::Ctx x{fWin.theme(), fWin.text(), fWin.now()};
    if (!fFn && !fList && !fTools && dirtyAt(room())) {
      c->save();
      c->clipRect(room());
      fPage->paint(c, x, room(), fScale);
      c->restore();
    }
    for (const Button& b : buttons()) if (dirtyAt(b.r)) button(c, x, b);
    if (fSliding && dirtyAt(over())) {
      const SkRect q = over();
      c->drawRect(q, fillP(SK_ColorBLACK));
      face(c, SkRect::MakeLTRB(q.left() + kGap, 0, q.right(), kHigh), false);
      lampSign(c, fSlideOf - Volume, q.left() + kGap + 16, kHigh / 2, fSlide.value(fSlideX));
      c->resetMatrix();
      fSlide.paint(c, fSlideX);
    }
  }
  c->restore();
  SkPixmap pm;
  if (fSurf->peekPixels(&pm)) fStrip->show(pm, fDirty);
  fDirty.setEmpty();
}

void Bar::go(Kind k) {
  if (k == fKind) return;
  for (auto it = fOn.begin(); it != fOn.end();) {
    if (it->second.what != ThePage) { ++it; continue; }
    fPage->touch(it->first, it->second.x, it->second.y, Page::Lost);
    it->second.what = None;
    ++it;
  }
  fPage = makePage(fKind = k, fApp);
  fAll = true;
}

// the page goes with what the person works at, but never away under a finger
void Bar::follow() {
  const bool live = isLive(fApp);
  if (live != fLive) {
    fLive = live;
    fLocked = false;
    fLockT = fSignT = 0;
    fAll = true;
    fStrip->sign(live ? kLiveSign : nullptr, kOnAir);
    if (fFn) forget();  // other buttons stand in the Fn row
  }
  if (const bool s = fStrip->signShown(); s != fSigned) fSigned = s, fAll = true;
  if (std::any_of(fOn.begin(), fOn.end(), [](auto& t) { return t.second.what == ThePage; })) return;
  const Kind k = live || fApp.arr->stageWin ? Kind::Stage : fApp.place ? fApp.place() : Kind::Song;
  if (k == fWant) return;
  fWant = k;
  fList = fTools = false;
  fAll = true;
  go(k);
}

SkRect Bar::where(const std::string& name) const {
  for (const Button& b : buttons()) {
    const std::string w = b.what == Play ? "Play" : b.what == Record ? "Record" : b.what == Pages ? "Pages" : b.what == Lock ? "Lock" : b.what == Volume ? "Volume" : b.what == Screen ? "Screen" : b.what == Keys ? "Keys" : words(b.what);
    if (w == name) return b.r;
  }
  return SkRect::MakeEmpty();
}

void Bar::frame() {
  stepCue(fApp);
  const SkISize size = fStrip->size();
  if (size.isEmpty()) { forget(); fSurf.reset(); return; }
  const double t = now();
  if (const int n = fStrip->connection(); !fSurf || n != fCount || fSurf->imageInfo().dimensions() != size) {
    fCount = n;
    fPressable.clear();
    fSurf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(size, SkColorSpace::MakeSRGB()));
    if (!fSurf) return;
    fScale = (float)size.height() / kHigh;
    fWide = (float)size.width() / fScale;
    fFn = false;
    fAll = true;
    fDrawn = -1;  // the glass is empty: this one doesn't wait
  }
  follow();
  for (auto& [id, o] : fOn) {
    if (!lamp(o.what) || fSliding) continue;
    if (t >= o.t + kStays - 1e-6) { open(o.what, id, o.x); break; }
    later(o.t + kStays);
  }
  if (fSignT) {
    if (t - fSignT >= kUnlock - 1e-6) fStrip->key(kEsc), fSignT = 0;
    else later(t + kOften);
  }
  if (fLockT) {
    if (t - fLockT >= kUnlock - 1e-6) fLocked = false, fLockT = 0;
    else later(t + kOften);
  }
  if (fList && fOn.empty() && t >= fListT + kListStays) fList = false, fAll = true;
  if (fList) later(fListT + kListStays);
  if (!fNow && t >= fDrawn && t - fDrawn < kOften - 1e-3) { later(fDrawn + kOften); return; }
  if (!fDark && counts()) {
    bool waits = false;
    if (std::string s = leftWords(fApp, waits); s != fLeft || waits != fWaits) fLeft = std::move(s), fWaits = waits;
  }
  if (!fDark) {
    for (const Button& b : buttons()) {
      if (fSliding && b.r.left() >= over().left()) continue;  // behind the slider
      uint64_t& was = fLooks[b.what];
      if (const uint64_t h = look(b); h != was) was = h, again(b.r.makeOutset(1, 0));
    }
  }
  pressables();
  if (!fDark && !fFn && !fList && !fTools) {
    const SkRect page = room();
    // Send button feedback first when it can be drawn without touching the page.
    if (fNow && !fAll && !fPageTouched && !fDirty.isEmpty() && !dirtyAt(page)) later(t + kOften);
    else {
      if (const SkRect p = fPage->changed(page, fScale, t, fAll); !p.isEmpty()) again(p);
      if (const double d = fPage->due()) later(std::max(d, t + kOften));
    }
  }
  if (fAll) again(SkRect::MakeWH(fWide, kHigh));
  fAll = fNow = fPageTouched = false;
  if (fDirty.isEmpty()) return;
  fDrawn = t;
  draw();
}

// The buttons a finger lights, so that the strip can do it before the window has heard of the finger
void Bar::pressables() {
  std::vector<SkIRect> r;
  if (!fDark)
    for (const Button& b : buttons())
      if (b.what != Left && b.what != LiveSign && !lamp(b.what) && !dead(b.what) && !(fSliding && b.r.left() >= over().left()))
        r.push_back(SkRect::MakeLTRB(b.r.left() * fScale, b.r.top() * fScale, b.r.right() * fScale, b.r.bottom() * fScale).roundIn());
  if (r != fPressable) fStrip->pressable(fPressable = std::move(r));
}
std::vector<std::string> Bar::report() const { return fStrip->report(); }

// ============================================================================================ what is touched
void Bar::pump() {
  for (Input in; fStrip->take(in);) put(in);
  if (const bool d = fStrip->dark(); d != fToldDark) {  // only when it changes: a touch lights the strip before the screen is back
    fDark = fToldDark = d;
    fAll = true;
    forget();
  }
  frame();
}

void Bar::forget() {
  for (auto& [id, t] : fOn) if (t.what == ThePage) fPage->touch(id, t.x, t.y, Page::Lost);
  fOn.clear();
  fLockT = fSignT = 0;
  shut();
}

void Bar::put(const Input& in) {
  if (!fSurf) return;
  const double t = now();
  fNow = true;  // the picture under a finger waits for nothing
  follow();
  if (const bool fnKey = in.fn && !fLocked; fnKey != fFn) {
    fFn = fnKey;
    fKeys = fList = false;
    forget();
    fAll = true;
    fSwallow = !in.down.empty();  // these fingers came down on what is not there any more
  }
  if (!in.down.empty() && fApp.used && t - fUsed > 1) fUsed = t, fApp.used();
  if (fDark && !in.down.empty()) {  // the first touch only brings the picture back
    fDark = false;
    fAll = fSwallow = true;
  }
  if (in.down.empty()) fSwallow = false;
  if (fSwallow) return;
  for (auto it = fOn.begin(); it != fOn.end();) {  // the ones that were lifted
    const bool there = std::any_of(in.down.begin(), in.down.end(), [&](const Finger& f) { return f.id == it->first; });
    if (there) { ++it; continue; }
    const auto [id, was] = *it;
    const int what = was.what;
    it = fOn.erase(it);
    if (what == ThePage) {
      fPageTouched = true;
      fPage->touch(id, was.x, was.y, Page::Up);
    }
    if (what == Lock) fLockT = 0;
    if (what == LiveSign) fSignT = 0;
    if (!lamp(what)) continue;
    if (fSliding && fSlide.finger == id) shut();
    else if (!fSliding) {
      for (const Button& b : buttons())  // a short touch: one step
        if (b.what == what) setLevel(what, (std::round(level(what) * kSteps) + (was.x0 < b.r.centerX() ? -1.f : 1.f)) / kSteps);
    }
  }
  for (const Finger& f : in.down) {
    const float px = f.x / fScale, y = f.y / fScale / kHigh;
    if (auto it = fOn.find(f.id); it != fOn.end()) {
      if (it->second.x == px && it->second.y == y) continue;
      it->second.x = px;
      it->second.y = y;
      if (it->second.what == ThePage) {
        fPageTouched = true;
        fPage->touch(f.id, px, y, Page::Move);
      }
      if (!lamp(it->second.what)) continue;
      if (!fSliding && std::fabs(px - it->second.x0) > kMoves) open(it->second.what, f.id, it->second.x0);
      if (!fSliding || fSlide.finger != f.id) continue;
      if (!fTheirs) {
        const SkIRect q = fSlide.between(fSlideX, f.x);
        again(SkRect::MakeLTRB((float)q.left() / fScale, 0, (float)q.right() / fScale, kHigh));
      }
      fSlideX = f.x;
      if (!fTheirs || fSlideOf == Volume) setLevel(fSlideOf, fSlide.value(f.x));
      continue;
    }
    int what = None;
    for (const Button& b : buttons()) if (px >= b.r.left() - kGap / 2 && px < b.r.right() + kGap / 2) what = b.what;
    if (dead(what)) what = None;
    if (fSliding && px >= over().left()) { fOn[f.id] = {None, px, y, px, t}; continue; }
    if (!what && !fFn && !fList && !fTools && !fLocked && px >= room().left() && px < room().right()) what = ThePage;
    if (what == ThePage && !fPage->many() && std::any_of(fOn.begin(), fOn.end(), [](auto& o) { return o.second.what == ThePage; })) what = None;  // a second finger does nothing
    fOn[f.id] = {what, px, y, px, t};
    if (what == ThePage) {
      fPageTouched = true;
      fPage->touch(f.id, px, y, Page::Down);
    } else if (what) press(what, px);
  }
  if (fList) fListT = t;
}

void Bar::press(int what, float px) {
  switch (what) {
    case Esc: fStrip->key(kEsc); break;
    case Volume: case Screen: case Keys: break;  // what it does is known when the finger slides, stays or comes up
    case LiveSign: fSignT = now(); break;
    case Play: fApp.m->runCommand("transport.play"); break;
    case Record: fApp.m->runCommand("transport.record"); break;
    case Pages: fList = !fList; fTools = false; fAll = true; fListT = now(); break;
    case Lock: if (fLocked) fLockT = now(); else fLocked = fAll = true, fList = false; break;
    case Tools: fList = false; fTools = fAll = fSwallow = true; break;  // the finger is over the last command now
    case FKeys: fKeys = fAll = fSwallow = true; break;  // this finger is over F12 now: it has to come up first
    default:
      if (what >= Do) fApp.m->runCommand(doings(fLive)[(size_t)(what - Do)].id);
      else if (what >= Pick) { go((Kind)(what - Pick)); fList = false; fAll = true; }
      else if (what >= F1) fStrip->key(kF[what - F1]);
  }
}

}  // namespace fn::tbar
