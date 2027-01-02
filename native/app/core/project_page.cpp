// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/project_page.h"

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/menu_icons.h"
#include "core/ui/widgets.h"
#include "files/files.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkRRect.h"
#include "rest/rest_util.h"
#include "rest/song_listen.h"
#include "song/song.h"

namespace fn {
namespace {

namespace fs = std::filesystem;

std::string u8(const fs::path& p) { const auto s = p.u8string(); return std::string(s.begin(), s.end()); }
fs::path pathOf(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::vector<std::string> pins(const frame::Prefs& p) {
  std::vector<std::string> v;
  const std::string s = p.text("project.pinned");
  for (size_t a = 0; a < s.size();) {
    size_t b = s.find('\n', a);
    if (b == std::string::npos) b = s.size();
    if (b > a) v.push_back(s.substr(a, b - a));
    a = b + 1;
  }
  return v;
}

// the arrangement picture saved in the song file, rounded; an empty well until the song has one
class Picture : public ui::View {
 public:
  Picture(const std::string& path, float w, float h) {
    width(w).height(h).shrink(0);
    if (!path.empty()) fImage = files::songPicture(path, (int)w * 2);
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const SkRect r = SkRect::MakeWH(bounds().width(), bounds().height());
    const SkRRect rr = SkRRect::MakeRectXY(r, 4, 4);
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.display);
    c->drawRRect(rr, p);
    if (!fImage) return;
    c->save();
    c->clipRRect(rr, true);
    c->drawImageRect(fImage, r, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
    c->restore();
  }

 private:
  sk_sp<SkImage> fImage;
};

// the pin at the end of a song's row: lit while the song is pinned
class Pin : public ui::View {
 public:
  Pin(bool on, std::function<void()> click) : fOn(on), fClick(std::move(click)) {
    width(28).height(28).shrink(0);
    cursor = Cursor::Point;
    tip = on ? "Unpin" : "Pin: stays at top";
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    const ui::Glyph g = ui::glyphNamed("pin");
    if (g) ui::drawGlyph(c, g, {bounds().width() / 2, bounds().height() / 2}, fOn ? x.th.warn : hovered() ? x.th.ink : x.th.dis, 18);
  }
  bool pointer(const PointerEvent& e, SkPoint at) override {
    if (e.kind == PointerEvent::Up && e.button == 0 && bounds().contains(at.x(), at.y())) { auto f = fClick; f(); return true; }
    return e.kind == PointerEvent::Down && e.button == 0;
  }
  std::string describe() const override { return fOn ? "Unpin" : "Pin"; }

 private:
  bool fOn;
  std::function<void()> fClick;
};

// one song to open: its picture, name and folder; a click opens it
class SongRow : public ui::View {
 public:
  SongRow(const std::string& path, std::function<void()> open) : fOpen(std::move(open)) {
    row().alignItems(1).gap(8).padding(4, 4);
    cursor = Cursor::Point;
    tip = path;
    const fs::path p = pathOf(path);
    fName = u8(p.stem());
    add<Picture>(path, 72.f, 40.f);
    ui::View* words = add<ui::View>();
    words->grow().shrink(1);
    words->add<ui::Label>(fName, 2, ui::Label::Ink, 600)->lines(1);
    words->add<ui::Label>(u8(p.parent_path().filename()), 1, ui::Label::Mut)->typed().lines(1);
  }
  void paint(SkCanvas* c, const ui::Ctx& x) override {
    if (!hovered()) return;
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.line);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeWH(bounds().width(), bounds().height()), 6, 6), p);
  }
  bool pointer(const PointerEvent& e, SkPoint at) override {
    if (e.kind == PointerEvent::Up && e.button == 0 && bounds().contains(at.x(), at.y())) { auto f = fOpen; f(); return true; }
    return e.kind == PointerEvent::Down && e.button == 0;
  }
  std::string describe() const override { return "Open " + fName; }

 private:
  std::string fName;
  std::function<void()> fOpen;
};

class ProjectTop : public ui::View {
 public:
  explicit ProjectTop(AppCore& a) : fA(a) {
    row().gap(18);
    fill();
  }
  // the song was saved, or pins changed
  void wake(double now) override {
    if (std::exchange(fAgain, false)) fill();
    else if (const std::string s = state(); s != fState) fill();
    wakeAt(now + 0.5);
  }

