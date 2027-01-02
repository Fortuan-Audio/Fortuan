// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// When each of several sound cards arrives at a microphone (al_follow.h: chirps, one a slot). Off the audio threads.
#pragma once
#include "al_follow.h"
#include "al_fft.h"
#include <complex>

namespace al {
namespace follow {

struct Arrival { bool ok = false; double sec = 0, db = -200; int sign = 1; };   // db: how loud it arrived, against the chirp as it was made at full scale; sign: -1 = its first push was a pull (a cable the wrong way round, or a speaker built so)
// one slot of the recording: how far into it the chirp's direct sound comes
inline Arrival arrival(const float* rec, size_t have, double rate) {
    Arrival r; const std::vector<float> s = chirp(rate, 1);
    size_t n = 1; while (n < have + s.size()) n *= 2;
    dsp::RealFft<double> f(n); std::vector<double> x(n, 0.0); std::vector<std::complex<double>> S(f.bins()), R(f.bins());
    std::copy(s.begin(), s.end(), x.begin()); f.forward(x.data(), S.data());
    std::fill(x.begin(), x.end(), 0.0); std::copy(rec, rec + have, x.begin()); f.forward(x.data(), R.data());
    double top = 0; for (auto& v : S) top = std::max(top, dsp::power(v));
    const double a = 80 * n / rate, b = std::min(11000.0, rate * .37) * n / rate;
    for (size_t k = 0; k < R.size(); k++) R[k] = k < a || k > b ? 0 : R[k] * std::conj(S[k]) / (dsp::power(S[k]) + top * 1e-4);
    f.inverse(R.data(), x.data());
    const size_t reach = std::min(have, (size_t)((kSlot - kChirp) * rate)); size_t at = 0; double sum = 0;
    for (size_t i = 0; i < reach; i++) { sum += x[i] * x[i]; if (std::fabs(x[i]) > std::fabs(x[at])) at = i; }
    const double most = std::fabs(x[at]); if (!(most > 0) || most < 8 * std::sqrt(sum / (double)reach)) return r;   // no click stands out: nothing heard
    for (size_t i = at > (size_t)(.03 * rate) ? at - (size_t)(.03 * rate) : 0; i < at; i++) if (std::fabs(x[i]) > .5 * most) { at = i; break; }   // the direct sound, not a stronger echo
    double e = 0; for (size_t i = at > (size_t)(.0005 * rate) ? at - (size_t)(.0005 * rate) : 0; i < std::min(reach, at + (size_t)(.0025 * rate)); i++) e += x[i] * x[i];   // the direct sound's 3 ms: wherever its top falls between two samples
    size_t top1 = at; for (size_t i = at; i < std::min(reach, at + (size_t)(.0005 * rate)); i++) if (std::fabs(x[i]) > std::fabs(x[top1])) top1 = i;   // its highest point, not the edge of it
    r.ok = true; r.sec = at / rate; r.db = 10 * std::log10(std::max(e, 1e-20)); r.sign = x[top1] < 0 ? -1 : 1; return r;
}
// the cards 0..n-1 and the first one again: each one's arrival, the first one's as 0. Empty = not all of them were heard
// (which: the first that was not)
// (db: how loud each arrived, in dB; only what lies between two of them means something)
inline std::vector<double> lineUp(const std::vector<float>& rec, double rate, int cards, int* which = nullptr, std::vector<double>* db = nullptr, std::vector<int>* sign = nullptr) {
    std::vector<double> t; if (db) db->clear();
    if (sign) sign->clear();
    for (int k = 0; k <= cards; k++) {
        const size_t a = (size_t)std::llround(k * kSlot * rate), b = std::min(rec.size(), a + (size_t)(kSlot * rate));
        const Arrival r = a < b ? arrival(rec.data() + a, b - a, rate) : Arrival{};
        if (!r.ok) { if (which) *which = k % cards; return {}; }
        t.push_back(r.sec); if (db && k < cards) db->push_back(r.db);
        if (sign && k < cards) sign->push_back(r.sign);
    }
    const double drift = (t.back() - t[0]) / cards; std::vector<double> v;
    for (int k = 0; k < cards; k++) v.push_back(t[(size_t)k] - t[0] - drift * k);
    return v;
}

}  // namespace follow
}  // namespace al
