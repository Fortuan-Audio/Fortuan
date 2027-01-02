// Fortuan Native: what a screen reader is told (core/ui/reader.h, docs/native-ui/screen-reader.md).
//   fortuan_native_reader_test --out DIR [--song FILE]   writes DIR/<screen>.txt: every control as it is read out
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/reader.h"
#include "core/ui/widgets.h"
#include "devices/dock.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"
#include "platform/fontmgr.h"

namespace fs = std::filesystem;
using namespace fn;
using ui::Reader;
using ui::ReaderNode;
using ui::Role;
using ui::View;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  if (!ok) ++gFails;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

struct TestHost : Host {
  std::string clip, dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  std::string appPath() override { return ""; }
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

const char* roleName(Role r) {
  static const char* const kNames[] = {"-", "group", "window", "menu", "text", "button", "switch", "slider", "field", "menu item", "row"};
  return kNames[(int)r];
}

struct Rig {
  TestHost host;
  std::string out;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  double now = 0;
  int W = 1440, H = 900;
  std::vector<std::string> said;
  int focuses = 0, values = 0, layouts = 0;
  explicit Rig(const std::string& o) : out(o) {
    host.dir = o + "/state";
    fs::remove_all(host.dir);
    fs::create_directories(host.dir);
    app = std::make_unique<AppCore>(host, 200, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  }
  Reader& rd() { return app->reader(); }
  void frame() {
    now += 1 / 60.0;
    if (!app->needsFrame(now)) return;
    if (app->prepare(W, H, 1, now)) app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, 16.7});
  }
  void settle(double s = 0.3) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  void rest() {  // the reader looks ten times a second by the real clock
    settle();
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(130);
    while (std::chrono::steady_clock::now() < until) {}
    app->ui().presentNext();
    settle(0.05);
  }
  void listen() {
    rd().listening = true;
    rd().tell = [this](Reader::Told w, int, const std::string& t) {
      if (w == Reader::Told::Say) said.push_back(t);
      else ++(w == Reader::Told::Focus ? focuses : w == Reader::Told::Value ? values : layouts);
    };
  }
  const ReaderNode* find(const std::string& name, Role r = Role::None) {
    rest();
    for (const ReaderNode& n : rd().all()) if (n.name == name && (r == Role::None || n.role == r)) return &n;
    return nullptr;
  }
  std::string inside(const ReaderNode& n) { const ReaderNode* p = rd().node(n.parent); return p ? p->name : ""; }
  // every control as it is read out; controls without a name are counted
  int dump(const std::string& name) {
    rest();
    std::ofstream f(out + "/" + name + ".txt");
    int bare = 0, controls = 0;
    std::map<int, int> depth;
    for (const ReaderNode& n : rd().all()) {
      depth[n.id] = n.parent ? depth[n.parent] + 1 : 0;
      f << std::string(size_t(depth[n.id]) * 2, ' ') << roleName(n.role) << " \"" << n.name << "\"";
      if (!n.value.empty()) f << " = " << n.value;
      if (n.on >= 0) f << (n.on ? " [on]" : " [off]");
      if (n.chosen) f << " [chosen]";
      if (!n.enabled) f << " [grey]";
      f << "  (" << (int)n.rect.left() << "," << (int)n.rect.top() << " " << (int)n.rect.width() << "x" << (int)n.rect.height() << ")\n";
      const bool control = n.presses || n.steps || n.role == Role::Field;
      controls += control;
      if (control && n.name.empty()) {
        ++bare;
        f << "    ^ no name: " << (n.view ? n.view->describe() : "") << " in " << (n.view && n.view->parent() ? n.view->parent()->describe() : "") << "\n";
      }
    }
    std::printf("     %s: %zu read out, %d controls, %d without a name\n", name.c_str(), rd().all().size(), controls, bare);
    return bare;
  }
  void closeAll() { for (View* l : app->ui().layers()) app->ui().closeLayer(l); settle(); }
};
const song::Track* trackOf(Rig& r, const std::string& name) {
  const song::Song* s = r.app->arrangement()->song();
  if (s) for (const song::Track& t : s->tracks) if (t.name == name) return &t;
  return nullptr;
}
void press(Rig& r, const std::string& name, Role role = Role::None) {
  const ReaderNode* n = r.find(name, role);
  check(n && r.rd().press(n->id), "\"" + name + "\" is pressed");
  r.settle();
}

