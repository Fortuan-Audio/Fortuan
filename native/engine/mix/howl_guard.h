// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include "../core/webnodes.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include <memory>

namespace al::howl {

constexpr int inputs = 8, maxWindow = 16384, notchSlots = 4, probeDb = -3;
constexpr double pi = 3.14159265358979323846;
constexpr double quickRelease = .02;
constexpr float minHz = 120.f;  // nothing below is detected
struct Setting { float hz = 0; int input = -1, db = 0; };
using Settings = std::array<Setting, notchSlots>;
struct Memory { std::array<float, 16> hz{}; };
enum class Action { Warn, Cut, Deepen, Release, Return, Would };  // Would: only watching, a cut was due
struct Event { Action action; Setting cut; };

// A unity-peak band-pass subtracted from the monitor signal. Centre gain is
// exactly the requested gain. The dry path has no delay and zero cut is unity.
class Notch {
public:
    void set(Setting cut, double rate, double release = .6) {
        if (!active()) z1 = z2 = mix = 0;
        if (cut.hz > 0 && cut.hz != hz) {
            hz = cut.hz;
            const double w = 2 * pi * hz / rate, alpha = std::sin(w) / 64;
            b = alpha / (1 + alpha);
            a1 = -2 * std::cos(w) / (1 + alpha);
            a2 = (1 - alpha) / (1 + alpha);
            z1 = z2 = mix = 0;
        }
        target = 1 - std::pow(10., cut.db / 20.);
        glide = 1 - std::exp(-1 / (rate * (target > mix ? .012 : release)));
    }
    float tick(float x) {
        if (target == 0 && mix < 1e-5) { mix = z1 = z2 = 0; return x; }
        if (!std::isfinite(x)) x = 0;
        mix += (target - mix) * glide;
        const double band = b * x + z1;
        z1 = z2 - a1 * band;
        z2 = -b * x - a2 * band;
        return x - static_cast<float>(mix * band);
    }
    bool active() const { return target > 0 || mix >= 1e-5; }

private:
    double hz = 0, b = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double target = 0, mix = 0, glide = 0;
};

// Stereo sample-peak limiter for the speaker pair. Immediate attack leaves
// no unprotected first sample, and both channels share one gain.
class PeakCeiling {
public:
    static constexpr float level = .5011872f;  // -6 dBFS

