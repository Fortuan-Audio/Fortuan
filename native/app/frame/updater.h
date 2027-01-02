// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 14, connected in task IAU): the native app's updater.
// Feed (tools/native-app/make_manifest.py): version, build, notes, and url, size, sha256 per platform (top level = Apple
// Silicon, blocks `macx64`, `win` and `linux`, the AppImage). Mac, Windows and Linux each read a list of their own, written as soon as that system's build
// is out (tools/native-app/publish_system.py, release "update-lists"); after it the combined list of the newest release,
// which holds Mac and Windows only. The network, the worker thread and
// the file work are injected (core/app_update.cpp connects them), so everything here runs headless:
// check -> available -> download -> checked (size, sha256), unpacked, tried out -> ready -> install.
// One click does it all (Ilja, 26 Dec 2026): "Update and restart" downloads, and the app closes as soon as it may
// (AppFrame::updateStep: never while it plays, records or exports, never in Live). Without that click nothing ever restarts.
// With "Automatic updates" on (Ilja, 27 Dec 2026) the app fetches a new version by itself and puts it in place when the user closes it.
// Going back takes the same way with an older build out of older-versions.json (tools/native-app/keep_older.py).
#pragma once
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "core/ui/widgets.h"
#include "frame/json.h"

namespace fn::frame {

int compareVersions(const std::string& a, const std::string& b);  // -1, 0, 1 ("1.12" > "1.9")
// where a copy of this platform looks for a new version, tried in order
std::vector<std::string> updateFeeds(const std::string& platform);
std::string sha256Hex(const std::string& bytes);
bool sha256File(const std::string& path, std::string* hex);

struct Manifest {
  std::string version, url, sha256, notes, date;  // date: older versions only
  std::string changes;  // the notes with their signs (docs/design/change-notes.md); "" = an older manifest
  double size = 0;
  int build = 0;
  std::string sig;  // our signature of this entry (signedText)
  bool valid = false;
  std::string label() const { return version + (build ? " (build " + std::to_string(build) + ")" : ""); }
  // platform = "mac-arm64" | "mac-x64" | "win-x64" | "linux-x64": picks the matching block of the manifest (like forPlat in native-update.js)
  static Manifest parse(const Json& j, const std::string& platform);
};

// What the platform gives the updater.
struct UpdateIO {
  using Done = std::function<void(bool ok, std::string err)>;
  std::function<void(const std::string& url, std::function<void(bool ok, std::string body)>)> fetch;
  std::function<void(const std::string& url, const std::string& dest, std::function<void(double share)> progress, Done done)> download;
  // runs `work` on a worker thread and what it returns on the UI thread (empty: at once, as in the tests)
  std::function<void(std::function<std::function<void()>()> work)> background;
  // worker thread, the zip has passed the check: unpack and try it; fills `payload`, or returns false with a reason
  std::function<bool(const std::string& zip, const Manifest& m, std::string* payload, std::string* err)> prepare;
  std::function<double()> appSize;                       // worker thread: bytes of this copy of the app
  std::function<std::string()> whyNot;                   // "" = this copy of the app can be replaced
  bool tellOnly = false;                                 // a Linux package: a new version is only a line, never a window by itself
  std::function<std::string()> notNow;                   // "" = the app may close now ("Stop the recording first")
  std::function<std::string()> waitFor;                  // "" = it may close by itself now; else what it waits for ("Restarts when song stops.")
  std::function<void()> beforeInstall;                   // keeps a version of the song
  std::function<void()> quit;                            // asks the app to close, the normal way
  std::function<void(const std::string& payload, const std::string& label, bool open)> install;  // the app is closing: start the swap; open = the new one opens after it
  std::function<void(const std::string& payload, const Manifest& m)> keep;  // the computer shuts down: no time for the swap, the next run takes it over
};

// what our signature covers: one file for one platform
std::string signedText(const Manifest& m, const std::string& platform);
bool signedBy(const std::string& keyBase64, const Manifest& m, const std::string& platform);

class Updater {
 public:
  enum State { Idle, Checking, UpToDate, Available, Downloading, Preparing, Ready, Failed };
  Updater(std::string current, std::string platform, std::string dir, UpdateIO io);
  void setIO(UpdateIO io) { fIO = std::move(io); }
  bool hasIO() const { return bool(fIO.fetch); }
  void setFeeds(std::vector<std::string> urls) { fFeeds = std::move(urls); }  // all are asked, the newest good answer wins
  void setOrigin(std::string prefix, std::string other = {}, std::string third = {}, std::string server = {}) {
    fOrigin = std::move(prefix);
    fOtherOrigin = std::move(other);
    fThirdOrigin = std::move(third);
    fServer = std::move(server);
  }
  // our own seal (Ed25519 public key, base64): with one set, a list entry counts only when it carries a good signature
  void setKey(std::string base64) { fKey = std::move(base64); }
  void addOrigin(std::string prefix) { fMoreOrigins.push_back(std::move(prefix)); }
  void setBuild(int n) { fBuild = n; }
  bool fromCI() const { return fBuild > 0; }  // a copy built by hand does not look by itself
  // quiet = the app looks by itself: a failure says nothing, and onFound runs when there is something new
  void check(bool quiet = false);
  void download(bool go = false);  // Available -> Downloading -> Preparing -> Ready; go = and restart by itself then
  // Automatic updates: the same without a click. Fails without a word, and what follows the download waits while waitFor says something
  void fetchBySelf();
  bool bySelf() const { return fSelf; }
  bool held() const { return fHeld; }
  void goOn();                     // the held download, once nothing is in its way
  std::function<void()> onHeld;
  std::function<void()> onRefused; // what it fetched by itself did not pass the checks: not again by itself
  std::function<bool()> automatic; // the setting
  std::function<void(bool)> setAutomatic;
  // how tall the user dragged the update window (0 = never: it takes what its news need, up to its own limit)
  std::function<float()> windowHeight;
  std::function<void(float)> keepWindowHeight;
  bool installsOnClose() const { return fState == Ready && !fBack && automatic && automatic(); }
  void takeOver(const Manifest& m, const std::string& payload);  // Ready with what the last run had fetched and checked
  bool going() const { return fGoing; }  // the user asked for the restart already
  void stay() { fGoing = false; fWait.clear(); }  // Later: it stays ready, the next click installs it
  std::string waitFor() const { return fIO.waitFor ? fIO.waitFor() : ""; }
  void setWait(const std::string& s) { if (s != fWait) { fWait = s; if (onChange) onChange(); } }
  const std::string& wait() const { return fWait; }  // what the restart waits for, for the window
  void installNow();   // Ready -> closes the app; the swap starts once it really closes (closing)
  bool armed() const { return fArmed; }  // the app was asked to close for an update
  void arm();     // the swap runs when the app closes
  void disarm();  // the user did not want to close after all
  // the app is closing for good; systemEnds = the computer logs off or shuts down, bySelf = Automatic updates may use the moment
  void closing(bool bySelf = false, bool systemEnds = false);
  // Revert to older version: the list (newest first, only what is older than this copy), then one of it instead of the newest
  enum OlderState { NotAsked, Asking, Listed, NoAnswer };
  void setOlderFeed(std::string url, std::string fallback = {}) {
    fOlderFeed = std::move(url);
    fOlderFallback = std::move(fallback);
  }
  void findOlder();
  OlderState olderState() const { return fOlderState; }
  const std::vector<Manifest>& older() const { return fOlder; }
  void revert(const Manifest& m);  // downloads and checks it, then Ready
  void cancelRevert();             // Ready, but the user stays with this version
  bool reverting() const { return fBack; }
  // the user goes back: the version not to offer by itself any more ("" = they stayed after all)
  std::function<void(const std::string& skip)> onRevert;
  State state() const { return fState; }
  const Manifest& manifest() const { return fMan; }
  const std::string& error() const { return fError; }
  const std::string& file() const { return fFile; }
  const std::string& current() const { return fCur; }
  std::string whyNot() const { return fIO.whyNot ? fIO.whyNot() : ""; }
  bool tellOnly() const { return fIO.tellOnly; }
  double progress() const { return fShare; }  // of the download, 0..1
  bool newer(const Manifest& m) const;
  // what the window's boxes show
  int build() const { return fBuild; }
  const Manifest& newest() const { return fTop; }  // of the last answer (not valid: none yet)
  double lastCheck = 0;                            // unix time of the last answer
  std::function<void()> onChecked;                 // there was an answer: lastCheck is new
  void measure();                                  // finds appSize once, for the window
  double appSize() const { return fAppSize; }      // 0 = not known (yet)
  std::function<void()> onChange;  // the window follows this
  std::function<void()> onFound;   // a quiet check found a new version
  std::function<void()> onReady;   // downloaded and checked (onChange runs too)
  std::function<void()> onFail;    // a download that the user asked for did not work
  std::function<void()> onLater;   // the user said Later to a new version
  const void* view = nullptr;      // the open window (it owns onChange)
  // short "New since X" lines from the notes: one per release newer than the running version
  std::vector<std::string> newSince() const;
  static const char* stateName(State s);

