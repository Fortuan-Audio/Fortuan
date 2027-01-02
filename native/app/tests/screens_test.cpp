// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: every screen is recognised, gets the size that fits it and lines of one real thickness (Ilja, 30 Dec 2026).
//   fortuan_native_screens_test --out DIR [--all FILE]     (FILE: many EDIDs, each with its length in four bytes in front)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/app_core.h"
#include "core/screen_find.h"
#include "core/ui/dot_filter.h"
#include "core/ui/sharp.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "setup/items.h"
#include "setup/setup.h"

namespace fs = std::filesystem;
using namespace fn;
using ui::ScreenDots;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str()); gFails += !ok; }

// as three real screens send them, without their serial numbers
constexpr const char* kQd = "00ffffffffffff004c2d35e00000000000000104b54627783b3495af4e3abb250c505425cf00714f81c0810081809500a9c0b300d1c04dd000a0f0703e8030203500b9882100001a000000fd0c30f0ffffea010a202020202020000000fc004f647973736579204738305344000000ff00300a202020202020202020202000b2";
constexpr const char* kLg = "00ffffffffffff0006b3f4320000000000000104b54628783b5da5ad523faf250e5054254a008140818081c0a940d1c00101010101014dd000a0f0703e8030203500bb8b2100001a000000fd0c30f0ffffea010a202020202020000000fc0050473332554344500a20202020000000ff00300a20202020202020202020200090";
constexpr const char* kLcd = "00ffffffffffff0010acff410000000000000103803c2278eab9a5a356509f260e5054a54b00714f8180a9c0d1c00101010101010101023a801871382d40582c450056502100001e000000ff00300a2020202020202020202020000000fc0044454c4c2053323732314e580a000000fd00304b1e5312000a20202020202000f3";
std::vector<uint8_t> bytes(const std::string& h) {
  std::vector<uint8_t> b;
  for (size_t i = 0; i + 1 < h.size(); i += 2) b.push_back((uint8_t)std::stoi(h.substr(i, 2), nullptr, 16));
  return b;
}

struct TestHost : Host {
  std::string dir;
  ScreenInfo screen;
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
  ScreenInfo screenInfo() override { return screen; }
};

ScreenInfo desk() { ScreenInfo s; s.id = "desk"; s.name = "Odyssey G80SD"; s.edid = bytes(kQd); s.pxPerMm = 5.47; s.scale = 1; return s; }
ScreenInfo book() { ScreenInfo s; s.id = "book"; s.name = "Built-in Retina Display"; s.lcd = s.laptop = true; s.pxPerMm = 8.9; s.scale = 2; return s; }
ScreenInfo odd() { ScreenInfo s; s.id = "odd"; s.name = "Nobody 9000"; s.pxPerMm = 3.7; s.scale = 1; return s; }

