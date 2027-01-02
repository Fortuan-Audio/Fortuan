// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: room correction in the whole app (docs/native-ui/room-correction.md): the window, spots in any order, Apply, places, what is kept.
// With 421Thalamus in real time on its null device, whose input is a cable from its output.
//   fortuan_native_room_test --out DIR [--theme NAME]     (exit 0 = every check passed)
//   ... --phone http://127.0.0.1:8791     instead: one spot with the real server and page (phone/tools/together.mjs)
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
#include "../dsp/al_base64.h"
#include "ai/net.h"
#include "core/phone_mic.h"
#include "core/room_fix.h"
#include "core/sound_cards.h"
#include "core/sound_page.h"
#include "core/show_ear.h"
#include "core/speaker_set.h"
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
// The server and a phone in one, in place of the network: it unlocks what Fortuan says and answers like phone/public/page.js.
// What it "hears" is the sweep itself, 0.7 s late, at its own rate.
struct FakePhone {
  std::mutex m;
  std::unique_ptr<phone::Lock> lock;
  std::vector<phone::Bytes> out;
  std::vector<std::string> heard;
  uint32_t next = 0;
  bool here = false;
  al::room::Plan plan;
  static constexpr double kRate = 44100;
  void say(uint8_t kind, const void* p, size_t n) { out.push_back(lock->close(kind, p, n)); ++next; }
  void words(const std::string& s) { std::lock_guard<std::mutex> g(m); say(phone::Lock::Words, s.data(), s.size()); }
  void connect(const std::string& address) {
    std::array<uint8_t, 16> k{};
    const std::string code = address.substr(address.find('#') + 1);
    static const std::string abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    uint32_t bits = 0;
    int have = 0;
    size_t at = 0;
    for (char c : code) if (bits = bits << 6 | (uint32_t)abc.find(c), (have += 6) >= 8 && at < 16) k[at++] = (uint8_t)(bits >> (have -= 8));
    { std::lock_guard<std::mutex> g(m); lock = std::make_unique<phone::Lock>(k, 1); here = true; }
    words("{\"hello\":1,\"rate\":44100,\"processed\":false}");
  }
  std::vector<phone::Bytes> song;         // its pieces; a tenth of a second each, given out as time goes by
  std::chrono::steady_clock::time_point since;
  size_t sung = 0;
  bool gap = false;                       // 10 ms get lost in the middle, and the phone doesn't notice
  void sing(uint32_t take) {
    song.clear(), sung = 0, since = std::chrono::steady_clock::now();
    std::vector<float> all((size_t)(0.7 * kRate), 0.f);
    std::vector<float> l = plan.sound(kRate, 0, 0.1), r = plan.speakers > 1 ? plan.sound(kRate, 1, 0.1) : std::vector<float>(l.size(), 0.f);
    for (size_t i = 0; i < l.size(); ++i) all.push_back(l[i] + r[i]);
    if (gap) all.erase(all.begin() + (long)(3 * kRate), all.begin() + (long)(3.01 * kRate));
    all.resize(all.size() + (size_t)kRate * 2, 0.f);
    for (size_t i = 0; i < all.size(); i += 4410) {
      std::vector<uint8_t> b(8);
      for (int k = 0; k < 4; ++k) b[(size_t)k] = (uint8_t)(take >> 8 * k), b[(size_t)k + 4] = (uint8_t)(i >> 8 * k);
      for (size_t j = i; j < std::min(all.size(), i + 4410); ++j) { const int v = (int)std::lround(all[j] * 32767); b.push_back((uint8_t)v), b.push_back((uint8_t)(v >> 8)); }
      song.push_back(std::move(b));
    }
  }
} gPhone;
struct PhoneHttp : ai::Http {
  ai::HttpResponse download(const std::string&, const std::string&, const std::function<void(int64_t, int64_t)>&, const std::atomic<bool>*) override { return {}; }
  ai::HttpResponse send(const ai::HttpRequest& r) override {
    ai::HttpResponse a;
    a.status = 204;
    if (r.url.find("/api/push/") != std::string::npos) {
      std::lock_guard<std::mutex> g(gPhone.m);
      phone::Lock::Parcel p;
      if (!gPhone.lock || !gPhone.lock->open((const uint8_t*)r.body.data(), r.body.size(), &p)) return a;
      gPhone.heard.emplace_back(p.body.begin(), p.body.end());
      const frame::Json j = frame::Json::parse(gPhone.heard.back());
      if (j.find("rec")) gPhone.sing((uint32_t)j.getNum("rec"));
    } else if (r.url.find("/api/pull/") != std::string::npos) {
      std::this_thread::sleep_for(std::chrono::milliseconds(30));
      std::lock_guard<std::mutex> g(gPhone.m);
      const auto u32 = [&](uint32_t v) { for (int k = 0; k < 4; ++k) a.body += (char)(v >> 8 * k); };
      const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - gPhone.since).count();
      for (; gPhone.sung < gPhone.song.size() && gPhone.sung * 0.1 < t; ++gPhone.sung) gPhone.say(phone::Lock::Sound, gPhone.song[gPhone.sung].data(), gPhone.song[gPhone.sung].size());
      a.status = 200;
      u32(gPhone.next), u32(gPhone.here);
      for (const phone::Bytes& b : gPhone.out) u32((uint32_t)b.size()), a.body.append(b.begin(), b.end());
      gPhone.out.clear();
    } else a.status = 0;
    return a;
  }
};
// --phone: the checks are built without a network on Linux, so curl does it
std::string gOut;
struct CurlHttp : ai::Http {
  std::string base;
  CurlHttp() { static int n = 0; base = gOut + "/http" + std::to_string(n++); }
  ai::HttpResponse download(const std::string&, const std::string&, const std::function<void(int64_t, int64_t)>&, const std::atomic<bool>*) override { return {}; }
  ai::HttpResponse send(const ai::HttpRequest& r) override {
    { std::ofstream(base + ".up", std::ios::binary) << r.body; }
    const std::string cmd = "curl -s --noproxy '*' -m " + std::to_string((int)r.timeoutS) + " -o '" + base + ".down' -w '%{http_code}' " + (r.method == "POST" ? "--data-binary '@" + base + ".up' " : "") + "'" + r.url + "' > '" + base + ".code'";
    ai::HttpResponse a;
    if (std::system(cmd.c_str())) return a;
    std::ifstream(base + ".code") >> a.status;
    std::ifstream f(base + ".down", std::ios::binary);
    a.body.assign(std::istreambuf_iterator<char>(f), {});
    return a;
  }
};
SkPoint mid(const SkRect& r) { return {r.centerX(), r.centerY()}; }
}  // namespace


