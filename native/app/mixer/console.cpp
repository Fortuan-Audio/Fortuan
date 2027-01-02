// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Mixer's Console look, as Ilja picked it on 23 Dec 2026 (docs/native-ui/mixer.md, "The Console").
// A channel on the slate ground, top to bottom: its name as a solid key in its colour, the picture, the effects as tiles,
// the sends, the output, the pan screen, the level as a slim column with a plain line as the fader's cap, the volume as a
// number under it, and M / S / record. No card around a channel: groups are thin outlines (StripsArea, mixer.cpp).
//
// The same rules as the rest of the Mixer: one view paints the whole channel, only the level, the stereo pictures and
// the turn-down bar are child views drawn by the window's one meter pass. Nothing here owns a timer (cpu-rules.md).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "arrange/arrange.h"
#include "core/ui/materials.h"
#include "devices/pictures.h"
#include "devices/song_link.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkDashPathEffect.h"
#include "mixer/fader_looks.h"
#include "mixer/mixer.h"
#include "mixer/pic_view.h"
#include "mixer/strip_draw.h"

namespace fn::ui {
using namespace strip;

namespace {
constexpr float kIn = 2;         // the key and the rows stand this far in from the channel's edge
constexpr float kOpenBoxMin = 64;  // the opened effects' box shows at least two names and + effect
constexpr float kMinFader = 84;  // the level keeps this height: the other parts leave first
constexpr float kGoodFader = 150;  // and this one before the effects show more than three rows
constexpr float kPeakRoom = 13;  // the highest peak as a small number over the level

// dark text on a key, light text when the user gave the track a very dark colour
SkColor keyInk(SkColor c) {
  const float l = (0.299f * SkColorGetR(c) + 0.587f * SkColorGetG(c) + 0.114f * SkColorGetB(c)) / 255;
  return l < 0.28f ? 0xffeceef2 : kKeyInk;
}

// a channel's colour as writing on the slate: a very dark colour is lifted (on a light page a pale one is deepened)
SkColor readable(SkColor c, const Theme& th) {
  const float l = (0.299f * SkColorGetR(c) + 0.587f * SkColorGetG(c) + 0.114f * SkColorGetB(c)) / 255;
  if (th.light) return l > 0.45f ? mix(c, SK_ColorBLACK, 0.6f) : c;
  return l < 0.35f ? mix(c, SK_ColorWHITE, 0.55f) : c;
}

// An effect tile's small picture: what kind of effect it is, as one line. 15 x 8 points.
void fxGlyph(SkCanvas* c, const std::string& ty, const SkRect& r, SkColor ink) {
  static const char* const kCurve[] = {"eq", "filter", "afilt", "comb", "reson", "imager", "spec", "detail"};
  static const char* const kKnee[] = {"comp", "glue", "mlim", "slim", "limit", "ott", "mband", "deess", "loud", "trans"};
  static const char* const kDip[] = {"side", "duck"};
  static const char* const kEcho[] = {"ech", "delay", "tdelay", "vdelay", "bdelay", "etape", "sdly", "abac", "colib", "pcard", "serp", "chop", "loopr"};
  static const char* const kTail[] = {"reverb", "conv", "hall", "clouds", "bhole", "blur", "tstop", "ceiba"};
  static const char* const kBend[] = {"drive", "clip", "crush", "dbus", "sat", "bsig", "obsid", "heat", "wear"};
  static const char* const kWave[] = {"chorus", "phaser", "shaper", "fshift", "ftvs", "ftms", "ftsf", "ftrot", "prism", "tide", "move", "widen"};
  auto in = [&](const char* const* a, size_t n) { for (size_t i = 0; i < n; ++i) if (ty == a[i]) return true; return false; };
  const float x = r.left(), y = r.top(), w = r.width(), h = r.height();
  SkPathBuilder p;
  if (in(kCurve, std::size(kCurve))) {
    p.moveTo(x, y + h * .6f).cubicTo(x + w * .2f, y + h * .6f, x + w * .25f, y + h * .15f, x + w * .4f, y + h * .3f);
    p.cubicTo(x + w * .55f, y + h * .45f, x + w * .6f, y + h * .9f, x + w * .75f, y + h * .5f);
    p.cubicTo(x + w * .86f, y + h * .2f, x + w * .92f, y + h * .35f, x + w, y + h * .35f);
  } else if (in(kKnee, std::size(kKnee))) {
    p.moveTo(x, y + h).lineTo(x + w * .5f, y + h * .4f).lineTo(x + w, y + h * .22f);
  } else if (in(kDip, std::size(kDip))) {
    p.moveTo(x, y + h * .2f).lineTo(x + w * .2f, y + h * .2f).lineTo(x + w * .28f, y + h * .9f).quadTo(x + w * .6f, y + h * .2f, x + w, y + h * .2f);
  } else if (ty == "gate") {
    p.moveTo(x, y + h * .9f).lineTo(x + w * .3f, y + h * .9f).lineTo(x + w * .3f, y + h * .15f).lineTo(x + w * .7f, y + h * .15f);
    p.lineTo(x + w * .7f, y + h * .9f).lineTo(x + w, y + h * .9f);
  } else if (in(kEcho, std::size(kEcho))) {
    const float at[4] = {.1f, .4f, .65f, .88f}, top[4] = {.1f, .35f, .55f, .72f};
    for (int i = 0; i < 4; ++i) p.moveTo(x + w * at[i], y + h).lineTo(x + w * at[i], y + h * top[i]);
  } else if (in(kTail, std::size(kTail))) {
    p.moveTo(x, y + h).lineTo(x + w * .12f, y + h * .1f).quadTo(x + w * .3f, y + h * .9f, x + w, y + h * .95f);
  } else if (in(kBend, std::size(kBend))) {
    p.moveTo(x, y + h * .85f).cubicTo(x + w * .4f, y + h * .85f, x + w * .4f, y + h * .15f, x + w, y + h * .15f);
  } else if (in(kWave, std::size(kWave))) {
    p.moveTo(x, y + h * .5f).cubicTo(x + w * .17f, y - h * .3f, x + w * .33f, y - h * .3f, x + w * .5f, y + h * .5f);
    p.cubicTo(x + w * .67f, y + h * 1.3f, x + w * .83f, y + h * 1.3f, x + w, y + h * .5f);
  } else {
    p.moveTo(x, y + h * .5f).lineTo(x + w, y + h * .5f);
  }
  SkPaint s = strokeP(ink, 1.1f);
  s.setStrokeCap(SkPaint::kRound_Cap);
  s.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(p.detach(), s);
}

void well(SkCanvas* c, const SkRect& r, float rad, SkColor fill = 0) {
  rad = corner(rad, kCtlR);
  const SkRRect rr = SkRRect::MakeRectXY(r, rad, rad);
  c->drawRRect(rr, fillP(fill ? fill : pageC(kWell)));
  c->drawRRect(SkRRect::MakeRectXY(r.makeInset(.5f, .5f), rad, rad), strokeP(pageC(kWellLine)));
}
}  // namespace

constexpr float kLeastName = 7.25f;  // a slot's name gets smaller down to this before it is cut

bool strip::tileShowsPicture(const Ctx& x, const SkRect& r, const std::string& type, const std::string& name) {
  if (!tileHasPicture(r)) return false;
  return tileLook == kTilePicture || txtW(x, name.empty() ? fxShortName(type) : name, kLeastName) <= r.width() - 13 - 2 - 19;
}

// The effect tiles in their five looks (Ilja, 24 Dec 2026: the ⚙ menu's Effect tiles). One place draws them all: the
// channels, the Add effect window and the small channel in the menu.
void strip::fxTile(SkCanvas* c, const Ctx& x, const SkRect& r, const std::string& type, bool on, bool lit, bool picture, SkColor col, bool sel, const std::string& name) {
  const Theme& th = x.th;
  const SkColor lab = labC(), mut = pageC(0xff8a8e9b), dot = on ? th.ok : th.dis;
  const bool pic = tileShowsPicture(x, r, type, name), front = tileLook == kTilePicture;
  const SkColor face = th.flat ? tileFace(sel) : pageC(kRow), ground = lit ? mix(face, lab, 0.14f) : face;
  const float rad = corner(4, kCtlR);
  float at = 11;  // the name begins here
  switch (tileLook) {
    case kTileWell:  // (the well itself is tileGround's)
      if (lit) c->drawRect(r, fillP(ground));
      c->drawCircle(r.left() + 7, r.centerY(), 2, fillP(dot));
      at = 13;
      break;
    case kTileEdge:
      c->drawRect(r, fillP(ground));
      c->drawRect(SkRect::MakeLTRB(r.left(), r.top(), r.left() + 2, r.bottom()), fillP(dot));
      at = 7;
      break;
    case kTilePicture:
      c->drawRRect(SkRRect::MakeRectXY(r, rad, rad), fillP(ground));
      at = pic ? 25 : 6;
      break;
    case kTileLine:
      if (lit) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(r.left() + 9, r.top(), r.right(), r.bottom()), corner(3, kCtlR), corner(3, kCtlR)), fillP(ground));
      c->drawCircle(r.left() + 5, r.centerY(), 2.5f, fillP(dot));
      at = 13;
      break;
    default:
      c->drawRRect(SkRRect::MakeRectXY(r, rad, rad), fillP(ground));
      c->drawCircle(r.left() + 6, r.centerY(), 2, fillP(dot));
  }
  drawFit(c, x, name.empty() ? fxShortName(type) : name, r.left() + at, r.centerY() + 3.5f, 9.5f, kLeastName, on ? inkC() : lab, r.width() - at - 2 - (pic && !front ? 19 : 0));
  if (pic && picture) fxGlyph(c, type, tilePicture(r), withAlpha(front && col ? readable(col, th) : mut, on ? 1.f : 0.5f));
}

