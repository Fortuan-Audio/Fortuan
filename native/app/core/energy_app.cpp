// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Energy saver in the app: its settings, the computer's power and the leaf reach core/energy.h here, and what it says goes
// to applyRates(), the look and the top bar. docs/native-ui/energy-saver.md
#include <algorithm>

#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/materials.h"
#include "devices/dock.h"
#include "frame/settings.h"
#include "plugins/pic_keeper.h"
#include "plugins/preset_keeper.h"
#include "rest/autofreeze.h"
#include "rest/foresight.h"
#include "rest/seal.h"
#include "samples/install.h"
#include "singer/keeper.h"
#include "song/engine.h"

namespace fn {
namespace {
constexpr double kAskEvery = 30;  // seconds between two looks at a power supply that sends no word
}

void AppCore::wireEnergy() {
  auto& p = fFrame->prefs;
  frame::settingLive()["energy.now"].value = [this] { return fEnergy.state(); };
  auto waits = [this](const char* id, std::function<std::string()> say) {  // the row's own line, and what goes on now
    const frame::SettingRow* r = frame::findSetting(id);
    const std::string row = r ? r->hint : "";
    frame::settingLive()[id].hint = [row, say] { const std::string s = say(); return s.empty() ? row : row + ". " + s; };
  };
  waits("general.checkUpdates", [this] { return fEnergy.jobsWait() ? "Waits for power" : ""; });
  waits("general.autoUpdate", [this]() -> std::string {
    auto& u = fFrame->updater;
    if (const std::string by = fHost.updatesBy(); !by.empty()) return by + " does this for your copy";
    if (!u.hasIO()) return "Not available in this copy";
    if (!fFrame->prefs.flag("general.autoUpdate")) return "";
    if (u.installsOnClose()) return u.manifest().version + " is ready";
    if (u.state() == frame::Updater::Downloading) return "Downloading " + u.manifest().version;
    return fEnergy.jobsWait() ? "Waits for power" : "";
  });
  waits("plugins.scanAtStart", [this] { return scanWaits() ? "Waits for power" : ""; });
  waits("energy.engineRest", [this] { return fArr->engine().resting() ? "It rests now" : ""; });
  fFrame->jobsWait = [this] { return fEnergy.jobsWait(); };
  fArr->onLeaf = [this] {
    fEnergy.pause(!fEnergy.paused());
    energyTurned();
  };
  p.observe([this](const std::string& id) { if (id.rfind("energy.", 0) == 0) energyPrefs(); });
  energyPrefs();
}

void AppCore::energyPrefs() {
  auto& p = fFrame->prefs;
  Energy::Parts q;
  q.frames = p.flag("energy.frames");
  q.meters = p.flag("energy.meters");
  q.look = p.flag("energy.look");
  q.motion = p.flag("energy.motion");
  q.engineRest = p.flag("energy.engineRest");
  q.jobs = p.flag("energy.jobs");
  q.lowBattery = p.flag("energy.lowBattery");
  q.sign = p.flag("energy.sign");
  fEnergy.power({fHost.onBattery(), fHost.batteryPercent(), fHost.lowPower()});
  fEnergy.set(Energy::modeOf(p.text("energy.mode")), q);
  energyTurned();
  energyAsk();
}

void AppCore::powerChanged() {
  if (!fFrame || !fComfort) return;
  fEnergy.power({fHost.onBattery(), fHost.batteryPercent(), fHost.lowPower()});
  energyTurned();
  if (const double in = fEnergy.noticeIn(); in >= 0) fHost.callLater(in);
}

void AppCore::readPower() {
  if (fHost.powerAsked()) powerChanged();
  energyAsk();
}

// Linux says nothing when the plug is pulled: while it matters (Auto, or a battery to warn about, and the window in front) the app looks twice a minute
void AppCore::energyAsk() {
  const bool level = fEnergy.mayWarn() && fEnergy.power().percent >= 0;  // On: only for a low battery
  if (!fHost.powerAsked() || (fEnergy.mode() != Energy::Mode::Auto && !level) || fInBack) { fPowerAskAt = -1; return; }
  const double now = fEnergy.clock();
  if (fPowerAskAt > now) return;  // that look comes anyway
  fPowerAskAt = now + kAskEvery;
  fHost.callLater(kAskEvery);
}

void AppCore::energyLater() {
  if (fPowerAskAt >= 0 && fEnergy.clock() >= fPowerAskAt - 0.05) {
    fPowerAskAt = -1;
    if (!fInBack) readPower();
  }
  energyWarn();
  if (const std::string say = fEnergy.notice(); !say.empty()) fFrame->notices.post(say, 0);  // as every small notice: Settings > Notifications can hide it, the list keeps it
}

void AppCore::energyTurned() {
  const bool glass = ui::glassLook(), plain = ui::plainLook, tex = ui::texturesOn;
  applyRates();
  fArr->engine().rest(fEnergy.engineRests());
  if (auto* cpu = fArr->cpuMeter()) cpu->look();  // a few more readings: it shows the rest
  const bool wait = fEnergy.jobsWait();
  if (fSamples) fSamples->hold(wait);
  if (!wait) {  // what waited goes on by itself; what has nothing to do does nothing
    if (fFreeze) fFreeze->resume();
    if (fSealer) fSealer->look();
    if (fForesight) fForesight->look();
    if (fSinger) fSinger->look();
    if (fPics) fPics->resume();
    scanResume();
    if (!fStartup) fFrame->checkUpdatesQuietly();
  }
  if (fPresets) fPresets->resume();
  energyWarn();
  fArr->energyShows(fEnergy.sign(), fEnergy.paused(), fEnergy.tip());
  if (plain != ui::plainLook || tex != ui::texturesOn) {
    if (glass != ui::glassLook()) { fDevices->sideMoved(); fUi.layoutDirty(); }  // see-through panes become solid ones, or back
    fUi.invalidateAll();
  }
}

// once a discharge, whether it saves now or not
void AppCore::energyWarn() {
  if (!fEnergy.warns()) return;
  if (fStartup || fReading || fFrame->starting()) { fHost.callLater(5); return; }  // the songs are not back yet
  fEnergy.warned();
  fCopyAt = fEnergy.power().percent;
  if (fArr->playing() || fArr->recording()) {  // writing a big song and its plug-ins takes a moment: never while it plays
    fFrame->notices.post("Battery at " + std::to_string(fCopyAt) + " %. Song copy comes after Stop", 2);
    return;
  }
  energyCopy();
}

void AppCore::energyCopy() {
  if (fCopyAt < 0 || fArr->playing() || fArr->recording()) return;
  const std::string at = "Battery at " + std::to_string(std::exchange(fCopyAt, -1)) + " %";
  bool ok = true;
  const int n = backupSongs(ok);
  if (!ok) fFrame->notices.post(at + ". Song copy failed: save now", 3);
  else fFrame->notices.post(at + (n == 0 ? "" : n == 1 ? ". Song copy saved" : ". Song copies saved"), 2);
}

}  // namespace fn
