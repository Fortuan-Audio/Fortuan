// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Sound Lab in the whole app: a round, the four key systems, comparisons, what is kept.
//   fortuan_native_soundpicker_test --out DIR [--engine]     (exit 0 = every check passed)
// --engine (FN_ENGINE builds): with 421Thalamus: every sound of two rounds must be heard.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

#include "arrange/arrange.h"
#include "core/ui/widgets.h"
#include "core/app_core.h"
#include "devices/dock.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/pick_send.h"
#include "rest/picks_page.h"
#include "rest/sound_picker.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;
using fm::Value;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string& s, std::function<void(std::string)> done) override { done(dir + "/" + fs::path(s).filename().string()); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

struct App {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::string out;
  double now = 0;
  const int W, H = 940;
  App(const std::string& o, const std::string& file, int width = 1500) : out(o), W(width) {
    host.dir = o + "/state";
    app = std::make_unique<AppCore>(host, 0, false);
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    settle(0.2);
    check(app->openSong(file), "the app opens the song");
    app->showArrangement(true);
    app->showDevices(true);
        settle(0.4);
  }
  void frame() {
    now += 1 / 60.0;
    if (!app->needsFrame(now)) return;
    ++frames;
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now);
    app->frameDone({2.0, -1, 1000 / 60.0});
  }
  long frames = 0;
  void settle(double s = 0.3) { for (double t = 0; t < s; t += 1 / 60.0) frame(); }
  void click(SkPoint p) {
    app->pointer({PointerEvent::Move, p.x(), p.y()});
    app->pointer({PointerEvent::Down, p.x(), p.y(), 0, 1, 0});
    app->pointer({PointerEvent::Up, p.x(), p.y(), 0, 1, 0});
    settle(0.25);
  }
  bool pick(const std::string& label) {  // an entry of the open menu
    std::function<ui::View*(ui::View*)> go = [&](ui::View* v) -> ui::View* {
      if (v->hidden()) return nullptr;
      if (v->describe().rfind(label, 0) == 0) return v;
      for (auto& k : v->children()) if (ui::View* r = go(k.get())) return r;
      return nullptr;
    };
    auto L = app->ui().layers();
    for (size_t i = L.size(); i-- > 0;)
      if (ui::View* v = go(L[i])) { const SkRect r = v->winRect(); click({r.centerX(), r.centerY()}); return true; }
    return false;
  }
  void png(const std::string& n) {
    SkPixmap pm;
    SkFILEWStream f((out + "/" + n).c_str());
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  }
};

const char* kSong = R"({"bpm":120,"master":0.8,"mfx":[],"tracks":[
 {"id":"ta","name":"Lead","kind":"inst","color":"#7a8bff","vol":0.8,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"clips":[],"fx":[]},
 {"id":"tb","name":"Drums","kind":"inst","color":"#ff7a7a","vol":0.8,"pan":0,"inst":{"preset":"kick"},"sends":{},"lanes":[],"clips":[],"fx":[]}]})";

std::string songFile(const std::string& out) {
  song::Song s;
  Value v;
  std::string err;
  check(fm::json::read(kSong, v, err), "the test song reads " + err);
  s.openValue(v, "");
  const std::string p = out + "/picker.421";
  check(s.save(p, err), "and saves " + err);
  return p;
}

void key(App& a, Key k, uint8_t pos = 0) {
  KeyEvent e;
  e.key = k;
  e.pos = pos;
  a.app->key(e);
  a.settle(.1);
}
rest::PickerState st() { return rest::pickerState(); }
// a comparison is answered with its third key, "same", so the checks after it meet a single sound
void singles(App& a, Key same) { while (st().duel) key(a, same); }

