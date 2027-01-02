// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: updates inside the app (task IAU, 22 Dec 2026). Connects frame/updater.h (what the window shows and
// checks) with the network and the worker threads (ai/net.h) and with the file work (frame/update_install.h).
// Only the real app does this: Host::appPath() is empty in tests, self-tests and the browser.
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>

#include "fn_version.h"
#include "ai/ai.h"
#include "bench/b1.h"
#include "core/app_core.h"
#include "files/files.h"
#include "frame/icon_refresh.h"
#include "frame/json.h"
#include "frame/update_install.h"
#include "places/scan.h"

namespace fn {
namespace fs = std::filesystem;

void AppCore::wireUpdates() {
  auto& u = fFrame->updater;
  u.setBuild(std::atoi(FN_BUILD_NUMBER));
  fFrame->updateBusy = [this] { return fArr->playing() || fFiles2->taking() || fB1->running() || (fFiles2->exporter() && fFiles2->exporter()->busy()); };
  const std::string app = fHost.appPath();
  if (app.empty() || !fAi || !fAi->http) return;
  const std::string dir = fHost.settingsDir() + "/updates", resultFile = dir + "/result.json";

  // how the last one went, then its leftovers go
  const auto last = frame::takeUpdateResult(resultFile);
  fFrame->lookForNews(last.found && last.ok);
  if (last.found && last.ok && !fFrame->hasNews()) fFrame->notices.post("Updated to Fortuan " + last.label, 1, frame::Notices::Loud);
  else if (last.found) fFrame->notices.post("Update to " + last.label + " did not work. " + last.error + " Your Fortuan was not changed.", 3, frame::Notices::Loud);
  if (last.found && !last.ok) fFrame->prefs.set("updates.refused", frame::Json(last.label));  // Automatic updates does not try it at every start
  frame::stopPreparing(false);
  fFrame->updateTidy = true;
  const bool automatic = fFrame->prefs.flag("general.autoUpdate");
  // and only one Fortuan stays: older copies in the Applications folders go to the Trash
  std::error_code none;
  const bool fresh = !fs::exists(fs::u8path(fHost.settingsDir() + "/settings.json"), none);
  // what the last run had ready when the computer was shut down is taken over, checked once more; anything else goes
  fAi->work([this, dir, app, automatic](ai::Jobs::Cancel) -> std::function<void()> {
    std::error_code ec;
    frame::Manifest m;
    std::string s, payload, err;
    const fs::path note = fs::u8path(dir + "/kept.json");
    {
      std::ifstream f(note, std::ios::binary);
      s.assign((std::istreambuf_iterator<char>(f)), {});
    }
    if (automatic && !s.empty()) {
      bool parsed = false;
      const frame::Json j = frame::Json::parse(s, &parsed);
      if (parsed && j.type == frame::Json::Obj) {
        m.version = j.get("version");
        m.notes = j.get("notes");
        m.changes = j.get("changes");
        m.build = (int)j.getNum("build");
        payload = frame::findPayload(dir + "/unpacked");
      }
      if (!payload.empty() && !frame::probeUpdate(payload, m.version, m.build, &err)) payload.clear();
    }
    if (payload.empty()) fs::remove_all(fs::u8path(dir), ec);
    else fs::remove(note, ec);
    frame::removeSwapLeftovers(app);
    return [this, m, payload] {
      if (!payload.empty()) fFrame->updater.takeOver(m, payload);
      fFrame->updateTidy = false;
      if (!fStartup) fFrame->checkUpdatesQuietly();
    };
  });
  fAi->work([this, app, fresh, settings = fHost.settingsDir()](ai::Jobs::Cancel) -> std::function<void()> {
    if (std::atoi(FN_BUILD_NUMBER) > 0) frame::refreshIcon(app, settings, fresh);  // put here by hand or by an installer
    if (std::atoi(FN_BUILD_NUMBER) <= 0) return {};  // a copy built by hand tidies nothing
    const std::string home = places::homeFolder();
    std::vector<std::string> dirs = {"/Applications"};
    if (!home.empty()) dirs.push_back(home + "/Applications");
    auto old = frame::olderCopies(app, dirs, FN_DAW_VERSION, std::atoi(FN_BUILD_NUMBER));
    if (old.empty()) return {};
    return [this, old] { trashOlderCopies(old); };
  });

  frame::UpdateIO io;
  io.fetch = [this](const std::string& url, std::function<void(bool, std::string)> done) {
    fAi->work([http = fAi->http.get(), url, done](ai::Jobs::Cancel) -> std::function<void()> {
      ai::HttpRequest r;
      r.url = url;
      r.timeoutS = 15;
      r.headers = {{"Cache-Control", "no-cache"}};
      auto res = std::make_shared<ai::HttpResponse>(http->send(r));
      return [res, done] { done(res->status / 100 == 2, res->body); };
    });
  };
  io.download = [this](const std::string& url, const std::string& dest, std::function<void(double)> progress, frame::UpdateIO::Done done) {
    const double size = fFrame->updater.manifest().size;
    fAi->work([this, http = fAi->http.get(), url, dest, progress, done, size](ai::Jobs::Cancel) -> std::function<void()> {
      int shown = 0;
      auto res = std::make_shared<ai::HttpResponse>(http->download(url, dest, [&](int64_t got, int64_t) {
        const int pct = size > 0 ? (int)(100.0 * got / size) : 0;
        if (pct <= shown) return;  // at most a hundred of these reach the screen
        shown = pct;
        fAi->jobs.post([progress, pct] { progress(pct / 100.0); });
      }));
      return [res, done] {
        const bool ok = res->status / 100 == 2;
        done(ok, ok ? "" : res->status ? "the server answered " + std::to_string(res->status) + "." : res->err);
      };
    });
  };
  io.background = [this](std::function<std::function<void()>()> work) { fAi->work([work](ai::Jobs::Cancel) { return work(); }); };
  io.prepare = [dir](const std::string& zip, const frame::Manifest& m, std::string* payload, std::string* err) {
    const std::string to = dir + "/unpacked";
    if (!frame::unpackUpdate(zip, to, err)) return false;
    *payload = frame::findPayload(to);
    if (payload->empty()) { *err = "Download does not hold Fortuan."; return false; }
    return frame::probeUpdate(*payload, m.version, m.build, err);
  };
  io.appSize = [app] {
    double b = 0;
    std::error_code one;
    if (fs::is_regular_file(fs::u8path(app), one)) return (double)fs::file_size(fs::u8path(app), one);  // the AppImage
    const auto name = fs::u8path(app).filename();
    if (name.extension() != ".app" && name != "Fortuan Native") return b;  // Windows: a folder with other files in it
    std::error_code ec, e2;
    for (fs::recursive_directory_iterator it(fs::u8path(app), ec), end; !ec && it != end; it.increment(ec))
      if (it->is_regular_file(e2) && !it->is_symlink(e2)) b += (double)it->file_size(e2);
    return b;
  };
  io.whyNot = [app] { return frame::whyNotReplaceable(app); };
  io.tellOnly = frame::fromPackage(app);
  io.notNow = [this]() -> std::string {
    if (fFiles2->taking()) return "Stop recording first.";
    if (fB1->running()) return "Wait until benchmark is done.";
    return "";
  };
  io.waitFor = [this]() -> std::string {  // the restart that comes by itself after the download never cuts anything off
    if (fFiles2->taking()) return "Restarts when recording stops.";
    if (fB1->running()) return "Restarts when benchmark is done.";
    if (fArr->playing()) return "Restarts when song stops.";
    if (fArr->mode() == ui::ArrangeScreen::Mode::Live) return "Restarts when Live is closed.";
    if (fFiles2->exporter() && fFiles2->exporter()->busy()) return "Restarts when export is done.";
    return "";
  };
  io.beforeInstall = [this] {
    const std::string s = fFrame->snapshotProject ? fFrame->snapshotProject() : "";
    if (!s.empty()) fFrame->timeMachine.add("Before update", s, (double)std::time(nullptr));
  };
  io.quit = [this] { fFrame->cmds.run("app.quit"); };  // the normal way out, with the unsaved song looked after
  io.install = [app, resultFile](const std::string& payload, const std::string& label, bool open) { frame::startFinish(payload, app, resultFile, label, open); };
  io.keep = [dir](const std::string&, const frame::Manifest& m) {
    frame::Json j = frame::Json::object();
    j.set("version", m.version).set("build", m.build).set("notes", m.notes).set("changes", m.changes);
    std::ofstream(fs::u8path(dir + "/kept.json"), std::ios::binary) << j.dump();
  };
  u.setIO(std::move(io));
}

void AppCore::trashOlderCopies(const std::vector<frame::AppCopy>& old) {
  std::string gone, stayed;
  for (auto& c : old) {
    if (fHost.appRunning(c.path)) continue;  // it is open: the next start looks again
    const auto stem = fs::u8path(c.path).stem().u8string();
    const std::string name = std::string(stem.begin(), stem.end()) + (c.version.empty() ? "" : " " + c.version);
    std::string& s = fHost.moveToTrash(c.path) ? gone : stayed;
    s += (s.empty() ? "" : ", ") + name;
  }
  if (!gone.empty()) fFrame->notices.post("Older Fortuan moved to Trash: " + gone, 0, frame::Notices::Loud);
  auto& p = fFrame->prefs;
  if (!stayed.empty() && p.text("updates.olderStayed") != stayed) {  // said once
    p.set("updates.olderStayed", frame::Json(stayed));
    fFrame->notices.post("There is an older Fortuan in Applications that could not be moved: " + stayed + ". Drag it to the Trash in the Finder.", 2, frame::Notices::Loud);
  }
}

}  // namespace fn
