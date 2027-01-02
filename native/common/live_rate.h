// SPDX-License-Identifier: GPL-3.0-or-later
// Upsampling of the live output (Settings > Audio, 29 Dec 2026): the engine works at its own rate, the sound card runs at 2, 4 or
// 8 times that. Everything here sits inside the streams of coreaudio.h, between the engine and the device's sample format:
//   UpStage    output: asks the engine for fewer frames and makes the device's out of them (dsp/al_hqsrc.h), one filter for each output
//   DownStage  input: a card runs its inputs at the same rate, so what comes in is brought back to the engine's rate
// Off (as it comes) neither is touched: a stream looks at one flag and goes the way it always went. ask() and begin() on the command
// side with the stream stopped; they allocate and design the filters. The rest on the device's thread: no allocation, no locks.
#pragma once
#include "../dsp/al_hqsrc.h"
#include <atomic>
#include <cstring>
#include <memory>
#include <vector>

namespace al {

class UpStage {
public:
    static constexpr int OUTS = 64;                          // outputs of one device; those past it are silent
    // 1 = off. Counts from the next begin() (every start of the stream)
    void ask(int factor, dsp::HqPreset p) { ask_ = factor; preset_ = p; }
    // most: the frames of the largest callback of the device
    void begin(int outs, int most) {
        live_ = false; over = 0; discard_ = 0; fadeLeft_ = 0;
        if (ask_ < 2) { lines_.clear(); lines_.shrink_to_fit(); in_[0] = in_[1] = std::vector<float>(); latency_ = 0; return; }
        f_ = ask_; most_ = std::max(most, f_); have_ = taken_ = 0;
        // headroom: the steps in between rise above the samples, most with a filter that moves the phase (a loud master, measured: +0.8 dB
        // straight, +3.8 dB minimum phase). Turned down by that much, so a loud song doesn't clip while upsampled
        const double phase = dsp::hqPresetInfo(preset_).phase;
        gain_ = (float)std::pow(10.0, (phase <= 0 ? -1.5 : phase < 1 ? -3.0 : -4.0) / 20);
        const int rows = most_ / f_ + 2;
        for (int c = 0; c < 2; c++) { in_[c].assign((size_t)rows, 0.f); ptr_[c] = in_[c].data(); }
        lines_.clear(); lines_.resize((size_t)std::min(std::max(outs, 2), (int)OUTS));
        for (Line& l : lines_) { if (!l.up.prepare(f_, preset_, rows)) { lines_.clear(); latency_ = 0; return; } l.out.assign((size_t)(rows + 1) * f_, 0.f); }
        latency_ = lines_[0].up.latency();
        still_ = lines_[0].up.tailFrames();
        for (Line& l : lines_) l.quiet = still_;
        live_.store(true, std::memory_order_release);
    }
    // the device left the rate this was made for: from the next callback on as without it. Any thread
    void off() { live_ = false; }
    bool on() const { return live_.load(std::memory_order_acquire); }
    int factor() const { return on() ? f_ : 1; }
    int latency() const { return on() ? latency_ : 0; }      // the filter's delay in frames of the device
    dsp::HqPreset preset() const { return preset_; }
    float gain() const { return on() ? gain_ : 1.f; }        // the headroom
    void discardPending(double engineRate) {
        discard_.store(std::max(1, (int)std::lround(engineRate * 0.005)), std::memory_order_relaxed);
    }
    std::atomic<uint64_t> over{0};                           // samples the filter lifted over full scale, held there

