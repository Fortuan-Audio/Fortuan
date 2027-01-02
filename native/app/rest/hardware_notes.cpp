// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the notes of the instrument Outboard (native/instruments/outbi.cpp) to the synths on the desk. The engine stamps each
// with the moment it leaves; a thread here hands it to its MIDI output a little before when that output keeps the time itself
// (MidiSystem::sendAt), and waits for the moment otherwise. It runs only while such an instrument
// stands in the song.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "ctl/controllers.h"
#include "ctl/hub.h"
#include "ctl/midi.h"
#include "devices/dock.h"
#include "rest/hardware_notes.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "song/engine.h"

namespace fn::rest {
namespace {
int64_t nowNs() { return (int64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct NoteSender {
  std::atomic<bool> run{false};
  std::thread th;
  std::mutex m;
  std::shared_ptr<const HardwarePorts> ports = std::make_shared<HardwarePorts>();
  HardwareDelivery delivery;
  void set(HardwarePorts p) { std::lock_guard<std::mutex> g(m); ports = std::make_shared<const HardwarePorts>(std::move(p)); }
  void start(song::Engine* eng) {
    if (run) return;
    run = true;
    th = std::thread([this, eng] {
      std::vector<song::Engine::HardwareNote> wait;
      while (run) {
        if (eng->hardwareDrain(wait)) std::stable_sort(wait.begin(), wait.end(), [](const auto& a, const auto& b) { return a.ns < b.ns; });
        if (!wait.empty() || delivery.waiting()) {
          std::shared_ptr<const HardwarePorts> ps;
          { std::lock_guard<std::mutex> g(m); ps = ports; }
          delivery.send(wait, *ps, nowNs());
        }
        std::this_thread::sleep_for(std::chrono::microseconds(500));
      }
    });
  }
  void stop() { if (!run) return; run = false; if (th.joinable()) th.join(); }
  ~NoteSender() { stop(); }
};
NoteSender& notes() { static NoteSender s; return s; }

ctl::MidiSystem* midiOf(AppCore& app) { auto* c = app.controllers(); return c ? c->hub().midi() : nullptr; }

std::vector<std::string> wanted(AppCore& app) {  // the outputs the song's instruments play on
  std::vector<std::string> v;
  const song::Song* S = songOf(app);
  if (!S) return v;
  const fm::Value T = S->value().get("tracks");
  for (size_t i = 0; i < T.size(); ++i) {
    const fm::Value I = T.at(i).get("inst"), p = I.get("port");
    if (I.get("preset").str() == "outbi" && p.isStr() && !p.str().empty() && p.str() != "off") v.push_back(std::string(p.str()));
  }
  return v;
}

class NotePump : public ui::View {  // owns the thread's life, and looks once a second whether an output came or went
 public:
  explicit NotePump(AppCore& app) : fApp(app) { width(0).height(0); setHidden(true); }
  ~NotePump() override;
  void look() {
    ui::ArrangeScreen* A = fApp.arrangement();
    const std::vector<std::string> names = A ? wanted(fApp) : std::vector<std::string>();
    if (names.empty()) { notes().stop(); fSeen.clear(); return; }
    std::vector<std::string> seen;
    HardwarePorts use;
    ctl::MidiSystem* M = midiOf(fApp);
    if (M) for (auto& p : M->ports()) {
      if (p.input || use.count(p.name) || std::find(names.begin(), names.end(), p.name) == names.end()) continue;
      if (!M->open(p.id)) continue;
      seen.push_back(p.id);
      use[p.name] = {[M, id = p.id](const unsigned char* b, int n) { return M->send(id, b, (size_t)n); },
                     [M, id = p.id](const unsigned char* b, int n, int64_t at) { return M->sendAt(id, b, (size_t)n, at); }};
    }
    for (auto& sp : syncPorts()) if (sp.send) use[sp.name] = {[send = sp.send](const unsigned char* b, int n) { send(b, n, 0); return true; }};  // tests
    if (seen != fSeen || !notes().run) { fSeen = seen; notes().set(std::move(use)); }
    notes().start(&A->engine());
    wakeAt(fNow + 1);
  }
  void wake(double now) override { fNow = now; look(); }
  bool hitSelf(SkPoint) const override { return false; }
 private:
  AppCore& fApp;
  std::vector<std::string> fSeen;
  double fNow = 0;
};
NotePump* gPump = nullptr;
NotePump::~NotePump() { if (gPump == this) gPump = nullptr; notes().stop(); }
}  // namespace

void installHardwareNotes(AppCore& app) {
  AppCore* ap = &app;
  if (auto* D = app.devicesDock()) D->midiOuts = [ap] {
    std::vector<std::string> v;
    if (auto* M = midiOf(*ap)) for (auto& p : M->ports()) if (!p.input && std::find(v.begin(), v.end(), p.name) == v.end()) v.push_back(p.name);
    for (auto& sp : syncPorts()) if (sp.send) v.push_back(sp.name);
    return v;
  };
  if (!app.arrangement()) return;
  auto before = app.arrangement()->onSongChanged;
  app.arrangement()->onSongChanged = [ap, before] {
    if (before) before();
    if (!gPump && wanted(*ap).empty()) return;
    if (!gPump || gPump->window() != &ap->ui()) gPump = ap->ui().root()->add<NotePump>(*ap);
    gPump->look();
  };
}
}  // namespace fn::rest
