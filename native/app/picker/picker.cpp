// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/picker.h"

#include "mice/hands.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "core/app_core.h"
#include "core/parts_live.h"
#include "devices/dock.h"
#include "mixer/mixer.h"
#include "picker/watch.h"

namespace fn::picker {

double (*clock)() = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };

System*& systemOf() {
  static System* s = nullptr;
  return s;
}

namespace {
constexpr double kDwell = 0.18;  // a slot that opens more, pointed at for so long, opens
constexpr double kStill = 0.15;  // "move at once = move the view": held still for so long it is the picker
constexpr float kSteady = 4;     // points a still hand may move
constexpr double kEarly = 0.012; // a timer may come this much too soon

uint32_t bit(int button) { return button >= 0 && button < 31 ? 1u << button : 0u; }
// the key of a trigger that is one: held, or sent by a button of the mouse
Key keyOf(const ui::MouseTrigger& t) { return ui::isHoldKey(t.button) ? ui::keyOfHold(t.button) : ui::isKeyButton(t.button) ? Key(t.button - ui::kKeyButton) : Key::Unknown; }
float gap(const SkRect& r, SkPoint p) {
  const float x = std::max({r.left() - p.x(), 0.f, p.x() - r.right()}), y = std::max({r.top() - p.y(), 0.f, p.y() - r.bottom()});
  return std::hypot(x, y);
}
// The pickers of a new app. A trackpad has no wheel button: there the Q key holds them
Sets usual() {
  Sets s = defaults();
  if (hands::current().padOnly())
    for (Picker& p : s.all)
      if (p.on == ui::MouseTrigger{0, 2}) p.on = ui::holdOf(Key::Q);
  return s;
}
}  // namespace

System::System(AppCore& app, Actions::App a) : fApp(app), W(app.ui()), fAct([&] {
  a.pickerName = [this](const std::string& id) { const Picker* p = fSets.find(id); return p ? p->name : std::string(); };
  return std::move(a);
}()) {
  frame::Prefs& p = app.frame().prefs;
  hands::refresh(app.host(), p);
  p.define(kPref, toJson(usual()));
  p.define(kWheel, frame::Json("picker"));
  read();
  systemOf() = this;
  fToken = p.observe([this](const std::string& id) { if (id == kPref) read(); });
  frame::Registry& R = app.frame().cmds;
  R.onRun = [cell = fWatch, in = std::make_shared<int>(0), before = std::move(R.onRun)](const std::string& id, bool after) {
    if (before) before(id, after);
    *in = std::max(0, *in + (after ? -1 : 1));
    if (after && !*in && *cell) (*cell)->command(id);  // not what a command runs by itself
  };
}
System::~System() {
  if (systemOf() == this) systemOf() = nullptr;
  if (Watch* w = std::exchange(*fWatch, nullptr); w && W.hasLayer(w)) W.closeLayer(w);
  if (Editor* e = *fEditor) { e->onDone = nullptr; e->done(); }
  endHand();
  drop();
  fState = State::Closed;
  fApp.frame().prefs.unobserve(fToken);
}

void System::handsChanged() {
  if (!hands::refresh(fApp.host(), fApp.frame().prefs)) return;
  fApp.frame().prefs.define(kPref, toJson(usual()));
  read();
}

void System::read() {
  Sets s = fromJson(fApp.frame().prefs.get(kPref));
  if (s == fSets) return;
  cancel();
  fSets = std::move(s);
  if (*fEditor) (*fEditor)->renewed();
}
void System::set(Sets s) { fApp.frame().prefs.set(kPref, toJson(s)); }  // read() hears of it

std::string System::clash(const Picker& p) const {
  if (!p.hasTrigger()) return {};
  for (const ui::MouseTool& m : fApp.arrangement()->moreTools())
    if (m.on == p.on) return ui::triggerName(p.on) + " is " + ui::toolInfo(m.tool).name + " in Tool Bar";
  for (const Picker& o : fSets.all) {
    if (o.id == p.id) break;
    if (o.sameTrigger(p)) return ui::triggerName(p.on) + " opens " + o.name;
  }
  return {};
}

