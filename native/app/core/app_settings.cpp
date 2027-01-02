// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Settings rows and the parts of the app they are about (task WLP, 22 Dec 2026). Every row of
// frame/settings_schema.cpp must be read somewhere: tests/settings_test.cpp looks for its id in the source.
// Nothing here owns a timer: rows are applied when they change (docs/perf/cpu-rules.md). Autosave, the Time Machine's own
// snapshots and what comes back at the next start: core/song_keep.cpp.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <thread>

#include "devices/gaia_time.h"
#include "arrange/box_fill.h"
#include "arrange/frame_bars.h"
#include "arrange/loudness.h"
#include "arrange/measure.h"
#include "arrange/mouse_tools.h"
#include "arrange/settings_mark.h"
#include "arrange/track_look.h"
#include "arrange/song_grid.h"
#include "arrange/song_overview.h"
#include "core/pointers.h"
#include "core/note_name.h"
#include "devices/catalog.h"
#include "cloud/cloud.h"
#include "copies/copies.h"
#include "core/app_core.h"
#include "feedback/feedback.h"
#include "core/ui/materials.h"
#include "core/ui/relief.h"
#include "core/ui/glass_windows.h"
#include "core/head_fix.h"
#include "rest/filter_test.h"
#include "core/room_fix.h"
#include "core/sound_cards.h"
#include "core/show_ear.h"
#include "core/speaker_set.h"
#include "core/sound_page.h"
#include "core/ui/resources.h"
#include "core/ui/anim.h"
#include "frame/axolotl.h"
#include "frame/settings_mouse.h"
#include "files/files.h"
#include "json.h"
#include "midiwin/midiwin.h"
#include "midiwin/sound.h"
#include "devices/browser.h"
#include "devices/mods.h"
#include "devices/panel.h"
#include "devices/preset_wheel.h"
#include "mixer/fader_looks.h"
#include "mixer/mixer.h"
#include "mixer/strip_draw.h"
#include "pianoroll/note_calm.h"
#include "rest/song_listen.h"
#include "rest/autofreeze.h"
#include "rest/detail_run.h"
#include "rest/seal.h"
#include "rest/foresight.h"
#include "rest/sound_history.h"
#include "rest/standby.h"
#include "rest/rest.h"
#include "sha256.h"
#include "singer/keeper.h"

namespace fn {
namespace fs = std::filesystem;
namespace {

double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }

uint32_t modsOf(const std::string& s) {
  if (s == "ctrl") return kCtrl;
  if (s == "alt") return kAlt;
  if (s == "shift") return kShift;
  if (s == "ctrl+shift") return kCtrl | kShift;
  if (s == "alt+shift") return kAlt | kShift;
  return 0;
}

fs::path u8(const std::string& s) { return fs::u8path(s); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }

std::string safeName(std::string s) {
  for (char& c : s) if (std::string("/\\:*?\"<>|").find(c) != std::string::npos || (unsigned char)c < 32) c = '-';
  return s.empty() ? "Song" : s;
}

// keeps the newest `keep` files of `dir` whose name starts with `stem`
void pruneFiles(const fs::path& dir, const std::string& stem, int keep) {
  std::error_code ec;
  std::vector<fs::path> all;
  // (increment with ec: nothing here may throw, the second backup folder is pruned on a thread and its drive can go away)
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (str(it->path().filename()).rfind(stem, 0) == 0) all.push_back(it->path());
  std::sort(all.begin(), all.end());  // the date is in the name: oldest first
  for (size_t i = 0; i + (size_t)keep < all.size(); ++i) fs::remove(all[i], ec);
}

// the song file goes into "song backups" beside it before a save writes over it. from: another state of the song than its file
bool backup(const std::string& path, int keep, const std::string& appDir, const std::string& from = "") {
  std::error_code ec;
  const fs::path p = u8(path), src = from.empty() ? p : u8(from);
  if (keep <= 0 || !fs::exists(src, ec)) return false;
  const fs::path dir = appDir.empty() ? p.parent_path() / "song backups" : u8(appDir);
  fs::create_directories(dir, ec);
  const std::time_t t = std::time(nullptr);
  char d[32];
  std::strftime(d, sizeof d, "%Y-%m-%d %H.%M.%S", std::localtime(&t));
  const std::string stem = str(p.stem()) + " backup ";
  fs::path to = dir / u8(stem + d + str(src.extension()));
  // a second save in the same second must not write over the state from before the first ('_' sorts after '.': newer)
  for (int n = 2; fs::exists(to, ec) && n < 1000; ++n) to = dir / u8(stem + d + "_" + std::to_string(n) + str(src.extension()));
  const bool ok = fs::copy_file(src, to, ec) && !ec;
  if (ok || from.empty()) pruneFiles(dir, stem, keep);
  return ok;
}

// The second backup folder, best on another drive: a copy of what was just saved. On its own thread, so that a slow or
// sleeping disk never holds the screen. A copy is whole or not there.
void copyTo(const std::string& path, const fs::path& dir, int keep) {
  std::error_code ec;
  fs::create_directories(dir, ec);
  const fs::path src = u8(path);
  const std::time_t t = std::time(nullptr);
  char d[32];
  std::strftime(d, sizeof d, "%Y-%m-%d %H.%M.%S", std::localtime(&t));
  const std::string stem = str(src.stem()) + " backup ";
  fs::path to = dir / u8(stem + d + str(src.extension()));
  for (int n = 2; fs::exists(to, ec) && n < 1000; ++n) to = dir / u8(stem + d + "_" + std::to_string(n) + str(src.extension()));
  const fs::path part = dir / u8("." + str(to.filename()) + ".part");
  if (fs::copy_file(src, part, fs::copy_options::overwrite_existing, ec) && !ec) {
    fs::rename(part, to, ec);
    if (!ec) pruneFiles(dir, stem, keep);
  }
  fs::remove(part, ec);
}

}  // namespace

void AppCore::copyBackup(const std::string& path) {
  const std::string root = fFrame->prefs.text("project.backupCopy");
  if (root.empty() || path.empty()) return;
  std::error_code ec;
  if (!fs::is_directory(u8(root), ec)) {  // never made here: an unplugged drive must not turn into a folder on this one
    fUi.notify("Second backup folder is not there, so this save has no copy in it", 3);
    return;
  }
  const fs::path dir = u8(root) / u8(backupFolder(path)).filename();
  const int keep = std::max(1, (int)fFrame->prefs.number("project.backups"));
#ifdef __EMSCRIPTEN__
  copyTo(path, dir, keep);  // the web preview has no threads
#else
  std::thread(copyTo, path, dir, keep).detach();
#endif
}

// the app's own place for a song's backups: one folder per song file
std::string AppCore::backupFolder(const std::string& path) const {
  return str(u8(fHost.settingsDir()) / "song backups" / u8(str(u8(path).stem()) + " " + fm::Sha256::hex(path).substr(0, 8)));
}

// The battery is nearly empty (core/energy_app.cpp). Unsaved work goes into the autosave folder first (File > Unsaved songs; the next
// start brings it back). A song that has a file then gets a backup of what it is now, as a save makes one (Open a backup…)
int AppCore::backupSongs(bool& ok) {
  auto& p = fFrame->prefs;
  const int keep = (int)p.number("project.backups");
  const std::string kept = fHost.settingsDir() + "/autosave/";
  int n = 0;
  ok = true;
  auto one = [&](const std::string& path, const std::string& keepId) {  // keepId: its newest state is there, not in its file
    const std::string from = keepId.empty() ? "" : kept + keepId + ".421";
    bool got = !keepId.empty();
    if (!path.empty() && keep > 0) {
      const bool inApp = p.flag("project.backupsInApp");
      const bool made = backup(path, keep, inApp ? backupFolder(path) : "", from) || (!inApp && backup(path, keep, backupFolder(path), from));  // (a folder nobody may write to)
      ok = ok && (made || got);
      got = got || made;
    }
    n += got;
  };
  auto open = [&](song::Song& s) {
    if (s.empty()) return;
    if (!keepSong(s)) { ok = false; return; }
    one(s.path, s.dirty() ? s.keepId : "");
  };
  if (!fNoSong && fArr->song()) open(*fArr->song());
  for (size_t i = 0; i < fTabs.size(); ++i) {
    if (fTabs[i].song) open(*fTabs[i].song);
    else if ((int)i != fTab) one(fTabs[i].path, fTabs[i].dirty ? fTabs[i].kept : "");  // not read since the start
  }
  return n;
}

