// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Live on the arrange screen (docs/native-ui/live-screen.md): the row of parts slides in, the view may go to the
// playing part, the menus. song::LivePlay plays; ArrangeScreen::livePartsChanged() is the one place that hears of every change.
#include <algorithm>
#include <cmath>

#include "arrange/arrange.h"
#include "arrange/live_row.h"
#include "arrange/clip_dials.h"
#include "arrange/live_stage.h"
#include "arrange/sections.h"
#include "arrange/settings_mark.h"
#include "arrange/song_overview.h"
#include "core/parts_live.h"
#include "core/ui/widgets.h"

namespace fn::ui {
namespace {

constexpr double kSlideT = 0.2, kViewT = 0.3;

MenuItem entry(std::string label, std::function<void()> run, std::string sub = {}) {
  MenuItem m;
  m.label = std::move(label);
  m.run = std::move(run);
  m.sub = std::move(sub);
  return m;
}
MenuItem headRow(std::string label) { MenuItem m = entry(std::move(label), {}); m.head = true; return m; }
MenuItem choice(std::string label, bool on, std::function<void()> run, std::string sub = {}) {
  MenuItem m = entry(std::move(label), std::move(run), std::move(sub));
  m.check = true;
  m.checked = on;
  return m;
}

}  // namespace

// ============================================================================================ what changed

float ArrangeScreen::rowsTop() const { return fLiveH + ArrRuler::kH + rowsAbove(); }

bool ArrangeScreen::liveSpan(double& a, double& b) const {
  if (!fSong || !fPartPlay.on() || clipLoop()) return false;
  a = fPartPlay.partStart();
  b = fPartPlay.partEnd();
  return b > a;
}

bool ArrangeScreen::liveSpanOf(int t, double& a, double& b) const {
  if (!liveSpan(a, b)) return false;
  if (t < 0 || t >= (int)fSong->tracks.size() || !fPartPlay.held(fSong->tracks[(size_t)t].id)) return true;
  if (const int i = fSong->partById(fPartPlay.heldPart(fSong->tracks[(size_t)t].id)); i >= 0) {
    a = fSong->sections[(size_t)i].start;
    b = a + fSong->sections[(size_t)i].len;
  }
  return true;
}

void ArrangeScreen::livePartsChanged() {
  if (!fLiveRow) return;
  const bool on = fPartPlay.on();
  partsHeard();
  fLiveSlide.aim(on ? 1.f : 0.f, kSlideT);
  fLiveRow->sync();
  fLiveCell->invalidate();
  fHoldCol->invalidate();
  fClipDials->sync();
  fClipDials->follow(true);
  fTimeline->invalidate();
  fRuler->invalidate();
  if (sectionRow && !sectionRow->hidden()) sectionRow->invalidate();
  if (fLiveBtn) fLiveBtn->setOn(on);
  if (fLatBtn && fLatBtn->on() != latencyActive()) {  // Low latency goes with Live
    lowLatencyShows();
    fTimeline->dropPictures();
  }
  // the view goes to the part when it starts to play, not at every note that is edited in it
  double a = 0, b = 0;
  if (on && liveZoom && liveSpan(a, b)) {
    if (a != fLiveView.seenA || b != fLiveView.seenB) liveViewTo(a, b);
    fLiveView.seenA = a;
    fLiveView.seenB = b;
  } else if (fLiveView.saved) liveViewBack();
  wake();
}

void ArrangeScreen::setLiveNext(const LiveNext& n) {
  if (n == liveNext) return;
  liveNext = n;
  if (fLiveRow) fLiveRow->sync();
  if (onState) onState();  // the Push
}

void ArrangeScreen::setLiveOptions(bool zoom, bool low) {
  if (zoom == liveZoom && low == liveLow) return;
  liveZoom = zoom;
  liveLow = low;
  livePartsChanged();
}

void ArrangeScreen::setLiveDials(bool on) {
  if (on == fLiveDials) return;
  fLiveDials = on;
  fClipDials->width(fLiveH > 0 ? fClipDials->wide() : 0);
  relayout();
  livePartsChanged();
  fClipDials->sync();
}

void ArrangeScreen::playPart(int i) {
  if (!fSong || i < 0 || i >= (int)fSong->sections.size()) return;
  fSong->nameParts();
  fPartPlay.launch(fSong->sections[(size_t)i].id, fBeat);
}

// ============================================================================================ the row slides, the view moves

bool ArrangeScreen::stepLiveScreen(double now) {
  bool moving = fLiveSlide.pend || fLiveSlide.w.running(now);
  if (moving || fLiveH != std::round(LiveRow::high(this) * fLiveSlide.to)) {
    moving = fLiveSlide.step(now);
    const float k = moving ? fLiveSlide.at(now) : fLiveSlide.to, h = std::round(LiveRow::high(this) * k);
    if (h != fLiveH) {
      fLiveH = h;
      for (View* v : {(View*)fLiveRow, (View*)fLiveCell}) {
        v->height(h);
        if (v->hidden() != (h <= 0)) v->setHidden(h <= 0);
      }
      fHoldCol->width(kHeadGap + std::round(HoldCol::kW * k));
      fClipDials->width(std::round(fClipDials->wide() * k));
      fClipDials->sync();
      relayout();
      invalidate();
      if (!moving) fLiveRow->sync();  // its width is right now
    }
  }
  if (fLiveView.on) {
    if (fLiveView.t0 < 0) fLiveView.t0 = now;
    const double u = Tween::instant ? 1 : std::clamp((now - fLiveView.t0) / kViewT, 0.0, 1.0), e = easeInOut((float)u), w = std::max(50.f, timelineWidth());
    const double a = fLiveView.a0 + (fLiveView.a1 - fLiveView.a0) * e, b = fLiveView.b0 + (fLiveView.b1 - fLiveView.b0) * e;
    fV.x0 = a;
    fV.ppb = std::clamp(w / std::max(0.01, b - a), kPpbMin, kPpbMax);
    if (u >= 1 && !moving) {  // the row and the Hold buttons slide at the same time: the last frame has the width that stays
      fLiveView.on = false;
      if (fLiveView.back) { fV.x0 = fLiveView.x0; fV.ppb = fLiveView.ppb; fLiveView.saved = fLiveView.back = false; }
    } else moving = true;
    if (fV.x0 < 0) roam();
    viewChanged();
  }
  return moving;
}

// a little of what stands before and after the part stays in sight
void ArrangeScreen::liveViewTo(double a, double b) {
  if (picOn() || !fSongOv->hidden()) return;  // notes are open in a clip, or the whole song is shown: that view is not Live's
  const double w = std::max(50.f, timelineWidth()), room = (b - a) * 0.03;
  if (!fLiveView.saved) { fLiveView.saved = true; fLiveView.x0 = fV.x0; fLiveView.ppb = fV.ppb; }
  fLiveView.back = false;
  fLiveView.a0 = fV.x0;
  fLiveView.b0 = fV.x0 + w / fV.ppb;
  fLiveView.a1 = a - room;
  fLiveView.b1 = b + room;
  fLiveView.t0 = -1;
  fLiveView.on = true;
}

void ArrangeScreen::liveViewBack() {
  const double w = std::max(50.f, timelineWidth());
  fLiveView.seenA = fLiveView.seenB = -1;
  if (picOn() || !fSongOv->hidden()) { fLiveView.saved = fLiveView.on = false; return; }
  if (fLiveView.back) return;
  fLiveView.back = true;
  fLiveView.a0 = fV.x0;
  fLiveView.b0 = fV.x0 + w / fV.ppb;
  fLiveView.a1 = fLiveView.x0;
  fLiveView.b1 = fLiveView.x0 + w / fLiveView.ppb;
  fLiveView.t0 = -1;
  fLiveView.on = true;
}

// The song stays: a part that fits is brought into sight once and then the view rests, however often it goes round. A longer
// one turns page by page.
double ArrangeScreen::liveFollow(double beat, float width) const {
  const double seen = width / fV.ppb, a = fPartPlay.partStart(), b = fPartPlay.partEnd();
  if (fLiveView.on || fLiveView.saved || !(b > a)) return fV.x0;
  if (b - a <= seen * 0.96) return a >= fV.x0 - 1e-6 && b <= fV.x0 + seen + 1e-6 ? fV.x0 : a - std::min(seen * 0.04, (seen - (b - a)) / 2);
  return beat > fV.x0 + seen * 0.92 || beat < fV.x0 ? beat - seen * 0.04 : fV.x0;
}

// ============================================================================================ the menus

std::vector<MenuItem> ArrangeScreen::liveItems() {
  std::vector<MenuItem> v{headRow("A part takes over")};
  const std::string now = fPartPlay.when();
  for (auto& [id, label] : {std::pair<const char*, const char*>{"bar", "On next bar"}, {"beat", "On next beat"}, {"end", "When playing part ends"}, {"now", "At once"}})
    v.push_back(choice(label, now == id, [this, w = std::string(id)] { fPartPlay.setWhen(w); livePartsChanged(); }));
  v.push_back({"-"});
  if (prefItem) {
    MenuItem z = prefItem("live.zoom", "Zoom to playing part"), l = prefItem("live.lowLatency", "Low latency while Live is on"), d = prefItem("live.clipDials", "Clip dials"), g = prefItem("live.playGoes", "Follow what I play");
    z.sub = "Off: song stays as is";
    g.sub = "Play a part's notes: band goes there";
    g.onOff = g.keep = z.onOff = z.keep = l.onOff = l.keep = d.onOff = d.keep = true;
    d.sub = "Four per track, for playing clip";
    v.push_back(std::move(g));
    v.push_back(std::move(z));
    v.push_back(std::move(l));
    v.push_back(std::move(d));
  }
  if (prefItem) {
    v.push_back(headRow("Window edge"));
    MenuItem e = entry("Window edge", {});
    e.chips = true;
    for (auto& [id, label] : {std::pair<const char*, const char*>{"bar", "Bar on Top"}, {"low", "Bar Below"}, {"runs", "Runs with Part"}, {"line", "Line"}, {"corners", "Corners"}, {"top", "Top"}, {"none", "None"}})
      e.kids.push_back(choice(label, fLiveLook.edge == id, [this, w = std::string(id)] { if (onPref) onPref("live.edge", w); }));
    v.push_back(std::move(e));
    v.push_back(headRow("Look while Live is on"));
    MenuItem mode = entry("Dark or light", {});
    mode.chips = true;
    for (auto& [id, label] : {std::pair<const char*, const char*>{"dark", "Dark"}, {"light", "Light"}, {"amber", "Amber"}})
      mode.kids.push_back(choice(label, fLiveLook.mode == id, [this, w = std::string(id)] { if (onPref) onPref("live.light", w); }));
    v.push_back(std::move(mode));
    for (auto& [id, label] : {std::pair<const char*, const char*>{"live.edgeThick", "Thick edge"}, {"live.beat", "Beat lamps"}, {"live.black", "Stage colours"}, {"live.countdown", "Large countdown"}, {"live.partSigns", "Part signs"},
                              {"live.clips", "Clear song"}, {"live.tracks", "Stage tracks"}, {"live.lines", "Clear automation"}, {"live.dials", "Bold dials"}, {"live.warn", "Large warnings"}, {"live.bigParts", "Larger parts"}, {"live.stepBack", "Building tools step back"}}) {
      MenuItem k = prefItem(id, label);
      k.onOff = k.keep = true;
      v.push_back(std::move(k));
    }
    v.push_back({"-"});
  }
  if (hasCmd && hasCmd("set.list")) {
    v.push_back(entry("Set list…", [this] { if (runCmd) runCmd("set.list"); }, "several songs in a row, without a gap"));
    v.back().shortcut = "=set.list";
  }
  if (hasCmd && hasCmd("room.correct")) {
    v.push_back(entry("Room correction…", [this] { if (runCmd) runCmd("room.correct"); }, "Measures this room with a microphone"));
    v.back().shortcut = "=room.correct";
    if (prefItem) { v.back().check = true; v.back().checked = prefItem("room.on", "").checked; }
  }
  if (hasCmd && hasCmd("audio.speakers")) {
    v.push_back(entry("Speakers…", [this] { if (runCmd) runCmd("audio.speakers"); }, "Where they stand, what each plays, what to move"));
    v.back().shortcut = "=audio.speakers";
  }
  if (hasCmd && hasCmd("live.listenAlong")) {
    v.push_back(entry("Listening microphone…", [this] { if (runCmd) runCmd("live.listenAlong"); }, "Says when speakers sound different than at soundcheck"));
    v.back().shortcut = "=live.listenAlong";
  }
  if (!stageWin) {
    v.push_back(entry("Stage window", [this] { openStage(this); }, "large buttons, the countdown, and macros for every part"));
    v.back().shortcut = "=live.stage";
  }
  if (fPartPlay.anyHeld()) v.push_back(entry("Let go of every held track", [this] { fPartPlay.releaseAll(); }));
  return v;
}

void ArrangeScreen::liveMenu(SkPoint at) {
  if (!window() || !fSong) return;
  std::vector<MenuItem> v = liveItems();
  v.push_back({"-"});
  v.push_back(entry(fPartPlay.on() ? "Switch Live off" : "Switch Live on", [this] { if (runCmd) runCmd("live.on"); }));
  v.back().shortcut = "=live.on";
  openMenu(*window(), std::move(v), at);
}

void ArrangeScreen::newPartMenu(SkPoint at) {
  if (!window() || !fSong) return;
  std::vector<MenuItem> v{headRow("New empty part")};
  for (int n : {4, 8, 16}) v.push_back(entry(std::to_string(n) + " bars", [this, n] { if (runCmd) runCmd("live.new." + std::to_string(n)); }));
  v.push_back({"-"});
  const int i = fPartPlay.on() ? fSong->partById(fPartPlay.part()) : fSong->sectionAt(fCursor);
  MenuItem c = entry(i >= 0 ? "Copy \"" + fSong->sections[(size_t)i].name + "\"" : "Copy playing part", [this] { if (runCmd) runCmd("live.copy"); }, "with its clips, to change without touching the song");
  c.disabled = i < 0;
  v.push_back(std::move(c));
  openMenu(*window(), std::move(v), at);
}

void ArrangeScreen::partMenu(int i, SkPoint at) {
  if (!window() || !fSong || i < 0 || i >= (int)fSong->sections.size()) return;
  const song::Section s = fSong->sections[(size_t)i];
  // the menu may stay open while the song changes: every entry looks its part up again
  auto with = [this, id = s.id](std::function<void(int)> f) { return [this, id, f] { if (const int k = fSong ? fSong->partById(id) : -1; k >= 0) f(k); }; };
  std::vector<MenuItem> v{headRow(s.name)};
  v.push_back(entry(fPartPlay.waiting() == s.id ? "Don't take over" : "Play this part", with([this](int k) { playPart(k); })));
  v.push_back({"-"});
  v.push_back(headRow("It plays"));
  auto rule = [&](const char* label, int n) { v.push_back(choice(label, s.times == n, with([this, n](int k) { if (fSong->setPartRule(k, n, n && fSong->sections[(size_t)k].thenStop)) edited(false); }))); };
  rule("Until I choose another", 0);
  rule("Once", 1);
  rule("2 times", 2);
  rule("4 times", 4);
  if (s.times != 0 && s.times != 1 && s.times != 2 && s.times != 4) rule((std::to_string(s.times) + " times").c_str(), s.times);
  if (s.times > 0) {
    v.push_back(headRow("Then"));
    MenuItem then = entry("Then", {});
    then.chips = true;
    for (bool stop : {false, true}) then.kids.push_back(choice(stop ? "Stop" : "Next part", s.thenStop == stop, with([this, stop](int k) { if (fSong->setPartRule(k, fSong->sections[(size_t)k].times, stop)) edited(false); })));
    v.push_back(std::move(then));
  }
  v.push_back({"-"});
  v.push_back(headRow("Its own mix, only in Live"));
  for (MenuItem& m : partMixItems(i)) v.push_back(std::move(m));
  v.push_back({"-"});
  v.push_back(entry("Rename…", with([this](int k) { renameSection(k); })));
  MenuItem col = entry("Colour", {});
  col.swatches = song::sectionColors();
  col.swatch = s.color;
  col.pick = [this, id = s.id](SkColor n) { if (const int k = fSong->partById(id); k >= 0 && fSong->setSections({{k, -1, 0, "", n}}, "Part colour")) edited(false); };
  v.push_back(std::move(col));
  v.push_back(headRow("Length, in bars"));
  MenuItem len = entry("Length, in bars", {});
  len.chips = true;
  const double bar = std::max(0.25, fSong->sigs.pos(s.start + 1e-6).len);
  for (int n : {1, 2, 4, 8, 16, 32})
    len.kids.push_back(choice(std::to_string(n), std::fabs(s.len - n * bar) < 1e-6, with([this, n, bar](int k) { if (fSong->setPartLength(k, n * bar)) edited(true); })));
  v.push_back(std::move(len));
  v.push_back({"-"});
  v.push_back(entry("Copy beside song", with([this](int k) { if (fSong->copyBeside(k) >= 0) edited(true); }), "a version to change without touching the song"));
  if (s.side) v.push_back(entry("Put it at the end of the song", with([this](int k) { if (fSong->sideIntoSong(k, fSong->sigs.barEnd(fSong->endBeat))) edited(true); }), "or drag it down to where it belongs"));
  MenuItem rm = entry(s.side ? "Remove, with its clips" : "Remove part's name", with([this, side = s.side](int k) { if (fSong->removePart(k)) edited(side); }), s.side ? "" : "the music stays where it is");
  rm.danger = s.side;
  v.push_back(std::move(rm));
  openMenu(*window(), std::move(v), at);
}

}  // namespace fn::ui
