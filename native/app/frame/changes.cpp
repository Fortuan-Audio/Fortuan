// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/changes.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <sstream>

#include "bench/heat.h"
#include "core/ui/flat.h"
#include "core/ui/materials.h"
#include "core/ui/resources.h"
#include "frame/settings_look.h"
#include "mixer/mixer_look.h"
#include "frame/updater.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "yoga/Yoga.h"

namespace fn::frame {
using namespace ui;

namespace {

// a line without a sign: its first sentence is the name, where that is short enough to be one
void nameOf(NoteLine& n) {
  const size_t end = n.text.find(". ");
  std::string first = n.text.substr(0, end);
  while (!first.empty() && first.back() == '.') first.pop_back();
  if (n.kind != NoteLine::Plain || first.size() <= 90) {
    n.title = first;
    if (end != std::string::npos) n.detail = n.text.substr(end + 2);
    return;
  }
  size_t k = std::string::npos;
  for (const char* stop : {": ", "; ", ", "}) if (const size_t p = first.rfind(stop, 90); p != std::string::npos && p > 24) { k = p; break; }
  if (k == std::string::npos) k = first.rfind(' ', 88);
  if (k == std::string::npos) k = first.size();
  n.title = first.substr(0, k) + (k < first.size() ? "…" : "");
  n.detail = n.text;
}

// "[new! Mixer] Volume from the button." -> kind, size, part of the app; false = the line has no sign
bool readSign(NoteLine& n) {
  if (n.text.empty() || n.text[0] != '[') return false;
  const size_t gap = n.text.find(' '), end = n.text.find(']');
  if (end == std::string::npos || gap == std::string::npos || gap > end) return false;
  std::string kind = n.text.substr(1, gap - 1);
  if (!kind.empty() && kind.back() == '!') { n.big = true; kind.pop_back(); }
  if (kind == "new") n.kind = NoteLine::New;
  else if (kind == "better") n.kind = NoteLine::Better;
  else if (kind == "fixed") n.kind = NoteLine::Fixed;
  else { n.big = false; return false; }
  n.area = n.text.substr(gap + 1, end - gap - 1);
  if (const size_t c = n.area.find(", "); c != std::string::npos) { n.system = n.area.substr(c + 2); n.area.resize(c); }
  if (n.area == "Fortuan OS") n.system = n.area;
  size_t k = end + 1;
  while (k < n.text.size() && n.text[k] == ' ') ++k;
  n.text = n.text.substr(k);
  return true;
}

// the parts of the app a line can name, and their pictures (frame/settings_pics.cpp). The same list is in
// tools/native-app/check_notes.py and docs/design/change-notes.md.
const std::map<std::string, const char*>& areaPictures() {
  static const std::map<std::string, const char*> m = {
      {"Tracks", "tracks.width"}, {"Clips", "arrange.edgeFades"}, {"Notes", "look.middleC"}, {"Automation", "automation.simplify"},
      {"Mixer", "mixer.faderPx"}, {"Instruments", "midi.mpe"}, {"Effects", "audio.tone"}, {"Browser", "browser.listen"},
      {"Map", "layout.map"}, {"Live", "live.zoom"}, {"Playing", "arrange.follow"}, {"Sound", "audio.fadeIn"},
      {"Controllers", "ctl.mappings"}, {"Plug-ins", "plugins.everyFormat"}, {"Files", "project.saveCopy"}, {"Export", "file.export"},
      {"Look", "look.follow"}, {"Mouse and keys", "look.gridCross"}, {"Help", "general.tourButton"}, {"Speed", "performance.hud"},
      {"Updates", "general.autoUpdate"}, {"Fortuan OS", "layout.mapSeveral"}};
  return m;
}

SkColor kindInk(const Theme& t, NoteLine::Kind k) {
  return k == NoteLine::New ? t.accent : k == NoteLine::Better ? t.ok : k == NoteLine::Fixed ? t.warn : t.mut;
}
const char* kindWord(NoteLine::Kind k) {
  return k == NoteLine::New ? "New" : k == NoteLine::Better ? "Better" : k == NoteLine::Fixed ? "Fixed" : "";
}

class AreaPicture : public View {
 public:
  explicit AreaPicture(const std::string& area) {
    if (auto it = areaPictures().find(area); it != areaPictures().end()) fKey = it->second;
    width(48).height(30).shrink(0);
  }
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override { if (*fKey) drawSettingPic(c, x, fKey, bounds(), true); }

