// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/edit.h"

#include <algorithm>
#include <cmath>

#include "arrange/draw_util.h"
#include "arrange/mouse_tools.h"
#include "frame/pick_list.h"
#include "include/core/SkPathBuilder.h"
#include "picker/picker.h"
#include "yoga/Yoga.h"

namespace fn::picker {
using ui::Ctx;
using ui::fillP;
using ui::textAt;
using ui::withAlpha;

namespace {
constexpr float kChipH = 24, kChipGap = 2, kHeadH = 20, kPad = 8, kTop = 32, kFoot = 34, kText = 11;
constexpr float kTileW = 60, kTileH = 52, kWordH = 22, kTab = 24;
constexpr float kPullAt = 4, kOut = 18;  // so far is a drag; so far from the picker a slot let go there is taken away
constexpr int kLeast = 1, kMost = 18;
constexpr size_t kUndo = 100;

struct Group { const char* name; std::vector<std::string> ids; };
const std::vector<Group>& groups() {
  static const std::vector<Group> v = [] {
    std::vector<Group> g(1);
    g[0].name = "Tools";
    for (const ui::ToolInfo& t : ui::arrangeTools()) if (t.tool != ui::ArrangeScreen::Tool::Menu) g[0].ids.push_back(std::string("tool:") + t.id);
    g[0].ids.push_back("smart:last");
    g.push_back({"Mix", {"smart:solo", "smart:mute", "smart:arm", "smart:track", "smart:color", "turn:vol", "turn:pan", "turn:master"}});
    g.push_back({"Song", {"smart:part", "smart:snap", "turn:tempo", "cmd:edit.undo", "cmd:edit.redo", "cmd:project.save"}});
    g.push_back({"Transport", {"cmd:transport.play", "cmd:transport.stop", "cmd:transport.record", "cmd:transport.loop", "cmd:transport.metronome", "cmd:transport.home"}});
    g.push_back({"View", {"cmd:view.mixer", "cmd:view.noteEditor", "cmd:view.devices", "cmd:view.browser", "cmd:view.zoomAll", "cmd:view.follow"}});
    return g;
  }();
  return v;
}
SkRRect box(const SkRect& r, float corner) { return SkRRect::MakeRectXY(r, corner, corner); }
SkPaint ring(SkColor col, float w) {
  SkPaint p = fillP(col);
  p.setStroke(true);
  p.setStrokeWidth(w);
  return p;
}
void plate(SkCanvas* c, const Ctx& x, const SkRect& r) {
  c->drawRRect(box(r, ui::cardCorner(4)), fillP(x.th.panel | 0xff000000));
  c->drawRRect(box(r.makeInset(0.5f, 0.5f), ui::cardCorner(4)), ring(x.th.tipEdge, 1));
}
void words(SkCanvas* c, const Ctx& x, const std::string& s, const SkRect& r, float size, SkColor col, bool bold = false) {
  textAt(c, x, s, std::round(r.centerX() - widthOf(x.text, s, size) / 2), r.centerY() + size * 0.36f, size, col, false, bold);
}
void sign(SkCanvas* c, const char* name, SkPoint at, SkColor col, float size = 14) { if (const ui::Glyph g = ui::glyphNamed(name)) ui::drawGlyph(c, g, at, col, size); }
void corner(SkCanvas* c, const SkRect& r, SkColor col) {
  const SkPoint v[3] = {{r.right() - 3, r.bottom() - 8}, {r.right() - 3, r.bottom() - 3}, {r.right() - 8, r.bottom() - 3}};
  c->drawPath(SkPath::Polygon({v, 3}, true), fillP(col));
}
void head(SkCanvas* c, float x, float y, float w, float h, SkColor col) {  // an arrow's head, its point at (x + w, y) or (x, y + h)
  const SkPoint side[3] = {{x, y - h / 2}, {x + w, y}, {x, y + h / 2}};
  c->drawPath(SkPath::Polygon({side, 3}, true), fillP(col));
}
void upDown(SkCanvas* c, float x, float y, SkColor col) {
  const SkPoint up[3] = {{x - 3, y - 3}, {x, y - 8}, {x + 3, y - 3}}, down[3] = {{x - 3, y + 3}, {x, y + 8}, {x + 3, y + 3}};
  c->drawPath(SkPath::Polygon({up, 3}, true), fillP(col));
  c->drawPath(SkPath::Polygon({down, 3}, true), fillP(col));
}

// the small drawings of the question: 24 high around p
void drawWay(SkCanvas* c, const std::string& how, bool list, SkPoint p, SkColor ink, SkColor grey, const std::vector<SkColor>& tracks, SkColor own) {
  const float x = p.x(), y = p.y();
  auto bar = [&](float l, float t, float w, float h, SkColor col) { c->drawRect(SkRect::MakeXYWH(x + l, y + t, w, h), fillP(col)); };
  auto track = [&](size_t i) { return tracks.empty() ? grey : tracks[i % tracks.size()]; };
  if (how.rfind("this:", 0) == 0) for (int i = 0; i < 3; ++i) bar(-11, -8.f + (float)i * 6, 22, 4, i == 1 ? own : withAlpha(grey, 0.6f));
  else if (how == "selected") {
    for (int i = 0; i < 3; ++i) bar(-6, -8.f + (float)i * 6, 18, 4, i == 1 ? ink : withAlpha(grey, 0.6f));
    head(c, x - 13, y, 4.5f, 8, ink);
  } else if (how == "choose" && !list) for (int i = 0; i < 3; ++i) { bar(-11, -8.f + (float)i * 6, 5, 4, track((size_t)i * 2)); bar(-4, -8.f + (float)i * 6, 15, 4, grey); }
  else if (how == "choose") for (int i = 0; i < 3; ++i) { bar(-10, -8.f + (float)i * 6, 3, 4, i ? grey : ink); bar(-5, -8.f + (float)i * 6, 15, 4, i ? grey : ink); }
  else if (how == "slide") { bar(-4, -10, 2, 20, grey); bar(-8, -3, 10, 5, ink); upDown(c, x + 9, y, ink); }
  else if (how == "reset") sign(c, "back", p, ink, 18);
  else if (how == "next") { bar(-12, -2, 7, 4, grey); bar(4, -2, 8, 4, ink); head(c, x - 2, y, 4, 8, ink); }
  else if (how == "held") {
    const SkPoint v[6] = {{x - 12, y + 6}, {x - 6, y + 6}, {x - 6, y - 5}, {x + 6, y - 5}, {x + 6, y + 6}, {x + 12, y + 6}};
    c->drawPath(SkPath::Polygon({v, 6}, false), ring(ink, 1.6f));
  } else { bar(-11, -5, 10, 10, withAlpha(grey, 0.6f)); bar(1, -5, 10, 10, own); }  // a switch: off, on
}
}  // namespace

Editor::Editor(System& sys, ui::Window& w, const std::string& id, int slot, SkPoint at, std::shared_ptr<Editor*> cell)
    : P(sys), A(sys.actions()), fCell(std::move(cell)), fAt(at), fRoom(w.size()) {
  ownSize = wholeWindow = true;
  movable = false;
  onTop = true;
  dimsUnder = false;
  outset = 0;
  stays = true;
  if (const Picker* p = P.sets().find(id)) fP = *p;
  fSel = slot >= 0 && slot < (int)fP.slots.size() ? slot : -1;
  fEnd.stiff = 990; fEnd.damp = 50;   // there after 0.2 s
  fSag.stiff = 440; fSag.damp = 29;   // it swings once
}
Editor::~Editor() { if (*fCell == this) *fCell = nullptr; }

void Editor::fitTo(SkSize s) {
  if (s == fFit) return;  // as Layer::fitTo
  fFit = s;
  width(s.width());
  height(s.height());
  fRoom = s;
  lay();
}

// ============================================================================================ where everything stands

void Editor::layTray(SkSize room, const SkRect& pic, int cols) {
  const TextKit& T = window()->text();
  fChips.clear();
  fHeads.clear();
  float wide = 76;
  std::vector<std::pair<std::string, std::vector<Chip>>> all;
  for (const Group& g : groups()) {
    std::vector<Chip> v;
    for (const std::string& id : g.ids) {
      if (id.rfind("cmd:", 0) == 0 && !A.ground().cmds->find(id.substr(4))) continue;
      Slot s{id, "", "", ""};
      v.push_back({s, A.face(s), A.kind(s), {}});
    }
    all.push_back({g.name, std::move(v)});
  }
  std::vector<Chip> more;
  for (const Picker& p : P.sets().all)
    if (p.id != fP.id && more.size() < 6) { Slot s{"picker:" + p.id, "", "", ""}; more.push_back({s, A.face(s), A.kind(s), {}}); }
  if (!more.empty()) all.push_back({"Pickers", std::move(more)});
  for (auto& [name, v] : all) for (Chip& c : v) { c.face.dim = false; wide = std::max(wide, std::ceil(widthOf(T, c.face.text, kText)) + 36); }
  wide = std::min(wide, 104.f);
  const float w = 2 * kPad + (float)cols * wide + (float)(cols - 1) * kChipGap;
  float h = kTop;
  for (auto& [name, v] : all) h += kHeadH + (float)(((int)v.size() + cols - 1) / cols) * (kChipH + kChipGap);
  h += 6 + kChipH + kFoot;
  // to the right of the picker, or to the left
  const float away = 74;  // the picker keeps room for the small buttons at its slots
  const float W = w * fZ, H = h * fZ;
  const bool right = pic.right() + away + W <= room.width() - 8 || pic.left() - away - W < 8;
  const float x = std::clamp(right ? pic.right() + away : pic.left() - away - W, 8.f, std::max(8.f, room.width() - 8 - W));
  fTray = SkRect::MakeXYWH(std::round(x), std::round(std::clamp(pic.centerY() - H / 2, 8.f, std::max(8.f, room.height() - 8 - H))), w, h);
  float y = fTray.top() + kTop;
  for (auto& [name, v] : all) {
    fHeads.push_back({name, {fTray.left() + kPad + 1, y + 14}});
    y += kHeadH;
    for (size_t i = 0; i < v.size(); ++i) {
      Chip c = std::move(v[i]);
      c.r = SkRect::MakeXYWH(fTray.left() + kPad + (float)((int)i % cols) * (wide + kChipGap), y + (float)((int)i / cols) * (kChipH + kChipGap), wide, kChipH);
      fChips.push_back(std::move(c));
    }
    y += (float)(((int)v.size() + cols - 1) / cols) * (kChipH + kChipGap);
  }
}

SkRect Editor::shrunk(const SkRect& r) const {
  const float x = fTray.left(), y = fTray.top();
  return SkRect::MakeLTRB(x + (r.left() - x) * fZ, y + (r.top() - y) * fZ, x + (r.right() - x) * fZ, y + (r.bottom() - y) * fZ);
}

void Editor::lay() {
  ui::Window* w = window();
  if (!w || fRoom.isEmpty()) return;
  const TextKit& T = w->text();
  SkPoint at{std::clamp(fAt.x(), 0.f, fRoom.width()), std::clamp(fAt.y(), 0.f, fRoom.height())};  // the window can be smaller now
  for (int turn = 0; turn < 2; ++turn) {
    fB = Board(fP, A, w->theme(), T, at, fRoom, P.sets().feel);
    const SkRect pic = fB.L.bounds();
    bool fits = false;  // more columns, then smaller: at 200 % the window has half the points, and the tray is still easy to read
    for (fZ = 1; !fits; fZ -= fits ? 0 : 0.1f)
      for (int cols = 2; cols <= 5 && !fits; ++cols) {
        layTray(fRoom, pic, cols);
        fits = fZ < 0.45f || (fTray.height() * fZ <= fRoom.height() - 16 && fTray.width() * fZ <= std::max(120.f, fRoom.width() - pic.width() - 48));
      }
    if (turn || !SkRect::Intersects(shrunk(fTray), pic.makeOutset(20, 20))) break;
    at.fX = std::max(pic.width() / 2 + 12, fTray.left() - 60 - pic.width() / 2);  // no room at either side: the picker makes some
  }
  fBtns.clear();
  fTiles.clear();
  fWays.clear();
  const SkRect t = fTray;
  auto put = [&](const char* id, const char* text, const char* glyph, SkRect r, bool on = true, bool strong = false) { fBtns.push_back({id, text, glyph, r, on, strong}); };
  float x = t.right() - 6 - 22;
  put("page", "", "sliders", SkRect::MakeXYWH(x, t.top() + 6, 22, 22));
  put("redo", "", "redo", SkRect::MakeXYWH(x -= 24, t.top() + 6, 22, 22), !fNext.empty());
  put("undo", "", "back", SkRect::MakeXYWH(x -= 24, t.top() + 6, 22, 22), !fWas.empty());
  const float foot = t.bottom() - kFoot;
  put("any", "Any command…", "find", SkRect::MakeLTRB(t.left() + kPad, foot - kChipH, t.right() - kPad, foot));
  put("less", "", "", SkRect::MakeXYWH(t.left() + kPad, foot + 6, 22, 22), (int)fP.slots.size() > kLeast);
  fCount = SkRect::MakeXYWH(t.left() + kPad + 22, foot + 6, 50, 22);
  put("more", "", "", SkRect::MakeXYWH(fCount.right(), foot + 6, 22, 22), (int)fP.slots.size() < kMost);
  put("done", "Done", "", SkRect::MakeXYWH(t.right() - kPad - 58, foot + 6, 58, 22), true, true);
  for (Btn& b : fBtns) b.r = shrunk(b.r);
  for (Chip& k : fChips) k.r = shrunk(k.r);
  fTray = shrunk(fTray);  // from here on as it stands in the window; heads and the count are drawn only
  if (fSel >= (int)fP.slots.size()) fSel = -1;
  if (fAsk >= (int)fP.slots.size()) fAsk = -1;
  if (fAsk >= 0) {
    fWays = A.hows(fP.slots[(size_t)fAsk].id, fAsk < (int)fTracks.size() ? fTracks[(size_t)fAsk] : "");
    if (const std::string& h = fP.slots[(size_t)fAsk].how; h.rfind("this:", 0) == 0 && std::none_of(fWays.begin(), fWays.end(), [&](const How& q) { return q.id == h; })) fWays.push_back({h, "This track", "target"});
    float wide = kTileW;
    for (const How& q : fWays) wide = std::max(wide, std::ceil(widthOf(T, q.name, 9.5f)) + 8);
    const float n = (float)fWays.size();
    if (P.sets().feel.asks == Asks::Words) {  // under each other, as a menu
      for (const How& q : fWays) wide = std::max(wide, std::ceil(widthOf(T, q.name, kText)) + 20);
      const SkRect r = fB.beside(fAsk, {wide + 8, n * kWordH + 8}, 7, fTray);
      for (size_t i = 0; i < fWays.size(); ++i) fTiles.push_back({fWays[i].id, fWays[i].name, SkRect::MakeXYWH(r.left() + 4, r.top() + 4 + (float)i * kWordH, wide, kWordH)});
    } else {
      const SkRect r = fB.beside(fAsk, {n * wide + (n - 1) * 2 + 8, kTileH + 8}, 7, fTray);
      for (size_t i = 0; i < fWays.size(); ++i) fTiles.push_back({fWays[i].id, fWays[i].name, SkRect::MakeXYWH(r.left() + 4 + (float)i * (wide + 2), r.top() + 4, wide, kTileH)});
    }
  } else if (fSel >= 0) {  // Map, how it works, empty
    const bool full = !fP.slots[(size_t)fSel].empty();
    const std::string way = wayName(fSel);
    const float map = 58, mode = way.empty() ? 0 : std::ceil(widthOf(T, way, kText)) + 28, gone = full ? kTab : 0;
    const SkRect r = fB.beside(fSel, {map + (mode > 0 ? mode + 2 : 0) + (gone > 0 ? gone + 2 : 0), kTab}, 7, fTray);
    float l = r.left();
    put("map", "Map", "plug", SkRect::MakeXYWH(l, r.top(), map, kTab), true, true);
    l += map + 2;
    if (mode > 0) { fBtns.push_back({"mode", way, "", SkRect::MakeXYWH(l, r.top(), mode, kTab)}); l += mode + 2; }
    if (gone > 0) put("clear", "", "cross", SkRect::MakeXYWH(l, r.top(), gone, kTab));
  }
  fHot = {};
  invalidate();
}

std::string Editor::wayName(int slot) const {
  const Slot& s = fP.slots[(size_t)slot];
  if (s.how.rfind("this:", 0) == 0) return "This track";
  const std::vector<How> v = A.hows(s.id, slot < (int)fTracks.size() ? fTracks[(size_t)slot] : "");
  if (v.size() < 2) return {};
  for (const How& h : v) if (h.id == s.how) return h.name;
  return v[0].name;
}

SkRect Editor::chipRect(const std::string& id) const { for (const Chip& c : fChips) if (c.s.id == id) return c.r; return SkRect::MakeEmpty(); }
SkRect Editor::buttonRect(const std::string& id) const { for (const Btn& b : fBtns) if (b.id == id) return b.r; return SkRect::MakeEmpty(); }

int Editor::slotAt(SkPoint p) const {
  const Layout& L = fB.L;
  const int i = L.hit(p, false);
  if (i < 0) return -1;
  if (!L.wedges) return L.area(i).makeOutset(2, 2).contains(p.x(), p.y()) ? i : -1;
  const Spot& s = L.spots[(size_t)i];
  const float d = SkPoint::Distance(p, L.mid);
  return d >= s.r0 - 2 && d <= s.r1 + 2 ? i : -1;
}
Editor::Hit Editor::at(SkPoint p) const {
  for (size_t i = 0; i < fTiles.size(); ++i) if (fTiles[i].r.contains(p.x(), p.y())) return {What::Tile, (int)i};
  for (size_t i = fBtns.size(); i-- > 0;) if (fBtns[i].r.contains(p.x(), p.y())) return fBtns[i].on ? Hit{What::Btn, (int)i} : Hit{};
  for (size_t i = 0; i < fChips.size(); ++i) if (fChips[i].r.makeOutset(1, 1).contains(p.x(), p.y())) return {What::Chip, (int)i};
  if (fTray.contains(p.x(), p.y())) return {};
  if (const int i = slotAt(p); i >= 0) return {What::Slot, i};
  return {};
}
SkRect Editor::rectOf(Hit h) const {
  if (h.i < 0) return SkRect::MakeEmpty();
  const size_t i = (size_t)h.i;
  if (h.what == What::Slot && i < fB.L.spots.size()) { SkRect r = fB.area(h.i); r.join(fB.tagRect(h.i).makeOutset(2, 2)); return r; }
  if (h.what == What::Chip && i < fChips.size()) return fChips[i].r;
  if (h.what == What::Btn && i < fBtns.size()) return fBtns[i].r;
  if (h.what == What::Tile && i < fTiles.size()) return fTiles[i].r;
  return SkRect::MakeEmpty();
}
bool Editor::outside(SkPoint p) const { return !fB.L.bounds().makeOutset(kOut, kOut).contains(p.x(), p.y()); }

// ============================================================================================ what changes

void Editor::take(Picker p) {
  fP = std::move(p);
  Sets s = P.sets();
  for (Picker& k : s.all) if (k.id == fP.id) k = fP;
  fMine = true;
  P.set(std::move(s));
  fMine = false;
  lay();
}
void Editor::change(const std::function<void(Picker&)>& f) {
  Picker p = fP;
  f(p);
  if (p == fP) { lay(); return; }
  fWas.push_back(fP);
  if (fWas.size() > kUndo) fWas.erase(fWas.begin());
  fNext.clear();
  take(std::move(p));
}
bool Editor::undo() {
  if (fWas.empty()) return false;
  letGo();  // what the hand holds may not be there afterwards
  fNext.push_back(fP);
  Picker p = std::move(fWas.back());
  fWas.pop_back();
  fAsk = -1;
  fTracks.clear();
  take(std::move(p));
  return true;
}
bool Editor::redo() {
  if (fNext.empty()) return false;
  letGo();
  fWas.push_back(fP);
  Picker p = std::move(fNext.back());
  fNext.pop_back();
  fAsk = -1;
  fTracks.clear();
  take(std::move(p));
  return true;
}
void Editor::renewed() {
  if (fMine || fGone) return;
  const Picker* p = P.sets().find(fP.id);
  if (!p) { done(); return; }
  if (*p == fP) return;
  letGo();
  fP = *p;
  fWas.clear();
  fNext.clear();
  fTracks.clear();
  fAsk = -1;
  lay();
}

void Editor::put(int slot, const Slot& s) {
  if (slot < 0 || slot >= (int)fP.slots.size()) return;
  if (slot < (int)fTracks.size()) fTracks[(size_t)slot].clear();
  change([&](Picker& p) { p.slots[(size_t)slot] = s; });
}
void Editor::count(int n) {
  n = std::clamp(n, kLeast, std::max(kMost, (int)fP.slots.size()));  // a file may hold more than + makes
  letGo();
  change([&](Picker& p) { p.slots.resize((size_t)n); });
}
void Editor::give(const Slot& s) {
  int to = fSel;
  if (to < 0) for (int i = 0; i < (int)fP.slots.size() && to < 0; ++i) if (fP.slots[(size_t)i].empty()) to = i;
  if (to < 0) { say("Choose a slot first"); return; }
  put(to, s);
}
void Editor::ask(int slot) {
  fAsk = slot;
  lay();
  if (fWays.size() < 2) { fAsk = -1; lay(); }
}
void Editor::say(const std::string& s) {
  if (s == fSay) return;
  fSay = s;
  overlayMoved();
}

void Editor::anyCommand() {
  frame::Registry* R = A.ground().cmds;
  std::vector<frame::PickRow> v;
  for (const std::string& g : R->groups())
    for (const frame::CommandDef& c : R->all()) {
      if (c.group != g || !c.palette || c.id == "picker.edit") continue;
      frame::PickRow r;
      r.label = c.title;
      r.head = g;
      r.sub = c.keywords;  // found by these words, too; the rows are too low to show them
      r.checked = fSel >= 0 && fP.slots[(size_t)fSel].id == "cmd:" + c.id;
      r.run = [this, cell = fCell, id = c.id] { if (*cell == this) give({"cmd:" + id, "", "", ""}); };
      v.push_back(std::move(r));
    }
  const SkRect b = buttonRect("any");
  frame::openPickList(*window(), "Any command", "Search: export, zoom, duplicate", std::move(v), {b.left(), fTray.top()}, this);
}

void Editor::done() {
  if (std::exchange(fGone, true)) return;
  ui::Window* w = window();
  auto f = std::move(onDone);
  if (*fCell == this) *fCell = nullptr;
  if (w) w->closeLayer(this);
  if (f) f();
}

void Editor::button(const std::string& id, SkPoint p) {
  if (id == "done") done();
  else if (id == "undo") undo();
  else if (id == "redo") redo();
  else if (id == "less") count((int)fP.slots.size() - 1);
  else if (id == "more") count((int)fP.slots.size() + 1);
  else if (id == "any") anyCommand();
  else if (id == "mode") ask(fSel);
  else if (id == "clear") put(fSel, {});
  else if (id == "page") {
    frame::Registry* R = A.ground().cmds;
    done();
    R->run("picker.page");
  }
}

// ============================================================================================ the Map cable

void Editor::map(int slot, SkPoint p) {
  fMap = slot;
  fAsk = -1;
  fOn = {};
  fSay.clear();
  fHand = p;
  fEnd.at = 0; fEnd.speed = 0; fEnd.aim(1);
  fSag.at = 0; fSag.speed = 0;
  cursor = Cursor::Cross;
  window()->pointerShape();
  lay();
  aim(p);
  animate();
}
void Editor::aim(SkPoint p) {
  fHand = p;
  const bool own = slotAt(p) == fMap;
  fOn = own ? Control{} : controlAt(A.ground(), p, this);
  const SkPoint from = fB.L.spots[(size_t)fMap].c();
  if (fSag.aim(std::min(46.f, SkPoint::Distance(from, p) * 0.2f))) animate();
  if (ui::standing()) { fSag.end(); fEnd.end(); }
  overlayMoved();
}
void Editor::stopMap() {
  fMap = -1;
  fPull = false;
  fOn = {};
  cursor = Cursor::None;
  window()->pointerShape();
  lay();
  overlayMoved();
}
void Editor::mapped() {
  const int slot = fMap;
  const Control c = fOn;
  stopMap();
  std::string track;
  const Slot s = A.slotOf(c, track);
  fSel = slot;
  put(slot, s);
  fTracks.resize(fP.slots.size());
  fTracks[(size_t)slot] = track;
  if (P.sets().feel.asks != Asks::Nothing) ask(slot);
}

// ============================================================================================ the hand

void Editor::hot(Hit h) {
  if (h == fHot) return;
  for (const Hit& k : {fHot, h}) if (const SkRect r = rectOf(k); !r.isEmpty()) invalidate(r.makeOutset(3, 3));
  fHot = h;
}

void Editor::press(Hit h, SkPoint p) {
  fDown = h;
  fMoved = fSpent = false;
  fFrom = fHand = p;
  fOver = -1;
  say("");
  if (fAsk >= 0) {  // a tap on one of them, or it stays the first one
    const int slot = std::exchange(fAsk, -1);
    fDown = {};
    fSpent = true;
    if (h.what == What::Tile) {
      const std::string how = h.i == 0 ? "" : fTiles[(size_t)h.i].how;
      change([&](Picker& k) { k.slots[(size_t)slot].how = how; });
    } else lay();
    return;
  }
  if (h.what == What::Btn && fBtns[(size_t)h.i].id == "map") { fDown = {}; map(fSel, p); fPull = true; }
}

void Editor::drop(SkPoint p) {
  const Hit h = std::exchange(fDown, {});
  const bool moved = std::exchange(fMoved, false);
  const int over = std::exchange(fOver, -1);
  if (std::exchange(fSpent, false)) return;
  if (!moved) {
    if (h.what == What::Slot) { fSel = fSel == h.i ? -1 : h.i; lay(); }
    else if (h.what == What::Chip) give(fChips[(size_t)h.i].s);
    else if (h.what == What::Btn && at(p) == h) button(std::string(fBtns[(size_t)h.i].id), p);
    else if (h.what == What::None && fSel >= 0 && !fTray.contains(p.x(), p.y())) { fSel = -1; lay(); }
    return;
  }
  overlayMoved();
  if (h.what == What::Chip) {
    if (over >= 0) { fSel = over; put(over, fChips[(size_t)h.i].s); } else lay();
    return;
  }
  if (over >= 0 && over != h.i) {  // they change places
    fTracks.resize(fP.slots.size());
    std::swap(fTracks[(size_t)over], fTracks[(size_t)h.i]);
    fSel = over;
    change([&](Picker& k) { std::swap(k.slots[(size_t)over], k.slots[(size_t)h.i]); });
  } else if (over < 0 && outside(p)) { fSel = -1; put(h.i, {}); }
  else lay();
}

void Editor::letGo() {
  if (fMap >= 0) stopMap();
  if (fDown.what == What::None && !fMoved) return;
  fDown = {};
  fMoved = false;
  fOver = -1;
  lay();
  overlayMoved();
}

bool Editor::pointer(const PointerEvent& e, SkPoint p) {
  if (fGone) return true;
  if (e.kind == PointerEvent::Leave) { hot({}); return true; }
  if (fMap >= 0) {
    if (e.kind == PointerEvent::Move) { aim(p); return true; }
    if (e.kind == PointerEvent::Down) {
      aim(p);
      fSpent = true;
      if (e.button == 0 && fOn) mapped(); else stopMap();
      return true;
    }
    if (std::exchange(fPull, false) && SkPoint::Distance(p, fFrom) > 6) {  // pulled out of the button: let go on it
      aim(p);
      if (fOn) mapped(); else stopMap();
    }
    return true;
  }
  if (e.kind == PointerEvent::Down) {
    if (e.button == 0) press(at(p), p);
    else if (fAsk >= 0) { fAsk = -1; lay(); }
    return true;
  }
  if (e.kind == PointerEvent::Up) {
    if (e.button == 0) { drop(p); if (!fGone) hot(at(p)); }
    return true;
  }
  fHand = p;
  const bool pulls = (fDown.what == What::Slot && !fP.slots[(size_t)fDown.i].empty()) || fDown.what == What::Chip;
  if (!pulls) { if (fDown.what == What::None || fDown.what == What::Btn) hot(at(p)); return true; }
  if (!fMoved && SkPoint::Distance(p, fFrom) > kPullAt) { fMoved = true; hot({}); invalidate(); }
  if (!fMoved) return true;
  if (const int i = slotAt(p); i != fOver) {
    for (int k : {fOver, i}) if (k >= 0) invalidate(fB.area(k));
    fOver = i;
  }
  overlayMoved();
  return true;
}

bool Editor::scroll(const ScrollEvent& e, SkPoint p) {
  if (fMap < 0) return true;
  for (ui::View* v = window()->viewUnder(p, this); v; v = v->parent())  // what is under the cable still scrolls
    if ((!e.pinch || v->pinches()) && v->scroll(e, v->toLocal(p))) break;
  aim(p);
  return true;
}

bool Editor::key(const KeyEvent& e) {
  if (e.key == Key::Escape) {
    if (fMap >= 0) stopMap();
    else if (fMoved) letGo();
    else if (fAsk >= 0) { fAsk = -1; lay(); }
    else done();
    return true;
  }
  if (fMap >= 0) return false;  // the Mixer can be opened with its key while the cable hangs
  if (e.key == Key::Z && (e.mods & kPrimary)) { if (e.mods & kShift) redo(); else undo(); return true; }
  if (e.key == Key::Y && (e.mods & kPrimary)) { redo(); return true; }
  if (e.key == Key::Enter) { done(); return true; }
  if ((e.key == Key::Delete || e.key == Key::Backspace) && fSel >= 0) { put(fSel, {}); return true; }
  return !(e.mods & kPrimary);  // no letter does something to the song behind it
}

bool Editor::tick(double now) {
  if (fMap < 0) return false;
  if (ui::standing()) { fEnd.end(); fSag.end(); }
  const bool a = fEnd.step(now), b = fSag.step(now);
  overlayMoved();
  return a || b;
}

// ============================================================================================ drawing

void Editor::paint(SkCanvas* c, const Ctx& x) {
  useOverlay();
  if (fB.L.spots.empty()) return;
  const ui::Theme& th = x.th;
  Board::Pose pose;
  pose.hub = false;
  if (fMap >= 0) {  // the app is to be seen: only the slot with the cable is whole
    const SkRect b = fB.L.bounds().makeOutset(4, 4);
    pose.but = fMap;
    c->saveLayerAlphaf(&b, 0.4f);
    fB.paint(c, x, pose);
    c->restore();
    pose.but = -1;
    pose.only = pose.sel = fMap;
    fB.paint(c, x, pose);
    return;
  }
  c->drawRect(bounds(), fillP(ui::veilC(84)));
  pose.sel = fSel;
  pose.hover = fMoved ? fOver : fHot.what == What::Slot && fAsk < 0 ? fHot.i : -1;
  if (fMoved && fDown.what == What::Slot) {  // the place it came from
    const SkRect b = fB.L.bounds().makeOutset(4, 4);
    pose.only = fDown.i;
    c->saveLayerAlphaf(&b, 0.35f);
    fB.paint(c, x, pose);
    c->restore();
    pose.only = -1;
    pose.but = fDown.i;
  }
  fB.paint(c, x, pose);

  auto whole = [&](const SkRect& r) {  // the place it has while the tray is drawn at its full size
    const float l = fTray.left(), t = fTray.top();
    return SkRect::MakeLTRB(l + (r.left() - l) / fZ, t + (r.top() - t) / fZ, l + (r.right() - l) / fZ, t + (r.bottom() - t) / fZ);
  };
  c->save();
  c->translate(fTray.left(), fTray.top());
  c->scale(fZ, fZ);
  c->translate(-fTray.left(), -fTray.top());
  plate(c, x, whole(fTray));
  textAt(c, x, fitted(x.text, fP.name, 12, fTray.width() / fZ - 90), fTray.left() + kPad + 1, fTray.top() + 21, 12, th.ink, false, true);
  for (const Head& h : fHeads) textAt(c, x, h.text, h.at.x(), h.at.y(), 10.5f, th.lab);
  const float round = ui::ctlCorner(2);
  for (size_t i = 0; i < fChips.size(); ++i) {
    const Chip& k = fChips[i];
    const SkRect r = whole(k.r);
    const bool on = fHot == Hit{What::Chip, (int)i} || (fDown == Hit{What::Chip, (int)i} && fMoved);
    c->drawRRect(box(r, round), fillP(on ? th.accentFill : th.strip | 0xff000000));
    const SkColor ink = on ? th.onAccent : th.ink;
    if (k.face.icon) k.face.icon(c, SkRect::MakeXYWH(r.left() + 7, r.centerY() - 7, 14, 14), on ? th.onAccent : k.face.family == ui::Family::Plain ? th.ink : ui::familyColor(th, k.face.family));
    textAt(c, x, fitted(x.text, k.face.text, kText, r.width() - 34), r.left() + 26, r.centerY() + 4, kText, ink);
    if (k.kind == Kind::More || k.kind == Kind::Other) corner(c, r, on ? th.onAccent : th.mut);
  }
  words(c, x, std::to_string(fP.slots.size()) + (fP.slots.size() == 1 ? " slot" : " slots"), fCount, kText, th.ink);
  auto button = [&](size_t i, bool inTray) {
    Btn b = fBtns[i];
    if (fTray.contains(b.r) != inTray) return;
    if (inTray) b.r = whole(b.r);
    const bool on = fHot == Hit{What::Btn, (int)i}, bare = b.r.width() < 23 && b.id != "less" && b.id != "more" && b.id != "clear";
    const SkColor face = b.strong ? (on ? ui::mix(th.onAccent, th.accentFill, 0.14f) : th.accentFill) : on ? ui::mix(th.ink, th.strip | 0xff000000, 0.12f) : th.strip | 0xff000000;
    if (!inTray) c->drawRRect(box(b.r.makeOutset(1, 1), round + 1), fillP(th.btnEdge));
    if (!bare || on) c->drawRRect(box(b.r, round), fillP(face));
    const SkColor ink = !b.on ? th.dis : b.strong ? th.onAccent : th.ink;
    const float y = b.r.centerY();
    if (b.id == "less" || b.id == "more") {
      c->drawRect(SkRect::MakeXYWH(b.r.centerX() - 4.5f, y - 0.75f, 9, 1.5f), fillP(ink));
      if (b.id == "more") c->drawRect(SkRect::MakeXYWH(b.r.centerX() - 0.75f, y - 4.5f, 1.5f, 9), fillP(ink));
      return;
    }
    if (b.id == "mode") {
      textAt(c, x, b.text, b.r.left() + 9, y + 4, kText, ink);
      const SkPoint v[3] = {{b.r.right() - 14, y - 2}, {b.r.right() - 7, y - 2}, {b.r.right() - 10.5f, y + 2.5f}};
      c->drawPath(SkPath::Polygon({v, 3}, true), fillP(th.lab));
      return;
    }
    if (b.text.empty()) { sign(c, b.glyph.c_str(), {b.r.centerX(), y}, b.on ? th.lab : th.dis, b.id == "clear" ? 12.f : 14.f); return; }
    if (b.glyph.empty()) { words(c, x, b.text, b.r, kText, ink, b.strong); return; }
    sign(c, b.glyph.c_str(), {b.r.left() + 14, y}, ink, 14);
    textAt(c, x, b.text, b.r.left() + 26, y + 4, kText, ink, false, b.strong);
  };
  for (size_t i = 0; i < fBtns.size(); ++i) button(i, true);
  c->restore();
  for (size_t i = 0; i < fBtns.size(); ++i) button(i, false);

  if (fTiles.empty()) {
    if (fHot.what == What::Slot && fSel != fHot.i && !fMoved) fB.tag(c, x, fHot.i);
    return;
  }
  plate(c, x, SkRect::MakeLTRB(fTiles.front().r.left() - 4, fTiles.front().r.top() - 4, fTiles.back().r.right() + 4, fTiles.back().r.bottom() + 4));
  const Slot& s = fP.slots[(size_t)fAsk];
  std::vector<SkColor> tracks;
  SkColor own = th.accent;
  if (const song::Song* S = A.ground().arr->song()) for (const song::Track& t : S->tracks) {
    if (t.color) tracks.push_back(th.clipCol(t.color));
    for (const Tile& k : fTiles) if (k.how == "this:" + t.id) own = th.clipCol(t.color);
  }
  const bool list = s.id == "smart:part" || s.id == "smart:snap";
  for (size_t i = 0; i < fTiles.size(); ++i) {
    const Tile& k = fTiles[i];
    const bool on = fHot == Hit{What::Tile, (int)i}, mine = s.how == k.how || (s.how.empty() && i == 0);
    c->drawRRect(box(k.r, round), fillP(on ? th.accentFill : ui::mix(th.ink, th.strip | 0xff000000, mine ? 0.12f : 0.f)));
    const SkColor ink = on ? th.onAccent : th.ink;
    if (k.r.height() < kTileH) { textAt(c, x, k.name, k.r.left() + 10, k.r.centerY() + 4, kText, ink); continue; }
    drawWay(c, k.how, list, {std::round(k.r.centerX()), k.r.top() + 19}, ink, on ? withAlpha(th.onAccent, 0.7f) : th.mut, tracks, on && own == th.accent ? th.onAccent : own);
    words(c, x, k.name, SkRect::MakeXYWH(k.r.left(), k.r.bottom() - 17, k.r.width(), 14), 9.5f, ink);
  }
}

void Editor::paintOverlay(SkCanvas* c, const Ctx& x) {
  const ui::Theme& th = x.th;
  auto label = [&](const std::string& s, const std::string& more, SkPoint at, bool strong) {  // at: its middle, over what it is about
    const float w = std::ceil(widthOf(x.text, s, 11.5f)) + 14, w2 = more.empty() ? 0 : std::ceil(widthOf(x.text, more, 10.5f)) + 8;
    SkRect r = SkRect::MakeXYWH(std::round(at.x() - (w + w2) / 2), std::round(at.y() - 10), w + w2, 20);
    r.offset(std::max(0.f, 4 - r.left()) + std::min(0.f, fRoom.width() - 4 - r.right()), std::max(0.f, 4 - r.top()) + std::min(0.f, fRoom.height() - 4 - r.bottom()));
    c->drawRRect(box(r, ui::ctlCorner(2)), fillP(strong ? th.accentFill : th.tip | 0xff000000));
    if (!strong) c->drawRRect(box(r.makeInset(0.5f, 0.5f), ui::ctlCorner(2)), ring(th.tipEdge, 1));
    textAt(c, x, s, r.left() + 7, r.centerY() + 4, 11.5f, strong ? th.onAccent : th.tipInk);
    if (w2 > 0) textAt(c, x, more, r.left() + w, r.centerY() + 4, 10.5f, withAlpha(strong ? th.onAccent : th.tipInk, 0.75f));
  };
  if (fMap >= 0 && fMap < (int)fB.L.spots.size()) {
    if (fOn) {
      const SkRect r = fOn.r.makeOutset(2, 2);
      c->drawRRect(box(r, ui::ctlCorner(3)), fillP(withAlpha(th.accent, 0.28f)));
      c->drawRRect(box(r, ui::ctlCorner(3)), ring(th.accent, 2));
    }
    const SkPoint a = fB.L.spots[(size_t)fMap].c(), to = fOn && fOn.r.width() < 60 ? SkPoint{fOn.r.centerX(), fOn.r.centerY()} : fHand;
    const float k = std::clamp(fEnd.at, 0.f, 1.1f), sag = fSag.at;
    const SkPoint b = a + (to - a) * k;
    SkPathBuilder path;
    path.moveTo(a);
    path.cubicTo({a.x() + (b.x() - a.x()) * 0.3f, a.y() + (b.y() - a.y()) * 0.3f + sag}, {a.x() + (b.x() - a.x()) * 0.7f, a.y() + (b.y() - a.y()) * 0.7f + sag}, b);
    const SkPath cable = path.detach();
    SkPaint p = ring(th.btnEdge, 5);
    p.setStrokeCap(SkPaint::kRound_Cap);
    c->drawPath(cable, p);
    p.setStrokeWidth(2.5f);
    p.setColor(th.accent);
    c->drawPath(cable, p);
    c->drawCircle(a, 4, fillP(th.accent));
    c->drawCircle(b, 5.5f, fillP(th.btnEdge));
    c->drawCircle(b, 3.5f, fillP(th.onAccent));
    if (fOn) {
      const bool loose = fOn.id.rfind("ui:", 0) == 0 || fOn.id.rfind("spot:", 0) == 0;
      const bool above = fOn.r.top() >= 30;
      label(fOn.name, loose ? "works while visible" : "", {fOn.r.centerX(), above ? fOn.r.top() - 15 : fOn.r.bottom() + 15}, true);
    } else label("Click a button, dial or fader", "Esc stops", {fHand.x(), fHand.y() + 26}, false);
    return;
  }
  if (fMoved) {
    const Face* f = fDown.what == What::Chip && fDown.i < (int)fChips.size() ? &fChips[(size_t)fDown.i].face : fDown.what == What::Slot && fDown.i < (int)fB.faces.size() ? &fB.faces[(size_t)fDown.i] : nullptr;
    if (!f) return;
    const bool gone = fDown.what == What::Slot && fOver < 0 && outside(fHand);
    const SkRect r = SkRect::MakeXYWH(std::round(fHand.x() - 20), std::round(fHand.y() - 20), 40, 40);
    c->drawRRect(box(r.makeOutset(1, 1), ui::ctlCorner(3)), fillP(th.btnEdge));
    c->drawRRect(box(r, ui::ctlCorner(3)), fillP(gone ? th.strip | 0xff000000 : th.accentFill));
    const SkColor ink = gone ? th.lab : th.onAccent;
    if (f->icon) f->icon(c, SkRect::MakeXYWH(r.centerX() - 9, r.centerY() - 9, 18, 18), ink);
    else words(c, x, fitted(x.text, f->text, 9.5f, 36), r, 9.5f, ink);
    if (gone) label("Remove", "", {r.centerX(), r.bottom() + 15}, false);
    return;
  }
  if (!fSay.empty()) label(fSay, "", {fB.L.mid.x(), fB.L.bounds().top() - 18}, false);
}

}  // namespace fn::picker
