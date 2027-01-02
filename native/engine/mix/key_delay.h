// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The real delay from a key to the ear, measured with a microphone: it hears the key being hit and then Fortuan's own sound.
// Both come in through the same microphone, so its own delay falls out, and the keyboard, USB, the sound card and the air are in.
//   While it measures, a note that is played makes a short chirp (np_sound.h) at the very sample its instrument would start
//   (note(), called where a live note starts), and nothing else sounds. Six keys, half a second apart or more.
//   By itself (arm with byItself): the engine plays the notes, a cable or a microphone brings the chirps back, and the time counts from
//   the moment the note reached the engine: everything but the keyboard, with the input's reported delay taken off.
// The chirp is found by its shape (to a fraction of a millisecond); the key by the loudest short hit before it. A key has a length of
// its own (touch, contact, bottom), a few ms, so one key says little and the middle of six says what a player feels. A pad is exact.
#pragma once
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace al {
namespace np {

struct KeyDelay {
    static constexpr int KEYS = 6, MOST = 32;
    static constexpr double GAP = .38, BEFORE = .16, LEN = .008;   // s between two keys that count; how far before the sound a key is looked for
    struct Result { bool ok = false; double ms = 0, lo = 0, hi = 0, insideMs = 0, level = 0; int found = 0, played = 0; std::string why; };

    // the command thread; the streams are open
    void arm(double outRate, double inRate, double seconds, bool byItself, double inLateMs, double filterDelaySeconds = 0) {
        disarm();
        oRate = outRate; iRate = inRate; self = byItself; inLate = inLateMs; filterDelay = filterDelaySeconds;
        pulse = chirp(oRate); heard.assign((size_t)((seconds + filterDelay) * iRate) + 1, 0.f);
        oPos = iPos = 0; oT0 = iT0 = INT64_MAX; lastAt = INT64_MIN / 2; offNow = -1; nKeys.store(0); finished = false;
        run.store(true);
    }
    void disarm() { run.store(false); while (busyOut.load() || busyIn.load()) std::this_thread::yield(); }
    bool measures() const { return run.load(std::memory_order_relaxed); }
    bool done() const { return finished.load(std::memory_order_acquire); }
    int keys() const { return nKeys.load(std::memory_order_acquire); }

    // the output's thread, where a played note starts: when it reached the engine (steady ns) and its sample in this block
    void note(int64_t ns, int off) {
        if (!run.load(std::memory_order_relaxed) || offNow >= 0) return;
        offNow = std::max(0, off); nsNow = ns;
    }
    // the output's thread, last thing in a callback that began at ns: silence, and the chirps
    void out(float* L, float* R, int n, int64_t ns) {
        if (!run.load(std::memory_order_relaxed)) { offNow = -1; return; }
        busyOut.store(true);
        if (run.load()) {
            oT0 = std::min(oT0, ns - (int64_t)(oPos * 1e9 / oRate));
            const int k = nKeys.load(std::memory_order_relaxed);
            if (offNow >= 0 && k < MOST && oPos + offNow - lastAt >= (int64_t)(GAP * oRate)) {
                lastAt = oPos + offNow; ev[k] = {nsNow, lastAt, ns + (int64_t)(offNow * 1e9 / oRate)}; nKeys.store(k + 1, std::memory_order_release);
            }
            offNow = -1;
            for (int i = 0; i < n; i++, oPos++) { const int64_t q = oPos - lastAt; L[i] = R[i] = q >= 0 && q < (int64_t)pulse.size() ? pulse[(size_t)q] * .35f : 0.f; }
        }
        busyOut.store(false);
    }
    void in(const float* const* x, int channels, int n, int64_t ns) {   // the input's thread
        if (!run.load(std::memory_order_relaxed)) return;
        busyIn.store(true);
        if (run.load()) {
            iT0 = std::min(iT0, ns - (int64_t)(iPos * 1e9 / iRate));
            for (int i = 0; i < n && iPos < (int64_t)heard.size(); i++, iPos++) { float v = 0; for (int c = 0; c < channels && c < 8; c++) v += x[c][i]; heard[(size_t)iPos] = v; }
            if (iPos >= (int64_t)heard.size()) finished.store(true, std::memory_order_release);
        }
        busyIn.store(false);
    }

    // after disarm()
    Result measure() const {
        Result r; r.played = nKeys.load();
        const int64_t N = std::min<int64_t>(iPos, (int64_t)heard.size());
        if (iT0 == INT64_MAX || N < (int64_t)(.3 * iRate)) { r.why = "input"; return r; }
        for (int64_t i = 0; i < N; i++) r.level = std::max(r.level, (double)std::fabs(heard[(size_t)i]));
        if (!r.played) { r.why = "nokeys"; return r; }
        if (r.level < 1e-4) { r.why = "silent"; return r; }
        std::vector<double> ms, inside; int sounds = 0;
        for (int k = 0; k < r.played; k++) {
            const double sent = ((double)(oT0 - iT0) * 1e-9 + ev[k].at / oRate) * iRate;   // about where the chirp left, in the input's frames
            const double snd = chirpAt(sent + filterDelay * iRate, N); if (snd < 0) continue;
            sounds++;
            double t;
            if (self) t = (snd / iRate - (double)(ev[k].ns - iT0) * 1e-9) * 1000 - inLate;
            else { const double key = hitBefore((int64_t)(snd - filterDelay * iRate)); if (key < 0) continue; t = (snd - key) / iRate * 1000; }
            ms.push_back(t); inside.push_back((double)(ev[k].outNs - ev[k].ns) * 1e-6);
        }
        if (!sounds) { r.why = "nosound"; return r; }
        if (ms.empty()) { r.why = "nohits"; return r; }
        std::vector<double> s = ms; std::sort(s.begin(), s.end()); const double mid = s.size() & 1 ? s[s.size() / 2] : .5 * (s[s.size() / 2 - 1] + s[s.size() / 2]);
        double in = 0; r.lo = 1e9; r.hi = -1e9;   // keys far from the middle were something else: a voice, a door
        for (size_t i = 0; i < ms.size(); i++) if (std::fabs(ms[i] - mid) < std::max(6.0, .35 * mid)) { r.found++; in += inside[i]; r.lo = std::min(r.lo, ms[i]); r.hi = std::max(r.hi, ms[i]); }
        r.ms = mid; r.insideMs = r.found ? in / r.found : 0;
        r.ok = r.found >= 3 && r.found * 2 > (int)ms.size(); if (!r.ok) r.why = "spread";
        return r;
    }

private:
    struct Key { int64_t ns = 0, at = 0, outNs = 0; };
    static std::vector<float> chirp(double rate) {   // 1.5 to 6 kHz in 8 ms, as RoundTrip's
        std::vector<float> p((size_t)(LEN * rate));
        for (size_t i = 0; i < p.size(); i++) { const double t = i / rate, w = .5 - .5 * std::cos(6.283185307179586 * i / (double)p.size()); p[i] = (float)(w * std::sin(6.283185307179586 * (1500 * t + 4500 * t * t / (2 * LEN)))); }
        return p;
    }
    // the first arrival of the chirp that left at `sent`, or -1
    double chirpAt(double sent, int64_t N) const {
        const std::vector<float> p = chirp(iRate); const int64_t M = (int64_t)p.size(), a = std::max<int64_t>(0, (int64_t)(sent - .002 * iRate)), b = std::min(N - M, a + (int64_t)((GAP - .02) * iRate));
        if (b <= a) return -1;
        double pe = 0; for (float v : p) pe += (double)v * v;
        std::vector<double> q((size_t)(b - a + 1)); double best = 0;
        for (int64_t i = a; i <= b; i++) {
            double s = 0, e = 0; for (int64_t k = 0; k < M; k++) { const double h = heard[(size_t)(i + k)]; s += h * p[(size_t)k]; e += h * h; }
            q[(size_t)(i - a)] = e > 1e-10 ? std::fabs(s) / std::sqrt(e * pe) : 0; best = std::max(best, q[(size_t)(i - a)]);
        }
        if (best < .35) return -1;
        for (int64_t i = 0; i < (int64_t)q.size(); i++) if (q[(size_t)i] > .45 * best) {   // an echo can be louder than the first arrival
            int64_t top = i; for (int64_t k = i; k <= std::min<int64_t>((int64_t)q.size() - 1, i + (int64_t)(.001 * iRate)); k++) if (q[(size_t)k] > q[(size_t)top]) top = k;
            return (double)(a + top);
        }
        return -1;
    }
    // the key: where the loudest short hit before the sound begins, or -1
    double hitBefore(int64_t snd) const {
        const int64_t H = std::max<int64_t>(1, (int64_t)(.00025 * iRate)), W = 4 * H, a = std::max<int64_t>(1, snd - (int64_t)((BEFORE + .1) * iRate)), z = snd - W - H;
        const int n = (int)((z - a) / H); if (n < 200) return -1;
        std::vector<double> e((size_t)n);   // 1 ms windows, a quarter of a ms apart, of the sound without its lows
        for (int i = 0; i < n; i++) { double s = 0; for (int64_t k = a + i * H; k < a + i * H + W; k++) { const double d = (double)heard[(size_t)k] - heard[(size_t)k - 1]; s += d * d; } e[(size_t)i] = s; }
        std::vector<double> quiet = e; std::nth_element(quiet.begin(), quiet.begin() + n / 2, quiet.end()); const double floor = quiet[(size_t)n / 2];
        const int from = std::max(0, n - (int)(BEFORE * iRate / H)); int top = from; for (int i = from; i < n; i++) if (e[(size_t)i] > e[(size_t)top]) top = i;
        if (e[(size_t)top] < 10 * floor + 1e-9) return -1;
        int k = top; for (int i = top; i >= from && top - i <= 12; i--) if (e[(size_t)i] > .1 * e[(size_t)top]) k = i; else break;   // back to where it rises, 3 ms at most
        return (double)(a + k * H + W - H);   // the window's newest quarter brought it
    }
    std::atomic<bool> run{false}, busyOut{false}, busyIn{false};
    std::atomic<int> nKeys{0};
public:
    std::atomic<bool> finished{false};
private:
    bool self = false; double oRate = 48000, iRate = 48000, inLate = 0, filterDelay = 0;
    int64_t oPos = 0, iPos = 0, oT0 = INT64_MAX, iT0 = INT64_MAX, lastAt = 0, nsNow = 0; int offNow = -1;
    Key ev[MOST]; std::vector<float> pulse, heard;
};

}  // namespace np
}  // namespace al