int main(int argc, char** argv) {
  std::string out = "room-out", theme, server;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
    if (std::string(argv[i]) == "--theme") theme = argv[i + 1];
    if (std::string(argv[i]) == "--phone") server = argv[i + 1];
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
  const std::string kept = out + "/state/rooms.json";
  if (engine && !server.empty()) {
    PhoneMic::server = server, gOut = out;
    ai::testHttp = []() -> std::unique_ptr<ai::Http> { return std::make_unique<CurlHttp>(); };
    App a(out, theme, true);
    RoomFix& r = a.app->room();
    a.run("room.correct");
    r.add();
    r.setSpeakers(1);
    openRoomPhone();
    a.settle(0.4);
    al::room::Plan p;
    p.speakers = 1, p.noise = true;
    std::vector<float> x(96000, 0.f), s = p.sound(48000, 0, 0.1);  // 2 s of nothing, then what the speaker plays; 15 s in all
    x.insert(x.end(), s.begin(), s.end());
    x.resize(15 * 48000, 0.f);
    std::ofstream f(out + "/phone.raw", std::ios::binary);
    for (float v : x) { const int16_t k = (int16_t)std::lround(v * 32767); f.write((const char*)&k, 2); }
    f.close();
    std::printf("address %s\n", r.phone()->address().c_str());
    std::fflush(stdout);
    check(a.until([&] { return r.phone()->here(); }, 30), "the page is there");
    check(a.until([&] { return r.measuring(); }, 30), "Measure on the page starts it");
    check(a.until([&] { return r.live().step == "sweep"; }, 12), "the curve grows");
    check(a.until([&] { return !r.measuring(); }, 25) && r.grade(0) == 3, "the spot is good  " + r.trouble());
    a.settle(1);
    a.png("together.png");
    std::printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
  }
  {
    App a(out, theme, true);
    RoomFix& r = a.app->room();
    check(!r.place() && !r.heard(), "no room to begin with");
    a.run("room.correct");
    check(a.find("room from above") && a.find("room before and after"), "the command opens the window");
    a.png("room-1-empty.png");
    check(a.find("microphone level") && a.find("Which microphone") && !a.find("choice hear correction"), "input, its level and the question mark; nothing to compare yet");
    a.click(mid(a.find("Which microphone")->winRect()));
    check(a.find("microphone kinds") != nullptr, "the question mark shows the kinds of microphone");
    a.png("room-1b-microphones.png");
    check(!a.find("room from above"), "in the place of the room");
    a.click(mid(a.find("Which microphone")->winRect()));
    check(!a.find("microphone kinds") && a.find("room from above"), "and the room is back");
    if (engine) {
      a.until([&] { return a.app->sound()->volume().name != "No output found"; }, 3);
      r.level = -32;
      r.listen(true);
      check(a.until([&] { return r.live().step == "listen"; }, 2), "the microphone's level is shown before anything is measured");
      r.add();
      r.setSpeakers(1);  // the cable hears the left channel only
      r.setCount(3);
      r.setMic("measure");
      a.settle(0.2);
      a.click(mid(a.find("Measure")->winRect()));
      check(r.measuring() && !r.canApply(), "Measure plays the sweep");
      a.settle(3.5);
      const auto points = [&] { int n = 0; for (const auto& v : r.live().db) for (double d : v) n += std::isfinite(d); return n; };
      check(points() > 40 && points() < 200 && r.live().step == "sweep" && r.live().noise.size() == (size_t)al::room::kPoints, "the curve grows while it plays  " + std::to_string(points()));
      a.png("room-2-measuring.png");
      check(a.until([&] { return !r.measuring(); }, 12) && r.grade(0) == 3 && r.measured() == 1, "a spot is heard  " + r.trouble());
      check(r.canApply() && !r.applied() && !r.heard(), "one spot is enough to apply, and nothing sounds different before that");
      r.measure(2, 1);  // any spot, in any order
      check(a.until([&] { return !r.measuring(); }, 12) && r.grade(2) == 3 && r.grade(1) == 0, "the third spot before the second");
      r.measure(2, 2, true);
      check(a.until([&] { return !r.measuring(); }, 20) && r.takes(2) == 3, "two more passes, added to the first");
      a.settle(0.2);
      a.png("room-3-spots.png");
      a.click(mid(a.find("Measure again")->winRect()));
      a.settle(0.5);
      a.click(mid(a.find("Stop")->winRect()));
      check(!r.measuring() && r.takes(0) == 1, "Stop: the spot keeps what it had");
      r.setMic("phone");
      r.measure(1);
      a.settle(3.5);
      check(r.live().rush && points() > 200, "a phone is measured with noise: the whole curve while it plays");
      a.png("room-2b-noise.png");
      check(a.until([&] { return !r.measuring(); }, 12) && r.grade(1) == 3, "and the spot is heard  " + r.trouble());
      r.resetSpot(1);
      r.setMic("measure");
      r.measure(1);
      check(!r.live().rush, "a measuring microphone with the rising tone");
      std::string db, low = al::dsp::packInt16(std::vector<int16_t>((size_t)al::room::kLowLen, 0));
      for (int i = 0; i < al::room::kPoints; ++i) db += i ? ",-20" : "-20";
      a.app->sound()->onRoom(frame::Json::parse("{\"ev\":\"roomsweep\",\"ok\":true,\"sway\":-9,\"side\":[{\"db\":[" + db + "],\"clean\":[" + db + "],\"low\":\"" + low + "\",\"scale\":1}]}"));
      check(r.measuring() && r.live().rush && r.takes(1) == 0, "one that changes its loudness is caught, and measured again with noise");
      r.stop();
      a.settle(1);
      r.resetSpot(2);
      check(r.grade(2) == 0 && r.grade(0) == 3, "one spot is reset, the other stays");
      a.settle(0.5);
      check(!a.app->arrangement()->playing(), "the song stands");
      if (ui::View* h = a.find("choice hear correction")) {
        const SkRect q = h->winRect();
        a.click({q.right() - 12, q.centerY()});
        check(r.previews() && r.heard(), "After: heard before Apply");
        a.click({q.left() + 12, q.centerY()});
        check(!r.previews() && !r.heard(), "Before: as it was");
      } else check(false, "Before and After are there once a spot is measured");
      r.setTarget(2);
      check(!r.heard(), "a setting alone changes nothing you hear");
      r.preview(true);
      check(r.heard(), "unless you listen to it before Apply");
      r.preview(false);
      check(!r.heard(), "and then it is gone again");
      a.settle(0.2);
      a.click(mid(a.find("Apply")->winRect()));
      check(r.applied() && r.on() && r.heard() && !r.canApply(), "Apply: it sounds, and is on");
      check(r.place()->name == "Room 1" && r.place()->fit.trim > -12, "it is Room 1");
      r.compare(true);
      check(r.heard(), "compared: without it, as loud as with it");
      r.compare(false);
      r.check();
      check(a.until([&] { return !r.measuring(); }, 12) && r.checked().ok(), "a check through the correction  " + r.trouble());
      if (r.checked().ok()) {
        const auto& d = r.checked().side[0].db;
        const auto& w = r.place()->fit.side[0].correction;
        const auto k = [](double hz) { return (size_t)std::lround(al::room::pointOf(hz)); };
        const double got = d[k(80)] - d[k(1000)], want = w[k(80)] - w[k(1000)];
        check(std::fabs(got - want) < 1, "hears what the correction does to a straight cable  " + std::to_string(got) + " for " + std::to_string(want));
      }
      r.setAmount(0.5);
      check(r.stale() && r.heard(), "changed since: Apply changes");
      a.settle(0.2);
      a.png("room-4-changed.png");
      a.click(mid(a.find("Apply changes")->winRect()));
      check(!r.stale(), "applied again");
      r.rename("The Club");
      a.app->frame().prefs.set("audio.bitPerfect", frame::Json(true));
      check(!r.heard() && !r.why().empty(), "bit-perfect: nothing in between");
      a.app->frame().prefs.set("audio.bitPerfect", frame::Json(false));
      check(r.heard(), "and back");
      r.setOn(false);
      check(!r.heard(), "off: the sound as it was");
      r.setOn(true);
      std::ofstream(out + "/mic.txt") << "* made up\n20 -3\n100 0\n1000 0\n5000 1\n20000 4\n";
      check(!r.setMicFile(out + "/none.txt") && r.setMicFile(out + "/mic.txt") && r.place()->micName == "mic.txt" && r.stale(), "a microphone's own curve");
      r.setMicFile("");
      check(!r.stale(), "taken away again: as before");
    } else a.app->sound()->onRoom(frame::Json::parse("{\"ev\":\"roomsweep\",\"ok\":true}"));  // an answer nobody waits for
    if (engine) {  // a phone as microphone
      ai::testHttp = []() -> std::unique_ptr<ai::Http> { return std::make_unique<PhoneHttp>(); };
      r.add();  // a place of its own
      openRoomPhone();
      a.settle(0.4);
      check(r.phone() && a.find("code for phone") && a.find("Waiting for phone"), "Your phone: a small window with a code");
      r.measure(0);
      check(!r.measuring() && r.trouble() == "Phone is not connected", "nothing is measured before a phone is there");
      a.png("phone-1-code.png");
      const std::string address = r.phone()->address();
      check(address.size() == PhoneMic::server.size() + 24 && address.find("/#") == PhoneMic::server.size(), "the secret stands behind the #");
      gPhone.connect(address);
      check(a.until([&] { return r.phone()->here(); }, 5) && (a.settle(0.4), !a.find("code for phone")), "the phone is there: the code goes");
      check(a.find("Your phone") != nullptr, "the input is called Your phone");
      const int spots = r.place()->count;
      r.setWho(1);
      check(r.place()->count == 7, "a group: 7 spots");
      r.setWho(0);
      check(r.place()->count == 5 && spots >= 1, "just you: 5 spots");
      r.resetAll();
      r.setMic("measure");  // with the tone
      gPhone.plan.speakers = r.place()->speakers;
      a.settle(0.3);
      const auto said = [&](const std::string& what) { std::lock_guard<std::mutex> g(gPhone.m); for (const std::string& t : gPhone.heard) if (t.find(what) != std::string::npos) return true; return false; };
      check(said("Phone to where you listen"), "the phone shows where to go");
      gPhone.words("{\"do\":\"measure\"}");
      check(a.until([&] { return r.measuring(); }, 3), "Measure on the phone starts it");
      check(a.until([&] { return r.live().step == "sweep"; }, 6), "the curve grows from what the phone hears");
      a.png("phone-2-measuring.png");
      check(a.until([&] { return !r.measuring(); }, 25) && r.grade(0) == 3, "the phone's spot is good  " + r.trouble());
      check(a.until([&] { return said("Move phone to spot 2"); }, 2), "the phone says where to go next");
      a.png("phone-3-next.png");
      gPhone.gap = true;
      r.measure(1);
      check(a.until([&] { return !r.measuring(); }, 25) && r.trouble().find("gap") != std::string::npos && r.takes(1) == 0, "10 ms lost on the way: it says so, and nothing is kept  " + r.trouble());
      gPhone.gap = false;
      r.measure(1);
      a.settle(0.6);
      { std::lock_guard<std::mutex> g(gPhone.m); gPhone.here = false; gPhone.out.clear(); gPhone.song.clear(); }
      check(a.until([&] { return !r.measuring(); }, 5) && r.trouble().find("connection") != std::string::npos && r.takes(1) == 0, "the phone goes away in the middle: it says so, and nothing is kept");
      r.usePhone(false);
      check(!r.phone(), "and the input is back");
      r.remove();
      ai::testHttp = nullptr;
    }
    a.run("room.correct");
    check(!a.find("room from above") && !a.find("room before and after"), "the command shuts the window");
    a.settle(0.2);
  }
  if (engine) {
    check(fs::exists(kept), "kept in the settings folder");
    App a(out, theme, true);
    RoomFix& r = a.app->room();
    a.until([&] { return r.heard(); }, 3);
    check(r.place() && r.place()->name == "The Club" && r.place()->target == 2 && r.place()->amount == 0.5 && r.grade(0) == 3 && r.grade(1) == 0 && !r.canApply(), "the next start knows the place, its spots and what was applied");
    check(r.heard(), "and it is heard again");
    r.remove();
    check(!r.place() && !r.heard(), "deleted: nothing is left of it");
#ifndef _WIN32
    // ---- several sound cards: the engine's two pretend ones
    SoundCards& c = a.app->cards();
    a.run("audio.cards");
    check(a.find("Line them up") != nullptr, "Several sound cards opens");
    const auto L = c.cards();
    check(L.size() == 2 && L[0].on && !L[1].on, "two cards, the one in use leads");
    if (L.size() == 2) {
      a.click(mid(a.find(L[1].name)->winRect()));
      check(c.along() == 1, "a click switches the second one on");
      const auto inStep = [&](const std::string& u) { const auto* s = c.state(u); return s && s->state == "in step"; };
      check(a.until([&] { return inStep(L[1].uid); }, 6), "it is in step");
      a.settle(1);
      a.png("cards-1.png");
      a.click(mid(a.find("Line them up")->winRect()));
      check(c.lining(), "a line-up begins");
      a.settle(0.5);
      a.png("cards-2-lining.png");
      check(a.until([&] { return !c.lining(); }, 12) && c.note().find(L[1].name) != std::string::npos, "the cable hears only the first one, and it says so: " + c.note());
      a.click(mid(a.find("Let it lead")->winRect()));
      check(a.until([&] { return c.leader() == L[1].uid && inStep(L[0].uid); }, 8), "the other one leads, the first follows");
      a.settle(0.8);
      a.png("cards-3-other-leads.png");
      c.setOn(L[0].uid, false);
      a.settle(0.6);
      check(c.along() == 0 && c.later() == 0, "back to one card");
      c.lead(L[0].uid);  // the pretend microphone is a cable from this one
      check(a.until([&] { return c.leader() == L[0].uid; }, 4), "the first one leads again");
      a.settle(0.8);
    }
    a.run("audio.cards");
    // ---- your speakers (docs/native-ui/speaker-setups.md, "The window")
    SpeakerSet& s = a.app->speakers();
    a.run("audio.speakers");
    check(a.find("speakers in the room") != nullptr && s.setup().speakers.empty() && !s.on(), "Speakers opens, empty and off");
    s.edit([](SpeakerSetup& q) { q.level = -3; });
    s.addPair();
    a.settle(0.3);
    check(s.setup().speakers.size() == 2 && s.setup().level == SpeakerSetup::kSafe && s.setup().speakers[0].out == 0 && s.setup().speakers[1].out == 1, "a pair on outputs 1 and 2; the level goes back to -12 dB for speakers nobody has heard");
    check(s.setup().room.speakers[0].at.x + s.setup().room.speakers[1].at.x > s.setup().room.w - 0.02, "and they stand mirrored");
    s.edit([](SpeakerSetup& q) { q.speakers[0].name = "Genelec 8030"; for (auto& o : q.speakers) o.watts = 50, o.amp = 100, o.sens = 86; });
    check(std::fabs(s.limit() + 12) < 0.01 && s.loudest(0) > 85 && s.loudest(0) < 100, "how loud it can get at the seat is worked out");
    s.edit([](SpeakerSetup& q) { q.speakers[1].watts = 2; });
    check(s.limit() < -19.9 && s.limit() > -20.1 && !s.notes().empty(), "a strong amplifier on a weak speaker holds all of them down, and it says so");
    s.edit([](SpeakerSetup& q) { q.speakers[1].watts = 50; });
    const SkRect map = a.find("speakers in the room")->winRect();
    const auto spot = [&](const place::Spot& p) {
      const auto& r = s.setup().room;
      const float k = std::min((map.width() - 70) / (float)r.w, (map.height() - 50) / (float)r.d);
      return SkPoint{map.centerX() + (float)(p.x - r.w / 2) * k, map.centerY() + (float)(p.y - r.d / 2) * k};
    };
    a.png("speakers-1.png");
    const place::Spot was = s.setup().room.speakers[1].at;
    const SkPoint from = spot(was), to{from.x() + 40, from.y() + 50};
    a.ev(PointerEvent::Move, from); a.ev(PointerEvent::Down, from); a.ev(PointerEvent::Move, {from.x() + 15, from.y() + 20}); a.ev(PointerEvent::Move, to);
    a.png("speakers-2-drag.png");
    a.ev(PointerEvent::Up, to);
    check(s.setup().room.speakers[1].at.x > was.x + 0.2 && s.setup().room.speakers[1].at.y > was.y + 0.3, "a speaker is dragged to where it stands");
    check((bool)s.advice() && !s.advised().empty(), "and it says what to move: " + s.advised());
    a.png("speakers-3-advice.png");
    for (int k = 0; k < 12 && s.advice(); ++k) { a.click(mid(a.find("I moved it")->winRect())); a.settle(0.1); }
    check(!s.advice(), "followed step by step, it comes to an end");
    while (s.canUndo()) s.undo();
    check(std::fabs(s.setup().room.speakers[1].at.x - was.x) < 0.001, "and every step can be taken back");
    a.click(mid(a.find("Use these speakers")->winRect()));
    a.settle(0.8);
    s.ask();
    a.settle(0.3);
    check(s.on() && s.why().empty() && s.error(s.setup().speakers[0].id).empty() && s.error(s.setup().speakers[1].id).empty(), "switched on: both play");
    a.click(mid(a.find("Which one?")->winRect()));
    check(s.note().empty(), "which one is it: no complaint  " + s.note());
    s.lineUp();
    check(s.busy(), "a line-up begins");
    a.settle(0.3);
    a.png("speakers-4-lining.png");
    a.until([&] { return !s.busy(); }, 14);
    check(!s.busy() && s.note() == "Microphone does not hear Right", "the cable hears only the first, and the other is named: " + s.note());
    s.addOne(place::Bass);
    s.addOne(place::BackLeft);
    s.addOne(place::BackRight);
    a.settle(0.6);
    s.ask();
    a.settle(0.3);
    check(!s.error(s.setup().speakers[4].id).empty() || s.outputs().size() > 2, "an output that is not there: " + s.error(s.setup().speakers[4].id));
    a.png("speakers-5-five.png");
    // one track to one speaker
    {
      song::Song* q = a.app->arrangement()->song();
      a.run("track.newAudio");
      const int t = a.app->arrangement()->selTrack;
      auto items = s.items(t);
      check(items.size() == 9 && items[0].checked && items[2].label == "1  Genelec 8030" && items[7].label == "Pair in Front 1 + 2" && items[8].label == "Pair Behind You 4 + 5", "the output menu names every speaker and both pairs: " + std::to_string(items.size()));
      if (items.size() > 2) items[2].run();
      a.settle(0.2);
      check(q->tracks[(size_t)t].speaker == "1" && s.sentTo(0) == q->tracks[(size_t)t].name, "it goes to speaker 1 alone, and its row says so");
      std::string got;
      a.app->arrangement()->engine().send("{\"cmd\":\"speakerroutes\"}", [&](const std::string& j) { got = j; });
      a.until([&] { return !got.empty(); }, 2);
      check(got.find("\"bus\":0") != std::string::npos, "the engine has the route: " + got);
      q->undo();
      a.app->arrangement()->edited(true);
      a.settle(0.2);
      check(q->tracks[(size_t)t].speaker.empty() && s.sentTo(0).empty(), "undo: with the rest of the song again");
    }
    // a curve for each speaker: what is kept goes to the engine again, and it rests while room correction is on
    s.edit([](SpeakerSetup& k) { k.speakers[0].cuts = {{80, -3, 2}, {300, -1.5, 4}}; k.speakers[0].curved = true; });
    a.settle(0.2);
    {
      std::string got;
      a.app->arrangement()->engine().send("{\"cmd\":\"speakerroom\"}", [&](const std::string& j) { got = j; });
      a.until([&] { return !got.empty(); }, 2);
      check(got.find("[[80,-3,2],[300,-1.5,4]]") != std::string::npos, "the engine has the curve: " + got);
    }
    {
      const SkRect rows = a.find("speaker list")->winRect();
      a.click({rows.left() + 60, rows.top() + 10});
      a.settle(0.2);
    }
    a.png("speakers-6-curve.png");
    // an audience: kept in the room, and how loud it is for who stands nearest
    {
      const place::Room was = s.setup().room;
      const double alone = s.loudest(0);
      s.edit([](SpeakerSetup& k) { k.room.w = 9; k.room.d = 12; k.room.wide = 20; k.room.deep = 7; k.room.seat = {1, 11, 1.6}; });
      const place::Room& r = s.setup().room;
      check(r.wide <= 8.41 && r.seat.x - r.wide / 2 > 0.29 && r.seat.y + r.deep / 2 < 11.71, "an audience stays inside the walls");
      const auto said = s.notes();
      check(std::any_of(said.begin(), said.end(), [](const std::string& n) { return n.find("Front row gets about") == 0; }), "the front row gets more, and it says so");
      a.settle(0.2);
      a.png("speakers-8-audience.png");
      s.edit([&](SpeakerSetup& k) { k.room = was; });
      check(std::fabs(s.loudest(0) - alone) < 0.01, "and alone again");
    }
    // one driver alone: it gets its part, and never an output that plays the whole song when speakers are off
    {
      const SpeakerSetup was = s.setup();
      s.edit([](SpeakerSetup& k) { k.room.speakers[1].kind = "tweeter"; k.speakers[1].from = 20; });
      check(s.setup().speakers[1].from >= 1000 && s.setup().speakers[1].upto == 0, "a tweeter gets no lows, whatever is typed: from " + std::to_string((int)s.setup().speakers[1].from) + " Hz");
      check(s.setup().speakers[1].out < 2 ? s.risky(1) && !s.error(s.setup().speakers[1].id).empty() : !s.risky(1), "and an output from 3 on, or silence: " + s.error(s.setup().speakers[1].id));
      a.settle(0.2);
      a.png("speakers-7-driver.png");
      s.edit([&](SpeakerSetup& k) { k.speakers[1].out = 1; k.speakers[1].card = ""; });
      check(s.risky(1), "output 2 is refused");
      s.edit([&](SpeakerSetup& k) { k.room = was.room; });
      s.edit([&](SpeakerSetup& k) { k.speakers = was.speakers; });
      check(!s.risky(1) && s.setup().speakers[0].cuts.size() == 2, "and back");
    }
    a.app->frame().prefs.set("audio.bitPerfect", frame::Json(true));
    a.settle(0.3);
    check(!s.why().empty(), "Bit-perfect is on: they rest, and it says why");
    a.app->frame().prefs.set("audio.bitPerfect", frame::Json(false));
    a.settle(0.3);
    a.run("audio.speakers");
    check(!a.find("speakers in the room"), "the command shuts the window");
    // ---- the microphone that listens along (docs/native-ui/listening-mic.md)
    ShowEar& e = a.app->ear();
    a.run("live.listenAlong");
    check(a.find("difference from soundcheck") && !e.on() && !e.hasCheck(), "Listening microphone opens, off, without a soundcheck");
    a.click(mid(a.find("Listen along")->winRect()));
    check(a.until([&] { return e.on() && e.state() == "Waits for music"; }, 6) && e.state() == "Waits for music", "switched on, it waits for music: " + e.state());
    a.click(mid(a.find("Take soundcheck")->winRect()));
    check(a.until([&] { return e.waits(); }, 3), "the soundcheck waits for music, too");
    {
      std::string check22 = "[", bands = "[";
      for (int k = 0; k < ShowEar::kBands; ++k) check22 += (k ? ",[-20,1]" : "[-20,1]"), bands += std::string(k ? "," : "") + (k < 3 ? "null" : k > 16 ? "-7.5" : "0.6");
      e.event(frame::Json::parse("{\"ev\":\"showwatch\",\"state\":\"watching\",\"peak\":-22,\"check\":" + check22 + "]}"));
      check(e.hasCheck() && e.state() == "As at soundcheck", "a soundcheck comes: it is kept");
      const std::string w = "[{\"id\":\"treble\",\"db\":-7.5,\"hz\":5000}]";
      e.event(frame::Json::parse("{\"ev\":\"showwatch\",\"state\":\"watching\",\"peak\":-22,\"compares\":true,\"level\":-0.4,\"bands\":" + bands + "],\"warnings\":" + w + ",\"fresh\":" + w + "}"));
      a.settle(0.3);
      check(e.now().size() == 1 && e.said()[0].what == "Treble is 8 dB weaker than at soundcheck" && !e.bands()[0].sure && e.bands()[20].db < -7, "a warning in words: " + e.said()[0].what);
      a.png("ear-1.png");
    }
    a.click(mid(a.find("Listen along")->winRect()));
    check(!e.on(), "and off");
    a.run("live.listenAlong");
#endif
  }
#ifndef _WIN32
  if (engine) {
    App a(out, theme, true);
    const SpeakerSet& s = a.app->speakers();
    check(s.setup().speakers.size() == 5 && s.on() && s.setup().speakers[0].name == "Genelec 8030" && s.setup().room.speakers[2].kind == "sub", "the next start knows your speakers");
  }
#endif
  {  // a place that 1.867 measured: one curve for both speakers
    std::string db, clean;
    for (int i = 0; i < al::room::kPoints; ++i) db += (i ? "," : "") + std::to_string(al::room::bellDb({80, 9, 3}, al::room::pointHz(i)) - 30), clean += i ? ",50" : "50";
    fs::remove_all(out + "/state", ec);
    fs::create_directories(out + "/state");
    std::ofstream(kept) << "{\"now\":0,\"places\":[{\"name\":\"Old\",\"output\":\"\",\"target\":0,\"amount\":1,\"spots\":[{\"db\":[" + db + "],\"clean\":[" + clean + "]}]}]}";
    App a(out, theme);
    RoomFix& r = a.app->room();
    check(r.place() && r.place()->name == "Old" && r.applied() && !r.stale() && r.measured() == 1, "a place of 1.867 opens, and what was applied stays");
    check(r.place() && r.place()->fit.ok && r.place()->fit.side.size() == 1 && r.place()->fit.side[0].correction[(size_t)std::lround(al::room::pointOf(80))] < -5, "its peak is still cut");
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
