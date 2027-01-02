// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: checks of timing/ that need no window and no song, only check(ok, what). Part of timing_checks.h.
#pragma once
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "timing/auto_warp.h"
#include "timing/beats.h"
#include "timing/double.h"
#include "timing/frames.h"
#include "timing/lineup.h"
#include "timing/timing_util.h"

void testTimingSmall() {
  using namespace fn::timing;
  constexpr double tau = 6.283185307179586, sr = 48000;
  auto num = [](double v) { return std::to_string(v); };
  // a recording whose first strong beat is off the grid of the tempo the song's octave gives
  auto clicks = [&](double bpm, double first, int strong) {
    std::vector<float> x((size_t)(70 * sr), 0.f);
    int k = 0;
    for (double t = first; t < 69.8; t += 60 / bpm, ++k)
      for (int i = 0; i < 5000; ++i) x[(size_t)(t * sr) + (size_t)i] += (float)((k % strong ? .3 : .8) * std::sin(tau * (k % strong ? 900 : 60) * i / sr) * std::exp(-i / 1500.));
    return x;
  };
  for (const auto& [bpm, song, first, strong, want] : std::vector<std::tuple<double, double, double, int, double>>{{65, 190, .3, 1, 130}, {176, 60, .2, 4, 88}, {90, 100, .25, 4, 90}}) {
    const auto x = clicks(bpm, first, strong);
    const NewWarp w = fitToTempo(x.data(), x.data(), x.size(), sr, "", song);
    const double at = w.bpm > 0 ? w.off * 60 / w.bpm : -1;
    check(std::fabs(w.bpm - want) < .5 && std::fabs(at - first) < .02, num(bpm) + " BPM put into a song at " + num(song) + ": the tempo it was heard at, and it begins on its first beat (" + num(w.bpm) + ", " + num(at) + " s)");
  }
  // beats set by hand outside what was played
  {
    std::vector<Press> P;
    for (int i = 0; i < 20; ++i) P.push_back({2 + i * .5, 5, 10});
    BeatAsk a;
    a.bpm = 120;
    a.pins = {1.5, 12};
    const Beats B = findBeats(P, a);
    check(!B.at.empty() && std::fabs(B.at.front() - 1.5) < .02 && std::fabs(B.at.back() - 12) < .02, "a beat dragged before the first hit or after the last one stays there (" + (B.at.empty() ? "none" : num(B.at.front()) + " to " + num(B.at.back())) + ")");
  }
  // a slow beat in a long recording: found while the window is drawn, so at once
  {
    std::vector<Press> P;
    for (int i = 0; i < 1200; ++i) P.push_back({.37 + i * .5, i % 6 ? 1. : 9., 10});
    BeatAsk a;
    a.bpm = 20;
    const auto t = std::chrono::steady_clock::now();
    const Beats B = findBeats(P, a);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
    double off = 0;
    for (size_t i = 0; i < B.at.size(); ++i) off = std::max(off, std::fabs(B.at[i] - .37 - 3. * (double)i));
    check(took < 4 && B.at.size() == 200 && off < 1e-6, "ten minutes at 20 BPM: every beat on its hit, without a wait (" + num(took) + " s, " + std::to_string(B.at.size()) + " beats)");
  }
  // the double of a sound that changes from noise or a low voice to a high one
  for (const bool low : {false, true}) {
    clipfx::Buf b;
    b.sr = sr;
    b.ch.assign(1, std::vector<float>(96000));
    uint32_t r = 7;
    for (int i = 0; i < 96000; ++i) {
      r = r * 1664525u + 1013904223u;
      double v = .3 * ((r >> 8) / 8388608.0 - 1);
      if (i >= 48000) v = .4 * std::sin(tau * 880 * i / sr);
      else if (low) { v = 0; for (int h = 1; h < 12; ++h) v += .3 * std::sin(h * tau * 80 * i / sr) / h; }
      b.ch[0][(size_t)i] = (float)v;
    }
    DoubleSet s;
    s.loose = s.size = s.soft = 0;
    const Doubled D = makeDouble(b, s);
    double least = 1e9;
    auto rms = [](const std::vector<float>& q, int i) { double e = 0; for (int k = 0; k < 96; ++k) e += q[(size_t)(i + k)] * q[(size_t)(i + k)]; return std::sqrt(e / 96); };
    for (int i = 48000; i < 52000; i += 48) least = std::min(least, 20 * std::log10((rms(D.sound.ch[0], i) + 1e-9) / rms(b.ch[0], i)));
    check(least > -3, std::string("the double has no hole where ") + (low ? "a low voice jumps up" : "noise turns into a tone") + " (" + num(least) + " dB)");
  }
  // what two clips at the same moment are seen and heard as
  {
    auto part = [&](double hz, double amp, bool right) {
      auto b = std::make_shared<clipfx::Buf>();
      b->sr = sr;
      b->ch.assign(2, std::vector<float>(48000, 0.f));
      for (int i = 0; i < 48000; ++i) { const float v = (float)(amp * std::sin(tau * hz * i / sr)); b->ch[1][(size_t)i] = v; if (!right) b->ch[0][(size_t)i] = v; }
      Part p;
      p.buf = b;
      p.line = {{0, 0}, {1, 1}};
      p.z = 1;
      return p;
    };
    const Frames F = framesIn({part(220, .5, false), part(330, .005, false)}, 0, 1, true);
    check(std::fabs(F.pitch[100] - 57) < .5, "the louder of two clips names the note (" + num(F.pitch[100]) + ")");
    check(waveOf({part(220, .5, true)}, 0, 1).at(.4, .6) > .4f, "a sound that is only on the right has a picture");
  }
}