void reading() {
  const Readout q = readEdid(bytes(kQd));
  check(q.ok && q.code == "SAME035" && q.name == "Odyssey G80SD" && q.px == 3840 && q.py == 2160 && std::fabs(q.mmW - 697) < 1, "the QD-OLED's readout: maker, model, name, pixels, size");
  ScreenInfo s;
  s.edid = bytes(kQd);
  ScreenKind k = screenKind(s);
  check(k.dots == ScreenDots::Triangle && k.sure == Sure::Yes && k.name == "Odyssey G80SD", "a Samsung QD-OLED is known");
  s.edid = bytes(kLg);
  k = screenKind(s);
  check(k.dots == ScreenDots::White && k.sure == Sure::Yes, "an OLED with LG's panel is known, and is another kind");
  s.edid = bytes(kLcd);
  k = screenKind(s);
  check(k.dots == ScreenDots::Stripe && k.sure == Sure::Yes, "an LCD is known");
  s = {};
  s.code = codeOf(0x4c2d, 0xe035);
  check(s.code == "SAME035" && screenKind(s).dots == ScreenDots::Triangle, "a Mac's two numbers are enough");
  s.code = "ZZZ9999";
  check(screenKind(s).sure == Sure::No, "a screen nobody knows is not guessed");
  std::vector<uint8_t> e = bytes(kQd);
  e[8] = 0x7f, e[9] = 0xff, e[93] = 'X', e[94] = 'X';  // the same colours under a maker and a name that are on no list
  for (size_t i = 95; i < 108; ++i) e[i] = 'X';
  e[127] = 0;
  uint8_t sum = 0;
  for (uint8_t b : e) sum = uint8_t(sum + b);
  e[127] = uint8_t(-sum);
  s = {};
  s.edid = e;
  k = screenKind(s);
  check(k.dots == ScreenDots::Triangle && k.sure == Sure::Likely, "QD-OLED's colours are recognised on an unlisted screen, and called likely only");
  e[60] ^= 1;
  s.edid = e;
  check(!readEdid(e).ok && screenKind(s).sure == Sure::No, "a damaged readout is not used");
  e = bytes(kQd);
  auto sealed = [](std::vector<uint8_t> b) { b[127] = 0; uint8_t n = 0; for (uint8_t v : b) n = uint8_t(n + v); b[127] = uint8_t(-n); return b; };
  e[21] = 70; e[22] = 39; e[66] = 0x21; e[67] = 21; e[68] = 0x10;  // 289 x 21 mm, as one laptop said
  Readout odd = readEdid(sealed(e));
  check(odd.ok && odd.mmW == 700 && odd.mmH == 390, "a size that cannot be: the coarse one instead");
  e[21] = 16; e[22] = 9;
  ScreenInfo t;
  t.edid = sealed(e); t.high = 2160; t.pxPerMm = 2.83;
  check(readEdid(t.edid).mmW == 0 && density(t) == 0, "both wrong: no size, and a guessed one is not believed");
  t.edid = bytes(kQd);
  check(std::fabs(density(t) - 2160 / 392.0) < 0.05, "a good size from the screen is taken over a guess: " + std::to_string(density(t)));
  t.pxPerMm = 5.47;
  check(density(t) == 5.47, "where both agree the system's stays");
  s.edid.resize(60);
  check(!readEdid(s.edid).ok, "nor a short one");
  check(knownScreens() > 18000, "the list holds " + std::to_string(knownScreens()) + " models");
}

void lines() {
  const auto was = ui::screenProfile;
  auto at = [](float q) { ui::screenProfile.pxPerMm = q; return ui::hairline(); };
  check(at(0) == 1 && ui::hairlineLight() == 1, "no size known: one pixel, as picked");
  check(at(5.47f) == 1 && ui::hairlineLight() > 0.99f, "the 4K screen: one pixel, as picked");
  check(at(8.9f) == 2 && at(10) == 2 && at(15) == 3, "a MacBook: two pixels, a phone's density: three");
  bool same = true;
  for (float q = 3; q < 20; q += 0.01f) {  // thickness times strength is what the eye adds up
    const float n = at(q), ink = n * ui::hairlineLight() / q * ui::kPickedOn;
    same = same && n == std::floor(n) && std::fabs(ink - 1) < 0.001f;
  }
  check(same, "every density: whole pixels, and thickness times strength as picked");
  ui::screenProfile = was;
}

struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  Rig(const std::string& d, const ScreenInfo& s, bool startup = false) {
    fs::create_directories(d);
    host.dir = d;
    host.screen = s;
    ui::screenProfile = {};
    app = std::make_unique<AppCore>(host, 50, startup);
    app->frame().prefs.set("general.splash", frame::Json(false));
  }
  ~Rig() { app->frame().shutdown(); }
  double zoom() { return app->frame().prefs.number("look.zoom"); }
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1440, 900, SkColorSpace::MakeSRGB()));
  double now = 0;
  void shot(const std::string& file) {  // two seconds of the app, then a picture of it
    for (int i = 1; i <= 120; ++i) { now += 1 / 60.0; app->draw(surf->getCanvas(), 1440, 900, 1, now, i == 120); app->frameDone({2.0, -1, 16.7}); }
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f(file.c_str());
    SkPngEncoder::Encode(&f, pm, {});
  }
  void go(const ScreenInfo& s) { host.screen = s; app->screenMaybeChanged(); }
};
bool alike(double a, double b) { return std::fabs(a - b) < 1e-6; }

