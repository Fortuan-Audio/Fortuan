// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: room for the Automation editor in the arrangement (arrange/auto_editor.h). As with the note editor in a clip,
// opening it zooms in: the lane grows, the range takes the timeline's width, and under the lane the tracks make place for the
// controls. Closing it goes back to the view from before. The way there and back is picStep's (arrange.cpp).
#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "arrange/audio_bar.h"
#include "arrange/auto_bend.h"
#include "arrange/auto_editor.h"
#include "pianoroll/piano_roll.h"
#include "yoga/Yoga.h"

namespace fn::ui {

namespace {
// what stands in there takes the pointer and covers the arrangement, the holder itself does neither
class LaneHolder : public View {
 public:
  LaneHolder() {
    clips = true;
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    YGNodeStyleSetPosition(node(), YGEdgeAll, 0);
  }
  bool hitSelf(SkPoint) const override { return false; }
  void covers(std::vector<SkRRect>& out) const override {
    for (auto& k : children()) if (!k->hidden()) k->covers(out);
  }
};
constexpr float kThin = 18;  // a lane with little in it
constexpr float kLeast = 90, kMost = 460, kLow = 32;  // the lane's own height; and in a very low window (with the strip of the sections over it)
// where there is no room under the lane the box goes up over it, as far as it has to
void liftBox(AutoEditor* e, float needs, float lane) {
  if (e) e->lift = std::clamp(needs - e->space, 0.f, std::max(0.f, lane - kLow));
}
}  // namespace

// A lane that moves in less than a quarter of the song opens as a thin line. Only opening the lanes decides that and only a
// click changes it, so no row ever moves by itself (roast r15-lanes; Ilja, 2 Jan 2027: nothing moves by appearing)
bool ArrangeScreen::laneThin(int t, int l) const {
  if (fThinLanes.empty() || !fSong || t < 0 || t >= (int)fSong->tracks.size()) return false;
  const song::Track& T = fSong->tracks[(size_t)t];
  return l >= 0 && l < (int)T.lanes.size() && fThinLanes.count(T.id + "|" + T.lanes[(size_t)l].key) > 0;
}
void ArrangeScreen::setLaneThin(int t, int l, bool thin) {
  if (laneThin(t, l) == thin || !fSong || t < 0 || t >= (int)fSong->tracks.size() || l < 0 || l >= (int)fSong->tracks[(size_t)t].lanes.size()) return;
  const song::Track& T = fSong->tracks[(size_t)t];
  const std::string id = T.id + "|" + T.lanes[(size_t)l].key;
  if (thin) fThinLanes.insert(id); else fThinLanes.erase(id);
  updateRows();
  viewChanged();
}
void ArrangeScreen::lanesOpened(int only) {  // just shown: which of them are thin
  if (!fSong) return;
  double end = 0;
  for (const song::Track& t : fSong->tracks) for (const song::Clip& k : t.clips) end = std::max(end, k.start + k.len);
  for (size_t i = 0; i < fSong->tracks.size(); ++i) {
    if (only >= 0 && (int)i != only) continue;
    const song::Track& t = fSong->tracks[i];
    for (const song::Lane& L : t.lanes) {
      const std::string id = t.id + "|" + L.key;
      fThinLanes.erase(id);
      if (L.take >= 0 || L.liveOnly || end < 32) continue;
      double moves = 0;
      if (L.param) {
        const auto it = fSong->pauto.find(L.key.substr(2));
        if (it == fSong->pauto.end()) continue;
        for (size_t j = 0; j + 1 < it->second.size(); ++j) {
          const song::Pt &a = it->second[j], &b = it->second[j + 1];
          if (std::fabs(a.v - b.v) > 1e-4 || !a.s.empty() || a.r > 0) moves += std::min(end, b.b) - std::min(end, a.b);
        }
      } else if (const auto it = t.envP.find(L.key); it != t.envP.end())
        for (const song::EnvPiece& p : it->second) moves += p.ae - p.as;
      if (moves > 0 && moves < end / 4) fThinLanes.insert(id);
    }
  }
}
float ArrangeScreen::laneBase(int t, int l, float full) const { return laneThin(t, l) ? std::min(full, kThin) : full; }
float ArrangeScreen::lanesBase(int t, float full) const {
  float h = 0;
  for (size_t l = 0, n = lanesShown(t); l < n; ++l) h += laneBase(t, (int)l, full);
  return h;
}
float ArrangeScreen::laneHeight(int t, int l) const {
  const float h = laneBase(t, l, fV.laneH);
  return autoLane(t, l) ? std::round(h + (fAutoRoom.curve - h) * fAutoRoom.k) : h;
}
float ArrangeScreen::laneSlot(int t, int l) const {
  return laneHeight(t, l) + (autoLane(t, l) ? std::round((fAutoRoom.over + fAutoRoom.under) * fAutoRoom.k) : 0);
}
float ArrangeScreen::lanesHeight(int t) const {
  float h = 0;
  for (size_t l = 0, n = lanesShown(t); l < n; ++l) h += laneSlot(t, (int)l);
  return h;
}
float ArrangeScreen::laneTop(int t, int lane) const {
  float y = fRowY[t] + rowHeight(t);
  for (int l = 0; l < lane; ++l) y += laneSlot(t, l);
  return y + (t == fAutoT && lane == fAutoL ? std::round(fAutoRoom.over * fAutoRoom.k) : 0);
}
int ArrangeScreen::laneAt(int t, float in) const {  // `in` from under the track's own row
  const int n = (int)fSong->tracks[(size_t)t].lanes.size();
  for (int l = 0; l < n - 1; ++l) if ((in -= laneSlot(t, l)) < 0) return l;
  return n - 1;
}
SkRect ArrangeScreen::autoSlot() const {
  if (fAutoT < 0 || fAutoRoom.k <= 0) return SkRect::MakeEmpty();
  const float y = laneTop(fAutoT, fAutoL) - std::round(fAutoRoom.over * fAutoRoom.k) - fV.y0;
  return SkRect::MakeXYWH(0, y, timelineWidth(), laneSlot(fAutoT, fAutoL));
}

void ArrangeScreen::autoFind() {
  fAutoT = fAutoL = -1;
  if (!fSong || fAutoRoom.track.empty()) return;
  for (size_t t = 0; t < fSong->tracks.size(); ++t) {
    if (fSong->tracks[t].id != fAutoRoom.track || fSong->tracks[t].hidden) continue;
    const auto& L = fSong->tracks[t].lanes;
    for (size_t l = 0; l < L.size(); ++l) if (L[l].key == fAutoRoom.key && L[l].take < 0) { fAutoT = (int)t; fAutoL = (int)l; return; }
  }
}

// how high everything is in this window
void ArrangeScreen::autoFit() {
  const float W = timelineWidth(), L = fTimeline->frame().height() > 50 ? fTimeline->frame().height() : 600;
  fAutoRoom.w = W;
  fAutoRoom.h = L;
  fAutoRoom.over = AutoEditor::kStrip;
  // under the lane only its Bend band has a place of its own; the box with the controls lies over the tracks there
  fAutoRoom.under = BendBand::kH;
  float room = L - kBand - 8 - fAutoRoom.over - fAutoRoom.under;
  if (autoEd) {
    autoEd->fit(W, room - AutoEditor::kUnder, kLeast);
    room = autoEd->space;
  }
  // the clips of the track stay in sight over the lane, where the window is high enough
  const float row = fAutoT >= 0 ? laneTop(fAutoT, fAutoL) - fRowY[(size_t)fAutoT] - std::round(fAutoRoom.over * fAutoRoom.k) : 0;
  fAutoRoom.peek = room - row >= 200 ? row : room - 40 >= 160 ? std::min(row, 40.f) : 0;
  // a very low window: the box lies over the Bend band, and the lane is as low as it has to be
  const float least = std::clamp(room + fAutoRoom.under, kLow, kLeast);
  fAutoRoom.curve = fAutoTall > 0 ? fAutoTall : std::clamp(room - fAutoRoom.peek, least, kMost);
  liftBox(autoEd, fAutoRoom.peek + fAutoRoom.curve, fAutoRoom.curve + fAutoRoom.under);
}

void ArrangeScreen::autoFollow(const std::string& track, const std::string& key, double a, double b) {
  if (fPicMove.on) picLand();  // still on its way somewhere: that is where it is now
  if (track.empty()) {         // back out to the view from before
    if (!fAutoSaved) return;
    const PicMove from = picWas(fAutoT, fAutoA, fAutoB - fAutoA);
    const int row = fAutoT;
    fAutoSaved = false;
    fAutoRoom.k = 0;
    fV = fAutoView;
    updateRows();
    roam();
    viewChanged();
    if (row >= 0) picGo(row, fAutoA, fAutoB - fAutoA, from, false);
    if (!fPicMove.on) { fAutoRoom = {}; updateRows(); }
    return;
  }
  if (!fSong || !(b > a)) return;
  const bool fresh = !fAutoSaved;
  if (fresh) {
    fAutoRoom = {};
    fAutoTall = 0;
    fAutoView = fV;
    fAutoSaved = true;
  }
  fAutoRoom.track = track;
  fAutoRoom.key = key;
  updateRows();
  if (fAutoT < 0) { fAutoSaved = false; fAutoRoom = {}; return; }
  const PicMove from = picWas(fAutoT, a, b - a);
  fAutoA = a;
  fAutoB = b;
  autoFit();
  fAutoRoom.k = 1;
  const float W = timelineWidth() > 100 ? timelineWidth() : 1000;
  fV.ppb = std::clamp(W * 0.84 / (b - a), 0.5, 400.0);
  fV.x0 = a - (W - (b - a) * fV.ppb) / 2 / fV.ppb;
  updateRows();
  fV.y0 = laneTop(fAutoT, fAutoL) - fAutoRoom.over - fAutoRoom.peek - kBand;
  roam();
  viewChanged();
  picGo(fAutoT, a, b - a, from, true);
}

// the range was set in numbers: it stays in sight, and wide enough to work on
void ArrangeScreen::autoSeen(double a, double b) {
  if (!autoEd || !fAutoSaved) return;
  const double w = (b - a) * fV.ppb, l = (a - fV.x0) * fV.ppb, W = timelineWidth();
  if (l < 0 || l + w > W || w < W * 0.2) autoFollow(fAutoRoom.track, fAutoRoom.key, a, b);
}

// the timeline has another size: the lane and the controls take what there is
// a window too low for the lane and its box: the devices panel folds while the editor is open. Only when it opens, so the
// panel never moves by itself after that and one opened by hand stays open
void ArrangeScreen::autoMakeRoom() {
  constexpr float kNeeds = 360;     // the strip, a lane of the least height, the Bend band and the box without its pictures
  constexpr float kLeastWin = 560;  // in a lower window folding does not make it fit, so the panel stays
  if (fAutoFolded || !window() || !foldDevices) return;
  const float L = fTimeline->frame().height();
  if (L > 50 && L < kNeeds && window()->size().height() >= kLeastWin && foldDevices(true)) fAutoFolded = true;
}

void ArrangeScreen::autoPlace() {
  if (!autoEd || !fAutoSaved || fPicMove.on || fAutoT < 0) return;
  if (timelineWidth() == fAutoRoom.w && fTimeline->frame().height() == fAutoRoom.h && autoEd->fitted == autoEd->boxH(timelineWidth())) return;
  autoFit();
  updateRows();
  fV.y0 = laneTop(fAutoT, fAutoL) - fAutoRoom.over - fAutoRoom.peek - kBand;
  roam();
  viewChanged();
}

void ArrangeScreen::setAutoTall(float h) {
  fAutoTall = fAutoRoom.curve = std::clamp(h, kLeast, 700.f);
  liftBox(autoEd, fAutoRoom.peek + fAutoRoom.curve, fAutoRoom.curve + fAutoRoom.under);
  updateRows();
  viewChanged();
}

void ArrangeScreen::openAutoEditor(int track, int lane, const std::string& clipId) {
  if (!fSong || !window() || track < 0 || track >= (int)fSong->tracks.size() || lane < 0 || lane >= (int)fSong->tracks[track].lanes.size()) return;
  if (!fSong->tracks[track].lanes[lane].param && clipId.empty()) { window()->notify("Select a clip with this envelope first", 1); return; }
  const std::string id = fSong->tracks[track].id, key = fSong->tracks[track].lanes[lane].key;
  if (autoEd) autoEd->finish(true);
  // one thing at a time is zoomed in on
  if (fPiano && fPiano->isOpen()) fPiano->close();
  if (inClip) inClip->close();
  if (editingAudio()) fAudioBar->close();
  if (tool == Tool::Warp) setTool(Tool::Pointer);
  picLand();
  setMode(Mode::Arrangement);
  if (!fAutoHold) {
    fAutoHold = fTimeline->parent()->add<LaneHolder>();
    placeFloats();
  }
  fAutoGone.reset();
  fAutoHold->setHidden(false);
  autoEd = fAutoHold->add<AutoEditor>(this, track, lane, clipId);
  window()->focus(autoEd);
  autoFollow(id, key, autoEd->r0, autoEd->r1);
  autoMakeRoom();
}

void ArrangeScreen::closeAutoEditor(AutoEditor* e) {
  if (autoEd != e) return;
  autoEd = nullptr;
  if (window() && window()->focused()) window()->focus(nullptr);
  if (fAutoHold) {
    fAutoGone = fAutoHold->takeChild(e);  // the press that closed it may still be running in there
    fAutoHold->setHidden(true);
  }
  autoFollow("", "", 0, 0);
  if (fAutoFolded && foldDevices) foldDevices(false);
  fAutoFolded = false;
  fTimeline->invalidate();
}

}  // namespace fn::ui