void System::useHere(const std::string& id) {
  Sets s = fSets;
  const Picker* p = s.find(id);
  if (!p || !p->hasTrigger()) return;
  const ui::MouseTrigger on = p->on;
  std::vector<ui::MouseTool> tools = fApp.arrangement()->moreTools();
  if (std::erase_if(tools, [&](const ui::MouseTool& m) { return m.on == on; })) fApp.arrangement()->setMoreTools(std::move(tools));
  const Picker mine = *p;
  for (Picker& o : s.all) if (o.id != id && o.sameTrigger(mine)) o.on = Picker::noTrigger();
  set(std::move(s));
}

Editor* System::edit(const std::string& id, SkPoint at, int slot, std::function<void()> done) {
  const Picker* p = fSets.find(id);
  if (!p || p->slots.empty() || !fApp.arrangement()) return nullptr;
  cancel();
  drop();
  if (Editor* e = *fEditor) { e->onDone = nullptr; e->done(); }
  auto v = std::make_unique<Editor>(*this, W, id, slot, at, fEditor);
  Editor* e = *fEditor = v.get();
  e->onDone = std::move(done);
  W.openLayer(std::move(v), {0, 0}, false, false);
  W.focus(e);
  return e;
}
void System::watch(const std::string& id, int slot, SkPoint at, const SkRect& card) {
  if (*fWatch || !fSets.find(id)) return;
  auto v = std::make_unique<Watch>(*this, W, id, slot, at, card, fWatch);
  *fWatch = v.get();
  W.openLayer(std::move(v), {0, 0}, false, false);
  fApp.arrangement()->focus();
}
void System::glance() { if (*fWatch) fApp.host().callLater(0.03); }
Editor* System::editLast() {
  if (*fWatch) { (*fWatch)->stop(); return *fEditor; }
  if (fState != State::Closed) { const std::string id = fNow.id; const SkPoint at = fAt; return edit(id, at); }
  if (clock() - fLastT < 0.5) return edit(fLastId, fLastAt);  // a key closed it just now, and that key was this command's
  const std::string id = fSets.find(fLastId) ? fLastId : fSets.all.empty() ? "" : fSets.all[0].id;
  const SkRect t = fApp.arrangement()->timeline()->winRect();
  SkPoint p = W.pointerPos();
  if (!t.contains(p.x(), p.y())) p = {std::round(t.centerX()), std::round(t.centerY())};
  return edit(id, p);
}

Place System::placeAt(SkPoint p) const {
  const ui::ArrangeScreen* A = fApp.arrangement();
  for (const ui::View* v = W.viewUnder(p, *fCell); v; v = v->parent()) {
    if (v == A->pianoRoll()) return Place::Notes;
    if (v == A->mixer()) return Place::Mixer;
    if (fApp.devicesDock() && v == fApp.devicesDock()) return dialsAt(p).empty() ? Place::Arrange : Place::Device;
  }
  return Place::Arrange;
}

std::vector<std::string> System::dialsAt(SkPoint p) const {
  std::vector<std::string> v;
  const std::string dev = fApp.devicesDock() ? fApp.devicesDock()->deviceAt(p) : "";
  if (dev.empty()) return v;
  for (const ctl::CDevice& d : fAct.ground().model->devices(fApp.devicesDock()->track()))
    for (const std::string& id : d.params) if (id.rfind(dev, 0) == 0) v.push_back(id);
  return v;
}

std::string System::trackAt(SkPoint p) const {
  const ui::ArrangeScreen* A = fApp.arrangement();
  const song::Song* S = A->song();
  int t = -2;
  for (const ui::View* v = W.viewUnder(p, *fCell); v && t == -2; v = v->parent()) {
    SkRect r;
    if (v == A->mixer()) t = A->mixer()->trackUnder(p);
    else if (v == A->pianoRoll()) t = A->pianoRoll()->track;
    else if (fApp.devicesDock() && v == fApp.devicesDock()) t = A->selTrack;  // it shows the selected one
    else if (v == A) { t = A->trackUnder(p, r); break; }
  }
  return S && t >= 0 && t < (int)S->tracks.size() ? S->tracks[(size_t)t].id : "";
}