// Ilja, 31 Dec 2026: "Default" put a 4K screen at 100 %, too small to use
// Ilja, 1 Jan 2027: Lab picks and click times in a file, and only where the marker is
void labRecord(const std::string& out) {
  const std::string dir = out + "/labrec", to = dir + "/picks";
  fs::remove_all(dir);
  fs::create_directories(dir + "/settings/labs/sound/out");
  std::ofstream(dir + "/settings/labs/sound/out/1.json") << "{\"won\":\"A\"}";
  Rig r(dir + "/rig", desk());
  auto& P = r.app->frame().prefs;
  {
    frame::LabRecord off(P, dir + "/settings", to);
    off.note("scalelab", "opened");
    check(!off.on() && !fs::exists(to), "without the marker nothing is kept");
  }
  std::ofstream(dir + "/settings/lab-record") << "";
  static std::unique_ptr<frame::LabRecord> on;  // the prefs keep calling it
  on = std::make_unique<frame::LabRecord>(P, dir + "/settings", to);
  P.set("look.gridBright", frame::Json(30));
  on->note("scalelab", "press Faint");
  auto read = [](const std::string& p) { std::ifstream f(p); return std::string(std::istreambuf_iterator<char>(f), {}); };
  const std::string picks = read(to + "/picks.json"), clicks = read(to + "/clicks.jsonl");
  check(picks.find("look.gridBright") != std::string::npos && picks.find("won") != std::string::npos, "the picks are in the file: " + picks);
  check(clicks.find("press Faint") != std::string::npos && clicks.find("look.gridBright = 30") != std::string::npos && clicks.find("\"t\":\"20") != std::string::npos,
        "each click and pick has its time: " + clicks);
}

void neverTiny(const std::string& out) {
  fs::remove_all(out + "/4k");
  ScreenInfo s = desk();
  s.high = 2160;
  Rig r(out + "/4k", s);
  auto& P = r.app->frame().prefs;
  check(alike(r.zoom(), 2.0), "a 4K screen starts at a size made for it: " + std::to_string(r.zoom()));
  P.set("look.zoom", frame::Json(1.5));
  check(alike(r.zoom(), 1.5), "a smaller one can be picked");
  P.reset("look.zoom");
  check(alike(r.zoom(), 2.0), "putting the size back gives that one, not 100 %");
  P.set("look.zoom", frame::Json(1.5));
  setup::putBack(*r.app, setup::item("zoom"));
  check(alike(r.zoom(), 2.0), "and so does Default in Set up again");
  P.set("look.zoom", frame::Json(0.5));
  check(alike(r.zoom(), 1.25), "nothing goes under the smallest size that can be read: " + std::to_string(r.zoom()));
  r.app->frame().cmds.run("view.zoomOut");
  check(alike(r.zoom(), 1.25), "nor do the keys");
  frame::Json all = P.get("screen.own"), me = *all.find(s.id);
  me.set("zoom", frame::Json(1.0));
  all.set(s.id, me);
  P.set("screen.own", all);
  ScreenInfo other = s;
  other.resampled = true;  // the screen is looked at again
  r.go(other);
  check(alike(r.zoom(), 2.0), "a tiny size kept from before becomes the usual one: " + std::to_string(r.zoom()));
}

