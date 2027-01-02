// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the song slides while it scrolls (arrange/timeline_slide.cpp). Two apps do the same on the test clock, one draws
// every frame whole as before: at rest both windows are the same pixel for pixel, on the way they show the same, and it says what
// a frame takes in each.
//   fortuan_native_slide_test --out DIR [--song FILE] [--size normal] [--width 1280 --height 800] [--zoom 1] [--gpu 1] [--frames 60] [--parts 1] [--only zoomed] [--depth 1: with the 3D look]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <ctime>
#include <functional>
#include <map>
#include <string>
#include <vector>
#ifdef __linux__
#include <dlfcn.h>
#endif

#include "arrange/arrange.h"
#include "bench/b1.h"
#include "core/app_core.h"
#include "core/ui/relief.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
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
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string& s) override { clip = s; }
  std::string clipboardText() override { return clip; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "test"; }
  double displayHz() override { return 60; }
};
double cpuMs() {  // what this thread worked, without what it waited for
#ifdef CLOCK_THREAD_CPUTIME_ID
  timespec t{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
#else
  return 1e3 * (double)std::clock() / CLOCKS_PER_SEC;
#endif
}
struct Side {
  std::map<std::string, double> parts;  // ms of painting, by kind of part
  std::string part;
  double since = 0;
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::vector<double> ms, tick, lay, paint, flush;
  void clear() { for (auto* v : {&ms, &tick, &lay, &paint, &flush}) v->clear(); }
  ui::ArrangeScreen* a() const { return app->arrangement(); }
};
double pct(std::vector<double> v, double q) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[std::min(v.size() - 1, (size_t)(q * (double)v.size()))];
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "slide-out", size = "normal", song, only;
  int W = 1280, H = 800, N = 60;
  float zoom = 1;
  bool gpu = false, byPart = false, depth = false;
  for (int i = 1; i + 1 < argc; ++i) {
    const std::string a = argv[i], v = argv[i + 1];
    if (a == "--out") out = v;
    if (a == "--size") size = v;
    if (a == "--song") song = v;
    if (a == "--width") W = std::atoi(v.c_str());
    if (a == "--height") H = std::atoi(v.c_str());
    if (a == "--zoom") zoom = (float)std::atof(v.c_str());
    if (a == "--only") only = v;
    if (a == "--parts") byPart = v == "1";
    if (a == "--depth") depth = v == "1";
    if (a == "--gpu") gpu = v == "1";
    if (a == "--frames") N = std::atoi(v.c_str());
  }
  if (song.empty()) song = bench::B1Runner::songDir() + "/bench-B1-" + size + ".421";
  const SkImageInfo info = SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB());
#ifdef FN_BENCH_GL
  sk_sp<GrDirectContext> ctx = gpu ? makeGpu() : nullptr;
  if (ctx) ctx->setResourceCacheLimit(512u << 20);  // room for both windows, as each has of its own in the app
  if (gpu && !ctx) { check(false, "a GPU context over EGL"); return 1; }
#else
  if (gpu) { std::printf("--gpu needs a build with -DFN_BENCH_GL=ON\n"); return 1; }
