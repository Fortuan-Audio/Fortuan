// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NBM): headless check of the benchmark B1 run on the test clock (no sound, CPU raster).
//   fortuan_native_bench_test --out DIR [--size light|normal|heavy|all] [--scale 0.1] [--engine 1]
// --engine 1: the real 421Thalamus and the wall clock at 60 frames a second, so the report's numbers are measured ones
// (task SPB; the null sound device on Linux, FN_LOOKAHEAD_MS=0 = without look-ahead).
// Opens the web-made B1 songs, runs every native step (shortened by --scale), writes the report and checks its parts.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "arrange/polyline.h"
#include "bench/b1.h"
#include "core/app_core.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"

#include "tests/gpu_context.h"

namespace fs = std::filesystem;
using namespace fn;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string clip, dir;
  bool quitAsked = false;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override { quitAsked = true; }
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backend = "CPU raster";
  std::string backendName() override { return backend; }
  double hz = 60;
  double displayHz() override { return hz; }
};
}  // namespace

int main(int argc, char** argv) {
  std::string out = "bench-out", size = "light";
  double scale = 0.1, slow = 0, shotAt = 0, hz = 60, zoom = 0;
  bool hud = false, gpu = false;
  int W = 1280, H = 800;
  bool real = false;
  for (int i = 1; i + 1 < argc; ++i) {
    std::string a = argv[i];
    if (a == "--out") out = argv[i + 1];
    if (a == "--size") size = argv[i + 1];
    if (a == "--engine") real = std::string(argv[i + 1]) == "1";
    if (a == "--scale") scale = std::atof(argv[i + 1]);
    if (a == "--shot") shotAt = std::atof(argv[i + 1]);  // a picture of the window at this many seconds
    if (a == "--slow") slow = std::atof(argv[i + 1]);  // print every frame that took this many ms or more, split in step and draw
    if (a == "--width") W = std::atoi(argv[i + 1]);
    if (a == "--height") H = std::atoi(argv[i + 1]);
    if (a == "--zoom") zoom = std::atof(argv[i + 1]);  // the interface size (1.85 = 185 %)
    if (a == "--gpu") gpu = std::string(argv[i + 1]) == "1";  // Skia's GPU backend instead of CPU raster (needs FN_BENCH_GL)
    if (a == "--hud") hud = std::string(argv[i + 1]) == "1";  // with the frame-rate read-out on the screen
    if (a == "--hz") hz = std::clamp(std::atof(argv[i + 1]), 10.0, 480.0);  // the display's rate (60): 240 shows what a fast display is given
  }
  fs::create_directories(out + "/settings");
  TestHost host;
  host.dir = out + "/settings";
  host.hz = hz;
#ifdef FN_ENGINE
  if (real) song::useThalamus();
#endif
  auto app = std::make_unique<AppCore>(host, 200, false);
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
#ifdef FN_BENCH_GL
  sk_sp<GrDirectContext> ctx = gpu ? makeGpu() : nullptr;
  if (gpu) {
    check(ctx != nullptr, "a GPU context over EGL");
    if (ctx) surf = SkSurfaces::RenderTarget(ctx.get(), skgpu::Budgeted::kNo, SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
    if (!surf) return 1;
    host.backend = "GPU backend on llvmpipe";
  }
#else
  if (gpu) { std::printf("--gpu needs a build with -DFN_BENCH_GL=ON\n"); return 1; }
#endif
  if (zoom > 0) app->ui().setZoom((float)zoom);
  if (hud) app->frame().prefs.set("performance.hud", frame::Json(true));
  check(!bench::B1Runner::songDir().empty(), "B1 songs found: " + bench::B1Runner::songDir());
  bench::B1Runner& b = app->bench();
  b.stepScale = scale;
  b.outDirOverride = out;
  int mixerStarts = 0, mixerFrames = 0;
  b.port("mixer", {[&] { ++mixerStarts; }, [&](double) { ++mixerFrames; }, nullptr});  // how a later stage plugs in its step
  std::vector<bool> silent;
  b.silent = [&](bool on) { silent.push_back(on); };
  b.start(size, false, true);
  check(silent == std::vector<bool>{true}, "the test makes no sound from its start on");
  double now = 0;
  int frames = 0;
  using clk = std::chrono::steady_clock;
  const auto start = clk::now();
  auto secs = [&] { return std::chrono::duration<double>(clk::now() - start).count(); };
  double lastFrame = 0;
  while ((b.running() || frames < 5) && now < 900) {
    if (real) {  // the display's next frame on the wall clock (a late frame waits for the one after it, as a display does)
      const double next = std::floor(secs() * hz + 1) / hz;
      std::this_thread::sleep_until(start + std::chrono::duration_cast<clk::duration>(std::chrono::duration<double>(next)));
      now = next;
    } else {
      now += 1 / hz;
    }
    if (!app->needsFrame(now)) continue;
    const double t0 = secs();
    if (app->prepare(W, H, 1, now)) {
      const double t1 = secs();
      app->draw(surf->getCanvas(), W, H, 1, now);
      const double t2 = secs();
#ifdef FN_BENCH_GL
      if (ctx) ctx->flushAndSubmit(surf.get(), GrSyncCpu::kNo);
#endif
      const double t3 = secs();
      if (slow > 0 && (t3 - t0) * 1000 >= slow)
        std::printf("slow frame at %.2f s: step %.1f ms (ticks %.1f, layout %.1f), draw %.1f ms (paint %.2f), flush %.2f ms, redrawn %.0f %% in %d areas\n", now, (t1 - t0) * 1000,
                    app->ui().stats().tickMs, app->ui().stats().layoutMs, (t2 - t1) * 1000, app->ui().stats().paintMs, (t3 - t2) * 1000, app->ui().stats().dirtyShare * 100, app->ui().stats().dirtyRects);
      app->frameDone({real || slow > 0 ? (secs() - t0) * 1000 : 1.5, 0.8, real ? (now - lastFrame) * 1000 : 1000 / hz});
    } else if (slow > 0 && (secs() - t0) * 1000 >= slow) {
      std::printf("slow step at %.2f s (nothing drawn): %.1f ms\n", now, (secs() - t0) * 1000);
    }
    lastFrame = now;
    ++frames;
    if (shotAt > 0 && now >= shotAt) {
      shotAt = 0;
      SkPixmap pm;
      if (surf->peekPixels(&pm)) { SkFILEWStream f((out + "/shot.png").c_str()); SkPngEncoder::Encode(&f, pm, {}); }
    }
  }
  std::printf("whole-window layouts: %llu in %d frames\n", (unsigned long long)app->ui().stats().layouts, frames);
  check(!b.running(), "the run ends by itself");
  check(host.quitAsked, "--bench-quit quits after the run");
  const auto& R = b.results();
  size_t want = size == "all" ? 3 : 1;
  check(R.size() == want, "one result per size");
  for (auto& r : R) {
    check(r.error.empty(), r.size + ": no error " + r.error);
    check(r.tracks == (r.size == "light" ? 8 : r.size == "normal" ? 24 : 64), r.size + ": track count " + std::to_string(r.tracks));
    int ran = 0, skipped = 0;
    for (auto& s : r.steps) (s.skipped.empty() ? ran : skipped)++;
    check(ran == 5 && skipped == 7, r.size + ": 5 steps ran (play, mixer via its port, scroll, idle, mute/solo), 7 not ported yet: " + std::to_string(ran) + "/" + std::to_string(skipped));
    for (auto& s : r.steps)
      if (s.skipped.empty() && s.key != "idle") check(s.frames + s.same > 10 && s.fps > (real ? 5 : 20), r.size + " " + s.key + ": frames drawn " + std::to_string(s.frames));
    for (auto& s : r.steps)
      if (s.key == "idle") check(s.frames - s.copyOnly <= 6, r.size + ": idle redraws (almost) nothing: " + std::to_string(s.frames - s.copyOnly) +
                                 " frames with changes (" + std::to_string(s.copyOnly) + " copy-only: the run's own wake for the step end keeps the clock)");
  }
  // after the run: the song is open and stopped, nothing changes -> after a second no frame at all (no pending wakes)
  int late = 0;
  for (double end = now + 8; now < end;) {  // the "Benchmark done" notification shows 4 s
    now += 1 / 60.0;
    if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W, H, 1, now); app->frameDone({1.5, 0.8, 1000 / 60.0}); if (now > end - 2) ++late; }
  }
  check(silent == std::vector<bool>({true, false}), "the sound is back a moment after the end");
  const std::string clip = host.clip, full = b.lastReport();
  {  // Escape ends it at any time, and the heat test (Fortuan OS) reads what fortuan-pace wrote
    silent.clear();
    host.quitAsked = false;
    b.start("heat", false, false);
    const double from = now;
    auto go = [&](double s) { for (const double e = now + s; now < e;) { now += 1 / 60.0; if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W, H, 1, now); app->frameDone({1.5, 0.8, 1000 / 60.0}); } if (real) std::this_thread::sleep_for(std::chrono::milliseconds(16)); } };
    while (!app->arrangement()->playing() && now < from + 60) go(0.1);
    check(b.running() && app->arrangement()->playing(), "the heat test plays its song");
    KeyEvent k;
    k.key = Key::Escape; k.down = true;
    app->key(k);
    check(!b.running() && !app->arrangement()->playing() && silent == std::vector<bool>{true}, "Escape: it ends at once, the song stands");
    go(4);
    check(silent == std::vector<bool>({true, false}), "and once the last reverb is gone the sound is as before");
    check(b.results().size() == 1 && b.results()[0].size == "heat" && !b.results()[0].steps.empty() && b.lastReport().find("== HEAT") != std::string::npos, "what it had measured is in a report");
    const bench::Heat h0 = bench::parseHeat("secs 10\ncpu_j 100\ngpu_j 50\nbattery_j -1\ngpu_busy_s 60\ncpu_mhz_s 8000\ngpu_mhz_s 9070\ninterrupts 1000\nidle_us 1000\ndeep_us 100\nslowed 2\ncpu_c 60\nfan 2100\nset full auto\n");
    const bench::Heat h1 = bench::parseHeat("secs 20\ncpu_j 250\ngpu_j 154\nbattery_j -1\ngpu_busy_s 110\ncpu_mhz_s 38000\ngpu_mhz_s 18140\ninterrupts 6000\nidle_us 3000\ndeep_us 1600\nslowed 3\ncpu_c 71\nfan 2400\nset full auto\n");
    const bench::HeatStep d = bench::between(h0, h1);
    check(d.cpuW == 15 && std::fabs(d.gpuW - 10.4) < 1e-9 && d.batteryW < 0 && d.cpuMhz == 3000 && d.gpuMhz == 907 && d.interrupts == 500 && d.deep == 75 && d.slowed == 1 && d.cpuC == 71 && d.fan == 2400 && h1.set == "full auto",
          "watts, clocks and the rest between two readings");
    check(bench::between(bench::Heat{}, h1).secs == 0, "no readings, no numbers");
    go(3);
  }
  {  // the dropout test: 64, 128 and 256 samples in turn, and the buffer is as before however it ends
    using bench::DropRow;
    auto says = [](std::vector<DropRow> v) { return bench::dropVerdict(v); };
    check(says({{64, 64, 48000, 30, 20, 3}, {128, 128, 48000, 30, 20, 0}, {256, 256, 48000, 30, 20, 0}}) == "Safe at 128 samples (2.7 ms)", "the smallest size with nothing late");
    check(says({{64, 64, 48000, 30, 20, 0}, {128, 128, 48000, 30, 20, 1}, {256, 256, 48000, 30, 20, 0}}) == "Safe at 256 samples (5.3 ms)", "a small one is not safe when a larger one was late");
    check(says({{64, 64, 48000, 30, 20, 0}, {128, 0, 0, 0, 0, -1}}) == "Safe at 64 samples (1.3 ms)", "a size that was not counted says nothing");
    check(says({{64, 64, 48000, 30, 20, 9}, {256, 256, 48000, 30, 20, 2}}).rfind("Late sound at 256", 0) == 0 && says({}) == "No sound card was measured", "nothing safe, nothing measured");
    std::vector<int> asked;
    auto opens = b.bufferChanged;
    b.bufferChanged = [&] { asked.push_back(b.buffer()); if (opens) opens(); };
    const std::string set = app->frame().prefs.text("audio.buffer");
    auto go = [&](double s) { for (const double e = now + s; now < e;) { now += 1 / 60.0; if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W, H, 1, now); app->frameDone({1.5, 0.8, 1000 / 60.0}); } if (real) std::this_thread::sleep_for(std::chrono::milliseconds(16)); } };
    b.start("drop", false, false);
    const double from = now;
    while (b.running() && now < from + 200) go(0.1);
    check(!b.running() && asked == std::vector<int>({64, 128, 256, 0}), "the dropout test asks for 64, 128, 256 samples, then for the buffer in Settings");
    check(app->frame().prefs.text("audio.buffer") == set, "Settings are untouched");
    const auto& R = b.results();
    check(R.size() == 1 && R[0].steps.size() == 6 && b.lastReport().find("== DROPOUTS") != std::string::npos, "six steps and a report");
    if (real && R.size() == 1) for (auto& s : R[0].steps) check(s.drop.late >= 0 && s.drop.got == s.drop.asked && s.drop.secs > 0, s.name + ": counted, the card took " + std::to_string(s.drop.got) + ", late " + std::to_string(s.drop.late));
    for (ui::View* l : app->ui().layers()) app->ui().closeLayer(l);
    go(3.5);
    asked.clear();
    b.start("drop", false, false);
    while (asked.empty() && now < from + 300) go(0.1);
    b.stopRun();
    check(asked == std::vector<int>({64, 0}), "stopped in the middle: the buffer is as before");
    go(4);
  }
  late = 0;
  for (double end = now + 4; now < end;) {
    now += 1 / 60.0;
    if (app->needsFrame(now)) { app->draw(surf->getCanvas(), W, H, 1, now); app->frameDone({1.5, 0.8, 1000 / 60.0}); if (now > end - 2) ++late; }
  }
  check(late == 0, "stopped and unchanged: zero frames once the done notification has gone (" + std::to_string(late) + ")");
  {  // the window's beat: every frame of a 60 Hz display, every fourth of a 240 Hz one, and one answer per frame
    ui::Window& w = app->ui();
    int at60 = 0, at240 = 0, twice = 0;
    double t = now + 1;
    for (int i = 0; i < 60; ++i, t += 1 / 60.0) at60 += w.beat(t);
    for (int i = 0; i < 240; ++i, t += 1 / 240.0) { const bool b1 = w.beat(t); at240 += b1; twice += w.beat(t) == b1; }
    check(at60 == 60 && at240 >= 59 && at240 <= 61 && twice == 240,
          "the beat: 60 of 60 frames at 60 Hz, a quarter at 240 Hz, the same answer within a frame (" + std::to_string(at60) + ", " + std::to_string(at240) + ")");
    check(w.nextBeat() > t - 1 / 60.0 && w.nextBeat() <= t + 1 / 60.0, "the next beat is within a 60th of a second");
  }
  check(mixerStarts == (int)want && mixerFrames > 5, "a port's start and each run in its step");
  auto frame = [&](SkSurface* to, int w, int h) {
    now += 1 / 60.0;
    if (!app->needsFrame(now) || !app->prepare(w, h, 1, now)) return false;
    app->draw(to->getCanvas(), w, h, 1, now);
    app->frameDone({1.5, 0.8, 1000 / 60.0});
    return true;
  };
  {  // many changed areas in one frame stay apart (until 24 Dec 2026 more than 24 became one box over all of them)
    ui::Window& w = app->ui();
    for (int i = 0; i < 3; ++i) frame(surf.get(), W, H);
    const float ww = w.size().width(), hh = w.size().height();
    for (int r = 0; r < 5; ++r)
      for (int c = 0; c < 6; ++c) w.invalidateWin(SkRect::MakeXYWH(20 + c * (ww - 60) / 6, 70 + r * (hh * 0.45f) / 5, 6, 6));
    const bool drew = frame(surf.get(), W, H);
    const ui::DrawStats& d = w.stats();
    check(drew && d.dirtyRects >= 2 && d.dirtyRects <= 24 && d.dirtyShare < 0.2,
          "30 small changed areas all over the window: redrawn as " + std::to_string(d.dirtyRects) + " areas, " + std::to_string((int)std::lround(d.dirtyShare * 100)) + " % of the window (not the whole of it)");
  }
  {  // the cheap line and shape (arrange/polyline.h) look like the stroked and filled path they stand in for
    auto draw = [](bool cheap, float sc, bool fill) {
      auto sf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(620, 150, SkColorSpace::MakeSRGB()));
      SkCanvas* c = sf->getCanvas();
      c->clear(0xff000000);
      c->scale(sc, sc);
      std::vector<SkPoint> pts;
      for (int i = 0; i < 300; ++i) pts.push_back({i + 0.5f, 35 + 20 * std::sin(i * 0.05f) + 9 * std::sin(i * 0.9f) * std::exp(-i / 150.f) + (i % 97 == 0 ? -12.f : 0.f)});
      if (cheap) {
        if (fill) ui::areaUnder(c, pts.data(), pts.size(), 70, [](float) { return (SkColor)0xffffffff; });
        else ui::polyline(c, pts, 1, 0xffffffff);
      } else {
        SkPathBuilder pb;
        pb.moveTo(pts[0]);
        for (size_t i = 1; i < pts.size(); ++i) pb.lineTo(pts[i]);
        SkPaint p;
        p.setColor(0xffffffff);
        p.setAntiAlias(true);
        if (fill) { pb.lineTo(pts.back().x(), 70); pb.lineTo(pts[0].x(), 70); pb.close(); }
        else { p.setStroke(true); p.setStrokeWidth(1); }
        c->drawPath(pb.detach(), p);
      }
      SkPixmap pm;
      sf->peekPixels(&pm);
      std::vector<int> v((size_t)pm.width() * pm.height());
      for (int y = 0; y < pm.height(); ++y) for (int x = 0; x < pm.width(); ++x) v[(size_t)y * pm.width() + x] = SkColorGetG(pm.getColor(x, y));
      return v;
    };
    for (bool fill : {false, true})
      for (float sc : {1.f, 1.85f}) {
        const std::vector<int> a = draw(false, sc, fill), b = draw(true, sc, fill);
        double sa = 0, sb = 0, diff = 0;
        for (size_t i = 0; i < a.size(); ++i) { sa += a[i]; sb += b[i]; diff += std::abs(a[i] - b[i]); }
        char t[160];
        std::snprintf(t, sizeof t, "the cheap %s at %.0f %%: as much light as the path's (%.3f of it), %.2f of 255 apart per pixel", fill ? "shape" : "line", sc * 100, sb / std::max(1.0, sa), diff / a.size());
        // (the line through a sharp zigzag is a little lighter or darker than the path: where it folds over itself the
        // band is drawn twice, and a needle's tip is cut shorter)
        check(sa > 0 && sb / sa > 0.85 && sb / sa < 1.15 && diff / a.size() < 1.5, t);
      }
  }
  {  // the round pen (ui::LineMesh::pen, the sung pitch): the path's light and, unlike the mitred band, its corners
    auto draw = [](bool cheap, float sc) {
      auto sf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(620, 150, SkColorSpace::MakeSRGB()));
      SkCanvas* c = sf->getCanvas();
      c->clear(0xff000000);
      c->scale(sc, sc);
      std::vector<std::vector<SkPoint>> lines(1);
      for (int i = 0; i < 60; ++i) {
        if (i % 20 == 19) lines.emplace_back();  // a breath
        lines.back().push_back({8 + i * 5.f, 40 + 18 * std::sin(i * 0.5f) + (i % 7 == 0 ? -16.f : 0.f)});
      }
      lines.push_back({{310, 20}});  // one point alone: a dot
      if (cheap) {
        ui::LineMesh mesh(c, 3);
        for (const auto& l : lines) mesh.pen(l.data(), l.size(), 0xffffffff);
      } else {
        SkPathBuilder pb;
        for (const auto& l : lines) { pb.moveTo(l[0]); for (const SkPoint& p : l) pb.lineTo(p); }
        SkPaint p;
        p.setColor(0xffffffff);
        p.setAntiAlias(true);
        p.setStroke(true);
        p.setStrokeWidth(3);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setStrokeJoin(SkPaint::kRound_Join);
        c->drawPath(pb.detach(), p);
      }
      SkPixmap pm;
      sf->peekPixels(&pm);
      std::vector<int> v;
      for (int y = 0; y < pm.height(); ++y) for (int x = 0; x < pm.width(); ++x) v.push_back(SkColorGetG(pm.getColor(x, y)));
      return v;
    };
    for (float sc : {1.f, 1.85f}) {
      const std::vector<int> a = draw(false, sc), b = draw(true, sc);
      double sa = 0, sb = 0;
      size_t off = 0, lit = 0;
      for (size_t i = 0; i < a.size(); ++i) { sa += a[i]; sb += b[i]; off += std::abs(a[i] - b[i]) > 96; lit += a[i] > 0; }
      char t[160];
      std::snprintf(t, sizeof t, "the round pen at %.0f %%: %.3f of the path's light, %zu of its %zu pixels clearly different", sc * 100, sb / std::max(1.0, sa), off, lit);
      check(sa > 0 && sb / sa > 0.96 && sb / sa < 1.04 && off * 200 < lit, t);
    }
  }
  {  // The transport bar's middle gap at an interface size that is no whole number of pixels (185 %, the Mac mini's): it
     // went back and forth by a point for ever, a window layout and a redraw of the bar in every frame (24 Dec 2026).
    const int W2 = 3722, H2 = 2054;
    auto big = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W2, H2, SkColorSpace::MakeSRGB()));
    app->ui().setZoom(1.85f);
    uint64_t at20 = 0;
    int drawn = 0;
    for (int i = 0; i < 40; ++i) {
      if (i == 20) at20 = app->ui().stats().layouts;
      if (frame(big.get(), W2, H2) && i >= 20) ++drawn;
    }
    check(app->ui().stats().layouts == at20 && drawn == 0,
          "185 % interface size, nothing touched: no window layout and no frame after the first ones (" + std::to_string(app->ui().stats().layouts - at20) + " layouts, " + std::to_string(drawn) + " frames in 20)");
    app->ui().setZoom(1);
  }
  std::string rep = b.lastReport();
  std::printf("\n%s\n", rep.c_str());
  check(rep.find("FORTUAN NATIVE BENCHMARK B1") == 0, "report header");
  check(rep.find("== STEPS") != std::string::npos && rep.find("== NATIVE vs WEB") != std::string::npos, "report: steps and side by side");
  check(rep.find("not in the native app yet") != std::string::npos, "report lists the skipped steps");
  check(rep.find("\nscreen: look ") != std::string::npos && rep.find("Mixer ") != std::string::npos, "report says what was on the screen");
  check(rep.find("== WHERE THE UI TIME WENT") != std::string::npos && rep.find("== LONGEST FRAMES") != std::string::npos && rep.find(" = ticks ") != std::string::npos,
        "report: where the UI time went, and the longest frames with their parts");
  check(rep.find("== WHAT WAS REDRAWN MOST") != std::string::npos && rep.find(" % of window  paint ") != std::string::npos,
        "report: what was redrawn most, by area");
  check(rep.find("\n                  asked by: ") != std::string::npos, "report: which parts of the window asked for those redraws");
#if !defined(_WIN32)
  check(rep.find(" · busy before ") != std::string::npos, "report: the UI thread's own work between two frames, in the longest frames");
#endif
  check((rep.find(" · frame-rate read-out on") != std::string::npos) == hud, "report says when the frame-rate read-out was on");
  {
    const std::string v = app->frame().info.product;
    check(!v.empty() && rep.find("Fortuan Native " + v) != std::string::npos && b.lastReportPath().find("B1 " + v + " ") != std::string::npos,
          "report and its file name the version Fortuan shows (" + v + ")");
  }
  check(!clip.empty() && clip == full, "the last report is on the clipboard");
  check(fs::exists(b.lastReportPath()), "report file written: " + b.lastReportPath());
  std::printf("%s: %d failed\n", gFails ? "FAIL" : "PASS", gFails);
  return gFails ? 1 : 0;
}