void AppCore::sendListen() {
  auto& p = fFrame->prefs;
  const bool bp = p.flag("audio.bitPerfect");  // nothing between the master and the converter
  song::Engine::Listening l;
  l.mode = fListenMode;
  l.mono = !bp && p.flag("audio.monoCheck");
  l.swap = !bp && p.flag("audio.swapLR");
  l.dim = fDim;
  l.balance = bp ? 0 : std::clamp((int)std::lround(p.number("audio.balance")), -100, 100);
  l.dc = !bp && p.flag("audio.dcBlock");
  if (!bp && p.flag("audio.limiter")) { l.hasCeil = true; l.ceil = std::clamp(std::atof(p.text("audio.ceiling").c_str()), -24.0, 0.0); }
  // the Mixer's Match loudness: the louder of two mixes plays this much quieter, behind everything else
  if (const float trim = fArr->mixer() ? fArr->mixer()->matchDb() : 0; !bp && trim < -0.04f) l.trim = std::max(-24.f, trim);
  fArr->engine().listen(l);
  if (fRoom) fRoom->send();
  if (fHead) fHead->send();
}

static double steadyNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
// A card that has just come may be held by the system for a moment, and the computer's own sound may still point at the one that left
// (Linux without a sound server, Fortuan OS): an open that failed is tried again, by itself. Seldom while another output plays, because
// each try interrupts it, and not then after a choice made by hand.
void AppCore::openAudioDevice(bool say, bool again) {
  auto& p = fFrame->prefs;
  if (!again) { fOutTries = 0; fOutByHand = say; }
  fOutDue = -1;
  const int turn = ++fOutTurn;
  if (fSound) fSound->opening();  // a new or returning device comes in softly
  const bool daw = fArr->engine().dawNow().there;  // Fortuan sits in another DAW: that is the output, the chosen one is kept
  fArr->engine().outputUpsample = fSound && !daw ? fSound->wantedUpsample() : 0;
  fArr->engine().outputDirect = fSound && !daw ? fSound->wantedDirect() : 0;
  fArr->engine().outputUpsampleFilter = p.text("audio.upsampleFilter");
  fArr->engine().setOutput(daw ? std::string(fArr->engine().dawUid()) : p.text("audio.output"), daw ? 0 : fSound ? fSound->wantedRate() : std::atof(p.text("audio.sampleRate").c_str()), std::atoi(p.text("audio.buffer").c_str()),
                           [this, say, turn](bool ok, std::string) {
    if (turn != fOutTurn) return;  // another open is on its way
    const bool plays = fArr->engine().outputPlays;
    const int most = plays ? (fOutByHand || (fSound && fSound->taking && fSound->taking()) ? 0 : 3) : 8;
    if (!ok && fSound && fSound->outputHere() && fOutTries < most) {
      const double in = plays ? 1 << fOutTries : 0.5 + 0.5 * fOutTries;
      ++fOutTries;
      fOutDue = steadyNow() + in;
      fHost.callLater(in);
      if (!plays || !fOutByHand) return;
    }
    if (!ok) fUi.notify("The chosen output is not connected or did not open: Fortuan plays on the system's default output", 2);
    else if (say) fUi.notify("Audio output changed", 1);
    if (fSound) fSound->opened();
  });
}

void AppCore::outputTimeUp() {
  if (fOutDue > 0 && steadyNow() >= fOutDue - 0.02) openAudioDevice(false, true);
}

// how often meters, pictures and frames are drawn: the rows of Settings > Performance together
void AppCore::applyRates() {
  auto& p = fFrame->prefs;
  // the user's own rows and the Energy saver: the one that asks for less counts
  const bool light = p.flag("performance.lightest") || fEnergy.lightest();
  const bool back = fInBack && (p.flag("performance.backgroundRest") || fEnergy.restsBehind());
  const double cap = back && fEnergy.restsBehind() ? Energy::kBehind : fEnergy.meters();
  auto least = [cap](double hz) { return cap > 0 && (hz <= 0 || hz > cap) ? cap : hz; };
  const double slow = back ? 8 : light ? 15 : 0;  // resting in the back, or the lightest look: everything that follows the sound
  ui::MeterView::cap = cap;
  ui::MeterView::rate = least(slow > 0 ? slow : 30);
  // the Mixer: with every frame the screen shows, or as often as chosen ("display" reads as 0 = every frame)
  ui::MixerRate::hz = least(slow > 0 ? slow : std::max(0.0, std::atof(p.text("performance.mixerRate").c_str())));
  ui::MeterView::maxGhosts = light ? 2 : 6;
  ui::HistoryView::fps = least(back ? 8 : light ? 20 : 60);
  fFrameLimit = std::atof(p.text("performance.frameLimit").c_str());  // "display" = 0
  if (light && (fFrameLimit <= 0 || fFrameLimit > 60)) fFrameLimit = 60;
  fHost.freeFrames(p.text("performance.frameLimit") == "none" && !light && !back && fEnergy.frames() <= 0);
  ui::LightEngine::power = light ? 0.f : ui::LightEngine::kPower;
  ui::texturesOn = !light;
  ui::plainLook = fEnergy.plain();
  ui::stillNow = fEnergy.still();
  dev::EqGraph::lean = light;
  dev::Heard::motion = !light && !back;  // the instruments' pictures move while they play
  ui::MeterView::calm = p.flag("mixer.calmMeters");
  const bool follow = p.flag("look.systemMotion");  // the computer's own accessibility settings
  ui::Tween::instant = light || p.flag("look.reduceMotion") || (follow && fHost.reduceMotion() == 1);
  dev::Heard::calm = ui::calmFlash = follow && fHost.dimFlashing() == 1;
  fArr->settingsMark()->turn();  // it stands or goes on
  hdrLook();
  frame::axolotlTurn();
}

void AppCore::placeMap() {
  if (fArrBottom) fArr->showMap(fFrame->prefs.flag("layout.map"));
}

// The Map's side and the order of the rows say the same: over the tracks, or under them. `sideFirst`: the side was chosen
// just now, so the Map's row moves; else the order says where it is. Left and right of them it has no row.
void AppCore::mapSideAndOrder(bool sideFirst) {
  auto& p = fFrame->prefs;
  const ui::MapSide s = ui::mapSideOf(p.text("layout.mapSide"));
  if (ui::upright(s)) return;
  std::vector<std::string> o = frame::layoutOrder(p.text("layout.order"));
  const auto at = std::find(o.begin(), o.end(), "map");
  const bool above = at < std::find(o.begin(), o.end(), "arr");
  if (above == (s == ui::MapSide::Top)) return;
  if (!sideFirst) { p.set("layout.mapSide", frame::Json(std::string(above ? "top" : "bottom"))); return; }
  o.erase(at);
  o.insert(above ? o.end() : o.begin(), "map");
  p.set("layout.order", frame::Json(o[0] + "," + o[1] + "," + o[2] + "," + o[3]));
}

void AppCore::applyLayout() {
  auto& p = fFrame->prefs;
  if (!fArrBottom) return;
  fArr->setHeadersRight(p.flag("layout.headersRight"));
  fArr->mapPeeks = p.flag("layout.mapHover");
  fArr->mapPanel()->setPanelHeight((float)p.number("layout.mapHeight"));
  fArr->mapPanel()->setPanelWidth((float)p.number("layout.mapWidth"));
  const ui::MapSide side = ui::mapSideOf(p.text("layout.mapSide"));
  const bool moved = side != fArr->mapDock().side;
  if (moved) fArr->placeMap(side);
  fArr->setSeveralMaps(p.flag("layout.mapSeveral"));
  placeMap();
  const std::vector<std::string> order = frame::layoutOrder(p.text("layout.order"));
  if (order == fLayout && !moved) return;
  fLayout = order;
  bool above = true;
  for (auto& k : order) {
    if (k == "arr") { above = false; continue; }
    if (k == "map" && ui::upright(side)) continue;
    ui::View* v = k == "fx" ? (ui::View*)fDevices : k == "tr" ? fArr->transportRow() : (ui::View*)fArr->mapPanel();
    ui::View* to = above ? fArr->topSlot() : fArrBottom;
    if (std::unique_ptr<ui::View> own = v->parent()->takeChild(v)) to->addChild(std::move(own));
  }
  fArr->placeOthers();
  fUi.invalidateAll();
}

