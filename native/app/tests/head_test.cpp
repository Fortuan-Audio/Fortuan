// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: headphone correction in the whole app (docs/native-ui/headphones.md): the window, the published curves, the
// matching by ear, what is kept. With 421Thalamus on its null device, whose input is a cable from its output.
//   fortuan_native_head_test --out DIR [--theme NAME]     (exit 0 = every check passed)
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/head_fix.h"
#include "core/room_fix.h"
#include "core/sound_page.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "song/engine.h"

namespace fs = std::filesystem;
using namespace fn;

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
  std::atomic<bool> woken{false};
  void wakeFromThread() override { woken = true; }
};

struct App {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::string out;
  double now = 0;
  const bool real;
  const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  int drawn = 0;
  const int W = 1500, H = 1000;
  App(const std::string& o, const std::string& theme, bool realTime = false) : out(o), real(realTime) {
    host.dir = o + "/state";
    fs::create_directories(host.dir);
    app = std::make_unique<AppCore>(host, 0, false);
    if (!theme.empty()) app->frame().prefs.set("look.theme", frame::Json(theme));
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    settle(0.2);
    check(app->newSong(""), "a new song");
    app->showArrangement(true);
    app->showDevices(true);
    settle(0.4);
  }
  void frame() {
    if (real) {
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
      now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    } else now += 1 / 60.0;
    if (host.woken.exchange(false)) app->engineReady();
    if (!app->needsFrame(now)) return;
    ++drawn;
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now);
    app->frameDone({2.0, -1, 1000 / 60.0});
  }
  void settle(double s = 0.3) { until(nullptr, s); }
  void png(const std::string& n) {
    SkPixmap pm;
    SkFILEWStream f((out + "/" + n).c_str());
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  }
  void ev(PointerEvent::Kind k, SkPoint p, int button = 0, int clicks = 1, uint32_t mods = 0) {
    app->pointer({k, p.x(), p.y(), button, clicks, mods});
    settle(0.05);
  }
  void click(SkPoint p, int button = 0, int times = 1) {
    ev(PointerEvent::Move, p);
    for (int k = 1; k <= times; ++k) { ev(PointerEvent::Down, p, button, k); ev(PointerEvent::Up, p, button, k); }
    settle(0.2);
  }
  ui::View* in(ui::View* v, const std::string& label) {
    if (v->hidden()) return nullptr;
    if (v->describe() == label) return v;
    for (auto& k : v->children()) if (ui::View* r = in(k.get(), label)) return r;
    return nullptr;
  }
  ui::View* find(const std::string& label) {
    auto L = app->ui().layers();
    for (size_t i = L.size(); i-- > 0;) if (ui::View* r = in(L[i], label)) return r;
    return nullptr;
  }
  void run(const std::string& id) { app->frame().cmds.run(id); settle(0.4); }
  // playing, until `is` or so many seconds of the song have gone by
  bool until(const std::function<bool()>& is, double most) {
    for (const double end = now + most; now < end && !(is && is());) frame();
    return is && is();
  }
  bool said(const std::string& what) { return find(what) != nullptr; }
};
SkPoint mid(const SkRect& r) { return {r.centerX(), r.centerY()}; }
}  // namespace

int main(int argc, char** argv) {
  std::string out = "head-out", theme;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
    if (std::string(argv[i]) == "--theme") theme = argv[i + 1];
  }
  std::error_code ec;
  fs::remove_all(out + "/state", ec);
  fs::create_directories(out);
#if defined(FN_ENGINE)
  song::useThalamus();
  const bool engine = true;
#else
  const bool engine = false;
