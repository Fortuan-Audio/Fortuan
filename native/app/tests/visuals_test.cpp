// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Visuals. The Show on its own (what a note does to the picture, flashes, rest), then the command in the
// whole app with a made-up second screen.
//   fortuan_native_visuals_test --out DIR      (exit 0 = every check passed)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "song/song.h"
#include "visuals/wall.h"

namespace fs = std::filesystem;
using namespace fn;
using visuals::Moment;
using visuals::Show;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  bool second = false, wall = false;
  int wakes = 0;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return ""; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
  bool wallWindow(bool on) override { wall = on && second; return wall; }
  void wallWake() override { ++wakes; }
  bool wallCan() override { return true; }
  std::string wallScreenName() override { return second ? "Projector" : ""; }
};

// the mean brightness of a part of the picture, 0..255
double light(SkSurface& s, int x0, int y0, int x1, int y1) {
  SkBitmap b;
  b.allocN32Pixels(s.width(), s.height());
  s.readPixels(b, 0, 0);
  double sum = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) { const SkColor c = b.getColor(x, y); sum += (SkColorGetR(c) + SkColorGetG(c) + SkColorGetB(c)) / 3.0; }
  return sum / ((x1 - x0) * (y1 - y0));
}
void png(SkSurface& s, const std::string& path) {
  SkPixmap pm;
  SkFILEWStream f(path.c_str());
  if (s.peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
}
// a small film of one or two plain colours, a second each
bool film(const std::string& path, const char* a, const char* b = nullptr) {
  std::string cmd = "ffmpeg -v error -y -f lavfi -i color=c=" + std::string(a) + ":s=160x90:r=25:d=1";
  if (b) cmd += " -f lavfi -i color=c=" + std::string(b) + ":s=160x90:r=25:d=1 -filter_complex concat=n=2:v=1:a=0";
  return std::system((cmd + " -pix_fmt yuv420p \"" + path + "\"").c_str()) == 0;
}
// the colour in the middle: 'r', 'g', 'b', or '-' for anything else
char colour(SkSurface& s) {
  SkBitmap b;
  b.allocN32Pixels(s.width(), s.height());
  s.readPixels(b, 0, 0);
  const SkColor c = b.getColor(s.width() / 2, s.height() / 2);
  const int r = SkColorGetR(c), g = SkColorGetG(c), bl = SkColorGetB(c);
  return r > 160 && g < 90 && bl < 90 ? 'r' : g > 90 && r < 90 && bl < 90 ? 'g' : bl > 160 && r < 90 && g < 90 ? 'b' : '-';
}
// draws until the middle has this colour: the video is decoded on other threads
bool comes(char want, const std::function<void()>& draw, SkSurface& s) {
  for (int i = 0; i < 500; ++i) {
    draw();
    if (colour(s) == want) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "visuals-out";
  for (int i = 1; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
  fs::remove_all(out);
  fs::create_directories(out + "/state");
  auto s = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(640, 360, SkColorSpace::MakeSRGB()));
  SkCanvas* c = s->getCanvas();

  check(visuals::soundOf(36, true) == visuals::Sound::Kick && visuals::soundOf(38, true) == visuals::Sound::Snare &&
            visuals::soundOf(42, true) == visuals::Sound::Hat && visuals::soundOf(36, false) == visuals::Sound::Note,
        "a kit's notes are kick, snare and hats; an instrument's are notes");
  {
    Show v;
    const std::map<std::string, visuals::Effect> fx = {{"kick", visuals::Effect::Glow}, {"snare", visuals::Effect::Flash}};
    v.layers.effects = &fx;
    Moment m;
    m.now = 100;
    v.draw(c, 640, 360, m);
    const double top = light(*s, 0, 0, 640, 90), bottom = light(*s, 0, 270, 640, 360);
    check(!v.moving(100, false), "nothing played, song stopped: nothing to draw again");
    v.hit(36, 1, true, 100);
    m.now = 100.02;
    v.draw(c, 640, 360, m);
    check(light(*s, 0, 270, 640, 360) > bottom + 15, "a kick lights the picture from below");
    png(*s, out + "/kick.png");
    v.hit(38, 1, true, 101);
    m.now = 101.01;
    v.draw(c, 640, 360, m);
    check(light(*s, 0, 0, 640, 90) > top + 15, "a snare flashes from above");
    png(*s, out + "/snare.png");
    v.hit(38, 1, true, 101.1);
    check(v.flashedAt() == 101, "a second snare right after does not flash again");
    v.hit(38, 1, true, 101.5);
    check(v.flashedAt() == 101.5, "a later one does");
    check(v.moving(103, false) && !v.moving(101.5 + Show::kRest + .1, false), "it moves for a while after the last note, then rests");
    check(v.moving(500, true), "it moves while the song plays");
    m = {200, 0, true, -1};
    const int a = v.scene(m);
    m.beat = 33;
    check(a == 0 && v.scene(m) == 1, "without parts, a new picture every 8 bars");
    m.part = 3;
    check(v.scene(m) == 3, "with parts, the part says which picture");
  }
  {
    Show v;  // nothing chosen: every instrument pulses the same light
    Moment m;
    m.now = 100;
    v.draw(c, 640, 360, m);
    const double still = light(*s, 160, 90, 480, 270);
    v.hit(60, 1, false, 100);
    m.now = 100.02;
    v.draw(c, 640, 360, m);
    const double note = light(*s, 160, 90, 480, 270);
    v.hit(36, 1, true, 101);
    m.now = 101.02;
    v.draw(c, 640, 360, m);
    check(note > still + 15 && std::abs(light(*s, 160, 90, 480, 270) - note) < 6, "a note and a kick pulse the same");
  }
  {
    check(visuals::soundKey(39, true) == "clap" && visuals::soundKey(36, true) == "kick" && visuals::soundKey(36, false) == "note", "each drum has its own sound");
    check(visuals::roleOf("/a/Big_Clap 02.mp4") == "clap" && visuals::roleOf("hi-hat.mov") == "hat" && visuals::roleOf("city night.mp4").empty(), "a file's name says which sound it is for");
    check(visuals::bpmOf("loop_124bpm.mp4") == 124 && visuals::bpmOf("loop 90 bpm.mp4") == 90 && visuals::bpmOf("loop.mp4") == 0, "and at which tempo it was made");
    check(visuals::clipBeats(8, 0) == 16 && visuals::clipBeats(7.7, 0) == 16 && visuals::clipBeats(2, 90) == 3, "a round of a clip is a whole number of beats");
    visuals::Set set;
    set.add("/x/city.mp4"), set.add("/x/chorus sun.mp4"), set.add("/x/clap.mp4");
    check(set.hitClip("clap") == "/x/clap.mp4" && set.hitClip("snare") == "/x/clap.mp4" && set.hitClip("kick").empty(), "a clip is suggested for its sound");
    check(set.mainClip("Chorus 2", 0) == "/x/chorus sun.mp4" && set.mainClip("Verse", 0) == "/x/city.mp4", "and for its part of the song");
    set.hits["kick"] = "/x/city.mp4";
    set.hits["clap"] = "-";
    set.parts["Verse"] = "/x/chorus sun.mp4";
    set.title = "Night one";
    set.effects["hat"] = visuals::Effect::Sparks;
    set.texts["Verse"] = "Sing";
    set.partNames = set.titleAtStart = true;
    set.light = visuals::Light::Video;
    const visuals::Set back = visuals::Set::from(set.value());
    check(back.clips == set.clips && back.hits == set.hits && back.parts == set.parts && back.title == "Night one", "what was chosen is kept");
    check(back.effects == set.effects && back.texts == set.texts && back.partNames && back.titleAtStart && back.light == visuals::Light::Video, "effects, words and light colour too");
  }
  if (!film(out + "/main_120bpm.mp4", "red", "blue") || !film(out + "/kick.mp4", "green")) {
    check(false, "ffmpeg made the test films");
  } else {
    Show v;
    visuals::Reel reel;
    reel.set.add(out + "/main_120bpm.mp4");  // 2 s at 120: four beats a round, red then blue
    reel.set.add(out + "/kick.mp4");
    Moment m;
    m.playing = true;
    m.bpm = 240;
    auto draw = [&] { v.layers = reel.frames(m, 640, 360, false); v.draw(c, 640, 360, m); };
    m.beat = .5, m.now = 10;
    check(comes('r', draw, *s), "the main video plays");
    m.beat = 2.5, m.now = 10.5;
    check(comes('b', draw, *s), "and moves with the beat");
    png(*s, out + "/video-main.png");
    m.beat = 4.5, m.now = 11;
    check(comes('r', draw, *s), "it goes round in whole bars");
    check(std::abs(reel.mainAt() - .25) < .001, "at the song's tempo, not the clip's own");
    reel.hit("kick", 20);
    m.now = 20.1;
    check(comes('g', draw, *s), "a kick cuts to its video");
    png(*s, out + "/video-kick.png");
    reel.hit("kick", 20.2);
    m.now = 20.9;
    draw();
    check(!reel.hitPlaying().empty(), "hits closer than a third of a second do not start it again");
    m.now = 21.2;
    check(comes('r', draw, *s) && reel.hitPlaying().empty(), "when it ends, the main video is back");
    m.playing = false;
    m.bpm = 120;
    const double at = reel.mainAt();
    m.now = 21.7;
    draw();
    check(reel.mainAt() != at, "with the song stopped it goes on moving");
  }
  {
    TestHost host;
    host.dir = out + "/state";
    auto app = std::make_unique<AppCore>(host, 0, false);
    double now = 0;
    auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 800, SkColorSpace::MakeSRGB()));
    auto settle = [&](double sec) {
      for (double t = 0; t < sec; t += 1 / 30.0) {
        now += 1 / 30.0;
        if (app->needsFrame(now)) { app->draw(surf->getCanvas(), 1280, 800, 1, now); app->frameDone({2.0, -1, 1000 / 60.0}); }
      }
    };
    settle(.3);
    app->newSong("");
    settle(.5);
    visuals::Wall* w = app->visuals();
    ui::ArrangeScreen* A = app->arrangement();
    check(w && A, "the app has the Visuals");
    if (!w || !A) return 1;
    const std::string track = A->song()->tracks.empty() ? "" : A->song()->tracks[0].id;
    app->frame().cmds.run("view.visuals");
    check(!w->on() && !host.wall, "with one screen the command opens nothing");
    A->played(track, 60, .8f, true, 0);
    check(host.wakes == 0 && !w->needsFrame(now), "closed, a note costs nothing");
    host.second = true;
    app->frame().cmds.run("view.visuals");
    check(w->on() && host.wall, "with a second screen it opens");
    const int before = host.wakes;
    A->played(track, 60, .8f, true, 0);
    check(host.wakes > before && w->needsFrame(100), "a played note wakes it");
    w->draw(c, 640, 360, 100);
    check(w->needsFrame(101) && !w->needsFrame(100 + Show::kRest + 1), "and it rests again afterwards");
    png(*s, out + "/wall.png");
    check(w->preview() && !w->preview()->hidden(), "a small preview shows while they run");
    app->frame().cmds.run("view.visualsPreview");
    check(w->preview()->hidden(), "the preview can be turned off");
    app->frame().cmds.run("view.visualsPreview");
    app->frame().cmds.run("view.visuals");
    check(!w->on() && !host.wall, "the command closes it");
    check(w->preview()->hidden(), "and the preview goes");
    app->frame().cmds.run("visuals.setup");
    settle(.3);
    w->addClips({out + "/main_120bpm.mp4", out + "/kick.mp4", out + "/notes.txt"});
    check(w->videos().clips.size() == 2, "only videos are taken");
    app->frame().cmds.run("visuals.setup");
    settle(.3);
    {
      auto shot = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 800, SkColorSpace::MakeSRGB()));
      app->draw(shot->getCanvas(), 1280, 800, 1, now += .1, true);
      png(*shot, out + "/setup.png");
    }
    auto press = [&](float x, float y) {
      for (auto kind : {PointerEvent::Down, PointerEvent::Up}) {
        PointerEvent e;
        e.kind = kind, e.x = x, e.y = y;
        app->pointer(e);
        settle(.1);
      }
    };
    press(989, 518);  // More
    {
      ScrollEvent e;
      e.x = 990, e.y = 300, e.dy = -2000, e.precise = true;
      app->scroll(e);
      settle(.5);
    }
    {
      auto shot = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 800, SkColorSpace::MakeSRGB()));
      app->draw(shot->getCanvas(), 1280, 800, 1, now += .1, true);
      png(*shot, out + "/setup-more.png");
    }
    app->frame().cmds.run("visuals.colour");
    check(w->videos().colour == 1, "a knob action changes the colour");
    check(A->song()->viewValue("visuals").isObj(), "the set is kept in the song");
    app->frame().cmds.run("view.visuals");
    check(w->needsFrame(1e6), "with video the screen never stands still");
    app->frame().cmds.run("view.visuals");
    host.second = false;
    app->screenMaybeChanged();
    host.second = true;
    app->screenMaybeChanged();
    settle(.3);
    check(!w->on(), "a new screen only asks");
  }
  std::printf("%s\n", gFails ? "FAILED" : "all ok");
  return gFails ? 1 : 0;
}
