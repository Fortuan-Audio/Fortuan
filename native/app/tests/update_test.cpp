// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task IAU): updates from the download to the swapped files, with real processes.
//   fortuan_native_update_test --out DIR                    this program plays both the old and the new app
//   fortuan_native_update_test --out DIR --net              the real download code (Mac, Windows)
//   fortuan_native_update_test --out DIR --package ZIP      the zip a build publishes takes the place of an older copy
#include <map>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>

#include "fn_version.h"
#include "ai/net.h"
#include "frame/icon_refresh.h"
#include "frame/update_install.h"
#include "frame/updater.h"
#if !defined(_WIN32)
#include <csignal>
#include <sys/wait.h>
#endif

using namespace fn::frame;
namespace fs = std::filesystem;

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  std::fflush(stdout);
  if (!ok) ++gFails;
}
std::string U(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
void put(const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; }
std::string get(const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), {}); }
bool wait(const std::function<bool()>& f, double s = 60) {
  for (double t = 0; t < s; t += 0.05) { if (f()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
  return f();
}
void env(const char* k, const std::string& v) {
#if defined(_WIN32)
  _putenv_s(k, v.c_str());
#else
  setenv(k, v.c_str(), 1);
#endif
}
// The old app: starts the swap, stays open for a moment, closes. Its arguments come from a file (UTF-8 on every platform).
int playOld(const std::string& file) {
  std::ifstream f(fs::u8path(file), std::ios::binary);
  std::string a[4];
  for (auto& l : a) std::getline(f, l);
  const std::string before = get(fs::u8path(programIn(a[1])));
  if (!startFinish(a[0], a[1], a[2], a[3])) return 2;
  std::this_thread::sleep_for(std::chrono::milliseconds(1200));
  return get(fs::u8path(programIn(a[1]))) == before && !fs::exists(fs::u8path(a[2])) ? 0 : 3;  // it must wait for us
}
int closeOldApp(const fs::path& self, const fs::path& out, const std::string& payload, const std::string& app, const std::string& result, const std::string& label) {
  put(out / "old.txt", payload + "\n" + app + "\n" + result + "\n" + label + "\n");
  std::string c = "\"" + U(self) + "\" --play-old \"" + U(out / "old.txt") + "\"";
#if defined(_WIN32)
  c = "\"" + c + "\"";
  return std::system(c.c_str());
#else
  const int r = std::system(c.c_str());
  return r < 0 ? r : r >> 8;
#endif
}
bool leftovers(const fs::path& dir) {
  for (auto& e : fs::recursive_directory_iterator(dir)) if (U(e.path().filename()).find(".update-") != std::string::npos) return true;
  return false;
}
bool zipFolder(const fs::path& parent, const std::string& name, const fs::path& zip) {
#if defined(__APPLE__)
  const std::string c = "ditto -c -k --keepParent '" + U(parent / name) + "' '" + U(zip) + "'";
#elif defined(_WIN32)
  const std::string c = "%SystemRoot%\\System32\\tar.exe -a -cf \"" + U(zip) + "\" -C \"" + U(parent) + "\" \"" + name + "\"";
#else
  const std::string c = "cd '" + U(parent) + "' && zip -q -r '" + U(zip) + "' '" + name + "'";
#endif
  return std::system(c.c_str()) == 0;
}

void testDownloadServer(const fs::path& out) {
  const std::string server = "https://downloads.fortuan421.com/", owner = "https://github.com/Audio-lab-DAW/";
  const std::string base = owner + "Fortuan421/releases/download/";
  const std::string feed = server + "latest/fortuan-native-manifest.json", index = "older-versions/older-versions.json";
  const std::string path = "older-versions/Fortuan-Native-2.1-build8-mac-universal.zip";
  Json m = Json::object();
  m.set("version", "2.1").set("url", base + path).set("size", 4).set("sha256", sha256Hex("good"));
  Json old = m;
  old.set("version", "1.9").set("url", base + "fortuan-1.9-build7/mac.zip");
  Json versions = Json::array();
  versions.push(old);
  const auto list = Json::object().set("versions", versions).dump();
  std::vector<std::string> requests;
  std::string primary = m.dump(), backup = m.dump(), older = list, bytes = "good", githubBytes = "good";
  UpdateIO io;
  io.fetch = [&](const std::string& url, auto done) {
    requests.push_back(url);
    const auto& body = url == feed ? primary : url == "github" ? backup : url == server + index ? older : list;
    done(!body.empty(), body);
  };
  io.download = [&](const std::string& url, const std::string& dest, auto, UpdateIO::Done done) {
    requests.push_back(url);
    const auto& data = url.rfind(server, 0) == 0 ? bytes : githubBytes;
    if (!data.empty()) put(fs::u8path(dest), data);
    done(!data.empty(), "");
  };
  auto updater = [&] {
    requests.clear();
    Updater u("2.0", "mac-arm64", U(out), io);
    u.setOrigin(owner, {}, {}, server);
    u.setFeeds({feed, "github"});
    u.setOlderFeed(server + index, base + index);
    return u;
  };
  using URLs = std::vector<std::string>;
  for (const char* data : {"good", "", "short", "evil"}) {
    bytes = data;
    auto u = updater();
    u.check();
    u.download(true);
    URLs expected{feed, "github", server + path};
    if (bytes != "good") expected.push_back(base + path);
    check(requests == expected && u.state() == Updater::Ready && u.going() && u.manifest().url == base + path,
          "Server first, retry only on failure or wrong bytes: " + bytes);
  }
  githubBytes = "evil";
  auto bad = updater();
  bad.check();
  bad.download();
  check(bad.state() == Updater::Failed && requests.size() == 4, "The fallback must pass the same checksum");
  githubBytes = bytes = "good";
  for (const auto& body : {std::string(), std::string("{"), std::string("{}"), old.dump()}) {
    primary = body;
    auto u = updater();
    u.check();
    check(requests == URLs{feed, "github"} && u.state() == Updater::Available, "Missing, broken, incomplete or stale server manifest");
  }
  backup.clear();
  auto stale = updater();
  stale.check();
  check(stale.state() == Updater::UpToDate && stale.newest().valid, "Keep a valid answer when GitHub is offline");
  for (const char* url : {"https://downloads.fortuan421.com.example/tag/file.zip", "https://github.com/foreign/r/releases/download/tag/file.zip"}) {
    primary = backup = m.set("url", url).dump();
    auto u = updater();
    u.check();
    u.download();
    check(requests == URLs{feed, "github"} && u.state() != Updater::Available && !u.error().empty(), "Foreign address refused before mapping");
  }
  for (const auto& body : {list, std::string(), std::string(R"({"versions":[]})")}) {
    older = body;
    auto u = updater();
    u.findOlder();
    URLs expected{server + index};
    if (older != list) expected.push_back(base + index);
    if (!u.older().empty()) u.revert(u.older().front());
    expected.push_back(server + "fortuan-1.9-build7/mac.zip");
    check(requests == expected && u.state() == Updater::Ready && u.reverting(), "Older list fallback and tagged download");
  }
}

// Several places for one release: one behind, one dead, one that cannot hand over the file; and our seal on the lists.
void testSources(const fs::path& out) {
  const std::string gh = "https://github.com/Fortuan421/Fortuan/releases/download/t/", lab = "https://gitlab.com/api/v4/projects/90964595/packages/generic/f/";
  auto list = [&](const char* version, int build, const std::string& url) {
    return Json::object().set("version", version).set("build", build).set("url", url).set("size", 4).set("sha256", sha256Hex("good"));
  };
  std::map<std::string, std::string> pages;
  std::vector<std::string> requests;
  std::string works = "";
  UpdateIO io;
  io.fetch = [&](const std::string& url, auto done) { done(!pages[url].empty(), pages[url]); };
  io.download = [&](const std::string& url, const std::string& dest, auto, UpdateIO::Done done) {
    requests.push_back(url);
    if (url.rfind(works, 0) == 0) put(fs::u8path(dest), "good");
    done(url.rfind(works, 0) == 0, "");
  };
  auto updater = [&](const std::string& key = {}) {
    requests.clear();
    Updater u("2.0", "mac-arm64", U(out), io);
    u.setOrigin("https://github.com/Fortuan421/");
    u.addOrigin("https://gitlab.com/api/v4/projects/90964595/packages/generic/");
    u.setKey(key);
    u.setFeeds({"server", "github", "gitlab"});
    return u;
  };
  pages = {{"server", list("2.1", 8, gh + "old.zip").dump()}, {"github", list("2.2", 9, gh + "new.zip").dump()}, {"gitlab", list("2.1", 8, lab + "old.zip").dump()}};
  auto behind = updater();
  behind.check();
  check(behind.manifest().version == "2.2", "A source that is behind does not hide a newer one");
  pages = {{"server", ""}, {"github", ""}, {"gitlab", list("2.2", 9, lab + "new.zip").dump()}};
  auto dead = updater();
  works = lab;
  dead.check();
  dead.download();
  check(dead.state() == Updater::Ready, "Two dead sources: the third brings the update");
  pages["github"] = list("2.2", 9, gh + "new.zip").dump();
  auto other = updater();
  other.check();
  other.download();
  check(requests == std::vector<std::string>{gh + "new.zip", lab + "new.zip"} && other.state() == Updater::Ready, "A file that does not come is fetched elsewhere");

  // signed by tools/native-app/sign_manifest.py with the test seed 0..31
  const std::string key = "A6EHv/POEL4dcN0Y50vAmWfk1jCbpQ1fHdyGZBJVMbg=";
  Json sealed = Json::object().set("version", "2.1").set("build", 8).set("url", "https://github.com/Audio-lab-DAW/x/releases/download/t/a.zip").set("size", 4);
  std::string ab;
  for (int i = 0; i < 32; ++i) ab += "ab";
  sealed.set("sha256", ab).set("sig", "wUeUBFGFqlhZ0Reg4eTGxpx4cQrn8t4y/P3epiRhOVR0JaB63ekKBnFItfHZSWAxir908NZqmT1b0bDel68UBA==");
  check(signedBy(key, Manifest::parse(sealed, "mac-arm64"), "mac-arm64"), "The publisher's signature is accepted");
  check(!signedBy(key, Manifest::parse(sealed, "mac-arm64"), "win-x64"), "Not for another platform");
  for (const char* field : {"version", "url", "sha256"}) {
    Json forged = sealed;
    forged.set(field, std::string(field) == "version" ? std::string("9.9") : std::string(field) == "url" ? gh + "evil.zip" : std::string(64, 'c'));
    check(!signedBy(key, Manifest::parse(forged, "mac-arm64"), "mac-arm64"), std::string("A changed list is refused: ") + field);
  }
  pages = {{"server", list("9.9", 99, gh + "evil.zip").dump()}, {"github", ""}, {"gitlab", ""}};
  auto unsigned_ = updater(key);
  unsigned_.check();
  check(unsigned_.state() != Updater::Available, "With our key, an unsigned list offers nothing");
}

// The steps the app takes, from the manifest on: the "server" is a folder.
struct Shop {
  fs::path root, zip;
  Json man = Json::object();
  Updater u;
  std::string payload;
  Shop(const fs::path& r, const fs::path& z, const std::string& version, int build)
      : root(r), zip(z), u("0.1", "mac-arm64", U(r / "settings"), {}) {
    std::string hex;
    sha256File(U(zip), &hex);
    man.set("version", version).set("build", build).set("url", "https://github.com/x/" + U(zip.filename())).set("sha256", hex)
        .set("size", (double)fs::file_size(zip)).set("notes", "v" + version + " Test");
    UpdateIO io;
    io.fetch = [this](const std::string&, std::function<void(bool, std::string)> cb) { cb(true, man.dump()); };
    io.download = [this](const std::string&, const std::string& dest, std::function<void(double)> p, UpdateIO::Done done) {
      p(0.5);
      std::error_code ec;
      fs::copy_file(zip, fs::u8path(dest), fs::copy_options::overwrite_existing, ec);
      done(!ec, ec.message());
    };
    io.prepare = [this](const std::string& z, const Manifest& m, std::string* out, std::string* err) {
      const std::string to = U(root / "settings/updates/unpacked");
      if (!unpackUpdate(z, to, err)) return false;
      *out = findPayload(to);
      return !out->empty() && probeUpdate(*out, m.version, m.build, err);
    };
    io.install = [this](const std::string& p, const std::string&, bool) { payload = p; };
    u.setIO(io);
    u.setFeeds({"x"});
  }
  bool ready() { u.check(); u.download(); if (u.state() != Updater::Ready) std::printf("     %s\n", u.error().c_str()); return u.state() == Updater::Ready; }
};
}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)  // UTF-8 arguments, as main_win.cpp makes them
  std::vector<std::string> a8;
  std::vector<char*> av;
  {
    int n = 0;
    wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n);
    for (int i = 0; i < n; ++i) a8.push_back(U(fs::path(w[i])));
    for (auto& a : a8) av.push_back(a.data());
    argc = n;
    argv = av.data();
  }
