// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Foresight (rest/foresight.h) in the whole app with the real 421Thalamus. What it says without playing is held
// against the same song measured in one go the long way; an edit makes only the pieces new that it is heard in; Play goes first.
//   fortuan_native_foresight_test --out DIR [--song FILE]     (exit 0 = every check passed; --song: only how long it takes there)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "arrange/loudness.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/analysis.h"
#include "rest/foresight.h"
#include "rest/mixcheck.h"
#include "rest/mixstore.h"
#include "song/engine.h"
#include "song/song.h"

using namespace fn;
namespace fs = std::filesystem;

namespace {
int gChecks = 0, gFails = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  if (!ok) ++gFails;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  std::fflush(stdout);
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};
struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1600, 1000, SkColorSpace::MakeSRGB()));
  const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  float top = 0;
  explicit Rig(const std::string& dir) {
    fs::create_directories(dir);
    host.dir = dir;
    app = std::make_unique<AppCore>(host, 50, false);
    app->showArrangement(true);
  }
  ~Rig() { app->frame().shutdown(); }
  double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
  bool until(double most, const std::function<bool()>& f) {  // the app's loop in real time
    top = 0;
    for (const double end = now() + most; now() < end;) {
      app->engineReady();
      app->timeUp();
      if (app->needsFrame(now())) { app->draw(surf->getCanvas(), 1600, 1000, 1, now()); app->frameDone({2, -1, 16}); }
      for (auto& v : app->arrangement()->meters()) top = std::max(top, std::max(v.l, v.r));
      if (f && f()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(6));
    }
    return !f;
  }
  bool says(ui::View* v, const std::string& t) {
    if (v->hidden()) return false;
    if (v->describe().find(t) != std::string::npos) return true;
    for (auto& k : v->children()) if (says(k.get(), t)) return true;
    return false;
  }
  bool said(const std::string& t) { for (ui::View* l : app->ui().layers()) if (says(l, t)) return true; return says(app->ui().root(), t); }
};
}  // namespace


void sums() {
  using namespace rest::foresight;
  auto scene = [](const std::string& note, const std::string& vol, double at) {
    fm::Value v;
    std::string e;
    fm::json::read("{\"bpm\":120,\"nodes\":[{\"id\":\"a\",\"vol\":" + vol + ",\"clips\":[{\"s\":0,\"l\":128,\"notes\":[{\"s\":1,\"l\":1,\"p\":60},{\"s\":70,\"l\":1,\"p\":" + note +
                       "}]}]},{\"id\":\"b\",\"aclips\":[{\"at\":" + std::to_string(at) + ",\"dur\":2}]}]}", v, e);
    return v;
  };
  const auto sp = spans(128);
  auto diff = [&](const fm::Value& x, const fm::Value& y) {
    const auto a = keys(x, "", sp, 120), b = keys(y, "", sp, 120);
    std::string s;
    for (size_t i = 0; i < a.size(); ++i) s += a[i] == b[i] ? '.' : 'x';
    return s;
  };
  const auto base = scene("60", "1", 10);
  check(sp.size() == 4 && diff(base, scene("60", "1", 10)) == "....", "the same song: nothing is new");
  check(diff(base, scene("61", "1", 10)) == "..x.", "a note in bar 18: one piece (" + diff(base, scene("61", "1", 10)) + ")");
  check(diff(base, scene("60", ".5", 10)) == "xxxx", "a fader: all of them");
  check(diff(base, scene("60", "1", 60)) == "xxx.", "a sound that moved from bar 3 to 16: where it was, where it is, and where it rings on (" + diff(base, scene("60", "1", 60)) + ")");
  Scale s;
  for (int i = 0; i < 7; ++i) s.heard(.1f, 20);
  check(s.factor() == 0, "seven readings of the processor are not enough");
  s.heard(.2f, 40);
  check(std::fabs(s.factor() - 200) < 1e-3, "eight that agree are");
  for (int i = 0; i < 12; ++i) s.heard(.1f, 5.0 * (i + 1));
  check(s.factor() == 0, "readings that do not agree: nothing is claimed");
}