void AppCore::midiLightsPlace() {
  bool there = fFrame->prefs.flag("midi.sync.out");
  for (auto& d : fCtl->hub().devices()) there |= d->on && d->s;
  fArr->midiThere(there);
}

void AppCore::wireSettings() {
  auto& p = fFrame->prefs;
  p.define("layout.mapHeight", frame::Json((double)ui::ArrMapPanel::kNormalH));  // set by dragging the Map's edge
  p.define("layout.mapWidth", frame::Json((double)ui::ArrMapPanel::kNormalW));
  p.define("map.others", frame::Json(std::string("[]")));
  // Until 26 Dec 2026 the Visualizer could stand on a side of the tracks: now the Map does. The text of its settings had its
  // docked width then.
  if (p.text("visualizer").find("\"w\"") != std::string::npos) {
    const std::string at = p.text("layout.vizDock");
    if (p.flag("layout.viz") && at != "float") {
      if (!at.empty()) p.set("layout.mapSide", frame::Json(at));
      mapSideAndOrder(true);
      p.set("layout.map", frame::Json(true));
      p.set("layout.viz", frame::Json(false));
    }
  }
  p.set("layout.vizDock", frame::Json());
  mapSideAndOrder(false);
  if (fArrBottom) fArr->placeMap(ui::mapSideOf(p.text("layout.mapSide")));  // first: the others stand on the sides it leaves
  fArr->setOtherMaps(p.text("map.others"));
  applyLayout();
  fArr->onMapShown = [this](bool on) { fFrame->prefs.set("layout.map", frame::Json(on)); };
  fArr->onMapSide = [this](ui::MapSide s) { fFrame->prefs.set("layout.mapSide", frame::Json(std::string(ui::mapSideId(s)))); };
  fArr->onSeveralMaps = [this](bool on) { fFrame->prefs.set("layout.mapSeveral", frame::Json(on)); };
  fArr->onOtherMaps = [this] { fFrame->prefs.set("map.others", frame::Json(fArr->otherMaps())); };
  fArr->mapPanel()->onSize = [this] {
    const ui::ArrMapPanel* m = fArr->mapPanel();
    fFrame->prefs.set(m->column() ? "layout.mapWidth" : "layout.mapHeight", frame::Json((double)m->panelSize()));
  };
  p.observe([this](const std::string& id) {
    if (id == "layout.mapSide" || id == "layout.order") mapSideAndOrder(id == "layout.mapSide");
    if (id.rfind("layout.", 0) == 0) applyLayout();
  });
  ui::MixerPanel* mx = fArr->mixer();

  // the Mixer's Throw button: its level and whether it writes automation (right-click the button)
  p.define("window.mixerThrow", frame::Json::object());
  if (const frame::Json t = p.get("window.mixerThrow"); t.type == frame::Json::Obj) {
    fArr->throwLevel = std::clamp(t.getNum("level", 0.8), 0.05, 1.0);
    fArr->throwWrite = t.getNum("write", 1) > 0;
    fArr->throwTold = t.getNum("told", 0) > 0;
  }
  fArr->onThrowOpts = [this] { fFrame->prefs.set("window.mixerThrow", frame::Json::object().set("level", fArr->throwLevel).set("write", fArr->throwWrite ? 1.0 : 0.0).set("told", fArr->throwTold ? 1.0 : 0.0)); };

  // ---- Mixer: the rows and the Mixer's own ⚙ menu are two views of the same options
  auto levels = [](const ui::MixerOpts& o) {
    ui::MeterView::fall = o.fall == 2 ? 0.7f : o.fall == 1 ? 2.f : 0.f;
    ui::MeterView::holdPeaks = o.peakHold;
    ui::strip::tileLook = o.tileLook;
  };
  auto toMixer = [this, mx, levels] {
    auto& p = fFrame->prefs;
    ui::MixerOpts& o = mx->opts;
    o.fx = p.flag("mixer.showFx");
    o.sends = p.flag("mixer.showSends");
    o.out = p.flag("mixer.showOut");
    const int k = std::atoi(p.text("mixer.picture").c_str());
    o.picture = k > 0;
    if (k > 0) o.pic = ui::MixerOpts::picLive(k - 1);  // (a picture that is gone: what stands in its place)
    o.scope = ui::PicView::scopeOf(p.text("mixer.stereoPicture"));
    o.pan = p.flag("mixer.showPan");
    o.buttons = p.flag("mixer.showButtons");
    o.scale = p.flag("mixer.showScale");
    o.number = p.flag("mixer.channelNumber");
    o.loudness = p.flag("mixer.masterLoudness");
    o.peak = p.flag("mixer.showPeak");
    o.reduction = p.flag("mixer.showReduction");
    o.value = p.flag("mixer.showValue");
    o.groupBand = p.flag("mixer.groupBand");
    o.signs = p.flag("mixer.effectSigns");
    o.impact = p.flag("mixer.impact");
    o.nameLow = p.text("mixer.names") == "bottom";
    o.tileLook = ui::tileLookOf(p.text("mixer.tileLook"));
    o.notes = p.flag("mixer.notes");
    o.clashMarks = p.flag("mixer.clashMarks");
    o.panKind = ui::MixerOpts::panOf(p.text("mixer.panControl"));
    o.shows = ui::MixerOpts::showsOf(p.text("mixer.levelShows"));
    o.levelColour = ui::MixerOpts::levelColourOf(p.text("mixer.levelColour"));
    o.numbers = ui::MixerOpts::numbersOf(p.text("mixer.scaleNumbers"));
    o.ghost = ui::MixerOpts::ghostOf(p.text("mixer.panGhost"));
    o.faderH = (float)p.number("mixer.faderPx");
    o.pinMaster = p.flag("mixer.pinMaster");
    o.sendsOnOpen = p.flag("mixer.sendsOnOpen");
    o.clipFlash = p.flag("mixer.clipFlash");
    o.truePeak = p.flag("mixer.masterTruePeak");
    o.target = p.flag("mixer.masterTarget");
    o.stereo = p.flag("mixer.masterCorrelation");
    if (const std::string lt = p.get("loud.target").str(); !lt.empty()) o.loudTarget = lt;  // one target for the whole app
    o.cables = p.flag("mixer.cables");
    if (frame::Json k = p.get("window.mixerCables"); k.type == frame::Json::Obj) {
      o.cableHide = (int)k.getNum("hide");
      o.cableSel = k.getNum("sel") > 0;
      o.cableCurved = k.getNum("curved") > 0;
    }
    if (frame::Json k = p.get("window.mixerPics"); k.type == frame::Json::Obj) {
      for (int i : ui::MixerOpts::kPicOrder) o.picCol[i] = ui::picScheme(k.get(std::string("c.") + ui::MixerPanel::picId(i)));
      o.waveStyle = std::clamp((int)k.getNum("wave"), 0, 2);
      o.waveHits = k.getNum("hits") > 0;
      o.waveClip = k.getNum("clip") > 0;
      o.waveCentre = k.getNum("centre") > 0;
      o.stGrid = k.getNum("grid") > 0;
      o.stTrail = k.getNum("trail") > 0;
      o.stPhase = k.getNum("phase") > 0;
    }
    if (frame::Json k = p.get("window.mixerView"); k.type == frame::Json::Obj) {  // Console, Focus or Stage, Focus' picture while the channels show none, and how one looks at the Stage's room
      o.view = ui::MixerOpts::viewOf(k.get("view"));
      if (const int q = ui::MixerPanel::picOf(k.get("picture")); q >= 0 && !o.picture) o.pic = q;
      const auto num = [&](const char* key, float lo, float hi, float& v) { if (const frame::Json n = k.get(key); n.type == frame::Json::Num) v = std::clamp((float)n.n, lo, hi); };
      float cam = (float)o.stCam;
      num("cam", 0, 2, cam);
      o.stCam = (int)cam;
      num("yaw", -7, 7, o.stYaw);
      num("pitch", -2, 2, o.stPitch);
      num("zoom", 0.5f, 4, o.stZoom);
      if (const frame::Json e = k.get("echoes"); e.type == frame::Json::Bool) o.stEcho = e.b;
      if (const frame::Json e = k.get("fold"); e.type == frame::Json::Bool) o.focusFold = e.b;
    }
    o.meters = p.flag("mixer.levelWells");
    o.compact = p.flag("mixer.compact");
    o.stripW = (float)p.number("mixer.stripPx");
    o.masterW = (float)p.number("mixer.masterPx");
    o.fader = ui::offeredFader(std::atoi(p.text("mixer.fader").c_str()));  // (an older design: the Column)
    o.like = ui::mixLikeOf(p.text("mixer.like"));
    o.sendPre = p.text("mixer.sendMode") == "pre";
    const std::string f = p.text("mixer.meterBallistics");
    o.fall = f == "slow" ? 2 : f == "normal" ? 1 : 0;
    o.peakHold = p.flag("mixer.peakHold");
    o.calm = p.flag("mixer.calmMeters");
    levels(o);
  };
  if (auto& p = fFrame->prefs; p.get("window.mixerCalm").type != frame::Json::Bool) {
    // the Mixer of 1.861 (Ilja's picks of 25 Dec 2026) begins once with its own fader, pan and channels, whatever was kept before
    for (const char* id : {"mixer.fader", "mixer.panControl", "mixer.picture", "mixer.stripPx", "mixer.showScale", "mixer.tileLook"}) p.reset(id);
    p.set("window.mixerCalm", frame::Json(true));
  }
  toMixer();
  // task MFL: the floating Mixer opens where it was left (outside "mixer." so the rows' observer ignores it)
  {
    frame::Json pl = p.get("window.mixer");
    if (pl.type == frame::Json::Obj)
      mx->setPlace((float)pl.getNum("x", 10), (float)pl.getNum("y", 86), (float)pl.getNum("w", 0), (float)pl.getNum("h", 420));
  }
  mx->browsePlugins = [this](int t) {
    if (t < 0) fArr->selectMaster();
    else fArr->selectTrack(t);
    browserRoom();
    fDevices->openPluginBrowser(false);
  };
  mx->onPlace = [this](float x, float y, float w, float h) {
    frame::Json o = frame::Json::object();
    o.set("x", frame::Json((double)std::round(x))).set("y", frame::Json((double)std::round(y)));
    o.set("w", frame::Json((double)std::round(w))).set("h", frame::Json((double)std::round(h)));
    fFrame->prefs.set("window.mixer", o);
  };
  auto busy = std::make_shared<bool>(false);
  mx->onOpts = [this, busy, levels](const ui::MixerOpts& o) {
    if (*busy) return;
    *busy = true;
    auto& p = fFrame->prefs;
    p.set("mixer.showFx", frame::Json(o.fx));
    p.set("mixer.showSends", frame::Json(o.sends));
    p.set("mixer.showOut", frame::Json(o.out));
    p.set("mixer.picture", frame::Json(std::to_string(o.picture ? ui::MixerOpts::picLive(o.pic) + 1 : 0)));
    p.set("mixer.stereoPicture", frame::Json(std::string(ui::PicView::scopeId(o.scope))));
    p.set("mixer.fader", frame::Json(std::to_string(o.fader)));
    p.set("mixer.panControl", frame::Json(std::string(ui::MixerOpts::panId(o.panKind))));
    p.set("mixer.levelShows", frame::Json(std::string(ui::MixerOpts::showsId(o.shows))));
    p.set("mixer.levelColour", frame::Json(std::string(ui::MixerOpts::levelColourId(o.levelColour))));
    p.set("mixer.scaleNumbers", frame::Json(std::string(ui::MixerOpts::numbersId(o.numbers))));
    p.set("mixer.panGhost", frame::Json(std::string(ui::MixerOpts::ghostId(o.ghost))));
    p.set("mixer.showPeak", frame::Json(o.peak));
    p.set("mixer.notes", frame::Json(o.notes));
    p.set("mixer.effectSigns", frame::Json(o.signs));
    p.set("mixer.impact", frame::Json(o.impact));
    p.set("mixer.names", frame::Json(std::string(o.nameLow ? "bottom" : "top")));
    p.set("mixer.tileLook", frame::Json(std::string(ui::kTileLookIds[std::clamp(o.tileLook, 0, 4)])));
    p.set("mixer.clashMarks", frame::Json(o.clashMarks));
    p.set("mixer.showPan", frame::Json(o.pan));
    p.set("mixer.showButtons", frame::Json(o.buttons));
    p.set("mixer.showScale", frame::Json(o.scale));
    p.set("mixer.channelNumber", frame::Json(o.number));
    p.set("mixer.showReduction", frame::Json(o.reduction));
    p.set("mixer.peakHold", frame::Json(o.peakHold));
    p.set("mixer.calmMeters", frame::Json(o.calm));
    p.set("mixer.meterBallistics", frame::Json(std::string(o.fall == 2 ? "slow" : o.fall == 1 ? "normal" : "fast")));
    levels(o);
    p.set("mixer.showValue", frame::Json(o.value));
    if (p.get("loud.target").str() != o.loudTarget) p.set("loud.target", frame::Json(o.loudTarget));
    p.set("mixer.cables", frame::Json(o.cables));
    frame::Json k = frame::Json::object();
    k.set("hide", frame::Json(o.cableHide)).set("sel", frame::Json(o.cableSel ? 1 : 0)).set("curved", frame::Json(o.cableCurved ? 1 : 0));
    p.set("window.mixerCables", k);
    frame::Json q = frame::Json::object();
    for (int i : ui::MixerOpts::kPicOrder) q.set(std::string("c.") + ui::MixerPanel::picId(i), frame::Json(std::string(ui::picSchemeId(o.picCol[i]))));
    q.set("wave", frame::Json(o.waveStyle));
    q.set("hits", frame::Json(o.waveHits ? 1 : 0)).set("clip", frame::Json(o.waveClip ? 1 : 0)).set("centre", frame::Json(o.waveCentre ? 1 : 0));
    q.set("grid", frame::Json(o.stGrid ? 1 : 0)).set("trail", frame::Json(o.stTrail ? 1 : 0)).set("phase", frame::Json(o.stPhase ? 1 : 0));
    p.set("window.mixerPics", q);
    p.set("window.mixerView", frame::Json::object().set("view", frame::Json(std::string(ui::MixerOpts::viewId(o.view)))).set("picture", frame::Json(std::string(ui::MixerPanel::picId(o.pic))))
          .set("cam", frame::Json((double)o.stCam)).set("yaw", frame::Json((double)o.stYaw)).set("pitch", frame::Json((double)o.stPitch)).set("zoom", frame::Json((double)o.stZoom)).set("echoes", frame::Json(o.stEcho)).set("fold", frame::Json(o.focusFold)));
    p.set("mixer.levelWells", frame::Json(o.meters));
    p.set("mixer.compact", frame::Json(o.compact));
    p.set("mixer.stripPx", frame::Json((double)o.stripW));
    *busy = false;
  };
  p.observe([this, &p, mx, toMixer, busy](const std::string& id) {
    if (id == "look.theme" && fFrame->prefs.flag("look.recolourTracks") && fFrame->prefs.text("look.trackHues") == "theme" && fArr->song() && [&] { const ui::SavedTheme* s = ui::builtInTheme(p.text(id)); return s && s->group == 1; }()) fFrame->cmds.run("track.lookColors");
    if (id == "loud.target") fArr->loud.setTarget(p.text("loud.target"));  // the loudness window and the Mixer share it
    if (id == "mixer.like") p.set("mixer.fader", frame::Json(std::to_string(ui::kMixLikes[ui::mixLikeOf(p.text(id))].fader)));  // its fader comes along
    if (*busy || (id.rfind("mixer.", 0) != 0 && id != "loud.target")) return;
    toMixer();
    *busy = true;
    mx->optsChanged();
    *busy = false;
    fUi.invalidateAll();
  });

  // ---- Arrange > Zoom and scroll
  auto wheel = [this] {
    auto& p = fFrame->prefs;
    ui::ArrangeScreen::WheelKeys w;
    w.zoom = modsOf(p.text("arrange.zoomKey"));
    w.height = modsOf(p.text("arrange.heightKey"));
    w.side = modsOf(p.text("arrange.sideKey"));
    w.other = modsOf(p.text("arrange.zoomOtherKey"));
    w.otherControl = p.text("arrange.zoomOtherKey") == "control";
    w.speed = p.number("arrange.zoomSpeed") / 100;
    w.invert = p.flag("arrange.zoomInvert");
    w.pinch = p.flag("arrange.pinch");
    w.pinchFlip = p.flag("arrange.pinchFlip");
    w.atPlayhead = p.text("arrange.zoomAround") == "playhead";
    w.picture = p.text("arrange.zoomStyle") != "wide";
    if (const ui::BoxFill fill = ui::boxFillOf(p.text("arrange.boxFill")); fill != ui::boxFill) { ui::boxFill = fill; fUi.invalidateAll(); }
    fArr->wheel = w;
    fArr->songOverview()->byZoom = p.flag("arrange.overview");
    fArr->setGridAfter(p.text("arrange.gridAfter"));
    fArr->setLiveOptions(p.flag("live.zoom"), p.flag("live.lowLatency"));
    fArr->playGoes().on = p.flag("live.playGoes");
    fArr->setLiveDials(p.flag("live.clipDials"));
    fArr->setLiveLook({p.text("live.edge"), p.flag("live.edgeThick"), p.flag("live.bigParts"), p.flag("live.stepBack"), p.flag("live.beat"),
                       p.flag("live.countdown"), p.flag("live.partSigns"), p.flag("live.clips"), p.flag("live.tracks"), p.flag("live.lines"), p.flag("live.dials"), p.flag("live.warn"), p.text("live.light")});
  };
  if (const std::string b = p.text("clips.recordBars"); !b.empty()) fArr->hSlotRec().bars = std::clamp(std::atoi(b.c_str()), 0, 8);
  fArr->hSlotRec().overdub = p.text("clips.overdub") == "on";
  fArr->live()->pads = p.text("live.pads") != "off";
  wheel();
  fArr->onPref = [this](const char* key, const std::string& v) { if (fFrame->prefs.text(key) != v) fFrame->prefs.set(key, frame::Json(v)); };

  // ---- Look > Density, Clips and Arrangement grid (the background is the theme's: AppFrame::applyLook)
  auto look = [this] {
    auto& p = fFrame->prefs;
    ui::songGridLook = {(float)p.number("look.gridBright"), p.flag("look.gridTicks"), p.flag("look.grid4"), ui::songGridLook.fine};
    ui::measureLook = {p.flag("look.caliper"), p.flag("look.gridCross"), p.flag("look.waveScale"), p.flag("look.waveTone")};
    fArr->tonesChanged();
    ui::clipTint = (float)p.number("look.clipAlpha") / 60;
    if (const std::string how = p.text("look.clipFill"); (how == "full") != ui::clipFull || (how == "pure") != ui::clipPure) {
      ui::clipFull = how == "full";
      ui::clipPure = how == "pure";
      fArr->timeline()->dropPictures();  // waves keep their ink
      fUi.invalidateAll();
    }
    if (const int k = p.text("look.noteContrast") == "strong" ? 2 : p.text("look.noteContrast") == "medium" ? 1 : 0; k != ui::noteContrast) {
      ui::noteContrast = k;
      fUi.invalidateAll();
    }
    ui::waveHover = p.flag("look.waveHover");
    dev::sketches = p.flag("look.sketches");
    dev::ModPicture::orbit = p.flag("look.lfoOrbit");
    dev::pickerLook = {p.text("picker.size") == "compact", p.flag("picker.bounce")};
    ui::LoudModel::settle = p.flag("look.loudSettle");
    fArr->shrinkBar(p.flag("look.barShrink"));
    fArr->shelfTab(p.flag("look.barMoreTab"));
    fArr->barIslands(p.flag("look.barIslands"));
    fArr->barWords(p.flag("look.barWords"));
    fArr->mixerLook(p.text("look.mixerButton"));
    {  // Look > Tracks: the colour, its shades, the width and what else a track shows (track_look.h)
      const std::string sh = p.text("look.trackShade");
      const std::string col = p.text("look.trackColour");
      using T = ui::TrackLook;
      T::full = col == "full";
      T::amount = col == "full" || col == "deep" ? T::Off : col == "faint" ? T::Faint : col == "tint" ? T::Tint : col == "pureDark" ? T::PureDark : col == "pure" ? T::Pure : T::PureLight;
      ui::TrackLook::shade = sh == "faint" ? 1 : sh == "soft" ? 2 : sh == "medium" ? 3 : sh == "strong" ? 4 : 0;
      ui::TrackLook::fxOff = p.flag("tracks.fxOff");
      ui::TrackLook::phase = p.flag("tracks.phase");
      ui::TrackLook::devices = p.flag("tracks.devices");
      ui::TrackLook::load = p.flag("tracks.load");
      ui::TrackLook::autoMode = p.flag("tracks.autoMode");
      if (const double w = p.number("tracks.width"); w > 0) fArr->setHeadWidth((float)w);
    }
    fArr->mixerColours(p.text("mixer.buttonColours"));
    fArr->setDensity(p.text("look.density"));
    ui::ReliefCanvas::on = p.flag("look.depth");
  };
  fArr->onHeadWidth = [this](float w) { if (fFrame->prefs.number("tracks.width") != w) fFrame->prefs.set("tracks.width", frame::Json((double)w)); };
  look();
  p.observe([this, look](const std::string& id) {
    if (id != "look.density" && id != "look.depth" && id != "look.trackColour" && id != "look.trackShade" && id.rfind("tracks.", 0) != 0 && id != "look.clipAlpha" && id != "look.clipFill" && id != "look.caliper" && id != "look.waveScale" && id != "look.waveTone" && id != "look.waveHover" && id != "look.noteContrast" && id != "look.sketches" && id != "look.lfoOrbit" && id != "look.loudSettle" && id != "look.barShrink" && id != "look.barMoreTab" && id != "look.barIslands" && id != "look.barWords" && id != "look.mixerButton" && id != "mixer.buttonColours" && id.rfind("look.grid", 0) != 0 && id.rfind("picker.", 0) != 0 && id != "performance.lightest") return;
    look();
    fUi.invalidateAll();
  });

  // ---- Look > Pointer, and System > Pointer look on Fortuan OS (core/pointers.h)
  auto pointers = [this] {
    auto& p = fFrame->prefs;
    auto n = [&](const char* id) { return std::atoi(p.text(id).c_str()); };
    const std::string t = p.text("pointer.tool"), c = p.text("pointer.toolColour"), g = p.text("pointer.guide"), w = p.text("pointer.text");
    PointerLook l;
    l.tool = t == "arrow" ? PointerLook::WithArrow : t == "cross" ? PointerLook::WithCross : t == "off" ? PointerLook::Off : PointerLook::Itself;
    l.toolSize = std::clamp(n("pointer.toolSize"), 100, 300) / 100.f;
    l.toolColour = c == "white" ? 1 : c == "black" ? 2 : c == "pointer" ? 3 : 0;
    l.look = n("sys.look");  // no such rows elsewhere: 0
    l.colour = n("sys.lookColour");
    l.edge = n("sys.lookEdge");
    l.see = n("sys.lookSee");
    toolAids() = {g == "off" ? 0 : g == "both" ? 2 : 1, w == "off" ? 0 : w == "place" ? 1 : 2, p.flag("pointer.arrowAgain")};
    fUi.holdDials = p.flag("pointer.hideOnDials");
    fUi.clickRings = p.flag("pointer.clicks");
    if (setPointerLook(l)) fUi.pointersChanged();
  };
  pointers();
  p.observe([pointers](const std::string& id) { if (id.rfind("pointer.", 0) == 0 || id.rfind("sys.look", 0) == 0) pointers(); });

  // ---- Performance > Quiet to Fast: one step sets the three small rows under More
  p.observe([this](const std::string& id) {
    if (id != "performance.speed") return;
    auto& p = fFrame->prefs;
    const int k = (int)std::lround(p.number(id));
    const char* rate = k <= 0 ? "30" : k == 1 ? "60" : "display";
    p.set("performance.frameLimit", frame::Json(rate));
    p.set("performance.mixerRate", frame::Json(rate));
    p.set("performance.lightest", frame::Json(k <= 0));
  });

  // ---- Look > Theme > Glass windows
  // The parts of the main view joined the list on 26 Dec 2026: who had everything glass before has them too, once.
  static const char* const parts[] = {"glass.tracks", "glass.devices", "glass.bar"};
  auto isPart = [](const std::string& id) { return std::any_of(std::begin(parts), std::end(parts), [&](const char* q) { return id == q; }); };
  p.define("look.glassParts", frame::Json(false));  // that was done, or they were set by hand
  if (!p.flag("look.glassParts")) {
    bool all = true;
    for (const ui::GlassGroup& g : ui::glassGroups())
      for (const ui::GlassWindow& w : g.windows)
        if (const std::string id = std::string("glass.") + w.id; !isPart(id)) all &= p.flag(id);
    if (all) {
      for (const char* id : parts) p.set(id, frame::Json(true));
      p.set("look.glassParts", frame::Json(true));
    }
  }
  for (const ui::GlassGroup& g : ui::glassGroups())
    for (const ui::GlassWindow& w : g.windows) ui::setFullGlass(w.id, p.flag(std::string("glass.") + w.id));
  p.observe([this, isPart](const std::string& id) {
    if (id == "performance.lightest") { fDevices->sideMoved(); fUi.layoutDirty(); }  // no glass in it
    if (id.rfind("glass.", 0) != 0) return;
    ui::setFullGlass(id.substr(6), fFrame->prefs.flag(id));
    if (isPart(id)) fFrame->prefs.set("look.glassParts", frame::Json(true));
    if (id == "glass.browser") fDevices->sideMoved();
    fUi.layoutDirty();
    fUi.invalidateAll();
  });

  // ---- Stop, solo and record, new clips, bit depth, middle C (Ilja, 25 Dec 2026)
  auto habits = [this] {
    auto& p = fFrame->prefs;
    fArr->stopStays = p.text("arrange.stop") == "stay";
    fArr->soloOne = p.flag("arrange.soloOne");
    fArr->armOne = p.flag("arrange.armOne");
    fArr->autoWarp = p.flag("arrange.autoWarp");
    song::Song::edgeFades = p.flag("arrange.edgeFades");
    song::Song::recordBits = std::atoi(p.text("rec.bits").c_str());
    if (const int c = p.text("look.middleC") == "4" ? 4 : kMiddleC; c != middleC()) {
      gMiddleC = c;
      dev::Catalog::renameNotes();
      if (fDevices) fDevices->namesChanged();
      if (fKeys) fKeys->refresh();
      fUi.invalidateAll();
    }
  };
  habits();
  p.observe([habits](const std::string& id) {
    for (const char* k : {"arrange.stop", "arrange.soloOne", "arrange.armOne", "arrange.autoWarp", "arrange.edgeFades", "rec.bits", "look.middleC"}) if (id == k) { habits(); return; }
  });

  // ---- shortcuts while the keyboard piano plays (Ilja, 26 Dec 2026): none, unless the user lets some through
  auto pianoKeys = [this] {
    if (!fKeys) return;
    fKeys->shiftKeys = fFrame->prefs.flag("keyboard.shiftKeys");
    fKeys->keepKeys = fFrame->prefs.text("keyboard.keepKeys");
  };
  pianoKeys();
  p.observe([this, pianoKeys](const std::string& id) { if (id == "keyboard.shiftKeys" || id == "keyboard.keepKeys") pianoKeys(); else if (id == "keys.layout" && fKeys) fKeys->keyboardChanged(); });

  // ---- rows of what only menus and windows had before (25 Dec 2026): the commands and those windows write the same settings
  p.observe([this](const std::string& id) {
    auto& p = fFrame->prefs;
    if (id == "arrange.sections") fArr->setSectionRow(p.flag(id));
    else if (id == "arrange.tempoLane") fArr->setTempoLane(p.flag(id));
    else if (id == "arrange.autozoom") fArr->setAutoZoom(p.flag(id));
    else if (id == "automation.mode") fArr->setAutoMode(ui::ArrangeScreen::autoModeFrom(p.text(id)));
    else if (id == "automation.glide") fArr->autoGlideMs = std::clamp(std::atof(p.text(id).c_str()), 0.0, 5000.0);
    else if (id == "automation.simplify") fArr->autoSimplify = p.flag(id);
    else if (id == "browser.listen") { if (dev::BrowserDrawer* b = fDevices->browser(); b->listen() != p.flag(id)) b->setListen(p.flag(id)); }
    else if (id == "capture.sound") {
      const std::string s = p.text(id);
      const auto to = s == "in" ? midiwin::SoundBuffer::Input : s == "off" ? midiwin::SoundBuffer::Off : midiwin::SoundBuffer::Mix;
      if (auto& b = midiwin::hub().sound; b.source() != to) {
        b.listen(to);
        if (s == "in" && b.source() != to) p.set(id, frame::Json(b.source() == midiwin::SoundBuffer::Off ? "off" : "mix"));  // the microphone is not allowed (yet)
      }
    } else if (id == "rec.punch" || id == "rec.fixed" || id == "rec.fixedBars") {
      fArr->timeline()->invalidate();
      fArr->frameStateChanged();
    } else return;
    fArr->invalidate();
  });

  // ---- the outputs and inputs of this computer, as drop-downs
  fSound = std::make_unique<SoundPage>(*fArr, *fFrame, fUi, [this](bool say) { openAudioDevice(say); });
  fSound->movedDirect();
  {  // the speaker button on the Mixer's tab
    ui::MixerPanel* m = fArr->mixer();
    m->output = [this] { const SoundPage::Volume v = fSound->volume(); return ui::MixerPanel::OutputInfo{v.name, (float)v.v, v.own, v.bluetooth, (float)fSound->listenLevel()}; };
    m->goListen = [this] { fSound->toListenLevel(); };
    m->keepListen = [this] { fSound->keepListenLevel(true); };
    m->dropListen = [this] { fSound->keepListenLevel(false); };
    m->setOutput = [this](float v) { fSound->setVolume(v); };
    m->askOutput = [this] { fSound->findDevices(false); };
    fSound->onVolume = [this, m] { m->outputChanged(); if (fRoom) fRoom->send(); if (fHead) fHead->send(); if (fCards) fCards->apply(); if (fSpeakers) fSpeakers->apply(); };  // a room's correction is for one output
  }
  fRoom = std::make_unique<RoomFix>(*this);
  fHead = std::make_unique<HeadFix>(*this);
  rest::installFilterTest(*this);
  fCards = std::make_unique<SoundCards>(*this);
  fSpeakers = std::make_unique<SpeakerSet>(*this);
  fEar = std::make_unique<ShowEar>(*this);
  fSound->onCards = [this](const frame::Json& j) { if (j.get("ev") == "showwatch") fEar->event(j); else if (j.get("ev") != "cardline") fSpeakers->event(j); else fCards->event(j); };
  fSound->onRoom = [this](const frame::Json& j) {
    if (headIf() && headIf()->measuring()) headIf()->event(j);
    else fRoom->event(j);
  };
  fSound->keysAllowed = [this] { return fHost.volumeKeysAllowed(); };
  fSound->askKeys = [this] { fHost.askVolumeKeys(); };
  fSound->onKeys = [this, was = false]() mutable {
    if (fSound->keysWanted() != was) fHost.volumeKeys(was = !was);
  };
  fFreeze = fUi.root()->add<rest::AutoFreeze>(*this);
  fDetail = fUi.root()->add<rest::DetailRun>(*this);
  fDevices->detailTurned = [this](const std::string& id) { fDetail->turned(id); };
  fStandby = fUi.root()->add<rest::Standby>(*this);
  fSealer = fUi.root()->add<rest::Sealer>(*this);
  fForesight = fUi.root()->add<rest::Foresight>(*this);
  fSoundHistory = fUi.root()->add<rest::SoundHistory>(*this);
  auto apart = [this] {  // the plug-ins in processes of their own; on Fortuan OS the recordings stand by for them
    const bool on = plug::apartHere() && fFrame->prefs.flag("plugins.apart");
    fArr->engine().setPluginsApart(on);
    const bool all = on && std::getenv("FORTUAN_SYSTEM") && fFrame->prefs.flag("plugins.standby");
    if (all == song::Song::standbyAll) return;
    song::Song::standbyAll = all;
    if (song::Song* s = fArr->song(); s && all) { s->readStandby(); fArr->sendAgain(); }
  };
  apart();
  fArr->onSettle = [this] { fFreeze->look(); fDetail->look(); fStandby->look(); fSealer->look(); fForesight->look(); if (fSinger) fSinger->look(); energyCopy(); togetherSettled(); if (!fLiveTakes.empty() && !fArr->playing()) writeLiveTakes(); };
  openAudioDevice(false);
  sendListen();
  applyRates();
  fUi.tipsOn = p.flag("general.tooltips");
  fArr->hintLine()->on = p.flag("general.hints");
  fComfort->apply();
  ui::Dial::turnNumber = p.flag("look.dragChange");
  fFrame->timeMachine.setKeep((int)p.number("project.timeMachineKeep"));
  auto undoFile = [&p] {
    song::Song::undoInFile = p.flag("project.undoInFile");
    song::Song::undoKeep = std::max(1, std::atoi(p.text("project.undoKeep").c_str()));
  };
  undoFile();
  // the input of tracks without a choice of their own, and the setup that follows the armed tracks
  auto inputs = [this] {
    auto& p = fFrame->prefs;
    fFiles2->inputDefault = p.text("audio.inputChannels");
    fFiles2->monitorDefault = p.flag("audio.hearInput") ? "auto" : "";
  };
  auto arming = [this] {
    const song::Song* s = fArr->song();
    const std::string when = fFrame->prefs.text("audio.armSetup");
    if (!s || fFiles2->recording()) return;
    bool any = false;
    for (int i = 0; when != "off" && i < (int)s->tracks.size(); ++i)
      any |= fArr->armed(s->tracks[(size_t)i].id) && (when == "any" || fFiles2->onAudioTrack(i));
    fSound->armed(any);
  };
  inputs();
  fSound->taking = [this] { return fFiles2->taking(); };
  fSound->inputInUse = [this] { return fFiles2->recording() || fFiles2->monitorLine().size() > 0; };
  fArr->onArmed = [arming, then = fArr->onArmed] { arming(); if (then) then(); };  // first the device, then its input opens
  song::fixedSeed = p.flag("export.seedOn");
  auto headroom = [this] {
    auto& p = fFrame->prefs;
    song::setHeadroomDb(p.flag("audio.bitPerfect") ? 0 : std::atof(p.text("audio.headroom").c_str()));
  };
  headroom();
  fArr->engine().reducedLatency(p.flag("audio.lowMonitor"));
  const auto even = [this] { fArr->engine().send(std::string("{\"cmd\":\"played\",\"even\":") + (fFrame->prefs.flag("audio.evenKeys") ? "true}" : "false}"), [](const std::string&) {}); };
  if (p.flag("audio.evenKeys")) even();
  fArr->engine().guardOn(p.flag("audio.guard"));
  fArr->engine().skipSlow(std::atof(p.text("audio.skipSlow").c_str()));
  p.observe([this, wheel, undoFile, inputs, arming, headroom, apart, even](const std::string& id) {
    auto& p = fFrame->prefs;
    if (id == "plugins.apart" || id == "plugins.standby") { apart(); if (id == "plugins.standby") fStandby->changed(); }
    if (id == "project.seal") fSealer->look();
    if (id == "performance.foresight") fForesight->look();
    fSound->changed(id);
    if (id == "head.on" || id == "head.cross" || id == "audio.bitPerfect") {
      fHead->send();
      if (fHead->onChanged) fHead->onChanged();  // its window, when the change came from Settings
      if (id != "audio.bitPerfect" && p.flag(id) && !fHead->set()) openHeadWindow(*this);  // no headphones chosen yet
    }
    if (id == "room.on") {
      fRoom->send();
      if (p.flag(id) && !fRoom->applied()) openRoomWindow(*this);  // nothing measured yet
    }
    if (id == "audio.evenKeys") even();
    if (id == "audio.lowMonitor") fArr->engine().reducedLatency(p.flag(id));
    if (id == "audio.guard") fArr->engine().guardOn(p.flag(id));
    if (id == "audio.skipSlow") fArr->engine().skipSlow(std::atof(p.text(id).c_str()));
    if (id == "export.seedOn") song::fixedSeed = p.flag(id);
    if (fSound->applying() && id.rfind("audio.", 0) == 0) return;  // it opens the output itself, once
    if (id == "audio.output" || id == "audio.sampleRate" || id == "audio.buffer" || id == "audio.direct" || id == "audio.directHow") openAudioDevice(!fSound->switching());
    else if (id == "audio.upsample" || (id == "audio.upsampleFilter" && p.text("audio.upsample") != "off")) { openAudioDevice(false); fSound->sayUpsampling(); }
    else if (id == "audio.swapLR" || id == "audio.monoCheck" || id == "audio.limiter" ||
             id == "audio.ceiling" || id == "audio.balance" || id == "audio.dcBlock") sendListen();
    else if (id == "audio.headroom" || id == "audio.bitPerfect") {
      headroom();
      if (id == "audio.bitPerfect") sendListen();
      if (auto* S = fArr->song()) {
        auto* m = fArr->mixer();
        m->live("@master", "gain", song::masterGainAt(S->masterDb <= -60 ? -60 : S->masterDb + (m->guardOn() ? m->guardDb() : 0)));
      }
    }
    else if (id.rfind("performance.", 0) == 0 || id == "look.reduceMotion" || id == "look.systemMotion" || id == "look.hdr" || id == "mixer.calmMeters") { applyRates(); fUi.invalidateAll(); if (id == "performance.freeze") fFreeze->changed(); }
    else if (id == "audio.input") { fFiles2->syncMonitor(true); fFiles2->syncEarly(); }
    else if (id == "rec.early") fFiles2->syncEarly();
    else if (id == "audio.inputChannels" || id == "audio.hearInput") {
      inputs();
      fFiles2->syncMonitor();
      fFiles2->syncEarly();
      if (id == "audio.hearInput" && p.flag(id) && fArr->engine().microphone(true) < 0)
        fUi.notify("You can't hear the input: this computer does not let Fortuan use the microphone", 3);
      else if (id == "audio.hearInput")
        fUi.notify(p.flag(id) ? "Armed audio tracks play their input now. With speakers near the microphone it can howl: use headphones" : "Armed audio tracks no longer play their input", 0);
    } else if (id == "audio.armSetup") arming();
    else if (id.rfind("arrange.", 0) == 0 || (id.rfind("live.", 0) == 0 && id != "live.pads" && id != "live.black" && id != "live.light" && id != "live.ground")) wheel();
    else if (id == "general.tooltips") fUi.tipsOn = p.flag(id);
    else if (id == "developer.useLog") feedback::useSwitched(*this);
    else if (id.rfind("comfort.", 0) == 0) fComfort->apply(id);
    else if (id == "general.hints") { fArr->hintLine()->on = p.flag(id); fArr->hintLine()->setHint("", 0); }
    else if (id == "look.dragChange") ui::Dial::turnNumber = p.flag(id);
    else if (id == "project.timeMachineKeep") fFrame->timeMachine.setKeep((int)p.number(id));
    else if (id == "project.undoInFile" || id == "project.undoKeep") undoFile();
  });

  // ---- commands of the logo's, Record's and the bars' menus (arrange/bar_menus.cpp)
  auto C = [this](const char* id, const char* title, const char* group, const char* kw, std::function<void()> run) {
    frame::CommandDef d;
    d.id = id; d.title = title; d.group = group; d.keywords = kw; d.run = std::move(run);
    fFrame->cmds.add(std::move(d));
  };
  // the Fortuan button's menu and Settings > Audio do the same (core/sound_page.cpp)
  C("transport.panic", "Stop all sound (panic)", "Transport", "silence hush notes hang", [this] { fFrame->cmds.run("audio.panic"); });
  C("audio.restart", "Restart audio engine", "Transport", "sound card reopen", [this] { fFrame->cmds.run("audio.restartEngine"); });
  auto page = [this](const char* tab) {
    frame::openSettings(fUi, fFrame->prefs, [this](const std::string& id) { fFrame->cmds.run(id); }, tab);
  };
  C("settings.export", "Export settings…", "File", "format stems loudness", [page] { page("export"); });
  C("settings.performance", "Performance settings…", "File", "frame limit meters speed cpu", [page] { page("performance"); });
  C("transport.goToBar", "Go to bar…", "Transport", "locate position jump playhead bar beat", [this] { fArr->askBar(); });
  C("help.tutorial", "Point at things", "Help", "tutorial mode explain what does this button do help pointing", [this] { fArr->toggleTutorial(); });
  if (auto* d = const_cast<frame::CommandDef*>(fFrame->cmds.find("help.tutorial"))) d->checked = [this] { return fArr->tutorial() != nullptr; };
  C("settings.audio", "Interface and DAC…", "File", "audio settings sound card output buffer", [page] { page("audio"); });
  C("rec.computerSong", "Song plays while recording computer audio", "Transport", "record computer audio song", [this] {
    auto& p = fFrame->prefs;
    p.set("rec.computer.song", frame::Json(!p.flag("rec.computer.song")));
  });
  if (auto* d = const_cast<frame::CommandDef*>(fFrame->cmds.find("rec.computerSong"))) d->checked = [this] { return fFrame->prefs.flag("rec.computer.song"); };
  fArr->setFlash(p.text("transport.flash"));
  // The logo moved to the right end of the top row (Ilja, 30 Dec 2026). An order kept from before would hold it at its old
  // place, so once it is put last in that order; the rest of the order stays.
  if (!p.flag("window.logoRight")) {  // no setting of its own: "What is changed" does not list it
    std::string kept = "," + p.get("ui.order.top").str() + ",";
    if (const size_t at = kept.find(",transport.logo,"); at != std::string::npos) {
      kept.erase(at, std::string(",transport.logo").size());
      p.set("ui.order.top", frame::Json(kept.substr(1) + "transport.logo"));
    }
    p.set("window.logoRight", frame::Json(true));
  }
  fArr->controlsPage();
  fArr->applyControls();
  fArr->loadTools();
  frame::mouseToolsOf() = fArr;
  frame::mouseKeysOf() = &fFrame->cmds;
  p.observe([this](const std::string& id) {
    if (id.rfind("ui.hide.", 0) == 0 || id.rfind("ui.name.", 0) == 0 || id.rfind("ui.order.", 0) == 0 || id.rfind("ui.space.", 0) == 0 || id.rfind("ui.picture.", 0) == 0 || id == "ui.extras") fArr->applyControls();
    if (id == "arrange.mouseTools") fArr->setMoreTools(ui::readMouseTools(fFrame->prefs.text(id)));
    // these are set where they are used; a reset, a backup or the setup changes them from here
    if (id == "arrange.toolRight" || id == "arrange.dragMode") fArr->toolsFrom(fFrame->prefs.text("arrange.toolRight"), fFrame->prefs.text("arrange.dragMode"));
    if (id == "arrange.toolWay") fArr->setToolRight(fArr->toolRight);  // Logic Style has no button for it
    if (id == "arrange.hdr.layout") fArr->hdrFrom(fFrame->prefs.get(id));
    if (id == "browser.place" || id == "browser.float") fDevices->browserFrom(fFrame->prefs.text("browser.place"), fFrame->prefs.text("browser.float"));
    if (id == "notes.place") fArr->pianoRoll()->opensIn(fFrame->prefs.text(id));
    // the Tutorial button's switch on the General page and "Hide" in the button's own menu are one setting
    auto& p = fFrame->prefs;
    if (id == "general.tourButton" && p.flag(id) == (p.text("ui.hide.top.help") == "1")) fArr->hideControl("top.help", !p.flag(id));
    else if (id == "ui.hide.top.help" && p.flag("general.tourButton") == (p.text(id) == "1")) p.set("general.tourButton", frame::Json(p.text(id) != "1"));
    // and so are View > MIDI In / Out Display and "Hide" in the lights' own menu
    if (id == "view.midiio" && p.flag(id) == (p.text("ui.hide.transport.midi") == "1")) fArr->hideControl("transport.midi", !p.flag(id));
    else if (id == "ui.hide.transport.midi" && p.flag("view.midiio") == (p.text(id) == "1")) p.set("view.midiio", frame::Json(p.text(id) != "1"));
    // and so are the Energy saver's Sign in top bar and "Hide" in the leaf's own menu
    if (id == "energy.sign" && p.flag(id) == (p.text("ui.hide.top.energy") == "1")) fArr->hideControl("top.energy", !p.flag(id));
    else if (id == "ui.hide.top.energy" && p.flag("energy.sign") == (p.text(id) == "1")) p.set("energy.sign", frame::Json(p.text(id) != "1"));
    if (id == "midi.sync.out") midiLightsPlace();
    if (id.rfind("link.", 0) == 0) rest::linkApply(*this);
  });
  fCtl->hub().onMidi = [this](bool out) { if (!out) fEnergy.touched(); fArr->midiLight(out); };
  fCtl->hub().appPaint[&fCtl] = [this] { midiLightsPlace(); };
  fArr->midiClockSent = [] { return rest::syncSent(); };
  midiLightsPlace();
  wireEnergy();

  // ---- Project: backups at each save, snapshots, autosave
  // (the hooks belong to every Song: they are cleared with the app)
  frame::settingNotes()["project.save"] = [this]() -> std::string {
    const song::Song* s = fArr->song();
    if (!s) return "No song is open";
    return "“" + s->name + "”  ·  " + (s->path.empty() ? "not saved to a file yet" : s->path) + (s->dirty() ? "  ·  unsaved changes" : "  ·  saved");
  };
  song::Song::atSave = [this](song::Song& s) {
    if (&s != fArr->song() || dev::earthSavedSong(s.value()).sameNode(s.value())) return;
    s.layIn(dev::earthSavedSong);   // under the history: Undo takes back one's own work, not the time
    fArr->edited(true);
  };
  song::Song::beforeSave = [this](const std::string& path) {
    copies::follow(*this);
    versionsOutOfFile();
    backup(path, (int)fFrame->prefs.number("project.backups"), fFrame->prefs.flag("project.backupsInApp") ? backupFolder(path) : "");
  };
  song::Song::afterSave = [this](const song::Song& s) {
    if (&s == fArr->song()) magnetProject(&s, true);
    if (fSealer) fSealer->look();
    dropKept(s);  // the song's own file is newer now
    copyBackup(s.path);
    rest::listenKeep(*this, s.path);
    if (fCloud) fCloud->saved(s.path);
    togetherSaved(s);
    if (fFrame->prefs.flag("project.pngNext"))
      for (auto& [n, png] : files::songPreviews(s, fHost.fontMgr()))
        if (n == "preview/wide.png") frame::writeFileAtomic(str(u8(s.path).replace_extension(".png")), png);
    if (!fArr->song() || &s != fArr->song() || !fFrame->prefs.flag("project.timeMachine")) return;
    if (!fVersionsOf.empty() && fVersionsOf != s.path && !fHadFile) fFrame->timeMachine.moveSong(fVersionsOf, s.path);  // its first file
    if (!fVersionsOf.empty() && fVersionsOf != s.path && fHadFile) fArr->song()->versionsRead = false;  // Save As: the new file's own list
    keepVersion("save", "");
  };
  wireVersions();
  wireKeep();
}

}  // namespace fn
