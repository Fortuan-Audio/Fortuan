// Fortuan Native: signing in (account/), with a stand-in for the sign-in server (nothing here reaches a real one): a mail
// asked for, the mail's button coming back to this computer, the code, sign-out, a server that is away, and the
// Settings > Account page with the sign in the top bar.
//   fortuan_native_account_test --out DIR     (exit 0 = every check passed)
// Against a running login server on this computer (nothing stands in for the app's side; the server's mail is caught by
// whoever runs it, into a file with the text of the last mail):
//   fortuan_native_account_test --server http://127.0.0.1:PORT --mail FILE
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "account/client.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "song/song.h"

void visit(int port, const std::string& path);  // splice_visit.cpp
namespace fs = std::filesystem;
#if defined(__linux__)
#include <string>
namespace fn::platform { std::string settingsFolder() { return "account-out"; } }  // net_linux.cpp's key file (not used here)
#endif
using namespace fn;
using frame::Json;
using account::Client;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}

const std::string kButton(43, 'b'), kSession(43, 's');

// what the stand-in server knows (shared by every connection to it)
struct Server {
  std::mutex m;
  bool away = false, approved = false, revoked = false;
  int mails = 0, signouts = 0, presences = 0;
  std::string about;  // version, system and country as last told
  std::string artist;
  std::string to, computer, auth;
  int port = 0;
} gS;

struct FakeHttp : ai::Http {
  ai::HttpResponse send(const ai::HttpRequest& r) override {
    std::lock_guard<std::mutex> l(gS.m);
    if (gS.away) return {0, "", "no network", {}};
    const std::string path = r.url.substr(r.url.find('/', r.url.find("//") + 2));
    const Json b = Json::parse(r.body);
    std::string key;
    for (auto& h : r.headers) if (h.first == "Authorization") key = h.second;
    auto ok = [](const std::string& body, int status = 200) { return ai::HttpResponse{status, body, "", {}}; };
    if (path == "/api/health") return ok(R"({"ok":true,"mail":true})");
    if (path == "/api/start" || path == "/api/presence") gS.about = b.get("version") + " " + b.get("system") + " " + b.get("country");
    if (path == "/api/artist") {
      if (b.get("name") == "Taken") return ok(R"({"error":"Name is taken"})", 409);
      gS.artist = b.get("name");
      return ok("{\"artist\":\"" + gS.artist + "\"}");
    }
    if (path == "/api/presence") { ++gS.presences; return ok(R"({"ok":true})"); }
    if (path == "/api/start") {
      gS.computer = b.get("computer");
      gS.port = (int)b.getNum("port");
      gS.approved = false;
      return ok(R"({"id":"req1","wait":"wait1","number":"123456","open":"x"})");
    }
    if (path == "/api/mail") {
      if (b.get("email") == "full@example.com") return ok(R"({"error":"Too many mails. Try again in an hour."})", 429);
      gS.to = b.get("email");
      ++gS.mails;
      return ok(R"({"ok":true,"busy":false})");
    }
    if (path == "/api/open") {
      if (key != "Bearer wait1" || b.get("t") != kButton) return ok(R"({"error":"This button is for another sign-in."})", 410);
      gS.approved = true;
      return ok(R"({"ok":true})");
    }
    if (path == "/api/code") {
      if (b.get("code") != "654321") return ok(R"({"error":"Wrong code."})", 400);
      gS.approved = true;
      return ok(R"({"ok":true})");
    }
    if (path == "/api/wait") {
      if (!gS.approved) return ok(R"({"state":"waiting","mail":"sent"})");
      return ok("{\"state\":\"in\",\"key\":\"" + kSession + "\",\"email\":\"" + gS.to + "\"}");
    }
    if (path == "/api/me") {
      gS.auth = key;
      if (gS.revoked || key != "Bearer " + kSession) return ok(R"({"error":"Not signed in"})", 401);
      return ok("{\"email\":\"" + gS.to + "\",\"artist\":\"" + gS.artist + "\"}");
    }
    if (path == "/api/signout") { ++gS.signouts; return ok(R"({"ok":true})"); }
    return ok(R"({"error":"Not found"})", 404);
  }
};

