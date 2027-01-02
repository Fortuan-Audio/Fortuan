// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task EASE): the pointer's shape over the drawn screens (arrangement, note editor, Mixer, devices), as in
// the old app. Ordinary controls answer for themselves: a hand on buttons, up/down on dials, a caret in text.
#include <algorithm>
#include <cmath>
#include <vector>

#include "arrange/arrange.h"
#include "arrange/range_box.h"
#include "arrange/lane_hand.h"
#include "arrange/frame_bars.h"
#include "clips/clips.h"
#include "devices/panel.h"
#include "devices/track_strip.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "platform/platform.h"

namespace fn {

namespace ui {

// ---- the arrangement

Cursor ArrTimeline::cursorAt(SkPoint p, uint32_t mods) const {
  if (fG == G::None && emptyPlus.contains(p.x(), p.y())) return Cursor::Point;
  if (Cursor q; fS->clipWork && fG == G::None && fS->clipWork->cursor(p, q)) return q;
  const bool own = fS->ownHand() && fS->toolShown() != ArrangeScreen::Tool::Pointer;  // a tool by its own key or button: it comes before all else
  const Aim aim = fG == G::None && !fRangeG ? aimAt(p) : Aim();
  if (int g = fS->box()->held() || (fS->range.on() && fG == G::None && !fRangeG && !fHand->active() && !own) ? fS->box()->under(p) : 0; g && g != RangeBox::FrameL && g != RangeBox::FrameR) {
    const bool dia = RangeBox::diamond(g), cmd = dia || (mods & kPrimary);
    g = RangeBox::plain(g);
    const bool side = g == RangeBox::Left || g == RangeBox::Right, edge = g == RangeBox::Top || g == RangeBox::Bottom;
    if (g == RangeBox::Mid) return Cursor::Move;
    return side ? (cmd ? Cursor::SizeV : Cursor::Stretch) : edge && cmd ? Cursor::SizeH : Cursor::SizeV;
  }
  if (fHand->active()) return fHand->upDown() ? Cursor::SizeV : Cursor::Pen;
  if (const int z = fRangeG > 1 ? fRangeG : aim.what == Aim::Edge ? aim.zone : 0) return z & 6 ? Cursor::SizeH : Cursor::SizeV;  // a marquee's edge
  if (fRangeG || (aim.what == Aim::Inside && !fS->zoomKey && !fS->zoomOnce && !fS->chopDrag)) return fS->rangeNarrow() || (!fRangeG && slipKey(mods)) ? Cursor::SizeH : (mods & kPrimary) && !(mods & kShift) ? Cursor::Copy : Cursor::Move;
  switch (fG) {
    case G::Pan: case G::Hand: return Cursor::Grabbing;
    case G::Move: return fCopy ? Cursor::Copy : Cursor::Move;
    case G::StretchL: case G::StretchR: return Cursor::Stretch;
    case G::Slip: case G::Turn: case G::ResizeL: case G::ResizeR: case G::Repeat: case G::RepeatL: case G::ChainR: case G::ChainL: case G::Seam: case G::Warp: case G::WarpPiece: case G::Playhead: return Cursor::SizeH;
    case G::FadeIn: case G::FadeOut: case G::FadeCurve: return Cursor::Curve;
    case G::Blend: return fBlendZone == ArrHit::Blend || fBlendZone == ArrHit::BlendCurve ? Cursor::Curve : Cursor::SizeH;
    case G::Cut: return Cursor::Scissors;
    case G::Gain: return Cursor::SizeV;
    case G::Lanes: if (SkRect r; fS->lanesClip(r)) { Cursor own = Cursor::None; fS->clipLanes->cursor(p, r, own); return own; } break;
    case G::Marquee: case G::Lasso: return Cursor::Marquee;
    case G::ZoomBox: return Cursor::Zoom;
    case G::Hear: return Cursor::Listen;
    case G::Scrub: return Cursor::SizeH;
    case G::Chop: return Cursor::SizeV;
    case G::PaintCopies: case G::DrawClip: return Cursor::Pen;
    default: break;
  }
  const ArrangeScreen::Tool tool = fS->toolShown();
  if (const int i = fS->moreLit(); i >= 0) mods &= ~fS->moreTools()[(size_t)i].on.mods;  // these keys only call the tool
  if (!own && fS->chopDrag) return Cursor::SizeV;
  if (!own && (fS->zoomKey || fS->zoomOnce)) return Cursor::Zoom;
  const ArrHit& h = aim.hit;
  if (Cursor own; aim.what == Aim::Clip && laneHas(h, p, &own)) return own;
  if (h.zone == ArrHit::Lane && (tool == ArrangeScreen::Tool::Marquee || tool == ArrangeScreen::Tool::Lasso)) return Cursor::Marquee;  // they draw over lanes too
  if (h.zone == ArrHit::Lane && fHand->trimHit(h.track, h.lane, p).what) return Cursor::SizeV;
  if (h.zone == ArrHit::Lane && h.track >= 0 && h.lane >= 0 && fS->song()->tracks[h.track].lanes[h.lane].take >= 0) return Cursor::Point;
  if (h.zone == ArrHit::Lane) return (mods & (kAlt | kPrimary)) ? Cursor::SizeV : Cursor::Pen;  // Alt moves the line, Cmd/Ctrl bends it
  const bool added = fS->moreLit() >= 0 && tool != ArrangeScreen::Tool::Pointer;
  if (aim.what == Aim::Playhead) return Cursor::SizeH;
  if (!mods && tool == ArrangeScreen::Tool::Pointer && (h.zone == ArrHit::Body || h.zone == ArrHit::Gain || h.zone == ArrHit::Slide) && !fHand->foldedAt(p, h).empty()) return Cursor::Point;  // a folded line: a click opens it
  if (tool == ArrangeScreen::Tool::Listen) return h.zone == ArrHit::None ? Cursor::SizeH : Cursor::Listen;
  if (tool == ArrangeScreen::Tool::Pencil) return Cursor::Pen;
  if (tool == ArrangeScreen::Tool::Marquee || tool == ArrangeScreen::Tool::Lasso) return Cursor::Marquee;
  if (h.zone == ArrHit::None) return added && tool == ArrangeScreen::Tool::Scissors ? Cursor::Scissors : Cursor::Grab;  // empty room: drag to move around
  if (tool == ArrangeScreen::Tool::Scissors) return Cursor::Scissors;
  if (tool == ArrangeScreen::Tool::Warp) return Cursor::SizeH;
  if (tool == ArrangeScreen::Tool::Eraser) return Cursor::Eraser;
  if (tool == ArrangeScreen::Tool::Mute) return Cursor::Mute;
  if (tool == ArrangeScreen::Tool::Glue) return Cursor::Glue;
  if (tool == ArrangeScreen::Tool::Fade) return Cursor::Curve;
  if (h.clip >= 0 && h.clip < (int)fS->song()->tracks[(size_t)h.track].clips.size() && fS->song()->tracks[(size_t)h.track].clips[(size_t)h.clip].held && !((mods & kShift) && h.zone == ArrHit::Body && !(mods & kAlt))) return Cursor::None;  // locked: the plain arrow
  if (slipKey(mods)) return Cursor::SizeH;  // what is in the clip moves
  if (h.zone == ArrHit::BlendMid && (mods & (kShift | kPrimary))) return (mods & kShift) ? Cursor::Copy : Cursor::Move;
  if (h.zone == ArrHit::Blend || h.zone == ArrHit::BlendCurve) return Cursor::Curve;
  if (h.zone == ArrHit::FadeIn || h.zone == ArrHit::FadeOut) return Cursor::Curve;
  if ((h.zone == ArrHit::Gain || h.zone == ArrHit::Slide) && (mods & bodyKeys())) return (mods & kAlt) ? Cursor::Text : (mods & kShift) ? Cursor::Copy : Cursor::Move;
  if (h.zone == ArrHit::Gain) return Cursor::SizeV;
  if (h.zone == ArrHit::Seam && (mods & (kShift | kPrimary))) return (mods & kShift) ? Cursor::Copy : Cursor::Move;
  if (h.zone == ArrHit::Body) return (mods & kAlt) ? Cursor::Text : (mods & kShift) ? Cursor::Copy : Cursor::Move;  // Alt cuts, Shift copies
  if (edgeZone(h.zone) && stretchKey(mods)) return Cursor::Stretch;
  return Cursor::SizeH;
}

Cursor ArrHeaders::cursorAt(SkPoint p, uint32_t) const {
  const song::Song* S = fS->song();
  if (!S) return Cursor::None;
  if (fVolTrack >= 0 || fPanTrack >= 0 || fMasterDrag || fWidthDrag || widthAt(p)) return Cursor::SizeH;
  if (fDragTrack >= 0 && fMoved) return Cursor::Grabbing;
  if (fSizeSide || fMasterEdge || fS->masterEdge(p.y()) || edgeAt(p)) return Cursor::SizeV;  // the line that sizes a row
  auto in = [&](const SkRect& r) { return r.contains(p.x(), p.y()); };
  if (in(masterRect(1))) return Cursor::SizeH;
  for (int i : {2, 3, 4, 6, 7, 8, 9}) if (in(masterRect(i))) return Cursor::Point;
  if (in(masterLevel()) || levelAt(p) >= 0) return Cursor::Point;
  int lane = -1;
  const int t = fS->trackAtY(p.y() + fS->fV.y0, &lane);
  if (t < 0 || t >= (int)S->tracks.size()) return Cursor::None;
  if (fTrimT >= 0) return Cursor::SizeH;
  if (lane >= 0 && in(trimRect(t, lane))) return in(trimNumber(t, lane)) ? Cursor::Text : Cursor::SizeH;
  if (lane >= 0) return in(laneButton(t, lane, 0).makeOutset(2, 2)) || in(laneButton(t, lane, 1).makeOutset(2, 2)) ? Cursor::Point : Cursor::None;
  if (buttonAt(t, p) >= 0 || versionAt(t, p) >= 0) return Cursor::Point;
  if (fS->hdrGrid(t)) for (int k : {HpFreeze, HpByp, HpOut, HpSends, HpColor, HpPhase, HpMono, HpMagnet}) if (in(gridRect(t, k))) return Cursor::Point;
  if (S->tracks[t].group && in(foldRect(t).makeOutset(3, 3))) return Cursor::Point;
  if (in(extraRect(t, HpByp)) || in(extraRect(t, HpPhase)) || in(extraRect(t, HpMagnet)) || (freezeShown(t) && in(freezeRect(t)))) return Cursor::Point;
  if (in(outRect(t)) || in(stripRect(t))) return Cursor::Point;
  return in(volRect(t)) || in(panRect(t)) ? Cursor::SizeH : Cursor::None;
}

Cursor ArrRuler::cursorAt(SkPoint p, uint32_t) const {
  if (fPhDrag || (fHand.d == LoopHand::D::None && !fZoom && fS->phFx.grabOn && takes(p) == kPh)) return Cursor::SizeH;
  return fHand.d == LoopHand::D::Band && fHand.moved ? Cursor::Grabbing : fGlow.at == 1 || fGlow.at == 2 ? Cursor::SizeH : Cursor::Point;
}

Cursor ArrCorner::cursorAt(SkPoint p, uint32_t) const {
  for (const SkRect& r : {button(0), button(1), button(2), button(3)}) if (r.contains(p.x(), p.y())) return Cursor::Point;
  return Cursor::None;
}

// ---- the note editor

Cursor PrCanvas::cursorAt(SkPoint p, uint32_t mods) const {
  if (fG == G::None && (hiddenTab(true).contains(p.x(), p.y()) || hiddenTab(false).contains(p.x(), p.y()))) return Cursor::Point;
  switch (fG) {
    case G::Pan: return Cursor::Grabbing;
    case G::Move: return fCopy ? Cursor::Copy : Cursor::Move;
    case G::ResizeL: case G::ResizeR: return Cursor::SizeH;
    case G::Vel: case G::VelLane: case G::Slide: case G::Ribbon: case G::LaneH: return Cursor::SizeV;
    case G::Over: return Cursor::Grabbing;
    case G::OverL: case G::OverR: case G::BraceL: case G::BraceR: return Cursor::SizeH;
    case G::Loop: return fLoop.d == LoopHand::D::Band ? Cursor::Grabbing : fLoop.d == LoopHand::D::Pending ? Cursor::Point : Cursor::SizeH;
    case G::Speed: return Cursor::Move;
    case G::Stretch: return fHand & (HLeft | HRight) ? (fHand & (HTop | HBottom) ? Cursor::Move : Cursor::SizeH) : Cursor::SizeV;
    case G::Key: return Cursor::Point;
    case G::KeyZoom: return Cursor::Grabbing;
    case G::Erase: return Cursor::Eraser;
    case G::Dot: return fDotGone ? Cursor::No : Cursor::Move;
    case G::Slice: return Cursor::Scissors;
    case G::Zoom: return Cursor::Zoom;
    case G::Paint: return Cursor::Pen;
    case G::Bend: case G::Box: return Cursor::Cross;
    default: break;
  }
  if (fR->shownAdded() >= 0) mods &= ~fMoreMods;  // these keys only call the tool
  if (laneLineAt(p)) return Cursor::SizeV;
  if (const char o = overAt(p)) return o == 'l' || o == 'r' ? Cursor::SizeH : o == 'c' ? Cursor::Grab : Cursor::Point;
  if (braceAt(p) || loopHotAt(p)) return Cursor::SizeH;
  if (fR->velLane && p.x() >= KEYW && lineAt(p) >= 0) return Cursor::Move;
  if (p.x() < KEYW || p.y() < RUL || velBtn().contains(p.x(), p.y()) || (fR->velLane && p.y() >= gridBottom())) return Cursor::Point;
  if (boxShown()) return Cursor::Marquee;
  const bool other = fR->addedHeld >= 0 && fR->toolShown() != PianoRoll::Tool::Select;  // a tool that is only held: the hands of the notes wait
  if (!other && onCurveDot(p)) return Cursor::Move;
  if (const int h = other ? 0 : handleAt(p)) return h & (HLeft | HRight) ? (h & (HTop | HBottom) ? Cursor::Move : Cursor::SizeH) : Cursor::SizeV;
  using T = PianoRoll::Tool;
  const int hit = noteAt(p);
  if (velocityAt(hit, mods)) return Cursor::SizeV;
  if (int n; glideDotAt(p, &n) >= 0) return Cursor::Move;
  switch (fR->toolShown()) {
    case T::Hand: return Cursor::Grab;
    case T::Slide: return Cursor::Cross;
    case T::Velocity: return hit >= 0 ? Cursor::SizeV : Cursor::Arrow;
    case T::Erase: return Cursor::Eraser;
    case T::Slice: return Cursor::Scissors;
    case T::Zoom: return Cursor::Zoom;
    case T::Mute: return Cursor::Mute;
    case T::Draw: case T::Paint: if (hit < 0) return Cursor::Pen; break;
    case T::Listen: return Cursor::Listen;
    default: break;
  }
  if (hit < 0) return Cursor::Cross;
  if (noteEnd(hit, p, mods)) return Cursor::SizeH;
  return (mods & kShift) ? Cursor::Copy : Cursor::Move;
}

// ---- the Mixer

Cursor MixerStrip::cursorAt(SkPoint p, uint32_t) const {
  switch (fDrag != None ? fDrag : hit(p).part) {
    case None: return Cursor::None;
    case Fader: return Cursor::SizeV;
    case Pan: case Send: case Grip: return Cursor::SizeH;
    default: return Cursor::Point;
  }
}

// ---- the clip launcher

Cursor ClipsCanvas::cursorAt(SkPoint p, uint32_t) const {
  if (fDragCol >= 0 && fDragging) return Cursor::Grabbing;
  return hit(p).k == K::None ? Cursor::None : Cursor::Point;
}

}  // namespace ui

namespace dev {

// ---- the channel panel beside the devices

Cursor TrackStrip::cursorAt(SkPoint p, uint32_t) const {
  if (fDrag == None && dotAt(p) != None) return Cursor::Point;
  switch (fDrag != None ? (Part)fDrag : partAt(p)) {
    case None: return Cursor::None;
    case Loud: return Cursor::Arrow;
    case Fader: case Readout: return Cursor::SizeV;
    case Pan: case Gain: case Width: case BassMono: case Send0: case Send1: return Cursor::SizeH;
    default: return Cursor::Point;
  }
}

}  // namespace dev
}  // namespace fn