 private:
  const char* fKey = "";
};

// a dot in the colour of its column (New, Better, Fixed); a small grey one for an old line
class KindMark : public View {
 public:
  explicit KindMark(NoteLine::Kind k) : fKind(k) { width(8).height(16).shrink(0); }
  bool hitSelf(SkPoint) const override { return false; }
  void paint(SkCanvas* c, const Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(kindInk(x.th, fKind));
    c->drawCircle(bounds().centerX(), bounds().centerY(), fKind == NoteLine::Plain ? 1.8f : 3.f, p);
  }

 private:
  NoteLine::Kind fKind;
};

// the name over a column (New, Better, Fixed); the scroller keeps it in view (SoftScroll::paintOver)
struct KindHead : View {
  std::string describe() const override { return "column head"; }
};

// a line that opens and closes what is under it; what is under it is made at its first opening
class FoldLine : public View {
 public:
  explicit FoldLine(std::function<void(View*)> fill) : fFill(std::move(fill)) {
    fHead = add<Head>(this);
    fBody = add<View>();
    fBody->setHidden(true);
  }
  View* head() const { return fHead; }
  bool open() const { return fOpen; }
  void turn() {
    if (!fFill) return;
    fOpen = !fOpen;
    if (fOpen && fBody->children().empty()) fFill(fBody);
    fBody->setHidden(!fOpen);
    relayout();
    invalidate();
  }

 private:
  class Head : public View {
   public:
    explicit Head(FoldLine* f) : fF(f) {
      row().gap(8).padding(3, 6);
      YGNodeStyleSetPadding(node(), YGEdgeRight, 22);
      if (f->fFill) cursor = Cursor::Point;
    }
    bool pointer(const PointerEvent& e, SkPoint p) override {
      if (!fF->fFill || e.button != 0) return false;
      if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) fF->turn();
      return e.kind == PointerEvent::Down || e.kind == PointerEvent::Up;
    }
    void paint(SkCanvas* c, const Ctx& x) override {
      if (!fF->fFill) return;
      SkPaint p;
      p.setAntiAlias(true);
      p.setColor(quietFace(x.th));
      if (hovered()) c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(4), ctlCorner(4)), p);
      const float X = bounds().right() - 11, Y = std::min(bounds().centerY(), 12.f);
      SkAutoCanvasRestore keep(c, true);
      if (fF->fOpen) c->rotate(180, X, Y);
      drawListArrow(c, {X, Y}, hovered() ? x.th.ink : x.th.dis);
    }

   private:
    FoldLine* fF;
  };
  friend class Head;
  std::function<void(View*)> fFill;
  View *fHead, *fBody;
  bool fOpen = false;
};

Label* wide(View* to, const std::string& t, int size, Label::Role role, int weight, int lines) {
  Label* l = to->add<Label>(t, size, role, weight);
  l->lines(lines).grow().shrink(1);
  l->width(0);
  return l;
}

// an old line without a sign: its sentences can be long, they open with a click
void addLine(View* to, const NoteLine& n) {
  std::function<void(View*)> more;
  if (!n.detail.empty())
    more = [detail = n.detail](View* b) {
      YGNodeStyleSetPadding(b->node(), YGEdgeLeft, 22);
      YGNodeStyleSetPadding(b->node(), YGEdgeRight, 22);
      YGNodeStyleSetPadding(b->node(), YGEdgeBottom, 5);
      b->add<Label>(detail, 2, Label::Mut)->lines(12);
    };
  View* h = to->add<FoldLine>(std::move(more))->head();
  h->add<KindMark>(n.kind);
  wide(h, n.title, 2, Label::Ink, 400, 2);
}

std::string firstSentence(const std::string& s) {
  const size_t end = s.find(". ");
  return end == std::string::npos ? s : s.substr(0, end + 1);
}
bool saysMore(const NoteLine& n) { return firstSentence(n.detail).size() < n.detail.size(); }

struct Words : View {  // the pointer belongs to the row
  bool hitSelf(SkPoint) const override { return false; }
};

