// SPDX-License-Identifier: GPL-3.0-or-later
// The high quality sample rate converter (29 Dec 2026): six filters to choose from, for whole files (HqConverter, any
// rate to any rate, up or down) and for the live output (HqUpsampler, 2x to 16x). al_resample.h stays the quick one.
//   HqConverter c(44100, 192000, HqPreset::reference);        keep it and use it again for the next channel
//   c.convert(in, n, stride, out, outStride, progress);       writes c.frames(n) samples; false = cancelled
//   HqUpsampler u;  u.prepare(8, HqPreset::minimum, 512);     not on the audio thread
//   u.process(in, out, n);                                    n * 8 samples out; no allocation, no locks
// How: every filter is one row of taps at twice the lower of the two rates, worked out in double precision
// (Kaiser-windowed sinc; minimum and intermediate phase through the cepstrum). A file is converted block by block in the
// frequency domain, the ratio exact; odd ratios go through 4x and a short interpolator. The live path runs the same taps
// directly for short filters or by partitioned convolution for Extreme, then a short wide interpolator from 2x up.
// All sums are double. No clipping here: a filter can lift peaks above full scale (about 1 dB in loud masters), so leave
// room or limit afterwards.
#pragma once
#include "al_same.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <numeric>
#include <string>
#include <vector>
#include "al_dsp_base.h"
#include "al_fft.h"
#include "al_long_fir.h"