    void process(float* left, float* right, int frames, double rate, bool active) {
        if (!active && gain == 1) return;
        if (rate != sr) {
            sr = rate;
            if (active) gain = 1;
            release = 1 - std::exp(-1 / (.06 * rate));
        }
        for (int i = 0; i < frames; ++i) {
            if (!active && gain == 1) break;
            const float l = std::isfinite(left[i]) ? left[i] : 0.f;
            const float r = std::isfinite(right[i]) ? right[i] : 0.f;
            const float peak = active ? std::max(std::abs(l), std::abs(r)) : 0.f;
            if (peak <= level && gain == 1) {
                left[i] = l;
                right[i] = r;
                continue;
            }
            const double needed = peak > level ? double(level) / peak : 1.;
            gain = std::min(needed, gain + release * (1 - gain));
            if (needed == 1 && gain > .99999) gain = 1;
            left[i] = static_cast<float>(l * gain);
            right[i] = static_cast<float>(r * gain);
        }
    }

private:
    double sr = 0, release = 0, gain = 1;
};

struct Window {
    std::array<std::array<float, maxWindow>, inputs + 2> samples;
    uint64_t epoch = 0;
    unsigned mask = 0;
    int size = 0;
    double rate = 0;
    bool continuous = true;
    int probe = -1;
    uint32_t watch = 0;
};

// One window writer (device), one reader (existing meter thread). A late
// reader loses a window, never holds up a callback.
class Feed {
public:
    void reset() { pos = 0; dropped = true; }
    void push(uint64_t epoch, unsigned mask, double rate, const float* dry, const float* left, const float* right,
              int frames, int probe = -1, uint32_t watch = 0) {
        if (probe != lastProbe || watch != lastWatch) {
            pos = 0;
            lastProbe = probe;
            lastWatch = watch;
        }
        const int n = rate <= 64000 ? 4096 : rate <= 128000 ? 8192 : maxWindow;
        for (int i = 0; i < frames; ++i) {
            const auto w = write.load(std::memory_order_relaxed);
            if (pos == 0 && w - read.load(std::memory_order_acquire) == windows.size()) {
                dropped = true;
                return;
            }
            Window& f = windows[w % windows.size()];
            for (int ch = 0; ch < inputs; ++ch)
                if (mask & (1u << ch)) f.samples[ch][pos] = dry[i * inputs + ch];
            f.samples[inputs][pos] = left[i];
            f.samples[inputs + 1][pos] = right[i];
            if (++pos == n) {
                f.epoch = epoch; f.mask = mask; f.rate = rate; f.size = n;
                f.continuous = !dropped; f.probe = probe; f.watch = watch;
                dropped = false;
                write.store(w + 1, std::memory_order_release);
                pos = 0;
            }
        }
    }
    template<class Fn> bool pop(Fn&& fn) {
        const auto r = read.load(std::memory_order_relaxed);
        if (r == write.load(std::memory_order_acquire)) return false;
        fn(windows[r % windows.size()]);
        read.store(r + 1, std::memory_order_release);
        return true;
    }

private:
    std::array<Window, 3> windows{};
    std::atomic<uint64_t> read{0}, write{0};
    int pos = 0, lastProbe = -1;
    uint32_t lastWatch = 0;
    bool dropped = false;
};

class Detector {
    using Complex = std::complex<float>;
    struct Tone {
        float hz = 0, power = 0, start = 0, seconds = 0, growth = 0;
        std::array<Complex, 2> cross{};
        std::array<float, 2> weight{};
        bool warned = false, rising = false;
    };
    struct Held {
        Setting cut;
        float quiet = 0, sinceCut = 0, lastPower = 0;
        Tone tone;
        int returns = 0;
        bool confirmed = false;
    };
    struct Probe {
        int slot = -1;
        float baseline = 0, seconds = 0, waiting = 0, previousPower = 0;
        int quietWindows = 0;
    };
    struct Rejected { float hz = 0, power = 0; };

public:
    bool watchOnly = false;  // true: never dips or cuts the monitor, only says what it would have done
    void forgetEvidence() {
        tones = {};
        rejected = {};
        cancelProbe();
        for (auto& h : held) {
            if (h.cut.db) h.quiet = 0;
            h.sinceCut = h.lastPower = 0;
            h.tone = {};
        }
    }
    Settings settings() const {
        Settings result;
        for (int i = 0; i < notchSlots; ++i) result[i] = held[i].cut;
        return result;
    }
    void reset() { forgetEvidence(); held = {}; }