void strip::instTile(SkCanvas* c, const Ctx& x, const SkRect& r, const std::string& type, SkColor col, bool sel, const std::string& shown) {
  const std::string name = shown.empty() ? instShortName(type) : shown;
  const SkColor ink = readable(col, x.th);
  switch (tileLook) {
    case kTileWell:
      c->drawRect(SkRect::MakeXYWH(r.left() + 5, r.centerY() - 2, 4, 4), fillP(ink));
      drawFit(c, x, name, r.left() + 13, r.centerY() + 3.6f, 10, kLeastName, ink, r.width() - 15, false, true);
      break;
    case kTileEdge:
      c->drawRect(r, fillP(mix(col, pageC(kSlate), 0.13f)));
      c->drawRect(SkRect::MakeLTRB(r.left(), r.top(), r.left() + 2, r.bottom()), fillP(col));
      drawFit(c, x, name, r.left() + 7, r.centerY() + 3.6f, 10, kLeastName, ink, r.width() - 9, false, true);
      break;
    case kTileLine:
      c->drawCircle(r.left() + 5, r.centerY(), 4.5f, fillP(col));
      drawFit(c, x, name, r.left() + 13, r.centerY() + 3.6f, 10, kLeastName, ink, r.width() - 15, false, true);
      break;
    default:  // a tile like the effects', with a small square of the channel's colour (Ilja, 25 Dec 2026: no solid fill)
      c->drawRRect(SkRRect::MakeRectXY(r, corner(4, kCtlR), corner(4, kCtlR)), fillP(x.th.flat ? tileFace(sel) : pageC(kRow)));
      c->drawRect(SkRect::MakeXYWH(r.left() + 3, r.centerY() - 3, 6, 6), fillP(col));
      drawFit(c, x, name, r.left() + 12, r.centerY() + 3.5f, 9.5f, kLeastName, inkC(), r.width() - 14);
  }
}

void strip::tileGround(SkCanvas* c, const SkRect& a, int rows, int n, SkColor col) {
  if (tileLook == kTileWell) {  // straight pieces at the corners, as the name keys: a redraw of one part cuts through them
    c->drawPath(roundBox(a, corner(5, kCtlR)), fillP(pageC(kWell)));
    c->drawPath(roundBox(a.makeInset(.5f, .5f), corner(4.5f, kCtlR)), strokeP(pageC(kWellLine)));
    for (int i = 1; i < rows && i <= n; ++i)
      c->drawRect(SkRect::MakeXYWH(a.left() + 1, a.top() + i * kTileStep - 1, a.width() - 2, 1), fillP(pageC(kRow)));
  } else if (tileLook == kTileLine && n > 1) {
    const float y0 = wellRow(a, 0).centerY(), y1 = wellRow(a, n - 1).centerY();
    c->drawRect(SkRect::MakeLTRB(a.left() + 4.5f, y0, a.left() + 5.5f, y1), fillP(withAlpha(col, 0.6f)));
  }
}

// A Pro EQ whose bands react draws its real curve small, with the bands where they stand right now: straight pieces from
// 30 Hz to 16 kHz, 9 dB up and down (a move of 2 dB is one point).
void strip::drawBands(SkCanvas* c, const SkRect& r, const std::vector<dev::Band>& bands, const std::vector<float>& moves, bool on) {
  constexpr int n = 16;
  SkPathBuilder p;
  for (int i = 0; i <= n; ++i) {
    const double hz = 30 * std::pow(16000.0 / 30, (double)i / n);
    double d = 0;
    for (size_t b = 0; b < bands.size(); ++b) {
      if (!bands[b].on) continue;
      dev::Band k = bands[b];
      if (b < moves.size()) k.g += moves[b];
      d += k.db(hz);
    }
    const SkPoint at{r.left() + r.width() * i / n, r.centerY() - (float)std::clamp(d / 9, -1.0, 1.0) * r.height() / 2};
    if (i) p.lineTo(at);
    else p.moveTo(at);
  }
  SkPaint s = strokeP(withAlpha(kSignEq, on ? 1.f : 0.5f), 1.1f);
  s.setStrokeCap(SkPaint::kRound_Cap);
  s.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(p.detach(), s);
}

void MixerStrip::drawLiveEq(SkCanvas* c, const SkRect& r, const LiveEq& q, bool on) {
  ++eqGlyphsDrawn;
  drawBands(c, r, q.bands, q.shown, on);
}

MeterView* MixerStrip::signView(int fx) const {
  for (size_t k = 0; k < fSigns.size(); ++k) if (fSignFx[k] == fx && !fSigns[k]->hidden()) return fSigns[k];
  return nullptr;
}

// Where the signs stand: on every effect that is on and has one (ArrangeScreen::signed_), along the lower edge of its tile
// between the round corners, or under its name in an opened channel. The Master's first Clipper that is on also gets its
// zone over the level.
void MixerStrip::placeSigns() {
  song::Song* S = fP->song();
  const song::Track* t = trk();
  const std::vector<song::Fx>* fx = !S ? nullptr : master() ? &S->masterFx : t ? &t->fx : nullptr;
  ArrangeScreen* A = fP->screen();
  size_t used = 0;
  fCutFx = -1;
  std::vector<LiveEq> eqs;
  if (fx && opt().signs && !fP->opts.meters && !fShortMaster) {
    const bool open = fOpen == MixerPanel::kSecFx && !fMore.isEmpty();
    const int shown = open ? (int)std::min(fOpenFx.size(), fx->size()) : slim() ? (int)fChips.size() : fFxArea.isEmpty() ? 0 : fxScrollMax() > 0 ? (int)fx->size() : std::min((int)fx->size(), fFxRows - fInstRow - 1);
    const bool slots = !open && fxScrollMax() > 0;
    const SkRect clear = slots ? fxClear() : SkRect::MakeEmpty();
    for (int i = 0; i < shown; ++i) {
      const song::Fx& f = (*fx)[i];
      const SkRect r = fxRect(i);
      if (!A->signed_(f.id) || r.width() < 24 || (open && !openShows(r))) continue;  // (a row scrolled out of the opened box)
      if (slots && (r.top() < clear.top() - 0.5f || r.bottom() > clear.bottom() + 0.5f)) continue;  // (or out of the slots)
      if (used == fSigns.size()) {
        MeterView* m = add<MeterView>(MeterView::Sign, 10, 2);
        m->mixer = true;
        fSigns.push_back(m);
        fSignFx.push_back(-1);
      }
      MeterView* m = fSigns[used];
      m->setColumn(signColor(A->signKind(f.id)), 0);
      placeAt(m, open ? SkRect::MakeLTRB(r.left() + 4, r.bottom() - 2, r.right() - 4, r.bottom()) : tileSign(r));
      m->setHidden(false);
      fSignFx[used++] = i;
      if (f.type == "eq") {
        LiveEq q;
        q.fx = i;
        q.id = f.id;
        for (const LiveEq& old : fLiveEq) if (old.id == f.id) q.shown = old.shown;  // a new layout keeps the bands where they are drawn
        eqs.push_back(std::move(q));
      }
    }
    if (master())
      for (size_t i = 0; i < fx->size() && fCutFx < 0; ++i)
        if ((*fx)[i].on && (*fx)[i].type == "clip") fCutFx = (int)i;
  }
  for (size_t k = used; k < fSigns.size(); ++k) {
    fSigns[k]->setHidden(true);
    fSigns[k]->setLevel(0);
    fSignFx[k] = -1;
  }
  for (int i = 0; fx && !fFxArea.isEmpty() && i < (int)fx->size(); ++i) {  // and the ones whose slot shows the curve
    if (fxCurve(i).isEmpty() || std::any_of(eqs.begin(), eqs.end(), [&](const LiveEq& q) { return q.fx == i; })) continue;
    LiveEq q;
    q.fx = i;
    q.id = (*fx)[(size_t)i].id;
    for (const LiveEq& old : fLiveEq) if (old.id == q.id) q.shown = old.shown;
    eqs.push_back(std::move(q));
  }
  fLiveEq = std::move(eqs);
  readEqBands();
  const SkRect lv = slim() ? SkRect::MakeEmpty() : fCol.isEmpty() ? SkRect::MakeEmpty() : SkRect::MakeLTRB(fCol.left() + 1, fCol.top(), fCol.right() - 1, fCol.bottom());
  if (fCutFx >= 0 && !lv.isEmpty()) {
    if (!fCut) {
      fCut = add<MeterView>(MeterView::Cut, 10, 10);
      fCut->mixer = true;
    }
    double ceil = -0.3, out = 0;  // the Clipper's Ceiling and Output, dB
    const fm::Value p = S->value().get("mfx").at((size_t)fCutFx).get("p");
    if (p.get("ceil").isNum()) ceil = std::clamp(p.get("ceil").num(), -24.0, 0.0);
    if (p.get("out").isNum()) out = std::clamp(p.get("out").num(), -24.0, 24.0);
    fCutTop = (float)std::pow(10, (ceil + out) / 20);
    placeAt(fCut, lv);
    fCut->setHidden(false);
  } else if (fCut) {
    fCut->setHidden(true);
    fCut->setLevel(0);
  }
  signsIn();
}

// Their bands, as the devices read them
void MixerStrip::readEqBands() {
  if (fLiveEq.empty()) return;
  song::Song* S = fP->song();
  fEqBandsOf = master() ? S->value().get("mfx") : S->trackValue(fTrack).get("fx");
  fm::Value T = master() ? fm::Value() : S->trackValue(fTrack);
  if (master()) { const fm::Value all = dev::tracksAndMaster(S->shown()); T = all.at(all.size() - 1); }
  for (const dev::DeviceState& d : dev::devicesOfTrack(T))
    for (LiveEq& q : fLiveEq) if (q.id == d.id) { q.bands = d.bands; q.shown.resize(d.bands.size(), 0); }
}

