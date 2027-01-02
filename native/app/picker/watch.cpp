// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "picker/watch.h"

#include <algorithm>
#include <cmath>

#include "arrange/draw_util.h"
#include "arrange/mouse_tools.h"
#include "picker/edit.h"
#include "picker/picker.h"

namespace fn::picker {
using ui::Ctx;
using ui::fillP;
using ui::textAt;
using Flag = ui::ArrangeScreen::Flag;

namespace {
constexpr float kHead = 30, kRow = 26;
constexpr int kSeen = 8;  // rows: the last ones
constexpr struct { Flag flag; int bit; const char* id; } kFlags[] = {{Flag::Mute, 1, "smart:mute"}, {Flag::Solo, 2, "smart:solo"}, {Flag::Arm, 4, "smart:arm"}};
}  // namespace

Watch::Watch(System& sys, ui::Window& w, std::string picker, int slot, SkPoint at, const SkRect& beside, std::shared_ptr<Watch*> cell)
    : P(sys), A(sys.actions()), fCell(std::move(cell)), fPicker(std::move(picker)), fSlot(slot), fAt(at), fBeside(beside), fRoom(w.size()) {
  ownSize = wholeWindow = true;
  movable = false;
  onTop = true;
  dimsUnder = false;
  outset = 0;
  stays = true;
  const Picker* p = P.sets().find(fPicker);
  fHad = p && fSlot < (int)p->slots.size() ? stepsOf(p->slots[(size_t)fSlot].id).size() : 0;
  fWas = seen();
}
Watch::~Watch() { if (*fCell == this) *fCell = nullptr; }

Watch::Now Watch::seen() const {
  Now n;
  const Ground g = A.ground();
  if (const song::Song* S = g.arr->song())
    for (int i = 0; i < (int)S->tracks.size(); ++i) {
      int f = 0;
      for (const auto& k : kFlags) f |= g.arr->flagOf(k.flag, i) ? k.bit : 0;
      n.flags[S->tracks[(size_t)i].id] = f;
    }
  n.tool = ui::toolInfo(g.arr->tool).id;
  n.knob = g.arr->lastKnob();
  n.at = n.knob.empty() ? -1 : g.model->param(n.knob).norm;
  return n;
}

void Watch::add(const Slot& s) {
  if (!s.empty() && (int)(fHad + fSteps.size()) < kMostSteps) fSteps.push_back(s);
}

void Watch::look() {
  if (fGone) return;
  const Now n = seen();
  const size_t had = fSteps.size();
  const auto before = fSteps;
  for (const auto& [id, f] : n.flags) {
    const auto was = fWas.flags.find(id);
    if (was == fWas.flags.end()) continue;  // a new track
    // a Solo takes the solo from another track: the one that is on now is what was pressed, or the one that went out if none is
    for (const auto& k : kFlags) {
      if (!((f ^ was->second) & k.bit)) continue;
      const bool other = !(f & k.bit) && std::any_of(n.flags.begin(), n.flags.end(), [&](const auto& q) { const auto w = fWas.flags.find(q.first); return w != fWas.flags.end() && (q.second & k.bit) && !(w->second & k.bit); });
      if (!other) add({k.id, "", "", "this:" + id});
    }
  }
  if (n.tool != fWas.tool) add({"tool:" + n.tool, "", "", ""});
  if (!n.knob.empty() && (n.knob != fWas.knob || std::fabs(n.at - fWas.at) > 1e-4)) {
    const Slot s = A.asStep({"knob:" + n.knob, "", "", ""});
    // the same dial again right away: its step goes along
    if (!fSteps.empty() && !s.empty() && fSteps.back().id == s.id) fSteps.back() = s;
    else add(s);
  }
  fWas = n;
  if (fSteps == before) return;
  if (fSteps.size() != had) lay(); else invalidate(fCard);
}

void Watch::command(const std::string& id) {
  const frame::CommandDef* c = A.ground().cmds->find(id);
  if (fGone || !c || id.rfind("picker.", 0) == 0) return;
  if (id == "edit.undo" || id == "edit.redo") {  // what was taken back is no step
    if (id == "edit.undo" && !fSteps.empty()) fSteps.pop_back();
    fWas = seen();
    lay();
    return;
  }
  const Now n = seen();
  if (n.tool != fWas.tool) { look(); return; }  // a tool's own command: the tool is the step
  fWas = n;
  if (!c->palette) return;
  add({"cmd:" + id, "", "", c->checked ? c->checked() ? "on" : "off" : ""});
  lay();
}

void Watch::stop() {
  if (std::exchange(fGone, true)) return;
  const auto cell = fCell;
  System& sys = P;
  const std::string id = fPicker;
  const int slot = fSlot;
  const SkPoint at = fAt;
  const std::vector<Slot> add = fSteps;
  *cell = nullptr;
  window()->closeLayer(this);  // it is gone from here on
  if (Editor* e = sys.edit(id, at, slot)) e->add(add);
}

void Watch::fitTo(SkSize s) {
  if (s == fFit) return;
  fFit = s;
  width(s.width());
  height(s.height());
  fRoom = s;
  lay();
}
void Watch::lay() {
  invalidate(fCard.makeOutset(3, 3));
  const float h = kHead + kRow * (float)std::clamp((int)fSteps.size(), 1, kSeen) + 6;
  fCard = SkRect::MakeXYWH(std::clamp(fBeside.left(), 8.f, std::max(8.f, fRoom.width() - 8 - fBeside.width())), std::clamp(fBeside.top(), 8.f, std::max(8.f, fRoom.height() - 8 - h)), fBeside.width(), h);
  invalidate(fCard.makeOutset(3, 3));
}
SkRect Watch::stopRect() const { return SkRect::MakeXYWH(fCard.right() - 6 - 52, fCard.top() + 4, 52, 22); }

bool Watch::pointer(const PointerEvent& e, SkPoint p) {
  const bool on = e.kind != PointerEvent::Leave && stopRect().contains(p.x(), p.y());
  if (on != fHot) { fHot = on; invalidate(stopRect().makeOutset(2, 2)); }
  if (e.kind == PointerEvent::Up && e.button == 0 && on) stop();
  return true;
}

void Watch::paint(SkCanvas* c, const Ctx& x) {
  const ui::Theme& th = x.th;
  const SkColor red = ui::familyColor(th, ui::Family::Danger);
  auto box = [](const SkRect& r, float k) { return SkRRect::MakeRectXY(r, k, k); };
  c->drawRRect(box(fCard.makeOutset(1, 1), ui::cardCorner(4)), fillP(th.tipEdge));
  c->drawRRect(box(fCard, ui::cardCorner(4)), fillP(th.panel | 0xff000000));
  c->drawCircle(fCard.left() + 14, fCard.top() + 15, 3.5f, fillP(red));
  textAt(c, x, "Watching", fCard.left() + 24, fCard.top() + 19, 12, th.ink, false, true);
  const SkRect s = stopRect();
  c->drawRRect(box(s, ui::ctlCorner(2)), fillP(fHot ? ui::mix(th.onAccent, th.accentFill, 0.14f) : th.accentFill));
  textAt(c, x, "Stop", std::round(s.centerX() - widthOf(x.text, "Stop", 11) / 2), s.centerY() + 4, 11, th.onAccent, false, true);
  c->drawRect(SkRect::MakeXYWH(fCard.left(), fCard.top() + kHead - 1, fCard.width(), 1), fillP(red));
  const int n = (int)fSteps.size(), from = std::max(0, n - kSeen);
  if (!n) textAt(c, x, "Do it once. Each thing becomes a step", fCard.left() + 10, fCard.top() + kHead + 18, 11, th.lab);
  for (int i = from; i < n; ++i) {
    const Slot& k = fSteps[(size_t)i];
    const Face f = A.face(k);
    const float y = fCard.top() + kHead + kRow * (float)(i - from) + kRow / 2, l = fCard.left() + 8;
    const std::string num = std::to_string((int)fHad + i + 1), way = A.stepWay(k);
    textAt(c, x, num, std::round(l + 8 - widthOf(x.text, num, 10.5f) / 2), y + 4, 10.5f, th.lab);
    const float lv = A.stepLevel(k);
    if (lv >= 0) dialPicture(lv)(c, SkRect::MakeXYWH(l + 20, y - 8, 16, 16), ui::kindColor(th, A.stepKind(k)));
    else if (f.icon) f.icon(c, SkRect::MakeXYWH(l + 21, y - 7, 14, 14), f.family == ui::Family::Plain ? th.ink : ui::familyColor(th, f.family));
    const std::string w = fitted(x.text, way, 11, 90);
    const float ww = w.empty() ? 0 : widthOf(x.text, w, 11) + 10;
    textAt(c, x, fitted(x.text, f.text, 11, fCard.right() - 8 - ww - l - 42), l + 42, y + 4, 11, th.ink);
    if (!w.empty()) textAt(c, x, w, fCard.right() - 8 - (ww - 10), y + 4, 11, lv >= 0 ? ui::kindColor(th, A.stepKind(k)) : th.lab);
  }
}

}  // namespace fn::picker
