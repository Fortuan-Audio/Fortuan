// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task EASE): the hint line's words for the drawn screens (arrangement, note editor, Mixer): what a press
// or a drag does here, then the keys that change it. Where a screen says nothing, the words of Tutorial mode are used.
#include <algorithm>
#include <functional>
#include <cmath>
#include <tuple>

#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/core/SkPathBuilder.h"

#include "arrange/arrange.h"
#include "arrange/range_box.h"
#include "arrange/notes_mark.h"
#include "arrange/turn_mark.h"
#include "arrange/draw_util.h"
#include "arrange/frame_bars.h"
#include "arrange/lane_hand.h"
#include "arrange/sections.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "song/magnet_take.h"
#include "yoga/Yoga.h"
#include "core/safe_text.h"

namespace fn::ui {

// ---- the line itself

namespace {
struct HintPart { std::string text; bool lit = false; std::vector<std::string> keys; std::string rest; };

// lit = the keys the part begins with are the ones held now
std::vector<HintPart> hintParts(const std::string& hint, uint32_t mods) {
#if defined(__APPLE__)
  static constexpr const char *kMod = "Cmd", *kOpt = "Option";
#else
  static constexpr const char *kMod = "Ctrl", *kOpt = "Alt";
#endif
  static const std::string sep = " · ";
  std::vector<HintPart> out;
  for (size_t i = 0; i <= hint.size();) {
    const size_t e = std::min(hint.find(sep, i), hint.size());
    std::string rest = hint.substr(i, e - i), names;
    uint32_t need = 0;
    std::vector<std::string> keys;
    for (bool more = true; more;) {
      more = false;
      for (auto [word, bit, shown] : {std::tuple{"Shift", (uint32_t)kShift, "Shift"}, std::tuple{"Mod", (uint32_t)kPrimary, kMod}, std::tuple{"Alt", (uint32_t)kAlt, kOpt}}) {
        const std::string w = word;
        if (rest.rfind(w, 0) != 0 || rest.size() <= w.size() || (rest[w.size()] != '+' && rest[w.size()] != ':')) continue;
        need |= bit;
        more = rest[w.size()] == '+';
        names += shown + std::string(1, rest[w.size()]);
        keys.push_back(shown);
        rest = rest.substr(w.size() + 1);
        break;
      }
    }
    out.push_back({names + rest, need != 0 && (mods & (kShift | kPrimary | kAlt)) == need, keys, rest});
    if (e == hint.size()) break;
    i = e + sep.size();
  }
  return out;
}

// the keys of an added mouse tool do that tool here, and no longer what the line says about them
std::string withAdded(const std::string& hint, const std::function<std::string(uint32_t)>& toolOf) {
  static const std::string sep = " · ";
  std::string out;
  for (size_t i = 0; i <= hint.size();) {
    const size_t e = std::min(hint.find(sep, i), hint.size());
    std::string part = hint.substr(i, e - i);
    uint32_t keys = 0;
    size_t at = 0;
    for (bool more = true; more;) {
      more = false;
      for (auto [word, bit] : {std::pair{std::string("Shift"), (uint32_t)kShift}, std::pair{std::string("Mod"), (uint32_t)kPrimary}, std::pair{std::string("Alt"), (uint32_t)kAlt}}) {
        const size_t z = at + word.size();
        if (part.compare(at, word.size(), word) != 0 || z >= part.size() || (part[z] != '+' && part[z] != ':')) continue;
        keys |= bit;
        more = part[z] == '+';
        at = z + 1;
        break;
      }
    }
    if (const std::string t = at && part[at - 1] == ':' ? toolOf(keys) : ""; !t.empty()) part = part.substr(0, at) + " " + t + " tool";
    out += (out.empty() ? "" : sep) + part;
    if (e == hint.size()) break;
    i = e + sep.size();
  }
  return out;
}

float widthOf(const SkFont& f, const std::string& t) { return utf8::width(f, t); }
}  // namespace

HintLine::HintLine() {
  height(24).shrink(1).minWidth(112).grow();  // "421Thalamus: ready" stays readable; only a longer text is shortened
  outset = 0;
  clips = true;
}

void HintLine::setText(const std::string& s) {
  if (s == fStatus) return;
  fStatus = s;
  if (fHint.empty()) invalidate();
}

void HintLine::setHint(const std::string& h, uint32_t mods) {
  const bool hear = on && !h.empty() && h[0] == kHearHint;
  const std::string hint = !on ? std::string() : hear ? h.substr(1) : h;
  const auto lit = [&](uint32_t m) { int bits = 0, k = 0; for (auto& p : hintParts(hint, m)) bits |= (p.lit ? 1 : 0) << k++; return bits; };
  const bool same = hint == fHint && hear == fHear && (mods == fMods || lit(mods) == lit(fMods));
  fHint = hint;
  fHear = hear;
  fMods = mods;
  if (!same) invalidate();
}


void HintLine::paint(SkCanvas* c, const Ctx& x) {
  for (auto& k : children()) if (!k->hidden()) return;  // the Live sign stands here
  const std::vector<HintPart> parts = fHint.empty() ? std::vector<HintPart>{{fStatus}} : hintParts(fHint, fMods);
  const SkFont f = x.text.inter(400, 11);
  const float w = bounds().width();
  float at = 0;
  if (fHear) {  // a small light bulb, grey: a hint, no rule (Ilja's pick, 30 Dec 2026)
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(1.1f);
    p.setColor(x.th.flat ? x.th.mut : pageC(0xff7d8292));
    const float cx = 5, cy = (x.th.flat ? 17.5f : 19) - 5.5f;
    c->drawArc(SkRect::MakeLTRB(cx - 3.6f, cy - 3.6f, cx + 3.6f, cy + 3.6f), 125, 290, false, p);
    c->drawLine(cx - 2, cy + 3, cx - 1.6f, cy + 4.6f, p);
    c->drawLine(cx + 2, cy + 3, cx + 1.6f, cy + 4.6f, p);
    c->drawLine(cx - 1.8f, cy + 6.2f, cx + 1.8f, cy + 6.2f, p);
    at = 15;
  }
  else if (fHint.empty() && fStatus == kSoundOn) {  // a small speaker in front: the sound is on
    const SkColor col = x.th.flat ? x.th.mut : pageC(0xff7d8292);
    const float y = x.th.flat ? 13.5f : 15;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(col);
    SkPathBuilder b;
    b.moveTo(0, y - 2.5f).lineTo(2.5f, y - 2.5f).lineTo(6, y - 5.5f).lineTo(6, y + 5.5f).lineTo(2.5f, y + 2.5f).lineTo(0, y + 2.5f).close();
    c->drawPath(b.detach(), p);
    p.setStroke(true);
    p.setStrokeWidth(1.2f);
    c->drawArc(SkRect::MakeLTRB(4, y - 3.5f, 11, y + 3.5f), -50, 100, false, p);
    at = 15;
  }
  // what a press does, and the two key tricks of most use (the held one among them), their keys drawn as keys (roast r1-hints)
  std::vector<size_t> show;
  if (!parts.empty()) show.push_back(0);
  for (const bool lit : {true, false})
    for (size_t i = 1; i < parts.size() && show.size() < 3; ++i)
      if (parts[i].lit == lit && !parts[i].keys.empty()) show.push_back(i);
  for (size_t i = 1; i < parts.size() && show.size() < 3; ++i)
    if (parts[i].keys.empty()) show.push_back(i);
  std::sort(show.begin(), show.end());
  const float base = x.th.flat ? 17.5f : 19;  // on the line of the Browser button's name
  const SkFont keyFont = x.text.inter(600, 9);
  for (size_t n = 0; n < show.size() && at < w; ++n) {
    const HintPart& q = parts[show[n]];
    const SkColor col = q.lit ? x.th.ink : x.th.flat ? x.th.mut : pageC(0xff7d8292);
    float keysW = 0;
    for (const std::string& k : q.keys) keysW += widthOf(keyFont, k) + 12;
    std::string t = q.keys.empty() ? q.text : q.rest;
    float tw = widthOf(f, t);
    if (at + keysW + tw > w) {  // no room: a whole part goes, only the first one is cut
      if (n) break;
      while (!t.empty() && at + keysW + tw > w) {
        while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80) t.pop_back();
        if (!t.empty()) t.pop_back();
        tw = widthOf(f, t + "…");
      }
      t += "…";
    }
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(col);
    for (const std::string& k : q.keys) {
      const float kw = widthOf(keyFont, k) + 8;
      SkPaint cap = p;
      cap.setStroke(true);
      cap.setStrokeWidth(1);
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(at + .5f, base - 10.5f, kw, 14), 3, 3), cap);
      c->drawLine(at + 2, base + 4.5f, at + kw - 1, base + 4.5f, cap);  // the key's lower edge
      utf8::draw(c, k, at + 4.5f, base - .5f, keyFont, p);
      at += kw + 4;
    }
    utf8::draw(c, t, at, base, f, p);
    at += tw + 14;
  }
}