// A Pro EQ's curve in its slot, under the name: what the whole EQ does from 20 Hz to 20 kHz, over a line at 0 dB, with a
// line at 100 Hz, 1 kHz and 10 kHz and a dot where each band stands. 12 dB up and down, 24 when a band goes further.
void MixerStrip::drawTallEq(SkCanvas* c, const Ctx& x, const SkRect& r, const LiveEq& q, bool on, bool sel) {
  const Theme& th = x.th;
  std::vector<dev::Band> bands;
  std::vector<int> which;
  double most = 0;
  for (size_t i = 0; i < q.bands.size(); ++i) {
    if (!q.bands[i].on) continue;
    bands.push_back(q.bands[i]);
    which.push_back((int)i);
    if (i < q.shown.size()) bands.back().g += q.shown[i];
    most = std::max(most, std::fabs(bands.back().g));
  }
  const float half = most > 11.5 ? 24 : 12;
  if (tileLook != kTileWell) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(r.left(), r.top() + 1, r.right(), r.bottom()), corner(4, kCtlR), corner(4, kCtlR)), fillP(th.flat ? tileFace(sel) : pageC(kWell)));
  const SkRect in = SkRect::MakeLTRB(r.left() + 3, r.top() + 3, r.right() - 3, r.bottom() - 11);
  const SkColor line = withAlpha(labC(), 0.22f), ink = withAlpha(kSignEq, on ? 1.f : 0.45f);
  const std::pair<double, const char*> marks[] = {{100, "100"}, {1000, "1k"}, {10000, "10k"}};
  for (const auto& [hz, text] : marks) {
    const float at = std::round(dev::eqmap::x(in, hz));
    c->drawRect(SkRect::MakeXYWH(at, in.top(), 1, in.height()), fillP(line));
    drawTxt(c, x, text, at - txtW(x, text, 7.5f) / 2, r.bottom() - 3, 7.5f, labC(), 30);
  }
  for (float db : {-half / 2, 0.f, half / 2}) c->drawRect(SkRect::MakeXYWH(in.left(), std::round(dev::eqmap::y(in, db, half)), in.width(), 1), fillP(db == 0 ? withAlpha(labC(), 0.5f) : withAlpha(labC(), 0.12f)));
  auto sum = [&](double hz) { double d = 0; for (const dev::Band& b : bands) d += b.db(hz); return d; };
  SkAutoCanvasRestore back(c, true);
  c->clipRect(in.makeOutset(1, 0));
  const int n = std::max(48, (int)in.width() * 2);
  SkPathBuilder p;
  for (int i = 0; i <= n; ++i) {
    const float X = in.left() + in.width() * i / n;
    const SkPoint at{X, dev::eqmap::yFree(in, sum(dev::eqmap::hz(in, X)), half)};
    if (i) p.lineTo(at);
    else p.moveTo(at);
  }
  const SkPath curve = p.snapshot();
  const float zero = dev::eqmap::y(in, 0, half);
  p.lineTo(in.right(), zero);
  p.lineTo(in.left(), zero);
  p.close();
  c->drawPath(p.detach(), fillP(withAlpha(kSignEq, on ? 0.22f : 0.1f)));  // filled from 0 dB: what is lifted and what is cut
  SkPaint s = strokeP(ink, 1.4f);
  s.setStrokeJoin(SkPaint::kRound_Join);
  c->drawPath(curve, s);
  for (size_t i = 0; i < bands.size(); ++i) {
    const SkPoint at{std::clamp(dev::eqmap::x(in, bands[i].f), in.left() + 2, in.right() - 2), std::clamp(dev::eqmap::y(in, sum(bands[i].f), half), in.top() + 2, in.bottom() - 2)};
    c->drawCircle(at, 2, fillP(withAlpha(dev::eqmap::bandColor(which[i]), on ? 1.f : 0.45f)));
  }
}

void MixerStrip::signsIn() {
  song::Song* S = fP->song();
  const song::Track* t = trk();
  if (!S || (!t && !master())) return;
  ArrangeScreen* A = fP->screen();
  const std::vector<song::Fx>& fx = master() ? S->masterFx : t->fx;
  for (size_t k = 0; k < fSigns.size(); ++k)
    if (const int i = fSignFx[k]; i >= 0 && i < (int)fx.size()) fSigns[k]->setLevel(A->sign(fx[i].id));
  if (fCut && !fCut->hidden() && fCutFx < (int)fx.size()) {
    // the line stands where the Clipper's ceiling comes out on the Master's level (through the Master's own fader), kept
    // in the upper half so that the zone above it can be seen
    const float v = fCutTop * (float)gain(), at = std::clamp(faderPos(v), 0.5f, 0.96f);
    if (at != fCutAt) {  // the Master's fader or the Clipper's ceiling moved: the line goes along
      fCutAt = at;
      fCut->setColumn(kSignClip, 0, at);
      fCut->invalidate();
    }
    fCut->setLevel(A->sign(fx[fCutFx].id));
  }
  for (LiveEq& q : fLiveEq) {  // a reacting band moved by half a dB: its small curve and the EQ picture follow
    const std::vector<float>* m = A->eqMoves(q.id);
    bool moved = false;
    for (size_t b = 0; b < q.shown.size(); ++b) {
      const float v = m && b < m->size() ? std::round((*m)[b] * 2) / 2 : 0;
      if (v != q.shown[b]) { q.shown[b] = v; moved = true; }
    }
    if (!moved) continue;
    if (const SkRect r = fxRect(q.fx); tileHasPicture(r) || (fOpen == MixerPanel::kSecFx && openShows(r))) invalidate(r);
    if (const SkRect r = fxCurve(q.fx); !r.isEmpty()) invalidate(r);
    if (fEqOn && !fPic.isEmpty()) { fEqPic = nullptr; invalidate(fPic); }
  }
}

void MixerStrip::glyph(SkCanvas* c, const std::string& fxType, const SkRect& r, SkColor ink) { fxGlyph(c, fxType, r, ink); }

bool MixerStrip::selected() const {
  const ArrangeScreen* A = fP->screen();
  if (master()) return A->masterSelected();
  const song::Track* t = trk();
  return t && (A->trackShown(fTrack) || A->trackSel.count(t->id) > 0);
}

// ============================================================================================ where the parts are