namespace al {
namespace dsp {

enum class HqPreset { reference, extreme, apodizing, minimum, intermediate, gentle };

struct HqPresetInfo {
    HqPreset preset; const char *id, *name, *line;
    bool live;                                               // false: files only
    int taps;                                                // length in samples of the lower rate
    double pass, stop, atten;                                // edges as a part of the lower rate's Nyquist; dB
    double phase;                                            // 0 linear .. 1 minimum
};

constexpr int kHqPresets = 6;
inline const HqPresetInfo& hqPresetInfo(HqPreset p) {
    static const HqPresetInfo t[kHqPresets] = {
        {HqPreset::reference, "reference", "Reference", "Best for every song: flat and clean. Safe choice.", true, 512, 0.95, 1.0, 185, 0},
        {HqPreset::extreme, "extreme", "Extreme", "Sharpest filter. Very long and slow.", true, 65536, 0.9996, 1.0, 185, 0},
        {HqPreset::apodizing, "apodizing", "Apodizing", "Best for CD-rate recordings: softens ringing left by converters.", true, 264, 0.88, 0.975, 185, 0},
        {HqPreset::minimum, "minimum", "Minimum phase", "Best for drums: no ringing before a hit.", true, 384, 0.93, 1.0, 185, 1},
        {HqPreset::intermediate, "intermediate", "Intermediate phase", "Best for acoustic music: little ringing before a hit.", true, 448, 0.92, 1.0, 185, 0.4},
        {HqPreset::gentle, "gentle", "Gentle", "Best for live playing: least delay, softest top.", true, 56, 0.70, 1.2, 185, 0},
    };
    return t[(int)p];
}
inline bool hqPresetById(const std::string& id, HqPreset& out) {
    for (int i = 0; i < kHqPresets; i++) if (id == hqPresetInfo((HqPreset)i).id) { out = (HqPreset)i; return true; }
    return false;
}

namespace hq {

inline double bessel0(double x) { double s = 1, d = 1; const double q = x * x * 0.25; for (int k = 1; k < 200; k++) { d *= q / ((double)k * k); s += d; if (d < s * 1e-18) break; } return s; }
inline double kaiserBeta(double atten) { return 0.1102 * (atten - 8.7); }
inline double sinc(double x) { const double a = kPi * x; return std::fabs(a) < 1e-9 ? 1 : al::smath::sin(a) / a; }

// The interpolator above 2x and for odd ratios: reads between samples of a sound that leaves its upper half (0.6 to 1 of
// Nyquist) empty. 32 taps, images 180 dB down.
constexpr int kShort = 32;
struct ShortKernel {
    double beta = kaiserBeta(185), ib = 1 / bessel0(kaiserBeta(185));
    double at(double t) const { const double u = t / (kShort / 2); return std::fabs(u) >= 1 ? 0 : sinc(t) * bessel0(beta * std::sqrt(1 - u * u)) * ib; }
    // taps for a point fr (0..1) after sample kShort / 2 - 1
    void row(double fr, double* h) const {
        double s = 0;
        for (int k = 0; k < kShort; k++) s += h[k] = at(k - (kShort / 2 - 1) - fr);
        for (int k = 0; k < kShort; k++) h[k] /= s;
    }
};

#if defined(__clang__)
#define AL_HQ_FMA _Pragma("clang fp contract(fast)")
#else
#define AL_HQ_FMA
#endif
// sums in eights, so the compiler can use SIMD without fast-math; n is a multiple of 8
inline double dot(const double* x, const double* h, int n) {
    AL_HQ_FMA
    double a[8] = {};
    for (int k = 0; k < n; k += 8) for (int j = 0; j < 8; j++) a[j] += x[k + j] * h[k + j];
    return ((a[0] + a[4]) + (a[1] + a[5])) + ((a[2] + a[6]) + (a[3] + a[7]));
}
inline void dot2(const double* x, const double* g, const double* h, int n, double& yg, double& yh) {
    AL_HQ_FMA
    double a[8] = {}, b[8] = {};
    for (int k = 0; k < n; k += 8) {
        for (int j = 0; j < 8; j++) a[j] += x[k + j] * g[k + j];
        for (int j = 0; j < 8; j++) b[j] += x[k + j] * h[k + j];
    }
    yg = ((a[0] + a[4]) + (a[1] + a[5])) + ((a[2] + a[6]) + (a[3] + a[7]));
    yh = ((b[0] + b[4]) + (b[1] + b[5])) + ((b[2] + b[6]) + (b[3] + b[7]));
}

}  // namespace hq

// One designed filter: 2 * taps values at twice the lower rate, summing to 2. Never changes, shared by all who use it.
class HqFilter {
public:
    // Designed at the first call, then kept while the app runs. Takes a lock: not for the audio thread.
    static std::shared_ptr<const HqFilter> get(HqPreset p) {
        static std::mutex m; static std::shared_ptr<const HqFilter> kept[kHqPresets];
        std::lock_guard<std::mutex> l(m);
        auto& k = kept[(int)p];
        if (!k) k = std::shared_ptr<const HqFilter>(new HqFilter(hqPresetInfo(p)));
        return k;
    }
    const HqPresetInfo& info() const { return info_; }
    const std::vector<double>& taps() const { return h_; }
    int centre() const { return c_; }                        // the tap that lies on the input sample (for low notes, when not linear)