int System::forPress(uint32_t mods, int button, Place here) const {
  if (button < 0 || button >= ui::kKeyButton) return -1;
  for (const Place place : {here, Place::Any})
    for (int i = 0; i < (int)fSets.all.size(); ++i) {
      const Picker& p = fSets.all[(size_t)i];
      if (p.place == place && p.on.button == button && p.on.mods == (mods & ui::kTriggerMods) && ui::goodTrigger(p.on) && !p.slots.empty()) return clash(p).empty() ? i : -1;
    }
  return -1;
}
int System::forKey(const KeyEvent& e, Place here) const {
  for (const Place place : {here, Place::Any})
    for (int i = 0; i < (int)fSets.all.size(); ++i) {
      const Picker& p = fSets.all[(size_t)i];
      const Key k = keyOf(p.on);
      if (p.place != place || k == Key::Unknown || (e.key != k && e.pad != k) || p.on.mods != (e.mods & ui::kTriggerMods) || p.slots.empty()) continue;
      return clash(p).empty() ? i : -1;
    }
  return -1;
}

bool System::may(SkPoint p, bool byKey, int button) const {
  ui::ArrangeScreen* A = fApp.arrangement();
  if (!A || !A->song() || A->hidden() || fApp.noSong()) return false;
  if (*fEditor || W.captured() || W.movingLayer() || W.dialogOpen() || W.keyCapture || W.menuOpen(W.root())) return false;
  if (byKey && W.keysElsewhere()) return false;
  bool raw = false;
  for (const ui::View* v = W.viewUnder(p, *fCell); v; v = v->parent()) {
    if (v == A || v == A->pianoRoll()) return true;
    raw |= v->sideButtons();
  }
  // not over a picture of the settings that waits for just this press; and a click with a key held means other things outside
  // the arrangement
  return !raw && (byKey || button > 1);
}

// ============================================================================================ open and close

void System::begin(int i, SkPoint p) {
  drop();
  fIndex = i;
  fNow = fSets.all[(size_t)i];
  fFeel = fSets.feel;
  fPlace = placeAt(p);
  fOut = false;
  fAt = fP = p;
  fT = clock();
  fDwell = -1;
  fHand = Hand::None;
  fUsed = false;
  fSong = fApp.arrangement()->song();
  fSongs = fApp.arrangement()->songsOpened();
  fApp.arrangement()->timeline()->stopGlide();  // as any press there does
  bool notes = false;
  for (const ui::View* v = W.viewUnder(p, nullptr); v; v = v->parent()) notes |= v == fApp.arrangement()->pianoRoll();
  fAct.overNotes(notes);
  fAct.over(trackAt(p), fPlace == Place::Device ? dialsAt(p) : std::vector<std::string>());
  fAct.noteTool();
}

bool System::draw(int i) {
  if (*fCell) return true;
  if (i < 0 || fNow.slots.empty()) return false;
  // nothing under it stays lit, no tooltip comes up
  PointerEvent l;
  l.kind = PointerEvent::Leave;
  l.x = fP.x() * W.zoom();
  l.y = fP.y() * W.zoom();
  l.mods = fMods;
  W.pointer(l);
  auto v = std::make_unique<Layer>(fNow, fAct, W, fAt, fCell, fFeel);
  Layer* up = *fCell = v.get();
  W.openLayer(std::move(v), {0, 0}, false, false);
  tellOver(*up);
  up->wakeUp();  // it comes in by itself, the pointer need not move
  if (fState == State::Open) stays();
  return true;
}

void System::tellOver(Layer& l) const {
  const bool dials = fPlace == Place::Device;
  const bool mine = std::any_of(fNow.slots.begin(), fNow.slots.end(), [&](const Slot& s) { return s.how == "here" || (dials && s.id.rfind("dial:", 0) == 0); });
  const ui::ArrangeScreen* A = fApp.arrangement();
  const song::Song* S = A->song();
  const std::string id = mine ? trackAt(fAt) : "";
  const int t = id.empty() ? -1 : S->trackIndex(id);
  if (t < 0) return;
  SkRect row = SkRect::MakeEmpty();
  if (fPlace == Place::Arrange && A->trackUnder(fAt, row) == t) row.fRight = A->timeline()->winRect().right();
  l.over(row, S->tracks[(size_t)t].color, dials ? fApp.devicesDock()->deviceName(fAt) : S->tracks[(size_t)t].name);
}