void MixerStrip::placeConsole() {
  const MixerOpts& o = opt();
  song::Song* S = fP->song();
  const song::Track* t = trk();
  const float W = fW, h = fH;
  const float keyH = kKeyH;
  // the name on top, or at the foot of the channel (Settings > Mixer > Names); the group's own name stays on its outline
  fName = o.nameLow ? SkRect::MakeLTRB(kIn, h - 5 - keyH, W - kIn, h - 5) : SkRect::MakeLTRB(kIn, 0, W - kIn, keyH);
  const float foot = o.nameLow ? fName.top() - (o.groupBand ? 5 : 1) : h;  // the parts end over it
  float y = o.nameLow ? 2 : keyH + 5;
  if (t && t->kind == "return") {  // hold it: the selected track is thrown into this return
    fThrowR = SkRect::MakeLTRB(kIn, y, W - kIn, y + 18);
    y = fThrowR.bottom() + 4;
  }
  float bottom = foot - 4;
  if (o.notes && t && h >= 200) {  // a note to yourself beside the name (Settings > Mixer > Notes): under it, over a name at the foot
    if (o.nameLow) {
      fNote = SkRect::MakeLTRB(kIn, foot - 15, W - kIn, foot - 1);
      bottom = fNote.top() - 1;
    } else {
      fNote = SkRect::MakeLTRB(kIn, y - 3, W - kIn, y + 11);
      y = fNote.bottom() + 3;
    }
  }
  // from the bottom up: the buttons, the volume as a number, the level
  constexpr float bh = 18, g = 2;
  if (o.impact && !fShortMaster && h >= 200) {  // the performance impact, at the foot of every channel
    fImpact = SkRect::MakeLTRB(kIn + 1, bottom - 1 - kImpactH, W - kIn - 1, bottom - 1);
    bottom = fImpact.top() - 3;
  }
  // the buttons as the program in Settings > Mixer > Mixer like has them: a row under the fader, or a column beside it
  const MixLike& like = kMixLikes[o.like];
  const bool arm = t && t->kind != "group" && t->kind != "return";
  const bool column = like.side && !master() && o.buttons && !fOpen && W >= 80 && h >= 300;
  auto button = [&](char k) -> SkRect* { return k == 'M' ? &fMute : k == 'S' ? &fSolo : k == 'R' ? (arm ? &fArm : nullptr) : t ? &fRoute : nullptr; };
  if (!master() && o.buttons && !column) {
    std::vector<SkRect*> row;
    for (const char* k = like.order; *k; ++k)
      if (SkRect* r = button(*k)) row.push_back(r);
    const int n = (int)row.size();
    const float bw = std::min(24.f, std::floor((W - 2 * kIn - (n - 1) * g) / std::max(1, n))), x0 = std::round((W - (n * bw + (n - 1) * g)) / 2), top = bottom - 1 - bh;
    for (int i = 0; i < n; ++i) *row[(size_t)i] = SkRect::MakeXYWH(x0 + i * (bw + g), top, bw, bh);
    bottom = top - 4;
  } else if (column) {
  } else if (master() && !fShortMaster && fP->toggleCheck) {  // Mono, Dim and L/R where the channels have M and S
    // together exactly as wide as the grey block over them (Ilja, 25 Dec 2026)
    const float bw = std::floor((W - 2 * kIn - 2 * g) / 3), top = bottom - 1 - bh;
    fMonoR = SkRect::MakeXYWH(kIn, top, bw + 3, bh);
    fDimR = SkRect::MakeLTRB(fMonoR.right() + g, top, fMonoR.right() + g + bw, top + bh);
    fSwapR = SkRect::MakeLTRB(fDimR.right() + g, top, W - kIn, top + bh);
    bottom = top - 4;
  }
  if (o.value && h >= 150) {
    fNum = SkRect::MakeLTRB(kIn, bottom - 14, W - kIn, bottom);
    bottom = fNum.top() - 1;
  }
  const float foot2 = bottom + (fNum.isEmpty() ? 0 : 15);  // where the grey block behind the level ends
  const bool peak = o.peak && h >= 150;
  const bool beside = peak && !fNum.isEmpty() && W >= 76;  // the highest peak stands beside the volume, else over the level
  if (beside) {
    const float cx = std::round(W / 2);
    fPeak = SkRect::MakeLTRB(cx + 4, fNum.top(), std::min(W - kIn, cx + 38), fNum.bottom());
    fNum = SkRect::MakeLTRB(std::max(kIn, cx - 38), fNum.top(), cx + 2, fNum.bottom());
  }
  const float over = peak && !beside ? kPeakRoom : 5;  // room between the parts above and the level
  // the Master: its loudness, big, and the read-outs chosen in the settings while the level keeps its room
  if (master() && !fShortMaster && o.loudness) {
    fLoud = SkRect::MakeLTRB(kIn + 2, y, W - kIn - 2, y + 40);
    y = fLoud.bottom() + 5;
  }
  if (master() && !fShortMaster) {
    auto more = [&](bool on, SkRect& r, float rh) {
      if (!on || bottom - over - (y + rh + 4) < 110) return;
      r = SkRect::MakeLTRB(kIn, y, W - kIn, y + rh);
      y = r.bottom() + 4;
    };
    more(fP->guardOn(), fGuardRst, 14);  // the headroom guard: how far it turned the Master down (a click puts it back)
    more(o.truePeak, fTruePk, 14);
    more(o.target, fTarget, 23);
    more(o.stereo, fStereo, 23);
  }
  if (!fShortMaster) {
    const int nfx = master() ? (S ? (int)S->masterFx.size() : 0) : (t ? (int)t->fx.size() : 0);
    int nret = 0;
    if (!master() && S && t && t->kind != "return")
      for (const song::Track& r : S->tracks) if (r.kind == "return" && &r != t) ++nret;
    const bool openVoice = fOpen == MixerPanel::kSecVocal;
    const bool preset = !fInst.empty() && !fOpen && fP->tallSlots.count("inst:" + t->id) > 0;  // its slot was clicked: the preset stands under the name
    const int inst = fInst.empty() ? 0 : (fSingers && !openVoice ? 2 : 1) + preset, pk = panKind();  // (a Vocal: "Singers N" under its instrument)
    const int grown = o.fx ? fxRow(nfx) - nfx + preset : 0;  // rows of the slots that were clicked: a Pro EQ's curve, the preset
    int fxRows = o.fx ? (fOpen ? inst + nfx + 1 : std::min(inst - preset + nfx + 1, 8)) + grown : 0,  // (an opened channel hides no effect while there is room)
         sendRows = o.sends ? nret : 0;
    int wellRows = master() ? fxRows : std::max(fxRows, o.fx ? fP->wellRows() : 0);
    bool out = o.out && !master(), pic = picture() >= 0, pan = !master() && o.pan;
    // the opened channel (mixer/open_strip.cpp): the picture stands taller; the effects or the sends give their rows to a
    // box with larger controls, which keeps its room longer than the other parts
    float picH = fOpen == MixerPanel::kSecPic && pic ? 108 : 32;
    const bool openFx = fOpen == MixerPanel::kSecFx && fxRows > 0, openSends = fOpen == MixerPanel::kSecSends && sendRows > 0;
    int dialed = openFx ? nfx : 0;  // how many effects show their dials
    float boxMax = 1e6f;            // the opened effects' box is no higher than this: what does not fit is scrolled to
    if (openFx) wellRows = fxRows = 0;
    int voice = 0;                  // how much of a Vocal's quick settings is left out (VocalQuick::height)
    // the large stereoscope as the picture: the pan box under it would show the same again, so it is a plain line
    const bool scopePic = pk == 1 && picture() == MixerOpts::kStereo;
    auto panH = [&] { return scopePic && pic ? 13.f : pk == 2 ? 24.f : pk == 3 ? 28.f : pk == 4 ? 40.f : pk == 5 ? 36.f : pk == 6 ? 20.f : 30.f; };
    auto need = [&] {
      return (wellRows ? wellRows * kTileStep + 2 : 0) + (openFx ? std::min(openFxHeight(dialed), boxMax) + 4 : 0) + (openVoice ? openVoiceHeight(voice) + 6 : 0) +
             (sendRows ? (openSends ? openSendsHeight(sendRows) + 4 : sendRows * 14 + 8) : 0) + (out ? 19 : 0) + (pic ? picH + 4 : 0) + (pan ? panH() + 4 : 0);
    };
    const float avail = bottom - over - y;
    // where the Mixer is not tall enough for everything, the level keeps a good height first: three rows of effects then
    while (!openFx && !fOpen && wellRows > 3 + grown && need() > avail - kGoodFader) { if (wellRows > fxRows) --wellRows; else wellRows = --fxRows; }
    while (need() > avail - kMinFader) {  // short: the sends go first, then the empty tile rows, effects, the output, the picture, the pan
      if (dialed > 1) --dialed;  // an opened channel: fewer effects show dials, the tall picture gets lower
      else if (picH > 64) picH -= 11;
      else if (sendRows && !openSends) --sendRows;
      else if (wellRows > fxRows) --wellRows;
      else if (fxRows > 1) wellRows = --fxRows;
      else if (fxRows) wellRows = fxRows = 0;
      else if (openVoice && voice < 2) ++voice;
      else if (out) out = false;
      else if (pic && fOpen != MixerPanel::kSecPic) pic = false;
      else if (pan) pan = false;
      else if (openVoice && voice < VocalQuick::kLeast) ++voice;
      else if (sendRows > 1) --sendRows;
      else if (picH > 32) picH = 32;
      else if (pic) pic = false;
      else if (openFx && boxMax > 1e5f) boxMax = std::max(kOpenBoxMin, openFxHeight(dialed) - (need() - (avail - kMinFader)));
      else break;
    }
    // a fader height chosen by hand: the picture takes the rest (without a picture the level starts lower)
    const float spare = o.faderH > 0 ? std::max(0.f, avail - need() - std::max(o.faderH, kMinFader)) : 0;
    fFxRows = fxRows;
    fInstRow = std::clamp(inst, 0, std::max(0, fxRows - 1));
    fPresetRow = preset && fInstRow > 1 ? 1 : -1;
    fSingerRow = fSingers && !openVoice && fInstRow > 1 + instTall() ? 1 + instTall() : -1;
    fSendRows = sendRows;
    auto tiles = [&] {
      if (openVoice) y = layOpenVoice(y, voice) + 6;
      if (openFx) { fOpenBoxMax = boxMax; y = placeOpen(y, dialed) + 4; return; }
      if (!wellRows) return;
      fFxArea = SkRect::MakeLTRB(kIn, y, W - kIn, y + wellRows * kTileStep - 2);
      fFxBlock = SkRect::MakeLTRB(kIn - 0.f, y - 3, W - kIn, fFxArea.bottom() + 3);
      y = fFxArea.bottom() + 5;
    };
    auto picture = [&] {
      if (!pic) return;
      fPic = SkRect::MakeLTRB(kIn, y, W - kIn, y + picH + spare);
      y = fPic.bottom() + 4;
    };
    if (master()) { tiles(); picture(); }  // the Master's effects stand right under its loudness
    else { picture(); tiles(); }
    if (sendRows && openSends) y = placeOpen(y, sendRows) + 4;
    else if (sendRows) { fSendArea = SkRect::MakeLTRB(kIn, y, W - kIn, y + sendRows * 14 + 4); y = fSendArea.bottom() + 4; }
    if (out) { fOut = SkRect::MakeLTRB(kIn, y, W - kIn, y + 15); y += 19; }
    if (pan) { fPan = SkRect::MakeLTRB(kIn + 2, y, W - kIn - 2, y + panH()); y = fPan.bottom() + 4; fPanPlain = scopePic && pic; }
    if (!pic) y += spare;
  }
  const float laneTop = y + over, laneBot = std::max(laneTop + 8, bottom - 2);
  // a tall cap stays clear of what stands over and under the fader: the lane it runs in is that much shorter
  const float tall = columnSize(fShortMaster ? (int)kColumn : o.fader, master()).hh;
  const float inset = std::round(std::clamp(tall - 6, 0.f, std::max(0.f, (laneBot - laneTop - 48) / 2)));
  const float top = laneTop + inset, bot = laneBot - inset;
  if (!fShortMaster) fLevelBlock = SkRect::MakeLTRB(kIn, y, W - kIn, foot2);
  fCol = SkRect::MakeEmpty();
  fCapW = 0;
  const float aside = column ? bh + 3 : 0;  // the room of the column of buttons at the right
  if (column) {
    float by = laneTop;
    for (const char* k = like.order; *k; ++k)
      if (SkRect* r = button(*k)) { *r = SkRect::MakeXYWH(W - kIn - bh, by, bh, bh); by += bh + g; }
  }
  {
    const int n = fShortMaster ? kColumn : o.fader;
    const ColumnSize cs = columnSize(n, master());
    const float mw = 2 * cs.bar + cs.gap, ww = mw + 2;  // the bars, and the well one point around them
    // the sign of the fader stands left or right of the bars: both have their room, and the dB numbers left of all
    const float nums = o.scale && !fShortMaster ? 13 : 2, side = ww / 2;
    float left = std::round((W - aside - ww) / 2) + (fShortMaster ? 0 : cs.shift);
    left = std::max(left, std::round(std::min(kIn + nums + std::max(cs.left, side) - side, W - 7 - aside - std::max(cs.right, side) - side)));
    if (column) left = std::min(left, std::round(W - kIn - aside - std::max(cs.right, side) - side));
    if (fOpen) left = std::round(kIn + nums + std::max(cs.left, side) - side);  // an opened channel: the level keeps its size and stands at the left, its numbers beside it
    fCol = fFader = SkRect::MakeXYWH(left, top, ww, bot - top);
    const float cx = left + ww / 2;
    fMid = cx;
    fCapW = 26;
    placeAt(fMeter, SkRect::MakeLTRB(fCol.left() + 1, fCol.top(), fCol.right() - 1, fCol.bottom()));
    fMeter->setLook(cs.bar, cs.on, cs.off, MeterView::Column);
    fMeter->roundSteps = n == kDots;
    dressLevel(faderPos(1.0));  // the level stands on the fader's own scale: the 0 line and the numbers are true for both
  }
  if (peak && !beside) fPeak = SkRect::MakeLTRB(fFader.centerX() - 18, top - 12, fFader.centerX() + 18, top - 1);
  if (fOpen) {  // Peak, Average, Range and Comp as numbers beside the level
    const float rx = std::max(fFader.right(), fMid + columnSize(o.fader, master()).right) + 8;  // clear of the cap's line
    const int rows = std::min(4, (int)((bot - top - 4) / 15));
    if (rows > 0 && W - kIn - 2 - rx >= 52) fOpenReads = SkRect::MakeLTRB(rx, top + 2, W - kIn - 2, top + 2 + rows * 15);
  }
  // what the channel's effects take away: a thin orange bar beside the level, from the top
  bool red = false;
  if (S && o.reduction) for (const song::Fx& f : t ? t->fx : S->masterFx) red |= fP->screen()->signKind(f.id) == song::Sign::Down;
  const float rx = fShortMaster ? fCol.right() + 3 : W - kIn - 5 - aside;
  fRed->bare = true;  // only the orange bar
  fRed->setHidden(!red || rx + 3 > W - 1);
  if (!fRed->hidden()) placeAt(fRed, SkRect::MakeLTRB(rx, top, rx + 3, top + std::round((bot - top) * 0.42f)));
}

