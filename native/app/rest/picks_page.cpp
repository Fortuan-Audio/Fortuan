// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Picks. See picks_page.h.
#include "rest/picks_page.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "arrange/draw_util.h"
#include "core/ui/win_tab.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/scale_lab.h"
#include "labs/lab_folder.h"
#include "rest/pick_send.h"
#include "rest/rest_util.h"
#include "rest/sound_picker.h"

namespace fn::rest {
using frame::Json;
using ui::fillP;
using ui::lineP;
using ui::textAt;
using ui::textW;

namespace {

std::string fileText(const std::string& path) {
  if (path.empty()) return {};
  std::ifstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}

// The design picks, once their page has come over from web (labs/lab_folder.h): the questions it lists, less the answered ones.
std::vector<std::string> openDesign(const std::string& settingsDir) {
  const labs::LabFolder folder(settingsDir, "design");
  if (!folder.ready()) return {};
  std::string js = fileText(folder.file("parts.js"));
  const size_t at = js.find("SDK_PARTS=");
  const size_t end = at == std::string::npos ? at : js.find(";\n", at);
  if (end == std::string::npos) return {};
  const Json parts = Json::parse(js.substr(at + 10, end - at - 10));
  std::set<std::string> answered;
  const Json in = Json::parse(folder.in());
  if (const Json* docs = in.find("docs"))
    for (const auto& kv : docs->o)
      if (kv.first.rfind("answers/", 0) == 0) answered.insert(kv.first.substr(8));
  for (const std::string& text : folder.out()) {  // picked here and not on the web yet
    const std::string path = Json::parse(text).get("path");
    if (path.rfind("answers/", 0) == 0) answered.insert(path.substr(8));
  }
  std::vector<std::string> open;
  for (const Json& part : parts.a) {
    if (part.getNum("held") != 0) continue;
    const Json* q = part.find("q");
    if (!q) continue;
    for (const Json& one : q->a) {
      const std::string id = part.get("key") + "." + one.get("id");
      if (!answered.count(id)) open.push_back(id);
    }
  }
  return open;
}

struct Item {
  PickRow row;
  std::vector<std::string> marks;  // what is there to see; one not seen before = "new"
};

std::string seenKey(const std::string& id) { return "picks.seen." + id; }

std::vector<Item> items(AppCore& app) {
  auto& p = app.frame().prefs;
  std::vector<Item> v;
  auto add = [&](const char* id, const char* group, const char* name, int left, std::string words, std::vector<std::string> marks) {
    Item it{{id, group, name, std::move(words), left, false}, std::move(marks)};
    std::set<std::string> seen;
    std::istringstream in(p.text(seenKey(id)));
    for (std::string s; std::getline(in, s);) seen.insert(s);
    it.row.fresh = left != 0 && std::any_of(it.marks.begin(), it.marks.end(), [&](const std::string& m) { return !seen.count(m); });
    v.push_back(std::move(it));
  };
  const int latest = soundsLeft(p, true);
  add("newest", "Sound", "Newest presets", latest, latest ? std::to_string(latest) + " to hear" : "All heard", {"1.872"});
  const int all = soundsLeft(p, false);
  add("sounds", "Sound", "Sound Lab", -1, "Rounds, " + std::to_string(all) + " presets not rated", {});
  const std::vector<std::string> design = openDesign(app.host().settingsDir());
  if (labs::LabFolder(app.host().settingsDir(), "design").ready()) {
    const int n = (int)design.size();
    add("design", "Look and size", "Design picks", n, n ? std::to_string(n) + " open" : "All picked", design);
  }
  const int size = frame::scaleOpen(p);
  add("scale", "Look and size", "Scaling Lab", size, size ? std::to_string(size) + (size == 1 ? " question" : " questions") : "All picked", {"1.871"});
  add("names", "Names", "Artist Name Lab", -1, "Find a stage name", {});
  return v;
}

// a speaker, a note, a ruler and so on: one flat sign a row
void sign(SkCanvas* c, const std::string& id, SkColor k) {
  const SkPaint f = fillP(k), l = lineP(k, 1.6f);
  if (id == "newest") {
    for (int i = 0; i < 5; ++i) {
      static const float kH[5] = {6, 14, 20, 12, 8};
      c->drawRect(SkRect::MakeXYWH(2 + i * 4.f, 12 - kH[i] / 2, 2.4f, kH[i]), f);
    }
  } else if (id == "sounds") {
    c->drawRect(SkRect::MakeXYWH(3, 8, 5, 8), f);
    c->drawLine(8, 8, 14, 3, l); c->drawLine(14, 3, 14, 21, l); c->drawLine(14, 21, 8, 16, l);
    c->drawLine(18, 8, 18, 16, l); c->drawLine(22, 5, 22, 19, l);
  } else if (id == "design") {
    for (int i = 0; i < 4; ++i) c->drawRect(SkRect::MakeXYWH(3 + (i % 2) * 10.f, 3 + (i / 2) * 10.f, 8, 8), i == 1 ? f : l);
  } else if (id == "scale") {
    c->drawRect(SkRect::MakeXYWH(1, 7, 22, 10), l);
    for (int i = 1; i < 6; ++i) c->drawLine(1 + i * 3.6f, 7, 1 + i * 3.6f, i % 2 ? 11 : 13, l);
  } else {
    c->drawRect(SkRect::MakeXYWH(1, 5, 22, 14), l);
    c->drawLine(6, 10, 18, 10, l); c->drawLine(6, 14, 14, 14, l);
  }
}

class RowView : public View {
 public:
  RowView(PickRow r, std::function<void()> open) : fRow(std::move(r)), fOpen(std::move(open)) {
    height(46);
    cursor = Cursor::Point;
  }
  std::string describe() const override { return fRow.name + ", " + fRow.words + (fRow.fresh ? ", new" : ""); }
  bool canFocus() const override { return true; }
  bool enterPresses() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Enter && e.key != Key::Space) return false;
    fOpen();
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind == PointerEvent::Down && e.button == 0) return true;
    if (e.kind == PointerEvent::Up && bounds().contains(p.x(), p.y())) { fOpen(); return true; }
    return false;
  }
  void hoverChanged() override { invalidate(); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const ui::Theme& th = x.th;
    const float W = bounds().width();
    c->drawRect(bounds(), fillP(hovered() ? th.panel2 : th.panel));
    const bool done = fRow.left == 0;
    c->save();
    c->translate(12, 11);
    sign(c, fRow.id, done ? th.mut : th.ink);
    c->restore();
    textAt(c, x, fRow.name, 48, 21, 14, done ? th.mut : th.ink, false, true);
    textAt(c, x, fRow.words, 48, 37, 12, th.mut);
    if (done) {
      const SkPaint t = lineP(0xff4fc878, 2.2f);  // colour: done is green in every theme
      c->drawLine(W - 30, 23, W - 25, 28, t);
      c->drawLine(W - 25, 28, W - 16, 18, t);
      return;
    }
    if (fRow.fresh) {
      const float w = textW(x, "New", 11, true) + 14;
      c->drawRect(SkRect::MakeXYWH(W - 40 - w, 14, w, 18), fillP(0xffffc83d));  // colour: "new" stands out in every theme
      textAt(c, x, "New", W - 40 - w + 7, 27, 11, 0xff101112, false, true);  // colour: writing on it
    }
    const SkPaint a = lineP(th.mut, 1.8f);
    c->drawLine(W - 24, 17, W - 18, 23, a);
    c->drawLine(W - 18, 23, W - 24, 29, a);
  }

 private:
  PickRow fRow;
  std::function<void()> fOpen;
};