#endif
  int code = 0;
  if (updateChild(argc, argv, code)) return code;
  if (argc == 1) {  // opened as "the app" after the swap
    if (const char* f = std::getenv("FN_UPDATE_TEST_OPENED")) std::ofstream(fs::u8path(f)) << "opened";
    return 0;
  }
  if (std::string(argv[1]) == "--play-old" && argc > 2) return playOld(argv[2]);
  const fs::path self = fs::absolute(fs::u8path(argv[0]));
  fs::path out = "update-out", package;
  bool net = false;
  for (int i = 1; i < argc; ++i) net |= std::string(argv[i]) == "--net";
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--out") out = fs::u8path(argv[i + 1]);
    if (std::string(argv[i]) == "--package") package = fs::absolute(fs::u8path(argv[i + 1]));
  }
  out = fs::absolute(out);
  fs::remove_all(out);
  fs::create_directories(out / "settings");
  const std::string result = U(out / "result.json");
  const std::string version = FN_DAW_VERSION;
  const int build = std::atoi(FN_BUILD_NUMBER);

  if (net) {  // the real network layer against the page the app downloads from (it answers with a redirect)
    auto http = fn::ai::makePlatformHttp();
    if (!http) { std::printf("no network layer on this platform\nPASS\n"); return 0; }
    const std::string url = "https://github.com/Fortuan421/Fortuan/releases/download/cortex-models/cortex-models.json", file = U(out / "net.json");
    bool same = false;
    std::string why;
    for (int i = 0; i < 3 && !same; ++i) {
      if (i) std::this_thread::sleep_for(std::chrono::seconds(3));
      fn::ai::HttpRequest q;
      q.url = url;
      q.timeoutS = 15;
      auto a = http->send(q);
      int64_t got = 0;
      auto b = http->download(url, file, [&](int64_t n, int64_t) { got = n; });
      same = a.status == 200 && b.status == 200 && a.body.size() > 100 && get(fs::u8path(file)) == a.body;
      why = std::to_string(a.status) + " " + a.err + " / " + std::to_string(b.status) + " " + b.err;
    }
    check(same, "a file from the release page arrives whole, read and downloaded: " + why);
    http->stop = true;
    fs::remove(fs::u8path(file));
    const auto t0 = std::chrono::steady_clock::now();
    http->download(url, file, {});
    check(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10), "closing the app ends a download");
    std::printf("%s\n", gFails ? "FAIL" : "PASS");
    return gFails ? 1 : 0;
  }

  if (!package.empty()) {  // the published zip, for real; the app itself is not opened (a build machine)
    env("FN_UPDATE_NO_START", "1");
    Shop s(out, package, version, build);
    check(s.ready(), "Package: checked, unpacked, and the program inside starts and says " + version + " build " + std::to_string(build));
    if (s.u.state() == Updater::Ready) {
      s.u.installNow();
      fs::path app = out / "Applications" / fs::u8path(s.payload).filename();
      fs::create_directories(app.parent_path());
      fs::copy(fs::u8path(s.payload), app, fs::copy_options::recursive | fs::copy_options::copy_symlinks);
      const fs::path prog = fs::u8path(programIn(U(app)));
      put(prog, "an older program");
      put(app / "old-file.txt", "old");
      check(whyNotReplaceable(U(app)).empty(), "Package: the copy may be replaced");
      std::string err;
      const int c = closeOldApp(self, out, s.payload, U(app), result, s.u.manifest().label());
      check(c == 0, "Package: the new program waits until the old one has closed (" + std::to_string(c) + ")");
      check(wait([&] { return fs::exists(fs::u8path(result)); }), "Package: the swap ends");
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      const UpdateResult r = takeUpdateResult(result);
      check(r.found && r.ok && r.label == s.u.manifest().label(), "Package: swapped " + r.error);
      check(fs::file_size(prog) > 1000000 && probeUpdate(U(app), version, build, &err), "Package: the replaced app is whole and starts " + err);
      check(!leftovers(app.parent_path()), "Package: nothing is left beside it");
    }
    std::printf("%s\n", gFails ? "FAIL" : "PASS");
    return gFails ? 1 : 0;
  }

  testDownloadServer(out / "server");
  testSources(out / "server");

  // ---- the new version = this program in a folder named like the app's
  const fs::path pkg = out / "build" / "Fortuan Native";
  fs::create_directories(pkg);
  fs::copy_file(self, fs::u8path(programIn(U(pkg))));
  if (fs::exists(self.parent_path() / "icudtl.dat")) fs::copy_file(self.parent_path() / "icudtl.dat", pkg / "icudtl.dat");
  put(pkg / "bench/song.421", "new song");
  const fs::path zip = out / "package.zip";
  check(zipFolder(out / "build", "Fortuan Native", zip), "a package to test with");

  // the user's folder has an umlaut and a space, an old program, and a file of the user's own
  const fs::path app = out / fs::u8path("M\xC3\xBCsik Apps") / "Fortuan Native";
  const fs::path prog = fs::u8path(programIn(U(app)));
  put(prog, "old program");
  put(app / "bench/song.421", "old song");
  put(app / "bench/gone.421", "gone in the new version");
  put(app / "my notes.txt", "mine");

  Shop s(out, zip, version, build);
  check(s.ready(), "downloaded, checked, unpacked and tried out");
  check(!fs::exists(fs::u8path(s.u.file())), "the zip is removed once it is unpacked");
  s.u.installNow();
  check(!s.payload.empty() && get(prog) == "old program", "nothing in the app has changed before it closes");
  {
    Shop w(out / "w", zip, "99.1", build);
    const bool wrong = w.ready();
    check(!wrong && w.u.error().find("not 99.1") != std::string::npos, "a package with another version inside is refused: " + w.u.error());
    const fs::path cut = out / "cut.zip";
    put(cut, get(zip).substr(0, 1000));
    Shop c(out / "c", cut, version, build);
    const bool broken = c.ready();
    check(!broken && !c.u.error().empty(), "a broken zip is refused: " + c.u.error());
  }

  // ---- the old app closes, the new program swaps the files and opens the app
  const std::string opened = U(out / "opened.txt");
  env("FN_UPDATE_TEST_OPENED", opened);
  const int c = closeOldApp(self, out, s.payload, U(app), result, s.u.manifest().label());
  check(c == 0, "the swap waits until the old app has closed (" + std::to_string(c) + ")");
  check(wait([&] { return fs::exists(fs::u8path(opened)); }), "the new app opens by itself afterwards");
  const UpdateResult r = takeUpdateResult(result);
  check(r.found && r.ok && r.label == s.u.manifest().label() && !takeUpdateResult(result).found, "the result is told once " + r.error);
  check(get(prog) == get(self) && get(app / "bench/song.421") == "new song" && !fs::exists(app / "bench/gone.421"), "the new files are in place");
  check(get(app / "my notes.txt") == "mine", "a file of the user's in the same folder stays");
  check(!leftovers(app), "nothing is left beside them");

  // Automatic updates: the user closed the app, so it stays closed, unless they open it while the files are being replaced
  {
    const fs::path set = out / "auto", ups = set / "updates", gone = fs::u8path(opened);
    const std::string res = U(ups / "result.json");
    fs::create_directories(ups);
    fs::remove(gone);
    check(!swapRunning(U(set)), "no swap: the app starts as always");
    for (const bool again : {false, true}) {
      put(prog, "old program");
      check(startFinish(s.payload, U(app), res, "auto", false), "Automatic updates: the swap starts");  // it waits for this process: see below
      check(swapRunning(U(set)), "Automatic updates: a start in the middle of it sees it");
      if (!again) fs::remove(ups / "open");
      // this test cannot end to let the swap go on, so the waiting one is ended and the same step runs for a process that is gone
      long long pid = 0;
      check(wait([&] { std::ifstream(ups / "swap") >> pid; return pid > 0; }, 20), "Automatic updates: the mark names the process at work");
#if defined(_WIN32)
      std::system(("taskkill /F /PID " + std::to_string(pid) + " > NUL").c_str());
#else
      kill((pid_t)pid, SIGKILL);
      waitpid((pid_t)pid, nullptr, 0);
#endif
      const std::string dead = std::to_string(pid);
      const char* av[] = {"x", "--update-finish", dead.c_str(), s.payload.c_str(), nullptr, res.c_str(), "auto", "closed", nullptr};
      const std::string to = U(app);
      av[4] = to.c_str();
      int code2 = 1;
      check(updateChild(8, av, code2) && code2 == 0 && get(prog) == get(self), "Automatic updates: the files are replaced");
      std::this_thread::sleep_for(std::chrono::milliseconds(600));
      check(fs::exists(gone) == again, again ? "Automatic updates: opened meanwhile, the new version opens" : "Automatic updates: the app stays closed");
      check(!fs::exists(ups / "swap") && !fs::exists(ups / "open"), "Automatic updates: no mark is left");
    }
    put(ups / "swap", "999999999");
    check(!swapRunning(U(set)) && !fs::exists(ups / "swap") && !fs::exists(ups / "open"), "a mark that a power cut left does not keep the app shut");
  }