    template<class Report> void run(const Window& f, const Memory& memory, Report&& report) {
        if (!f.continuous) forgetEvidence();
        const int n = f.size;
        if (!fft || fft->size() != static_cast<unsigned>(n)) {
            fft = std::make_unique<cr::FFTFrame>(n);
            for (int i = 0; i < n; ++i) taper[i] = static_cast<float>(.5 - .5 * std::cos(2 * pi * i / n));
        }
        const float binHz = static_cast<float>(f.rate / n), dt = 1.f / binHz;
        const int low = std::max(5, static_cast<int>(minHz / binHz));
        const int high = std::min(n / 2 - 6, static_cast<int>(9000 / binHz));
        for (int side = 0; side < 2; ++side) {
            transform(f.samples[inputs + side].data(), n);
            for (int k = low - 1; k <= high + 1; ++k) output[side][k] = spectrum(k);
        }

        const int measuring = probe.slot;
        const int probedInput = measuring >= 0 ? held[measuring].cut.input : -1;
        if (measuring >= 0 && f.probe != measuring && (probe.waiting += dt) >= .8f)
            cancelProbe();
        for (int ch = 0; ch < inputs; ++ch) {
            Tone& t = tones[ch];
            if (!(f.mask & (1u << ch))) { t = {}; continue; }
            transform(f.samples[ch].data(), n);
            for (int k = 1; k < n / 2; ++k) power[k] = std::norm(spectrum(k));
            for (int i = 0; i < notchSlots; ++i) {
                if (held[i].cut.input != ch) continue;
                if (i == measuring) {
                    if (probe.slot == i && f.probe == i) measureProbe(dt, binHz, report);
                } else updateHeld(held[i], dt, binHz, n, report);
            }
            // The probe changes the source envelope. Keep it out of growth evidence.
            if (ch == probedInput || (f.probe >= 0 && held[f.probe].cut.input == ch)) continue;
            int peak = low;
            float strongest = 0;
            for (int k = low; k <= high; ++k) {
                if (power[k] <= strongest) continue;
                const bool covered = std::any_of(held.begin(), held.end(), [&](const Held& h) {
                    return h.cut.db && h.cut.input == ch && std::abs(h.cut.hz / binHz - k) <= 5.5f;
                });
                if (!covered) { peak = k; strongest = power[k]; }
            }
            const float p = power[peak];
            if (!(strongest > 1e-8f && p > 32 * neighbours(peak) && p > 32 * harmonicPower(peak, n))) {
                t = {};
                // Let the probe fade before treating a dip as the source ending.
                if (std::none_of(held.begin(), held.end(), [&](const Held& h) {
                    return h.cut.input == ch && !h.confirmed;
                })) rejected[ch] = {};
                continue;
            }

            const float a = std::log(std::max(1e-20f, power[peak - 1]));
            const float b = std::log(p);
            const float c = std::log(std::max(1e-20f, power[peak + 1]));
            const float hz = (peak + (a - 2 * b + c < 0 ? std::clamp(.5f * (a - c) / (a - 2 * b + c), -.5f, .5f) : 0)) * binHz;
            // The bin under the floor is searched so that a tone just above it is found.
            if (hz < minHz - .5f) { t = {}; continue; }
            if (t.seconds == 0 || std::abs(t.hz - hz) > std::max(2.f, .22f * binHz) || p < .65f * t.power) {
                t = {};
                t.start = t.power = p;
                t.hz = hz;
            }
            t.rising |= p > 1.04f * t.power;
            t.seconds += dt;
            t.growth = p / t.start;
            t.power = p;
            trackPhase(t, peak);
        }

        for (int ch = 0; ch < inputs; ++ch) {
            Tone& t = tones[ch];
            if (ch == probedInput || (f.probe >= 0 && held[f.probe].cut.input == ch)) continue;
            if (!coherent(t)) continue;
            auto& past = rejected[ch];
            if (std::abs(t.hz - past.hz) > .55f * binHz) past = {};
            if (past.power && t.power < 1.8f * past.power) continue;
            const bool growing = t.rising && t.growth >= 1.8f;
            const bool loud = t.power >= 1e-6f;
            const bool steady = loud && t.seconds >= .45f;
            if (!t.warned && t.seconds >= .23f && (growing || steady)) {
                report(Event{Action::Warn, {t.hz, ch, 0}});
                t.warned = true;
                continue;
            }
            if (measuring >= 0 || probe.slot >= 0 || !t.warned || !loud) continue;
            const bool known = std::any_of(memory.hz.begin(), memory.hz.end(), [&](float hz) {
                return std::abs(t.hz - hz) < .5f * binHz;
            });
            auto returning = std::find_if(held.begin(), held.end(), [&](const Held& h) {
                return h.confirmed && !h.cut.db && h.cut.input == ch && std::abs(h.cut.hz - t.hz) < .55f * binHz;
            });
            const float wait = known || returning != held.end() ? .34f : .45f;
            if (!(growing && t.growth >= 4.f && t.seconds >= wait) && !(steady && t.seconds >= wait + .15f))
                continue;
            if (watchOnly) {
                report(Event{Action::Would, {t.hz, ch, -6}});
                past = {t.hz, 1e30f};  // once for each time it rings
                continue;
            }
            auto slot = returning;
            if (slot == held.end()) {
                slot = std::find_if(held.begin(), held.end(), [](const Held& h) { return h.cut.input < 0; });
                if (slot == held.end()) continue;
                slot->cut = {t.hz, ch, 0};
            }
            slot->cut.db = probeDb;
            slot->quiet = 0;
            probe = {static_cast<int>(slot - held.begin()), t.power};
        }
    }

private:
    void cancelProbe() {
        if (probe.slot < 0) return;
        auto& cut = held[probe.slot].cut;
        cut.db = 0;
        tones[cut.input] = {};
        probe = {};
    }

    float neighbours(int k) const {
        float p = 0;
        for (int d = 3; d <= 5; ++d) p = std::max({p, power[k - d], power[k + d]});
        return p;
    }
    int peakAt(int k) const {
        return static_cast<int>(std::max_element(power.begin() + k - 1, power.begin() + k + 2) - power.begin());
    }

    float harmonicPower(int peak, int n) const {
        float p = 0;
        for (int h = 2; h <= 5; ++h)
            for (int d = -h; d <= h && h * peak + d < n / 2; ++d)
                p = std::max(p, power[h * peak + d]);
        // The loudest partial of a sung note may sit above its fundamental.
        for (int h = 2; h <= 4; ++h)
            for (int k = std::max(1, peak / h - 1); k <= peak / h + 1; ++k)
                p = std::max(p, power[k]);
        return p;
    }

