// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include "../../dsp/al_biquad.h"
#include "../../dsp/al_roomsolve.h"
#include <array>

namespace al::np {

inline bool speakerCoherent(const room::Spot& spot) {
    return spot.ok() && spot.side.size() == 1 && spot.clear >= 18 &&
           spot.tickMatch >= 0.8 && std::fabs(spot.sway) <= 3 &&
           std::fabs(spot.lateMs - spot.tickLateMs) <= 15;
}

inline std::vector<room::Bell> fitSpeaker(const room::Spot& spot, double rate, double lo = 0, double hi = 0) {
    if (!speakerCoherent(spot) || spot.side[0].db.size() != room::kPoints ||
        spot.side[0].clean.size() != room::kPoints) return {};
    room::Options options;
    options.boost = 0;
    options.cut = 6;
    options.bass = 0;
    options.tilt = 0;
    options.align = false;
    options.from = 35;
    options.to = std::min(4000.0, room::topHz(rate) * 0.85);
    // a driver that plays a part: only well inside that part, where the microphone hears it and not its filter
    if (lo > 0) options.from = std::max(options.from, lo * 1.4);
    if (lo >= 1000) options.to = std::min(10000.0, room::topHz(rate) * 0.85);
    if (hi > 0) options.to = std::min(options.to, hi / 1.4);
    if (options.to < options.from * 1.5) return {};
    options.strength = 0.6;
    options.bells = 6;
    const auto fit = room::fit({spot}, options);
    std::vector<room::Bell> cuts;
    double left = 6;
    if (fit.ok) for (auto bell : fit.side[0].bells) {
        const double cut = std::min({left, 3.0, -bell.db});
        if (!(cut >= 0.1) || !std::isfinite(bell.hz) || !std::isfinite(bell.q)) continue;
        const int point = std::clamp((int)std::lround(room::pointOf(bell.hz)), 0, room::kPoints - 1);
        if (spot.side[0].clean[(size_t)point] < 18) continue;
        bell.db = -cut;
        cuts.push_back(bell);
        left -= cut;
    }
    return cuts;
}

template <size_t Outputs> class SpeakerEq {
public:
    static constexpr int Bells = 6;
    struct Curve {
        uint64_t owner = 0, revision = 0;
        int count = 0;
        std::array<dsp::Biquad, Bells> bell;
    };
    struct Plan {
        double rate = 0;
        bool cuts = false;
        std::array<Curve, Outputs> out;
        int from = -1, to = -1;
        double hz = 0;
        dsp::Biquad low;
    };

    struct Route { int from = -1, to = -1; };

    Route prepare(const Plan& p, double rate, bool hardBypass, bool bypass) {
        if (rate != stateRate || hardBypass || p.rate != rate) {
            reset();
            stateRate = rate;
        }
        if (hardBypass || p.rate != rate || rate <= 0) return {};
        if (bass.route.from >= 0 &&
            (bass.source != p.out[(size_t)bass.route.from].owner ||
             bass.destination != p.out[(size_t)bass.route.to].owner)) bass = {};
        const bool same = bass.route.from == p.from && bass.route.to == p.to && bass.hz == p.hz;
        retiring = bypass || !same;
        if (!same && bass.mix == 0) {
            bass = {};
            if (!bypass && p.from >= 0) {
                bass.route = {p.from, p.to};
                bass.source = p.out[(size_t)p.from].owner;
                bass.destination = p.out[(size_t)p.to].owner;
                bass.hz = p.hz;
                bass.lowFrom = bass.lowTo = p.low;
                retiring = false;
            }
        }
        return bass.route;
    }

    template <class Row> void process(const Plan& p, Row row, const float* aligned, int n, bool bypass, float ceiling) {
        if (!running && (bypass || (!p.cuts && bass.route.from < 0))) return;
        running = false;
        const float step = (float)(1 / (0.25 * p.rate));
        if (bass.route.from >= 0) {
            running = true;
            float* from = row(bass.route.from);
            float* to = row(bass.route.to);
            for (int i = 0; i < n; ++i) {
                bass.mix = std::clamp(bass.mix + (retiring ? -step : step), 0.f, 1.f);
                const double lowFrom = bass.lowFrom.run(from[i]);
                const double lowTo = bass.lowTo.run(aligned ? aligned[i] : from[i]);
                from[i] -= (float)(lowFrom * bass.mix * 0.5);
                to[i] += (float)(lowTo * bass.mix * 0.5);
            }
            bass.lowFrom.flushState();
            bass.lowTo.flushState();
        }
        const float delta = bypass ? -step : step;
        const float nextMix = std::clamp(mix + n * delta, 0.f, 1.f);
        for (size_t c = 0; c < Outputs; ++c) {
            Filter& f = filters[c];
            const Curve& curve = p.out[c];
            if (f.now.owner != curve.owner) f = {};
            if (f.fade == 0 && (f.now.revision != curve.revision || f.now.owner != curve.owner)) {
                if (f.now.count || curve.count) { f.old = f.now; f.fade = 1; }
                f.now = curve;
            }
            const bool transfer = (int)c == bass.route.from || (int)c == bass.route.to;
            if (!f.now.count && !f.fade && !transfer) continue;
            running = true;
            float* x = row((int)c);
            for (int i = 0; i < n; ++i) {
                const double dry = x[i], wet = apply(f.now, dry);
                const double y = f.fade > 0 ? wet + (apply(f.old, dry) - wet) * f.fade : wet;
                const float w = mix == 1 && nextMix == 1 ? 1.f : std::clamp(mix + (i + 1) * delta, 0.f, 1.f);
                const float cut = std::clamp((float)y, -ceiling, ceiling);
                x[i] = w == 1 ? cut : (float)(dry + (cut - dry) * w);
                f.fade = std::max(0.f, f.fade - step);
            }
            for (int i = 0; i < f.now.count; ++i) f.now.bell[(size_t)i].flushState();
            for (int i = 0; f.fade && i < f.old.count; ++i) f.old.bell[(size_t)i].flushState();
        }
        mix = nextMix;
        if (bypass && mix == 0 && bass.mix == 0) reset();
    }

private:
    void reset() {
        if (running) for (auto& f : filters) f = {};
        bass = {};
        running = false;
        mix = 1;
    }
    static double apply(Curve& curve, double x) {
        for (int i = 0; i < curve.count; ++i) x = curve.bell[(size_t)i].run(x);
        return x;
    }
    struct Filter { Curve now, old; float fade = 0; };
    struct Bass {
        Route route;
        uint64_t source = 0, destination = 0;
        double hz = 0;
        float mix = 0;
        dsp::Biquad lowFrom, lowTo;
    };
    std::array<Filter, Outputs> filters;
    Bass bass;
    bool running = false, retiring = false;
    float mix = 1;
    double stateRate = 0;
};

}  // namespace al::np
