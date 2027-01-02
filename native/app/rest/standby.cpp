// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the recordings of tracks with plug-ins, see standby.h.
#include "rest/standby.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include "arrange/arrange.h"
#include "cmds/track_menu.h"
#include "copies/copies.h"
#include "core/app_core.h"
#include "files/audio.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"
#include "scene.h"

namespace fn::rest {
using song::Song;

namespace {
constexpr double kRate = 48000;
// what the song's file does not hold yet, but for these recordings: the same number = no edit since
uint64_t markOf(const Song& s) { return s.keepMark(); }
std::string nameOf(const Song& s) { return s.path + "|" + s.name; }
}  // namespace

Standby::Standby(AppCore& app) : fApp(app) { setHidden(true); }

bool Standby::on() const { return fApp.frame().prefs.flag("plugins.standby"); }

void Standby::look() {
  copies::follow(fApp);
  const Song* s = songOf(fApp);
  if (!s) return;
  if (nameOf(*s) == fSeen) {  // tell() has seen it: a plug-in that came back takes over
    if (const std::string t = copies::stepIn(fApp, false); !t.empty()) fApp.ui().notify(t, 1);
  }
  const bool fresh = nameOf(*s) != fSeen;  // tell() has not looked at it
  bool any = false;
  for (int i = 0; !any && i < (int)s->tracks.size(); ++i) any = !s->standbyPlugs(i).empty() || s->standbyHas(s->tracks[(size_t)i].id);
  const bool had = std::exchange(fAny, any);  // the last such track is gone: once more, its recording goes too
  if (!any && !had && !fresh) return;         // nothing to do, so nothing wakes the window
  fPending = any || had;
  fQuietAt = now() + quietSec;
  if (!fRunning) clock(fresh ? 0.5 : quietSec);
}

void Standby::changed() {
  fNo.clear();
  if (on()) look();
}

void Standby::plugsChanged() {
  Song* s = songOf(fApp);
  if (!s) return;
  if (const std::string t = copies::stepIn(fApp, false); !t.empty()) fApp.ui().notify(t, 1);
  std::string miss;
  for (auto& n : s->missingPlugs()) miss += n + "\n";
  if (miss == fMissing && !fSeen.empty()) return;
  s->readStandby();
  fApp.arrangement()->sendAgain();
  fSeen.clear();
  look();
}

// once for every song that is opened
void Standby::tell() {
  Song* s = songOf(fApp);
  if (!s) return;
  const std::string who = nameOf(*s);
  if (who == fSeen) return;
  fSeen = who;
  fNo.clear();
  const std::string step = copies::stepIn(fApp, true);
  if (!step.empty()) fApp.ui().notify(step, 1);
  const auto miss = s->missingPlugs();
  fMissing.clear();
  for (auto& n : miss) fMissing += n + "\n";
  if (miss.empty()) return;
  int silent = 0, held = 0;
  for (int i = 0; i < (int)s->tracks.size(); ++i)
    if (s->plugsMissing(i)) ++(s->standbyHas(s->tracks[(size_t)i].id) ? held : silent);
  std::string t = "Not on this computer: " + miss[0];
  if (miss.size() > 1) t += miss.size() == 2 ? " and " + miss[1] : ", " + miss[1] + " and " + std::to_string(miss.size() - 2) + " more";
  t += silent && held ? ". Some tracks play from their recordings, others miss it" : held ? held == 1 ? ". Its track plays from its recording" : ". Their tracks play from their recordings" : "";
  fApp.ui().notify(t, silent ? 2 : 1);
}

void Standby::wake(double t) {
  ui::ArrangeScreen* A = fApp.arrangement();
  if (!A) return;
  tell();
  if (fRunning || !fPending || !on() || A->playing() || A->recording()) return;  // Stop calls look()
  if (t < fQuietAt) return clock(fQuietAt - t);
  if (A->engine().loading() || pendingBounces()) return clock(1);
  if (const Song* s = songOf(fApp); s && !s->bare.expired()) return clock(5);  // a rehearsal: the plug-ins are not loaded
  if (step()) return;
  fPending = false;
  Song* s = songOf(fApp);
  if (s) s->tidyStandby();
  if (s && fSave && !s->dirty() && markOf(*s) == fClean && s->path.size() > 4 && s->path.compare(s->path.size() - 4, 4, ".421") == 0) {
    const auto before = std::move(Song::beforeSave);
    const auto after = std::move(Song::afterSave);  // the same song: no backup, no version
    Song::beforeSave = nullptr;
    Song::afterSave = nullptr;
    std::string err;
    s->save("", err);
    Song::beforeSave = before;
    Song::afterSave = after;
  }
  fSave = false;
}

bool Standby::step() {
  Song* s = songOf(fApp);
  if (!s) return false;
  ui::ArrangeScreen* A = fApp.arrangement();
  for (int ti = 0; ti < (int)s->tracks.size(); ++ti) {
    const std::string id = s->tracks[(size_t)ti].id;
    if (s->standbyPlugs(ti).empty() || s->plugsMissing(ti)) continue;
    const double end = s->trackEnd(ti);
    if (end <= 0) continue;
    song::Engine::BounceJob j;
    j.rate = kRate;
    j.scene = s->trackRenderScene(ti, Song::Render::Post, false, kRate);
    if (j.scene.empty()) continue;
    j.autoList = cmds::recordingAuto(*s, ti, true);
    j.to = end;
    j.tail = s->trackTail(ti, Song::Render::Post);
    j.background = true;
    const std::string sig = Song::standbySig(j.scene, j.autoList, end);
    if (s->standbyHas(id, sig) || fNo.count(sig)) continue;
    int fx = 0;
    std::string last;
    {  // the effects it holds, as the engine counts them
      fm::Value sc;
      std::string e;
      if (!fm::json::read(j.scene, sc, e)) continue;
      const fm::Value N = sc.get("nodes");
      for (size_t i = 0; i < N.size(); ++i)
        if (N.at(i).get("id").str() == id) {
          const fm::Value F = N.at(i).get("fx");
          for (size_t k = 0; k < F.size(); ++k)
            if (!fm::scene::truthy(F.at(k).get("front"))) { fx = (int)k + 1; last = std::string(F.at(k).get("id").str()); }
        }
    }
    static int n = 0;
    j.out = renderDir() + "/standby-" + std::to_string(++n) + ".wav";
    fRunning = true;
    bouncePending(fApp, 1);
    AppCore* ap = &fApp;
    A->engine().bounce(j, renderDir(), [this, ap, alive = fAlive, out = j.out, id, sig, fx, last](bool ok, std::string res) {
      bouncePending(*ap, -1);
      if (!*alive) return;
      if (!ok) {
        fRunning = false;
        std::error_code ec;
        std::filesystem::remove(out, ec);
        if (res.find("cancelled") == std::string::npos && res.find("playing") == std::string::npos && res.find("busy") == std::string::npos) fNo.insert(sig);
        fPending = true;
        return clock(quietSec);
      }
      background(*ap, [this, alive, out, id, sig, fx, last]() -> std::function<void()> {
        auto t = std::make_shared<Song::Standby>();
        t->sig = sig;
        t->fx = fx;
        t->last = last;
        files::Pcm p;
        std::string e;
        if (files::readAudio(out, p, e) && p.frames()) {
          float peak = 0;
          for (auto* c : {&p.L, &p.R}) for (float v : *c) peak = std::max(peak, std::fabs(v));
          if (peak > 0 && std::isfinite(peak)) {  // 16 bits are enough for a stand-in when it fills them, and take half the room
            const float k = 0.98f / peak;
            for (auto* c : {&p.L, &p.R}) for (float& v : *c) v *= k;
            t->gain = 1 / k;
            t->sr = p.sr;
            t->flac = files::encodeFlac(p, 16);
          }
        }
        std::error_code ec;
        std::filesystem::remove(out, ec);
        return [this, alive, t, id] {
          if (!*alive) return;
          fRunning = false;
          fPending = true;
          Song* now = songOf(fApp);
          if (t->flac.empty()) fNo.insert(t->sig);
          else if (now && now->trackIndex(id) >= 0) {
            now->putStandby(id, *t);
            if (!now->dirty()) { fSave = true; fClean = markOf(*now); }  // saved before: the file gets it, too, once all are made
            ++fMade;
            if (Song::standbyAll) fApp.arrangement()->sendAgain();
          }
          clock(0.1);
        };
      });
    });
    return true;
  }
  return false;
}

}  // namespace fn::rest
