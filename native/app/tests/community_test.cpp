// Fortuan Native: the Community window (community/) with a stand-in for the server (nothing here reaches a real one):
// what others wrote and shared is not trusted, a preview made here is what the server takes, and the window in the app:
// signed out, the rooms, a post and a reply, shared music heard and fetched, a file shared, no network while it is closed.
//   fortuan_native_community_test --out DIR     (exit 0 = every check passed)
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "community/client.h"
#include "core/safe_text.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "samples/library.h"

namespace fs = std::filesystem;
using namespace fn;
using frame::Json;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
const std::string kSession(43, 's'), kPost = "post00000001", kSound = "item00000001", kPreset = "item00000002";

struct Server {
  std::mutex m;
  std::vector<std::string> calls;  // "GET posts?room=how"
  std::string auth, lastBody, lastType, wav;
  bool closed = false, away = false;
  bool replied = false;
} gS;

std::string peaks() {
  std::string p;
  for (int i = 0; i < 200; ++i) p += i % 20 < 10 ? "E7" : "Xj";
  return p;
}

// as long as the server lets a text be (5000 characters), in letters of two bytes, and one of one so that a cut can fall inside a letter
std::string longText() {
  std::string t = "a";
  for (int i = 0; i < 4990; ++i) t += "\xD0\xB6";
  return t + " the end";
}

struct FakeHttp : ai::Http {
  ai::HttpResponse send(const ai::HttpRequest& r) override {
    std::lock_guard<std::mutex> l(gS.m);
    const std::string path = r.url.substr(r.url.find('/', r.url.find("//") + 2));
    auto ok = [](const std::string& body, int status = 200) { return ai::HttpResponse{status, body, "", {}}; };
    if (path == "/api/start") return ok(R"({"id":"req1","wait":"wait1"})");
    if (path == "/api/mail") return ok(R"({"ok":true})");
    if (path == "/api/code") return ok(R"({"ok":true})");
    if (path == "/api/wait") return ok("{\"state\":\"in\",\"key\":\"" + kSession + "\",\"email\":\"me@example.com\"}");
    if (path == "/api/me") return ok(R"({"email":"me@example.com","artist":"Night Owl"})");
    if (path.rfind("/api/community/", 0) != 0) return ok(R"({"ok":true})");
    const std::string what = path.substr(15);
    gS.calls.push_back(r.method + " " + what);
    for (auto& h : r.headers) {
      if (h.first == "Authorization") gS.auth = h.second;
      if (h.first == "Content-Type") gS.lastType = h.second;
    }
    if (r.method == "POST") gS.lastBody = r.body;
    if (gS.away) return {0, "", "no network", {}};
    if (gS.closed) return ok(R"({"error":"The community is not open yet"})", 403);
    if (what == "rooms") return ok(R"({"rooms":[],"owner":false,"me":"account000001"})");
    if (what == "posts?room=how")
      return ok(R"({"posts":[{"id":"post00000001","author":"account000002","at":1767000000000,"name":"Mira","room":"how","title":"How do you sidechain a reverb?","last":1767000000000,"replies":1},{"id":"../../bad","title":"bad id","name":"x","last":0,"replies":0}]})");
    if (what.rfind("posts?room=", 0) == 0) return ok(R"({"posts":[]})");
    if (what == "post?id=" + kPost) {
      std::string replies = R"({"id":"reply0000001","author":"account000001","at":1767000100000,"name":"Night Owl","body":"Send to a return and duck the return."})";
      if (gS.replied) replies += R"(,{"id":"reply0000002","author":"account000001","at":1767000200000,"name":"Night Owl","body":"Thanks, that worked."})";
      replies += ",{\"id\":\"reply0000003\",\"author\":\"account000002\",\"at\":1767000050000,\"name\":\"Mira\",\"body\":\"" + longText() + "\"}";
      return ok(R"({"post":{"id":"post00000001","author":"account000002","at":1767000000000,"name":"Mira","room":"how","title":"How do you sidechain a reverb?","body":"I want the tail to get out of the way of the kick.\nWhat do you use?"},"replies":[)" + replies + "]}");
    }
    if (what == "music")
      return ok("{\"items\":[{\"id\":\"" + kSound + "\",\"author\":\"account000002\",\"at\":1767000000000,\"name\":\"Mira\",\"title\":\"Glass pad\",\"about\":\"Slow and wide.\",\"file\":\"glass pad.wav\",\"size\":1200,\"preview\":9000,\"peaks\":\"" + peaks() +
                "\",\"link\":\"https://drive.example.com/x\"},{\"id\":\"" + kPreset + "\",\"author\":\"account000001\",\"at\":1767000000000,\"name\":\"Night Owl\",\"title\":\"Warm bass preset\",\"about\":\"\",\"file\":\"warm.vstpreset\",\"size\":2400,\"preview\":0,\"peaks\":null,\"link\":\"javascript:alert(1)\"}]}");
    if (what == "preview/" + kSound) return ok(gS.wav);
    if (what == "file/" + kSound || what == "file/" + kPreset) return ok(gS.wav);
    if (what == "reply") { gS.replied = true; return ok(R"({"id":"reply0000002"})"); }
    if (what == "post") return ok(R"({"error":"Too many posts, try in an hour"})", 400);
    if (what == "share" || what == "report" || what == "block" || what == "remove") return ok(R"({"id":"item00000003"})");
    return ok(R"({"error":"Not found"})", 404);
  }
};