// ---- the arrangement's clips and lanes

std::string ArrTimeline::hintAt(SkPoint p) const {
  const std::string hint = plainHint(p);
  if (fS->moreTools().empty() || fS->moreLit() >= 0) return hint;
  return withAdded(hint, [&](uint32_t keys) {
    const int i = moreAt(p, keys, 0);
    return i < 0 ? std::string() : std::string(toolInfo(fS->moreTools()[(size_t)i].tool).name);
  });
}

std::string ArrTimeline::plainHint(SkPoint p) const {
  const song::Song* S = fS->song();
  if (!S || p.x() < xOf(0)) return {};  // left of the song
  using T = ArrangeScreen::Tool;
  const Aim aim = aimAt(p);
  if (fS->range.on())
    if (const int part = fS->box()->under(p); part && part != RangeBox::FrameL && part != RangeBox::FrameR) {
      switch (part) {
        case RangeBox::SlantL: case RangeBox::SlantR: return "Drag up or down: slant, one side up, the other down · Shift: finer";
        case RangeBox::SqueezeL: case RangeBox::SqueezeR: return "Drag up or down: squeeze this end · Shift: finer · Alt: both ends";
        case RangeBox::LeanT: case RangeBox::LeanB: return "Drag sideways: high notes earlier or later than low ones · Shift: finer · Alt: both edges";
        case RangeBox::Number: return "Drag sideways: change it · Shift: finer";
        case RangeBox::Inside: return "Drag up or down: higher or lower as it is · Shift: finer";
        default: break;
      }
      if (part == RangeBox::Mid) return "Drag up or down: bend it · Drag sideways: its middle comes earlier or later, the ends stay · Shift: finer";
      if (part == RangeBox::Left || part == RangeBox::Right) return std::string(fS->box()->repeats ? "Drag: repeat what is in it" : "Drag: stretch") + " · Shift: finer, off the grid · Alt: both sides · Mod: slant · Across the other side: backwards";
      if (part & (RangeBox::Left | RangeBox::Right)) return "Drag: tilt · Shift: finer · Alt: the other end goes the other way · Mod: squeeze this end";
      return "Drag: stronger or weaker · Shift: finer · Alt: both edges · Mod: slant it sideways";
    }
  if (aim.what == Aim::Edge) return aim.zone & 6 ? "Drag: change the marquee only, what is in it stays · Shift: off the grid · Alt: both sides" : "Drag: more or fewer tracks in the range";
  if (aim.what == Aim::Inside && !fS->rangeNarrow()) return "Drag: move · Mod: copy · Shift: move and close the gap · Alt: off the grid · Shift+Alt: slip · Double-click: handles · Right-click: menu";
  const ArrHit& h = aim.hit;
  if (h.zone == ArrHit::Lane && fS->toolShown() == T::Lasso) return "Drag: a loose shape around notes or automation dots · Space held: move it while you draw";
  if (h.zone == ArrHit::Lane && fS->toolShown() == T::Marquee) return "Drag: a marquee over the tracks and their automation · Space held: move it · Alt: off the grid";
  if (h.zone == ArrHit::Lane && h.track >= 0 && h.lane >= 0) {
    if (S->tracks[h.track].lanes[h.lane].take >= 0) return "Click: use this take · Drag: use a part of it · Shift: off the grid · Right-click: menu";
    if (const std::string t = fHand->trimHint(h.track, h.lane, p); !t.empty()) return t;
    if (fHand->onDot(p, h)) return "Drag: move · Mod+Alt-drag up or down: random range, new every pass · Shift: copy · Double-click or right-click: delete";
    return "Drag: draw · Click: add a dot · Double-click a dot: delete it · Mod: bend, or off the grid · Alt: move the line · Shift: copy dots · Right-click: shapes and menu";
  }
  if (fS->chopDrag) return "Drag up or down, or press Up and Down: how many pieces";
  if (fS->zoomKey || fS->zoomOnce) return "Drag a box: zoom to it, in time and height · X: zoom back";
  const T tool = fS->toolShown();
  const bool added = fS->moreLit() >= 0 && tool != T::Pointer;
  if (tool == T::Listen) return h.zone == ArrHit::None ? "Drag: hear the song under the pointer, both ways" : "Hold: hear only this clip, from here · On the ruler: hear the song under the pointer";
  if (aim.what == Aim::Playhead) return "Playhead · Drag: move it · Alt: off the grid · Right-click: how the view follows";
  if (fS->inClip && h.clip >= 0 && h.zone == ArrHit::Body && h.clipId == fS->inClip->clipId()) if (const std::string t = fS->inClip->hint(p); !t.empty()) return t;
  if (aim.what == Aim::Clip && tool == T::Pointer && h.clip >= 0 && h.zone == ArrHit::Body && fS->lanesOn(h.clipId)) {  // the open clip: its lanes and values, and the markers on its wave
    const SkRect r = clipRect(h.track, h.clip);
    if (const std::string t = fS->clipLanes->hint(p, r); !t.empty()) return t;
    if (p.y() > bodyTop(r)) return "Double-click: a warp marker here, or takes one away · Drag: move the clip · Right-click: menu";
  }
  if (!added && h.clip >= 0 && NoteMarks::has(S->tracks[h.track].clips[h.clip]) && NoteMarks::clipMark(wholeRect(h.track, h.clip)).contains(p.x(), p.y())) return "Your note · Click: change it";
  if (!added && h.clip >= 0)
    if (const song::Clip& k = S->tracks[h.track].clips[h.clip]; TurnMark::of(k, wholeRect(h.track, h.clip)).contains(p.x(), p.y()))
      return !k.front ? "Click: show audio" : S->sidesOf(k.id).notes ? "Click: show notes behind" : "Click: show editable clip behind";
  if (tool == T::Lasso) return "Drag: a loose shape around notes or automation dots · Space held: move it while you draw";
  if (tool == T::Marquee) return std::string("Drag: marquee, its edges find the hits · Space held: move it · Double-click: whole phrase · Alt: off the grid") + (fS->range.on() ? " · Shift: one more, the others stay" : "");
  if (tool == T::Scissors) return "Drag down over the tracks: cut every clip on the line · Alt: off the grid";
  if (h.zone == ArrHit::None) {
    if (tool == T::Pencil) return "Click: a new MIDI clip of one bar · Drag: a clip as long as you draw · Alt: off the grid";
    if (tool != T::Pointer) return {};
    return "Drag: move the view · Right-drag: select clips · Double-click: new clip · Right-click: menu";
  }
  if (tool == T::Pencil) return "Drag right or left: copies of this clip, one after another";
  switch (tool) {
    case T::Pointer: case T::Warp: case T::Pitch: break;
    default: return std::string(toolInfo(tool).name) + " · " + toolInfo(tool).what;
  }
  if (const PianoRoll* R = fS->pianoRoll(); R && tool == T::Pointer && R->canPick(h.clipId))
    return std::string(R->canJoin(h.clipId) ? "Shift-click: edit it too · Alt+Shift-click: " : "Shift-click: ") + (R->isBehind(h.clipId) ? "no longer behind the notes" : "show it behind the notes") +
           (S->tracks[h.track].clips[h.clip].midi ? " · Click: edit its notes" : "") + " · Drag: move · Right-click: menu";
  if (S->tracks[h.track].clips[h.clip].held && tool == T::Pointer) return "Locked: it can't be moved, cut or changed by accident · Shift: drag out a copy · Right-click: unlock it";
  if (h.zone >= ArrHit::Blend) switch (h.zone) {
    case ArrHit::Blend: return "Drag to a side: crossfade these two clips";
    case ArrHit::BlendL: case ArrHit::BlendR: return "Drag: a longer or shorter crossfade · Double-click: no crossfade";
    case ArrHit::BlendCurve: return "Drag up or down: bend the crossfade · Double-click: its usual curve";
    default: return "Drag: move the crossfade · Alt: off the grid · Shift: copy the clip · Double-click: edit the audio";
  }
  // on one of several selected clips the same drag changes all of them
  const bool many = fS->sel.size() > 1 && fS->sel.count(h.clipId) && [&] { song::Song::Group g; return S->openGroup({fS->sel.begin(), fS->sel.end()}, h.clipId, g); }();
  if (many) switch (h.zone) {
    case ArrHit::ResizeR: return "Drag: resize all selected clips · Shift: stretch · Alt: off the grid · Top corner: repeat this one";
    case ArrHit::ResizeL: return "Drag: move the start of all selected clips · Shift: stretch · Alt: off the grid · Top corner: repeat this one";
    case ArrHit::FadeIn: return "Drag: fade in all selected clips · Double-click: no fade on this one";
    case ArrHit::FadeOut: return "Drag: fade out all selected clips · Double-click: no fade on this one";
    case ArrHit::FadeInCurve: case ArrHit::FadeOutCurve: return "Drag up or down: bend the fades of all selected clips · Double-click: straight";
    case ArrHit::Gain: return "Drag up or down: gain of all selected clips · Shift: fine · Double-click: 0 dB for this one";
    case ArrHit::Slide: return "Drag: slide the sound of all selected clips, the clips stay · Mod: off the grid";
    default: break;
  }
  if (S->tracks[h.track].clips[h.clip].chain >= 0) switch (h.zone) {
    case ArrHit::Repeat: case ArrHit::RepeatL: case ArrHit::ResizeR: case ArrHit::ResizeL: return "Drag: more or fewer repeats · Double-click: close with a whole repeat · Shift: stretch · Alt or Mod: off the grid";
    case ArrHit::Seam: return "Drag: every repeat longer or shorter, the clip stays where it is · Alt or Mod: off the grid";
    default: break;
  }
  switch (h.zone) {
    case ArrHit::Repeat: case ArrHit::RepeatL: return "Drag: repeat · Shift: stretch · Shift+Mod: stretch off the grid · Alt: off the grid · Edge below: resize";
    case ArrHit::ResizeR: return "Drag: resize · Shift: stretch · Shift+Mod: stretch off the grid · Alt: off the grid · Top corner: repeat";
    case ArrHit::ResizeL: return "Drag: move the start, also back to before Record · Shift: stretch · Shift+Mod: stretch off the grid · Alt: off the grid · Top corner: repeat";
    case ArrHit::FadeIn: return "Drag: fade in · Double-click: no fade";
    case ArrHit::FadeOut: return "Drag: fade out · Double-click: no fade";
    case ArrHit::FadeInCurve: case ArrHit::FadeOutCurve: return "Drag up or down: bend the fade · Double-click: straight";
    case ArrHit::Gain: return "Drag up or down: gain · Shift: fine · Double-click: 0 dB";
    case ArrHit::Slide: return "Drag: slide the sound, the clip stays · Mod: off the grid";
    case ArrHit::WarpMarker: return "Drag: move the warp marker · Alt: off the grid";
    default: break;
  }
  const song::Clip& c = S->tracks[h.track].clips[h.clip];
  if (tool == T::Warp && !c.midi) {
    if (const WarpRows q = warpRows(c, clipRect(h.track, h.clip)); q.on) {
      if (p.y() >= q.hits) return "Drag: hit becomes a marker · Double-click: add a hit · Alt: remove a hit";
      if (fS->pitchDraw && p.y() > q.top) return "Click: add a pitch dot · Drag: move · Shift: jump · Double-click: remove dot · Alt: finer";
    }
    return "Click: pick a piece · Drag: move or set a warp marker · Right-drag: pick several · Shift: slide the piece between two · Double-click: new marker · Alt: off the grid";
  }
  if (tool == T::Pitch && !c.midi) return "Drag: change clip's pitch";
  return std::string("Drag: move · Shift: copy · Shift+Alt: slip · Shift+Alt+Mod: rotate · Shift+Mod: linked copy · Alt: click to cut, drag off the grid · Mod: add to selection · Double-click: ") +
         (c.midi ? "edit the notes · Right-click: menu, also Split into tracks" : "edit the audio · Right-click: menu");
}

