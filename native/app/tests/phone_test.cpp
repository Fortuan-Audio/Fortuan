// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a phone as a controller, on the whole app (AppCore, the real song) and over real sockets on this computer: who gets
// in, what a finger does, what the phone sees, the mouse that walks over. Without --serve it checks all of it by itself.
//   fortuan_native_phone_test [--out DIR] [--serve PORT]
// --serve keeps the app open for a real browser (tests/phone_page.mjs): lines on stdin (allow, state, view, quit), answers on stdout.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

#include "rest/helper_plan.h"
#include "rest/one_place.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "ctl/controllers.h"
#include "devices/dock.h"
#include "devices/panel.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "json.h"
#include "platform/fontmgr.h"
#include "rest/rest.h"
#include "rest/rest_util.h"

namespace fs = std::filesystem;
using namespace fn;
using namespace fn::ctl;
using frame::Json;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s phone: %s\n", ok ? "ok  " : "FAIL", what.c_str());
  std::fflush(stdout);
  if (!ok) ++gFails;
}
bool has(const Json& j, const char* k) { for (auto& [n, v] : j.o) if (n == k) return true; return false; }
struct TestHost : Host {
  std::string dir;
  bool held = false;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  bool holdPointer(bool on) override { held = on; return true; }
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(""); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

// a phone's side of the line, as plain as can be
class Client {
 public:
  ~Client() { bye(); }
  bool open(int port) {
    bye();
    fS = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#ifdef _WIN32
    DWORD t = 50;
#else
    timeval t{0, 50000};
#endif
    ::setsockopt(fS, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof t);
    return ::connect(fS, (sockaddr*)&a, sizeof a) == 0;
  }
  void put(const std::string& s) { ::send(fS, s.data(), (int)s.size(), 0); }
  std::string get() { char b[65536]; const auto n = ::recv(fS, b, sizeof b, 0); fGone = n == 0; return n > 0 ? std::string(b, (size_t)n) : ""; }
  bool gone() const { return fGone; }
  void say(const std::string& s, int op = 1) {  // a browser's frames are masked
    std::string f(1, (char)(0x80 | op));
    if (s.size() < 126) f += (char)(0x80 | s.size());
    else { f += (char)(0x80 | 126); f += (char)(s.size() >> 8); f += (char)(s.size() & 255); }
    const char m[4] = {7, 1, 9, 3};
    f.append(m, 4);
    for (size_t i = 0; i < s.size(); ++i) f += (char)(s[i] ^ m[i & 3]);
    put(f);
  }
  void bye() {
    if ((long long)fS < 0) return;
#ifdef _WIN32
    ::closesocket(fS);
#else
    ::close(fS);
#endif
    fS = -1;
  }
  std::string buf;

 private:
#ifdef _WIN32
  SOCKET fS = (SOCKET)-1;
#else
  int fS = -1;
#endif
  bool fGone = false;
};
std::string request(const std::string& path, int port, const std::string& more, std::string host = "") {
  if (host.empty()) host = "localhost:" + std::to_string(port);
  return "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\n" + more + "\r\n";
}
std::string upgrade(const std::string& origin) {
  return "Origin: " + origin + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n";
}
}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  WSADATA wd;
  WSAStartup(MAKEWORD(2, 2), &wd);
