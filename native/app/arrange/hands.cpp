// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: moving around the arrangement by hand, the way the old app worked. Empty space is dragged like paper and
// glides on when it is let go; double-clicks make things; the edges of a header make the tracks taller; the handles on
// an audio clip set its gain and the curve of its fades. The glide runs on the window's frame clock, only while it moves.
#include <algorithm>
#include <chrono>
#include <cmath>

#include "arrange/range_box.h"
#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "clipfx/tools.h"
#include "core/ui/anim.h"
#include "core/ui/grab.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/effects/SkDashPathEffect.h"
#include "mixer/mixer.h"

namespace fn::ui {

// ---- the glide
double (*ArrTimeline::handClock)() = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };

void ArrTimeline::handDown(SkPoint p) {
  fVel = {0, 0};
  fTrail.clear();
  handTrail(p);
}
void ArrTimeline::handTrail(SkPoint p) {  // where the pointer was in the last tenth of a second
  const double t = handClock();
  fTrail.push_back({t, p});
  while (fTrail.size() > 2 && t - fTrail.front().first > 0.1) fTrail.erase(fTrail.begin());
}
void ArrTimeline::handDrag(SkPoint p) {
  handTrail(p);
  if (!(fS->playing() && fS->follow)) fS->fV.x0 = fView0.x0 - (p.x() - fP0.x()) / fS->fV.ppb;  // Follow holds the view in time
  fS->fV.y0 = fView0.y0 - (p.y() - fP0.y());
  fS->roam();
  fS->roamTop();
  fS->viewChanged(ArrangeScreen::Moved::Place);
}
void ArrTimeline::handUp() {
  if (fTrail.size() < 2) return;
  const auto [t0, a] = fTrail.front();
  const auto [t1, b] = fTrail.back();
  fTrail.clear();
  if (handClock() - t1 > 0.06 || t1 - t0 < 0.008) return;  // held still before letting go
  const float dt = float((t1 - t0) * 1000);
  fVel = {-(b.x() - a.x()) / dt, -(b.y() - a.y()) / dt};  // points per millisecond of the view
  if (fS->playing() && fS->follow) fVel.fX = 0;
  if (std::hypot(fVel.x(), fVel.y()) < 0.25f || Tween::instant) { fVel = {0, 0}; return; }
  fGlideT = now();
  animate();
}
// ---- the wheel: every notch adds to what is left to do, and that eases out
void ArrTimeline::wheelStart() {
  fVel = {0, 0};
  if (fWheel.on()) return;
  fWheelT = now();
  animate();
}
void ArrTimeline::wheelPan(float dx, float dy, bool precise) {
  if (precise || Tween::instant) {  // a trackpad is smooth by itself
    fVel = {0, 0};
    fS->scrollBy(-dx / fS->fV.ppb, -dy);
    return;
  }
  wheelStart();
  fWheel.x += dx;
  fWheel.y += dy;
}
void ArrTimeline::wheelZoomBy(double f, float x, float y, bool tall) {
  if (Tween::instant) { fS->zoomView(f, x, y, tall); return; }
  wheelStart();
  fWheel.zoom += std::log(f);
  fWheelX = x;
  fWheelTall = tall;
  fWheelZy = y;
}
void ArrTimeline::wheelHeightBy(double f, float y) {
  if (Tween::instant) { fS->tallerAt(f, fS->fV.y0 + y); return; }
  wheelStart();
  fWheel.tall += std::log(f);
  fWheelY = y;
}
bool ArrTimeline::wheelStep(double t) {
  if (!fWheel.on()) return false;
  const double k = 1 - std::exp(-std::clamp(t - fWheelT, 1 / 240.0, 0.064) / 0.04);
  fWheelT = t;
  auto part = [k](double& left, double end) {
    const double d = std::fabs(left) < end ? left : left * k;
    left -= d;
    return d;
  };
  const double dx = part(fWheel.x, 0.4), dy = part(fWheel.y, 0.4), z = part(fWheel.zoom, 0.003), h = part(fWheel.tall, 0.003);
  if (dx != 0 || dy != 0) fS->scrollBy(-dx / fS->fV.ppb, (float)-dy);
  if (z != 0) fS->zoomView(std::exp(z), fWheelX, fWheelZy, fWheelTall);
  if (h != 0) fS->tallerAt(std::exp(h), fS->fV.y0 + fWheelY);
  return fWheel.on();
}

