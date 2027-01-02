// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Grow on the pads (see grow_pads.h).
#include "ctl/grow_pads.h"

#include <algorithm>
#include <cmath>

#include "frame/json.h"

namespace fn::ctl {
namespace grow = perform::grow;
using frame::Json;

namespace {
Json pack(const grow::Child& v) {
  Json n = Json::array(), k = Json::array();
  for (auto& x : v.notes) {
    Json e = Json::array();
    e.push(x.s), e.push(x.l), e.push(x.p), e.push((double)x.v), e.push(x.extra);
    n.push(std::move(e));
  }
  for (float x : v.knobs) k.push((double)x);
  Json j = Json::object();
  j.set("n", std::move(n)).set("k", std::move(k));
  return j;
}
grow::Child unpack(const Json& j) {
  grow::Child v;
  if (const Json* n = j.find("n"))
    for (auto& e : n->a)
      if (e.a.size() >= 4) v.notes.push_back({e.a[0].num(), e.a[1].num(), (int)e.a[2].num(), (float)e.a[3].num(), e.a.size() > 4 ? e.a[4].str() : std::string()});
  if (const Json* k = j.find("k")) for (auto& e : k->a) v.knobs.push_back((float)e.num());
  v.ok = !v.notes.empty();
  return v;
}
// the same to the ear: notes in any order, knobs within what a knob's own steps lose
bool alike(std::vector<grow::Note> a, std::vector<grow::Note> b, const std::vector<float>& k, const std::vector<float>& l) {
  if (a.size() != b.size()) return false;
  auto by = [](const grow::Note& x, const grow::Note& y) { return x.p != y.p ? x.p < y.p : x.s < y.s; };
  std::sort(a.begin(), a.end(), by);
  std::sort(b.begin(), b.end(), by);
  for (size_t i = 0; i < a.size(); ++i)
    if (a[i].p != b[i].p || std::fabs(a[i].s - b[i].s) > 2e-3 || std::fabs(a[i].l - b[i].l) > 2e-3 || std::fabs(a[i].v - b[i].v) > 2e-3) return false;
  for (size_t i = 0; i < k.size() && i < l.size(); ++i) if (std::fabs(k[i] - l[i]) > .01f) return false;
  return true;
}
}  // namespace

const char* GrowPads::dialName(int i) {
  static const char* const n[DIALS] = {"Far", "Identity", "Busy", "Loose", "Bright", "Space"};
  return n[std::clamp(i, 0, DIALS - 1)];
}

std::string GrowPads::open(int track) {
  CGrow g = fM.growRead(track);
  if (g.clip.empty()) return "Grow needs a MIDI clip in the song";
  if (g.now.notes.empty()) return "This clip has no notes yet";
  fOn = true, fTrack = track, fClip = g.clip, fName = g.name;
  fOrigin = g.now, fOthers = g.others;
  fBefore.clear(), fHeld.clear(), fKept.clear(), fYours.clear();
  fPlaying = ORIGINAL, fQueued = NONE;
  fDown = -1;
  fSteer.live = false;
  fDrop = false;
  fSeed = 1;
  for (char c : g.clip) fSeed = fSeed * 131 + (uint8_t)c;
  fLast = grow::same(g.now);
  fFrom = fLast;
  if (!g.saved.empty()) load(g.saved, g);
  make();
  fWritten = {{ORIGINAL, grow::same(fOrigin)}};
  if (fPlaying != ORIGINAL) fWritten.push_back({fPlaying, fLast});
  return {};
}

// what an earlier visit left in the clip. Changed since, while a variation played: the change stays with that pad, and the clip as
// it was is still on the bottom row. Changed on the bottom row: what the clip has now is the origin
bool GrowPads::load(const std::string& text, const CGrow& g) {
  bool ok = false;
  const Json j = Json::parse(text, &ok);
  const Json *o = j.find("origin"), *l = j.find("last"), *ids = j.find("ids"), *k = j.find("kept");
  if (!ok || !o || !l || !ids) return false;
  // the knobs by their ids: devices may have changed since
  auto fit = [&](grow::Child v) {
    std::vector<float> to;
    for (auto& knob : g.now.knobs) {
      float x = knob.v;
      for (size_t i = 0; i < ids->a.size() && i < v.knobs.size(); ++i) if (ids->a[i].str() == knob.id) x = v.knobs[i];
      to.push_back(x);
    }
    v.knobs = std::move(to);
    return v;
  };
  if (k) for (auto& [cell, v] : k->o) if (const int c = std::atoi(cell.c_str()); c >= 0 && c < 2 * PAGE) fHeld[c] = fit(unpack(v));
  auto marks = [&](const char* key, std::set<int>& to) {
    if (const Json* a = j.find(key)) for (auto& e : a->a) if (const int x = (int)e.num(); fHeld.count(x)) to.insert(x);
  };
  marks("marked", fKept), marks("yours", fYours);
  const grow::Child last = fit(unpack(*l)), origin = fit(unpack(*o));
  const int playing = (int)j.getNum("playing", ORIGINAL);
  const bool edited = !alike(last.notes, g.now.notes, {}, {}), variation = playing >= 0 && playing < 2 * PAGE;
  if (!origin.ok || (edited && !variation)) return false;
  if (edited) fHeld[playing] = fLast, fYours.insert(playing);
  fOrigin.notes = origin.notes;
  for (size_t i = 0; i < fOrigin.knobs.size() && i < origin.knobs.size(); ++i) fOrigin.knobs[i].v = origin.knobs[i];
  fFrom = grow::same(fOrigin);
  fPlaying = playing >= ORIGINAL && playing < 2 * PAGE ? playing : ORIGINAL;
  return true;
}

std::string GrowPads::heard() const {
  std::string t;
  if (!fOrigin.ties.empty()) t = "Bass stays with the kick";
  for (auto& e : fOrigin.ends)
    if (e.section) { t += t.empty() ? "Section ends in this clip" : ", section ends here"; break; }
  return t;
}

void GrowPads::close() {
  if (!fOn) return;
  collect();
  fOn = false;
  fQueued = NONE;
}

void GrowPads::make() {
  fBank = grow::bank(fOrigin, fFrom, fSteer, fOthers, fSeed);
  fDrops = grow::drops(fOrigin, fFrom, fSteer);
}

grow::Child GrowPads::shown(int cell) const {
  if (cell == ORIGINAL) return grow::same(fOrigin);
  const auto it = fHeld.find(cell);
  return it != fHeld.end() ? it->second : cell < PAGE ? fBank.cell[(size_t)cell] : fDrops.cell[(size_t)(cell - PAGE)];
}

bool GrowPads::offers(int pad) const {
  if (!fOn || pad < 0 || pad >= 64) return false;
  const int c = cellOf(pad);
  if (c == ORIGINAL || fKept.count(c)) return true;
  // the drop moves are fixed and known, so Live always has them; kept variations narrow the variations only
  if (c < PAGE && fSteer.live && !fKept.empty() && *fKept.begin() < PAGE) return false;
  if (fHeld.count(c)) return true;
  return c < PAGE ? fBank.cell[(size_t)c].ok : fDrops.cell[(size_t)(c - PAGE)].ok;
}

std::string GrowPads::saved(const grow::Child& now) const {
  Json ids = Json::array(), kept = Json::object();
  for (auto& k : fOrigin.knobs) ids.push(k.id);
  for (auto& [c, v] : fHeld) kept.set(std::to_string(c), pack(v));
  Json marked = Json::array(), yours = Json::array();
  for (int c : fKept) marked.push(c);
  for (int c : fYours) yours.push(c);
  Json j = Json::object();
  j.set("ids", std::move(ids)).set("origin", pack(grow::same(fOrigin))).set("last", pack(now)).set("kept", std::move(kept)).set("playing", fPlaying).set("marked", std::move(marked)).set("yours", std::move(yours));
  return j.dump();
}

void GrowPads::collect() {
  const CGrow g = fM.growRead(fTrack, fClip);
  if (g.clip != fClip) return;  // the clip is gone
  grow::Child now = grow::same(g.now);
  std::vector<float> k, was;
  // knobs by id: one that got automation since is no longer among them
  for (size_t i = 0; i < fOrigin.knobs.size() && i < fLast.knobs.size(); ++i)
    for (auto& x : g.now.knobs) if (x.id == fOrigin.knobs[i].id) k.push_back(x.v), was.push_back(fLast.knobs[i]);
  if (alike(now.notes, fLast.notes, k, was)) return;
  // undone or redone: it is a pad that was played before, not a change by hand
  for (auto it = fWritten.rbegin(); it != fWritten.rend(); ++it)
    if (alike(now.notes, it->second.notes, {}, {})) { fPlaying = it->first, fLast = it->second; return; }
  now.knobs = fLast.knobs;
  for (size_t i = 0; i < fOrigin.knobs.size() && i < now.knobs.size(); ++i)
    for (auto& x : g.now.knobs) if (x.id == fOrigin.knobs[i].id) now.knobs[i] = x.v;
  now.ok = !now.notes.empty();
  fLast = now;
  if (fPlaying == ORIGINAL) {
    if (!now.ok) return;  // emptied: the clip as it was is still here to bring back
    fOrigin.notes = now.notes;
    for (size_t i = 0; i < fOrigin.knobs.size() && i < now.knobs.size(); ++i) fOrigin.knobs[i].v = now.knobs[i];
    fFrom = grow::same(fOrigin);
    fBefore.clear();
    make();
  } else {
    fHeld[fPlaying] = now;  // your own change stays with the pad
    fYours.insert(fPlaying);
  }
}

void GrowPads::apply(int cell) {
  collect();
  const grow::Child v = shown(cell);
  if (!v.ok) return;
  const int was = fPlaying;
  fPlaying = cell;
  if (!fM.growWrite(fClip, fOrigin.knobs, v, saved(v))) { fPlaying = was; return; }
  fLast = v;
  if (fDown >= 0 && cell == fDownCell) fStarted = true;
  fWritten.push_back({cell, v});
  if (fWritten.size() > 64) fWritten.erase(fWritten.begin());
}

void GrowPads::go(int cell) {
  if (!fM.playing()) { fQueued = NONE; apply(cell); return; }
  fQueued = cell;
  fBar = fM.barAt(fM.edgeBeat()).bar;
}

void GrowPads::press(int pad, double now) {
  if (!offers(pad)) return;
  const int c = cellOf(pad);
  if (fDown < 0) fBackTo = fQueued != NONE ? fQueued : fPlaying;  // a second finger keeps the first one's way back
  fDown = pad, fDownCell = c, fDownAt = now, fStarted = false;
  go(c);
}

void GrowPads::release(int pad, double now) {
  if (!fOn || pad != fDown) return;
  const bool back = heldLong(now);
  fDown = -1;
  if (back) go(fBackTo);
}

void GrowPads::letGo(double now) {
  if (!fOn) return;
  const bool back = heldLong(now);
  fDown = -1;
  if (back) fQueued = NONE, apply(fBackTo);
}

void GrowPads::tick() {
  if (!fOn || fQueued == NONE) return;
  if (fM.playing() && fM.barAt(fM.edgeBeat()).bar == fBar) return;
  const int c = fQueued;
  fQueued = NONE;
  apply(c);
}

void GrowPads::reread() {
  if (fOn) collect();
}

void GrowPads::keep(int pad) {
  if (!fOn || pad < 8 || pad >= 64) return;
  const int c = cellOf(pad);
  collect();
  if (fKept.erase(c)) {
    if (!fYours.count(c)) fHeld.erase(c);
  } else if (const grow::Child v = c == fPlaying ? fLast : shown(c); v.ok) {
    fHeld[c] = v, fKept.insert(c);
  }
  fM.growWrite(fClip, fOrigin.knobs, fLast, saved(fLast));
}

std::string GrowPads::grow(int pad) {
  if (fSteer.live) return "Live: pads stay as they are";
  if (!offers(pad)) return "";
  collect();
  fBefore.push_back(fFrom);
  fFrom = shown(cellOf(pad));
  make();
  return cellOf(pad) == ORIGINAL ? "Grown from the clip" : "Grown from this pad";
}

std::string GrowPads::back() {
  if (fSteer.live) return "Live: pads stay as they are";
  if (fBefore.empty()) return "Nothing before this";
  fFrom = fBefore.back();
  fBefore.pop_back();
  make();
  return "One step back";
}

float GrowPads::dial(int i) const {
  const float v[DIALS] = {fSteer.howFar, fSteer.identity, fSteer.busy, fSteer.loose, fSteer.bright, fSteer.space};
  return v[std::clamp(i, 0, DIALS - 1)];
}

bool GrowPads::turn(int i, int clicks) {
  if (!fOn || fSteer.live || i < 0 || i >= DIALS) return false;
  float* const v[DIALS] = {&fSteer.howFar, &fSteer.identity, &fSteer.busy, &fSteer.loose, &fSteer.bright, &fSteer.space};
  const float to = std::clamp(*v[i] + .02f * (float)clicks, 0.f, 1.f);
  if (to != *v[i]) *v[i] = to, make();
  return true;
}

void GrowPads::live(bool on) {
  if (!fOn || on == fSteer.live) return;
  fSteer.live = on;
  fQueued = NONE;
  make();
}

void GrowPads::lock(int what) {
  if (!fOn || fSteer.live) return;
  bool* const b[3] = {&fSteer.keepRhythm, &fSteer.keepNotes, &fSteer.keepSound};
  if (what >= 0 && what < 3) *b[what] = !*b[what], make();
}

bool GrowPads::locked(int what) const { return what == 0 ? fSteer.keepRhythm : what == 1 ? fSteer.keepNotes : fSteer.keepSound; }

}  // namespace fn::ctl