// dot, name and sentence of a line in a column; the same in the column and in the box over it, so nothing moves
void fillName(View* to, const NoteLine& n, bool all) {
  to->row().gap(8).padding(3, 6);
  if (n.kind == NoteLine::Plain) to->add<KindMark>(n.kind);
  View* words = to->add<Words>();
  words->grow().shrink(1).gap(1);
  words->width(0);
  words->add<Label>(n.title, 2, Label::Ink, 500)->lines(3);
  if (!n.detail.empty()) words->add<Label>(all ? n.detail : firstSentence(n.detail), 2, Label::Lab)->lines(all ? 12 : 6);
}

// The box with all that is said about the line under the pointer. It lies over the lines below instead of pushing them away, so
// the list stands still while the pointer goes down it. One for the whole list; the pointer goes through it.
class NoteBox : public View {
 public:
  NoteBox() {
    YGNodeStyleSetPositionType(node(), YGPositionTypeAbsolute);
    setHidden(true);
  }
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return "note"; }
  void show(View* row, const NoteLine& n) {
    fRow = row;
    clearChildren();
    fillName(add<View>(), n, true);
    Label few(firstSentence(n.detail), 2, Label::Lab), all(n.detail, 2, Label::Lab);
    const float k = std::max(0.01f, parent()->winScale());
    const SkRect r = row->winRect(), base = parent()->winRect();
    const float w = r.width() / k, h = all.measure(w - 28, true, 1e6f, false).height() - few.measure(w - 28, true, 1e6f, false).height();
    float top = (r.top() - base.top()) / k;
    const View* room = parent();  // what it scrolls in: at its foot the box moves up as far as it must
    while (room && !room->clips) room = room->parent();
    if (room) top = std::min(top, std::max((room->winRect().top() - base.top()) / k, (room->winRect().bottom() - base.top()) / k - r.height() / k - h - 2));
    YGNodeStyleSetPosition(node(), YGEdgeLeft, (r.left() - base.left()) / k);
    YGNodeStyleSetPosition(node(), YGEdgeTop, top);
    width(w);
    setHidden(false);
    relayout();
  }
  void leave(const View* row) {
    if (fRow != row) return;
    fRow = nullptr;
    setHidden(true);
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    const SkRRect r = SkRRect::MakeRectXY(bounds(), ctlCorner(4), ctlCorner(4));
    p.setColor(SkColorSetA(x.th.panel2, 255));
    c->drawRRect(r, p);
    p.setColor(quietFace(x.th, true));
    c->drawRRect(r, p);
  }

 private:
  const View* fRow = nullptr;
};

class NoteRow : public View {
 public:
  NoteRow(const NoteLine* n, std::shared_ptr<std::vector<NoteLine>> keep, NoteBox* box) : fN(n), fKeep(std::move(keep)), fBox(box) { fillName(this, *n, false); }
  std::string describe() const override { return saysMore(*fN) ? "note row" : ""; }
  void hoverChanged() override {
    if (!saysMore(*fN)) return;
    if (hovered()) fBox->show(this, *fN);
    else fBox->leave(this);
  }

 private:
  const NoteLine* fN;
  std::shared_ptr<std::vector<NoteLine>> fKeep;  // the lines live as long as the rows
  NoteBox* fBox;
};

