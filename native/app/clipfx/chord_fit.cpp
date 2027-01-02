// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: see chord_fit.h.
#include "clipfx/chord_fit.h"

#include <algorithm>
#include <cmath>
#include <complex>

#include "../../dsp/al_fft.h"

namespace fn::clipfx {

namespace {

using Cpx = std::complex<double>;
constexpr int kPad = 4;          // zeros behind each frame: bins four times finer, so a move by whole bins is exact enough
constexpr int kHarm = 16;        // the highest harmonic that follows its note
constexpr double kLow = 40;      // Hz: nothing below is a note
constexpr double kHigh = 5000;   // Hz: a peak above that is no note of its own (it only follows a lower one)
constexpr double kTop = 12000;   // Hz: harmonics above stay

struct Peak {
  int bin = 0, lo = 0, hi = 0;   // the bins that are moved together
  double f = 0, amp = 0;
  double move = 0;               // Hz
  double phase = 0;
  bool moves = false;
};

struct Note {  // a steady note, followed from frame to frame
  double m = 0;        // its pitch now, MIDI
  double centre = 0;   // its settled pitch: the wobble is what lies around it
  int to = 0;          // the chord note it goes to
  double off = 0;      // how far it is moved (glides to `to - centre`)
  double phase[kHarm + 1] = {};
  bool seen = false;
  int gone = 0;        // frames since its peak was last there: kept a moment, so it comes back without a jump
};

double midiOf(double f) { return 69 + 12 * std::log2(f / 440.0); }

// the chord note nearest to pitch m (the lower one of two equally near)
int nearest(double m, unsigned pcs) {
  int best = (int)std::lround(m);
  double off = 99;
  for (int n = (int)std::floor(m) - 12; n <= (int)std::ceil(m) + 12; ++n)
    if ((pcs >> (((n % 12) + 12) % 12)) & 1u)
      if (std::fabs(n - m) < off - 1e-9) off = std::fabs(n - m), best = n;
  return best;
}

}  // namespace

void chordFit(Buf& b, const std::vector<ChordSpan>& chords, const ChordFitSet& fit) {
  const size_t len = b.frames();
  const int nc = b.channels();
  if (!fit.on || chords.empty() || len < 256 || nc < 1 || b.sr <= 0) {
    if (fit.on && fit.delta) for (auto& c : b.ch) std::fill(c.begin(), c.end(), 0.f);
    return;
  }
  const double sr = b.sr;
  const int N = sr > 64000 ? 8192 : 4096, M = N * kPad, hop = N / 8, bins = M / 2 + 1;
  const double binHz = sr / M;

  std::vector<double> win((size_t)N);
  for (int i = 0; i < N; ++i) win[(size_t)i] = 0.5 - 0.5 * std::cos(2 * kPi * i / N);
  double norm = 0;
  for (int i = 0; i < N; i += hop) norm += win[(size_t)i] * win[(size_t)i];

  al::dsp::RealFft<double> fft((size_t)M);
  std::vector<std::vector<Cpx>> X((size_t)nc, std::vector<Cpx>((size_t)bins)), Y = X;
  std::vector<double> t((size_t)M), mag((size_t)bins), sum((size_t)bins + 1);
  std::vector<std::vector<double>> out((size_t)nc, std::vector<double>(len, 0.0));
  std::vector<Peak> peaks;
  std::vector<Note> notes, next;

  const double glide = fit.glide > 0 ? 1 - std::exp(-(double)hop / (sr * fit.glide / 1000.0)) : 1.0;
  const double settle = 1 - std::exp(-(double)hop / (sr * 0.2));

  for (long start = -(long)N + hop; start < (long)len; start += hop) {
    // the frame's spectrum
    for (int c = 0; c < nc; ++c) {
      std::fill(t.begin(), t.end(), 0.0);
      for (int i = 0; i < N; ++i) {
        const long k = start + i;
        if (k >= 0 && k < (long)len) t[(size_t)i] = b.ch[(size_t)c][(size_t)k] * win[(size_t)i];
      }
      fft.forward(t.data(), X[(size_t)c].data());
    }
    double top = 0;
    for (int k = 0; k < bins; ++k) {
      double p = 0;
      for (int c = 0; c < nc; ++c) p += al::dsp::power(X[(size_t)c][(size_t)k]);
      const double a = std::sqrt(p / nc);
      mag[(size_t)k] = a;
      top = std::max(top, a);
    }

    // the chord under the frame's middle
    const double mid = (start + N / 2) / sr;
    unsigned pcs = 0;
    for (const ChordSpan& s : chords)
      if (mid >= s.a && mid < s.b) { pcs = s.pcs; break; }

    // the steady peaks: higher than everything within a window's main lobe and well above what lies around them
    peaks.clear();
    if (pcs && top > 1e-7) {
      sum[0] = 0;
      for (int k = 0; k < bins; ++k) sum[(size_t)k + 1] = sum[(size_t)k] + mag[(size_t)k];
      const int lobe = 2 * kPad, around = std::max(6 * kPad, (int)(150 / binHz));
      const int first = std::max(lobe, (int)(kLow / binHz)), end = std::min(bins - lobe - 1, (int)(kTop / binHz));
      for (int k = first; k < end; ++k) {
        const double a = mag[(size_t)k];
        if (a < top * 0.001 || a <= mag[(size_t)k - 1] || a < mag[(size_t)k + 1]) continue;
        bool highest = true;
        for (int j = k - lobe; j <= k + lobe && highest; ++j) highest = mag[(size_t)j] <= a;
        if (!highest) continue;
        const int u = std::max(0, k - around), v = std::min(bins, k + around + 1);
        if (a < 3 * (sum[(size_t)v] - sum[(size_t)u]) / (v - u)) continue;
        const double l = std::log(mag[(size_t)k - 1] + 1e-30), m = std::log(a), r = std::log(mag[(size_t)k + 1] + 1e-30), d = l - 2 * m + r;
        Peak p;
        p.bin = k;
        p.amp = a;
        p.f = (k + (d < 0 ? std::clamp(0.5 * (l - r) / d, -0.5, 0.5) : 0.0)) * binHz;
        peaks.push_back(p);
      }
      // the bins each peak takes along: to the quietest place between it and the next, at most a main lobe and a half
      for (size_t i = 0; i < peaks.size(); ++i) {
        Peak& p = peaks[i];
        p.lo = std::max(1, p.bin - 3 * kPad);
        p.hi = std::min(bins - 2, p.bin + 3 * kPad);
        if (i) {
          const Peak& q = peaks[i - 1];
          int cut = q.bin;
          for (int k = q.bin; k <= p.bin; ++k) if (mag[(size_t)k] < mag[(size_t)cut]) cut = k;
          p.lo = std::max(p.lo, cut + 1);
          peaks[i - 1].hi = std::min(peaks[i - 1].hi, cut);
        }
      }
    }

    // the phase of a move runs on from frame to frame
    auto run = [&](Peak& p, double& phase) {
      if (p.move != 0) phase = std::remainder(phase + 2 * kPi * p.move * hop / sr, 2 * kPi);
      else phase *= 0.7;
      if (std::fabs(phase) < 0.01 && p.move == 0) phase = 0;
      p.phase = phase;
      p.moves = p.move != 0 || phase != 0;
    };
    // from the lowest up: a peak is a harmonic of a lower note, or a note of its own
    for (Note& n : notes) n.seen = false;
    next.clear();
    struct Found { size_t peak, note; };
    std::vector<Found> found;
    for (size_t i = 0; i < peaks.size(); ++i) {
      Peak& p = peaks[i];
      bool harmonic = false;
      for (const Found& f : found) {
        const Peak& base = peaks[f.peak];
        const int k = (int)std::lround(p.f / base.f);
        if (k < 2 || k > kHarm || p.amp > 4 * base.amp || std::fabs(1200 * std::log2(p.f / (k * base.f))) > 35) continue;
        p.move = p.f / base.f * base.move;
        run(p, next[f.note].phase[k]);
        harmonic = true;
        break;
      }
      if (harmonic || p.f > kHigh) continue;
      const double m = midiOf(p.f);
      Note* was = nullptr;
      for (Note& n : notes)
        if (!n.seen && std::fabs(n.m - m) < 0.7 && (!was || std::fabs(n.m - m) < std::fabs(was->m - m))) was = &n;
      Note n;
      if (was) {
        was->seen = true;
        n = *was;
        n.gone = 0;
        n.centre += settle * (m - n.centre);
        if (std::fabs(m - n.centre) > 0.6) n.centre = m;  // the note itself changed
      } else {
        n.centre = m;
        n.to = nearest(m, pcs);
        n.off = n.to - m;
      }
      n.m = m;
      const int want = nearest(n.centre, pcs);
      // a chord note stays chosen until another is clearly nearer, or it is not in the chord any more
      if (want != n.to && (!((pcs >> (((n.to % 12) + 12) % 12)) & 1u) || std::fabs(want - n.centre) + 0.3 < std::fabs(n.to - n.centre))) n.to = want;
      n.off += glide * (n.to - n.centre - n.off);
      const double sung = n.m + n.off - fit.snap * (n.m - n.centre);  // snap takes the wobble away
      p.move = p.f * (std::pow(2.0, (sung - n.m) / 12) - 1);
      if (std::fabs(sung - n.m) < 0.04) p.move = 0;
      run(p, n.phase[1]);
      found.push_back({i, next.size()});
      next.push_back(n);
    }
    for (const Note& n : notes)
      if (!n.seen && n.gone < 8) {
        next.push_back(n);
        ++next.back().gone;
      }
    if (pcs) notes.swap(next);
    else notes.clear();

    // move the peaks' bins and go back to sound
    for (int c = 0; c < nc; ++c) {
      auto& x = X[(size_t)c];
      auto& y = Y[(size_t)c];
      y = x;
      for (const Peak& p : peaks)
        if (p.moves)
          for (int k = p.lo; k <= p.hi; ++k) y[(size_t)k] -= x[(size_t)k];
      for (const Peak& p : peaks) {
        if (!p.moves) continue;
        const int d = (int)std::lround(p.move / binHz);
        // the move by d bins starts its turn at the frame's start: set so that it has the run-on phase at the frame's middle
        const Cpx turn = std::polar(1.0, p.phase - 2 * kPi * d * binHz * (N / 2) / sr);
        for (int k = p.lo; k <= p.hi; ++k)
          if (k + d > 0 && k + d < bins - 1) y[(size_t)(k + d)] += x[(size_t)k] * turn;
      }
      fft.inverse(y.data(), t.data());
      for (int i = 0; i < N; ++i) {
        const long k = start + i;
        if (k >= 0 && k < (long)len) out[(size_t)c][(size_t)k] += t[(size_t)i] * win[(size_t)i] / norm;
      }
    }
  }

  for (int c = 0; c < nc; ++c)
    for (size_t i = 0; i < len; ++i) b.ch[(size_t)c][i] = (float)(fit.delta ? out[(size_t)c][i] - b.ch[(size_t)c][i] : out[(size_t)c][i]);
}

}  // namespace fn::clipfx