bool ArrTimeline::tick(double t) {
  const bool pic = fS->picStep(t), wheel = wheelStep(t), names = nameStep(t), waves = waveStep(t) || wheel || pic || names;
  if (fVel.x() == 0 && fVel.y() == 0) return waves;
  const double dt = std::clamp((t - fGlideT) * 1000, 0.0, 50.0), k = std::pow(0.998, dt), way = (1 - k) / -std::log(0.998);
  fGlideT = t;
  ArrView& v = fS->fV;
  const double x = v.x0;
  const float y = v.y0, dx = fVel.x() * (float)way, dy = fVel.y() * (float)way;
  v.x0 += dx / v.ppb;
  v.y0 += dy;
  fS->roam();
  fS->roamTop();
  fS->viewChanged(ArrangeScreen::Moved::Place);
  // at the start or the end of the song that direction stops
  fVel.fX = std::fabs(dx) > 0.01f && std::fabs(v.x0 - x) * v.ppb <= 0.01 ? 0 : fVel.x() * (float)k;
  fVel.fY = std::fabs(dy) > 0.01f && std::fabs(v.y0 - y) <= 0.01f ? 0 : fVel.y() * (float)k;
  if (std::hypot(fVel.x(), fVel.y()) < 0.02f) fVel = {0, 0};
  return waves || fVel.x() != 0 || fVel.y() != 0;
}

// ---- quiet waves grow under the pointer

float ArrTimeline::quietZoom(const song::Clip& k) const {
  const song::Song* S = fS->fSong.get();
  if (!waveHover || k.midi || fHeld) return 1;
  auto it = S->peaks.find(k.buf);
  if (it == S->peaks.end() || it->second.n() <= 0) return 1;
  const song::Peaks& P = it->second;
  const double bin = P.frames / P.sr / P.n() * S->bpm / 60;  // beats
  int m = 0;
  for (int i = std::max(0, (int)(k.off / bin)), n = std::min(P.n(), (int)std::ceil((k.off + k.len) / bin)); i < n; ++i)
    m = std::max({m, std::abs((int)P.mm[2 * i]), std::abs((int)P.mm[2 * i + 1])});
  const float p = m / 32767.f * std::max(1.f, gainShare(k));  // a clip turned down stays as low as it plays
  return p <= 0.0005f || p >= 0.8f ? 1 : std::min(16.f, 0.836f / p);
}

void ArrTimeline::waveTargets() {
  const song::Song* S = fS->fSong.get();
  if (!S || !window()) return;
  int a, b;
  const bool on = !fHover.clipId.empty() && S->findClip(fHover.clipId, a, b);
  const float z = on ? quietZoom(S->tracks[a].clips[b]) : 1;
  bool known = false, move = false;
  const double now = window()->now();
  for (auto& w : fWaves) {
    const float to = on && w.id == fHover.clipId ? z : 1;
    known |= on && w.id == fHover.clipId;
    if (to != w.to) { w.from = w.z; w.to = to; w.t0 = now; move = true; }
  }
  if (on && !known && z > 1.01f) { fWaves.push_back({fHover.clipId, 1, 1, z, now}); move = true; }
  if (move) animate();
}

bool ArrTimeline::waveStep(double now) {
  bool more = false;
  for (size_t i = fWaves.size(); i-- > 0;) {
    WaveZoom& w = fWaves[i];
    if (w.z == w.to && w.to != 1) continue;  // stands
    const double u = Tween::instant ? 1 : std::clamp((now - w.t0) / 0.12, 0.0, 1.0);
    w.z = u >= 1 ? w.to : w.from + (w.to - w.from) * float(1 - std::pow(1 - u, 3));
    int a, b;
    if (fS->fSong && fS->fSong->findClip(w.id, a, b)) invalidate(clipRect(a, b));
    if (u < 1) more = true;
    else if (w.to == 1) fWaves.erase(fWaves.begin() + (long)i);
  }
  return more;
}