#if defined(__linux__)
  // ---- Linux: the app is one file, the AppImage, and the download is the new one itself
  {
    const fs::path file = out / "bin" / "fortuan", res = out / "one.json", seen = fs::u8path(opened);
    put(file, "an older AppImage");
    fs::remove(seen);
    check(whyNotReplaceable(U(file)).empty(), "AppImage: may be replaced");
    Shop one(out / "single", self, version, build);
    check(one.ready() && one.payload.empty(), "AppImage: downloaded, checked, allowed to run and tried out");
    one.u.installNow();
    check(closeOldApp(self, out, one.payload, U(file), U(res), one.u.manifest().label()) == 0, "AppImage: the swap waits for the old app");
    check(wait([&] { return fs::exists(seen); }), "AppImage: the new one opens");
    const UpdateResult r1 = takeUpdateResult(U(res));
    check(r1.found && r1.ok && get(file) == get(self) && (fs::status(file).permissions() & fs::perms::owner_exec) != fs::perms::none,
          "AppImage: the file is the new one and may run " + r1.error);
    put(fs::u8path(U(file) + ".update-old"), "left");
    removeSwapLeftovers(U(file));
    check(!fs::exists(fs::u8path(U(file) + ".update-old")) && !fs::exists(fs::u8path(U(file) + ".update-new")), "AppImage: nothing is left beside it");
    // which copy this is
    const fs::path mount = out / "mount", image = out / "Fortuan.AppImage", link = out / "link";
    put(mount / "usr/lib/fortuan/fortuan", "x");
    put(image, "y");
    fs::create_symlink(image, link);
    const std::string exe = U(mount / "usr/lib/fortuan/fortuan");
    check(linuxApp(exe, U(link), U(mount), false) == U(fs::canonical(image)), "AppImage: the file behind a link is replaced");
    check(linuxApp(U(self), U(image), U(mount), false).empty(), "an APPIMAGE from another program is left alone");
    check(linuxApp(exe, U(image), U(mount), true).empty(), "Snap: its store updates it");
    check(fromPackage("/usr/bin") && !fromPackage(U(out)) && !whyNotReplaceable("/usr/bin").empty(), "a package is only told");
  }
  {  // the manifest: Linux reads its own block only
    bool ok = false;
    const std::string mac = "\"url\":\"m\",\"size\":1,\"sha256\":\"" + std::string(64, 'a') + "\"";
    check(!Manifest::parse(Json::parse("{\"version\":\"9.0\"," + mac + "}", &ok), "linux-x64").valid, "no Linux block: nothing is offered");
    check(Manifest::parse(Json::parse("{\"version\":\"9.0\"," + mac + ",\"linux\":{\"url\":\"l\",\"size\":2,\"sha256\":\"" + std::string(64, 'b') + "\"}}", &ok), "linux-x64").url == "l",
          "Linux takes the AppImage");
  }