// The colour of the level: its own, the same on every channel, unless Settings > Mixer > Level colour says the track's
void MixerStrip::dressLevel(float zero) {
  const song::Track* t = trk();
  const int k = opt().levelColour;
  fMeter->setHeat(k == MixerOpts::kHeat, k != MixerOpts::kTrackColour);
  fMeter->setColumn(k == MixerOpts::kTrackColour && t && !master() ? shownCol(t->color) : pageC(kMasterKey), 0, zero);
}

float MixerStrip::column() const {
  const SkRect& r = !fMute.isEmpty() ? fMute : fSolo;
  return !r.isEmpty() && !fFader.isEmpty() && r.top() < fFader.bottom() && r.left() > fFader.right() ? fW - r.left() - kIn + 3 : 0;
}

ColumnInks MixerStrip::columnInks(const Ctx& x) const {
  const Theme& th = x.th;
  const song::Track* t = trk();
  const bool sel = selected();
  const SkColor sign = fDrag == Fader || th.light || (sel && !master()) ? th.accent : pageC(0xfff2f3f7);
  return {pageC(kWell), pageC(0xff5a5f6b), pageC(0xffd0d3db), sign, pageC(0xff494e5a), pageC(kWell), master() ? pageC(kMasterKey) : t ? shownCol(t->color) : th.accent, pageC(kSlate)};
}

SkRect MixerStrip::clashMarkRect() const { return fPic.isEmpty() ? SkRect::MakeEmpty() : SkRect::MakeLTRB(fPic.right() - 44, fPic.top() + 2, fPic.right() - 2, fPic.top() + 15); }

SkRect MixerStrip::capRect() const {
  if (fP->opts.meters) return SkRect::MakeEmpty();
  if (slim()) {
    const float x = fFader.left() + faderPos(gain()) * fFader.width();
    return SkRect::MakeLTRB(x - 5, fFader.top(), x + 5, fFader.bottom());
  }
  const float yy = fFader.bottom() - faderPos(gain()) * fFader.height();
  // the whole sign: the hairline with its arrow, or a cap
  const ColumnSize s = columnSize(fShortMaster ? (int)kColumn : opt().fader, master());
  return SkRect::MakeLTRB(fMid - s.left, yy - s.hh, fMid + s.reach, yy + s.hh);
}

// ============================================================================================ drawing

// The name as a solid key in the channel's colour. A selected channel keeps the key solid and sets its number on a chip
// in a darker shade of the same colour (Ilja, 23 Dec 2026: "like K3, the dark chip, but without the black"); in the flat
// look the chip is white, as the number of a selected track.
void MixerStrip::paintKey(SkCanvas* c, const Ctx& x, bool sel) {
  const song::Track* t = trk();
  const SkColor col = master() ? pageC(kMasterKey) : t ? shownCol(t->color) : x.th.accent;
  const bool quiet = t && !fP->audible(fTrack);  // muted, or left out by another channel's solo
  const SkColor face = quiet ? mix(col, pageC(kSlate), 0.42f) : col, ink = keyInk(face);
  c->drawPath(roundBox(fName, corner(6, kCtlR)), fillP(face));
  const bool group = t && t->kind == "group", vca = t && !t->vca.empty();
  std::string ref;  // the Master while the reference song sounds in its place
  if (master() && fP->refShown()) { ref = fP->refName ? fP->refName() : std::string(); ref = ref.empty() ? "Ref" : "Ref \xC2\xB7 " + ref; }
  const std::string num = t && fP->opts.number ? std::to_string(fTrack + 1) : "", name = master() ? (ref.empty() ? "Master" : ref) : t ? t->name : "?";
  const float room = fName.width() - 8 - (group && !slim() ? 11 : 0) - (vca ? 12 : 0);
  const float nw = num.empty() ? 0 : txtW(x, num, 9, sel, true), chip = num.empty() ? 0 : sel ? std::max(15.f, nw + 6) : nw;
  const float gap = num.empty() ? 0 : sel ? 4 : 5;
  const float full = txtW(x, name, 10, true);
  const bool icon = t && !group && room - chip - gap - full >= 14;  // the track's picture, the same as in the track list, where the whole name still fits
  const float iw = icon ? 14 : 0, nameW = std::min(full, std::max(0.f, room - chip - gap - iw));
  float px = fName.left() + 4 + (slim() ? 0 : 1) * std::max(0.f, (room - (iw + chip + gap + nameW)) / 2);
  const float base = fName.centerY() + 3.6f;
  if (icon) {
    constexpr float k = 0.62f;  // the list draws it 18 wide
    c->save();
    c->translate(px + 5.5f, fName.centerY());
    c->scale(k, k);
    drawTrackIcon(c, *t, SkRect::MakeLTRB(-9, -9, 9, 9), withAlpha(ink, 0.8f), 1.3f / k);
    c->restore();
    px += iw;
  }
  if (!num.empty()) {
    if (sel) {
      const bool flat = x.th.flat;
      const SkRect r = SkRect::MakeXYWH(px, fName.centerY() - 7, chip, 14);
      c->drawRRect(SkRRect::MakeRectXY(r, corner(4, kMarkR), corner(4, kMarkR)), fillP(flat ? SK_ColorWHITE : mix(face, SK_ColorBLACK, 0.66f)));
      drawTxt(c, x, num, r.centerX(), base - 0.4f, 9, flat ? SkColor(0xff101114) : ink, 99, true, true, true);  // colour: dark on the white plate, as the selected tracks
    } else drawTxt(c, x, num, px, base - 0.4f, 9, withAlpha(ink, 0.75f), 99, false, true);
    px += chip + gap;
  }
  drawTxt(c, x, name, px, base, 10, ink, nameW + 0.5f, false, false, true);
  if (vca) {  // on a VCA: a small V at the end of the key
    const float vx = fName.right() - (group ? 17 : 7);
    c->drawCircle(vx, fName.centerY(), 5, fillP(withAlpha(ink, 0.22f)));
    drawTxt(c, x, "V", vx, fName.centerY() + 3.2f, 9, ink, 99, true, false, true);
  }
  if (group && !slim()) tri(c, fName.right() - 8, fName.centerY(), 2.8f, !t->fold, withAlpha(ink, 0.75f));  // folds and opens the group
}

// The effects as tiles: the instrument in the channel's colour, each effect with its power dot, name and a small picture.
SkRect MixerStrip::singersRect() const { return fSingerRow < 0 ? fVoiceHead : wellRow(fFxArea, fSingerRow); }