#endif
  {
    App a(out, theme, true);
    HeadFix& h = a.app->head();
    check(!h.set() && !h.heard(), "no headphones to begin with");
    check(h.catalog().size() > 5000, "the published curves are in the program  " + std::to_string(h.catalog().size()));
    for (const char* q : {"stax sr-l500", "dt990 pro 250", "ie 600 foam", "aeon flow closed"}) {
      const auto f = h.search(q, 6);
      check(!f.empty() && al::head::readBands(h.catalog()[(size_t)f[0]].bands).size() > 3, std::string(q) + " is found, with its curve" + (f.empty() ? "" : "  " + h.catalog()[(size_t)f[0]].name()));
    }
    a.run("head.correct");
    check(a.find("headphone curve") == nullptr, "the window opens on the search");
    a.png("head-1-find.png");
    if (engine) a.until([&] { return a.app->sound()->volume().name != "No output found"; }, 3);
    const auto f = h.search("sr-l500", 6);
    if (f.empty()) return 1;
    h.add(h.catalog()[(size_t)f[0]]);
    a.settle(0.6);
    check(h.on() && h.heard() && a.find("headphone curve"), "picked: on, heard, its curve shown");
    a.png("head-2-model.png");
    check(!h.begin(true).empty(), "speakers come after headphones");
    check(h.begin(false).empty() && h.matching(), "matching on headphones begins");
    a.settle(0.5);
    a.png("head-3-matching.png");
    if (engine) {
      RoomFix& r = a.app->room();
      r.listen(true);
      double top = -120;
      a.until([&] { if (r.live().step == "listen") top = std::max(top, r.live().peak); return false; }, 3);
      check(top > -45 && top < -10, "the noise plays at a safe level  " + std::to_string(top));
      r.listen(false);
    }
    const double was = h.gain();
    a.click(mid(a.find("Quieter")->winRect()));
    check(h.gain() == was - 1, "Quieter takes 1 dB off");
    for (int i = 0; i < HeadFix::steps(); ++i) {
      h.nudge((h.band() == 6 ? 4 : 0) - h.gain());  // 4 kHz wants 4 dB more, everything else none
      h.same();
    }
    a.settle(0.4);
    check(!h.matching() && h.set()->ears.rounds == 1, "nine answers make a round");
    check(std::fabs(al::head::curveDb(h.fullCurve(), 4000) - al::head::curveDb(h.modelCurve(), 4000)) > 0.5, "and it shows in the curve");
    check(h.begin(true).empty(), "then on speakers");
    for (int i = 0; i < HeadFix::steps(); ++i) h.nudge(-h.gain()), h.same();
    check(h.set()->speakers.rounds == 1, "a round on speakers");
    h.setAmount(0.5);
    a.settle(0.4);
    a.png("head-4-matched.png");
    check(a.find("Match on headphones") != nullptr, "back to the curve");
    // a microphone at the ear: headphones and speakers, one sweep each. On the null device both come back the same: nothing to add
    if (engine) {
      for (int sp = 0; sp < 2; ++sp) {
        check(h.measure(0, sp).empty() && h.measuring(), sp ? "speakers are measured" : "headphones are measured");
        a.until([&] { return !h.measuring(); }, 15);
        check(!h.measuring() && h.measureTrouble().empty() && (sp ? h.set()->lav.hasSpeakers[0] : h.set()->lav.hasPhones[0]), "and the sweep is heard  " + h.measureTrouble());
      }
      double most = 0;
      for (double d : h.set()->lav.wanted()) most = std::max(most, std::fabs(d));
      check(h.set()->lav.ready() && most < 1, "the same both times adds nothing  " + std::to_string(most));
      h.clearMeasures();
    }
    // and as the engine would answer: speakers 4 dB stronger at 2 kHz
    const auto answer = [&](bool speakers) {
      std::string db;
      for (int k = 0; k < al::room::kPoints; ++k) db += (k ? "," : "") + std::string(speakers && std::fabs(std::log2(al::room::pointHz(k) / 2000)) < 0.4 ? "-16" : "-20");
      check(h.measure(1, speakers).empty(), "a sweep for the right ear");
      h.event(frame::Json::parse("{\"ev\":\"roomsweep\",\"ok\":true,\"side\":[{\"db\":[" + db + "]},{\"db\":[" + db + "]}]}"));
    };
    answer(false);
    answer(true);
    check(h.set()->lav.ready() && std::fabs(al::head::curveDb(h.fullCurve(), 2000) - al::head::curveDb(h.modelCurve(), 2000) - 2) < 0.7, "what the microphone heard is in the curve, at half for Amount 0.5");
    a.click(mid(a.find("Measure with lavalier mic")->winRect()));
    a.settle(0.3);
    a.png("head-5-mic.png");
    // crossfeed, and the fair comparison
    h.setWithout(true);
    a.settle(0.3);
    check(h.without() && a.find("Hear with") && h.heard(), "without: flat, but turned down to the same loudness");
    a.click(mid(a.find("Hear with")->winRect()));
    check(!h.without() && a.find("Hear without"), "and back with one click");
    h.setOn(false);
    check(!h.heard(), "off: nothing is changed");
    h.setCross(true);
    a.settle(0.4);
    check(h.heard() && h.canCompare(), "crossfeed is heard without the correction too");
    a.png("head-6-cross.png");
    bool shown = false;
    std::function<void(ui::View*)> ticks = [&](ui::View* v) { if (v->tip.rfind("A little of each side", 0) == 0) shown = static_cast<ui::Toggle*>(v)->on(); for (auto& k : v->children()) ticks(k.get()); };
    for (ui::View* l : a.app->ui().layers()) ticks(l);
    check(shown, "its tick in the window follows the setting");
    a.app->frame().prefs.set("audio.bitPerfect", frame::Json(true));
    check(!h.heard() && !h.why().empty(), "not while Bit-perfect is on");
    a.app->frame().prefs.set("audio.bitPerfect", frame::Json(false));
    h.setFeed(0.5);
    check(h.heard(), "and again after it");
    if (engine) {
      for (const char* bad : {"0.6", "-1"}) {
        std::string said;
        a.app->arrangement()->engine().send(std::string("{\"cmd\":\"headeq\",\"cross\":") + bad + "}", [&](const std::string& s) { said = s; });
        a.until([&] { return !said.empty(); }, 3);
        check(said.find("\"ok\":false") != std::string::npos, std::string("the engine refuses crossfeed ") + bad);
      }
      std::string said;
      a.app->arrangement()->engine().send("{\"cmd\":\"headeq\",\"cross\":0.2}", [&](const std::string& s) { said = s; });
      a.until([&] { return !said.empty(); }, 3);
      check(said.find("\"ok\":true") != std::string::npos, "and takes 0.2");
    }
    h.setWithout(true);
    a.run("head.correct");
    check(!h.without() && h.set()->feed == 0.5, "the comparison ends with the window");
    a.run("head.correct");
    h.setCross(false);
    check(!h.heard(), "all off: nothing is changed");
    h.setOn(true);
    a.run("head.correct");
    check(!a.find("headphone curve"), "the command shuts the window");
  }
  {
    App a(out, theme, true);
    HeadFix& h = a.app->head();
    a.until([&] { return h.heard(); }, 3);
    check(h.set() && h.set()->amount == 0.5 && h.set()->feed == 0.5 && h.set()->ears.rounds == 1 && h.set()->speakers.rounds == 1 && h.set()->lav.ready(), "the next start knows the headphones and the matches");
    check(h.heard(), "and they are heard again");
    h.remove();
    check(!h.set() && !h.heard(), "removed: nothing is left of it");
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