#endif
  Side side[2];  // 0 = every frame whole, 1 = slides
  double now = 0;
  using clk = std::chrono::steady_clock;
  auto frame = [&](Side& s, bool on) {
    ui::ArrTimeline::slides = on;
    if (!s.app->needsFrame(now)) return;
    const auto t0 = clk::now();
    if (s.app->prepare(W, H, 1, now)) {
      if (byPart) {
        s.part = "(begin)";
        s.since = cpuMs();
        s.app->ui().onPaint = [&s](const ui::View* v) {
          const double t = cpuMs();
          s.parts[s.part] += t - s.since;
          s.part = "(layer)";
          if (v) {  // the kind of part: the name of its table of functions
            s.part = "?";
#ifdef __linux__
            Dl_info d{};
            if (dladdr(*(void* const*)v, &d) && d.dli_sname) s.part = d.dli_sname;
            else { char b[32]; std::snprintf(b, sizeof b, "%zx", (size_t)*(char* const*)v - (size_t)d.dli_fbase); s.part = b; }
#endif
          }
          s.since = cpuMs();
        };
      }
      s.app->draw(s.surf->getCanvas(), W, H, 1, now);
      const double t1 = cpuMs();
      if (byPart) { s.parts[s.part] += t1 - s.since; s.app->ui().onPaint = nullptr; }
#ifdef FN_BENCH_GL
      if (ctx) ctx->flushAndSubmit(s.surf.get(), GrSyncCpu::kYes);
#endif
      s.ms.push_back(std::chrono::duration<double, std::milli>(clk::now() - t0).count());
      s.flush.push_back(cpuMs() - t1);
      const ui::DrawStats& d = s.app->ui().stats();
      s.tick.push_back(d.tickMs);
      s.lay.push_back(d.layoutMs);
      s.paint.push_back(d.paintMs);
      s.app->frameDone({1.5, 0.5, 1000 / 60.0});
    }
  };
  auto both = [&](const std::function<void(ui::ArrangeScreen*)>& act = {}) {
    now += 1 / 60.0;
    for (int i : {0, 1}) {
      ui::ArrTimeline::slides = i == 1;
      if (act) act(side[i].a());
      frame(side[i], i == 1);
    }
  };
  for (int i : {0, 1}) {
    Side& s = side[i];
    s.host.dir = out + "/settings" + std::to_string(i);
    fs::remove_all(s.host.dir);
    fs::create_directories(s.host.dir);
    s.app = std::make_unique<AppCore>(s.host, 200, false);
#ifdef FN_BENCH_GL
    if (ctx) s.surf = SkSurfaces::RenderTarget(ctx.get(), skgpu::Budgeted::kNo, info);
#endif
    if (!s.surf) s.surf = SkSurfaces::Raster(info);
    s.app->ui().setZoom(zoom);
  }
  both();
  for (Side& s : side) {
    for (ui::View* l : s.app->ui().layers()) s.app->ui().closeLayer(l);
    check(s.app->openSong(song), "the song opens");
    s.app->showArrangement(true);
  }
  ui::ReliefCanvas::on = depth;  // as the setting does
  for (Side& s : side) s.app->ui().invalidateAll();
  auto settle = [&](double secs) { for (const double end = now + secs; now < end;) both(); };
  settle(8);
  auto of = [&](const ui::View* v) {  // where a part of the window lies, in pixels
    const SkRect r = v->winRect();
    SkIRect q = SkRect::MakeLTRB(r.left() * zoom, r.top() * zoom, r.right() * zoom, r.bottom() * zoom).roundOut();
    return q.intersect(SkIRect::MakeWH(W, H)) ? q : SkIRect::MakeEmpty();
  };
  auto differ = [&](const std::string& name, int& most) {  // pixels that differ, and those that differ by more than 24 steps
    SkBitmap b[2];
    for (int i : {0, 1}) { b[i].allocPixels(info); side[i].surf->readPixels(b[i], 0, 0); }
    int n = 0, step = 0;
    most = 0;
    SkIRect at = SkIRect::MakeEmpty(), any = at;
    const SkIRect in = of(side[1].a()->timeline());
    for (int y = in.top(); y < in.bottom(); ++y)
      for (int x = in.left(); x < in.right(); ++x) {
        const SkColor p = b[0].getColor(x, y), q = b[1].getColor(x, y);
        if (p == q) continue;
        ++n;
        any.join(SkIRect::MakeXYWH(x, y, 1, 1));
        const int by = std::max({std::abs((int)SkColorGetR(p) - (int)SkColorGetR(q)), std::abs((int)SkColorGetG(p) - (int)SkColorGetG(q)), std::abs((int)SkColorGetB(p) - (int)SkColorGetB(q))});
        step = std::max(step, by);
        if (by > 24) { ++most; at.join(SkIRect::MakeXYWH(x, y, 1, 1)); }
      }
    if (most > 0 || (n > 8 && name.ends_with("-rest")))
      for (int i : {0, 1}) { SkFILEWStream f((out + "/" + name + (i ? "-slides.png" : "-whole.png")).c_str()); SkPngEncoder::Encode(&f, b[i].pixmap(), {}); }
    if (most) std::printf("     %s: %d pixels well off, in %d,%d to %d,%d\n", name.c_str(), most, at.left(), at.top(), at.right(), at.bottom());
    if (n && !most) std::printf("     %s: %d pixels differ by %d steps at most, in %d,%d to %d,%d\n", name.c_str(), n, step, any.left(), any.top(), any.right(), any.bottom());
    return n;
  };
  int most = 0;
  check(differ("start", most) == 0, "both start with the same picture");
  // a part redrawn alone leaves the shadows and round corners of the floating devices a little off, in both ways: only what is
  // much further off, and more of it than the old way has, is a part that was forgotten
  constexpr int kSoft = 40;
  auto fresh = [&](const std::string& name) {  // the window as it stands against all of it drawn anew; what is old in the old way too does not count
    std::vector<uint8_t> old[2];
    for (int i : {0, 1}) {
      SkBitmap was, is;
      was.allocPixels(info);
      is.allocPixels(info);
      side[i].surf->readPixels(was, 0, 0);
      side[i].app->ui().invalidateAll();
      frame(side[i], i == 1);
      side[i].surf->readPixels(is, 0, 0);
      old[i].resize((size_t)W * (size_t)H);
      for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
          const SkColor p = was.getColor(x, y), q = is.getColor(x, y);
          old[i][(size_t)y * (size_t)W + (size_t)x] = (uint8_t)std::max({std::abs((int)SkColorGetR(p) - (int)SkColorGetR(q)), std::abs((int)SkColorGetG(p) - (int)SkColorGetG(q)), std::abs((int)SkColorGetB(p) - (int)SkColorGetB(q))});
        }
    }
    int n = 0, by = 0, was = 0;
    for (uint8_t v : old[0]) was += v > kSoft;
    SkIRect at = SkIRect::MakeEmpty();
    for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x)
        if (const size_t q = (size_t)y * (size_t)W + (size_t)x; old[1][q] > kSoft) { ++n; by = std::max<int>(by, old[1][q]); at.join(SkIRect::MakeXYWH(x, y, 1, 1)); }
    if (n > was) std::printf("     %s: %d pixels were old, by %d steps at most (the old way: %d), in %d,%d to %d,%d\n", name.c_str(), n, by, was, at.left(), at.top(), at.right(), at.bottom());
    return n <= was + 16;
  };
  check(fresh("start"), "at the start nothing old is in the window");
  auto go = [&](const std::string& name, const std::function<void(ui::ArrangeScreen*, int)>& step, bool must = true) {
    if (!only.empty() && name.find(only) == std::string::npos) return;
    for (Side& s : side) { s.clear(); s.parts.clear(); }
    const auto was = side[1].a()->timeline()->slideStats();
    size_t held = 0;
    int worst = 0;
    for (int i = 0; i < N; ++i) {
      if (getenv("INV")) side[1].app->ui().onInvalid = i != 9 ? std::function<void(const ui::View*, const SkRect&)>() : [&](const ui::View* v, const SkRect& r) { Dl_info d{}; if (v) dladdr(*(void* const*)v, &d); std::printf("INV %.0f,%.0f %.0fx%.0f ms %zx\n", r.left(), r.top(), r.width(), r.height(), v ? (size_t)*(char* const*)v - (size_t)d.dli_fbase : (size_t)0xfffff); };
      both([&](ui::ArrangeScreen* a) { step(a, i); });
      held = std::max(held, side[1].a()->timeline()->slideStats().bytes);
      if (i % 9 == 7) { differ(name, most); worst = std::max(worst, most); }
    }
    const auto st = side[1].a()->timeline()->slideStats();
    const double a = pct(side[0].ms, .5), b = pct(side[1].ms, .5);
    std::printf("     %-22s a frame %6.2f -> %6.2f ms, slowest %6.2f -> %6.2f, %d slid, %d drawn whole, last drew %.0f %%, holds %.1f MB\n", name.c_str(), a, b, pct(side[0].ms, 1), pct(side[1].ms, 1),
                st.kept - was.kept, st.whole - was.whole, st.share * 100, held / 1048576.0);
    for (int i : {0, 1}) {
      const Side& q = side[i];
      const ui::DrawStats& d = q.app->ui().stats();
      std::printf("       %s: ticks %.2f, layout %.2f, painting %.2f (slowest %.2f), sending %.2f ms of work; %d areas, %.0f %% of the window, %d parts\n", i ? "slides" : "whole ", pct(q.tick, .5), pct(q.lay, .5), pct(q.paint, .5), pct(q.paint, 1), pct(q.flush, .5),
                  d.dirtyRects, d.dirtyShare * 100, d.viewsPainted);
      std::vector<std::pair<double, std::string>> by;
      for (const auto& [n, t] : q.parts) by.push_back({t / (double)std::max<size_t>(1, q.ms.size()), n});
      std::sort(by.rbegin(), by.rend());
      for (size_t j = 0; j < by.size() && j < 14; ++j) std::printf("         %6.3f ms %s\n", by[j].first, by[j].second.c_str());
    }
    if (must) check(st.kept - was.kept > N / 2, name + ": it slides");
    const auto& hd = side[1].a()->headers()->slideStats();
    if (hd.kept) std::printf("       track headers: %d slid, %d drawn whole since the start\n", hd.kept, hd.whole);
    check(worst <= W * H / 500, name + ": on the way it shows the same (" + std::to_string(worst) + " pixels well off at most)");
    if (side[1].a()->playing()) return;  // compared once it stands again
    settle(0.8);
    const int n = differ(name + "-rest", most);
    check(n <= (gpu ? 8 : 0) && !most, name + ": at rest the same picture, pixel for pixel (" + std::to_string(n) + " differ)");
    check(fresh(name), name + ": nothing old is left anywhere in the window");
    check(side[1].a()->timeline()->slideStats().bytes == 0, name + ": at rest it holds no picture");
  };
  go("sideways", [](ui::ArrangeScreen* a, int i) { a->scrollBy((i < 40 ? 7.3 : -5.1) / a->view().ppb, 0); });
  go("down and up", [](ui::ArrangeScreen* a, int i) { a->scrollBy(0, i < 30 ? 6.f : -6.f); });
  go("both ways", [](ui::ArrangeScreen* a, int i) { a->scrollBy((i < 30 ? 9 : -9) / a->view().ppb, i < 30 ? 3.f : -3.f); });
  go("zoomed in, sideways", [](ui::ArrangeScreen* a, int i) { if (!i) { a->view().ppb = 60; a->viewChanged(); } else a->scrollBy(11 / a->view().ppb, 0); });
  go("zooming", [](ui::ArrangeScreen* a, int i) { a->zoomAt(i < 30 ? 0.97 : 1.03, 300); }, false);
  go("an edit on the way", [](ui::ArrangeScreen* a, int i) { if (i == 20) a->toggleTrack(0, "mute"); a->scrollBy(5 / a->view().ppb, 0); });
  for (const char* mode : {"center", "edge"}) {
    both([&](ui::ArrangeScreen* a) { a->setFollow(true, mode); a->play(64); });
    settle(mode == std::string("edge") ? 0.2 : 1);
    go(std::string("playing, follows ") + mode, [](ui::ArrangeScreen* a, int) { (void)a; }, mode == std::string("center"));
    both([](ui::ArrangeScreen* a) { a->stop(); });
    settle(6);
    const int n = differ(std::string("stopped-") + mode, most);
    check(n <= (gpu ? 8 : 0) && !most, std::string("stopped after ") + mode + ": the same picture, pixel for pixel (" + std::to_string(n) + " differ)");
  }
  std::printf("%s: %d failed\n", gFails ? "FAIL" : "PASS", gFails);
  return gFails ? 1 : 0;
}