void arrangeChecks(Rig& r) {
  Reader& rd = r.rd();
  for (const char* n : {"Settings", "Play", "Record", "Go to start", "Mixer", "Browser", "Help"}) check(r.find(n, Role::Button), std::string("the button ") + n);
  const ReaderNode* tempo = r.find("Tempo", Role::Slider);
  check(tempo && tempo->value.find("BPM") != std::string::npos, "the tempo with its number");
  const ReaderNode* pos = r.find("Position", Role::Button);
  check(pos && !pos->value.empty(), "where the playhead is: " + (pos ? pos->value : ""));
  size_t longest = 0;
  for (const ReaderNode& n : rd.all()) if (n.presses || n.steps) longest = std::max(longest, n.name.size());
  check(longest < 70, "names are short, the longest has " + std::to_string(longest) + " letters");

  const song::Track* bass = trackOf(r, "Bass");
  if (!bass) return;  // an empty song
  const ReaderNode* row = r.find("Bass", Role::Row);
  check(row && row->value.find("instrument track") != std::string::npos, "the track Bass and what it is");
  // a track is read in one go: its name, its buttons, its volume, then the next track
  {
    r.rest();
    int at = 0, name = -1, mute = -1, vol = -1, next = -1, clip = -1;
    for (const ReaderNode& n : rd.all()) {
      ++at;
      if (n.name == "Bass" && n.role == Role::Row) name = at;
      if (n.name == "Mute, Bass") mute = at;
      if (n.name == "Bass, Volume" && vol < 0) vol = at;
      if (n.name == "Drums" && n.role == Role::Row) next = at;
      if (clip < 0 && n.part.rfind("p:clip:", 0) == 0) clip = at;
    }
    check(name > 0 && name < mute && mute < vol && vol < next, "Bass, its Mute, its volume, then Drums");
    check(clip > next, "the clips come after the tracks");
  }
  const ReaderNode* mute = r.find("Mute, Bass", Role::Button);
  check(mute && mute->on == 0, "Mute of Bass is off");
  press(r, "Mute, Bass", Role::Button);
  mute = r.find("Mute, Bass", Role::Button);
  check(trackOf(r, "Bass")->mute && mute && mute->on == 1, "pressed: the track is muted and the reader says on");
  row = r.find("Bass", Role::Row);
  check(row && row->value.find("muted") != std::string::npos, "the track says muted");
  press(r, "Mute, Bass", Role::Button);
  check(!trackOf(r, "Bass")->mute, "and off again");

  const ReaderNode* vol = r.find("Bass, Volume", Role::Slider);
  const std::string was = vol ? vol->value : "";
  const int id = vol ? vol->id : 0;
  check(rd.step(id, -1), "one step less volume");
  r.rest();
  vol = rd.node(id);
  check(vol && vol->value != was, "the volume says its new value: " + was + " -> " + (vol ? vol->value : "gone"));

  // the reader's own hand on something painted: the arrow keys work on it until Escape
  r.listen();
  check(rd.focusOn(id), "the reader goes to the volume");
  r.rest();
  check(rd.focus() == id, "it has the focus");
  check(r.focuses > 0, "the reader is told");
  const std::string before = rd.node(id)->value;
  auto key = [&](Key k) { KeyEvent e; e.key = k; e.down = true; r.app->key(e); r.rest(); };
  key(Key::Up);
  check(rd.node(id) && rd.node(id)->value != before, "Up changes it: " + before + " -> " + rd.node(id)->value);
  check(r.values > 0, "and the new value is read out");
  key(Key::Escape);
  check(rd.focus() != id, "Escape lets go");

  // the arrow keys of the song: what they are on is read out
  r.said.clear();
  press(r, "Snare", Role::Row);
  r.rest();
  bool snare = false;
  for (auto& t : r.said) snare |= t.rfind("Snare", 0) == 0;
  check(snare, "a picked track is read out" + (r.said.empty() ? std::string() : ": " + r.said.back()));
  r.said.clear();
  r.app->ui().notify("Saved for the reader", 1);
  r.rest();
  check(std::find(r.said.begin(), r.said.end(), "Saved for the reader") != r.said.end(), "a notice is read out");
  rd.listening = false;
}