void run(const std::string& out) {
  App a(out, songFile(out));
  a.app->frame().cmds.run("view.soundPicker");
  a.settle(.4);
  check(st().open && st().size == 20 && st().at == 0, "the command opens a round of twenty");
  check(st().system == 0, "a new user has Numbers");
  a.png("picker.png");
  auto rated = [&](Key k, uint8_t pos, const std::string& mark, const std::string& what) {
    const auto before = st();
    key(a, k, pos);
    const auto after = st();
    key(a, a.app->frame().prefs.number("picker.keys") == 1 ? Key::Backspace : Key::Left);
    check(after.at == before.at + 1 && st().key == before.key && st().mark == mark, what + " (" + before.key + " = " + st().mark + ")");
    key(a, a.app->frame().prefs.number("picker.keys") == 1 ? Key::Enter : Key::Right);
    while (st().at < after.at) key(a, Key::Right);
  };
  rated(Key::Num4, 0, "a", "4 is Amazing");
  rated(Key::Num3, 0, "g", "3 is Great");
  rated(Key::Num2, 0, "o", "2 is Okay");
  rated(Key::Num1, 0, "w", "1 is Weak");
  while (!st().duel && !st().end) key(a, Key::Num2);
  check(st().duel, "a comparison comes up");
  a.png("picker-ab.png");
  { const std::string first = st().key; key(a, Key::Tab); check(st().key != first, "Tab switches to B"); }
  { const int at = st().at; key(a, Key::Num1); check(st().at == at + 1 && a.app->frame().prefs.text("picker.duels").find("\ta") != std::string::npos, "1 keeps A as better"); }
  { const std::string k = st().key; key(a, Key::Q); check(st().open && st().key == k, "a key of the app does nothing in here"); }
  // the key menu, with the mouse: its button is the first one under the keyboard
  {
    SkRect w = SkRect::MakeEmpty();
    for (ui::View* v : a.app->ui().layers()) if (v->describe() == "sound lab") w = v->winRect();
    a.click({w.left() + 70, w.bottom() - 20});
    a.png("picker-menu.png");
    check(a.pick("Arrows") && a.app->frame().prefs.number("picker.keys") == 1 && st().system == 1, "the key menu switches to Arrows");
    singles(a, Key::Up);
    const int at = st().at;
    key(a, Key::Up);
    check(st().at == at + 1, "Arrows: up is Amazing");
  }
  // the other systems
  a.app->frame().prefs.set("picker.keys", frame::Json(2.0));
  key(a, Key::Escape);
  check(st().end, "Esc ends the round");
  a.png("picker-end.png");
  key(a, Key::Escape);
  check(!st().open, "and Esc again closes");
  a.app->frame().cmds.run("view.soundPicker");
  a.settle(.3);
  check(st().system == 2, "the chosen keys are kept");
  singles(a, Key::D);
  { const int at = st().at; key(a, Key::Unknown, 29); check(st().at == at + 1, "Left Hand goes by place: the F place is Amazing"); }
  a.app->frame().prefs.set("picker.keys", frame::Json(3.0));
  key(a, Key::Escape); key(a, Key::Escape);
  a.app->frame().cmds.run("view.soundPicker");
  a.settle(.3);
  singles(a, Key::X);
  { const int at = st().at; key(a, Key::Unknown, 48); check(st().at == at + 1, "Ilja's: the key left of Z is Amazing"); }
  singles(a, Key::X);
  { const int at = st().at; key(a, Key::Grave, 1); check(st().at == at + 1, "and the key under Esc too"); }
  a.png("picker-own-keys.png");
  key(a, Key::Slash, 0);
  { KeyEvent e; e.key = Key::Slash; e.mods = kShift; a.app->key(e); a.settle(.2); a.png("picker-help.png"); a.app->key(e); }
  a.app->frame().prefs.set("picker.keys", frame::Json(0.0));
  key(a, Key::Escape); key(a, Key::Escape);
  a.app->frame().cmds.run("view.soundPicker");
  a.settle(.3);
  while (!st().end) key(a, Key::Num3);
  check(st().end, "the last answer ends the round");
  key(a, Key::Enter);
  check(!st().end && st().at == 0, "Return starts the next");
  // Low Row: Z is A better, X is B better
  a.app->frame().prefs.set("picker.keys", frame::Json(4.0));
  key(a, Key::Escape);
  a.app->frame().cmds.run("view.soundPicker");
  a.settle(.3);
  while (!st().duel && !st().end) key(a, Key::Unknown, 38);
  { const int at = st().at; key(a, Key::Unknown, 37); check(st().at == at + 1, "Low Row: Z answers a comparison"); }
  singles(a, Key::C);
  key(a, Key::D);
  auto tune = [&] { return (int)a.app->frame().prefs.number("picker.melody"); };
  check(a.app->frame().prefs.text("picker.badMelodies") == "0 " && tune() != 0, "D drops the melody and takes another");
  {
    const int first = tune();
    key(a, Key::N); const int second = tune(); key(a, Key::N); const int third = tune();
    check(second != first && third != second && third != first && third != 0, "N takes new ones, never the disliked");
    key(a, Key::M); check(tune() == second, "M goes back to the one before");
    key(a, Key::M); check(tune() == first, "and again, further back");
    key(a, Key::Y); check(a.app->frame().prefs.text("picker.melodyTaste").find("m " + std::to_string(first) + "\t") != std::string::npos, "Y likes it");
  }
  { const std::string k = st().key; const int at = st().at; key(a, Key::U); key(a, Key::Left);
    check(st().at == at && st().key == k && st().mark == "x", "U marks a broken sound"); }
  check(!fs::is_empty(out + "/state/labs/sound/out"), "picks go to the Sound Lab's folder");
  a.png("picker-low-row.png");
  {
    SkRect w = SkRect::MakeEmpty();
    for (ui::View* v : a.app->ui().layers()) if (v->describe() == "sound lab") w = v->winRect();
    a.click({w.left() + 60, w.bottom() - 50});
    a.png("picker-melodies.png");
    const int was = tune();
    check(a.pick("Major Run") || a.pick("Written"), "the Melody drop-down opens");
    if (tune() == was) a.pick("Major Run");
    a.png("picker-melodies-2.png");
    check(tune() == 1, "and a melody of it can be chosen");
  }
  // no menu leaves the window: opened far outside it, long, and above a button at its top
  {
    std::vector<ui::MenuItem> items(60);
    for (size_t i = 0; i < items.size(); ++i) items[i].label = "Entry " + std::to_string(i);
    ui::Window& w = a.app->ui();
    const SkSize s = w.size();
    auto inside = [&](ui::View* v) { a.settle(.3); const SkRect r = v->winRect(); return r.left() >= 0 && r.top() >= 0 && r.right() <= s.width() && r.bottom() <= s.height(); };
    for (SkPoint at : {SkPoint{-500, -500}, SkPoint{s.width() + 500, -500}, SkPoint{-500, s.height() + 500}, SkPoint{s.width() + 500, s.height() + 500}})
      check(inside(ui::openMenu(w, items, at)), "a long menu opened outside stays inside");
    items.resize(5);
    check(inside(ui::openMenuAbove(w, items, {40, 10})), "a menu above a button at the top stays inside");
  }
}