// ---- double-clicks on empty space
void ArrTimeline::emptyDouble(SkPoint p) {
  song::Song* S = fS->fSong.get();
  const float yc = p.y() + fS->fV.y0;
  const int ti = fS->trackAtY(yc);
  const SkRect wr = winRect();
  const SkPoint at{wr.left() + p.x() * winScale(), wr.top() + p.y() * winScale()};
  // under the tracks: a small search for the instrument of a new one (Ilja, 25 Dec 2026, BR7); a right-click has the menu
  if (ti < 0) {
    if (fS->quickInstrument) fS->quickInstrument(-1, at); else fS->emptyMenu(at);
    return;
  }
  const song::Track& t = S->tracks[ti];
  if (t.group || t.bus) return;
  const double b = std::max(0.0, beatAt(p.x()));
  if (t.kind == "audio") {
    if (fS->importAudioAt) fS->importAudioAt(ti, fS->snapBeat(b, false));
    return;
  }
  if (!t.inst && !t.frozen && fS->quickInstrument) { fS->quickInstrument(ti, at); return; }
  const std::string id = S->addMidiClip(ti, S->sigs.barAt(b), 4 * S->sigs.at(b).barLen());
  if (id.empty()) return;
  fS->edited();
  fS->select({id}, false);
  fS->selectTrack(ti);
  fS->openPianoRoll(id);
}

// ---- a clip dropped where it has no track: a new one appears for it
int ArrTimeline::ghostRow(SkPoint p) const {
  const song::Song* S = fS->fSong.get();
  int ti, ci;
  if (!S || fOrig.empty() || !S->findClip(fClipId, ti, ci)) return -1;
  const bool midi = S->tracks[ti].clips[ci].midi;
  for (const Orig& o : fOrig) {  // a mixed block or one from several tracks keeps its shape instead
    int a, b;
    if (!S->findClip(o.id, a, b) || a != ti || S->tracks[a].clips[b].midi != midi) return -1;
  }
  const float yc = p.y() + fS->fV.y0;
  if (yc >= fS->masterTop()) return (int)S->tracks.size();
  const int row = fS->trackAtY(yc);
  if (row < 0) return -1;
  return S->tracks[row].sound() ? -1 : row + 1;
}
void ArrTimeline::drawGhost(SkCanvas* c, const Ctx& x) {
  int ti, ci;
  if (!fS->fSong->findClip(fClipId, ti, ci)) return;
  const song::Track& t = fS->fSong->tracks[ti];
  const song::Clip& k = t.clips[ci];
  const float y = (fGhost < (int)fS->fSong->tracks.size() ? fS->rowTop(fGhost) : fS->masterTop()) - fS->fV.y0, w = bounds().width();
  const float h = std::max(44.f, float(fS->fV.rowH));
  c->drawRect(SkRect::MakeXYWH(0, y, w, h), fillP(withAlpha(x.th.bg, 0.92f)));
  c->drawRect(SkRect::MakeXYWH(0, y, w, h), fillP(withAlpha(t.color, 0.08f)));
  SkPaint dash = lineP(t.color, 1.5f);
  const float on[] = {6, 5};
  dash.setPathEffect(SkDashPathEffect::Make(on, 0));
  c->drawRect(SkRect::MakeXYWH(1.5f, y + 1.5f, w - 3, h - 3), dash);
  c->drawRect(SkRect::MakeXYWH(0, y, 3, h), fillP(t.color));
  textAt(c, x, k.midi ? "New MIDI track: let go to create it" : "New audio track: let go to create it", 12, y + 16, 12, pageC(0xffe8f6ff), false, true);
  for (const Orig& o : fOrig) {
    int a, b;
    if (!fS->fSong->findClip(o.id, a, b)) continue;
    const song::Clip& q = fS->fSong->tracks[a].clips[b];
    const SkRect r = SkRect::MakeXYWH(xOf(q.start), y + 22, float(q.len * fS->fV.ppb), h - 26);
    c->drawRoundRect(r, 3, 3, fillP(withAlpha(t.color, 0.55f)));
    c->drawRoundRect(r.makeInset(0.5f, 0.5f), 3, 3, ui::curveP(SK_ColorWHITE, 1));
    c->save();
    c->clipRect(r);
    textAt(c, x, q.name, r.left() + 6, r.top() + 13, 11, SK_ColorWHITE, false);
    c->restore();
  }
}
void ArrTimeline::dropGhost() {
  song::Song* S = fS->fSong.get();
  const int row = fGhost;
  fGhost = -1;
  std::vector<std::string> ids{fClipId};
  for (const Orig& o : fOrig) if (o.id != fClipId) ids.push_back(o.id);
  const std::string name = S->clipsToNewTrack(ids, row, true);
  landed();
  S->endGesture();
  if (fCopied && fLink && fCopySrc.size() == fCopyIds.size() && S->linkClips(fCopySrc, fCopyIds)) S->squashSince(fSteps0, "Linked copy");
  fS->edited(true);
  if (name.empty()) return;
  fS->selectTrack(std::min(row, (int)S->tracks.size() - 1));
  if (window()) window()->notify("New track \u201c" + name + "\u201d", 1);
}