    // ---- the device's thread, in this order, for N frames of the device (at most most())
    int most() const { return most_; }
    int need(int N) {                                        // how many frames the engine has to render (0: enough is left over)
        if (taken_) { have_ -= taken_; if (have_ > 0) for (Line& l : lines_) std::memmove(l.out.data(), l.out.data() + taken_, sizeof(float) * (size_t)have_); taken_ = 0; }
        return N <= have_ ? 0 : (N - have_ + f_ - 1) / f_;
    }
    float** input() { return ptr_; }                         // left and right of the engine
    // from(c): the n samples of output c at the engine's rate, nullptr = silence
    template <class From> void run(int N, int n, From&& from) {
        const int discard = discard_.exchange(0, std::memory_order_relaxed);
        if (discard && fadeLeft_ == 0) {
            fadeLeft_ = discard * f_;
            fadeStep_ = 1.f / fadeLeft_;
        }
        // The engine's fade is upstream of the filter delay. Fade the device output, including any leftover frames.
        const int faded = std::min(N, fadeLeft_);
        const bool reset = faded > 0 && faded == fadeLeft_;
        const int beforeReset = reset ? (std::max(0, faded - have_) + f_ - 1) / f_ : n;
        uint64_t held = 0;
        for (size_t c = 0; (n > 0 || faded > 0) && c < lines_.size(); c++) {
            Line& l = lines_[c];
            const float* x = n > 0 ? from((int)c) : nullptr;
            float* o = l.out.data();
            append(l, x, o + have_, beforeReset, held);
            for (int i = 0; i < faded; i++) o[i] *= (fadeLeft_ - i - 1) * fadeStep_;
            if (reset) {
                l.up.reset();
                l.quiet = still_;
                const int next = have_ + beforeReset * f_;
                std::fill(o + faded, o + next, 0.f);   // discard the rest of the last filtered input frame
                append(l, x ? x + beforeReset : nullptr, o + next, n - beforeReset, held);
            }
        }
        fadeLeft_ -= faded;
        have_ += n * f_; taken_ = N;
        if (held) over.fetch_add(held, std::memory_order_relaxed);
    }
    const float* out(int c) const { return c >= 0 && c < (int)lines_.size() ? lines_[(size_t)c].out.data() : nullptr; }   // output c's N samples

private:
    static constexpr int ZEROS = 64;
    struct Line { dsp::HqUpsampler up; std::vector<float> out; int quiet = 0; };   // quiet: frames of silence that went in
    void append(Line& l, const float* x, float* o, int n, uint64_t& held) {
        if (n == 0) return;
        const int m = n * f_;
        bool zero = true; if (x) for (int i = 0; i < n; i++) if (x[i] != 0) { zero = false; break; }
        if (zero && l.quiet >= still_) { std::memset(o, 0, sizeof(float) * (size_t)m); return; }   // the filter has rung out
        l.quiet = zero ? l.quiet + n : 0;
        if (zero && !x) { std::memset(zeros_, 0, sizeof zeros_); for (int i = 0; i < n; i += ZEROS) l.up.process(zeros_, o + i * f_, std::min(ZEROS, n - i)); }
        else l.up.process(x, o, n);
        for (int i = 0; i < m; i++) { const float v = o[i] *= gain_; if (!std::isfinite(v)) o[i] = 0.f; else if (v > 1.f) { o[i] = 1.f; held++; } else if (v < -1.f) { o[i] = -1.f; held++; } }
    }
    std::atomic<bool> live_{false};
    std::atomic<int> discard_{0};                            // fade length requested in engine frames
    int ask_ = 1, f_ = 1, most_ = 0, latency_ = 0, have_ = 0, taken_ = 0, still_ = 0;   // have_: samples in out, of which taken_ went to the device
    int fadeLeft_ = 0;                                       // device frames still to fade
    float fadeStep_ = 0.f;
    float gain_ = 1.f;
    dsp::HqPreset preset_ = dsp::HqPreset::reference;
    std::vector<Line> lines_; std::vector<float> in_[2]; float* ptr_[2] = {}; float zeros_[ZEROS] = {};
};

// Sharp to 0.45 of the engine's rate, 110 dB down from 0.55 on; straight in phase, 36 frames of the engine late (0.75 ms at 48 kHz).
class DownStage {
public:
    void ask(int factor, double engineRate) { ask_ = factor; rate_ = engineRate; }
    // Answers what the input's rate has to be divided by: the factor, or 1 when this input does not run that much faster
    int begin(double deviceRate, int channels, int most) {
        live_ = false; f_ = 1;
        if (ask_ < 2 || channels < 1 || std::fabs(deviceRate - rate_ * ask_) > 0.5) { hist_.clear(); out_.clear(); ptr_.clear(); return 1; }
        f_ = ask_; phase_ = 0; at_ = 0;
        const int half = DELAY * f_, L = 2 * half + 1; T_ = (L + 7) / 8 * 8;
        h_.assign((size_t)T_, 0.0); double sum = 0; const double beta = dsp::hq::kaiserBeta(110), ib = 1 / dsp::hq::bessel0(beta);
        for (int k = 0; k < L; k++) { const double t = k - half, u = t / (half + 1); sum += h_[(size_t)(T_ - 1 - k)] = dsp::hq::sinc(t / f_) * dsp::hq::bessel0(beta * std::sqrt(1 - u * u)) * ib; }   // the newest sample last
        for (double& v : h_) v /= sum;
        hist_.assign((size_t)channels * 2 * (size_t)T_, 0.0); rows_ = (size_t)(most / f_ + 2); out_.assign((size_t)channels * rows_, 0.f); ptr_.resize((size_t)channels);
        for (int c = 0; c < channels; c++) ptr_[(size_t)c] = out_.data() + (size_t)c * rows_;
        live_.store(true, std::memory_order_release);
        return f_;
    }
    void off() { live_ = false; }
    bool on() const { return live_.load(std::memory_order_acquire); }
    int factor() const { return on() ? f_ : 1; }
    int delay() const { return on() ? DELAY : 0; }           // frames of the engine
    // the input's thread: n frames of the device in, answers how many of the engine's are in out()
    int run(const float* const* in, int channels, int n) {
        int m = 0;
        for (int c = 0; c < channels && c < (int)ptr_.size(); c++) {
            double* x = hist_.data() + (size_t)c * 2 * (size_t)T_; const float* s = in[c]; float* o = out_.data() + (size_t)c * rows_; int at = at_, ph = phase_; m = 0;
            for (int i = 0; i < n; i++) {
                x[at] = x[at + T_] = s[i]; if (++at == T_) at = 0;
                if (ph == 0 && m < (int)rows_) o[m++] = (float)dsp::hq::dot(x + at, h_.data(), T_);
                if (++ph == f_) ph = 0;
            }
        }
        at_ = (at_ + n) % T_; phase_ = (phase_ + n) % f_;
        return m;
    }
    const float* const* out() const { return ptr_.data(); }

private:
    static constexpr int DELAY = 36;
    std::atomic<bool> live_{false};
    int ask_ = 1, f_ = 1, T_ = 8, at_ = 0, phase_ = 0; double rate_ = 0; size_t rows_ = 0;
    std::vector<double> h_, hist_; std::vector<float> out_; std::vector<const float*> ptr_;
};

}  // namespace al
