// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: while the song scrolls, or runs under the playhead, its picture is kept and slides; only the strip that comes
// into view is drawn, and what stands still on the screen (a clip's name at the left edge). Before (2 Jan 2027) every frame of a
// scroll drew every clip again.
// - The picture: slide_pic.h. It is there only while something scrolls. The track headers do the same going up and down, and the
//   parts that float over the song are kept as one finished picture (Window::keepFloating), in a zoom too.
// - Once the scroll rests the song is drawn as always, straight into the window: what stands still is the same picture, pixel
//   for pixel, as without all this.
// - Anything out of the ordinary (a clip in the hand, the stage, an editor in a clip) draws as always: canSlide().
#include <algorithm>
#include <cmath>
#include <utility>

#include "arrange/arrange.h"
#include "arrange/clip_info.h"
#include "arrange/draw_util.h"
#include "arrange/measure.h"
#include "include/core/SkCanvas.h"
#include "mixer/blind.h"
#include "include/core/SkSurface.h"
#include "video/film_row.h"

namespace fn::ui {

bool ArrTimeline::slides = true;

namespace {
constexpr double kRest = 0.12, kRestPlaying = 0.5;  // seconds without a move: the scroll is over
const float kNames = getenv("KN") ? (float)atof(getenv("KN")) : 240; constexpr float kNamesMost = 480;     // points at the left edge that are drawn anew: names and read-outs stand there
}  // namespace

bool ArrTimeline::slidePlace(SkIPoint& at) const {
  const double k = pixelScale();
  return SlidePic::whole(fS->fV.x0 * fS->fV.ppb * k, double(fS->fV.y0) * k, at);
}

bool ArrTimeline::canSlide() const {
  const song::Song* S = fS->fSong.get();
  if (!slides || !S || S->liveOn || !window() || winScale() != 1) return false;
  if (fG != G::None && fG != G::Hand && fG != G::Pan && fG != G::Scrub) return false;
  if (fS->heldRow >= 0 || fS->laneSlide || fS->picOn() || fS->picShade() > 0 || fS->clipWork || !fS->autoSlot().isEmpty() || fS->recordingAudio) return false;
  if (stageLook.clips || stageLook.tracks || stageLook.lines || measureLook.waves || edge.gridR == "hatch" || fS->tool == ArrangeScreen::Tool::Warp) return false;
  if (fS->filmRow && !fS->filmRow->hidden()) return false;
  // an empty song says in the middle of the window what to do first
  return std::any_of(S->tracks.begin(), S->tracks.end(), [](const song::Track& t) { return !t.clips.empty(); });
}

void ArrTimeline::slid(bool zoomed) {
  const double t = now(), rest = fS->playing() ? kRestPlaying : kRest;
  if (t != fMovedAt) fMoves = fMovedAt >= 0 && t > fMovedAt && t - fMovedAt <= rest ? fMoves + 1 : 1;
  fMovedAt = t;
  if (fMoves >= 2) window()->keepFloating(true);  // a single step of a wheel draws as always
  wakeAt(t + rest);
  if (zoomed || !canSlide()) { fKept.drop(); invalidate(); return; }
  fKept.moved = true;
  fKept.guard = true;  // all of it goes on the screen, none of it has to be drawn
  invalidate();
  fKept.guard = false;
}

// the scroll is over, or was none: from here on everything is drawn as always
void ArrTimeline::keptEnd() {
  fMovedAt = -1;
  fMoves = 0;
  const bool shown = fKept.shown;
  fKept.drop();
  if (shown) invalidate();
  fS->fHeaders->keptEnd();
  if (Window* w = window()) w->keepFloating(false);
}

void ArrTimeline::wake(double t) {
  if (fMovedAt < 0) return;
  const double due = fMovedAt + (fS->playing() ? kRestPlaying : kRest);
  if (t + 1e-6 < due) { wakeAt(due); return; }
  keptEnd();
}

void ArrTimeline::changed(const SkRect& win) {
  if (!fKept.s || fKept.guard || fKept.all) return;
  const SkRect a = winArea();
  SkRect r = win;
  SkIPoint at;
  if (!slidePlace(at)) { fKept.all = true; return; }
  if (r.intersect(a)) fKept.mark(r.makeOffset(-a.left(), -a.top()), pixelScale(), at);
}

// What a sideways scroll does not carry along: the name and the read-outs of a clip that begins left of the view stand at its left
// edge, and the facts at the clip's other end have less and less room. Pixels of the view.
void ArrTimeline::slideNames(int dx, std::vector<SkIRect>& out) const {
  const song::Song* S = fS->fSong.get();
  const float k = pixelScale(), move = std::abs(dx) / k, H = area().bottom(), W = bounds().width(), left = area().left(), top = area().top();
  auto px = [&](float l, float t, float r, float b) { return SkRect::MakeLTRB((l - left) * k, (t - top) * k, (r - left) * k, (b - top) * k).roundOut(); };
  float column = kNames;
  for (size_t i = 0; i < S->tracks.size(); ++i) {
    const float y = fS->fRowY[i] - fS->fV.y0, h = fS->rowHeight((int)i);
    if (!fS->rowShown((int)i) || y > H || y + h < 0) continue;
    const song::Track& t = S->tracks[i];
    for (size_t j = 0; j < t.clips.size(); ++j) {
      const song::Clip& c = t.clips[j];
      if (c.chain >= 0 && c.repI > 0) continue;
      if (xOf(c.start) > move + 8) continue;
      const SkRect whole = c.chain >= 0 && c.repN > 1 ? wholeRect((int)i, (int)j) : clipRect((int)i, (int)j);
      if (whole.right() < -move) continue;
      const float name = 110 + 8.f * std::max<size_t>(c.name.size() + 8, 12), end = whole.right() + move;  // never shorter than it is drawn
      const bool covered = nameLeft((int)i, (int)j, whole) > std::max(whole.left(), 0.f) + 6;            // it begins behind a clip that lies over it
      if (covered || name > kNamesMost || (end > kNames && end - name < 340 && whole.right() - move < W + 20)) out.push_back(px(left, y, std::min(end, W), y + std::min(h, 26.f)));
      else column = std::max(column, std::min(name, end));
    }
  }
  out.push_back(px(left, top, column + move, H));
}

bool ArrTimeline::paintKept(SkCanvas* c, const Ctx& x) {
  const bool moved = std::exchange(fKept.moved, false);
  if (!fKept.shown && (fMoves < 2 || !moved)) return false;
  SkIPoint at;
  if (!ownDrawing(c) || !canSlide() || !slidePlace(at)) { fKept.all = true; return false; }
  if (std::exchange(fKeptPpb, fS->fV.ppb) != fS->fV.ppb) fKept.all = true;
  return fKept.draw(c, area(), pixelScale(), at, false, [this](int dx, std::vector<SkIRect>& out) { if (dx) slideNames(dx, out); }, [&](SkCanvas* q) { paintSong(q, x); });
}

bool ArrTimeline::ownDrawing(SkCanvas*) const { return !window()->drawingAll() && !window()->probe && !window()->paintingAside(); }

// ---- the track headers: the same going up and down

bool ArrHeaders::canSlide(SkIPoint& at) const {
  const song::Song* S = fS->fSong.get();
  if (!ArrTimeline::slides || !S || S->liveOn || winScale() != 1 || glassCard || mixHidden()) return false;
  if (fS->heldRow >= 0 || fS->laneSlide || !fS->lanesLeaving.empty() || fS->masterShift != 0 || stageLook.tracks) return false;
  if (std::any_of(fS->rowShift.begin(), fS->rowShift.end(), [](float d) { return d != 0; })) return false;
  return SlidePic::whole(0, double(fS->fV.y0) * pixelScale(), at);
}

void ArrHeaders::slid() {
  SkIPoint at;
  if (fS->timeline()->moves() < 2 || !canSlide(at)) { fKept.drop(); invalidate(); return; }
  window()->hearChanges(this);
  fKept.moved = fKept.guard = true;
  invalidate();
  fKept.guard = false;
}

void ArrHeaders::still() {
  SkIPoint at;
  if (fS->timeline()->moves() < 2 || !canSlide(at)) return;
  window()->hearChanges(this);
  fKept.moved = true;
}

void ArrHeaders::keptEnd() {
  const bool shown = fKept.shown;
  fKept.drop();
  if (!shown) return;
  window()->materials().light.forget(this);  // what stands beside the headers gets their light from where the rows are now
  invalidate();
}

void ArrHeaders::changed(const SkRect& win) {
  if (!fKept.s || fKept.guard || fKept.all) return;
  const SkRect a = winArea();
  SkRect r = win;
  SkIPoint at;
  if (!canSlide(at)) { fKept.all = true; return; }
  if (r.intersect(a)) fKept.mark(r.makeOffset(-a.left(), -a.top()), pixelScale(), at);
}

void ArrHeaders::paint(SkCanvas* c, const Ctx& x) {
  const bool moved = std::exchange(fKept.moved, false);
  SkIPoint at;
  if (!fKept.shown && !moved) { paintRows(c, x); return; }
  if (!fS->timeline()->ownDrawing(c) || !canSlide(at)) fKept.all = true;
  else {
    // the lamps of the rows go along with them: what they light beside them is already in the picture
    bool& hush = window()->materials().light.hush;
    hush = true;
    const bool done = fKept.draw(c, area(), pixelScale(), at, true, {}, [&](SkCanvas* q) { paintRows(q, x); });
    hush = false;
    if (done) return;
  }
  paintRows(c, x);
}

}  // namespace fn::ui