// ---- track and lane height, dragged at the edges of a header: the row under the hand keeps its middle in place
void ArrangeScreen::setLaneHeight(float h) {
  h = std::clamp(h, 20.f, 180.f);
  if (h == fV.laneH) return;
  fV.laneH = h;
  updateRows();
  viewChanged();
}

int ArrHeaders::edgeAt(SkPoint p, int* track, int* lane) const {
  int l = -1;
  const float yc = p.y() + fS->fV.y0;
  const int ti = fS->fSong ? fS->trackAtY(yc, &l) : -1;
  if (ti < 0 || yc >= fS->masterTop()) return 0;
  const float top = l < 0 ? fS->fRowY[ti] : fS->laneTop(ti, l), h = l < 0 ? fS->rowHeight(ti) : fS->laneHeight(ti, l);
  if (l >= 0 && fS->autoLane(ti, l) && (yc < top || yc > top + h)) return 0;  // the Automation editor's part of it
  if (track) *track = ti;
  if (lane) *lane = l;
  const float grab = 4 + (fEdgeHover ? kGrabHold : 0);
  const int side = yc > top + h - grab ? 1 : yc < top + grab && (l < 0 ? ti > 0 : true) ? -1 : 0;
  return side && !onControl(ti, l, p) ? side : 0;
}
// a row's buttons and sliders keep all of what is drawn of them, also in a low row where they reach its edge
bool ArrHeaders::onControl(int t, int l, SkPoint p) const {
  auto in = [&](const SkRect& r) { return !r.isEmpty() && r.contains(p.x(), p.y()); };
  if (l >= 0) {
    if (fS->fSong->tracks[(size_t)t].lanes[(size_t)l].take >= 0) return false;
    return (l == 0 && in(laneButton(t, 0, -1))) || in(laneButton(t, l, 0)) || in(laneButton(t, l, 1)) || in(trimRect(t, l));
  }
  for (int i = 0; i < 8; ++i) if (in(buttonRect(t, i))) return true;
  if (in(volRect(t)) || in(panRect(t)) || in(outRect(t)) || (fS->fSong->tracks[(size_t)t].group && in(foldRect(t)))) return true;
  if (fS->hdrGrid(t)) for (int k : {HpFreeze, HpByp, HpOut, HpSends, HpColor, HpPhase, HpMono, HpMagnet}) if (in(gridRect(t, k))) return true;
  for (const SkRect& r : versionRects(t).chip) if (in(r)) return true;
  return false;
}
bool ArrHeaders::sizeDown(SkPoint p) {
  fSizeSide = edgeAt(p, &fSizeTrack, &fSizeLane);
  if (!fSizeSide) return false;
  const bool lane = fSizeLane >= 0;
  if (lane) fS->setLaneThin(fSizeTrack, fSizeLane, false);
  if (!lane && fS->collapsed) {  // dragging a thin row opens the rows again, from the height they have now
    fS->collapsed = false;
    fS->fV.scale = fS->minTrackScale();
    fS->updateRows();
  }
  fSizeH0 = lane ? fS->laneHeight(fSizeTrack, fSizeLane) : fS->fV.rowH * fS->fV.scale;
  fSizeMid = (lane ? fS->laneTop(fSizeTrack, fSizeLane) + fS->laneHeight(fSizeTrack, fSizeLane) / 2 : fS->fRowY[fSizeTrack] + fS->rowHeight(fSizeTrack) / 2) - fS->fV.y0;
  return true;
}
void ArrHeaders::sizeDrag(SkPoint p) {
  const float h = fSizeH0 + 2 * fSizeSide * (p.y() - fP0.y());
  if (fSizeLane >= 0 && fS->autoLane(fSizeTrack, fSizeLane)) fS->setAutoTall(h);
  else if (fSizeLane >= 0) fS->setLaneHeight(h);
  else fS->setTrackScale(std::clamp(h, 24.f, 240.f) / fS->fV.rowH);
  fS->fV.y0 = (fSizeLane >= 0 ? fS->laneTop(fSizeTrack, fSizeLane) + fS->laneHeight(fSizeTrack, fSizeLane) / 2 : fS->fRowY[fSizeTrack] + fS->rowHeight(fSizeTrack) / 2) - fSizeMid;
  fS->viewChanged();
}