void MixerStrip::paintTiles(SkCanvas* c, const Ctx& x, SkColor col) {
  if (fFxArea.isEmpty()) return;
  const Theme& th = x.th;
  song::Song* S = fP->song();
  const song::Track* t = trk();
  {
    const std::vector<song::Fx>& fx = master() ? S->masterFx : t->fx;
    const bool scrolls = fxScrollMax() > 0;
    const int slots = scrolls ? (int)fx.size() : fFxRows - fInstRow - 1, shown = std::min((int)fx.size(), slots);
    tileGround(c, fFxArea, (int)std::lround((fFxArea.height() + 2) / kTileStep), scrolls ? fFxRows : fInstRow + fxRow(std::max(0, shown)), col);
    const bool sel = selected();
    if (instTall()) {  // the preset, small and grey, in one tile with the name
      const SkRect r = wellRow(fFxArea, fPresetRow);
      if (tileLook == kTiles || tileLook == kTilePicture) c->drawRRect(SkRRect::MakeRectXY(instSlot(), corner(4, kCtlR), corner(4, kCtlR)), fillP(th.flat ? tileFace(sel) : pageC(kRow)));
      drawFit(c, x, instPreset(), r.left() + 12, r.centerY() + 1.5f, 8.5f, kLeastName, labC(), r.width() - 14);
    }
    if (fInstRow) instTile(c, x, wellRow(fFxArea, 0), fInst, col, sel, fInstName);
    if (fSingerRow >= 0) {  // who sings: two heads and how many
      const SkRect r = singersRect();
      if (tileLook != kTileWell && tileLook != kTileLine) c->drawRRect(SkRRect::MakeRectXY(r, corner(4, kCtlR), corner(4, kCtlR)), fillP(th.flat ? tileFace(sel) : pageC(kRow)));
      singersIcon(c, SkRect::MakeXYWH(r.left() + 2, r.centerY() - 5, 10, 10), inkC());
      drawFit(c, x, "Singers " + std::to_string(fSingers), r.left() + 15, r.centerY() + 3.5f, 9.5f, 8, inkC(), r.width() - 17);
    }
    SkAutoCanvasRestore back(c, true);
    if (scrolls) c->clipRect(fxListRect());
    for (int i = 0; i < shown; ++i) {
      const LiveEq* q = liveEq(i);
      const SkRect r = fxRect(i), curve = fxCurve(i);
      if (q && !curve.isEmpty() && !c->quickReject(curve)) {
        if (!(master() ? S->value().get("mfx") : S->trackValue(fTrack).get("fx")).sameNode(fEqBandsOf)) readEqBands();  // a band was moved
        drawTallEq(c, x, curve, *q, fx[i].on, sel);
      }
      if (c->quickReject(r)) continue;  // a redraw of the levels or of one sign does not reach it
      fxTile(c, x, r, fx[i].type, fx[i].on, false, !q, col, sel, fx[i].name);
      if (q && curve.isEmpty() && tileShowsPicture(x, r, fx[i].type, fx[i].name)) drawLiveEq(c, tilePicture(r), *q, fx[i].on);
    }
    if (shown <= slots && slots >= 0) {
      const SkRect r = fxRect(shown);
      if ((int)fx.size() > shown) {
        drawTxt(c, x, "+" + std::to_string(fx.size() - shown) + " more", r.left() + 5, r.centerY() + 3.5f, 9.5f, labC(), r.width() - 6);
      } else {
        // the free place: a word without a box, there on a selected channel and while the pointer is on it
        if (sel || hovered() || fx.empty()) drawTxt(c, x, r.width() >= 60 ? "+ effect" : "+", r.left() + 5, r.centerY() + 3.5f, 9.5f, labC(), r.width() - 6);
      }
    }
    if (scrolls)
      for (bool below : {false, true}) {  // more of them that way: an arrow and how many
        const SkRect m = fxMark(below);
        if (m.isEmpty() || c->quickReject(m)) continue;
        c->drawRect(m, fillP(pageC(kWell)));
        const std::string n = std::to_string(fxHidden(below)) + (m.width() >= 60 ? " more" : "");
        const float w = txtW(x, n, 9, false, true), x0 = std::round(m.centerX() - (w + 10) / 2);
        c->save();
        if (!below) c->scale(1, -1), c->translate(0, -2 * m.centerY());  // the upper one points up
        tri(c, x0 + 3, m.centerY(), 2.8f, true, inkC());
        c->restore();
        drawTxt(c, x, n, x0 + 10, m.centerY() + 3.2f, 9, inkC(), m.width() - 12, false, true);
      }
  }
}

void MixerStrip::paintOut(SkCanvas* c, const Ctx& x) {
  const song::Song* S = fP->song();
  const song::Track* t = trk();
  c->drawRRect(SkRRect::MakeRectXY(fOut, corner(3, kCtlR), corner(3, kCtlR)), fillP(pageC(kRow)));
  std::string to = "Master";
  SkColor dot = pageC(0xffd8dae0);
  int ti = -1;
  if (t && !t->out.empty() && t->out != "master") ti = S->trackIndex(t->out);
  else if (t && t->out.empty() && !t->grp.empty()) ti = S->trackIndex(t->grp);
  if (ti >= 0) { to = S->tracks[ti].name; dot = shownCol(S->tracks[ti].color); }
  if (t && !t->speaker.empty()) to = "Speaker " + t->speaker;  // alone there (core/speaker_set.h)
  c->drawCircle(fOut.left() + 7, fOut.centerY(), 2.5f, fillP(dot));
  drawTxt(c, x, to, fOut.left() + 13, fOut.centerY() + 3.4f, 9.5f, labC(), fOut.width() - 25);
  tri(c, fOut.right() - 7, fOut.centerY(), 2.6f, true, pageC(0xff8a8e9b));
}