// what the hand does in a step, in one flat sign; the step's number stands at its corner
class StepSign : public View {
 public:
  StepSign(std::string sign, int number) : fSign(std::move(sign)), fNumber(std::to_string(number)) { width(52).height(34).shrink(0); }
  bool hitSelf(SkPoint) const override { return false; }
  std::string describe() const override { return "step " + fSign; }
  void paint(SkCanvas* c, const Ctx& x) override {
    const Theme& t = x.th;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(quietFace(t));
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(6), ctlCorner(6)), p);
    lookText(c, x, fNumber, 4, 11, t.fs1, t.mut, 12);
    const float X = bounds().centerX() + 3, Y = bounds().centerY();
    SkPaint ink = p, hit = p;
    ink.setStyle(SkPaint::kStroke_Style);
    ink.setStrokeWidth(1.8f);
    ink.setStrokeCap(SkPaint::kRound_Cap);
    ink.setStrokeJoin(SkPaint::kRound_Join);
    ink.setColor(t.ink);
    hit.setColor(t.accent);
    SkPaint mark = ink;
    mark.setColor(t.accent);
    auto line = [&](float a, float b, float d, float e, const SkPaint& q) { c->drawLine(X + a, Y + b, X + d, Y + e, q); };
    auto pointer = [&](float dx, float dy) {
      SkPathBuilder b;
      b.moveTo(X + dx, Y + dy).lineTo(X + dx, Y + dy + 15).lineTo(X + dx + 4, Y + dy + 11).lineTo(X + dx + 7, Y + dy + 17).lineTo(X + dx + 10, Y + dy + 15.5f)
          .lineTo(X + dx + 7, Y + dy + 10).lineTo(X + dx + 12, Y + dy + 10).close();
      SkPaint f = p;
      f.setColor(t.ink);
      c->drawPath(b.detach(), f);
    };
    if (fSign == "add") {
      line(-8, 0, 8, 0, mark);
      line(0, -8, 0, 8, mark);
    } else if (fSign == "click") {
      c->drawCircle(X - 4, Y - 5, 6, mark);
      pointer(-4, -5);
    } else if (fSign == "menu") {  // a mouse with its right button lit
      const SkRect m = SkRect::MakeXYWH(X - 8, Y - 12, 16, 24);
      SkAutoCanvasRestore keep(c, true);
      c->save();
      c->clipRect(SkRect::MakeLTRB(X, m.top(), m.right(), Y - 2));
      c->drawRRect(SkRRect::MakeRectXY(m, 8, 8), hit);
      c->restore();
      c->drawRRect(SkRRect::MakeRectXY(m, 8, 8), ink);
      line(-8, -2, 8, -2, ink);
      line(0, -12, 0, -2, ink);
    } else if (fSign == "drag") {
      line(-12, -7, 12, -7, mark);
      line(-12, -7, -8, -11, mark);
      line(-12, -7, -8, -3, mark);
      line(12, -7, 8, -11, mark);
      line(12, -7, 8, -3, mark);
      pointer(-3, -4);
    } else if (fSign == "play") {
      SkPathBuilder b;
      b.moveTo(X - 6, Y - 9).lineTo(X + 9, Y).lineTo(X - 6, Y + 9).close();
      c->drawPath(b.detach(), hit);
    } else if (fSign == "stop") {
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(X - 8, Y - 8, 16, 16), 2, 2), hit);
    } else if (fSign == "listen") {  // a speaker and two waves
      SkPathBuilder b;
      b.moveTo(X - 12, Y - 4).lineTo(X - 7, Y - 4).lineTo(X - 1, Y - 10).lineTo(X - 1, Y + 10).lineTo(X - 7, Y + 4).lineTo(X - 12, Y + 4).close();
      c->drawPath(b.detach(), ink);
      c->drawArc(SkRect::MakeXYWH(X - 3, Y - 5, 10, 10), -55, 110, false, mark);
      c->drawArc(SkRect::MakeXYWH(X - 7, Y - 10, 20, 20), -55, 110, false, mark);
    } else {  // "settings": three sliders
      for (int i = 0; i < 3; ++i) {
        line(-10, -8 + i * 8, 10, -8 + i * 8, ink);
        c->drawCircle(X + (i == 1 ? 4 : -4), Y - 8 + i * 8, 3, hit);
      }
    }
  }

 private:
  std::string fSign, fNumber;
};

// a big change that says how it works: the card takes the whole width, its steps side by side
void addGuide(View* card, const ChangeGuide& g) {
  View* steps = card->add<View>();
  steps->row().gap(8);
  int n = 0;
  for (auto& [sign, words] : g.steps) {
    View* s = steps->add<View>();
    s->grow().shrink(1).gap(5);
    s->width(0);
    s->add<StepSign>(sign, ++n);
    s->add<Label>(words, 2, Label::Ink)->lines(3);
  }
  if (g.show.empty()) return;
  View* foot = card->add<View>();
  foot->row();
  foot->add<View>()->grow();
  foot->add<Button>("Show me", [show = g.show] { if (changeRunner()) changeRunner()(show); });
}

