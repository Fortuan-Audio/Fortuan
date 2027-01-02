// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "song/play_goes.h"

#include <algorithm>
#include <cmath>

namespace fn::song {

void PlayGoes::parts(const Song& s, std::vector<PartEar::Part>& out) {
  out.clear();
  for (const int i : s.partOrder()) {
    const Section& x = s.sections[(size_t)i];
    PartEar::Part p;
    p.id = x.id;
    p.len = x.len;
    p.bar = s.sigs.pos(x.start + 1e-6).len;
    if (!(p.bar > 0) || !(p.len > 0)) continue;
    for (const Track& t : s.tracks) {
      std::vector<PartEar::Note> v;
      for (const Clip& c : t.clips) {
        if (!c.midi || c.mute || c.start >= x.start + x.len || c.start + c.len <= x.start) continue;
        for (const Note& n : c.notes) {
          const double at = c.start + n.s - x.start;
          if (n.s >= 0 && n.s < c.len && at >= -1e-6 && at < x.len - 1e-6) v.push_back({std::max(0.0, at), n.p});
        }
      }
      if (v.size() < (size_t)PartEar::kNotes) continue;
      std::sort(v.begin(), v.end(), [](const PartEar::Note& a, const PartEar::Note& b) { return a.at < b.at || (a.at == b.at && a.pitch < b.pitch); });
      p.voices.push_back(std::move(v));
    }
    out.push_back(std::move(p));
  }
}

double PlayGoes::place(const LivePlay& p, double beat) const {
  const double len = p.partEnd() - p.partStart();
  double d = beat - p.partStart(), off = beat - p.now().beat;
  if (off > len / 2) d -= len;          // heard just before the round that runs now
  else if (off < -len / 2) d += len;
  return (std::max(1, p.now().pass) - 1) * len + d;
}

void PlayGoes::heard(const LivePlay& p, int pitch, double beat) {
  if (!on || !p.on() || !p.transport || !p.fresh() || !std::isfinite(beat) || !(p.partEnd() > p.partStart())) return;
  if (p.now().id != fNo) { fEar.forget(); fNo = p.now().id; fSent = false; }
  fEar.hear(place(p, beat), pitch);
  fNew = true;
}

bool PlayGoes::look(const Song& s, LivePlay& p, double bps) {
  if (!on || !p.on() || !p.transport || p.now().id != fNo) return false;
  if (!p.waiting().empty() || p.songWaits()) { fNew = false; return false; }
  if (fSent) { fEar.forget(); fSent = fNew = false; return false; }  // called off: it needs two new bars before it asks again
  // a bar that is full is asked about at once, without waiting for the next note
  const double beat = p.now().beat, here = place(p, beat), line = std::max(1e-3, s.sigs.pos(std::max(0.0, beat) + 1e-6).len);
  const double full = std::floor((here - PartEar::kNear - 0.02) / line);
  if (full != fFull) { fFull = full; fNew = true; }
  if (!fNew) return false;
  fNew = false;
  if (fEar.count() < (size_t)PartEar::kNotes) return false;
  if (fOld) { parts(s, fEar.parts); fOld = false; }
  const PartEar::Heard h = fEar.ask(here, p.part());
  if (h.part.empty()) return false;
  // the next bar line that the engine can still make (it renders a moment ahead), or the part's end
  const double soon = beat + std::max(0.1, 0.25 * bps);
  double at = s.sigs.barAt(beat + 1e-6);
  while (at < soon) at = s.sigs.barEnd(at + 1e-3);
  if (at >= p.partEnd() - 1e-6) at = p.partEnd();
  const int i = s.partById(h.part);
  if (i < 0) return false;
  const double len = s.sections[(size_t)i].len, bar = std::max(1e-3, s.sigs.pos(s.sections[(size_t)i].start + 1e-6).len);
  double in = std::round((h.at + at - beat) / bar) * bar;
  in = std::fmod(in, len);                                    // past its end: it goes round
  if (in < 0 || len - in < 0.5) in = 0;
  return fSent = p.launchInside(h.part, in, at);
}

}  // namespace fn::song