void MixerStrip::paintConsole(SkCanvas* c, const Ctx& x, Lit& lit) {
  const Theme& th = x.th;
  song::Song* S = fP->song();
  const song::Track* t = trk();
  const MixerOpts& o = opt();
  const SkRect b = bounds();
  const SkColor col = master() ? pageC(kMasterKey) : t ? shownCol(t->color) : th.accent;
  const SkColor lab = labC(), ink = inkC(), mut = pageC(0xff8a8e9b);
  const bool sel = selected();
  // the picked channel stands on an even ground of its own, from top to bottom: most of a step of grey in the flat look, a
  // little of the channel's colour in the other themes (no gradient: Ilja's flat look, 24 Dec 2026)
  if (sel) c->drawRect(b, fillP(th.flat ? selectedGround() : withAlpha(col, 0.08f)));
  if (fHair) c->drawRect(SkRect::MakeLTRB(b.right() - 1, fName.bottom() + 4, b.right(), b.bottom()), fillP(channelLine()));  // the next channel
  if (th.flat && !fP->glassOn()) {  // two faint greys: behind the effects, and behind the level (Ilja, 25 Dec 2026)
    const SkColor over = withAlpha(SK_ColorWHITE, 0.045f);
    if (!fFxBlock.isEmpty()) c->drawRect(fFxBlock, fillP(sel ? over : master() ? pageC(kSlate) : fxBlock()));
    if (!fLevelBlock.isEmpty()) c->drawRect(fLevelBlock, fillP(sel ? over : master() ? pageC(kSlate) : levelBlock()));
  }
  // the lit buttons belong to the light engine: each lamp is named from the same state its face is drawn from
  const MixLike& like = kMixLikes[o.like];
  const SkColor muteCol = like.mute ? pageC(like.mute) : th.warn, soloCol = like.solo ? pageC(like.solo) : ui::kSoloBlue;
  const bool muteLit = t && (like.activator ? !t->mute : t->mute);
  if (t && !fMute.isEmpty()) {
    if (muteLit) lit.lamp(fMute, muteCol);
    if (t->solo) lit.lamp(fSolo, soloCol);
  }
  const bool armed = t && !fArm.isEmpty() && fP->screen()->armed(t->id), thrown = t && !fThrowR.isEmpty() && fP->screen()->throwing() == t->id;
  if (armed) lit.lamp(fArm, 0xffef4b4b);
  if (thrown) lit.lamp(fThrowR, shownCol(t->color));
  const bool checks = !fMonoR.isEmpty() && fP->checkOn;
  const bool mono = checks && fP->checkOn(Mono), dim = checks && fP->checkOn(Dim), swap = checks && fP->checkOn(Swap);
  if (mono) lit.lamp(fMonoR, th.warn);
  if (dim) lit.lamp(fDimR, th.warn);
  if (swap) lit.lamp(fSwapR, th.warn);
  if (t && !t->sendPre.empty()) {  // sends before the fader: P in their rows, Before in an opened channel
    const bool open = fOpen == MixerPanel::kSecSends && !fMore.isEmpty(), rows = fSendRows && !fSendArea.isEmpty();
    const std::vector<int> rets = open || rows ? returnsFor(S, fTrack) : std::vector<int>();
    for (int i = 0; i < (int)rets.size(); ++i) {
      if (!sendPre(*t, S->tracks[rets[i]].id)) continue;
      if (open && i < (int)fOpenSends.size()) lit.lamp(sendPreRect(fOpenSends[i]), th.accentFill);
      if (rows && i < fSendRows) lit.lamp(sendPRect(sendRect(i)), th.accentFill);
    }
  }
  lit.ready();
  lit.halo(b, 0.5f);  // Ilja, 23 Dec 2026: not too much glow
  // a redraw that only reaches the effect tiles (a live sign moved): the tiles are all there is to draw
  const bool tilesOnly = !fOpen && !fFxArea.isEmpty() && fFxArea.contains(c->getLocalClipBounds());
  if (tilesOnly) {
    ++tileRedraws;
    paintTiles(c, x, col);
    return;
  }
  paintKey(c, x, sel);
  if (t && o.groupBand && !t->grp.empty())  // the colour of its group, a thin band under the key (over a key at the foot)
    if (int gi = S->trackIndex(t->grp); gi >= 0) {
      const float by = o.nameLow ? fName.top() - 3.5f : fName.bottom() + 1.5f;
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(fName.left() + 4, by, fName.right() - 4, by + 2), 1, 1), fillP(shownCol(S->tracks[gi].color)));
    }
  if (t && !fThrowR.isEmpty()) flatBtn(lit, c, x, fThrowR, "Throw", thrown, shownCol(t->color), keyInk(shownCol(t->color)));
  if (t && !fNote.isEmpty()) {  // the note; an empty one says where to click
    if (t->note.empty()) drawTxt(c, x, "+ note", fNote.left() + 4, fNote.centerY() + 3.2f, 9, lab, fNote.width() - 8);
    else drawTxt(c, x, t->note, fNote.left() + 4, fNote.centerY() + 3.2f, 9.5f, ink, fNote.width() - 8);
  }
  if (fOpen) paintOpen(c, x, lit);

  // the picture (stereo dots, a scrolling wave / field / spectrogram, child views; the EQ curve is drawn here)
  if (!fPic.isEmpty()) {
    well(c, fPic, 3);
    if (fEqOn) drawEq(c, x);
  }
  paintTiles(c, x, col);
  // sends: a bar each with the return's name inside, and the pre/post switch
  if (fSendRows && !fSendArea.isEmpty()) {
    well(c, fSendArea, 4);
    const std::vector<int> rets = returnsFor(S, fTrack);
    for (int i = 0; i < fSendRows && i < (int)rets.size(); ++i) {
      const song::Track& R = S->tracks[rets[i]];
      const SkRect r = sendRect(i);
      const double lv = sendShown(i, R.id);
      const bool pre = sendPre(*t, R.id);
      // the amount as a bar over the whole width in the return's colour, the name inside it; in the hand the amount stands in the name's place
      const SkRect bar = sendBar(r);
      const float rad = corner(2, kCtlR);
      c->drawRRect(SkRRect::MakeRectXY(bar, rad, rad), fillP(pageC(kRow)));
      SkRect fill = bar;
      fill.fRight = bar.left() + bar.width() * (float)std::clamp(lv, 0.0, 1.0);
      if (fill.width() > 0.5f) c->drawRRect(SkRRect::MakeRectXY(fill, std::min(rad, fill.width() / 2), std::min(rad, fill.width() / 2)), fillP(mix(shownCol(R.color), pageC(kRow), 0.5f)));
      lit.edge(bar, rad);  // the P beside it shines on it
      if (fThrownTo == R.id && now() - fThrownT < 0.45) c->drawRRect(SkRRect::MakeRectXY(bar, rad, rad), fillP(shownCol(R.color)));  // just thrown into
      const bool held = fDrag == Send && fDragIndex == i && fLiveSend >= 0;
      if (held) drawTxt(c, x, std::to_string((int)std::lround(lv * 100)) + "%", bar.left() + 4, bar.centerY() + 3.3f, 9, ink, bar.width() - 6, false, true);
      else drawFit(c, x, R.name, bar.left() + 4, bar.centerY() + 3.3f, 9, 8, lv > 0 ? ink : lab, bar.width() - 6);
      const SkRect pr = sendPRect(r);
      c->drawRRect(SkRRect::MakeRectXY(pr, corner(2, kMarkR), corner(2, kMarkR)), fillP(pre ? th.accentFill : pageC(kRow)));
      lit.edge(pr, corner(2, kMarkR), pre);
      drawTxt(c, x, "P", pr.centerX(), pr.centerY() + 3.2f, 9, pre ? th.onAccent : lab, 99, true, false, true);
    }
  }
  // output: the target's colour dot, its name, a small arrow
  if (!fOut.isEmpty()) paintOut(c, x);
  // the Master's loudness (short term), big; a bar with the target's mark; the true peak and the target under it
  if (!fLoud.isEmpty()) {
    const LoudTarget& T = targetOf(o);
    // everything here is drawn from the values as shown, to one decimal: the block is drawn again only when one of them
    // changes (MixerStrip::meter), so a part drawn finer than that would differ from a full redraw
    auto shown = [](float v) { return std::lround(std::clamp(v, -99.f, 99.f) * 10) / 10.f; };
    const float ls = shown(fLufsS);
    const bool on = ls > -69;
    char a[16], tp[48];
    if (on) std::snprintf(a, sizeof a, "%.1f", ls);
    else std::snprintf(a, sizeof a, "-");
    const float big = fLoud.width() < 96 ? 16 : 20, aw = txtW(x, a, big, true, true);
    drawTxt(c, x, a, fLoud.left(), fLoud.top() + 17, big, th.ink, fLoud.width() - 14, false, true, true);
    const char* unit = fLoud.left() + aw + 4 + txtW(x, "LUFS-S", 9, false, true) <= fLoud.right() ? "LUFS-S" : "LUFS";
    if (fLoud.left() + aw + 4 + txtW(x, unit, 9, false, true) <= fLoud.right()) drawTxt(c, x, unit, fLoud.left() + aw + 4, fLoud.top() + 17, 9, lab, 60, false, true);
    const bool hot = fP->peakOf("@master") > 1;  // the clip light: red once the Master went over 0 dB, until it is clicked
    c->drawCircle(fLoud.right() - 5, fLoud.top() + 6, 3, fillP(hot ? 0xffff3b3b : pageC(0xff2c2e36)));
    const SkRect bar = SkRect::MakeLTRB(fLoud.left(), fLoud.top() + 23, fLoud.right(), fLoud.top() + 26);
    auto at = [&](float v) { return bar.left() + std::clamp((v + 36) / 36, 0.f, 1.f) * bar.width(); };
    c->drawRRect(SkRRect::MakeRectXY(bar, 1.5f, 1.5f), fillP(pageC(kRow)));
    if (on) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(bar.left(), bar.top(), at(ls), bar.bottom()), 1.5f, 1.5f), fillP(ls > T.lufs + 1 ? th.warn : th.ok));
    c->drawRect(SkRect::MakeLTRB(at(T.lufs) - 1, bar.top() - 2, at(T.lufs) + 1, bar.bottom() + 2), fillP(pageC(0xfff2f3f7)));
    const float tdb = shown(fTp > 1e-6f ? 20 * std::log10(fTp) : -99.f);
    if (tdb < -90) std::snprintf(tp, sizeof tp, "Peak -");
    else std::snprintf(tp, sizeof tp, "Peak %.1f", tdb);
    char tg[32];
    std::snprintf(tg, sizeof tg, "\xC2\xB7 target %g", T.lufs);
    // both at 9 points, or a little smaller where only that lets the target stand beside the peak
    float size = 9;
    auto both = [&] { return txtW(x, tp, size, false, true) + 5 + txtW(x, tg, size, false, true) <= fLoud.width(); };
    if (!both()) { size = 8.5f; if (!both()) size = 9; }
    const bool target = both();
    drawTxt(c, x, tp, fLoud.left(), fLoud.top() + 38, size, tdb > T.dbtp ? th.rec : lab, fLoud.width(), false, true);
    if (target) drawTxt(c, x, tg, fLoud.left() + txtW(x, tp, size, false, true) + 5, fLoud.top() + 38, size, lab, 99, false, true);
  }
  {
    auto readout = [&](const SkRect& r, const std::string& name, const std::string& val, SkColor ink) {
      const float vw = txtW(x, val, 9, false, true), rad = corner(4, kCtlR);
      c->drawRRect(SkRRect::MakeRectXY(r, rad, rad), fillP(pageC(kRow)));
      drawFit(c, x, name, r.left() + 5, r.top() + 10.2f, 9, 8, lab, r.width() - 13 - vw);
      drawTxt(c, x, val, r.right() - 5 - vw, r.top() + 10.2f, 9, ink, r.width(), false, true);
    };
    if (!fGuardRst.isEmpty()) {
      char gv[24];
      std::snprintf(gv, sizeof gv, "%+.1f dB", fP->guardDb());
      readout(fGuardRst, "Guard", gv, fP->guardDb() < -0.05f ? th.warn : th.ink);
    }
    if (!fTruePk.isEmpty()) {  // red over the limit of the loudness target, amber within 1 dB of it
      const float d = fTpMax > 1e-5f ? 20 * std::log10(fTpMax) : -99, lim = targetOf(o).dbtp;
      readout(fTruePk, "True peak", signedText(d, d > -90), d > lim ? 0xffff6b6b : d > lim - 1 ? th.warn : th.ink);
    }
    if (!fTarget.isEmpty()) {
      const LoudTarget& T = targetOf(o);
      const bool on = fLufsS > -69;
      const float d = fLufsS - T.lufs;
      char n[24];
      std::snprintf(n, sizeof n, "Target %g", T.lufs);
      readout(fTarget, n, signedText(d, on) + (on ? " LU" : ""), !on ? lab : std::fabs(d) <= 1 ? th.ok : d > 3 ? 0xffff6b6b : d > 1 ? th.warn : th.ink);
      const SkRect q = SkRect::MakeLTRB(fTarget.left() + 5, fTarget.bottom() - 8, fTarget.right() - 5, fTarget.bottom() - 4);
      auto at = [&](float v) { return q.left() + std::clamp((v + 12) / 18, 0.f, 1.f) * q.width(); };
      c->drawRRect(SkRRect::MakeRectXY(q, 2, 2), fillP(pageC(kWell)));
      c->drawRect(SkRect::MakeLTRB(at(-1), q.top(), at(1), q.bottom()), fillP(0x733ecf8e));
      c->drawRect(SkRect::MakeLTRB(at(0) - 0.5f, q.top() - 1, at(0) + 0.5f, q.bottom() + 1), fillP(lab));
      if (on) c->drawRect(SkRect::MakeLTRB(at(d) - 1, q.top() - 1.5f, at(d) + 1, q.bottom() + 1.5f), fillP(SK_ColorWHITE));
    }
    if (!fStereo.isEmpty()) {  // +1 = left and right are the same, 0 = very wide, below 0 cancels in mono
      const bool on = std::max(fL, fR) > 1e-3f;
      readout(fStereo, "Stereo", on ? signedText(fCorr, true, 2) : "–", on && fCorr < 0 ? 0xffff6b6b : on ? th.ink : lab);
      const SkRect q = SkRect::MakeLTRB(fStereo.left() + 5, fStereo.bottom() - 8, fStereo.right() - 5, fStereo.bottom() - 4);
      const float px = q.centerX() + std::clamp(fCorr, -1.f, 1.f) * q.width() / 2;
      c->drawRRect(SkRRect::MakeRectXY(q, 2, 2), fillP(pageC(kWell)));
      c->drawRect(SkRect::MakeLTRB(q.centerX() - 0.5f, q.top() - 1, q.centerX() + 0.5f, q.bottom() + 1), fillP(lab));
      if (on) c->drawRect(SkRect::MakeLTRB(std::min(px, q.centerX()), q.top(), std::max(px, q.centerX()), q.bottom()), fillP(fCorr < 0 ? 0xffff6b6b : th.ok));
    }
  }
  // the level: the 0 dB line across the channel, the dB numbers, the well the bars stand in (the bars are a child view)
  {
    const SkRect rail = fFader;
    const bool brief = rail.height() < 190, tiny = rail.height() < 64;  // brief: 24 and 40 would stand on each other
    const bool nums = o.scale && !fShortMaster && !tiny;
    const float numL = kIn + 1;
    {
      const int n = fShortMaster ? (int)kColumn : o.fader;
      const SkColor in = th.light ? mix(col, th.display, 0.13f) : th.flat ? pageC(kWell) : mix(col, pageC(kWell), 0.13f);  // a little of the channel's colour in the well (the flat look: a plain one)
      // the lines of the scale go behind the bars, from the numbers to the channel's edge
      for (double db : {6., 0., -12., -24., -40.}) {
        const float yy = std::round(rail.bottom() - faderPos(std::pow(10, db / 20)) * rail.height());
        if (!nums || o.numbers == MixerOpts::kThree || (brief && db == -40)) { if (db != 0) continue; }
        c->drawRect(SkRect::MakeLTRB(nums ? numL + 11 : kIn, yy - 0.5f, fOpen ? rail.right() + 11 : b.right() - kIn - (fOpen ? 0 : column()), yy + 0.5f), fillP(pageC(db == 0 ? 0xff43474f : 0xff2b2e37)));
      }
      ColumnInks k = columnInks(x);
      k.well = in;
      paintColumnGround(c, n, master(), fMid, rail.top(), rail.bottom(), capRect().centerY(), k);
    }
    struct Tick { double db; const char* t; };
    const bool finer = fOpen == MixerPanel::kSecLevel && !brief;  // the opened level: every 6 dB
    // small, and faint until the channel is pointed at or selected (Settings > Mixer > dB numbers)
    const SkColor quiet = o.numbers == MixerOpts::kFaint && !sel && !hovered() && !fOpen ? mix(lab, levelBlock(), 0.88f) : lab;  // still readable (roast r1-dim)
    for (Tick k : {Tick{6, "+6"}, Tick{0, "0"}, Tick{-6, "-6"}, Tick{-12, "-12"}, Tick{-18, "-18"}, Tick{-24, "-24"}, Tick{-40, "-40"}}) {
      if (!nums || (brief && k.db == -40) || (!finer && (k.db == -6 || k.db == -18))) continue;
      if (o.numbers == MixerOpts::kThree && !finer && k.db != 0 && k.db != -12 && k.db != -40) continue;
      const float yy = rail.bottom() - faderPos(std::pow(10, k.db / 20)) * rail.height();
      drawTxt(c, x, k.t, numL + 12 - txtW(x, k.t, 8), std::min(yy + 2.9f, rail.bottom()), 8, k.db == 0 && quiet == lab ? ink : quiet, 99);
    }
    if (o.shows == MixerOpts::kK14) {  // where a good average level stands
      const float y = std::round(fCol.bottom() - faderPos(std::pow(10, -14 / 20.0)) * fCol.height());
      for (float mx : {fCol.left() - 5, fCol.right() + 1}) c->drawRect(SkRect::MakeXYWH(mx, y, 4, 1), fillP(th.warn));
    }
    if (nums && o.numbers == MixerOpts::kMarked)  // short marks between the numbers
      for (double db : {3., -3., -6., -9., -18., -30.}) {
        const float yy = std::round(rail.bottom() - faderPos(std::pow(10, db / 20)) * rail.height());
        c->drawRect(SkRect::MakeLTRB(numL + 8, yy - 0.5f, numL + 12, yy + 0.5f), fillP(mut));
      }
  }
  if (!fImpact.isEmpty()) paintImpact(c, x);
  if (!fNum.isEmpty()) {
    const std::string v = dbText(gain());
    const bool beside = !fPeak.isEmpty() && fPeak.top() == fNum.top();
    if (beside) drawTxt(c, x, v, fNum.right() - 3 - txtW(x, v, 10, false, true), fNum.top() + 10.8f, 10, ink, fNum.width(), false, true);
    else drawTxt(c, x, v, fShortMaster ? fFader.centerX() : fNum.centerX(), fNum.top() + 10.8f, 10, sel ? ink : lab, fNum.width(), true, true);
  }
  if (!fOpenReads.isEmpty()) paintOpenReads(c, x);
  if (!fPeak.isEmpty()) {
    const float pk = fP->peakOf(master() ? "@master" : t ? t->id : "");
    if (!fNum.isEmpty() && fPeak.top() == fNum.top()) drawTxt(c, x, peakText(pk), fPeak.left() + 3, fNum.top() + 10.8f, 9, pk > 1 ? th.rec : lab, fPeak.width() - 3, false, true);
    else drawTxt(c, x, peakText(pk), fPeak.centerX(), fPeak.bottom() - 2, 9, pk > 1 ? th.rec : lab, fPeak.width(), true, true);
  }
  paintPanGround(c, x);
  if (t && !fMute.isEmpty()) {
    calmBtn(lit, c, x, fMute, like.activator == 1 ? std::to_string(fTrack + 1) : like.activator ? "" : "M", muteLit, muteCol, like.mute ? keyInk(muteCol) : SK_ColorBLACK, sel);
    if (like.activator == 2) c->drawCircle(fMute.centerX(), fMute.centerY(), 3.5f, fillP(muteLit ? keyInk(muteCol) : muteCol));
    calmBtn(lit, c, x, fSolo, "S", t->solo, soloCol, like.solo ? keyInk(soloCol) : SK_ColorWHITE, sel);
    if (!fArm.isEmpty()) {
      calmBtn(lit, c, x, fArm, "", armed, 0xffef4b4b, SK_ColorWHITE, sel);
      c->drawCircle(fArm.centerX(), fArm.centerY(), 3.2f, fillP(armed ? SK_ColorWHITE : 0xffc2484c));
    }
  }
  if (t && !fRoute.isEmpty()) paintRoute(c, x, lit, sel);
  if (checks) {
    calmBtn(lit, c, x, fMonoR, "Mono", mono, th.warn, SK_ColorBLACK, sel);
    calmBtn(lit, c, x, fDimR, "Dim", dim, th.warn, SK_ColorBLACK, sel);
    calmBtn(lit, c, x, fSwapR, "L/R", swap, th.warn, SK_ColorBLACK, sel);
  }
}