    // The response at count frequencies 0, step, 2 * step .. (cycles per tap, so 0.25 is the lower rate's Nyquist), delay
    // removed, 1 = unchanged. A chirp transform: exact at any spacing.
    std::vector<std::complex<double>> response(double step, size_t count) const {
        const size_t n = h_.size(); size_t N = 1; while (N < n + count) N *= 2;
        ComplexFft<double> f(N);
        std::vector<double> ar(N), ai(N), br(N), bi(N);
        auto chirp = [step](size_t i) { return kPi * std::fmod(step * ((double)i * (double)i), 2.0); };
        for (size_t i = 0; i < n; i++) { const double a = chirp(i); ar[i] = 0.5 * h_[i] * al::smath::cos(a); ai[i] = -0.5 * h_[i] * al::smath::sin(a); }
        for (size_t i = 0; i < std::max(n, count); i++) {
            const double a = chirp(i), c = al::smath::cos(a), s = al::smath::sin(a);
            if (i < count) { br[i] = c; bi[i] = s; }
            if (i && i < n) { br[N - i] = c; bi[N - i] = s; }
        }
        f.run(ar.data(), ai.data(), false); f.run(br.data(), bi.data(), false);
        for (size_t i = 0; i < N; i++) { const double r = ar[i] * br[i] - ai[i] * bi[i]; ai[i] = ar[i] * bi[i] + ai[i] * br[i]; ar[i] = r; }
        f.run(ar.data(), ai.data(), true);
        std::vector<std::complex<double>> H(count);
        for (size_t j = 0; j < count; j++) H[j] = std::complex<double>(ar[j], ai[j]) * std::polar(1.0, kTau * std::fmod(step * (double)j * (double)c_, 1.0) - chirp(j));
        return H;
    }

private:
    explicit HqFilter(const HqPresetInfo& i) : info_(i) {
        const int T = i.taps, need = (int)std::ceil((i.atten - 8) / (2.285 * kPi * (i.stop - i.pass)));
        const int half = std::min(i.phase > 0 ? T - 8 : T, need);    // a little room for the shift below
        std::vector<double> h((size_t)2 * T, 0.0);
        const double cut = (i.pass + i.stop) / 4, beta = hq::kaiserBeta(i.atten), ib = 1 / hq::bessel0(beta);
        for (int k = 1 - half; k < half; k++) {
            const double u = (double)k / half;
            h[(size_t)(k + half - 1)] = hq::sinc(cut * k) * hq::bessel0(beta * std::sqrt(1 - u * u)) * ib;
        }
        c_ = half - 1;
        if (i.phase > 0) rephase(h, i.phase);
        double s = 0; for (double v : h) s += v;
        for (double& v : h) v *= 2 / s;
        h_ = std::move(h);
    }
    // Same loudness at every frequency, another phase: the part 'phase' of the way from linear to minimum. The floor
    // 190 dB down lifts the filter's zeros off the unit circle, so the logarithm stays tame; a minimum phase filter then
    // is exactly as long as the linear one it came from.
    void rephase(std::vector<double>& h, double phase) {
        const size_t L = h.size(), N = (size_t)1 << 18, B = N / 2 + 1;
        RealFft<double> f(N);
        std::vector<double> x(N, 0.0); std::vector<std::complex<double>> X(B), P(B);
        double sum = 0; for (double v : h) sum += v;
        for (size_t k = 0; k < L; k++) x[k] = h[k] / sum;
        f.forward(x.data(), X.data());
        std::vector<double> mag(B);
        for (size_t k = 0; k < B; k++) { mag[k] = std::sqrt(power(X[k]) + 1e-19); X[k] = al::smath::log(mag[k]); }
        f.inverse(X.data(), x.data());
        for (size_t k = 1; k < N / 2; k++) { x[k] *= 2; x[N - k] = 0; }
        f.forward(x.data(), P.data());
        for (size_t k = 0; k < B; k++) X[k] = std::polar(mag[k], phase * P[k].imag());
        X[B - 1] = X[B - 1].real();
        f.inverse(X.data(), x.data());
        // low notes come out exactly on time: move the balance point of the taps onto a whole tap
        double s = 0, m = 0;
        for (size_t k = 0; k < N; k++) { const double t = k < N / 2 ? (double)k : (double)k - (double)N; s += x[k]; m += t * x[k]; }
        const double tau = m / s, whole = std::ceil(tau);
        for (size_t k = 0; k < B; k++) X[k] *= std::polar(1.0, -kTau * std::fmod((double)k * (whole - tau) / (double)N, 1.0));
        X[B - 1] = X[B - 1].real();
        f.inverse(X.data(), x.data());
        // keep the stretch of L taps that leaves the least outside (summed from the far ends in, so tiny values count)
        const int len = (int)L; auto at = [&](int k) { return x[(size_t)(k < 0 ? k + (int)N : k)]; };
        std::vector<double> left(L + 1, 0.0), right(L + 1, 0.0);   // left[i]: before tap i - len; right[i]: from tap i on
        for (int i = 1; i <= len; i++) left[(size_t)i] = left[(size_t)i - 1] + std::fabs(at(i - 1 - len));
        for (int i = len - 1; i >= 0; i--) right[(size_t)i] = right[(size_t)i + 1] + std::fabs(at(i));
        int from = 0;
        for (int a = -len; a <= 0; a++) if (left[(size_t)(a + len)] + right[(size_t)(a + len)] < left[(size_t)(from + len)] + right[(size_t)(from + len)]) from = a;
        for (int k = 0; k < len; k++) h[(size_t)k] = at(from + k);
        c_ = (int)whole - from;
    }
    HqPresetInfo info_;
    std::vector<double> h_;
    int c_ = 0;
};

// Whole files, off the audio thread. One object per thread; the work space is kept between calls.
class HqConverter {
public:
    using Progress = std::function<bool(double)>;            // gets 0..1, answers false to stop
    HqConverter(int from, int to, HqPreset preset) : from_(std::max(from, 1)), to_(std::max(to, 1)), filter_(HqFilter::get(preset)) {
        if (from_ == to_) return;
        const int64_t g = std::gcd(from_, to_); int64_t m = from_ / g, l = to_ / g;
        exact_ = smooth(m) && smooth(l) && std::max(m, l) <= 4096;
        if (!exact_) {                                       // an odd ratio: 4x first, then read between those samples
            m = 1; l = 4;
            const int64_t q = std::gcd(4 * from_, to_); num_ = 4 * from_ / q; den_ = to_ / q;
            const hq::ShortKernel k; rows_.resize((size_t)(PH + 3) * hq::kShort);
            for (int r = 0; r < PH + 3; r++) k.row((double)(r - 1) / PH, &rows_[(size_t)r * hq::kShort]);
        }
        // the filter's reach before and after a sample, in steps of m input = l output samples
        const double low = (double)std::min(from_, to_) / (double)from_, reach = 0.5 / low;
        const int64_t after = (int64_t)std::ceil(((double)filter_->taps().size() - filter_->centre()) * reach) + 2, before = (int64_t)std::ceil(filter_->centre() * reach) + 2;
        const int64_t a = (after + m - 1) / m, b = (before + m - 1) / m;
        int64_t k = 2; while (k < 3 * (a + b) || (double)(k * m) * low < 4096) k *= 2;
        m_ = m; l_ = l; skip_ = a; hop_ = k - a - b;
        nIn_ = (size_t)(k * m); nOut_ = (size_t)(k * l);
        const double lowLen = (double)nIn_ * low;            // the block's length in samples of the lower rate
        const size_t J = std::min((size_t)std::ceil(lowLen * 0.5 * filter_->info().stop) + 1, std::min(nIn_, nOut_));
        H_ = filter_->response(0.5 / lowLen, J);
        fIn_.reset(new RealFft<double>(nIn_)); fOut_.reset(new RealFft<double>(nOut_));
        x_.resize(nIn_); X_.resize(nIn_ / 2 + 1); y_.resize(nOut_); Y_.resize(nOut_ / 2 + 1);
    }
    size_t frames(size_t n) const { return (size_t)((2 * (uint64_t)n * (uint64_t)to_ + (uint64_t)from_) / (2 * (uint64_t)from_)); }
    // the filter's length counted at the higher of the two rates, for the screen
    int64_t tapCount() const { return (int64_t)filter_->info().taps * std::max(from_, to_) / std::min(from_, to_); }
    const HqFilter& filter() const { return *filter_; }