void parts() {
  using namespace community;
  check(clean("a\xE2\x80\xAEgpj.exe\x01\n") == "agpj.exe ", "no direction or control signs from others");
  check(clean("a\nb", true) == "a\nb", "a text keeps its lines");
  check(goodId("item00000001") && !goodId("../../etc/x") && !goodId("short"), "ids are letters, digits, - and _");
  check(safeFile("../../.bashrc") == "" && safeFile("run.exe") == "", "only the kinds that are shared");
  check(safeFile("..\\..\\x/y.wav").find_first_of("/\\") == std::string::npos && safeFile("CON.wav") == "Shared CON.wav", "a file name stays a file name");
  check(safeLink("https://a.example/x") == "https://a.example/x" && safeLink("http://a.example").empty() && safeLink("https://me@evil.example").empty() &&
        safeLink("javascript:alert(1)").empty() && linkHost("https://drive.example.com/x?y") == "drive.example.com", "links: https only, no name in them");
  check(waveOf(peaks()).size() == 200 && waveOf("!!!!").empty() && waveOf("abc").empty(), "a wave from the website's letters");

  // a 40 s sound, loud only from 25 s on, at 48 kHz stereo
  std::vector<float> L(48000 * 40), R(L.size());
  for (size_t i = 0; i < L.size(); ++i) L[i] = R[i] = (i > 48000u * 25 ? 0.8f : 0.01f) * (float)std::sin(i * 2 * 3.14159265 * 440 / 48000);
  const Preview p = makePreview(L, R, 48000);
  Sound s;
  check(p.wav.size() == 44 + 2 * 15 * 32000 && p.wav.size() <= kPreview && p.peaks.size() == 800, "15 seconds, one channel, 32 kHz, under the server's cap");
  check(readPreview(p.wav, s) && s.rate == 32000 && s.L.size() == 15 * 32000, "what is made here can be read back");
  float peak = 0;
  for (size_t i = 0; i < 32000; ++i) peak = std::max(peak, std::fabs(s.L[i + 1000]));
  check(peak > 0.7f && peak < 0.9f, "from the loudest part, at its level");
  check(!readPreview("RIFF", s) && !readPreview(std::string(100, 'x'), s) && !readPreview(p.wav.substr(0, 44), s), "a broken WAV is refused");
  std::string big = p.wav;
  big[40] = big[41] = big[42] = big[43] = (char)0xff;  // a length that is not there
  check(readPreview(big, s) && s.L.size() == 15 * 32000, "a length past the end is not believed");

  Form f;
  f.field("title", "T");
  f.file("file", "a\"b\r\n.wav", "DATA");
  f.end();
  check(f.body.find("filename=\"ab .wav\"\r\n") != std::string::npos && f.body.find("DATA") != std::string::npos, "a file name cannot break the form");
}