// a big change: its picture, its name large, and the sentence about it
void addCard(View* to, const NoteLine& n) {
  View* card = to->add<Box>(Box::Panel, 7, true);  // a grey outline: the standard for a group
  card->grow().shrink(1).gap(7).padding(11, 12);
  card->width(0);
  View* top = card->add<View>();
  top->row().gap(12).alignItems(1);
  top->add<AreaPicture>(n.area);
  View* words = top->add<View>();
  words->grow().shrink(1).gap(2);
  words->width(0);
  View* kind = words->add<View>();
  kind->row().gap(6).alignItems(1);
  Label* k = kind->add<Label>(kindWord(n.kind), 1, Label::Custom, 600);
  k->colorFn = [kind = n.kind](const Theme& t) { return kindInk(t, kind); };
  kind->add<Label>(n.area, 1, Label::Mut)->oneLine();
  words->add<Label>(n.title, 3, Label::Ink, 600)->lines(3);
  if (!n.detail.empty()) card->add<Label>(n.detail, 2, Label::Lab)->lines(5);
  if (const ChangeGuide* g = guideFor(n.title)) addGuide(card, *g);
}

// a big change on the first page: picture, what kind, name and one sentence; a press opens how it works
class Highlight : public View {
 public:
  Highlight(const NoteLine& n, std::function<void()> press) : fPress(std::move(press)), fTitle(n.title) {
    if (fPress) cursor = Cursor::Point;
    row().gap(12).padding(8, 8);
    grow().shrink(1);
    width(0);
    add<AreaPicture>(n.area);
    View* words = add<Words>();
    words->grow().shrink(1).gap(3);
    words->width(0);
    View* kind = words->add<View>();
    kind->row().gap(6).alignItems(1);
    Label* k = kind->add<Label>(kindWord(n.kind), 1, Label::Custom, 600);
    k->colorFn = [kind = n.kind](const Theme& t) { return kindInk(t, kind); };
    kind->add<Label>(n.area, 1, Label::Mut)->oneLine();
    words->add<Label>(n.title, 3, Label::Ink, 600)->lines(2);
    if (!n.detail.empty()) words->add<Label>(firstSentence(n.detail), 2, Label::Lab)->lines(3);
  }
  std::string describe() const override { return "highlight " + fTitle; }
  void hoverChanged() override { invalidate(); }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (!fPress || e.button != 0) return false;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) {
      auto press = fPress;  // it takes this view away
      press();
      return true;
    }
    return e.kind == PointerEvent::Down;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    if (!fPress || !hovered()) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(quietFace(x.th));
    c->drawRRect(SkRRect::MakeRectXY(bounds(), ctlCorner(6), ctlCorner(6)), p);
  }

 private:
  std::function<void()> fPress;
  std::string fTitle;
};

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

// ---------------------------------------------------------------- the lines

std::vector<NoteLine> parseUpdateNotes(const std::string& text) {
  std::vector<NoteLine> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;
    const size_t i = (line[0] == 'v' || line[0] == 'V') ? 1 : 0;
    size_t j = i;
    while (j < line.size() && (std::isdigit((unsigned char)line[j]) || line[j] == '.')) ++j;
    if (j == i) continue;  // not a release line
    NoteLine n;
    n.version = line.substr(i, j - i);
    size_t k = j;
    if (k < line.size() && line[k] == ':') ++k;
    while (k < line.size() && line[k] == ' ') ++k;
    n.text = line.substr(k);
    readSign(n);
    nameOf(n);
    out.push_back(std::move(n));
  }
  std::stable_sort(out.begin(), out.end(), [](const NoteLine& a, const NoteLine& b) { return compareVersions(a.version, b.version) > 0; });
  return out;
}

std::vector<ChangeGuide> parseUpdateGuides(const std::string& text) {
  std::vector<ChangeGuide> out;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.rfind("== ", 0) == 0) { out.push_back({line.substr(3), "", {}}); continue; }
    const size_t at = line.find(": ");
    if (out.empty() || at == std::string::npos || line[0] == '#') continue;
    if (line.substr(0, at) == "show") out.back().show = line.substr(at + 2);
    else out.back().steps.push_back({line.substr(0, at), line.substr(at + 2)});
  }
  return out;
}