#endif

  std::string err;
  // a file that cannot be written: the old app stays whole
  {
    const fs::path a = out / "half";
    put(a / "one", "old1");
    put(a / "two", "old2");
    put(out / "new" / "one", "new1");
    std::vector<SwapPair> l = {{U(out / "new/one"), U(a / "one")}, {U(out / "new/missing"), U(a / "two")}};
    const bool half = swapFiles(l, &err, 0);
    check(!half && get(a / "one") == "old1" && get(a / "two") == "old2" && !leftovers(a), "a failed swap leaves the old files: " + err);
  }
  // the new icon: told once per picture, never on a computer that had none before
  {
    const std::string s = U(out / "icon");
    fs::create_directories(out / "icon");
    check(iconIsNew(s, false) && !iconIsNew(s, true), "Icon: news after a version that did not note it, none on a fresh computer");
    put(out / "icon/icon-shown", iconId());
    check(!iconIsNew(s, false), "Icon: the same picture is not told twice");
    put(out / "icon/icon-shown", "another");
    check(iconIsNew(s, false) && iconIsNew(s, true) && std::string(iconId()).size() == 16, "Icon: a changed picture is told");
  }
  // one Fortuan: which other copies in the Applications folders go
  {
    const fs::path a = out / "one/Applications", b = out / "one/home/Applications", elsewhere = out / "one/Downloads";
    auto bundle = [](const fs::path& p, const std::string& id, const std::string& v, int n) {
      put(p / "Contents/Info.plist", "<plist><dict>\n<key>CFBundleIdentifier</key><string>" + id + "</string>\n<key>CFBundleShortVersionString</key>\n\t<string>" + v +
                                         "</string>\n<key>CFBundleVersion</key><string>" + std::to_string(n) + "</string></dict></plist>");
    };
    const std::string own = "com.fortuan.421.native";
    bundle(a / "Fortuan Native.app", own, "1.854", 1100);
    bundle(a / "Fortuan Native 2.app", own, "1.840", 861);
    bundle(a / "Fortuan Native 3.app", own, "1.854", 1101);
    bundle(a / "Fortuan 4-2-1 Alpha.app", "com.fortuan.421", "1.779", 5);
    bundle(a / "Fortuan someone else's.app", "org.someone.fortuan", "0.1", 1);
    put(a / "Broken.app/Contents/Info.plist", "bplist00");
    bundle(b / "AudioLab Pro Native Test 0.414.app", "com.audiolab.nativetest", "0.414.0", 1);
    bundle(b / "Fortuan Preview.app", "com.fortuan.421.preview", "1.853", 1);
    bundle(b / "Newer.app", own, "1.900", 1200);
    bundle(elsewhere / "Fortuan Native.app", own, "1.854", 1100);
    const std::vector<std::string> dirs = {U(a), U(b), U(out / "one/none")};
    std::string names;
    std::vector<std::string> l;
    for (auto& c : olderCopies(U(a / "Fortuan Native.app"), dirs, "1.854", 1100)) l.push_back(U(fs::u8path(c.path).filename()) + "=" + c.version);
    std::sort(l.begin(), l.end());
    for (auto& s : l) names += s + ";";
    check(names == "AudioLab Pro Native Test 0.414.app=0.414.0;Fortuan 4-2-1 Alpha.app=1.779;Fortuan Native 2.app=1.840;",
          "Older copies in both Applications folders are found; newer ones, the preview and other apps are left alone: " + names);
    bool native = false;
    const auto outside = olderCopies(U(elsewhere / "Fortuan Native.app"), dirs, "1.854", 1100);
    for (auto& c : outside) native |= c.path.find("Fortuan Native") != std::string::npos;
    check(outside.size() == 2 && !native, "Opened from Downloads: only the web-based apps go, the native copies in Applications are left alone");
    put(a / "Fortuan Native.app.update-old/x", "x");
    put(a / "Fortuan Native 2.app.update-old/x", "x");
    removeSwapLeftovers(U(a / "Fortuan Native.app"));
    check(!fs::exists(a / "Fortuan Native.app.update-old") && fs::exists(a / "Fortuan Native.app") && fs::exists(a / "Fortuan Native 2.app.update-old"), "What a cut-off swap left beside the app goes, nothing else");
    put(app / "bench.update-new/x", "x");
    removeSwapLeftovers(U(app));
    check(!leftovers(app) && get(app / "my notes.txt") == "mine", "The same in a Windows folder");
  }
  std::printf("%s\n", gFails ? "FAIL" : "PASS");
  std::fflush(stdout);
  return gFails ? 1 : 0;
}