// one key store for every client, as the computer's own is
struct SharedKeys : ai::KeyStore {
  static ai::MemoryKeyStore& all() { static ai::MemoryKeyStore k; return k; }
  std::string where() const override { return all().where(); }
  std::string get(const std::string& a) override { return all().get(a); }
  bool set(const std::string& a, const std::string& s) override { return all().set(a, s); }
  bool remove(const std::string& a) override { return all().remove(a); }
};

int gFronts = 0;  // times the app was asked to the front
account::Setup setup(std::vector<std::string>* opened = nullptr) {
  account::Setup s;
  s.http = [] { return std::make_unique<FakeHttp>(); };
  s.keys = [] { return std::make_unique<SharedKeys>(); };
  s.front = [] { ++gFronts; };
  s.openUrl = [opened](const std::string& u) { if (opened) opened->push_back(u); return true; };
  s.server = "http://127.0.0.1:9";
  s.computer = "Studio";
  s.every = 0.1;
  s.version = "1.872";
  s.system = "Linux";
  s.country = "BE";
  return s;
}

bool until(Client& c, const std::function<bool()>& done, double seconds = 5) {
  for (double t = 0; t < seconds; t += 0.02) {
    c.pump();
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}
std::string mailsTo() { std::lock_guard<std::mutex> l(gS.m); return gS.to; }

void clients() {
  {
    Client c(setup());
    c.send("nobody");
    check(c.state() == Client::Out && c.note() == "Address needs @, like name@example.com", "no mail for what is no address");
    c.send(" me@example.com ");
    check(c.state() == Client::Starting, "a sign-in starts");
    check(until(c, [&] { return c.state() == Client::Waiting; }), "then it waits for the mail");
    check(mailsTo() == "me@example.com" && gS.computer == "Studio", "the server got the address and this computer's name");
    check(c.port() > 0 && c.port() == gS.port, "it listens on the port it named");
    c.send("me@example.com");
    check(until(c, [&] { return c.note() == "Sent again"; }) && gS.mails == 2, "Send Again sends in the same sign-in");
    visit(c.port(), "/signin?t=short");
    visit(c.port(), "/other?t=" + kButton);
    check(c.state() == Client::Waiting && !gS.approved, "other visits to the port sign nobody in");
    check(gFronts == 0, "nothing comes forward before somebody is in");
    visit(c.port(), "/signin?t=" + kButton);  // the mail's button
    check(until(c, [&] { return c.state() == Client::In; }), "the mail's button signs in");
    check(gFronts == 1, "and the app comes to the front");
    check(c.email() == "me@example.com", "it says who is in");
    check(SharedKeys::all().get("fortuan.session") == kSession, "the key is in the key store");
  }
  {
    Client c(setup());
    c.look(true);
    check(until(c, [&] { return c.state() == Client::In; }) && c.email() == "me@example.com" && gS.auth == "Bearer " + kSession, "still signed in after a restart");
    check(gS.about == "1.872 Linux BE" && gS.presences == 0, "version, system and country go with the sign-in");
    SharedKeys::all().set("fortuan.told", "1");  // another day
    c.look();
    check(until(c, [&] { return SharedKeys::all().get("fortuan.told") != "1"; }) && gS.presences == 1, "on another day they are told again");
    c.look();
    until(c, [] { return false; }, 0.3);
    check(gS.presences == 1, "and at most once a day");
    gS.away = true;
    c.look();
    check(until(c, [&] { return c.server() == Client::Away; }) && c.state() == Client::In, "a server that is away signs nobody out");
    gS.away = false;
    c.reserve("Night Owl");
    check(until(c, [&] { return c.artist() == "Night Owl"; }) && c.note().empty(), "an artist name is reserved");
    c.reserve("Taken");
    check(until(c, [&] { return c.note() == "Name is taken"; }) && c.artist() == "Night Owl", "a taken name says so and changes nothing");
    c.signOut();
    check(c.state() == Client::Out && until(c, [&] { return gS.signouts == 1; }) && SharedKeys::all().get("fortuan.session").empty(), "Sign Out forgets the key and tells the server");
  }
  {
    Client c(setup());
    c.send("me@example.com");
    until(c, [&] { return c.state() == Client::Waiting; });
    c.code("000000");
    check(until(c, [&] { return c.note() == "Wrong code."; }) && c.state() == Client::Waiting, "a wrong code is said, and it goes on waiting");
    c.code("654321");
    check(until(c, [&] { return c.state() == Client::In; }), "the right code signs in");
    gS.revoked = true;
    c.look();
    check(until(c, [&] { return c.state() == Client::Out; }) && SharedKeys::all().get("fortuan.session").empty(), "signed out elsewhere: the key is dropped");
    gS.revoked = false;
  }
  {
    Client c(setup());
    c.send("full@example.com");
    check(until(c, [&] { return c.state() == Client::Out; }) && c.note().rfind("Too many", 0) == 0, "what the server refuses is said");
    c.send("me@example.com");
    until(c, [&] { return c.state() == Client::Waiting; });
    const int port = c.port();
    c.cancel();
    visit(port, "/signin?t=" + kButton);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    c.pump();
    check(c.state() == Client::Out, "Cancel ends it");
  }
  {
    std::vector<std::string> opened;
    Client c(setup(&opened));
    c.otherWays();
    check(until(c, [&] { return c.state() == Client::Waiting; }) && opened.size() == 1 && opened[0] == "http://127.0.0.1:9/in?r=req1", "Other Ways opens the server's page");
  }
  {
    account::Setup s = setup();
    s.server = "http://example.com";
    Client c(std::move(s));
    c.send("me@example.com");
    check(until(c, [&] { return c.state() == Client::Out; }), "nothing goes to a server without https");
  }
}

// the whole way against a real server: the mail's button, as a browser follows it, and the code
void real(const std::string& server, const std::string& mailFile) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  auto mail = [&] { std::ifstream f(mailFile); std::stringstream b; b << f.rdbuf(); return b.str(); };
  account::Setup s = setup();
  s.http = [] { return ai::makePlatformHttp(); };
  s.server = server;
  for (const bool byCode : {false, true}) {
    std::remove(mailFile.c_str());
    SharedKeys::all().remove("fortuan.session");
    Client c(s);
    c.send("me@example.com");
    check(until(c, [&] { return c.state() == Client::Waiting; }, 20), "server: a mail is asked for " + c.note());
    check(until(c, [&] { return !mail().empty(); }, 10), "server: the mail went out");
    const std::string m = mail();
    if (byCode) {
      std::smatch code;
      if (std::regex_search(m, code, std::regex("Type (?:this )?code in Fortuan:\\D{0,12}(\\d{3}) ?(\\d{3})"))) c.code(code[1].str() + code[2].str());
      check(until(c, [&] { return c.state() == Client::In; }, 20), "server: the code signs in " + c.note());
    } else {
      std::smatch link;
      check(std::regex_search(m, link, std::regex("http://127\\.0\\.0\\.1:\\d+/o/[A-Za-z0-9_-]{43}")), "server: the mail has its button");
      ai::HttpRequest r;
      r.url = link.str();
      const auto page = ai::makePlatformHttp()->send(r);
      check(page.body.find("Signed in") != std::string::npos, "server: the button's way ends on this computer");
      check(until(c, [&] { return c.state() == Client::In; }, 20), "server: the button signs in");
    }
    check(c.email() == "me@example.com", "server: it says who is in");
    Client again(s);
    again.look();
    check(until(again, [&] { return again.state() == Client::In; }, 20), "server: the key is good after a restart");
    c.signOut();
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
  }
}

struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(""); }
  bool openUrl(const std::string&) override { return true; }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};

ui::View* in(ui::View* v, const std::string& label) {
  if (v->hidden()) return nullptr;
  if (v->describe() == label) return v;
  for (auto& k : v->children()) if (ui::View* r = in(k.get(), label)) return r;
  return nullptr;
}

void page(const std::string& out) {
  SharedKeys::all().remove("fortuan.session");
  ai::testHttp = [] { return std::unique_ptr<ai::Http>(std::make_unique<FakeHttp>()); };
  TestHost host;
  host.dir = out + "/state";
  AppCore app(host, 0, false);
  const int W = 1500, H = 1000;
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto settle = [&](double s) {
    for (double t = 0; t < s; t += 1 / 60.0) {
      now += 1 / 60.0;
      app.engineReady();  // what a wake from a worker does
      if (!app.needsFrame(now)) continue;
      app.draw(surf->getCanvas(), W * 2, H * 2, 2, now);
      app.frameDone({2.0, -1, 1000 / 60.0});
    }
  };
  auto png = [&](const std::string& n) {
    SkPixmap pm;
    SkFILEWStream f((out + "/" + n).c_str());
    if (surf->peekPixels(&pm)) SkPngEncoder::Encode(&f, pm, {});
  };
  auto find = [&](const std::string& label) -> ui::View* {
    auto L = app.ui().layers();
    for (size_t i = L.size(); i-- > 0;) if (ui::View* r = in(L[i], label)) return r;
    return nullptr;
  };
  auto click = [&](const std::string& label) {
    ui::View* v = find(label);
    if (!v) return false;
    const SkPoint p{v->winRect().centerX(), v->winRect().centerY()};
    app.pointer({PointerEvent::Move, p.x(), p.y()});
    app.pointer({PointerEvent::Down, p.x(), p.y(), 0, 1, 0});
    app.pointer({PointerEvent::Up, p.x(), p.y(), 0, 1, 0});
    settle(0.3);
    return true;
  };
  auto type = [&](const std::string& s) { app.text({s}); settle(0.3); };
  settle(0.2);
  app.frame().cmds.run("settings.account");
  settle(0.8);
  check(find("Email") && find("Send Mail") && find("Other Ways"), "Settings > Account asks for an address");
  png("account-out.png");
  check(click("Send Mail") && find("Type email address"), "Send Mail with an empty field says which field");
  check(click("Email"), "the address field takes a click");
  type("me@example.com");
  check(click("Send Mail"), "Send Mail");
  settle(0.6);
  check(find("6-digit code") && find("Send Again") && find("Cancel"), "waiting: the code field, Send Again, Cancel");
  png("account-waiting.png");
  check(click("6-digit code"), "the code field takes a click");
  type("654 321");
  for (int i = 0; i < 40 && !find("Sign Out"); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); settle(0.1); }
  settle(0.6);
  check(find("Sign Out") != nullptr, "six digits send themselves and sign in");
  png("account-in.png");
  // the sign in the top bar, with a song open
  click("Done");
  const std::string song = out + "/song.421";
  fm::Value v;
  std::string err;
  fm::json::read(R"({"bpm":120,"master":0.8,"mfx":[],"tracks":[{"id":"ta","name":"Lead","kind":"inst","vol":0.8,"pan":0,"inst":{"preset":"saw"},"sends":{},"lanes":[],"clips":[],"fx":[]}]})", v, err);
  song::Song s0;
  s0.openValue(v, "");
  s0.save(song, err);
  check(app.openSong(song), "the app opens a song");
  app.showArrangement(true);
  settle(0.8);
  png("account-bar.png");
  ai::testHttp = nullptr;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "account-out", server, mail;
  for (int i = 1; i + 1 < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out") out = argv[i + 1];
    if (a == "--server") server = argv[i + 1];
    if (a == "--mail") mail = argv[i + 1];
  }
  if (!server.empty()) {
    real(server, mail);
    std::printf("%d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
  }
  std::error_code ec;
  fs::remove_all(out, ec);
  fs::create_directories(out + "/state", ec);
  clients();
  page(out);
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