#endif
  std::string out = "phone-out";
  int serve = 0;
  for (int i = 1; i + 1 < argc; ++i) {
    if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
    if (!std::strcmp(argv[i], "--serve")) serve = std::atoi(argv[i + 1]);
  }
  std::error_code ec;
  fs::remove_all(out + "/settings", ec);
  fs::create_directories(out + "/settings");
  TestHost host;
  host.dir = out + "/settings";
  auto app = std::make_unique<AppCore>(host, 0, false);
  const int W = 1400, H = 900;
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H));
  double now = 0;
  auto drawn = std::chrono::steady_clock::now();
  Phone& P = app->controllers()->phone();
  auto step = [&] {
    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    const auto real = std::chrono::steady_clock::now();
    now += std::chrono::duration<double>(real - drawn).count();
    drawn = real;
    P.pump();
    if (!app->needsFrame(now)) return;
    app->draw(surf->getCanvas(), W, H, 1, now);
    app->frameDone({2.0, -1, 16.7});
  };
  auto wait = [&](int ms) { for (int i = 0; i < ms / 8; ++i) step(); };
  auto shot = [&](const std::string& name) {
    SkFILEWStream f((out + "/" + name).c_str());
    SkPixmap pm;
    if (surf->makeImageSnapshot()->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  };
  check(app->newSong("beat"), "a new song opens");
  wait(100);
  ui::ArrangeScreen* A = app->arrangement();
  song::Song* S = A->song();
  Model& M = app->controllers()->hub().model();
  app->showDevices(true);
  wait(100);

  if (serve) {
    P.touch(0, 0, 0, 0);  // nothing is selected yet: nothing happens
    P.touch(2, 0, 0, 0);
    app->controllers()->osc().apply(osc::Msg("/track/5/select", 1.0));
    P.setPort(serve);
    P.setOn(true);
    std::printf("open %d %s\n", P.on(), P.error().c_str());
    std::fflush(stdout);
    std::mutex mu;
    std::vector<std::string> in;
    std::thread([&] { std::string s; while (std::getline(std::cin, s)) { std::lock_guard<std::mutex> l(mu); in.push_back(s); } std::lock_guard<std::mutex> l(mu); in.push_back("quit"); }).detach();
    for (bool go = true; go;) {
      wait(16);
      std::vector<std::string> q;
      { std::lock_guard<std::mutex> l(mu); q.swap(in); }
      for (const std::string& s : q) {
        if (s == "allow") for (auto& [id, d] : std::map<std::string, Phone::Dev>(P.devices())) if (d.is == Phone::Is::Asks) { std::printf("code %s\n", d.code.c_str()); P.set(id, Phone::Is::Always); }
        if (s == "window") app->frame().cmds.run("phone.panel");
        if (s == "play") app->frame().cmds.run("transport.play");
        if (s.rfind("shot ", 0) == 0) { wait(300); shot(s.substr(5)); std::printf("shot\n"); }
        if (s.rfind("mouse ", 0) == 0) { double x = 0, y = 0; int b = -1, e = -1; std::sscanf(s.c_str() + 6, "%lf %lf %d %d", &x, &y, &b, &e); std::printf("mouse %d\n", P.mouse(x, y, b, e)); }
        if (s == "state") {
          const auto d = app->controllers()->hub().follow().device();
          Json j = Json::object();
          j.set("sel", A->selTrack).set("playing", M.playing()).set("volume", M.param("hd:" + S->tracks[0].id).norm).set("knob", d.ids.empty() ? -1. : M.param(d.ids[0]).norm).set("device", d.name()).set("phones", (int)P.devices().size());
          std::printf("state %s\n", j.dump().c_str());
        }
        if (s == "quit") go = false;
        std::fflush(stdout);
      }
    }
    app.reset();
    std::fflush(stdout);
    std::_Exit(0);  // the thread that waits for a line can't be woken
  }

  // ---- off, then on
  check(!P.on(), "off until the user turns it on");
  int port = 24210;
  for (; port < 24260; ++port) { P.setPort(port); P.setOn(true); if (P.on()) break; }
  check(P.on(), "it opens " + P.error());
  auto talk = [&](Client& c, int ms) { std::string r; for (int i = 0; i < ms / 58; ++i) { step(); r += c.get(); if (c.gone()) break; } return r; };
  Client c;
  c.open(port);
  c.put(request("/", port, ""));
  std::string r = talk(c, 600);
  check(r.find("200") < 20 && r.find("<title>") != std::string::npos && r.find("Content-Security-Policy") != std::string::npos, "it gives its page");
  c.open(port);
  c.put(request("/", port, "", "evil.example.com"));
  check(talk(c, 400).find("<title>") == std::string::npos, "not to a name of the internet");
  c.open(port);
  c.put(request("/settings.json", port, ""));
  check(talk(c, 400).find("200") > 20, "and no other file");
  c.open(port);
  c.put(request("/ws", port, upgrade("http://evil.example.com")));
  check(talk(c, 400).find("101") > 20, "another web site can't talk to it");
  auto join = [&](Client& x, const std::string& hello) {
    x.open(port);
    x.buf.clear();
    x.put(request("/ws", port, upgrade("http://localhost:" + std::to_string(port))));
    const std::string a = talk(x, 400);
    x.say(hello);
    return a.find("101") < 20 && a.find("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos;
  };
  auto hear = [&](Client& x, int ms) {  // everything it is told, one JSON object after the other; pictures as "<bytes"
    std::vector<std::string> o;
    x.buf += talk(x, ms);
    for (size_t i = 0; i + 2 <= x.buf.size();) {
      const int op = x.buf[i] & 15;
      size_t n = (unsigned char)x.buf[i + 1], h = 2;
      if (n == 126 && i + 4 <= x.buf.size()) { n = (unsigned char)x.buf[i + 2] << 8 | (unsigned char)x.buf[i + 3]; h = 4; }
      else if (n == 127 && i + 10 <= x.buf.size()) { n = 0; for (int k = 0; k < 8; ++k) n = n << 8 | (unsigned char)x.buf[i + 2 + (size_t)k]; h = 10; }
      if (i + h + n > x.buf.size()) { x.buf.erase(0, i); return o; }
      o.push_back((op == 2 ? "<" : "") + x.buf.substr(i + h, n));
      i += h + n;
    }
    x.buf.clear();
    return o;
  };
  const std::string t0 = S->tracks[0].id;
  Client ph;
  check(join(ph, R"({"key":"0123456789abcdef0123456789abcdef","name":"<b>Fold\n</b>"})"), "its own page can");
  auto h = hear(ph, 400);
  std::string key;
  for (auto& s : h) if (const Json j = Json::parse(s); has(j, "key")) key = j.get("key");
  check(key.size() == 32 && key != "0123456789abcdef0123456789abcdef", "it gets a secret of ours, not one it chose");
  check(P.devices().size() == 1 && P.devices().begin()->second.is == Phone::Is::Asks && P.devices().begin()->second.name.find('\n') == std::string::npos, "and has to ask");
  const double v0 = M.param("hd:" + t0).norm;
  const std::string code = P.devices().empty() ? "" : P.devices().begin()->second.code;
  ph.say(R"(["/track/1/volume",0.1])");
  ph.say(R"(["/play",1])");
  ph.say(R"(["/window",1,800])");
  h = hear(ph, 400);
  bool told = false;
  for (auto& s : h) told |= s.find("\"v\"") != std::string::npos || s[0] == '<';
  check(M.param("hd:" + t0).norm == v0 && !M.playing() && !told, "before that it changes nothing and sees nothing");
  app->frame().cmds.run("phone.panel");
  wait(200);
  check(rest::findSheet("phone") != nullptr, "the window opens");
  shot("phone-asks.png");
  // Native Instruments' licence: one computer at a time, so all of theirs run on the helper, or all here (one_place.h)
  {
    auto found = [](const char* path, const char* vendor) { plug::Found f; f.path = path; f.uid = "u"; f.vendor = vendor; return f; };
    const std::vector<plug::Found> list = {found("massive", "Native Instruments"), found("kontakt", "Native Instruments GmbH"), found("q", "FabFilter")};
    const std::vector<std::string> one = {"massive|u"};
    check(rest::onHelper(one, {}, list) == std::vector<std::string>{"kontakt|u", "massive|u"}, "one of theirs takes all of theirs to the helper");
    check(rest::onHelper({"q|u"}, {}, list) == std::vector<std::string>{"q|u"}, "another maker moves one plug-in at a time");
    check(rest::onHelper({"massive|u", "q|u"}, {"native instruments"}, list) == std::vector<std::string>{"q|u"}, "one cannot run there: all of theirs run here");
    check(rest::choose({"massive|u", "kontakt|u", "q|u"}, "kontakt|u", false, list) == std::vector<std::string>{"q|u"}, "Here brings all of theirs back");
  }

  // what a helper says it can do, and which tracks it should take (helper_plan.h)
  {
    auto found = [](const char* name, const char* path, const char* version) { plug::Found f; f.name = name; f.path = path; f.uid = name; f.vendor = "FabFilter"; f.version = version; return f; };
    const plug::Found serum = found("Serum", "/here/Serum.vst3", "1.35"), q = found("Pro-Q", "/here/q.clap", "4.0"), l = found("Pro-L", "/here/l.vst3", "2.0");
    const std::string text = rest::abilitiesText("1.883", "win-x64", 16, {found("Serum", "C:\\secret\\Serum.vst3", "1.36"), found("Pro-Q", "C:\\q.vst3", "4.0"), l});
    check(text.find("secret") == std::string::npos, "a helper never tells where its files lie");
    const rest::Abilities h = rest::readAbilities(text, true);
    check(h.ok && h.same && h.cores == 16 && h.version == "1.883" && rest::systemName(h.platform) == "Windows" && h.plugins.size() == 3, "what it says is read back");
    const auto miss = rest::lacks({serum, q, l, q}, h);
    check(miss.size() == 2 && miss[0].name == "Serum" && miss[0].there == "1.36" && miss[1].name == "Pro-Q" && miss[1].there.empty(), "another version and another format are named, each once");
    for (const char* bad : {"", "[]", "{", "{\"v\":0}", "{\"v\":\"x\",\"plugins\":5}"}) check(!rest::readAbilities(bad, true).ok, std::string("nonsense is no answer: ") + bad);
    auto track = [](const char* id, std::vector<plug::Found> p, double pct) { rest::HelperTrack t; t.id = id; t.plugs = std::move(p); t.pct = pct; return t; };
    std::vector<rest::HelperTrack> T = {track("light", {l}, 3), track("heavy", {l}, 20), track("heaviest", {serum, l}, 60), track("lacks", {l, q}, 70), track("hand", {l}, 90), track("unknown", {l}, -1)};
    T[4].byHand = true;
    check(rest::worthSending(T, h) == std::vector<std::string>{"heaviest", "heavy"}, "the heavy ones go, the heaviest first; played by hand, lacking and unmeasured ones stay");
    check(rest::worthSending(T, rest::readAbilities(text, false)).empty(), "to another version of Fortuan nothing goes");
    check(rest::fullCode("ABCD-2345-EFGH") && !rest::fullCode("ABCD-2345"), "a code has twelve signs");
  }

  // the helper computer's window stands on the same kind of sheet
  app->frame().prefs.set("helper.key", frame::Json(std::string("ABCD2345EFGH")));
  app->frame().prefs.set("helper.on", frame::Json(std::string("on")));
  app->frame().cmds.run("helper.panel");
  wait(300);
  check(rest::findSheet("helper") != nullptr, "the helper computer's window opens");
  shot("helper.png");
  app->frame().prefs.set("helper.on", frame::Json(std::string()));
  app->frame().cmds.run("helper.panel");  // switched off again
  wait(200);
  if (rest::Sheet* sh = rest::findSheet("helper")) sh->close();
  app->frame().cmds.run("phone.panel");
  wait(100);

  P.set(key, Phone::Is::Always);
  h = hear(ph, 500);
  Json all;
  for (auto& s : h) if (const Json j = Json::parse(s); has(j, "v")) for (auto& [k, v] : j.find("v")->o) all.set(k, v);
  check(code.size() == 4 && has(all, "/track/1/name") && has(all, "/knob/1/name") && has(all, "/selected"), "allowed: it gets the whole picture");
  wait(150);
  shot("phone-allowed.png");

  // ---- what a finger does
  ph.say(R"(["/track/1/volume/z",1])");
  ph.say(R"(["/track/1/volume",0.4])");
  wait(100);
  check(std::fabs(M.param("hd:" + t0).norm - .4) < .001, "its fader moves the song's");
  ph.say(R"(["/track/1/volume/z",0])");
  ph.say(R"(["/track/5/select",1])");
  wait(200);
  const auto d = app->controllers()->hub().follow().device();
  ph.say(R"(["/knob/1",0.3])");
  wait(100);
  check(!d.ids.empty() && std::fabs(M.param(d.ids[0]).norm - .3) < .1, "its knob turns " + d.name());
  ph.say(R"(["/play",1])");
  wait(100);
  check(M.playing(), "Play plays");
  ph.say(R"(["/stop",1])");
  wait(100);
  for (const char* s : {R"(["/file/open","x"])", R"(["/quit",1])", R"(["/track/1/delete",1])", R"([1e999,2])", R"([[[[)", R"({"key":5})", R"(["/key",-1e30,1e30,1e30])", R"(["/touch",9,9,9,9])", R"(["/knob/1","loud"])"}) ph.say(s);
  wait(150);
  check(S->tracks[0].id == t0 && P.any(), "nonsense does nothing");
  ph.say(R"(["/key",0,40,0])");

  // ---- the device's window
  ph.say(R"(["/track/5/select",1])");
  wait(200);
  ph.say(R"(["/window",1,700])");
  h = hear(ph, 900);
  Json sh;
  std::string jpeg;
  for (auto& s : h) { if (s[0] == '<') jpeg = s.substr(1); else if (const Json j = Json::parse(s); has(j, "shot")) sh = *j.find("shot"); }
  check(jpeg.size() > 2000 && (unsigned char)jpeg[0] == 0xff && sh.getNum("w") == 700, "the selected device comes as a picture " + std::to_string((int)sh.getNum("w")) + " x " + std::to_string((int)sh.getNum("h")) + ", " + std::to_string(jpeg.size() / 1000) + " kB");
  { SkFILEWStream f((out + "/phone-device.jpg").c_str()); f.write(jpeg.data(), jpeg.size()); }
  auto inst = [&] { return fm::json::toText(S->trackValue(4).get("inst")); };
  const std::string was = inst();
  int hits = 0;  // a finger drags over the whole panel, line by line: a dial has to move
  for (int y = 1; y < 8 && !hits; ++y)
    for (int x = 1; x < 16 && !hits; ++x) {
      const std::string at = std::to_string(x / 16.) + "," + std::to_string(y / 8.);
      ph.say("[\"/touch\",0," + at + "]");
      ph.say("[\"/touch\",1," + std::to_string(x / 16.) + "," + std::to_string(std::max(0., y / 8. - .2)) + "]");
      ph.say("[\"/touch\",2," + std::to_string(x / 16.) + "," + std::to_string(std::max(0., y / 8. - .2)) + "]");
      wait(60);
      hits += inst() != was;
    }
  check(hits > 0, "a finger on the picture turns a dial of the device");
  ph.say(R"(["/window",0])");
  h = hear(ph, 300);
  h = hear(ph, 500);
  bool still = true;
  for (auto& s : h) still &= s[0] != '<';
  check(still, "no more pictures once it looks elsewhere");

  // ---- the mouse walks over
  auto move = [&](float x, float y, PointerEvent::Kind k = PointerEvent::Move) { PointerEvent e; e.kind = k; e.x = x; e.y = y; app->pointer(e); };
  move(W - 1, 450);
  check(!host.held, "the mouse stays here until that is turned on");
  move(600, 450);
  app->frame().prefs.set("phone.mouse", Json(std::string("right")));
  move(W - 1, 450);
  check(host.held, "pushed against the edge it goes over");
  move(W + 40, 460);
  move(W + 40, 460, PointerEvent::Down);
  move(W + 40, 460, PointerEvent::Up);
  h = hear(ph, 300);
  std::string m;
  for (auto& s : h) if (s.find("\"mouse\"") != std::string::npos) m += s;
  check(m.find("[41,10,-1]") != std::string::npos && m.find("[0,0,1]") != std::string::npos && m.find("[0,0,0]") != std::string::npos, "and moves and presses there " + m);
  ph.say(R"(["/mouse/back"])");
  wait(100);
  check(!host.held, "back at the phone's edge it is here again");
  move(600, 450);
  move(W - 1, 450);
  KeyEvent esc;
  esc.key = Key::Escape;
  esc.down = true;
  app->key(esc);
  check(!host.held, "Escape brings it back too");
  move(600, 450);
  move(W - 1, 450);
  check(host.held, "over once more");

  // ---- it goes away, and comes back
  ph.bye();
  wait(200);
  check(!host.held && !P.any(), "a phone that goes away gives the mouse back");
  Client again;
  join(again, "{\"key\":\"" + key + "\",\"name\":\"Fold\"}");
  h = hear(again, 400);
  bool ok = false;
  for (auto& s : h) ok |= has(Json::parse(s), "ok");
  check(ok && P.devices().size() == 1, "allowed always: it is known by its secret");
  P.forget(key);
  hear(again, 300);
  check(P.devices().empty() && !P.any(), "forgotten: out");
  join(again, "{\"key\":\"" + key + "\",\"name\":\"Fold\"}");
  h = hear(again, 400);
  ok = false;
  for (auto& s : h) ok |= has(Json::parse(s), "ok");
  check(!ok, "and it has to ask again");
  P.setOn(false);
  Client late;
  check(!late.open(port), "off: nobody answers");
  app.reset();
  std::printf("%s%d failed\n", gFails ? "FAIL: " : "ok: ", gFails);
  return gFails ? 1 : 0;
}