void inTheApp(const std::string& out) {
  for (const char* d : {"a", "b", "c", "none"}) fs::remove_all(out + "/" + d);
  {
    Rig r(out + "/a", desk());
    check(ui::screenProfile.dots == ScreenDots::Triangle && ui::screenProfile.verified, "the app knows its screen at the start");
    check(!r.app->frame().screens.asks(), "and asks nothing");
    r.app->frame().prefs.set("look.zoom", frame::Json(1.875));
    r.go(book());
    const double mm = 1.875 / 5.47, z = r.zoom();
    check(std::fabs(z * 2 / 8.9 - mm * 0.92) < 1 / 16.0 / 8.9 + 1e-6, "on the MacBook everything has the same real size, a little smaller for a laptop: " + std::to_string(z));
    check(alike(std::round(z * 16), z * 16), "in a step of whole eighths of a pixel");
    check(ui::screenProfile.dots == ScreenDots::Stripe && ui::hairline() == 2, "an LCD there, lines two pixels");
    r.app->frame().prefs.set("look.zoom", frame::Json(1.25));
    r.go(desk());
    check(alike(r.zoom(), 1.875) && ui::hairline() == 1, "back on the desk its own size again");
    r.go(book());
    check(alike(r.zoom(), 1.25), "and the MacBook kept the one picked there");
    ScreenInfo s = book();
    s.resampled = true;
    s.sharp = "1440 x 900";
    r.go(s);
    check(r.app->frame().screens.line().find("sharpest at 1440 x 900") != std::string::npos, "rescaled: it says which resolution is sharp");
    check(!ui::screenProfile.verified, "a picture the computer rescales is never called verified");
  }
  {
    Rig r(out + "/b", odd());
    check(r.app->frame().screens.asks() && !ui::screenProfile.verified, "an unknown screen: the setup asks");
    r.app->frame().prefs.set("screen.kind", frame::Json("lgoled"));
    check(ui::screenProfile.dots == ScreenDots::White && ui::screenProfile.verified, "the answer counts");
    r.go(desk());
    check(ui::screenProfile.dots == ScreenDots::Triangle && r.app->frame().prefs.text("screen.kind") == "auto", "for that screen only");
    r.go(odd());
    check(ui::screenProfile.dots == ScreenDots::White, "and is kept for it");
    check(alike(r.zoom(), 1), "a usual screen keeps the usual size");
  }
  {
    Rig r(out + "/b", desk());
    check(r.zoom() > 1.2, "a dense one gets a size that can be read: " + std::to_string(r.zoom()));
  }
  {
    Rig r(out + "/b", odd());  // started on the other screen: the size the dense one got by itself was no pick
    check(alike(r.zoom(), 1) && ui::screenProfile.dots == ScreenDots::White, "started again elsewhere, each still has its own");
  }
  {
    fs::create_directories(out + "/c");
    { Rig r(out + "/c", {}); r.app->frame().prefs.set("look.zoom", frame::Json(1.85)); }
    Rig r(out + "/c", desk());
    check(alike(r.zoom(), 1.85), "a size picked before this stays as it was");
  }
  for (const char* d : {"p1", "p2"}) fs::remove_all(out + "/" + d);
  auto told = [](Rig& r) { const frame::Json o = r.app->frame().prefs.get("screen.own"), *me = o.find(r.host.screen.id), *t = me ? me->find("told") : nullptr; return t ? t->str() : std::string(); };
  {
    Rig r(out + "/p1", desk(), true);
    r.shot(out + "/known-start.png");
    if (setup::current()) setup::current()->act(setup::Setup::Close);
    r.shot(out + "/known.png");
    check(told(r) == "auto/verified", "a known screen: the note was shown");
  }
  {
    Rig r(out + "/p2", odd(), true);
    r.shot(out + "/unknown-start.png");
    check(setup::current() && told(r).empty(), "an unknown one at the first start: the setup is open, no note over it");
    if (setup::current()) { setup::current()->go(1); r.shot(out + "/unknown-setup.png"); setup::current()->act(setup::Setup::Close); }
    r.shot(out + "/unknown.png");
    check(told(r) == "auto/unknown", "closed early: a note asks instead");
  }
  {
    Rig r(out + "/none", {});
    check(alike(r.zoom(), 1) && ui::screenProfile == ui::ScreenProfile{} && !r.app->frame().screens.asks(), "a computer that tells nothing: all as before");
  }
}