 private:
  void run(const std::string& id) { fA.frame().cmds.run(id); }
  std::string state() const {
    const song::Song* s = fA.arrangement()->song();
    return !s ? std::string() : s->name + "\n" + s->path + (s->dirty() ? "\n*" : "\n") + std::to_string(fA.missingSounds().size());
  }
  void fill() {
    clearChildren();
    fState = state();
    AppCore& a = fA;
    const song::Song* s = a.arrangement()->song();
    ui::View* left = add<ui::View>();
    left->grow(1).shrink(1).gap(8);
    left->add<ui::Label>("This song", 2, ui::Label::Ink, 600);
    if (!s) left->add<ui::Label>("No song is open", 2, ui::Label::Mut);
    else {
      left->add<Picture>(s->path, 300.f, 110.f);
      left->add<ui::Label>(s->name, 3, ui::Label::Ink, 600)->lines(1);
      left->add<ui::Label>(s->path.empty() ? "Not saved to a file yet" : s->dirty() ? "Unsaved changes" : "Saved", 1, ui::Label::Mut)->lines(1);
      ui::View* save = left->add<ui::View>();
      save->row().gap(2);
      save->add<ui::Button>("Save", [this] { run("project.save"); })->setOn(true);
      ui::Button* more = save->add<ui::Button>("\xe2\x96\xbe");
      more->tip = "Save as, a copy, a template";
      more->onClick = [this, more] {
        const SkRect r = more->winRect();
        ui::openMenu(*window(), {{"Save as…", [this] { run("project.saveAs"); }},
                                 {"Save a copy…", [this] { run("project.saveCopy"); }},
                                 {"Save as template…", [this] { run("project.saveTemplate"); }}}, {r.left(), r.bottom() + 4});
      };
      // what is worth doing with this song now
      const auto tip = [&](const std::string& words, const char* button, const char* command) {
        ui::View* line = left->add<ui::View>();
        line->row().alignItems(1).gap(8);
        line->add<ui::Label>(words, 2, ui::Label::Lab)->grow().shrink(1);
        line->add<ui::Button>(button, [this, c = std::string(command)] { run(c); });
      };
      if (const size_t n = a.missingSounds().size()) tip(std::to_string(n) + (n == 1 ? " sample missing" : " samples missing"), "Find", "project.missingSamples");
      tip("All samples inside the file, to send it", "Collect", "project.collectSamples");
      ui::View* links = left->add<ui::View>();
      links->row().wrap().gap(6);
      links->add<ui::Button>("Backups…", [this] { run("project.openBackup"); });
      links->add<ui::Button>("Song info…", [this] { run("project.songInfo"); });
      links->add<ui::Button>("Check file", [this] { run("project.checkFile"); });
    }

    ui::View* right = add<ui::View>();
    right->grow(1).shrink(1).gap(4);
    right->add<ui::Label>("Open", 2, ui::Label::Ink, 600);
    const std::vector<std::string> pinned = pins(a.frame().prefs);
    std::vector<std::string> list = pinned;
    for (const std::string& p : a.frame().session.recent)
      if (std::find(list.begin(), list.end(), p) == list.end()) list.push_back(p);
    size_t shown = 0;
    for (const std::string& p : list) {
      std::error_code ec;
      const bool isPinned = std::find(pinned.begin(), pinned.end(), p) != pinned.end();
      if ((s && p == s->path) || !fs::exists(pathOf(p), ec) || (!isPinned && shown >= 5)) continue;
      ++shown;
      ui::View* line = right->add<ui::View>();
      line->row().alignItems(1).gap(4);
      line->add<SongRow>(p, [this, p] { open(p); })->grow().shrink(1);
      if (fs::exists(pathOf(rest::listenFile(p)), ec))
        line->add<ui::Button>("Listen", [this, p] { rest::listenPlay(fA, p); })->tip = "Hear its last seconds, without opening it. Again: stop";
      line->add<Pin>(isPinned, [this, p] { pin(p); });
    }
    if (!shown) right->add<ui::Label>("Songs you open or save show up here", 2, ui::Label::Mut)->lines(2);
    right->add<ui::Button>("Other song…", [this] { run("project.open"); });
    relayout();
    wakeAt(now() + 0.5);
  }
  void pin(const std::string& path) {
    std::vector<std::string> v = pins(fA.frame().prefs);
    if (auto it = std::find(v.begin(), v.end(), path); it != v.end()) v.erase(it);
    else v.push_back(path);
    std::string all;
    for (const std::string& p : v) all += p + "\n";
    fA.frame().prefs.set("project.pinned", frame::Json(all));
    fAgain = true;  // the row that was clicked is still in the click
    wakeAt(now());
  }
  void open(const std::string& path) {
    if (fA.openSong(path)) { fA.frame().session.project = path; fA.frame().session.addRecent(path); }
    fAgain = true;
    wakeAt(now());
  }

  AppCore& fA;
  std::string fState;
  bool fAgain = false;
};

}  // namespace

void installProjectPage(AppCore& app) {
  app.frame().prefs.define("project.pinned", frame::Json(std::string()));
  frame::settingsTop()["project/0"] = [&app](ui::View* page) { page->add<ProjectTop>(app); };
}
void removeProjectPage() { frame::settingsTop().erase("project/0"); }

}  // namespace fn
