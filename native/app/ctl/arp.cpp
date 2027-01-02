// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 12): the live arpeggiator (see arp.h).
#include "ctl/arp.h"

#include <algorithm>
#include <cmath>

#include "ctl/model.h"

namespace fn::ctl {

const char* Arp::styleName(int s) {
  static const char* n[] = {"Up", "Down", "UpDown", "Random", "Played", "Chord"};
  return s >= 0 && s < kStyles ? n[s] : "Up";
}
const char* Arp::modeName(int m) {
  static const char* n[] = {"Arp", "Arp+Strum", "Strum"};
  return n[std::clamp(m, 0, 2)];
}
const char* Arp::rateName(int r) {
  static const char* n[] = {"1/4", "1/4t", "1/8", "1/8t", "1/16", "1/16t", "1/32", "1/32t"};
  return n[std::clamp(r, 0, 7)];
}
double Arp::rateBeats(int r) {
  static const double b[] = {1, 2.0 / 3, 0.5, 1.0 / 3, 0.25, 1.0 / 6, 0.125, 1.0 / 12};
  return b[std::clamp(r, 0, 7)];
}

void Arp::setOn(bool o, double now) {
  if (o == on) return;
  on = o;
  if (!on) {
    allOff();
    fHeld.clear();
    fLatched = false;
  } else {
    fStep = -1;
    fT0 = now;
    fB0 = 0;
  }
}

void Arp::press(int track, int pitch, float vel, double now) {
  if (fLatched && fPressed == 0) {  // hold: a new chord replaces the kept one
    fHeld.clear();
    fLatched = false;
  }
  fPressed++;
  if (fHeld.empty() && !fM.playing()) {  // free clock starts at the first key, so the first note is instant
    fT0 = now;
    fB0 = 0;
    fStep = -1;
  }
  for (auto& h : fHeld)
    if (h.pitch == pitch && h.track == track) { h.pads++; return; }
  if (fHeld.empty()) fStrums = 0;
  fHeld.push_back({track, pitch, vel, 1});
  if (fNextAt < 0) fNextAt = now;  // the first step is due now
}

void Arp::release(int track, int pitch) {
  fPressed = std::max(0, fPressed - 1);
  for (auto& h : fHeld)
    if (h.pitch == pitch && h.track == track && h.pads > 0) h.pads--;
  if (set.hold) {
    if (fPressed == 0) fLatched = true;
    return;
  }
  fHeld.erase(std::remove_if(fHeld.begin(), fHeld.end(), [](const Held& h) { return h.pads <= 0; }), fHeld.end());
  if (fHeld.empty()) allOff();
}

void Arp::setHold(bool h) {
  set.hold = h;
  if (h) return;
  fLatched = false;
  fHeld.erase(std::remove_if(fHeld.begin(), fHeld.end(), [](const Held& x) { return x.pads <= 0; }), fHeld.end());
  if (fHeld.empty()) allOff();
}

void Arp::setMode(int m) {
  m = std::clamp(m, 0, kModes - 1);
  if (m == set.mode) return;
  allOff();
  set.mode = m;
  if (m != Notes) {
    set.lastStrum = m;
    if (set.strum <= 0) set.strum = 100;
  }
  if (m == Strum) {
    fHeld.clear();
    fLatched = false;
  }
}

void Arp::turnStrum(int dir) {
  if (set.mode == Notes) {
    if (dir <= 0) return;
    set.strum = 5;
    setMode(set.lastStrum);
    return;
  }
  const int st = set.strum < 100 ? 5 : 10;
  if (dir < 0 && set.strum <= 5) { setMode(Notes); set.strum = 0; return; }
  set.strum = std::clamp((int)std::lround((double)set.strum / st) * st + dir * st, 5, 250);
}

void Arp::allOff(double in) {
  if (fNow >= 0) fM.noteIn(in, fNowTrack, false, fNow, 0);
  for (int p : fChord) fM.noteIn(in, fNowTrack, false, p, 0);
  fChord.clear();
  fStrum.clear();
  fStrumEnd = -1;
  fNow = -1;
  fOffAt = -1;
  fNextAt = -1;
}

void Arp::heard(std::vector<int> notes, double sec) {
  fLast = std::move(notes);
  fCount++;
  fFlashSec = std::max(.025, sec);
}

double Arp::beatAt(double now) const {
  if (fM.playing()) return fM.edgeBeat();
  return fB0 + (now - fT0) * std::max(20.0, fM.tempoNow()) / 60.0;
}
float Arp::share() const { return set.swing > 0 ? set.swing : fM.swingShare(); }
double Arp::stepStart(long n) const { return (n + ((n & 1) ? share() : 0.f)) * rateBeats(set.rate); }

std::vector<int> Arp::order() const {
  std::vector<int> base;
  for (auto& h : fHeld) base.push_back(h.pitch);
  if (set.style != Played) std::sort(base.begin(), base.end());
  std::vector<int> all;
  for (int o = 0; o < std::max(1, set.octaves); o++)
    for (int p : base)
      if (p + 12 * o <= 127) all.push_back(p + 12 * o);
  if (set.style == Down) std::reverse(all.begin(), all.end());
  if (set.style == UpDown && all.size() > 2)
    for (int i = (int)all.size() - 2; i > 0; i--) all.push_back(all[i]);
  return all;
}

void Arp::step(double now) {
  if (!on) return;
  const double bpm = std::max(20.0, fM.tempoNow()), here = beatAt(now), b = here + ahead * bpm / 60, r = rateBeats(set.rate);
  const auto in = [&](double beat) { return ahead > 0 ? std::clamp((beat - here) * 60 / bpm, 0.0, ahead) : 0.0; };  // when that beat comes, in seconds
  if (fHeld.empty()) {
    allOff();
    return;
  }
  long k = (long)std::floor(b / r);
  if ((k & 1) && b < stepStart(k)) k--;
  const double stepSec = r * 60 / bpm;
  const double starts = now + (stepStart(k) - here) * 60 / bpm;
  if (k < fStep && ahead > 0 && std::fabs(starts - fStepAt) < stepSec / 2) {  // the loop turned round: this step was handed over before it did
    if (fOffAt >= 0) fOffAt += (double)(k - fStep) * r;
    fStep = k;
  }
  if (k != fStep) fStepAt = std::max(now, starts);
  if (strums() != fStrumming) {
    if (fNow >= 0 || !fChord.empty()) allOff();
    fStrumming = strums();
  }
  if (fStrumming) {
    const bool first = k != fStep;
    fStep = k;
    strumStep(now, now + in(stepStart(k)), first, std::max(.015, set.gate * stepSec));
    fNextAt = now + std::max(.001, (stepStart(fStep + 1) - b) * 60.0 / bpm);
    for (auto& e : fStrum) fNextAt = std::min(fNextAt, std::max(e.at - ahead, now + .001));
    return;
  }
  if (k != fStep) {
    const double at = in(stepStart(k));
    if (fNow >= 0 || !fChord.empty()) allOff(at);
    const auto ord = order();
    const Held& h0 = fHeld.front();
    const float v = set.vel > 0 ? set.vel / 127.f : h0.vel;
    fNowTrack = h0.track;
    if (set.style == Chord) {
      for (int p : ord) fM.noteIn(at, fNowTrack, true, p, v);
      fChord = ord;
      fNow = -1;
      heard(ord, std::min<double>(set.gate, .55) * stepSec);
    } else if (!ord.empty()) {
      const long idx = fStep < 0 ? 0 : k;
      int p;
      if (set.style == Random) {
        fRand = fRand * 1103515245u + 12345u;
        p = ord[(fRand >> 16) % ord.size()];
      } else {
        p = ord[(size_t)(((idx % (long)ord.size()) + (long)ord.size()) % (long)ord.size())];
      }
      fNow = p;
      heard({p}, std::min<double>(set.gate, .55) * stepSec);
      fM.noteIn(at, fNowTrack, true, p, v);
    }
    fStep = k;
    fOffAt = stepStart(k) + set.gate * r;
    if (fOffAt <= b) fOffAt = b + 0.02 * r;
  }
  if (fOffAt >= 0 && b >= fOffAt) {
    const double at = in(fOffAt);
    if (fNow >= 0) fM.noteIn(at, fNowTrack, false, fNow, 0);
    for (int p : fChord) fM.noteIn(at, fNowTrack, false, p, 0);
    fChord.clear();
    fNow = -1;
    fOffAt = -1;
  }
  double next = stepStart(fStep + 1);
  if (fOffAt >= 0) next = std::min(next, fOffAt);
  fNextAt = now + std::max(0.001, (next - b) * 60.0 / bpm);
}

// Arp + Strum: a step plays all the held notes, `strum` ms apart, in the direction of the style. A slow strum goes on to its last
// note: the steps it runs over are left out.
void Arp::strumStep(double now, double start, bool newStep, double gateSec) {
  if (newStep && start >= fStrumEnd) {
    std::vector<int> o;
    for (auto& h : fHeld)
      for (int k = 0; k < std::max(1, set.octaves); k++)
        if (h.pitch + 12 * k <= 127) o.push_back(h.pitch + 12 * k);
    std::sort(o.begin(), o.end());
    o.erase(std::unique(o.begin(), o.end()), o.end());
    if (set.style == Down || (set.style == UpDown && (fStrums & 1))) std::reverse(o.begin(), o.end());
    if (set.style == Random)
      for (size_t i = o.size(); i > 1; i--) {
        fRand = fRand * 1103515245u + 12345u;
        std::swap(o[i - 1], o[(fRand >> 16) % i]);
      }
    const double gap = set.strum / 1000.0;
    for (size_t i = 0; i < o.size(); i++) fStrum.push_back({start + gap * (double)i, o[i], true});
    fStrumEnd = start + gap * (double)o.size() - .005;
    fStrums++;
  }
  std::stable_sort(fStrum.begin(), fStrum.end(), [](const Event& a, const Event& b) { return a.at < b.at; });
  double at = 0;  // of the note at hand, in seconds from now
  auto end = [&](int p) {
    auto it = std::find(fChord.begin(), fChord.end(), p);
    if (it == fChord.end()) return;
    fM.noteIn(at, fNowTrack, false, p, 0);
    fChord.erase(it);
  };
  while (!fStrum.empty() && fStrum.front().at <= now + ahead + 1e-6) {
    const Event e = fStrum.front();
    at = ahead > 0 ? std::max(0.0, e.at - now) : 0;
    fStrum.erase(fStrum.begin());
    if (!e.on) { end(e.pitch); continue; }
    if (std::find(fChord.begin(), fChord.end(), e.pitch) != fChord.end()) {  // still sounding from the strum before
      end(e.pitch);
      fStrum.erase(std::remove_if(fStrum.begin(), fStrum.end(), [&](const Event& x) { return !x.on && x.pitch == e.pitch; }), fStrum.end());
    }
    const Held& h0 = fHeld.front();
    if (h0.track != fNowTrack) while (!fChord.empty()) end(fChord.back());
    fNowTrack = h0.track;
    fM.noteIn(at, fNowTrack, true, e.pitch, set.vel > 0 ? set.vel / 127.f : h0.vel);
    fChord.push_back(e.pitch);
    const Event off{now + at + gateSec, e.pitch, false};
    fStrum.insert(std::upper_bound(fStrum.begin(), fStrum.end(), off, [](const Event& a, const Event& b) { return a.at < b.at; }), off);
    heard({e.pitch}, set.strum * .0009);
  }
}

double Arp::due() const { return on && (!fHeld.empty() || fNow >= 0) ? fNextAt : -1; }

}  // namespace fn::ctl