const ChangeGuide* guideFor(const std::string& title) {
  static const std::vector<ChangeGuide> all = [] {
    const res::Blob* b = res::find("notes/update-guides.txt");
    return b ? parseUpdateGuides(std::string((const char*)b->data, b->size)) : std::vector<ChangeGuide>();
  }();
  for (auto& g : all) if (g.title == title) return &g;
  return nullptr;
}

std::function<void(const std::string&)>& changeRunner() {
  static std::function<void(const std::string&)> f;
  return f;
}

std::string embeddedUpdateNotes() {
  const res::Blob* b = res::find("notes/update-notes.txt");
  return b ? std::string((const char*)b->data, b->size) : std::string();
}

std::vector<NoteLine> notesBetween(const std::vector<NoteLine>& all, const std::string& since, const std::string& upTo) {
  std::vector<NoteLine> r;
  for (auto& n : all)
    if ((since.empty() || compareVersions(n.version, since) > 0) && (upTo.empty() || compareVersions(n.version, upTo) <= 0)) r.push_back(n);
  return r;
}

bool forThisSystem(const NoteLine& n) {
  if (n.system.empty()) return true;
#if defined(_WIN32)
  return n.system == "Windows";
#elif defined(__APPLE__)
  return n.system == "Mac";
#else
  return n.system == "Linux" || (n.system == "Fortuan OS" && bench::fortuanOS());
#endif
}
std::vector<NoteLine> forThisSystem(const std::vector<NoteLine>& all) {
  std::vector<NoteLine> r;
  for (auto& n : all) if (forThisSystem(n)) r.push_back(n);
  return r;
}

ChangeOrder orderChanges(const std::vector<NoteLine>& lines) {
  ChangeOrder o;
  std::map<std::string, int> weight;  // of a part of the app: a new thing counts three times one that got better
  for (auto& n : lines)
    if (!n.big && n.kind != NoteLine::Plain) weight[n.area] += n.kind == NoteLine::New ? 3 : 1;
  weight["Fortuan OS"] = 0;  // the system few people run comes last
  for (auto& n : lines)
    (n.big ? o.big : n.kind == NoteLine::New ? o.added : n.kind == NoteLine::Better ? o.better : n.kind == NoteLine::Fixed ? o.fixed : o.plain).push_back(&n);
  for (auto* col : {&o.added, &o.better, &o.fixed})
    std::stable_sort(col->begin(), col->end(), [&](const NoteLine* a, const NoteLine* b) {
      const int p = weight[a->area], q = weight[b->area];
      return p != q ? p > q : a->area < b->area;
    });
  return o;
}

// ---------------------------------------------------------------- the list

void fillChanges(View* c, std::vector<NoteLine> given) {
  c->clearChildren();
  c->gap(8);
  if (given.empty()) { c->add<Label>("No notes for this version.", 2, Label::Mut); return; }
  const auto lines = std::make_shared<std::vector<NoteLine>>(std::move(given));
  const ChangeOrder o = orderChanges(*lines);
  View* pair = nullptr;  // two beside each other; a last one alone takes the whole width
  int beside = 0;
  for (const NoteLine* n : o.big) {
    if (guideFor(n->title)) {  // with its steps: a card of the whole width
      View* own = c->add<View>();
      own->row();
      addCard(own, *n);
      continue;
    }
    if (beside++ % 2 == 0) { pair = c->add<View>(); pair->row().gap(8); }
    addCard(pair, *n);
  }
  View* columns = nullptr;
  NoteBox* box = nullptr;
  std::vector<std::pair<View*, const std::vector<const NoteLine*>*>> lists;
  for (auto* col : {&o.added, &o.better, &o.fixed}) {
    if (col->empty()) continue;
    if (!columns) { columns = c->add<View>(); columns->row().gap(8); }
    View* b = columns->add<View>();
    b->grow().shrink(1).padding(4, 0);
    b->width(0);
    View* head = b->add<KindHead>();
    head->padding(0, 6);
    YGNodeStyleSetPadding(head->node(), YGEdgeBottom, 4);
    Label* l = head->add<Label>(kindWord((*col)[0]->kind), 2, Label::Custom, 600);
    l->colorFn = [kind = (*col)[0]->kind](const Theme& t) { return kindInk(t, kind); };
    lists.push_back({b, col});
  }
  for (auto* n : o.plain) addLine(c, *n);
  if (columns) box = c->add<NoteBox>();  // the last child: it lies over all lines
  for (auto& [b, col] : lists)
    for (auto* n : *col) b->add<NoteRow>(n, lines, box);
}