bool System::rests() const {
  return fFeel.last && fFeel.middle != Middle::Cross && !fAct.lastTool().empty() &&
         std::any_of(fNow.slots.begin(), fNow.slots.end(), [](const Slot& s) { return s.id.rfind("tool:", 0) == 0; });
}
void System::stays() { if (*fCell && rests()) (*fCell)->rest("Back to " + fAct.face(fAct.lastTool()).text); }
bool System::lastTool(SkPoint p) {
  if (!rests()) return false;
  const Slot s = fAct.lastTool();
  close(-1, p);
  fAct.run(s);
  return true;
}

void System::drop() {
  if (Layer* l = *fCell) {
    *fCell = nullptr;
    if (W.hasLayer(l)) W.closeLayer(l);
  }
}

void System::endHand() {
  const Hand h = std::exchange(fHand, Hand::None);
  if (h == Hand::Rows) fAct.release();
  if (h == Hand::Slide) { fAct.slideEnd(); if (*fCell) (*fCell)->slide(-1, false); }
  if (h == Hand::Hold && fSlot >= 0) fAct.held(slotAt(fSlot), false);
}

void System::close(int chosen, SkPoint p, bool tell) {
  endHand();
  fState = State::Closed;
  fLastId = fNow.id;
  fLastAt = fAt;
  fLastT = clock();
  fDwell = -1;
  if (std::exchange(fByKey, false)) fSpent = fKey;  // it may still be down
  if (*fCell && !W.hasLayer(*fCell)) *fCell = nullptr;  // "close every window" took it
  if (Layer* l = *fCell) l->leave(chosen, p);
  if (!tell) return;
  PointerEvent m;  // what is under the hand lights up again
  m.x = p.x() * W.zoom();
  m.y = p.y() * W.zoom();
  m.mods = fMods;
  W.pointer(m);
}

void System::cancel() {
  if (fState == State::Closed) return;
  close(-1, fP, false);
}

void System::lost() {
  if (*fEditor) (*fEditor)->letGo();
  cancel();
  fSpent = {};
  fEat = 0;
  fAte = false;
}

bool System::alive() {
  if (fState == State::Closed) return false;
  ui::ArrangeScreen* A = fApp.arrangement();
  const bool gone = A->song() != fSong || A->songsOpened() != fSongs || W.dialogOpen() || (*fCell && (!W.hasLayer(*fCell) || (*fCell)->room() != W.size())) || (!*fCell && fState == State::Open);
  if (gone) cancel();
  return !gone;
}

bool System::show(const std::string& id, SkPoint at) {
  int i = -1;
  for (int k = 0; k < (int)fSets.all.size(); ++k) if (fSets.all[(size_t)k].id == id) i = k;
  if (i < 0 || fSets.all[(size_t)i].slots.empty() || !fApp.arrangement()->song()) return false;
  cancel();
  begin(i, at);
  fState = State::Open;
  return draw(i);
}

// ============================================================================================ the hand

void System::pointAt(int slot) {
  Layer* l = *fCell;
  if (!l || slot == l->hover()) return;
  l->point(slot);
  const Kind k = slot < 0 ? Kind::None : l->board().kinds[(size_t)slot];
  const bool opens = k == Kind::More || (fState == State::Held && (k == Kind::Slide || k == Kind::Held));
  fDwell = opens && !l->board().faces[(size_t)slot].dim ? clock() + kDwell : -1;
  if (opens) fApp.host().callLater(kDwell);
}

void System::openList(int slot, SkPoint p) {
  Layer* l = *fCell;
  if (!l) return;
  fDwell = -1;
  l->openList(slot, fAct.list(slotAt(slot)), p);
}

