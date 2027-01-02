// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: which part of the song your hands are playing ("Play it and the band goes there"; docs/native-ui/play-goes.md).
// Your last bars are laid over every part, bar on bar, and compared with one track at a time. Only a clear answer counts: enough
// notes match, no other part (and not the one that plays) matches nearly as well. Parts that are the same there are one answer.
// Pure logic: no window, no engine, no clock. song/play_goes.cpp feeds it.
#pragma once
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace fn::song {

struct PartEar {
  struct Note { double at; int pitch; };     // beats
  struct Part {
    std::string id;
    double len = 0, bar = 4;
    std::vector<std::vector<Note>> voices;   // one a track, sorted by time, from the part's start
  };
  struct Heard {
    std::string part;                        // "" = not sure
    double at = 0;                           // where in it you are at `now`, beats from its start
    double score = 0, next = 0;              // how well it matches, and the best other answer; 0..1
  };

  static constexpr double kNear = 0.2;       // beats a note may be early or late
  static constexpr double kWindow = 2;       // bars it listens back at least
  static constexpr double kMost = 4;         // and at most
  static constexpr int kNotes = 6;           // matching notes it needs
  static constexpr double kScore = 0.72, kGap = 0.12, kTwin = 0.85, kStay = 0.5;

  std::vector<Part> parts;                   // in the order of the song

  // at: beats on a line that no round interrupts, with a bar line of the playing part at 0
  void hear(double at, int pitch) {
    fPlayed.insert(std::upper_bound(fPlayed.begin(), fPlayed.end(), at, [](double t, const Note& n) { return t < n.at; }), {at, pitch});
    while (!fPlayed.empty() && fPlayed.front().at < at - 64) fPlayed.erase(fPlayed.begin());
  }
  void forget() { fPlayed.clear(); }
  size_t count() const { return fPlayed.size(); }

  // playing: the part the band is in
  Heard ask(double now, const std::string& playing) const {
    Heard best;
    for (double bars = kWindow; bars <= kMost; ++bars) {
      const Heard h = listen(now, bars, playing);
      if (!h.part.empty()) return h;
      if (h.score > best.score) best = h;
    }
    best.part.clear();
    return best;
  }

 private:
  struct Fit { int part = -1; double shift = 0, score = 0; int voice = -1; };
  std::vector<Note> fPlayed;

  using It = std::vector<Note>::const_iterator;
  static It first(const std::vector<Note>& v, double at) { return std::lower_bound(v.begin(), v.end(), at, [](const Note& n, double t) { return n.at < t; }); }
  // how well two lists match between two moments: 1 = every note of both has its partner. Octaves are the same note.
  // least: below this the answer does not matter. Both lists are sorted
  static double match(const std::vector<Note>& a, const std::vector<Note>& b, double shift, double from, double to, double least, int& hits) {
    hits = 0;
    const It a0 = first(a, from), a1 = first(a, to), b0 = first(b, from - kNear - shift), b1 = first(b, to - shift);
    const int na = (int)(a1 - a0), nb = (int)(b1 - first(b, from - shift)), in = (int)std::min<std::ptrdiff_t>(b1 - b0, 512);
    if (na + nb == 0 || 2.0 * std::min(na, in) < least * (na + nb)) return 0;
    std::bitset<512> used;
    for (It n = a0; n != a1; ++n) {
      int pick = -1;
      double d = kNear;
      for (int i = (int)(first(b, n->at - shift - kNear) - b0); i < in; ++i) {
        const double e = (b0 + i)->at + shift - n->at;
        if (e > kNear) break;
        if (i >= 0 && !used[(size_t)i] && std::fabs(e) <= d && ((b0 + i)->pitch - n->pitch) % 12 == 0) { pick = i; d = std::fabs(e); }
      }
      if (pick >= 0) { used.set((size_t)pick); ++hits; }
    }
    return std::min(1.0, 2.0 * hits / (na + nb));
  }

  Fit best(int p, double from, double now) const {
    const Part& part = parts[(size_t)p];
    Fit f{p};
    // the window's first bar line is bar k of the part
    for (int k = 0; k * part.bar < part.len - 1e-6; ++k) {
      const double shift = from - k * part.bar;
      for (size_t v = 0; v < part.voices.size(); ++v) {
        int hits = 0;
        const double s = match(fPlayed, part.voices[v], shift, from - kNear, now - kNear, std::max(0.3, f.score), hits);
        if (hits >= kNotes && s > f.score) f = {p, shift, s, (int)v};
      }
    }
    return f;
  }

  // the same music in both, over the stretch that was heard
  bool twins(const Fit& a, const Fit& b, double from, double now) const {
    std::vector<Note> moved;
    for (const Note& n : parts[(size_t)a.part].voices[(size_t)a.voice]) moved.push_back({n.at + a.shift, n.pitch});
    int hits = 0;
    return match(moved, parts[(size_t)b.part].voices[(size_t)b.voice], b.shift, from, now, kTwin, hits) >= kTwin;
  }

  Heard listen(double now, double bars, const std::string& playing) const {
    Heard out;
    if (fPlayed.size() < (size_t)kNotes) return out;
    std::vector<Fit> all;
    int top = -1, here = -1;
    for (size_t p = 0; p < parts.size(); ++p) {
      const double bar = parts[p].bar, from = std::floor((now + 1e-6) / bar - bars + 1e-6) * bar;
      Fit f = best((int)p, from, now);
      all.push_back(f);
      if (parts[p].id == playing) here = (int)p;
      if (top < 0 || f.score > all[(size_t)top].score) top = (int)p;
    }
    if (top < 0) return out;
    if (here >= 0 && all[(size_t)here].score >= kStay) return out;  // what you play is in the part that plays: stay
    const Fit& t = all[(size_t)top];
    out.score = t.score;
    if (t.score < kScore) return out;
    const double from = std::floor((now + 1e-6) / parts[(size_t)top].bar - bars + 1e-6) * parts[(size_t)top].bar;
    // the parts that answer: the best one and its twins. Anything else that comes close makes it unsure
    std::vector<int> same;
    for (size_t p = 0; p < parts.size(); ++p) {
      const Fit& f = all[p];
      const bool twin = (int)p == top || (f.voice >= 0 && f.score >= kScore && twins(t, f, from, now));
      if (twin) same.push_back((int)p);
      else out.next = std::max(out.next, f.score);
    }
    if (t.score - out.next < kGap) return out;
    if (std::find(same.begin(), same.end(), here) != same.end()) return out;  // the band is there already
    int pick = same.front();
    for (int p : same) if (p > here) { pick = p; break; }  // the next one in the song, else the first
    out.part = parts[(size_t)pick].id;
    out.at = now - all[(size_t)pick].shift;
    return out;
  }
};

}  // namespace fn::song