// Three slanted strokes (Ilja likes REAPER's route button, ours is flat): it plays somewhere, it sends, something comes in
void MixerStrip::paintRoute(SkCanvas* c, const Ctx& x, Lit& lit, bool sel) {
  calmBtn(lit, c, x, fRoute, "", false, 0, 0, sel);
  const bool sends = sendsOut(), comes = !feeders().empty();
  const bool on[3] = {true, sends, comes};
  static constexpr SkColor kOn[3] = {0xff3fd39a, 0xffecc53f, 0xff4f9dff};  // colour: the three ways, the same in every theme
  const float k = std::min(1.f, fRoute.width() / 18), x0 = fRoute.centerX() - 6.5f * k, y0 = fRoute.centerY() - 5;
  for (int i = 0; i < 3; ++i) {
    SkPathBuilder p;
    const float l = x0 + i * 4.2f * k;
    p.moveTo(l, y0 + 10).lineTo(l + 3 * k, y0).lineTo(l + 5.6f * k, y0).lineTo(l + 2.6f * k, y0 + 10).close();
    c->drawPath(p.detach(), fillP(on[i] ? pageC(kOn[i]) : withAlpha(x.th.ink, 0.28f)));
  }
}

void MixerStrip::paintConsoleOver(SkCanvas* c, const Ctx& x) {
  const Theme& th = x.th;
  const song::Track* t = trk();
  if (fP->focused(fTrack)) c->drawRRect(SkRRect::MakeRectXY(edgeBox(), corner(5, kBoxR), corner(5, kBoxR)), strokeP(th.accent, 2));
  // the fader's cap, over the levels
  const SkRect cap = capRect();
  const float yy = cap.centerY();
  if (fCapW > 0) {
    const int n = fShortMaster ? (int)kColumn : opt().fader;
    paintColumnSign(c, n, fMid, std::round(yy), columnInks(x));
    if (n == kNumberCap) drawTxt(c, x, dbText(gain()), fMid, std::round(yy) + 3.6f, 10, th.well, 40, true, true);
  }
  if (fDrag == Fader && fNum.isEmpty()) {  // the value while dragging, beside the cap, unless it stands under the fader
    const std::string v = dbText(gain());
    drawTxt(c, x, v, std::min(cap.right() + 9, fW - 4 - txtW(x, v, 9.5f, false, true)), yy - 7, 9.5f, inkC(), 99, false, true);
  }
  if (!fPan.isEmpty()) paintPan(c, x);
  // a Clash mark on every picture (Settings > Mixer > Clash marks): the channel that fights this one for the same part of
  // the sound, as its number in red. The Clash picture says it itself.
  if (fRival >= 0 && fP->opts.clashMarks && !fPic.isEmpty() && picture() != MixerOpts::kClash) {
    const std::string n = fP->rivalName(fRival);
    const float w = txtW(x, n, 9, true, true) + 7;
    const SkRect r = SkRect::MakeXYWH(fPic.right() - w - 3, fPic.top() + 3, w, 12);
    c->drawRect(r, fillP(0xe60b0c10));
    drawTxt(c, x, n, r.centerX(), r.bottom() - 2.7f, 9, 0xffff4b6a, 99, true, true, true);
  }
  paintClip(c);
  if ((fOnGrip || fDrag == Grip) && !gripRect().isEmpty()) c->drawRect(SkRect::MakeLTRB(fW - kIn, 0, fW, fH), fillP(withAlpha(th.accent, fDrag == Grip ? 1.f : 0.7f)));  // the edge that sets the width: beside the controls
}

std::vector<std::pair<std::string, SkRect>> MixerStrip::parts() const {
  return {{"Effects", fFxArea}, {"Sends", fSendArea}, {"Out", fOut}, {"Stereo", fPan}, {"Volume", fLevelBlock}};
}

}  // namespace fn::ui