    // One channel: in[i * stride] to out[i * outStride], frames(n) samples, silence outside the input. In and Out are
    // float or double. false = progress stopped it (what is in out then is not whole).
    template <class In, class Out> bool convert(const In* in, size_t n, size_t stride, Out* out, size_t outStride = 1, const Progress& progress = nullptr) {
        const int64_t total = (int64_t)frames(n);
        if (from_ == to_) { for (size_t i = 0; i < n; i++) out[i * outStride] = (Out)in[i * stride]; return !progress || progress(1); }
        const int64_t outHop = hop_ * l_;
        int64_t done = 0;
        if (!exact_) mid_.assign((size_t)(hq::kShort + outHop), 0.0);
        for (int64_t b = exact_ ? 0 : -1; done < total; b++) {
            const int64_t at = (b * hop_ - skip_) * m_;
            for (int64_t i = 0; i < (int64_t)nIn_; i++) { const int64_t p = at + i; x_[(size_t)i] = p >= 0 && p < (int64_t)n ? (double)in[(size_t)p * stride] : 0.0; }
            block();
            const double* y = y_.data() + skip_ * l_;
            if (exact_) {
                const int64_t c = std::min(outHop, total - done);
                for (int64_t i = 0; i < c; i++) out[(size_t)(done + i) * outStride] = (Out)y[i];
                done += c;
            } else {
                // mid_ holds kShort old samples, then this block; mid_[0] is sample b * outHop - kShort at 4x
                std::copy(mid_.end() - hq::kShort, mid_.end(), mid_.begin());
                std::copy(y, y + outHop, mid_.begin() + hq::kShort);
                const int64_t base = b * outHop - hq::kShort;
                for (; done < total; done++) {
                    const int64_t t = done * num_, q = t / den_, first = q - (hq::kShort / 2 - 1) - base;
                    if (first + hq::kShort > (int64_t)mid_.size()) break;
                    out[(size_t)done * outStride] = (Out)between(mid_.data() + first, (double)(t - q * den_) / (double)den_);
                }
            }
            if (progress && !progress(total ? (double)done / (double)total : 1)) return false;
        }
        return true;
    }

private:
    static constexpr int PH = 512;
    static bool smooth(int64_t v) { for (int p : {2, 3, 5, 7}) while (v % p == 0) v /= p; return v == 1; }
    double between(const double* x, double fr) const {       // cubic across four neighbouring rows of taps
        const double p = fr * PH; const int r = std::min((int)p, PH - 1); const double t = p - r;
        const double* h = &rows_[(size_t)r * hq::kShort];
        const double a = hq::dot(x, h, hq::kShort), b = hq::dot(x, h + hq::kShort, hq::kShort), c = hq::dot(x, h + 2 * hq::kShort, hq::kShort), d = hq::dot(x, h + 3 * hq::kShort, hq::kShort);
        return -t * (t - 1) * (t - 2) / 6 * a + (t + 1) * (t - 1) * (t - 2) / 2 * b - (t + 1) * t * (t - 2) / 2 * c + (t + 1) * t * (t - 1) / 6 * d;
    }
    // x_ to y_: the spectrum, repeated above the input's Nyquist (images) and folded at the output's (aliases) as sampling
    // does, times the filter; both are gone once the filter is
    void block() {
        fIn_->forward(x_.data(), X_.data());
        std::fill(Y_.begin(), Y_.end(), std::complex<double>());
        const double g = (double)nOut_ / (double)nIn_;
        for (size_t j = 0; j < H_.size(); j++) {
            const std::complex<double> x = j <= nIn_ / 2 ? X_[j] : std::conj(X_[nIn_ - j]), h = H_[j];
            const std::complex<double> v((x.real() * h.real() - x.imag() * h.imag()) * g, (x.real() * h.imag() + x.imag() * h.real()) * g);
            if (j <= nOut_ / 2) Y_[j] += v;
            if (j >= nOut_ / 2 && j) Y_[nOut_ - j] += std::conj(v);
        }
        fOut_->inverse(Y_.data(), y_.data());
    }
    int64_t from_, to_, num_ = 1, den_ = 1, m_ = 1, l_ = 1, skip_ = 0, hop_ = 1;
    bool exact_ = true;
    std::shared_ptr<const HqFilter> filter_;
    size_t nIn_ = 0, nOut_ = 0;
    std::unique_ptr<RealFft<double>> fIn_, fOut_;
    std::vector<std::complex<double>> H_, X_, Y_;
    std::vector<double> x_, y_, rows_, mid_;
};

// The live output, one per channel. Only prepare() allocates.
class HqUpsampler {
public:
    // factor 2, 4, 8 or 16. Returns false for an unsupported factor, preset or block size.
    bool prepare(int factor, HqPreset preset, int maxBlockIn) {
        factor_ = 0; latency_ = 0;
        if ((factor != 2 && factor != 4 && factor != 8 && factor != 16) || !hqPresetInfo(preset).live || maxBlockIn < 1) return false;
        if (!filter_ || filter_->info().preset != preset) filter_ = HqFilter::get(preset);
        const auto& h = filter_->taps(); T_ = (int)h.size() / 2; up_ = factor / 2;
        if (preset == HqPreset::extreme) {
            static const auto kernel = std::make_shared<const hq::LongFir2x::Kernel>(h);
            longFir_ = std::make_unique<hq::LongFir2x>(kernel);
            a_.clear(); b_.clear(); x_.clear();
        } else {
            longFir_.reset();
            a_.resize((size_t)T_); b_.resize((size_t)T_);
            for (int k = 0; k < T_; k++) { a_[(size_t)(T_ - 1 - k)] = h[(size_t)(2 * k)]; b_[(size_t)(T_ - 1 - k)] = h[(size_t)(2 * k + 1)]; }   // oldest sample first
            x_.resize((size_t)2 * T_);
        }
        rows_.resize((size_t)up_ * hq::kShort);
        const hq::ShortKernel sk; for (int p = 0; p < up_; p++) sk.row((double)p / up_, &rows_[(size_t)p * hq::kShort]);
        reset();
        latency_ = (filter_->centre() + blockDelay() + (up_ > 1 ? hq::kShort / 2 : 0)) * up_;
        factor_ = factor;
        return true;
    }
    int factor() const { return factor_; }
    int latency() const { return latency_; }                 // output samples, the same for every block size
    int tailFrames() const { return T_ + blockDelay() / 2 + hq::kShort; }  // at the input rate
    void reset() {
        if (longFir_) longFir_->reset();
        std::fill(x_.begin(), x_.end(), 0.0); std::memset(u_, 0, sizeof u_); xAt_ = uAt_ = 0;
    }
    // n input samples (1 to maxBlockIn) to n * factor output samples; in and out must not overlap. Out is float or double.
    template <class Out> void process(const float* in, Out* out, int n) {
        if (!factor_) return;
        const int T = T_, up = up_;
        for (int i = 0; i < n; i++) {
            double y[2];
            if (longFir_) longFir_->process(in[i], y);
            else {
                // each history is kept twice so the last T samples always lie in one piece
                const double v = in[i]; x_[(size_t)xAt_] = x_[(size_t)(xAt_ + T)] = v;
                if (++xAt_ == T) xAt_ = 0;
                hq::dot2(x_.data() + xAt_, a_.data(), b_.data(), T, y[0], y[1]);
            }
            if (up == 1) { out[0] = (Out)y[0]; out[1] = (Out)y[1]; out += 2; continue; }
            for (double w : y) {
                u_[uAt_] = u_[uAt_ + hq::kShort] = w; uAt_ = (uAt_ + 1) & (hq::kShort - 1);
                const double* u = u_ + uAt_;
                *out++ = (Out)u[hq::kShort / 2 - 1];         // the first row is the sample itself
                for (int p = 1; p < up; p++) *out++ = (Out)hq::dot(u, &rows_[(size_t)p * hq::kShort], hq::kShort);
            }
        }
    }

private:
    int blockDelay() const { return longFir_ ? hq::LongFir2x::delay() : 0; }  // samples at 2x
    std::shared_ptr<const HqFilter> filter_;
    std::unique_ptr<hq::LongFir2x> longFir_;
    int factor_ = 0, up_ = 1, T_ = 0, latency_ = 0, xAt_ = 0, uAt_ = 0;
    std::vector<double> a_, b_, rows_, x_;
    double u_[2 * hq::kShort] = {};
};

}  // namespace dsp
}  // namespace al
