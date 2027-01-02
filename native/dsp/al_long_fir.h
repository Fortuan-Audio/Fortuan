// SPDX-License-Identifier: GPL-3.0-or-later
// Streaming convolution for the very long monitor filter. Input samples are zero-stuffed
// to 2x. The filter partitions are shared, while each channel owns its FFT and history.
#pragma once
#include "al_fft.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace al::dsp::hq {

class LongFir2x {
    static constexpr int kFrames = 512;                     // frames at the input rate
    static constexpr int kPartition = 2 * kFrames;          // taps and output samples at 2x
    static constexpr int kFft = 2 * kPartition;              // zero padding for linear convolution
    static constexpr int kBins = kFft / 2 + 1;
    using Bin = std::complex<double>;

public:
    class Kernel {
    public:
        explicit Kernel(const std::vector<double>& taps)
            : spectra_(((taps.size() + kPartition - 1) / kPartition) * kBins) {
            RealFft<double> fft(kFft);
            std::vector<double> block(kFft);
            for (size_t first = 0; first < taps.size(); first += kPartition) {
                std::fill(block.begin(), block.end(), 0.0);
                std::copy_n(taps.begin() + first, std::min<size_t>(kPartition, taps.size() - first), block.begin());
                fft.forward(block.data(), spectra_.data() + (first / kPartition) * kBins);
            }
        }

    private:
        friend class LongFir2x;
        std::vector<Bin> spectra_;
    };

    explicit LongFir2x(std::shared_ptr<const Kernel> kernel)
        : kernel_(std::move(kernel)), partitions_((int)(kernel_->spectra_.size() / kBins)),
          history_(kernel_->spectra_.size()), active_((size_t)partitions_) {}

    // One block to collect input, one to distribute the sum of partition products.
    static constexpr int delay() { return 2 * kPartition; }  // samples at 2x

    void reset() {
        std::fill(active_.begin(), active_.end(), false);
        std::fill_n(sum_, kBins, Bin{});
        std::fill_n(output_, kPartition, 0.0);
        std::fill_n(overlap_, kPartition, 0.0);
        frame_ = head_ = 0;
        inputActive_ = sumActive_ = false;
    }

    void process(double input, double (&out)[2]) {
        const int at = 2 * frame_;
        out[0] = output_[at];
        out[1] = output_[at + 1];
        input_[at] = std::isfinite(input) ? input : 0.0;
        inputActive_ |= input_[at] != 0.0;

        // Spread the spectral products over this block. Only the two short FFTs
        // and overlap-add happen at the boundary, even with a one-frame callback.
        const int first = frame_ * partitions_ / kFrames;
        const int end = ++frame_ * partitions_ / kFrames;
        for (int p = first; p < end; p++) {
            const int slot = (head_ + partitions_ - p) % partitions_;
            if (!active_[(size_t)slot]) continue;
            const Bin* x = history_.data() + (size_t)slot * kBins;
            const Bin* h = kernel_->spectra_.data() + (size_t)p * kBins;
            for (int k = 0; k < kBins; k++) {
                sum_[k] += Bin(x[k].real() * h[k].real() - x[k].imag() * h[k].imag(),
                               x[k].real() * h[k].imag() + x[k].imag() * h[k].real());
            }
            sumActive_ = true;
        }
        if (frame_ == kFrames) finishBlock();
    }

private:
    void finishBlock() {
        if (sumActive_) {
            fft_.inverse(sum_, time_);
            std::fill_n(sum_, kBins, Bin{});
        } else {
            std::fill_n(time_, kFft, 0.0);
        }
        for (int i = 0; i < kPartition; i++) {
            output_[i] = overlap_[i] + time_[i];
            overlap_[i] = time_[kPartition + i];
        }
        if (++head_ == partitions_) head_ = 0;
        active_[(size_t)head_] = inputActive_;
        if (inputActive_) fft_.forward(input_, history_.data() + (size_t)head_ * kBins);
        frame_ = 0;
        inputActive_ = sumActive_ = false;
    }

    std::shared_ptr<const Kernel> kernel_;
    const int partitions_;
    RealFft<double> fft_{kFft};
    std::vector<Bin> history_;
    std::vector<unsigned char> active_;
    Bin sum_[kBins] = {};
    double input_[kFft] = {}, time_[kFft] = {}, output_[kPartition] = {}, overlap_[kPartition] = {};
    int frame_ = 0, head_ = 0;
    bool inputActive_ = false, sumActive_ = false;
};

}  // namespace al::dsp::hq