void settingsChecks(Rig& r) {
  const ReaderNode* page = r.find("General", Role::Button);
  check(page && page->chosen, "the open page says it is picked");
  const ReaderNode* sw = r.find("Tooltips", Role::Switch);
  const int was = sw ? sw->on : -1;
  check(was >= 0, "the switch Tooltips says how it stands");
  press(r, "Tooltips", Role::Switch);
  sw = r.find("Tooltips", Role::Switch);
  check(sw && sw->on == !was, "pressed, it says the other");
  press(r, "Tooltips", Role::Switch);
  press(r, "Density: Roomy", Role::Button);
  const ReaderNode* a = r.find("Density: Roomy", Role::Button);
  check(a && a->chosen, "the picked density says so");
  press(r, "Density: Medium", Role::Button);
  check(r.find("Open, What is new", Role::Button), "a button that only says Open says what it opens");
}

void menuChecks(Rig& r) {
  const ReaderNode* row = r.find("Hat", Role::Row);
  if (!row) return;
  check(r.rd().menu(row->id), "the track's menu");
  r.rest();
  const ReaderNode* top = r.rd().top().empty() ? nullptr : r.rd().node(r.rd().top().front());
  check(top && top->role == Role::Menu, "a menu stands in front");
  KeyEvent e;
  e.key = Key::Down;
  e.down = true;
  r.app->key(e);
  r.rest();
  const ReaderNode* f = r.rd().node(r.rd().focus());
  check(f && f->role == Role::MenuItem && !f->name.empty(), "Down goes to a row and the reader is on it: " + (f ? f->name : ""));
  r.dump("menu");
  r.closeAll();
}

// nothing without a reader; with one, a tree is quick to make and nothing asks for frames by itself
void costChecks(Rig& r) {
  Reader& rd = r.rd();
  rd.listening = false;
  const int was = rd.builds;
  for (int i = 0; i < 60; ++i) { r.app->ui().presentNext(); r.frame(); }
  check(rd.builds == was, "a second of frames without a reader makes no tree");
  double best = 1e9;
  for (int i = 0; i < 5; ++i) {
    r.rest();
    const auto a = std::chrono::steady_clock::now();
    rd.all();
    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
  }
  std::printf("     one tree of %zu takes %.2f ms\n", rd.all().size(), best);
  check(best < 25, "a tree is made in less than 25 ms");
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "reader-out", song;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
    if (!std::strcmp(argv[i], "--song")) song = argv[i + 1];
  }
  fs::create_directories(out);
  Rig r(out);
  Reader& rd = r.rd();
  if (song.empty()) check(r.app->newSong(""), "a new song");
  else check(r.app->openSong(song), "the song opens");
  r.settle(1);
  check(rd.builds == 0, "without a screen reader the tree is never made");
  int bare = r.dump("arrangement");
  arrangeChecks(r);
  r.app->showDevices(true);
  r.settle(0.6);
  bare += r.dump("devices");
  r.app->frame().cmds.run("view.mixer");
  r.settle(0.6);
  bare += r.dump("mixer");
  r.app->frame().cmds.run("view.mixer");
  r.settle(0.6);
  r.app->frame().cmds.run("app.settings");
  r.settle(0.6);
  bare += r.dump("settings");
  settingsChecks(r);
  r.closeAll();
  menuChecks(r);
  costChecks(r);
  check(bare == 0, "every control has a name (" + std::to_string(bare) + " have none)");
  std::printf("%s\n", gFails ? "FAILED" : "all good");
  return gFails ? 1 : 0;
}