class Picks : public ui::Box {
 public:
  explicit Picks(AppCore& app) : Box(Box::Panel2, 8, true), fApp(app) {
    width(440).padding(14).gap(6);
    outset = 14;
    dimsUnder = false;
    winId = "picks";
    View* top = add<View>();
    top->row().alignItems(1).gap(6);
    top->add<View>()->grow();
    ui::addWinTab(this, top, "Picks");
    std::string group;
    for (Item& it : items(app)) {
      if (it.row.group != group) add<ui::Label>(group = it.row.group, 1, ui::Label::Mut, 600);
      const PickRow row = it.row;
      add<RowView>(row, [this, it] { open(it); });
    }
    // sending, on the computer that sends picks
    if (PickSend* s = pickSend(app); s && s->on()) {
      add<ui::Label>("Sending", 1, ui::Label::Mut, 600);
      add<ui::Label>(s->state(), 2, s->problem().empty() ? ui::Label::Lab : ui::Label::Accent);
      auto* key = add<ui::TextField>("", s->hasKey() ? "Paste new key, then Enter" : "Paste key, then Enter", 412);
      key->onEnter = [this, key](const std::string& t) {
        PickSend* send = pickSend(fApp);
        const bool ok = send && send->setKey(t);
        key->setValue("");
        window()->notify(ok ? "Key kept. A test line goes in a minute." : "Not a key", ok ? 1 : 2);
      };
    }
  }
  std::string describe() const override { return "picks"; }
  bool key(const KeyEvent& e) override {
    if (e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }

 private:
  // The page goes, then the Lab opens: this object is not touched after closeLayer.
  void open(const Item& item) {
    AppCore& app = fApp;
    const std::string id = item.row.id;
    std::string seen;
    for (const std::string& m : item.marks) seen += m + "\n";
    app.frame().prefs.set(seenKey(id), Json(seen));
    window()->closeLayer(this);
    if (id == "newest") openPicker(app, true);
    else app.frame().cmds.run(id == "sounds" ? "dev.soundLab" : id == "design" ? "dev.sdk" : id == "scale" ? "view.scaleLab" : "view.nameLab");
  }
  AppCore& fApp;
};

}  // namespace

std::vector<PickRow> pickRows(AppCore& app) {
  std::vector<PickRow> r;
  for (Item& it : items(app)) r.push_back(std::move(it.row));
  return r;
}

void openPicks(AppCore& app) {
  for (View* v : app.ui().layers()) if (v->winId == "picks") return;
  const SkSize s = app.ui().size();
  app.ui().openLayer(std::make_unique<Picks>(app), {std::max(8.f, s.width() / 2 - 220), std::max(8.f, s.height() / 5)}, false, false);
}

void installPicks(AppCore& app, Reg& C) {
  auto& p = app.frame().prefs;
  for (const char* id : {"newest", "sounds", "design", "scale", "names"}) p.define(seenKey(id), Json(std::string()));
  AppCore* ap = &app;
  installPickSend(app);
  C("dev.picks", "Picks…", "Developer", "developer pick choose sounds design size names waiting open labs", [ap] { openPicks(*ap); });
}

}  // namespace fn::rest