void System::move(SkPoint p, bool hold) {
  const SkPoint was = std::exchange(fP, p);
  Layer* l = *fCell;
  fOut |= SkPoint::Distance(p, fAt) > style().place.dead;
  if (!l) return;
  if (fHand == Hand::Slide) {
    // out to the side: a hand on its way to another slot
    if (hold && std::fabs(p.x() - fFrom.x()) > 60 && std::fabs(p.x() - fFrom.x()) > std::fabs(p.y() - fFrom.y())) endHand();
    else { fAct.slideTo(fFrom.y() - p.y()); l->renew(); return; }
  }
  if (fHand == Hand::Rows) {
    if (const ListBox* b = l->list()) {
      const int row = b->at(p);
      l->pointRow(row);
      l->edgeRun(b->pull(p) * style().run);
      if (row >= 0) {
        const std::string id = b->list.rows[(size_t)row].id;
        fAct.over(id);
        l->renewList(fAct.list(slotAt(b->slot)));
      }
    }
    return;
  }
  if (const ListBox* b = l->list()) {
    // on it, on its way to it, or resting beside it: it stays. Back to the others: they are there again
    if (b->holds(p) || gap(b->r, p) < gap(b->r, was) - 0.2f || p == was) {
      l->pointRow(b->at(p));
      l->edgeRun(b->pull(p) * style().run);
      return;
    }
    l->closeList();
  }
  if (l->onSlider(p)) return;
  const int i = l->board().L.hit(p, hold);
  if (l->slider() >= 0 && i != l->slider()) l->slide(-1, false);
  if (fHand == Hand::Hold) { if (i == fSlot) return; endHand(); }
  pointAt(i);
  if (fFeel.by == By::Through && hold && fState == State::Held && i >= 0 && l->drawn() && l->board().kinds[(size_t)i] == Kind::Do && l->board().L.past(i, p)) act(i, p, fMods & kPrimary);
}

void System::timeUp() {
  if (*fWatch) (*fWatch)->look();
  if (fState == State::Closed || !alive()) return;
  const double t = clock() + kEarly;
  if (fState == State::Wait) {
    if (t < fT + kStill) return;
    fState = State::Held;
    draw(fIndex);
    return;
  }
  if (fState == State::Held && !*fCell) {
    if (t < fT + fNow.delay) return;
    draw(fIndex);
    move(fP, true);
  }
  Layer* l = *fCell;
  if (!l || fDwell < 0 || t < fDwell || l->hover() < 0 || fHand != Hand::None || l->list()) return;
  fDwell = -1;
  const int i = l->hover();
  const Kind k = l->board().kinds[(size_t)i];
  if (k == Kind::More) openList(i, fP);
  if (fState != State::Held) return;
  if (k == Kind::Slide) {
    fHand = Hand::Slide;
    fSlot = i;
    fFrom = fP;
    fAct.slideStart(slotAt(i));
    l->slide(i, true);
  }
  if (k == Kind::Held) {
    fHand = Hand::Hold;
    fSlot = i;
    fAct.held(slotAt(i), true);
    l->renew();
  }
}

// a slot was chosen: by a release, a flick or a click
void System::act(int slot, SkPoint p, bool other) {
  if (slot < 0) { close(-1, p); return; }
  const Slot s = slotAt(slot);
  const std::string id = fNow.id;
  switch (fAct.atOnce(s) ? Kind::Do : fAct.kind(s)) {
    case Kind::None:
      close(-1, p);
      if (onEmpty) onEmpty(id, slot, p);
      else { drop(); edit(id, fAt, slot); }  // to be filled right there
      return;
    case Kind::More:
    case Kind::Slide:
      fState = State::Open;
      if (std::exchange(fByKey, false)) fSpent = fKey;
      if (!draw(fIndex)) { close(-1, p); return; }
      if (fAct.kind(s) == Kind::More) { if (!fAct.face(s).dim) openList(slot, p); }
      else (*fCell)->slide(slot, true);  // it waits for the press that pulls it
      return;
    case Kind::Other: {
      const std::string to = s.id.substr(s.id.find(':') + 1);
      const SkPoint at = fAt;
      close(-1, p, false);
      if (to != id && show(to, at)) fP = p; else W.pointerShape();
      return;
    }
    case Kind::Held:
    case Kind::Do:
      if (fAct.face(s).dim) { close(-1, p); return; }
      close(slot, p);
      fAct.run(s, other);
      if (Layer* l = *fCell; l && isSteps(s.id) && W.hasLayer(l)) l->ran(fAct.ran(), fAct.failed());
      return;
  }
}