// ---- track headers

int ArrHeaders::buttonAt(int t, SkPoint p) const {
  int best = -1;
  float bd = 1e9f;
  auto in = [&](const SkRect& r) { return r.contains(p.x(), p.y()); };
  const bool other = in(foldRect(t)) || in(volRect(t)) || in(panRect(t));  // these keep all of their own room
  for (int i = 0; i < 8; ++i) {
    const SkRect r = buttonRect(t, i);
    if (!in(r.makeOutset(other ? 1 : 4, other ? 1 : 4))) continue;
    const float dx = std::max({r.left() - p.x(), 0.f, p.x() - r.right()}), dy = std::max({r.top() - p.y(), 0.f, p.y() - r.bottom()});
    if (dx + dy < bd) { bd = dx + dy; best = i; }
  }
  if (best >= 0 && bd > 1 && fS->hdrGrid(t))  // the parts only a grid layout has
    for (int k : {HpFreeze, HpByp, HpOut, HpSends, HpColor, HpPhase, HpMono, HpMagnet}) if (in(gridRect(t, k).makeOutset(1, 1))) return -1;
  return best;
}

std::string ArrHeaders::hintAt(SkPoint p) const {
  const song::Song* S = fS->song();
  if (!S) return {};
  auto in = [&](const SkRect& r) { return r.contains(p.x(), p.y()); };
  if (widthAt(p)) return "Drag: tracks wider or narrower · Double-click: standard width";
  if (in(masterRect(1))) return "Master volume · Drag sideways · Shift: fine · Double-click: 0 dB";
  if (in(masterLevel())) return "Level of the Master · Click: its spectrum in the analyser";
  if (in(masterRect(0)) || in(masterRect(5))) return {};
  if (noteAt(p) >= 0) return "Your note · Click: change it";
  if (edgeAt(p)) return "Drag: make row taller or shorter";
  int lane = -1;
  const int t = fS->trackAtY(p.y() + fS->fV.y0, &lane);
  if (t < 0 || t >= (int)S->tracks.size()) return "Right-click: add a track";
  if (lane >= 0) {
    if (S->tracks[t].lanes[lane].take >= 0) return "Click: use this take · Right-click: menu";
    if (lane == 0 && in(laneButton(t, 0, -1).makeOutset(1, 2))) return "Add an automation lane · Right-click: menu";
    if (in(laneButton(t, lane, 0).makeOutset(2, 2))) return "This automation on or off";
    if (in(laneButton(t, lane, 1).makeOutset(2, 2))) return "Remove or archive this automation";
    if (in(trimNumber(t, lane))) return "Trim · Click: type how much, as +3 or -2.5 · Double-click: back to 0";
    if (in(trimRect(t, lane))) return "Trim · Drag: the whole automation up or down · Shift: fine · Double-click: back to 0";
    return "Automation lane · Right-click: menu";
  }
  static const char* const kWhat[] = {"Mute · Drag over other tracks: switch them too", "", "", "Devices · Show this track's instrument and effects",
                                      "Read · Its automation plays, or is ignored", "Write · Record the moves of this track's controls",
                                      "Lanes · Open or close its automation lanes · Right-click: menu", "Monitor · Hear input"};
  if (in(instrumentRect(t))) return "Its notes have no instrument · Click: pick one";
  if (const int v = versionAt(t, p); v >= 0) {
    const song::Track& T = S->tracks[(size_t)t];
    if (versionRects(t).one) return ArrangeScreen::versionName(T, T.version) + " of " + std::to_string(T.versions.size()) + " · Click: the list of this track's versions";
    return ArrangeScreen::versionName(T, v) + (v == T.version ? " · It plays" : " · Click: play this version of the track") + " · Right-click: new, rename, delete";
  }
  if (const int b = buttonAt(t, p); b == 1)
    return "Solo · Mod: " + std::string(fS->soloOne ? "keep the other solos" : "only this track") + " · Drag over other tracks: switch them too · Alt: only this track, and back";
  else if (b == 2)
    return "Record arm · Records what comes in or what you play · Mod: " + std::string(fS->armOne ? "keep the others armed" : "only this track") + " · Drag over other tracks: switch them too";
  else if (b >= 0) return kWhat[b];
  if (S->tracks[t].group && in(foldRect(t).makeOutset(3, 3))) return "Fold or unfold group";
  const std::string of = fS->severalTracks(t).empty() ? "" : " of the " + std::to_string(fS->severalTracks(t).size()) + " selected tracks · Mod: only this one";
  if (in(volRect(t))) return "Volume" + of + " · Drag sideways · Shift: fine · Double-click: 0 dB";
  if (in(panRect(t)))
    return "Pan" + of + (S->tracks[t].split ? " · Drag [ or ]: left or right channel · Between them, or Alt: both · Shift: fine · Double-click: reset · Right-click: menu"
                                            : " · Drag · Double-click: centre · Right-click: split stereo pan");
  if (fS->hdrGrid(t)) {
    static const std::pair<int, const char*> kGrid[] = {{HpFreeze, "Freeze"}, {HpByp, "Effects on or off"}, {HpOut, "Output"}, {HpSends, "Sends"},
                                                        {HpColor, "Track colour"}, {HpPhase, "Turn phase around"}, {HpMono, "Mono"}, {HpMagnet, "Key Magnet on or off"}};
    for (auto [k, w] : kGrid) if (in(gridRect(t, k))) return w;
  }
  if (in(extraRect(t, HpByp))) return "Effects on or off";
  if (in(extraRect(t, HpPhase))) return "Turn phase around";
  if (in(extraRect(t, HpMagnet))) return fS->hdrState(t, HpMagnet).on ? "Key Magnet · Notes follow chords · Click: off" : "Key Magnet · Notes play as pressed · Click: on";
  if (freezeShown(t) && in(freezeRect(t))) return S->tracks[t].frozen ? "Frozen · Click: unfreeze" : "Freeze · Plays from a recording, needs less processor";
  if (in(loadRect(t).makeOutset(0, 2))) return "Load · How much of one processor core this track needs while it plays";
  if (in(countRect(t))) return std::to_string(deviceCount(t)) + (deviceCount(t) == 1 ? " device" : " devices");
  if (in(outRect(t))) return "Output · Where this track goes · Click: change it";
  if (levelAt(p) == t && !in(stripRect(t))) return "Level · Click: its spectrum beside the Master's in the analyser · A red mark: click it away · Drag: move the track";
  if (in(stripRect(t))) return "Click: track colour · Drag: move the track · Mod: select one more · Shift: up to here";
  return "Click: select · Mod: one more · Shift: up to here · Drag: move, or into a group · Double-click: devices · Right-click: menu";
}