// Settings > Developer > Picks: counts, "new", done; the newest presets have a round of their own
void picks(const std::string& out) {
  const std::string dir = out + "/picks";
  std::filesystem::create_directories(dir);
  App a(dir, songFile(dir));
  auto& p = a.app->frame().prefs;
  auto row = [&](const std::string& id) {
    for (rest::PickRow& r : rest::pickRows(*a.app))
      if (r.id == id) return r;
    return rest::PickRow{};
  };
  check(row("newest").left == 79 && row("newest").fresh, "79 newest presets wait, marked new (" + row("newest").words + ")");
  check(row("sounds").left == -1 && row("scale").left > 0 && row("names").left == -1, "Sound Lab, Scaling Lab and names are listed");
  check(row("design").id.empty(), "design picks are not offered before their page is here");
  a.app->frame().cmds.run("dev.picks");
  a.settle(.4);
  a.png("picks.png");
  auto layer = [&](const std::string& what) {
    for (ui::View* v : a.app->ui().layers()) if (v->describe() == what) return v;
    return (ui::View*)nullptr;
  };
  check(layer("picks") != nullptr, "the Picks page opens");
  // its first row, by keys
  std::function<ui::View*(ui::View*)> newest = [&](ui::View* v) -> ui::View* {
    if (v->describe().rfind("Newest presets", 0) == 0) return v;
    for (auto& c : v->children()) if (ui::View* f = newest(c.get())) return f;
    return nullptr;
  };
  ui::View* first = layer("picks") ? newest(layer("picks")) : nullptr;
  check(first != nullptr, "with a row for the newest presets");
  if (first) { first->focus(); key(a, Key::Enter); a.settle(.4); }
  check(!layer("picks") && st().open && st().size == 20, "the row opens a round and the page goes");
  int newestOnly = 0;
  for (int i = 0; i < 20 && !st().end; ++i) {
    const std::string k = st().key;
    for (const char* t : {"inst:carou/", "inst:cortex/", "inst:pno/", "inst:vxkit/", "inst:vxsyn/"}) if (k.rfind(t, 0) == 0) { ++newestOnly; break; }
    key(a, st().duel ? Key::Num3 : Key::Num2);
  }
  check(newestOnly == 20, "only the newest presets are in it (" + std::to_string(newestOnly) + ")");
  check(row("newest").left < 79 && !row("newest").fresh, "fewer wait, and it is no longer new");
  // a design page that has come over from web
  const std::string lab = a.app->host().settingsDir() + "/labs/design";
  std::filesystem::create_directories(lab + "/site");
  std::filesystem::create_directories(lab + "/out");
  std::ofstream(lab + "/site/index.html") << "<p>";
  std::ofstream(lab + "/site/parts.js") << "'use strict';\nconst SDK_HUB=\"\";\nconst SDK_PARTS=[{\"key\":\"x\",\"q\":[{\"id\":\"A\"},{\"id\":\"B\"},{\"id\":\"C\"}]},{\"key\":\"y\",\"held\":1,\"q\":[{\"id\":\"A\"}]}];\n";
  std::ofstream(lab + "/in.json") << "{\"docs\":{\"answers/x.A\":{\"v\":\"1\"}}}";
  std::ofstream(lab + "/out/1.json") << "{\"path\":\"answers/x.B\",\"op\":\"set\",\"data\":{}}";
  check(row("design").left == 1 && row("design").fresh, "design picks: one open, the held part not asked (" + row("design").words + ")");
}

