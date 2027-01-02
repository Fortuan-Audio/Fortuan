// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: listening like hi-fi, in the running app with 421Thalamus on the null device (Ilja's picks of 2 Jan 2027): one
// choice for the sound card (core/sound_use.cpp), the listening level, two filters blind (rest/filter_test.h), and a reference
// converted once.   fortuan_native_hifi_test --out DIR   (exit code 0 = every check passed)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "files/audio.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "rest/filter_test.h"
#include "rest/references.h"
#include "samples/library.h"
#include "song/engine.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::frame;
using fn::ui::View;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  std::atomic<bool> ready{false};
  void wakeFromThread() override { ready = true; }
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  bool keys = false, allowed = true;
  int asked = 0;
  void volumeKeys(bool on) override { keys = on; }
  bool volumeKeysAllowed() override { return allowed; }
  void askVolumeKeys() override { ++asked; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};
struct Rig {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1280, 900, SkColorSpace::MakeSRGB()));
  std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  double now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); }
  bool until(double s, const std::function<bool()>& done) {
    for (const double end = now() + s; now() < end;) {
      if (host.ready.exchange(false)) app->engineReady();
      if (app->needsFrame(now())) { app->draw(surf->getCanvas(), 1280, 900, 1, now()); app->frameDone({2.0, -1, 16}); }
      if (done()) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    return done();
  }
  void run(double s) { until(s, [] { return false; }); }
  void shot(const std::string& file) {
    run(0.3);
    app->draw(surf->getCanvas(), 1280, 900, 1, now(), true);
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f(file.c_str());
    SkPngEncoder::Encode(&f, pm, {});
  }
  View* find(View* v, const std::string& t) {
    if (v->hidden()) return nullptr;
    if (v->describe() == t) return v;
    for (auto& k : v->children()) if (View* f = find(k.get(), t)) return f;
    return nullptr;
  }
  View* named(const std::string& t) {
    auto ls = app->ui().layers();
    for (auto it = ls.rbegin(); it != ls.rend(); ++it) if (View* f = find(*it, t)) return f;
    return nullptr;
  }
  bool click(const std::string& t) {
    View* v = named(t);
    if (!v) return false;
    const SkRect b = v->winRect();
    for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) app->pointer({k, b.centerX(), b.centerY(), 0, 1, 0});
    run(0.15);
    return true;
  }
  Json ask(const std::string& line) {
    auto a = std::make_shared<std::string>();
    app->arrangement()->engine().send(line, [a](const std::string& r) { *a = r; });
    until(5, [&] { return !a->empty(); });
    return Json::parse(*a);
  }
};