 private:
  void set(State s) { fState = s; if (onChange) onChange(); }
  void fail(const std::string& why) {
    const bool asked = fState == Downloading || fState == Preparing, self = std::exchange(fSelf, false);
    if (self && fState == Preparing && onRefused) onRefused();
    stay();
    fError = why;
    if (self && !view) { fError.clear(); set(Idle); return; }
    set(Failed);
    if (asked && onFail) onFail();
  }
  void tryFeed(size_t i, Manifest best = {});
  void acceptFeed(const Manifest& m);
  void tryOlder(bool fallback);
  void start();
  void downloadFrom(const std::string& url);
  bool retryDownload();
  void verify();
  std::vector<std::string> fMoreOrigins;
  bool fromOrigin(const std::string& url) const {
    for (const auto& p : fMoreOrigins)
      if (url.rfind(p, 0) == 0) return true;
    return url.rfind(fOrigin, 0) == 0 || (!fOtherOrigin.empty() && url.rfind(fOtherOrigin, 0) == 0) ||
           (!fThirdOrigin.empty() && url.rfind(fThirdOrigin, 0) == 0) || (!fServer.empty() && url.rfind(fServer, 0) == 0);
  }
  std::vector<Manifest> fSeen;             // every good answer of the last check: other places for the same file
  std::vector<std::string> fMore;          // still to try if this download fails
  std::string fKey;
  std::string fCur, fPlat, fDir, fError, fFile, fPayload, fWait, fOrigin, fOtherOrigin, fThirdOrigin, fOlderFeed, fNewest;
  std::string fServer, fOlderFallback;
  UpdateIO fIO;
  std::vector<std::string> fFeeds;
  Manifest fMan, fTop;
  std::vector<Manifest> fOlder;
  OlderState fOlderState = NotAsked;
  State fState = Idle;
  int fBuild = 0;
  double fShare = 0, fAppSize = 0;
  bool fMeasured = false;
  bool fQuiet = false, fArmed = false, fBack = false, fGoing = false, fSelf = false, fHeld = false;
};

// "Updates" window (update_window.cpp): one window for every step, always the same size. Opens once.
// older = straight to the menu of older versions.
ui::View* openUpdates(ui::Window& w, Updater& u, bool older = false);
// The same window with what is new: after an update everything since the version before it (updated = true; since may be ""),
// from the Help menu this version, and the older ones folded below.
ui::View* openChanges(ui::Window& w, Updater& u, bool updated = false, const std::string& since = {});

}  // namespace fn::frame