void System::letGo(SkPoint p) {
  move(p, true);
  if (fState != State::Held) return;
  const bool byKey = std::exchange(fByKey, false);
  if (byKey) fSpent = {};
  Layer* l = *fCell;
  const float far_ = SkPoint::Distance(p, fAt);
  auto stay = [&] {
    fState = State::Open;
    if (!draw(fIndex)) close(-1, p); else stays();
  };
  // let go in the middle. Where nothing stays open: without a move the tool before this one, after one the way out
  auto middle = [&] {
    if (fFeel.by != By::LetGo) stay();
    else if (fOut || !lastTool(p)) close(-1, p);
  };
  if (fFeel.by == By::Click && fHand == Hand::None && !fUsed) {  // the button only brings it
    if (l && l->list()) fState = State::Open; else stay();
    return;
  }
  const bool tap = clock() < fT + style().twitch && far_ <= style().place.flick;  // a hand that jerks while it taps picks nothing
  // a tap of a key that is also a command's (Q quantizes) is that command: holding it is what brings the picker
  if (tap && byKey && fHand == Hand::None && fApp.keyUsed(fKey.key, fMods)) { close(-1, p); pressAsUsual(fKey.key, fKey.pos); return; }
  if (tap) fOut = false;
  if (tap && fHand == Hand::None) { middle(); return; }
  if (!l || !l->drawn()) {  // nobody has seen it yet: only a clear move counts
    if (far_ <= style().place.flick) { middle(); return; }
    int i;
    if (l) i = l->board().L.flick(p);
    else i = Board(fNow, fAct, W.theme(), W.text(), fAt, W.size()).L.flick(p);
    act(i, p, fMods & kPrimary);
    return;
  }
  if (fHand == Hand::Slide || fHand == Hand::Hold) { close(fSlot, p); return; }
  if (fHand == Hand::Rows || fUsed) { close(-1, p); return; }  // the left button has done it already
  if (const ListBox* b = l->list()) {
    const int row = b->at(p), slot = b->slot;
    if (row == ListBox::kNone && !b->r.contains(p.x(), p.y()) && fAct.atOnce(slotAt(slot)) && l->board().L.hit(p, true) == slot) { act(slot, p, fMods & kPrimary); return; }
    if (row == ListBox::kNone) { fState = State::Open; return; }  // beside the rows: it stays for a click
    const std::string id = row >= 0 ? b->list.rows[(size_t)row].id : "";
    const Slot s = slotAt(slot);
    close(slot, p);
    if (row == ListBox::kClear) fAct.clear(s); else fAct.pick(s, id, fMods & kPrimary);
    return;
  }
  if (l->board().L.still(p)) { middle(); return; }
  act(l->hover(), p, fMods & kPrimary);
}

// beside all of it: the picker, its list, its slider
bool System::away(SkPoint p) const {
  const Layer* l = *fCell;
  if (!l) return true;
  if (l->onSlider(p) || (l->list() && l->list()->holds(p))) return false;
  return !l->board().L.bounds().makeOutset(style().place.click, style().place.click).contains(p.x(), p.y());
}