// the sums of the blind test, without an app
void pairChecks() {
  using al::dsp::HqPreset;
  using namespace fn::rest;
  check(heardIt(8, 8) == Heard::Yes && heardIt(7, 8) == Heard::Yes && heardIt(6, 8) == Heard::Maybe && heardIt(5, 8) == Heard::No && heardIt(0, 8) == Heard::No, "7 of 8 is heard, 6 is not sure, 5 is guessing");
  check(std::fabs(byChance(7, 8) - 9 / 256.0) < 1e-9 && byChance(0, 8) == 1, "how often guessing gets there");
  check(verdict(7, 8).find("once in 28") != std::string::npos && verdict(4, 8).find("No difference") != std::string::npos, verdict(7, 8) + " / " + verdict(4, 8));
  // noise with one tick, so that level, place and top can be seen
  std::vector<float> L(48000 * 3), R(L.size());
  unsigned s = 7;
  for (size_t i = 0; i < L.size(); ++i) { s = s * 1664525u + 1013904223u; L[i] = ((int)(s >> 8) % 20001 - 10000) / 10000.f * 0.7f; R[i] = L[i] * 0.5f; }
  auto p = makePair(L, R, 48000, 192000, HqPreset::gentle, HqPreset::minimum);
  float top = 0;
  double e[2] = {};
  for (int k = 0; k < 2; ++k) for (size_t i = 0; i < p->l[k].size(); ++i) top = std::max(top, std::fabs(p->l[k][i])), e[k] += (double)p->l[k][i] * p->l[k][i];
  check(p->trouble.empty() && p->rate == 192000 && p->l[0].size() == L.size() * 4 && p->l[1].size() == p->l[0].size(), "both made at 4 times the rate, equally long");
  check(top <= 0.98f && top > 0.3f, "no peak over full scale  " + std::to_string(top));
  const double again[2] = {al::dsp::integratedLufs(p->l[0].data(), p->r[0].data(), p->l[0].size(), 192000), al::dsp::integratedLufs(p->l[1].data(), p->r[1].data(), p->l[1].size(), 192000)};
  check(std::fabs(again[0] - again[1]) < 0.05, "equally loud  " + std::to_string(again[0]) + " " + std::to_string(again[1]));
  // one tick alone: both versions have it at the same moment, so neither gives itself away by coming late
  std::vector<float> tick(48000 * 3, 0.f);
  for (size_t i = 0; i < tick.size(); ++i) tick[i] = (float)(0.2 * std::sin(i * 0.05));
  tick[72000] += 0.7f;
  auto q = makePair(tick, tick, 48000, 192000, HqPreset::reference, HqPreset::minimum);
  size_t at[2] = {};
  for (int k = 0; k < 2; ++k) for (size_t i = 0; i < q->l[k].size(); ++i) if (std::fabs(q->l[k][i]) > std::fabs(q->l[k][at[k]])) at[k] = i;
  check(std::fabs((double)at[0] - (double)at[1]) < 192 * 0.5, "and neither comes late  " + std::to_string((double)at[0] - (double)at[1]) + " samples of 192 kHz");
  // from one to the other and round the end without a click
  std::vector<float> a(4000), b(4000);
  auto y = makePair(std::vector<float>(tick.begin(), tick.begin() + 48000), {}, 48000, 96000, HqPreset::reference, HqPreset::gentle);
  float last = 0, jump = 0;
  for (int k = 0; k < 60; ++k) { y->play(a.data(), b.data(), 4000, k & 1); for (float v : a) { if (k || &v != &a[0]) jump = std::max(jump, std::fabs(v - last)); last = v; } }
  check(jump < 0.02f, "changed 60 times and gone round twice: no click  " + std::to_string(jump));
  check(!makePair(std::vector<float>(96000, 0.f), {}, 48000, 96000, HqPreset::reference, HqPreset::gentle)->trouble.empty(), "silence is not compared");
}
}  // namespace