int main(int argc, char** argv) {
  std::string out = "foresight-out", look;
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[++i]; else if (std::string(argv[i]) == "--song") look = argv[++i];
  fs::remove_all(out);
  fs::create_directories(out);
  out = fs::absolute(out).string();
  sums();
  song::useThalamus(argv[0]);
  using rest::Foresight;
  Foresight::quietSec = 0.3;
  // 64 bars: single notes, and from bar 41 to 44 chords that are too loud for the Master; an echo rings over the borders
  std::string notes, er;
  for (int b = 0; b < 256; ++b)
    for (int k = 0; k < (b >= 160 && b < 176 ? 6 : 1); ++k) notes += std::string(notes.empty() ? "" : ",") + "{\"p\":" + std::to_string(45 + b % 5 + 5 * k) + ",\"s\":" + std::to_string(b) + ",\"l\":0.9,\"v\":0.95}";
  fm::Value v;
  fm::json::read("{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"Lead\",\"kind\":\"inst\",\"vol\":1,\"trim\":4,\"pan\":0,\"fx\":[{\"id\":\"f1\",\"type\":\"vdelay\",\"on\":true,\"p\":{}}],"
                 "\"inst\":{\"preset\":\"keys\"},\"clips\":[{\"id\":\"c\",\"name\":\"C\",\"start\":0,\"len\":256,\"off\":0,\"notes\":[" + notes + "]}]}]}", v, er);
  const std::string file = out + "/song.421";
  {
    song::Song s;
    s.openValue(v, "Foresight");
    check(s.save(file, er), "a song to look into " + er);
  }
  if (!look.empty()) {
    Rig r(out + "/state");
    check(r.app->openSong(look), "it opens");
    const double t0 = r.now();
    const bool known = r.until(900, [&] { return r.app->foresight()->whole(); });
    check(known, "known in " + std::to_string(r.now() - t0) + " s, " + std::to_string(r.app->foresight()->passes()) + " pieces: " + r.app->arrangement()->loud.foretold());
    std::printf("     the engine loads it in %.0f ms\n", r.app->foresight()->loadMs());
    const double t1 = r.now();
    const size_t n = rest::mixScene(*r.app->arrangement()->song()).size() + r.app->arrangement()->song()->autoListJson().size();
    std::printf("     on the window's thread %.1f ms for %d kB\n", (r.now() - t1) * 1000, (int)(n / 1024));
    return gFails ? 1 : 0;
  }
  Rig r(out + "/state");
  check(r.app->openSong(file), "it opens");
  Foresight* F = r.app->foresight();
  ui::ArrangeScreen* A = r.app->arrangement();
  song::Song* S = A->song();
  const double t0 = r.now();
  const bool known = F && r.until(60, [&] { return F->whole(); });
  check(known, "the whole song is known without playing it, in " + std::to_string(r.now() - t0) + " s");
  check(F->passes() == 8, "8 pieces (" + std::to_string(F->passes()) + ")");
  // the truth: the Mix check's pass over the whole song in one go
  auto& M = rest::MixStore::of(*r.app, rest::MixStore::Whole);
  M.want();
  check(r.until(60, [&] { return M.fresh(); }), "measured the long way");
  double lufs = 0;
  std::string want, got;
  if (auto m = M.latest()) {
    const auto& t = m->r.tracks[(size_t)m->find("@master")];
    lufs = al::mm::lufs(t.powOut);
    std::string last;
    for (size_t i = 0; i < t.out.size(); ++i) if (t.out[i] > 1.0001f) if (const std::string b = S->sigs.bar(m->beatAt((double)i * al::mm::kPeakSec)); b != last) want += (last = b) + " ";
  }
  for (auto& c : F->clips()) got += S->sigs.bar(c.beat) + " ";
  check(std::fabs(F->lufs() - lufs) < 0.1, "loudness " + std::to_string(F->lufs()) + ", the long way " + std::to_string(lufs));
  check(!want.empty() && got == want, "clips at bars " + got + "| the long way " + want);
  const auto& ov = A->overs();
  check(ov.count("@master") && ov.at("@master").size() == F->clips().size(), "the Map has the red marks");
  check(A->loud.foretold().find("Clips at bar") != std::string::npos, A->loud.foretold());
  auto shot = [&](const char* name) {
    r.app->draw(r.surf->getCanvas(), 1600, 1000, 1, r.now(), true);
    SkPixmap pm;
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    if (r.surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  };
  if (A->loud.button) ui::LoudWindow::toggle(r.app->ui(), A->loud, A->loud.button, {});
  r.until(0.3, {});
  shot("foresight");
  // an edit: the loud notes are made quiet
  int n = F->passes();
  const size_t clip = 0;
  fm::Value c = S->trackValue(0).get("clips").at(clip), N = c.get("notes");
  std::vector<fm::Value> less;
  for (size_t i = 0; i < N.size(); ++i) { const double at = N.at(i).get("s").num(); less.push_back(at >= 160 && at < 176 ? fm::objWith(N.at(i), fm::key("v"), fm::Value::num(.1)) : N.at(i)); }
  check(S->editClip("c", "Softer", [&](fm::Value& x) { x = fm::objWith(x, fm::key("notes"), fm::makeArr(std::move(less))); return true; }), "the chords are made softer");
  A->edited(true);
  const double t1 = r.now();
  const bool again = r.until(30, [&] { return F->whole() && F->passes() > n; });
  check(again, "after an edit it is known again in " + std::to_string(r.now() - t1) + " s");
  check(F->passes() - n <= 2, std::to_string(F->passes() - n) + " of 8 pieces made new");
  check(F->clips().empty() && !A->overs().count("@master"), "and nothing clips any more");
  n = F->passes();
  A->undo();
  check(r.until(10, [&] { return F->whole() && !F->clips().empty(); }) && F->passes() == n, "Undo: known already");
  // Play goes first, and the processor's readings make a scale
  S->setTrackNum(0, "vol", 0.7);
  A->edited(true);
  r.until(0.45, {});
  A->togglePlay();
  const double p0 = r.now();
  check(r.until(5, [&] { return A->playing() && A->beatNow() > 0.5; }) && r.now() - p0 < 2, "Play does not wait for it");
  n = F->passes();
  r.until(1.5, {});
  check(F->passes() <= n + 1, "nothing is rendered while it plays");
  A->togglePlay();
  check(r.until(60, [&] { return F->whole(); }), "and after Stop it goes on");
  r.app->frame().prefs.set("performance.foresight", frame::Json(false));
  r.until(0.2, {});
  check(!F->whole() && F->clips().empty() && A->loud.foretold().empty(), "switched off: nothing is said");
  std::printf("\n%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