struct TestHost : Host {
  std::string dir;
  std::vector<std::string> opened;
  std::string choose;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({choose}); }
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { done(""); }
  bool openUrl(const std::string& u) override { opened.push_back(u); return true; }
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
size_t calls() { std::lock_guard<std::mutex> l(gS.m); return gS.calls.size(); }
bool called(const std::string& what) {
  std::lock_guard<std::mutex> l(gS.m);
  for (auto& c : gS.calls) if (c == what) return true;
  return false;
}

void window(const std::string& out) {
  ai::testHttp = [] { return std::unique_ptr<ai::Http>(std::make_unique<FakeHttp>()); };
  std::vector<float> tone(32000);
  for (size_t i = 0; i < tone.size(); ++i) tone[i] = 0.3f * (float)std::sin(i * 0.05);
  gS.wav = community::makePreview(tone, {}, 32000).wav;
  TestHost host;
  host.dir = out + "/state";
  AppCore app(host, 0, false);
  const int W = 1400, H = 900;
  sk_sp<SkSurface> surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto settle = [&](double s) {
    for (double t = 0; t < s; t += 1 / 60.0) {
      now += 1 / 60.0;
      app.engineReady();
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
  auto wait = [&](const std::string& label) {
    for (int i = 0; i < 60 && !find(label); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); settle(0.1); }
    settle(0.3);
    return find(label) != nullptr;
  };
  auto click = [&](const std::string& label) {
    ui::View* v = find(label);
    if (!v) { std::printf("     (no \"%s\" to click)\n", label.c_str()); return false; }
    const SkPoint p{v->winRect().centerX(), v->winRect().centerY()};
    app.pointer({PointerEvent::Move, p.x(), p.y()});
    app.pointer({PointerEvent::Down, p.x(), p.y(), 0, 1, 0});
    app.pointer({PointerEvent::Up, p.x(), p.y(), 0, 1, 0});
    settle(0.3);
    return true;
  };
  auto type = [&](const std::string& s) { app.text({s}); settle(0.2); };
  settle(0.3);
  check(calls() == 0, "nothing is asked of the community before its window is open");
  app.frame().cmds.run("community.open");
  settle(0.5);
  check(find("Sign in to open Community") && find("Account\xE2\x80\xA6") && calls() == 0, "signed out: says so, and asks nothing");
  png("community-out.png");

  check(click("Account\xE2\x80\xA6") && wait("Email"), "Account opens Settings to sign in");
  click("Email");
  type("me@example.com");
  click("Send Mail");
  check(wait("6-digit code"), "a mail is on its way");
  click("6-digit code");
  type("654321");
  check(wait("Open Community"), "signed in: Settings has Open Community");
  png("community-settings.png");
  check(click("Open Community") && !find("Sign Out"), "it opens Community, and Settings makes way");

  check(wait("How do you sidechain a reverb?"), "the first room's posts");
  check(gS.auth == "Bearer " + kSession && called("GET posts?room=how"), "with the account's key");
  check(!find("bad id"), "a post with a made-up id is not shown");
  png("community-posts.png");
  const size_t before = calls();
  settle(5);
  check(calls() == before, "nothing more is asked while it stands");

  click("How do you sidechain a reverb?");
  check(wait("Send to a return and duck the return."), "a post with its replies");
  check(find(longText()) != nullptr, "a long text in other letters is shown to its end");
  click("Your reply");
  type("Thanks, that worked.");
  png("community-thread.png");
  click("Reply");
  check(wait("Thanks, that worked.") && called("POST reply") && gS.lastBody.find("\"post\":\"post00000001\"") != std::string::npos, "a reply is sent and shown");
  click("\xE2\x80\xA6");
  png("community-menu.png");
  check(find("Report") != nullptr, "the \xE2\x80\xA6 menu of another's post can report it");
  app.key({true, false, Key::Escape});
  settle(0.3);
  click("Back");
  check(wait("New Post"), "Back to the list");
  click("New Post");
  check(wait("Title"), "a new post has a title and a text");
  click("Post");
  check(find("Write a title first") != nullptr, "an empty title is named");
  click("Title");
  type("A question");
  click("Text");
  type("Some words");
  png("community-compose.png");
  click("Post");
  auto written = [&] { auto* t = static_cast<ui::TextField*>(find("Title")); return t ? t->value() : std::string(); };
  check(wait("Too many posts, try in an hour") && written() == "A question", "what the server refuses is said, and the words stay");
  click("Cancel");

  click("Music");
  check(wait("Glass pad") && find("Warm bass preset"), "shared music and presets");
  check(find("Play 15 s") && find("Download") && find("Add to Track") && find("Their Cloud"), "a sound can be heard, fetched and put on a track");
  png("community-music.png");
  const int heard = app.arrangement()->engine().previewsPlayed;
  click("Play 15 s");
  check(wait("Stop") || app.arrangement()->engine().previewsPlayed > heard, "Play 15 s plays the preview");
  check(app.arrangement()->engine().previewsPlayed == heard + 1, "once");
  click("Their Cloud");
  check(host.opened.size() == 1 && host.opened[0] == "https://drive.example.com/x", "a link opens in the browser; one that is no https address is not offered");
  click("Download");
  check(wait("Saved in your Community folder"), "Download keeps the file");
  std::error_code ec;
  check(fs::exists(fs::path(host.libraryDir()) / "Community" / "glass pad.wav", ec), "under its own name in the Community folder");

  click("Share a File\xE2\x80\xA6");
  check(wait("Choose File\xE2\x80\xA6"), "sharing asks for a file");
  click("Share");
  check(find("Write a title first") != nullptr, "sharing without a title is named");
  const std::string mine = out + "/my loop.wav";
  std::vector<float> loop(44100 * 20);
  for (size_t i = 0; i < loop.size(); ++i) loop[i] = 0.5f * (float)std::sin(i * 0.03);
  smp::writeWav(mine, loop, loop, 44100);
  host.choose = mine;
  click("Choose File\xE2\x80\xA6");
  check(wait("my loop.wav"), "the chosen file is named");
  png("community-share.png");
  click("Share");
  check(wait("Shared") && called("POST share"), "shared");
  {
    std::lock_guard<std::mutex> l(gS.m);
    check(gS.lastType.rfind("multipart/form-data; boundary=", 0) == 0 && gS.lastBody.find("name=\"preview\"; filename=\"preview.wav\"") != std::string::npos &&
          gS.lastBody.find("name=\"peaks\"") != std::string::npos && gS.lastBody.find("name=\"title\"") != std::string::npos, "with a preview and its wave made here");
    check(gS.lastBody.find("name=\"file\"") == std::string::npos && gS.lastBody.size() < 1100000, "a file over 2 MB stays here");
  }

  {  // a long file name in other letters becomes the title: never half a letter (the Mac ends the app on one)
    click("Share a File\xE2\x80\xA6");
    std::string name = "a";
    for (int i = 0; i < 70; ++i) name += "\xD0\xB6";
    host.choose = out + "/" + name + ".wav";
    check(wait("Choose File\xE2\x80\xA6") && click("Choose File\xE2\x80\xA6"), "sharing again");
    settle(0.3);
    auto* t = static_cast<ui::TextField*>(find("Title"));
    check(t && t->value().size() > 100 && utf8::valid(t->value()), "a long file name is cut between two letters");
    click("Cancel");
  }

  app.key({true, false, Key::Escape});
  settle(0.4);
  check(!find("Community"), "Escape closes it");
  const size_t closed = calls();
  settle(200);
  check(calls() == closed, "closed: no traffic at all");

  gS.away = true;
  app.frame().cmds.run("community.open");
  settle(1);
  click("Feedback");
  check(wait("No connection. Trying again by itself."), "no connection is said");
  gS.away = false;
  settle(20);
  check(wait("Nothing here yet. Write the first post."), "and it tries again by itself");
  gS.closed = true;
  click("Collaborate");
  check(wait("Community opens later"), "not invited: says it opens later");
  png("community-closed.png");
  ai::testHttp = nullptr;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "community-out";
  for (int i = 1; i + 1 < argc; ++i)
    if (std::string(argv[i]) == "--out") out = argv[i + 1];
  std::error_code ec;
  fs::remove_all(out, ec);
  fs::create_directories(out + "/state", ec);
  parts();
  window(out);
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