int main(int argc, char** argv) {
#ifdef __APPLE__
  std::printf("skipped: no pretend sound cards on a Mac\n");  // here it would change the real ones
  return 0;
#endif
  std::string out = "hifi-out";
  for (int i = 1; i + 1 < argc; i += 2) if (std::string(argv[i]) == "--out") out = argv[i + 1];
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  out = fs::absolute(out).string();
  fs::remove_all(out + "/state");
  fs::create_directories(out + "/state");
  pairChecks();
  song::useThalamus();
  Rig r;
  r.host.dir = out + "/state";
  r.app = std::make_unique<AppCore>(r.host, 0, false);
  auto& P = r.app->frame().prefs;
  auto* A = r.app->arrangement();
  SoundPage* SP = r.app->sound();
  r.app->newSong("");
  check(r.until(20, [&] { return A->stats.loadOk; }), "421Thalamus plays an empty song");
  P.set("audio.output", Json("al-null-1"));
  auto card = [&] { const Json j = r.ask("{\"cmd\":\"running\"}"); const Json* u = j.find("upsample"); return u ? u->getNum("deviceRate") : 0; };
  auto buffer = [&] { return (int)r.ask("{\"cmd\":\"running\"}").getNum("buffer"); };
  r.until(5, [&] { SP->look(); return SP->engineRate() > 0; });
  check(SP->engineRate() > 0, "the engine's rate is known  " + std::to_string(SP->engineRate()));

  // ---- one choice on top
  check(P.text("audio.use") == "own", "as it comes: Own settings, nothing changes by itself");
  P.set("audio.buffer", Json("256"));
  P.set("audio.skipSlow", Json("12"));
  openSettings(r.app->ui(), P, [&](const std::string& id) { r.app->frame().cmds.run(id); }, "audio");
  r.run(1);
  check(r.named("sound is for") && r.named("Best sound") && r.named("Playing live") && r.named("Own settings"), "three buttons on top of the page");
  check(r.click("Best sound") && P.text("audio.use") == "best" && P.text("audio.upsample") == "max" && P.text("audio.buffer") == "1024" && P.text("audio.skipSlow") == "off", "Best sound sets the rows");
  check(r.until(5, [&] { return card() > 300000; }), "and the sound card runs at its highest multiple  " + std::to_string(card()));
  check(r.until(5, [&] { SP->look(); return SP->useLine().find("kHz to your sound card") != std::string::npos; }), "it says so: " + SP->useLine());
  check(!P.flag("audio.bitPerfect"), "Bit-perfect stays off: it would be louder");
  r.shot(out + "/use-best.png");
  check(r.click("Playing live") && P.text("audio.upsample") == "off" && P.text("audio.buffer") == "auto" && P.flag("audio.lowMonitor") && P.text("audio.skipSlow") == "6", "Playing live sets them the other way");
  check(r.until(5, [&] { return card() < 50000; }), "the card's own rate again  " + std::to_string(card()));
  check(r.until(5, [&] { SP->look(); return SP->useLine().rfind("No upsampling", 0) == 0; }), "it says so: " + SP->useLine());
  check(r.click("Own settings") && P.text("audio.buffer") == "256" && P.text("audio.skipSlow") == "12" && P.text("audio.upsample") == "off" && r.until(5, [&] { return buffer() == 256; }), "Own settings brings back what was there");
  r.click("Best sound");
  P.set("audio.buffer", Json("512"));
  check(P.text("audio.use") == "own" && P.text("audio.buffer") == "512" && P.text("audio.upsample") == "max", "a row changed by hand: Own settings, and nothing else moves");
  P.set("audio.use", Json("best"));
  SP->setup("rec", false, false);
  SP->setup("listen", false, false);
  check(P.text("audio.use") == "best", "another setup with the same rows: still Best sound");
  P.set("audio.use", Json("own"));
  check(P.text("audio.buffer") == "512", "and the newest own rows come back");
  P.set("audio.upsample", Json("off"));
  P.set("audio.buffer", Json("auto"));
  r.app->ui().closeLayer(r.app->ui().layers().back());
  r.run(0.5);

  // ---- the listening level
  check(SP->listenLevel() < 0, "no listening level to begin with");
  const double v0 = SP->volume().v;
  SP->setVolume(0.42);
  r.until(4, [&] { return std::fabs(SP->volume().v - 0.42) < 0.005; });
  r.app->frame().cmds.run("audio.listenLevel");
  check(std::fabs(SP->listenLevel() - 0.42) < 0.005, "the command saves the first one  " + std::to_string(SP->listenLevel()));
  SP->setVolume(0.2);
  r.until(4, [&] { return std::fabs(SP->volume().v - 0.2) < 0.005; });
  r.app->frame().cmds.run("audio.listenLevel");
  const bool there = r.until(4, [&] { return std::fabs(SP->volume().v - 0.42) < 0.005; });
  check(there, "then it goes back to it  " + std::to_string(SP->volume().v));
  P.set("audio.output", Json("al-null-2"));
  r.run(1.5);
  check(SP->listenLevel() < 0, "another output has none");
  P.set("audio.output", Json("al-null-1"));
  check(r.until(4, [&] { return std::fabs(SP->listenLevel() - 0.42) < 0.005; }), "each output keeps its own  " + SP->outputUid() + ", kept " + P.text("state.audio.listenLevel"));
  SP->keepListenLevel(false);
  check(SP->listenLevel() < 0, "and it can be forgotten");
  SP->setVolume(v0);

  // ---- a song, a reference at another rate
  song::Song* S = A->song();
  std::vector<float> L(48000 * 20), R(L.size());
  for (size_t i = 0; i < L.size(); ++i) { L[i] = (float)(0.3 * std::sin(i * 0.02) + 0.1 * std::sin(i * 1.9)); R[i] = (float)(0.3 * std::sin(i * 0.03)); }
  std::string err;
  const std::string buf = S->addAudio(L, R, 48000, err);
  S->addAudioTrack(-1, "Tone", buf, 0, "Tone", "test");
  A->edited(true);
  r.run(1);
  check(std::any_of(S->tracks.begin(), S->tracks.end(), [](const auto& t) { return !t.clips.empty(); }), "a song with a tone " + err);

  // ---- a reference at its own rate while the song stands
  {
    const std::string was = P.text("audio.profile"), wav = out + "/ref96.wav";
    P.set("audio.profile", Json("gryphon"));
    check(r.until(6, [&] { SP->look(); return SP->direct().state == 3; }), "a DAC, straight: " + SP->directLine());
    const double home = card();
    std::vector<float> a(96000 * 8);
    for (size_t i = 0; i < a.size(); ++i) a[i] = (float)(0.3 * std::sin(i * 0.01));
    check(smp::writeWav(wav, a, a, 96000), "a file at 96 kHz");
    fm::ObjBuilder ref;
    ref.set(fm::key("path"), fm::Value::str(wav));
    ref.set(fm::key("name"), fm::Value::str("Ref"));
    ref.set(fm::key("lufs"), fm::Value::num(-14));
    S->setSongKey("refs", fm::makeArr({ref.build()}));
    rest::refSelect(*r.app, 0);
    check(r.until(5, [&] { return std::fabs(card() - 96000) < 1; }), "the reference plays: the DAC runs at its rate  " + std::to_string(card()));
    check(r.until(3, [&] { SP->look(); return SP->directLine().find("as the record") != std::string::npos; }), "and the line says so: " + SP->directLine());
    A->play(0);
    check(r.until(5, [&] { return std::fabs(card() - home) < 1; }), "the song starts: back to its rate");
    A->stop();
    rest::refSelect(*r.app, -1);
    P.set("audio.profile", Json(was));
    r.run(1);
  }

  // ---- two filters blind
  r.app->frame().cmds.run("audio.filterTest");
  r.run(0.3);
  rest::FilterTest* T = rest::filterTest();
  check(T && r.named("Start blind test"), "the window opens");
  if (T) {
    r.shot(out + "/filters-1.png");
    r.until(4, [&] { SP->look(); return SP->engineRate() > 0 && SP->engineRate() < 50000; });
    const double home = card();
    r.click("Start blind test");
    check(r.until(40, [&] { return T->step() == rest::FilterTest::Rounds || (T->step() == rest::FilterTest::Choose && !T->trouble().empty()); }) && T->step() == rest::FilterTest::Rounds, "both versions are made and play " + T->trouble());
    check(T->rate() > 300000 && std::fabs(r.ask("{\"cmd\":\"running\"}").getNum("rate") - T->rate()) < 1, "at the card's highest multiple  " + std::to_string(T->rate()));
    r.shot(out + "/filters-2.png");
    check(r.click("Hear A") && T->listening() == 0 && r.click("Hear X") && T->listening() == 2, "A, B and X can be heard");
    for (int i = 0; i < rest::FilterTest::kRounds; ++i) T->answer((T->xIs() == 0) == (i != 3));  // one wrong
    check(T->step() == rest::FilterTest::Liking && T->right() == 7 && T->tested(), "eight rounds, seven right");
    r.shot(out + "/filters-3.png");
    const std::string liked = T->idOf(1);
    check(r.click("B is nicer") && T->step() == rest::FilterTest::Done && T->liked() == 1, "then which is nicer");
    check(r.until(5, [&] { return std::fabs(card() - home) < 1; }), "the output is given back");
    r.shot(out + "/filters-4.png");
    T->use();
    check(P.text("audio.upsampleFilter") == liked && P.text("audio.upsample") == "max", "and it can be used: " + liked);
    check(T->idOf(0) != T->idOf(1) && T->nameOf(0) != T->nameOf(1), "two names");
    P.set("audio.upsample", Json("off"));
    P.reset("audio.upsampleFilter");
    T->stop();
    // the song starts in the middle of it
    r.until(4, [&] { SP->look(); return SP->engineRate() > 0 && SP->engineRate() < 50000; });
    T->begin(false);
    check(r.until(40, [&] { return T->step() == rest::FilterTest::Liking; }), "only which is nicer");
    A->play(0);
    check(r.until(5, [&] { return T->step() == rest::FilterTest::Choose; }) && !T->trouble().empty(), "the song starts: the test ends and says so: " + T->trouble());
    check(!(T->begin(true), T->step() == rest::FilterTest::Making), "never into a song that plays: " + T->trouble());
    A->stop();
    T->begin(true);
    r.app->frame().cmds.run("audio.filterTest");  // shut while it is being made
    r.run(4);
    check(!rest::filterTest() && std::fabs(card() - home) < 1, "shut while it is made: nothing is taken");
  }
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