// Ilja, 2 Jan 2027: a filter for the QD-OLED's green and purple edges that never switches itself on
void fringes(const std::string& out) {
  fs::remove_all(out + "/fringe");
  Rig r(out + "/fringe", desk());
  auto& P = r.app->frame().prefs;
  check(P.text("screen.fringe") == "off" && ui::fringeNow() == 0, "a QD-OLED is found, and the fringe filter stays off");
  const int W = 1200, H = 800;
  auto picture = [&](const std::string& name) {
    auto s = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
    r.app->draw(s->getCanvas(), W, H, 1, 5.0, true);
    SkPixmap pm;
    s->peekPixels(&pm);
    SkFILEWStream f((out + "/fringe-" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
    std::vector<SkColor> v;
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) v.push_back(pm.getColor(x, y));
    return v;
  };
  const auto plain = picture("off");
  auto differs = [&](const std::vector<SkColor>& v, size_t& down, size_t& up, size_t& flat) {
    down = up = flat = 0;
    for (int y = 1; y + 1 < H; ++y)
      for (int x = 0; x < W; ++x) {
        const size_t i = (size_t)y * W + (size_t)x;
        int most = 0, least = 0;
        for (int k = 0; k < 24; k += 8) {
          const int d = int((v[i] >> k) & 255) - int((plain[i] >> k) & 255);
          most = std::max(most, d);
          least = std::min(least, d);
        }
        down += least < -2;
        up += most > 2;
        flat += plain[i] == plain[i - (size_t)W] && plain[i] == plain[i + (size_t)W] && (most > 1 || least < -1);
      }
  };
  size_t down, up, flat;
  P.set("screen.fringe", frame::Json("strong"));
  differs(picture("strong"), down, up, flat);
  check(down > 200 && up == 0 && flat == 0, "switched on: edges lose a colour, nothing gets brighter, flat areas stay (" + std::to_string(down) + " " + std::to_string(up) + " " + std::to_string(flat) + ")");
  P.set("screen.fringe", frame::Json("off"));
  differs(picture("off-again"), down, up, flat);
  check(down == 0 && up == 0, "off again: the picture is as before (" + std::to_string(down) + " " + std::to_string(up) + ")");
  P.set("screen.fringe", frame::Json("medium"));
  r.go(book());
  check(ui::fringeNow() == 0, "on the MacBook's LCD it does nothing");
  r.go(desk());
  check(ui::fringeNow() > 0, "and works again back on the QD-OLED");
}

void all(const std::string& file) {  // not in CI: the whole collection
  std::ifstream f(file, std::ios::binary);
  std::map<std::string, int> n;
  uint8_t h[4];
  while (f.read((char*)h, 4)) {
    ScreenInfo s;
    s.edid.resize(size_t(h[0] | h[1] << 8 | h[2] << 16));
    f.read((char*)s.edid.data(), (std::streamsize)s.edid.size());
    const ScreenKind k = screenKind(s);
    if (const Readout q = readEdid(s.edid); q.ok && q.mmW <= 0) ++n["no size that can be believed"];
    const char* w[] = {"unknown", "stripe", "triangle", "white", "diamond"};
    ++n[!readEdid(s.edid).ok ? "damaged" : std::string(w[(int)k.dots]) + (k.sure == Sure::Likely ? " likely" : "")];
  }
  for (auto& [a, b] : n) std::printf("%s: %d\n", a.c_str(), b);
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "screens-out", many;
  for (int i = 1; i + 1 < argc; ++i) { if (!std::strcmp(argv[i], "--out")) out = argv[i + 1]; if (!std::strcmp(argv[i], "--all")) many = argv[i + 1]; }
  fs::create_directories(out);
  if (!many.empty()) { all(many); return 0; }
  reading();
  lines();
  inTheApp(out);
  neverTiny(out);
  fringes(out);
  labRecord(out);
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