std::string ArrCorner::hintAt(SkPoint p) const {
  auto in = [&](const SkRect& r) { return r.contains(p.x(), p.y()); };
  if (in(button(0).makeOutset(2, 2))) return "The selected track is taller than the others";
  if (in(button(1).makeOutset(2, 2))) return "All tracks small, or back";
  if (in(button(2).makeOutset(2, 2))) return "Sections and markers in their own row or a slim strip";
  if (in(button(3).makeOutset(2, 2))) return "List of sections, markers and kept loops · Click a row: go there";
  return {};
}

std::string ArrSectionRow::hintAt(SkPoint p) const {
  if (!fS->song()) return {};
  if (p.y() < markH()) return markerHit(p) >= 0 ? "Click: go there · Drag: move the marker · Double-click: rename · Right-click: menu" : "Double-click: add a marker · Right-click: menu";
  G zone = G::None;
  const int i = sectionHit(p, &zone);
  if (i < 0) return "Drag: mark a section · Double-click: 8 bars · Right-click: menu";
  if (playMark(i).contains(p.x(), p.y())) return "Click: Live from this part";
  if (mixMark(i).contains(p.x(), p.y())) return "This section has a mix of its own · Click: change it";
  if (zone != G::Block) return "Drag: move this edge";
  return "Click: go to its start · Double-click: " + std::string(fS->sectionLooped(i) ? "end the loop" : "loop it") + " · Drag: move it with its music · Alt: a copy · Mod: the label alone · Enter: rename · Right-click: menu";
}