void addEarlier(View* c, const std::vector<NoteLine>& all, const std::string& before) {
  bool first = true;
  for (size_t i = 0; i < all.size();) {
    size_t k = i;
    while (k < all.size() && all[k].version == all[i].version) ++k;
    if (compareVersions(all[i].version, before) < 0) {
      if (std::exchange(first, false)) c->add<Label>("Earlier", 2, Label::Mut, 600);
      std::vector<NoteLine> own(all.begin() + i, all.begin() + k);
      const std::string v = own[0].version, n = count(own.size(), "change", "changes");
      View* h = c->add<FoldLine>([own](View* b) { b->padding(4, 6); fillChanges(b, own); })->head();
      Label* num = h->add<Label>(v, 2, Label::Ink, 600);
      num->oneLine().width(46);
      wide(h, n, 2, Label::Mut, 400, 1);
    }
    i = k;
  }
}

void fillHighlights(View* c, const std::vector<NoteLine>& lines, std::function<void(const NoteLine&)> open) {
  c->clearChildren();
  c->gap(14);
  View* pair = nullptr;
  int i = 0;
  for (const NoteLine& n : lines) {
    if (!n.big) continue;
    if (i++ % 2 == 0) { pair = c->add<View>(); pair->row().gap(14); }
    std::function<void()> press;
    if (guideFor(n.title) || saysMore(n)) press = [open, n] { open(n); };
    pair->add<Highlight>(n, std::move(press));
  }
  if (i % 2) pair->add<View>()->grow().width(0);  // a last one alone keeps its half
}

void fillFeature(View* c, const NoteLine& n) {
  c->clearChildren();
  c->gap(16);
  View* top = c->add<View>();
  top->row().gap(14).alignItems(1);
  top->add<AreaPicture>(n.area);
  View* words = top->add<View>();
  words->grow().shrink(1).gap(3);
  words->width(0);
  View* kind = words->add<View>();
  kind->row().gap(6).alignItems(1);
  Label* k = kind->add<Label>(kindWord(n.kind), 1, Label::Custom, 600);
  k->colorFn = [kind = n.kind](const Theme& t) { return kindInk(t, kind); };
  kind->add<Label>(n.area, 1, Label::Mut)->oneLine();
  words->add<Label>(n.title, 4, Label::Ink, 600)->lines(3);
  if (!n.detail.empty()) c->add<Label>(n.detail, 3, Label::Lab)->lines(8);
  if (const ChangeGuide* g = guideFor(n.title)) addGuide(c, *g);
}

// ---------------------------------------------------------------- a tick box with faint words

QuietButton::QuietButton(std::string text, std::function<void()> click) : Button(std::move(text), std::move(click)) {
  glows = false;
  padding(3, 0);
  YGNodeStyleSetPadding(node(), YGEdgeLeft, Toggle::kSide + 7);
  label()->colorFn = [this](const Theme& t) { return hovered() ? t.ink : t.dis; };
}

void QuietButton::paint(SkCanvas* c, const Ctx& x) {
  const float s = Toggle::kSide;
  const SkRect r = SkRect::MakeXYWH(0, std::round(bounds().centerY() - s / 2), s, s);
  if (fTicked || hovered()) { drawTick(c, x.th, r, fTicked ? 1.f : 0.f, hovered()); return; }
  SkPaint p;  // at rest only its outline, as faint as the words
  p.setAntiAlias(true);
  p.setStyle(SkPaint::kStroke_Style);
  p.setStrokeWidth(1.2f);
  p.setColor(x.th.dis);
  c->drawRRect(SkRRect::MakeRectXY(r.makeInset(0.6f, 0.6f), ctlCorner(3), ctlCorner(3)), p);
}

void QuietButton::hoverChanged() {
  label()->refresh();
  invalidate();
}

}  // namespace fn::frame