// ---- the handles on an audio clip
float ArrTimeline::fadeX(const song::Clip& c, const SkRect& r, bool in) const {
  const float w = fadeSpot(float((in ? c.fi : c.fo) * fS->fV.ppb));
  return std::clamp(in ? r.left() + w : r.right() - w, r.left() + 9, std::max(r.left() + 9, r.right() - 9));
}
bool ArrTimeline::handleAt(const song::Clip& c, const SkRect& r, SkPoint p, ArrHit::Zone* z) const {
  if (c.midi) return false;
  const float base = r.bottom(), h = base - lineY(r), ly = lineY(r);
  const bool mine = handled(c) && fS->toolShown() == ArrangeScreen::Tool::Pointer;
  // the squares: the closer one where both are near
  if (mine && r.width() > 27 && p.y() > ly - 5 && p.y() < ly + 10) {
    const float a = std::fabs(p.x() - fadeX(c, r, true)), b = std::fabs(p.x() - fadeX(c, r, false));
    if (std::min(a, b) < 7 && p.x() > r.left() + 3 && p.x() < r.right() - 3) { *z = a <= b ? ArrHit::FadeIn : ArrHit::FadeOut; return true; }
  }
  auto dot = [&](double beats, double curve, al::FadeS s, bool in) {
    const float w = float(beats * fS->fV.ppb);
    if (w <= 14 || h < 12) return false;
    const float x = in ? r.left() + w / 2 : r.right() - w / 2;
    return std::hypot(p.x() - x, p.y() - (base - float(clipfx::fadeShape(0.5, curve, s)) * h)) < 7;
  };
  if (dot(c.fi, c.fic, c.fis, true)) { *z = ArrHit::FadeInCurve; return true; }
  if (dot(c.fo, c.foc, c.fos, false)) { *z = ArrHit::FadeOutCurve; return true; }
  if (!mine || !handleRoom(r) || p.x() < r.left() + 6 || p.x() > r.right() - 6) return false;  // the outer 6 points resize
  if (p.y() >= ly - 3 && p.y() < ly + slideH(r)) { *z = ArrHit::Gain; return true; }
  if (p.y() >= base - slideH(r) && p.y() < base) { *z = ArrHit::Slide; return true; }
  return false;
}
// The line, the squares and the lower edge, on every audio clip. Quiet until the pointer is there
void ArrTimeline::drawHandles(SkCanvas* c, const Ctx& x, const song::Clip& k, const SkRect& r, bool hover) const {
  const float base = r.bottom(), top = lineY(r), h = base - top;
  if (h < 4) return;
  const SkColor white = pageC(0xffffffff);
  const float wi = float(k.fi * fS->fV.ppb), wo = float(k.fo * fS->fV.ppb);
  const bool faded[2] = {wi >= 1, wo >= 1};
  auto fade = [&](float w, double curve, al::FadeS s, bool in, ArrHit::Zone z) {
    if (w < 1) return;
    SkPath line;
    const int n = std::clamp((int)(w / 3), 2, 48);
    for (int i = 0; i <= n; ++i) {
      const float u = (float)i / n, px = in ? r.left() + u * w : r.right() - u * w, py = base - float(clipfx::fadeShape(u, curve, s)) * h;
      if (i) line.lineTo(px, py); else line.moveTo(px, py);
    }
    SkPath shade = line;
    shade.lineTo(in ? r.left() : r.right(), top);
    shade.close();
    c->drawPath(shade, fillP(withAlpha(0xff000000, 0.35f)));
    SkPaint p = lineP(withAlpha(white, 0.7f), 1);
    p.setAntiAlias(true);
    c->drawPath(line, p);
    if (hover && w > 14 && h >= 12) c->drawCircle(in ? r.left() + w / 2 : r.right() - w / 2, base - float(clipfx::fadeShape(0.5, curve, s)) * h, fHover.zone == z ? 4 : 3, fillP(fHover.zone == z ? x.th.ink : withAlpha(x.th.ink, 0.6f)));
  };
  fade(wi, k.fic, k.fis, true, ArrHit::FadeInCurve);
  fade(wo, k.foc, k.fos, false, ArrHit::FadeOutCurve);
  if (!handled(k) || (!hover && (fS->latencyActive() || headShare(r) < 0.5f))) return;  // on a low clip the name floats there: only with the pointer
  const ArrHit::Zone z = hover ? fHover.zone : ArrHit::None;
  const float rest = k.mute ? 0.3f : hover ? 0.7f : 0.45f;
  if (handleRoom(r)) {
    const bool on = z == ArrHit::Gain;
    const float x0 = r.left() + std::max(wi, 0.f), x1 = r.right() - std::max(wo, 0.f);
    if (x1 > x0) c->drawRect(SkRect::MakeLTRB(x0, top - (on ? 1 : 0.5f), x1, top + (on ? 1 : 0.5f)), fillP(withAlpha(white, on ? 1 : rest)));
    if (z == ArrHit::Slide) c->drawRect(SkRect::MakeLTRB(r.left(), base - 2, r.right(), base), fillP(white));
    else if (hover) c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(r.centerX() - 9, base - 4, 18, 2), 1, 1), fillP(withAlpha(white, 0.7f)));
  }
  if (r.width() > 27)
    for (const bool in : {true, false}) {
      // of a repeated clip the first repeat fades in and the last one out; one inside has a square only when it fades itself
      if (k.chain >= 0 && !hover && !faded[in ? 0 : 1] && (in ? k.repI > 0 : k.repI + 1 < k.repN)) continue;
      const bool on = z == (in ? ArrHit::FadeIn : ArrHit::FadeOut);
      if (!hover && r.width() < 40 && !faded[in ? 0 : 1]) continue;  // a narrow clip: with the pointer
      const float s = on ? 3.5f : 2.5f, cx = fadeX(k, r, in);
      c->drawRect(SkRect::MakeLTRB(cx - s, top - s, cx + s, top + s), fillP(withAlpha(white, on ? 1 : std::min(1.f, rest + 0.25f))));
    }
  if (gainHeld(k)) {  // the number beside the hand, only while it is pulled
    char t[24];
    std::snprintf(t, sizeof t, "%+.1f dB", k.gain);
    const std::string s = k.gain == 0 ? "0 dB" : t;
    const float w = textW(x, s, 10, true) + 10, l = std::clamp(xOf(fB0) + 10, r.left() + 4, std::max(r.left() + 4, r.right() - w - 4));
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(l, top + 6, w, 15), 3, 3), fillP(SkColorSetARGB(200, 0x17, 0x19, 0x1c)));
    textAt(c, x, s, l + 5, top + 17, 10, 0xffffffff, true);
  }
}
void ArrTimeline::gainTo(float y, bool fine) {
  song::Song* S = fS->fSong.get();
  fGainBy += (fGainY - y) / (fine ? 30.0 : 3.0);
  fGainY = y;
  const double step = fine ? 10 : 2, db = std::clamp(std::round((fGain0 + fGainBy) * step) / step, std::min(fGain0, -24.0), std::max(fGain0, 12.0));
  if (fGroupOn) S->groupGain(fGroup, db - fGain0, true);
  else S->setClipGain(fClipId, db, true);
  fS->liveEdited();
}
// a double-click on a handle puts it back
bool ArrTimeline::resetHandle(const ArrHit& h) {
  song::Song* S = fS->fSong.get();
  const song::Clip c = S->tracks[h.track].clips[h.clip];
  bool ok = false;
  switch (h.zone) {
    case ArrHit::Blend: case ArrHit::BlendL: case ArrHit::BlendR: case ArrHit::BlendMid: case ArrHit::BlendCurve: return blendReset(h);
    case ArrHit::Repeat: case ArrHit::RepeatL: case ArrHit::ResizeR: case ArrHit::ResizeL: return closeEnd(h);
    case ArrHit::Gain:
      if (c.gain == 0) return false;  // nothing to put back: the double-click opens the clip
      for (const std::string& id : S->chainOf(c.id)) ok = S->setClipGain(id, 0, true) || ok;
      S->endGesture();
      break;
    case ArrHit::FadeIn: case ArrHit::FadeOut: case ArrHit::FadeInCurve: case ArrHit::FadeOutCurve: {
      const bool in = h.zone == ArrHit::FadeIn || h.zone == ArrHit::FadeInCurve, bend = h.zone == ArrHit::FadeInCurve || h.zone == ArrHit::FadeOutCurve;
      for (const std::string& id : S->editMates(c.id, in ? 0 : 1)) {
        int a, b;
        if (!S->findClip(id, a, b) || S->tracks[(size_t)a].clips[(size_t)b].midi) continue;
        const song::Clip k = S->tracks[(size_t)a].clips[(size_t)b];
        ok = (bend ? S->setFadeCurve(id, in, 0, true) : S->setFades(id, in ? 0 : k.fi, in ? k.fo : 0, true)) || ok;
      }
      S->endGesture();
      break;
    }
    default: return false;
  }
  if (ok) fS->edited();
  return true;
}