std::string ArrRuler::hintAt(SkPoint p) const {
  const song::Song* S = fS->song();
  if (!S) return {};
  if (fS->phLook.actions && fS->phFx.actOpen) {
    const SkRect pill = actionsRect();
    if (pill.contains(p.x(), p.y())) return ph::actionName(ph::actionAt(pill, p));
  }
  if (fS->tool == ArrangeScreen::Tool::Listen) return "Drag: hear the song under the pointer, both ways";
  if (!offRect().isEmpty() && offRect().contains(p.x(), p.y())) return "The playhead is out of sight · Click: show it";
  const int at = takes(p);
  if (at == kPh) return "Playhead · Drag: move it · Alt: off the grid · Rest on it: quick actions · Right-click: its menu";
  if (double a, b; fS->liveSpan(a, b)) return p.y() >= kRowB ? "Click: move the playhead · Right-click: section menu" : "Live: this part goes round · Click: move the playhead · Drag up or down: zoom";
  if (const int k = keptAt(fS, p); k >= 0 && !keptIsLoop(fS, k)) return S->loops[(size_t)k].name + " · Click: loop it · Right-click: rename, make section, remove";
  if (at == 1 || at == 2) return "Drag: move this end of the loop · Alt: off the grid";
  if (at == 3) return "Loop · Click: on or off · Drag: move · Double-click: keep it by name · Right-click: off, then remove";
  if (p.y() >= kRowB) return "Click: move the playhead · Right-click: section menu";
  return "Click: move playhead · Drag sideways: new loop · Drag up or down: zoom · Double-click: play from here · Right-click: snap";
}

