// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Float to the device's own sample format (task NB-N1). Used when the device runs an integer format that the
// system does not mix (exclusive, "integer mode"): then the engine itself writes the bytes that go to the DAC.
// Rule: value * 2^(bits-1), rounded to nearest, clamped. A 24-bit sample that came from a 24-bit file goes
// through unchanged. 16-bit can be dithered (TPDF, seeded, so a test gives the same bytes twice).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace al {

struct SampleFormat {
    bool isFloat = true;
    int bits = 32;            // valid bits
    int bytes = 4;            // bytes per sample in the buffer
    bool alignedHigh = true;  // valid bits sit at the top of the container (24 in 32)
    bool bigEndian = false;
};

struct Dither {
    uint32_t s = 0x1234abcdu;
    double next() { s = s * 1664525u + 1013904223u; return (double)(s >> 8) / 16777216.0; }   // 0..1
    double tpdf() { double a = next(); double b = next(); return a - b; }                 // -1..1, triangular
};

inline float outputSample(float v) {
    if (!std::isfinite(v)) return 0.f;
    if (v > 1.f) return 1.f;
    if (v < -1.f) return -1.f;
    return v;
}

inline int32_t floatToInt(float v, int bits, Dither* d) {
    double scale = (double)((int64_t)1 << (bits - 1));
    double x = (double)v * scale;
    if (d) x += d->tpdf();
    double r = std::floor(x + 0.5);
    double hi = scale - 1, lo = -scale;
    if (r > hi) r = hi; else if (r < lo) r = lo;
    if (!std::isfinite(v)) r = 0;
    return (int32_t)r;
}

// Physical outputs only. DC, inter-channel sums and resampling can all leave peaks after the monitor limiter.
inline float outputSample(float v, float ceiling) {
    return std::isfinite(v) ? std::clamp(v, -ceiling, ceiling) : 0.f;
}

// Writes n samples of one channel into an interleaved buffer: dst points at this channel's first sample,
// stride is the size of one frame in bytes. When a physical ceiling is supplied, even rounding and dither must stay inside it.
inline void writeChannel(const float* src, int n, uint8_t* dst, int stride, const SampleFormat& f, Dither* d, float ceiling = INFINITY) {
    const bool guard = ceiling <= 1.f;
    if (f.isFloat) {
        for (int i = 0; i < n; i++) {
            const float v = outputSample(src[i], guard ? ceiling : 1.f);   // never non-finite or past full scale
            memcpy(dst + (size_t)i * stride, &v, 4);
        }
        return;
    }
    const int32_t top = ceiling < 1.f ? (int32_t)(ceiling * (double)((int64_t)1 << (f.bits - 1))) : 0;
    for (int i = 0; i < n; i++) {
        int32_t s = floatToInt(guard ? outputSample(src[i], ceiling) : src[i], f.bits, d);
        if (ceiling < 1.f) s = std::clamp(s, -top, top);
        uint32_t u = (uint32_t)s;
        int shift = f.alignedHigh ? f.bytes * 8 - f.bits : 0;
        if (shift > 0) u <<= shift;
        uint8_t* p = dst + (size_t)i * stride;
        for (int b = 0; b < f.bytes; b++) p[f.bigEndian ? f.bytes - 1 - b : b] = (uint8_t)(u >> (8 * b));
    }
}

}  // namespace al
