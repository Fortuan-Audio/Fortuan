// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Stand still (docs/native-ui/stand-still.md): a film that is paused still shows a picture; here the chord under the playhead goes
// on sounding. The engine renders the moment offline as Scrub does, dsp/al_hold.h makes a loop of it, and every edit, Mute or
// move of the playhead makes a new one that takes over in 40 ms. Play, Stop or the command again ends it.
#include <algorithm>
#include <filesystem>

#include "arrange/arrange.h"
#include "arrange/quick.h"
#include "dsp/al_hold.h"
#include "files/audio.h"

namespace fn::ui {

namespace {
constexpr double kAround = 0.36;   // seconds after the moment that are rendered too
constexpr double kLead = 0.8;      // before it, at least: what was played just before still rings
constexpr double kOldest = 8;      // a note that began longer ago is caught where it is
}  // namespace

void ArrangeScreen::standStill(bool on) {
  StandStill& s = *fStill;
  if (!on) {
    if (!s.on) return;
    const bool busy = s.busy;
    s = StandStill();   // the answer that is under way finds nobody
    fEngine->holdStop();
    if (busy) fEngine->cancelBounce();
    frameStateChanged();
    return;
  }
  if (s.on || !fSong) return;
  auto no = [&](const char* why) { if (window()) window()->notify(why, 0); };
  if (recordingAudio || fRec.active) return no("Stand Still waits until recording is done");
  if (fLaunch.only() || fSong->liveOn) return no("Stand Still works in the arrangement");
  const double at = fBeat;
  if (playing()) { stop(); locate(at); }
  s.on = true;
  frameStateChanged();
  stillMake(now());
  wake();
}

void ArrangeScreen::stillMake(double t) {
  StandStill& s = *fStill;
  if (!s.on || s.busy || !fSong || mapRendering) return;
  s.beat = fBeat;
  s.of = fSong->store().root();
  s.again = 0;
  if (!s.asked) s.asked = t;
  const song::TempoMap& T = fSong->tempo;
  const double at = T.secOf(s.beat);
  // a render starts with silence: it begins where the oldest note that still sounds was struck
  double from = at - kLead;
  for (auto& tr : fSong->tracks)
    for (auto& c : tr.clips) {
      if (c.start > s.beat || c.start + c.len <= s.beat) continue;
      for (auto& n : c.notes)
        if (c.start + n.s <= s.beat && c.start + n.s + n.l > s.beat) from = std::min(from, T.secOf(std::max(c.start, c.start + (double)n.s)) - 0.01);
    }
  from = std::max({0.0, at - kOldest, from});
  std::error_code ec;
  std::filesystem::create_directories(fWorkDir, ec);
  static int n = 0;
  song::Engine::BounceJob j;
  j.scene = fSong->sceneJson(48000, fSong->audioDir());
  j.out = fWorkDir + "/still-" + std::to_string(++n) + ".wav";
  j.from = T.beatOf(from);
  j.to = T.beatOf(at + kAround);
  j.rate = 48000;
  j.background = j.soon = true;
  s.busy = true;
  s.job = std::make_shared<int>(n);
  fEngine->bounce(j, fWorkDir, [this, w = std::weak_ptr<int>(s.job), out = j.out, lead = at - from](bool ok, std::string) {
    if (w.expired() || !ok) {
      std::error_code e;
      std::filesystem::remove(out, e);
      if (w.expired()) return;
      fStill->busy = false;   // a key was played, or something else renders: a moment later it works
      fStill->again = now() + 0.05;
      wake();
      return;
    }
    auto work = [this, w, out, lead]() -> std::function<void()> {
      files::Pcm p;
      std::string err;
      const bool read = files::readAudio(out, p, err) && p.frames() > 0;
      std::error_code e;
      std::filesystem::remove(out, e);
      auto h = std::make_shared<al::dsp::HeldSound>();
      if (read) {
        const auto& R = p.R.size() == p.L.size() ? p.R : p.L;
        *h = al::dsp::holdSound(p.L.data(), R.data(), p.L.size(), p.sr, (size_t)(lead * p.sr));
      }
      return [this, w, h, sr = p.sr] {
        if (w.expired()) return;
        StandStill& s = *fStill;
        s.busy = false;
        s.took = now() - s.asked;
        s.asked = 0;
        if (!h->L.empty()) fEngine->holdSound(std::move(h->L), std::move(h->R), sr);
        else {
          fEngine->holdStop();
          if (!s.told && window()) window()->notify("Nothing sounds here. Move playhead to a chord.", 0);
        }
        s.told = true;
        wake();
      };
    };
    if (offThread) offThread(std::move(work));
    else if (auto then = work()) then();
  });
}

// true = something still waits for the engine
bool ArrangeScreen::stillTick(double t) {
  StandStill& s = *fStill;
  if (!s.on) return false;
  if (!s.busy && fSong && (s.again > 0 ? t >= s.again : s.beat != fBeat || !s.of.sameNode(fSong->store().root()))) stillMake(t);
  return s.busy || s.again > 0;
}

}  // namespace fn::ui