// the left button, while it is open or beside the button that holds it
void System::press(SkPoint p, bool other) {
  move(p, false);
  Layer* l = *fCell;
  if (!l) return;
  if (const ListBox* b = l->list()) {
    const int row = b->at(p);
    const Slot s = slotAt(b->slot);
    if (row == ListBox::kClear) { fAct.clear(s); l->renewList(fAct.list(s)); return; }
    if (row < 0 && !b->r.contains(p.x(), p.y()) && fAct.atOnce(s) && l->board().L.hit(p, false) == b->slot) { act(b->slot, p, other); return; }
    if (row < 0) return;
    const std::string id = b->list.rows[(size_t)row].id;
    if (b->list.toggles) {  // a switch: the list stays, so that several can be set, one by one or in one slide
      fHand = Hand::Rows;
      fUsed = true;
      fAct.press(s, id, other);
      l->renewList(fAct.list(s));
      return;
    }
    close(b->slot, p);
    fAct.pick(s, id, other);
    return;
  }
  const int i = l->onSlider(p) ? l->slider() : l->board().L.hit(p, false);
  const Kind k = i < 0 ? Kind::None : l->board().kinds[(size_t)i];
  if (i >= 0 && !l->board().faces[(size_t)i].dim && (k == Kind::Slide || k == Kind::Held)) {
    pointAt(i);
    fDwell = -1;
    fSlot = i;
    fFrom = p;
    fHand = k == Kind::Slide ? Hand::Slide : Hand::Hold;
    if (k == Kind::Slide) { fAct.slideStart(slotAt(i)); l->slide(i, true); }
    else { fAct.held(slotAt(i), true); l->renew(); }
    return;
  }
  if (i < 0 && SkPoint::Distance(p, l->board().L.mid) <= l->board().L.dead && lastTool(p)) return;
  act(i, p, other);
}

void System::pressEnd() {
  if (fHand == Hand::Rows) { endHand(); return; }
  if (fHand == Hand::Slide || fHand == Hand::Hold) close(fSlot, fP);
}

// ============================================================================================ what comes in

bool System::pointer(const PointerEvent& e) {
  if (e.kind == PointerEvent::Up) glance();
  const SkPoint p{e.x / W.zoom(), e.y / W.zoom()};
  if (e.kind != PointerEvent::Leave) fMods = e.mods;
  if (fState != State::Closed) alive();
  const uint32_t b = bit(e.button);
  const int mine = fByKey || fState == State::Closed ? -1 : fNow.on.button;
  if (e.kind == PointerEvent::Up && (fEat & b)) {
    fEat &= ~b;
    if (fState == State::Wait && e.button == mine) {  // a tap: it stays open
      fState = State::Open;
      if (!draw(fIndex)) close(-1, p); else stays();
    } else if (fState == State::Held && e.button == mine) letGo(p);
    else if (fState != State::Closed && (e.button == 0 || e.button == mine)) { fP = p; pressEnd(); }  // its own button pulls and slides too, once it is open
    return true;
  }
  if (e.kind == PointerEvent::Down) {
    if (fState == State::Wait || fState == State::Held) {
      // the same button once more, or the platform says that it is not down: its release never came
      if (mine >= 0 && (e.button == mine || (e.held >= 0 && bit(mine) && !((uint32_t)e.held & bit(mine))))) { fEat &= ~bit(mine); cancel(); }
    }
    if (fState == State::Closed) {
      fEat &= ~b;
      const int i = forPress(e.mods, e.button, placeAt(p));
      if (i < 0 || !may(p, false, e.button)) return false;
      begin(i, p);
      fByKey = false;
      fEat |= b;
      fDown = e;
      const bool plain = fNow.on == ui::MouseTrigger{0, 2};
      if (plain && fApp.frame().prefs.text(kWheel) == "move") {
        fState = State::Wait;
        fApp.host().callLater(kStill);
        return true;
      }
      fState = State::Held;
      if (fNow.delay <= 0) draw(i); else fApp.host().callLater(fNow.delay);
      return true;
    }
    if (fState == State::Wait) {  // another button beside it: neither
      cancel();
      fEat |= b;
      return true;
    }
    fEat |= b;
    if (e.button == 0) { if (*fCell) press(p, e.mods & kPrimary); return true; }
    if (fState == State::Open && e.button == mine && !(*fCell && (*fCell)->board().L.still(p))) {
      if (away(p)) {  // once more, somewhere else: it is there now
        close(-1, p, false);
        const int again = forPress(e.mods, e.button, placeAt(p));
        if (again < 0 || !may(p, false, e.button)) return true;
        begin(again, p);
        fByKey = false;
        fDown = e;
        fState = State::Held;
        if (fNow.delay <= 0) draw(again); else fApp.host().callLater(fNow.delay);
        return true;
      }
      press(p, e.mods & kPrimary);
      return true;
    }
    if (fState == State::Open && e.button == mine && lastTool(p)) return true;
    close(-1, p);  // the right button, the picker's own once more in the middle, any other
    return true;
  }
  if (fState == State::Closed) return false;
  if (e.kind == PointerEvent::Leave) {
    if (fState == State::Open && *fCell && fHand == Hand::None) { pointAt(-1); (*fCell)->pointRow(ListBox::kNone); (*fCell)->edgeRun(0); }
    return true;
  }
  if (e.kind != PointerEvent::Move) return false;  // a release of a press from before
  if (fState == State::Wait) {
    if (SkPoint::Distance(p, fAt) <= kSteady) { fP = p; timeUp(); return true; }
    // moved at once: it was a drag of the view. The press goes in where it was, and all that follows goes past the picker
    fState = State::Closed;
    fEat &= ~bit(fNow.on.button);
    W.pointer(fDown);
    return false;
  }
  move(p, fState == State::Held);
  timeUp();
  return true;
}

