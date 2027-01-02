// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/show_place.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>

#include "arrange/arrange.h"
#include "bench/b1.h"
#include "core/app_core.h"
#include "core/ui/notice_heard.h"
#include "core/safe_text.h"
#include "core/set_list.h"
#include "crash/crash.h"
#include "files/edit_safe.h"
#include "files/files.h"
#include "files/run_lock.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "frame/store.h"

namespace fn {
using frame::Json;
namespace {
constexpr double kEvery = 2, kOld = 12 * 3600, kOpens = 60, kAfterShow = 10;
double steady() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::string folder(AppCore& a) { return a.ui().host().settingsDir(); }
const char* kNothing = "{\"playing\":false}";
}  // namespace

// The newest text wins: a slow disk never makes a queue
struct ShowPlace::Writer {
  files::RunLock lock;
  std::string file, text;
  bool fresh = false, busy = false, stop = false;
  std::mutex m;
  std::condition_variable wake, idle;
  std::thread th;
  void put(std::string t) {
    { std::lock_guard<std::mutex> g(m); text = std::move(t); fresh = true; }
    if (!th.joinable()) th = std::thread([this] { loop(); });
    wake.notify_one();
  }
  void loop() {
    files::calm();
    std::unique_lock<std::mutex> g(m);
    for (;;) {
      wake.wait(g, [this] { return fresh || stop; });
      if (!fresh) return;
      const std::string t = std::move(text);
      fresh = false;
      busy = true;
      g.unlock();
      frame::writeFileAtomic(file, t);
      g.lock();
      busy = false;
      if (!fresh) idle.notify_all();
    }
  }
  void settle() { std::unique_lock<std::mutex> g(m); idle.wait_for(g, std::chrono::seconds(5), [this] { return !fresh && !busy; }); }
  ~Writer() {
    { std::lock_guard<std::mutex> g(m); stop = true; }
    wake.notify_all();
    if (th.joinable()) th.join();
  }
};

ShowPlace::ShowPlace(AppCore& app) : fA(app) {
#ifndef __EMSCRIPTEN__  // the browser preview has no disk to come back to
  const std::string dir = folder(app);
  if (dir.empty()) return;
  auto w = std::make_unique<Writer>();
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
  if (!w->lock.take(std::filesystem::u8path(dir + "/playing.lock"))) return;  // a second open Fortuan: the place is the first one's
  w->file = dir + "/playing.json";
  fW = std::move(w);
  std::string t;
  bool ok = false;
  if (!frame::readFile(fW->file, &t)) return;
  const Json j = Json::parse(t, &ok);
  const Json* on = ok ? j.find("playing") : nullptr;
  if (!on || !on->boolean()) return;
  fP.path = j.get("path"); fP.kept = j.get("kept"); fP.name = j.get("name"); fP.part = j.get("part"); fP.partName = j.get("partName");
  fP.beat = j.getNum("beat"); fP.at = j.getNum("at"); fP.bar = (int)j.getNum("bar", 1);
  fP.set = (int)j.getNum("set", -1); fP.song = (int)j.getNum("song", -1);
  if (const Json* v = j.find("live")) fP.live = v->boolean();
  const double age = wall() - fP.at;
  fOnDisk = true;
  fHas = (!fP.path.empty() || !fP.kept.empty()) && std::isfinite(fP.beat) && fP.beat >= 0 && age < kOld && age > -kOld;
#endif
}

ShowPlace::~ShowPlace() { if (fW && fOnDisk && !fGoing) fW->put(kNothing); }

std::string ShowPlace::button() const {
  if (fP.live && !fP.partName.empty()) return "Continue at " + (fP.partName.size() > 24 ? utf8::cut(fP.partName, 24) : fP.partName);
  return "Continue at Bar " + std::to_string(fP.bar);
}

std::string ShowPlace::words() const { return "“" + fP.name + "” was playing when Fortuan stopped."; }

void ShowPlace::choose(bool goesOn) {
  fHas = false;
  fGoing = goesOn;
}

void ShowPlace::started() {
  fReady = true;
  fHas = false;
  if (!fGoing) return;
  const song::Song* s = fA.arrangement()->song();
  if (!s || !((!fP.path.empty() && s->path == fP.path) || (!fP.kept.empty() && s->keepId == fP.kept))) {
    fGoing = false;
    fA.ui().notify("“" + fP.name + "” could not be opened, so nothing plays", ui::kMustSee);
    return;
  }
  fReport = crash::last() != nullptr;
  fA.arrangement()->locate(s->sigs.barAt(fP.beat));
  fSince = steady();
  fA.host().callLater(0.05);
}

// the song is loaded: it plays, in Live the part that played goes round again
void ShowPlace::begin() {
  ui::ArrangeScreen& A = *fA.arrangement();
  fGoing = false;
  const double beat = A.song()->sigs.barAt(fP.beat);
  if (SetList* L = fA.setListIf()) L->here(fP.set, fP.song);
  if (fP.live) {
    double at = beat;  // the song may have been edited, and its parts moved
    if (const int i = A.song()->partById(fP.part); i >= 0) {
      const song::Section& p = A.song()->sections[(size_t)i];
      if (at < p.start - 1e-6 || at >= p.start + p.len - 1e-6) at = p.start;
    }
    A.livePlay().setOn(true, at);
    A.play(at);
  } else A.play(beat);
}

void ShowPlace::step() {
  ui::ArrangeScreen* A = fA.arrangement();
  if (!A || !fReady || !fW) return;
  const double t = steady();
  if (fGoing) {
    if (!A->engine().loading() && A->stats.loads && A->stats.loadOk) begin();
    else if (t - fSince > kOpens) {
      fGoing = false;
      fA.ui().notify("“" + fP.name + "” did not load, so nothing plays", ui::kMustSee);
    } else fA.host().callLater(0.05);
    return;
  }
  const bool live = A->livePlay().on();
  if (fReport) {  // the show is over: now what ended Fortuan can be told
    if (A->playing() || live) fQuiet = -1;
    else if (fQuiet < 0) { fQuiet = t; fA.host().callLater(kAfterShow + 0.1); }
    else if (t - fQuiet >= kAfterShow && !fA.ui().dialogOpen()) {
      fReport = false;
      if (crash::last() && fA.frame().askCrash) fA.frame().askCrash("It stopped while “" + fP.name + "” was playing.", nullptr);
    }
  }
  // loops that play alone have no place in the song, and a recording is not taken up again by playing
  const bool on = A->playing() && A->song() && !A->launcher().only() && !fA.bench().running() && (live || !fA.fileServices().recording());
  if (!on) {
    if (fOnDisk) { fOnDisk = false; fKey.clear(); fW->put(kNothing); }
    return;
  }
  const song::Song& s = *A->song();
  SetList* L = fA.setListIf();
  const std::string key = s.path + "\n" + s.keepId + "\n" + (live ? A->livePlay().part() : "-") + "\n" + (L ? std::to_string(L->set()) + "/" + std::to_string(L->now()) : "");
  if (key == fKey && t < fNext) return;
  double beat = A->engine().heardBeat(0, nullptr);
  if (!std::isfinite(beat)) beat = A->beatNow();
  beat = std::max(0.0, beat);
  Json j = Json::object();
  j.set("playing", true).set("name", s.name).set("path", s.path).set("kept", s.keepId).set("beat", beat).set("bar", s.sigs.number(beat)).set("at", wall()).set("live", live);
  if (live) {
    const std::string part = A->livePlay().part();
    j.set("part", part);
    if (const int i = s.partById(part); i >= 0) j.set("partName", s.sections[(size_t)i].name);
  }
  if (L) j.set("set", L->set()).set("song", L->now());
  fW->put(j.dump(false));
  fOnDisk = true;
  fKey = key;
  fNext = t + kEvery;
  fA.host().callLater(kEvery + 0.02);  // the window may be behind another one, where no frames come
}

void ShowPlace::settle() { if (fW) fW->settle(); }

}  // namespace fn