// ---- the note editor

std::string PrCanvas::hintAt(SkPoint p) const {
  if (hiddenTab(true).contains(p.x(), p.y()) || hiddenTab(false).contains(p.x(), p.y())) return "Click: show every note";
  const std::string hint = plainHint(p);
  if (fR->screen()->moreTools().empty() || fR->shownAdded() >= 0) return hint;
  return withAdded(hint, [&](uint32_t keys) {
    PianoRoll::Tool t;
    return moreAt(p, keys, 0, t) < 0 ? std::string() : std::string(PianoRoll::toolName(t));
  });
}

std::string PrCanvas::plainHint(SkPoint p) const {
  const bool keys = p.x() < KEYW;
  if (foldCorner().contains(p.x(), p.y())) return "Fold: only rows that hold notes";
  if (waveBtn().contains(p.x(), p.y())) return "See how the clip sounds, behind or inside its notes";
  if (velBtn().contains(p.x(), p.y())) return "Click: show the lane · Right-click: how it is shown";
  for (const LaneName& n : laneNames())
    if (n.r.contains(p.x(), p.y()))
      return n.key.empty() ? "Every lane and controller" : n.key == fR->laneKey ? "Click: close the lane · Arrow or right-click: how it is shown" : "Click: show this lane · Right-click: how it is shown";
  if (laneLineAt(p)) return "Drag: size this lane";
  if (const char o = overAt(p)) return o == 'l' || o == 'r' ? "Drag: zoom" : o == 'c' ? "The whole clip · Drag: move the view · Double-click: see all of it" : "The whole clip · Click: go there · Double-click: see all of it";
  if (const char k = braceAt(p)) return k == 'l' ? "Drag: where the clip starts · Alt: off the grid" : "Drag: where the clip ends and goes round · Alt: off the grid";
  if (p.y() < RUL && !keys) {
    for (const SkRect& r : fPills) if (r.contains(p.x(), p.y())) return "Click: hear the chord · Right-click: change it";
    if (p.y() < RUL0 && part >= 0) return "Click: move the playhead · Shift-click: not this clip any more";
    if (p.y() < RUL0) return "Click: move playhead";
    if (!fR->slotClip && p.y() < LOOPB) {
      if (loopHotAt(p)) return "Drag: move this end of the loop · Alt: off the grid";
      if (LoopHand::inBand(loopSpanHere(), p.x())) return "Loop · Click: on or off · Drag: move it · Right-click: off, then remove";
    }
    return "Click: move the playhead · Drag sideways: new loop · Double-click: play from here · Right-click: chords";
  }
  if (keys && fR->drums() && p.y() < gridBottom()) return padHint(p);
  if (keys) return p.y() < gridBottom() ? "Click: hear the note · Drag sideways: zoom rows · Drag up or down: scroll · Shift: select every note of this pitch" : "";
  if (fR->velLane && p.y() >= gridBottom()) {
    if (const int k = lineAt(p); k >= 0) return k == 2 ? "Drag: bend line" : "Drag: this end of line";
    if (!fR->noteLane()) return "Drag: draw · Shift: a straight line · Alt: erase";
    return std::string(fR->laneKey == "ch" ? "Drag: how often notes play" : fR->laneKey == "ps" ? "Drag: how far notes slide" : fR->laneKey == "pp" ? "Drag: notes' pressure" : fR->laneKey == "pt" ? "Drag: how high on their pad the notes are played" : "Drag: how hard notes play") +
           " · Shift: a line across them · Double-click: back to normal";
  }
  if (onCurveDot(p)) return "Drag: the notes get faster or slower · Double-click: as they were";
  if (const int h = handleAt(p)) {
    if (!(h & (HTop | HBottom))) return "Drag: stretch the notes in time · Shift: off the grid";
    if (!(h & (HLeft | HRight))) return "Drag: spread the pitches or bring them together · Shift: off the key";
    return "Drag: stretch in time and pitch · Shift: off the grid and the key";
  }
  using T = PianoRoll::Tool;
  const int hit = noteAt(p);
  if (int n; glideDotAt(p, &n) >= 0) return "Drag: another row, or how long it slides · Shift: between the rows · Off the note, or right-click: remove";
  switch (fR->toolShown()) {
    case T::Slide: return hit < 0 ? "Draw into a note: it slides up or down to its pitch" : "Draw out of the note: slide · On to the next note: join · Shift: between rows · Double-click: add a point";
    case T::Hand: if (hit < 0) return "Drag: move the view · Shift: select notes"; break;
    case T::Erase: return "Click or drag: remove notes";
    case T::Mute: return "Click or drag: mute or unmute notes";
    case T::Slice: return "Drag a line over notes: cut them there · Alt: at the grid";
    case T::Velocity: return "Drag up or down: how hard the note plays · Shift: slide · Alt: draw its pressure";
    case T::Zoom: return "Click: zoom in · Drag: zoom to a box · Alt: zoom out";
    case T::Listen: return "Drag over notes: hear them";
    default: break;
  }
  if (hit >= 0) {
    if (const char end = noteEnd(hit, p, 0)) return end == 'r' ? "Drag: change the note's length, or on to the next note: they join · Alt: off the grid" : "Drag: change the note's length · Alt: off the grid";
    const pr::Note& n = fR->notes[(size_t)hit];
    const song::Song* S = fR->screen()->song();
    if (const int heard = song::heardElsewhere(n.raw, n.p), t = S ? S->trackIndex(fR->trackId) : -1; heard >= 0 && t >= 0 && song::recallsTakes(S->trackValue(t).get("kmag")))
      return "Recorded with Key Magnet, heard as " + pr::noteName(heard) + " (gold) · Clip's right-click menu: as heard or as pressed";
    if (hit < (int)fR->sel.size() && fR->sel[(size_t)hit]) return "Drag: move · Wheel: nudge off the grid · Double-click: slide point · Shift: copy, or wheel by grid steps · Mod: off the grid · Mod+Alt: velocity · Right-click: delete or menu";
    return "Drag: move · Double-click: slide point · Shift: copy, or add to selection · Mod: off the grid · Mod+Alt: velocity · Right-click: delete or menu";
  }
  if (fR->toolShown() == T::Paint) return "Drag: paint notes · Alt: off the grid · Mod: select notes";
  if (fR->toolShown() == T::Draw) return "Click: new note, drag to place it · Alt: off the grid · Mod: select notes · Right-drag: select";
  return "Drag: select notes · Double-click: new note · Right-click: menu";
}