// ---- the Scissors: press and pull a line over the tracks; letting go cuts every clip it crosses
void ArrTimeline::cutLine(SkPoint p, bool free) {
  const SkRect old = cutRect();
  fCutBeat = std::max(0.0, fS->snapBeat(beatAt(p.x()), free));
  fCutY1 = p.y();
  invalidate(old.makeOutset(4, 4));
  invalidate(cutRect().makeOutset(4, 4));
}
SkRect ArrTimeline::cutRect() const {  // whole rows, from the first track touched to the last
  song::Song* S = fS->fSong.get();
  const float a = std::min(fP0.y(), fCutY1) + fS->fV.y0, b = std::max(fP0.y(), fCutY1) + fS->fV.y0;
  int t0 = fS->trackAtY(a), t1 = fS->trackAtY(b);
  if (t0 < 0 || !S) return SkRect::MakeEmpty();
  if (t1 < 0) t1 = (int)S->tracks.size() - 1;
  const float x = xOf(fCutBeat);
  return SkRect::MakeLTRB(x - 0.75f, fS->fRowY[t0] - fS->fV.y0, x + 0.75f, fS->fRowY[t1] + fS->rowHeight(t1) - fS->fV.y0);
}
void ArrTimeline::cutNow() {
  song::Song* S = fS->fSong.get();
  const SkRect r = cutRect();
  std::vector<std::string> ids;
  for (size_t i = 0; i < S->tracks.size(); ++i) {
    if (S->tracks[i].hidden) continue;
    const float y = fS->fRowY[i] - fS->fV.y0 + 1;
    if (y < r.top() || y > r.bottom()) continue;
    for (const song::Clip& c : S->tracks[i].clips) if ((fCutBeat > c.start + 1e-6 && fCutBeat < c.start + c.len - 1e-6) || (c.chain >= 0 && c.repI > 0 && std::fabs(fCutBeat - c.start) <= 0.01)) ids.push_back(c.id);  // also on a seam between two repeats
  }
  // a cut through a selected clip cuts the whole selection there
  for (const std::string& id : ids)
    if (fS->sel.count(id)) { for (const std::string& o : fS->sel) if (std::find(ids.begin(), ids.end(), o) == ids.end()) ids.push_back(o); break; }
  if (!ids.empty()) fS->splitAt(ids, fCutBeat);
}

bool ArrTimeline::cancelHand() {  // Esc while the scissors' line is out: nothing is cut
  if (fS->box()->cancel()) return true;
  if (quickCancel()) return true;
  if (fG == G::Lasso) { fG = G::None; fLasso.clear(); invalidate(); fS->box()->walk(); return true; }
  if (fG != G::Cut) return false;
  invalidate(cutRect().makeOutset(4, 4));
  fG = G::None;
  fS->snapHold(false);
  return true;
}

// ---- a track's channel in the Mixer (double right-click on its header)
void ArrangeScreen::showInMixer(int track) {
  if (!fMixer) return;
  if (track >= 0) selectTrack(track);
  if (fMixer->hidden()) toggleMixer();
  fMixer->focusStrip(track);
}

}  // namespace fn::ui