    template<class Report> void updateHeld(Held& h, float dt, float binHz, int n, Report& report) {
        if (!h.cut.db) {
            // Reserve released slots while their filters fade and a cut can return.
            if ((h.quiet += dt) >= (h.confirmed ? 7.f : .35f)) h = {};
            return;
        }
        const int k = static_cast<int>(std::lround(h.cut.hz / binHz));
        const int peak = peakAt(k);
        const float p = power[peak];
        h.sinceCut += dt;
        if (p > 1e-7f && p > 32 * neighbours(k)) {
            h.quiet = 0;
            trackPhase(h.tone, peak);
            if (h.lastPower > 0 && h.sinceCut > .24f && p > 1.8f * h.lastPower && p > 1.04f * h.tone.power &&
                h.cut.db > -18 && coherent(h.tone) && p > 32 * harmonicPower(peak, n)) {
                h.cut.db -= 3;
                h.sinceCut = 0;
                h.lastPower = p;
                report(Event{Action::Deepen, h.cut});
            } else {
                // Keep the trough as the reference for renewed growth.
                h.lastPower = h.lastPower > 0 ? std::min(h.lastPower, p) : p;
            }
            h.tone.power = p;
        } else {
            h.tone = {};
            if ((h.quiet += dt) >= 1.5f + h.returns) {
                h.cut.db = 0;
                h.quiet = 0;
                report(Event{Action::Release, h.cut});
            }
        }
    }

    template<class Report> void measureProbe(float dt, float binHz, Report& report) {
        Held& h = held[probe.slot];
        const float p = power[peakAt(static_cast<int>(std::lround(h.cut.hz / binHz)))];
        probe.seconds += dt;
        // A 3 dB monitor dip must yield a much larger drop at the raw mic.
        // Use two windows so a single gap or transient cannot confirm it.
        probe.quietWindows = probe.seconds >= .12f && p < .16f * probe.baseline ? probe.quietWindows + 1 : 0;
        // A sustained source can settle at a lower level in a stable loop.
        // Look for continued decay or a drop close to the floor of the tone.
        const bool decayed = p < .01f * probe.baseline || p < .56f * probe.previousPower;
        probe.previousPower = p;
        if (probe.quietWindows >= 2 && decayed) {
            h.cut.db = -6;
            h.tone = {};
            h.lastPower = probe.baseline;
            h.sinceCut = 0;
            if (h.confirmed) h.returns = std::min(h.returns + 1, 4);
            report(Event{h.confirmed ? Action::Return : Action::Cut, h.cut});
            h.confirmed = true;
        } else if (probe.seconds >= .43f) {
            rejected[h.cut.input] = {h.cut.hz, probe.baseline};
            h.cut.db = 0;
        } else return;
        tones[h.cut.input] = {};
        probe = {};
    }

    static bool coherent(const Tone& t) {
        for (int s = 0; s < 2; ++s)
            if (t.weight[s] > .62f && std::abs(t.cross[s]) > .88f * t.weight[s]) return true;
        return false;
    }
    void trackPhase(Tone& t, int peak) {
        const Complex in = spectrum(peak);
        for (int s = 0; s < 2; ++s) {
            const Complex out = output[s][peak];
            const Complex xy = in * std::conj(out);
            const float weight = std::abs(xy);
            if (std::norm(out) < 1e-9f || !(weight > 0.f)) { t.cross[s] = {}; t.weight[s] = 0; continue; }
            t.cross[s] = .7f * t.cross[s] + .3f * (xy / weight);
            t.weight[s] = .7f * t.weight[s] + .3f;
        }
    }
    void transform(const float* x, int n) {
        for (int i = 0; i < n; ++i) scratch[i] = std::isfinite(x[i]) ? x[i] * taper[i] / n : 0.f;
        fft->doFFT(scratch.data());
    }
    Complex spectrum(int k) { return {fft->real()[k], fft->imag()[k]}; }

    std::unique_ptr<cr::FFTFrame> fft;
    std::array<float, maxWindow> taper, scratch;
    std::array<float, maxWindow / 2> power{};
    std::array<std::array<Complex, maxWindow / 2>, 2> output;
    std::array<Tone, inputs> tones{};
    std::array<Rejected, inputs> rejected{};
    std::array<Held, notchSlots> held{};
    Probe probe;
};

}  // namespace al::howl