// ---- the Mixer

std::string MixerStrip::hintAt(SkPoint p) const {
  const size_t n = fTrack < 0 ? 0 : fP->linkedTo(fTrack).size();
  const std::string of = n ? " of the " + std::to_string(n + 1) + " selected channels · Mod: only this one" : "";
  switch (hit(p).part) {
    case Fader: if (fP->opts.meters) return "Volume" + of + " · Drag up or down · Shift: fine · Double-click: 0 dB";
      if (slim()) return "Volume · Click: show this channel · Drag up or down · Shift: fine · Right-click: menu";
      return "Volume" + of + " · Drag up or down · Shift: fine · Double-click: 0 dB · Right-click: menu";
    case Mute: return "Mute · Drag over other channels: switch them too";
    case Solo: return "Solo · Mod: " + std::string(fP->screen()->soloOne ? "keep the other solos" : "only this one") + " · Drag over other channels: switch them too · Alt: only this one, and back";
    case Pan:
      return "Pan" + of + (trk() && trk()->split ? " · Drag [ or ]: left or right channel · Between them, or Alt: both · Shift: fine · Double-click: reset · Right-click: menu"
                                                 : " · Drag · Shift: fine · Double-click: centre · Right-click: split stereo pan");
    case Send: return "Send" + of + " · Drag sideways · Right-click: before or after the fader, remove";
    case Grip: return "Strip width · Drag · Double-click: normal";
    case FxSlot: {
      song::Engine& e = fP->engine();
      e.askLatencies();
      const std::string d = e.delayOf(master() ? "@master" : fP->song()->tracks[(size_t)fTrack].id, hit(p).index);
      const std::vector<song::Fx>& list = master() ? fP->song()->masterFx : trk()->fx;
      const int i = hit(p).index;
      const std::string who = i >= 0 && i < (int)list.size() && !list[(size_t)i].name.empty() ? list[(size_t)i].name : "Effect";  // (whole, where the slot cuts it short)
      return who + " · " + (d.empty() ? d : d + " · ") + "Double-click: open it · Drag: move it · Alt: copy it · Click the dot: on or off · Right-click: menu";
    }
    case Out: return "Output · Click: where the sound goes · Drag: a cable to a group or return · Alt: a send";
    case FxHid: return std::string(hit(p).index ? "Effects below" : "Effects above") + " · Wheel: scroll · Click: show them · Right-click: list them by name";
    case Impact_: return impactHint();
    case Peak: return "Highest level so far · Click: start again · Shift-click: every channel";
    default: return {};
  }
}

}  // namespace fn::ui