bool System::scroll(const ScrollEvent& e) {
  if (fState == State::Closed || !alive()) return false;
  if (*fCell && (*fCell)->wheel(e.dy)) { const SkPoint p{e.x / W.zoom(), e.y / W.zoom()}; if (const ListBox* b = (*fCell)->list()) (*fCell)->pointRow(b->at(p)); return true; }
  if (fState == State::Open) { cancel(); return false; }
  return true;
}

void System::pressAsUsual(Key k, uint8_t pos) {
  fPassing = true;
  KeyEvent e{true, false, k, fMods, pos};
  fApp.key(e);
  e.down = false;
  fApp.key(e);
  fPassing = false;
}

bool System::key(const KeyEvent& e) {
  if (!e.down) glance();
  if (fPassing) return false;
  if (e.down) fAte = false;
  if (Layer* l = *fCell; l && fState == State::Closed && e.down) drop();  // its last motion: the key is for what is under it
  if (!e.down || e.repeat) {
    if (fByKey && fState != State::Closed && fKey.is(e)) {
      if (!e.down) { if (alive() && fState == State::Held) letGo(fP); else if (fState != State::Closed) fByKey = false; }
      else fAte = true;
      return true;
    }
    if (fSpent.is(e)) {
      if (!e.down) fSpent = {}; else fAte = true;
      return true;
    }
    // it went down in a menu or another program that is gone now: neither its picker nor its command
    return fAte = e.down && forKey(e, placeAt(W.pointerPos())) >= 0 && !W.keysElsewhere();
  }
  if (fSpent.is(e)) fSpent = {};  // down again: its release never came
  if (fState != State::Closed && alive()) {
    if (e.key == Key::Escape) { close(-1, fP); return true; }
    if (fState == State::Held && fByKey && fKey.is(e)) { cancel(); fSpent = {}; }  // the same: a fresh press
    else if (fState == State::Open && keyOf(fNow.on) != Key::Unknown && forKey(e, fPlace) == fIndex) {
      if (!(*fCell && (*fCell)->board().L.still(fP) && lastTool(fP))) close(-1, fP);
      fSpent = {e.key, e.pos};
      return fAte = true;
    } else { cancel(); return false; }  // another key: it is for the app
  }
  const int i = forKey(e, placeAt(W.pointerPos()));
  if (i < 0) return false;
  if (partsLive && fApp.arrangement()->livePlay().on() && e.key >= Key::Num0 && e.key <= Key::Num9 && !e.mods) return false;  // 1 to 9 play the parts
  SkPoint p = W.pointerPos();
  const SkSize z = W.size();
  if (p.x() < 0 || p.y() < 0 || p.x() > z.width() || p.y() > z.height()) p = {z.width() / 2, z.height() / 2};
  if (!may(p, true, 0)) return false;
  fMods = e.mods;
  begin(i, p);
  fByKey = true;
  fKey = {e.key, e.pos};
  fState = State::Held;
  if (fNow.delay <= 0) draw(i); else fApp.host().callLater(fNow.delay);
  return fAte = true;
}

// On a Mac the release of a letter may not arrive while Command is held, and never does when Command goes on to another program
void System::mods(uint32_t m) {
  const bool cmd = (m ^ fMods) & kCmd;
  fMods = m;
  if (cmd && fByKey && fState == State::Held) cancel();
}

}  // namespace fn::picker