#ifdef FN_ENGINE
void hear(const std::string& out) {
  App a(out, songFile(out));
  for (int i = 0; i < 100; ++i) { a.settle(0.05); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
  auto& e = a.app->arrangement()->engine();
  a.app->frame().cmds.run("view.soundPicker");
  int heard = 0, total = 0;
  for (int round = 0; round < 2; ++round) {
    for (int i = 0; i < 20 && !st().end; ++i) {
      const auto t0 = std::chrono::steady_clock::now();
      auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
      while (!st().playing && secs() < 15) { a.settle(0.02); e.poll(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
      ++total;
      if (st().playing) ++heard;
      std::printf("     %-40s %s %5.0f ms\n", st().key.c_str(), st().playing ? "heard " : "SILENT", secs() * 1000);
      if (round == 0 && i == 1) { a.settle(.6); a.png("picker-sound.png"); }
      key(a, Key::Num2);
    }
    key(a, Key::Enter);
  }
  check(total > 30 && heard >= total - 2, std::to_string(heard) + " of " + std::to_string(total) + " sounds play");
}
#endif
}  // namespace

// Picks sent by themselves, against a stand-in server: what goes, when, and what is said when it cannot.
struct FakeHttp : fn::ai::Http {
  int status = 200;
  std::vector<fn::ai::HttpRequest>* got;
  explicit FakeHttp(std::vector<fn::ai::HttpRequest>* g) : got(g) {}
  fn::ai::HttpResponse send(const fn::ai::HttpRequest& r) override { got->push_back(r); return {status, "", "", {}}; }
};

void sending(const std::string& out) {
  const std::string dir = out + "/send";
  fs::remove_all(dir);
  fs::create_directories(dir);
  fn::frame::Prefs prefs(dir);
  std::vector<fn::ai::HttpRequest> got;
  auto http = std::make_unique<FakeHttp>(&got);
  FakeHttp* server = http.get();
  fn::rest::PickSend s(dir, prefs, std::move(http), std::make_unique<fn::ai::MemoryKeyStore>());
  std::string said;
  s.onProblem = [&](const std::string& p) { said = p; };
  s.tick(1000);
  check(!s.on() && said.empty(), "no key and no Link: silent");
  check(!s.setKey("nonsense"), "not a key");
  check(s.setKey("trig_abc123 sk-ant-test"), "key taken with its address");
  s.tick(1010);
  check(got.empty(), "nothing before a quiet minute");
  s.tick(1070);
  s.wait();
  check(got.size() == 1 && got[0].url.find("trig_abc123/fire") != std::string::npos && s.waiting() == 0, "the test line goes");
  prefs.set("picker.marks", fn::frame::Json(std::string("inst:saw/pad=2")));
  s.tick(1080);
  s.tick(1150);
  s.wait();
  check(got.size() == 2 && got[1].body.find("inst:saw/pad=2") != std::string::npos, "a sound rating goes by itself");
  server->status = 401;
  s.putByLab("{\"path\":\"duels/a\",\"op\":\"set\",\"data\":{\"pick\":\"A\"}}");
  s.tick(1300);
  s.wait();
  check(s.waiting() == 1 && said == "Picks are not sent: Claude key stopped working", "a refused key is said and the pick kept");
  server->status = 200;
  s.tick(2000);
  s.wait();
  check(s.waiting() == 0 && said.empty(), "and goes later, the notice gone");
}

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::string out = "soundpicker-out";
  bool engine = false;
  for (int i = 1; i < argc; ++i) {
    if (std::string(argv[i]) == "--out" && i + 1 < argc) out = argv[++i];
    else if (std::string(argv[i]) == "--engine") engine = true;
  }
  fs::remove_all(out + "/state");
  fs::create_directories(out + "/state");
  if (engine) {
#ifdef FN_ENGINE
    song::useThalamus(argv[0]);
    hear(out);
#else
    check(false, "--engine needs a build with FN_ENGINE");
#endif
  } else {
    run(out);
    picks(out);
    sending(out);
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
