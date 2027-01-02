// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The Grid as a note effect ('grnt', "Grid Notes"): a producer's own note effect, patched from modules. A note that comes in
// runs along the cables as a small packet (its pitch, its level, how much later it plays, how long) and becomes a note
// where it reaches Notes Out. A control cable (LFO, Dice, Velocity...) is asked for its number at the moment that note
// plays. Everything comes from the note and its place in the song, so a bounce and a start in the middle play the same;
// only "held" repeats keep a list, and those start with their key.
// The patch is built when the device is made (ready()); numbers arrive as "g<module>_<knob>" and change it live. No
// allocation in the audio thread.
#pragma once
#include <bitset>
#include "../../common/formula.h"
#include "dev_midifx.h"

namespace al {
namespace midi {

struct GridNotes : NoteFx {
    explicit GridNotes(RenderContext& c) : NoteFx(c) {}
    void ready() override { build(); }
    void set(const JValue& np) override {   // numbers only: another patch is another device
        Processor::set(np);
        for (const auto& kv : np.o) if (kv.second.t == JValue::Number) knob(kv.first, kv.second.n);
    }
    void reset() override { NoteFx::reset(); ng = 0; }
    bool busy() const override { return ng > 0 || NoteFx::busy(); }
    long memory(const Ctx& x) const override {   // everything one note can set off, one after the other
        double b = 0;
        for (const Mod& m : M) if (m.live) b += m.t == Wait ? 2 * m.p[0] : m.t == Repeat ? m.p[0] * m.p[1] : m.t == Length ? 2 * m.p[0] : 0;
        return std::lround(std::min(64.0, b) / x.bpf) + 1;
    }

 protected:
    enum T { In, Out, Transpose, Chance, Level, Length, Wait, Repeat, Key, Chord, Steps, Split, Dice, Vel, Track, Lfo, Hold, Atten, Mix, Form, kTypes };
    struct PD { const char* k; double lo, hi, def; };
    struct TD { const char* name; int nIn; bool notes; int nOut; PD p[10]; };   // notes: its first input takes a note cable
    static const TD& type(int t) {
        static const TD D[kTypes] = {
            {"nin", 0, false, 1, {}}, {"nout", 1, true, 0, {}},
            {"ntrans", 2, true, 1, {{"semi", -36, 36, 0}, {"mod", -36, 36, 12}}},
            {"nchance", 2, true, 2, {{"amt", 0, 100, 50}}},
            {"nlevel", 2, true, 1, {{"lvl", -100, 100, 0}, {"mod", -100, 100, 50}}},
            {"nlength", 2, true, 1, {{"len", .0625, 8, .25}, {"mod", -100, 100, 50}}},
            {"nwait", 2, true, 1, {{"time", 0, 4, .25}, {"mod", -100, 100, 50}}},
            {"nrepeat", 1, true, 1, {{"time", .0625, 4, .25}, {"n", 1, 16, 4}, {"fade", 0, 100, 25}, {"semi", -12, 12, 0}}},
            {"nkey", 1, true, 1, {{"root", 0, 11, 0}}},
            {"nchord", 1, true, 1, {{"a", -24, 24, 4}, {"b", -24, 24, 7}, {"c", -24, 24, 0}, {"lvl", 0, 100, 80}}},
            {"nsteps", 1, true, 1, {{"rate", .125, 4, .25}, {"n", 1, 8, 8}, {"s1", -24, 24, 0}, {"s2", -24, 24, 0}, {"s3", -24, 24, 0}, {"s4", -24, 24, 0}, {"s5", -24, 24, 0}, {"s6", -24, 24, 0}, {"s7", -24, 24, 0}, {"s8", -24, 24, 0}}},
            {"nsplit", 1, true, 2, {{"key", 0, 127, 60}}},
            {"ndice", 0, false, 1, {}}, {"vel", 0, false, 1, {}}, {"key", 0, false, 1, {{"amt", 0, 1, .5}}},
            {"lfo", 0, false, 1, {{"rate", .05, 20, 3}}}, {"sh", 0, false, 1, {{"rate", .5, 40, 8}}},
            {"atten", 1, false, 1, {{"amt", -1, 1, .5}}}, {"mix", 2, false, 1, {}},
            {"form", 2, false, 1, {{"a", 0, 10, 2}, {"b", 0, 10, 1}}}};
        return D[t];
    }
    static constexpr int kModules = 128, kGens = 64, kPackets = 64, kDeep = 24, kFeedback = 12;
    struct Mod {
        int t = -1; double p[10] = {}; bool live = false;
        std::vector<std::pair<int, int>> to[2];   // a note output's cables: module, input
        std::vector<int> cv[2];                   // the control modules on each input
        int wave = 0, scale = 0; bool held = false; Formula f;
    };
    struct Pk {   // d: frames after the moment it is worked out; held: until its key is up, d later
        int p; double v; long d, len; bool held;
        std::bitset<kModules> repeats{}; int feedback = 0;
    };
    struct Gen { int m, k; Pk x; double next, end; long shift; };  // end is -1 while waiting for key-up
    std::vector<Mod> M; Gen g[kGens]; int ng = 0, budget = 0; uint16_t songKey = 0xFFF;

    void parse() override {}
    void knob(const std::string& key, double v) {
        if (key == "kp") { songKey = ((int)v & 0xFFF) ? (uint16_t)((int)v & 0xFFF) : 0xFFF; return; }
        if (key.size() < 4 || key[0] != 'g' || key[1] < '0' || key[1] > '9' || !std::isfinite(v)) return;
        char* e = nullptr; const long i = std::strtol(key.c_str() + 1, &e, 10);
        if (*e != '_' || i < 0 || i >= (long)M.size() || M[(size_t)i].t < 0) return;
        const PD* d = type(M[(size_t)i].t).p;
        for (int k = 0; k < 10 && d[k].k; k++) if (!std::strcmp(d[k].k, e + 1)) M[(size_t)i].p[k] = std::max(d[k].lo, std::min(d[k].hi, v));
    }
    void build() {
        M.clear(); ng = 0;
        const JValue& P = p.at("g"); const JValue& ms = P["mods"];
        std::vector<std::string> ids;
        if (ms.t == JValue::Array) for (const JValue& m : ms.a) {
            if (M.size() >= kModules) break;
            Mod x; const std::string ty = m["type"].str();
            for (int t = 0; t < kTypes; t++) if (ty == type(t).name) x.t = t;
            if (x.t >= 0) for (int k = 0; k < 10 && type(x.t).p[k].k; k++) x.p[k] = type(x.t).p[k].def;
            const std::string w = m["p"]["wave"].str(), s = m["p"]["scale"].str();
            x.wave = w == "triangle" ? 1 : w == "sawtooth" ? 2 : w == "square" ? 3 : 0;
            x.scale = s == "major" ? scaleMask("major") : s == "minor" ? scaleMask("minor") : s == "five" ? scaleMask("pentmin") : s == "blues" ? scaleMask("blues") : 0;
            x.held = m["p"]["how"].str() == "held";
            if (x.t == Form) x.f.load(m["p"]["e"].t == JValue::String, m["p"]["e"].str());
            M.push_back(std::move(x)); ids.push_back(m["id"].str());
            const std::string g = "g" + std::to_string(M.size() - 1) + "_";
            for (const auto& kv : m["p"].o) if (kv.second.t == JValue::Number) knob(g + kv.first, kv.second.n);
        }
        const JValue& cs = P["cables"];
        if (cs.t == JValue::Array) for (const JValue& c : cs.a) {
            int a = -1, b = -1;
            for (size_t i = 0; i < ids.size(); i++) { if (ids[i] == c["a"].str()) a = (int)i; if (ids[i] == c["b"].str()) b = (int)i; }
            const int ao = (int)c["ao"].num(0), bi = (int)c["bi"].num(0);
            if (a < 0 || b < 0 || M[a].t < 0 || M[b].t < 0 || ao < 0 || ao >= type(M[a].t).nOut || bi < 0 || bi >= type(M[b].t).nIn) continue;
            const bool from = M[a].t == In || type(M[a].t).notes, into = type(M[b].t).notes && bi == 0;
            if (from != into) continue;   // a note does not fit a control input
            if (into) M[a].to[ao].push_back({b, bi}); else M[b].cv[bi].push_back(a);
        }
        for (Mod& m : M) m.live = m.t == Out;
        for (bool more = true; more;) {
            more = false;
            for (Mod& m : M) if (!m.live) for (auto& t : m.to) for (auto& x : t) if (M[(size_t)x.first].live && !m.live) m.live = more = true;
        }
        for (const auto& kv : p.v.o) if (kv.second.t == JValue::Number) knob(kv.first, kv.second.n);
    }

    // ---- controls: the number of a module for a note that plays at frame t
    double sum(const Mod& m, int in, long t, const Pk& x, int deep) const { double s = 0; for (int j : m.cv[in]) s += control(j, t, x, deep + 1); return s; }
    double control(int j, long t, const Pk& x, int deep) const {
        if (deep > 12) return 0;   // a loop of cables
        const Mod& m = M[(size_t)j];
        const double sec = beatAt(t) / (c.bpf * c.sr);
        switch (m.t) {
            case Dice: { NoteRnd R(4000u + (uint32_t)j, (uint32_t)x.p, tick(t)); return R.next() * 2 - 1; }
            case Vel: return x.v;
            case Track: return (x.p - 60) / 48.0 * m.p[0] * 2;
            case Lfo: {
                const double ph = sec * m.p[0] - std::floor(sec * m.p[0]);
                return m.wave == 0 ? std::sin(ph * 6.283185307179586) : m.wave == 1 ? (ph < .25 ? 4 * ph : ph < .75 ? 2 - 4 * ph : 4 * ph - 4) : m.wave == 2 ? 2 * (ph < .5 ? ph : ph - 1) : ph < .5 ? 1 : -1;
            }
            case Hold: { NoteRnd R(5000u + (uint32_t)j, 7, (uint32_t)(int64_t)std::floor(sec * m.p[0] + 1e-6)); return R.next() * 2 - 1; }
            case Atten: return sum(m, 0, t, x, deep) * m.p[0];
            case Mix: return sum(m, 0, t, x, deep) + sum(m, 1, t, x, deep);
            case Form: return m.f.run(sum(m, 0, t, x, deep), sum(m, 1, t, x, deep), m.p[0], m.p[1], 0);
            default: return 0;
        }
    }

    // ---- notes
    void out(const Mod& m, int port, long t, int k, const Pk& x, int deep) { for (auto& to : m.to[port]) into(to.first, t, k, x, deep + 1); }
    void into(int j, long t, int k, Pk x, int deep) {
        const Mod& m = M[(size_t)j];
        if (!m.live || deep > kDeep || --budget < 0) return;   // a loop of cables ends by itself
        const long at = t + x.d;   // when it plays
        switch (m.t) {
            case Out:
                if (x.held) later(at, t, x.p, x.v, x.len, k, x.d, k); else later(at, t, x.p, x.v, x.len, -1, 0, -1);
                return;
            case Transpose: x.p += (int)std::lround(m.p[0] + sum(m, 1, at, x, 0) * m.p[1]); break;
            case Chance: {
                NoteRnd R(3000u + (uint32_t)j, (uint32_t)x.p, tick(at));
                out(m, R.next() < m.p[0] / 100 + sum(m, 1, at, x, 0) ? 0 : 1, t, k, x, deep);
                return;
            }
            case Level: x.v = std::max(.01, std::min(1.0, x.v + (m.p[0] + sum(m, 1, at, x, 0) * m.p[1]) / 100)); break;
            case Length: x.held = false; x.len = std::max(ms(5), std::lround(m.p[0] * factor(m, at, x) / c.bpf)); break;
            case Wait: x.d += std::lround(m.p[0] * factor(m, at, x) / c.bpf); break;
            case Repeat: {
                const long step = frames(m.p[0]), len = std::max(1L, (long)(step * .8));
                if (m.held) {
                    // Across scheduled pulses, count only returns to a Held Repeat already visited on this path.
                    if (ng >= kGens || (x.repeats.test((size_t)j) && ++x.feedback > kFeedback)) return;
                    x.repeats.set((size_t)j);
                    Gen& q = g[ng++];
                    q.m = j; q.k = k;
                    q.x = x; q.x.d = 0;
                    q.next = (double)at;
                    q.end = x.held ? -1 : (double)at + std::max(1L, x.len);
                    q.shift = x.d;
                    return;
                }
                const Pk first = x;
                out(m, 0, t, k, x, deep);
                x.held = false; x.len = len;
                for (int i = 1; i < (int)std::lround(m.p[1]); i++) {
                    x.d = first.d + std::lround(i * m.p[0] / c.bpf); x.v *= 1 - m.p[2] / 100; x.p += (int)std::lround(m.p[3]);
                    if (x.v < .02) break;
                    out(m, 0, t, k, x, deep);
                }
                return;
            }
            case Key: x.p = m.scale ? snapScale(x.p, (uint16_t)m.scale, (int)std::lround(m.p[0])) : snapScale(x.p, songKey, 0); break;
            case Chord: {
                const Pk root = x;
                out(m, 0, t, k, x, deep);
                for (int i = 0; i < 3; i++) if (const int iv = (int)std::lround(m.p[i])) { x = root; x.p += iv; x.v *= m.p[3] / 100; if (x.v > .01) out(m, 0, t, k, x, deep); }
                return;
            }
            case Steps: {
                const long long i = (long long)std::floor(beatAt(at) / m.p[0] + 1e-4); const int n = (int)std::lround(m.p[1]);
                x.p += (int)std::lround(m.p[2 + (int)(((i % n) + n) % n)]); break;
            }
            case Split: out(m, x.p < (int)std::lround(m.p[0]) ? 0 : 1, t, k, x, deep); return;
            default: break;
        }
        out(m, 0, t, k, x, deep);
    }
    double factor(const Mod& m, long at, const Pk& x) const { return std::max(0.0, std::min(2.0, 1 + sum(m, 1, at, x, 0) * m.p[1] / 100)); }

    void keyOn(long t, int k, double v, long len) override {
        for (size_t j = 0; j < M.size(); j++) if (M[j].t == In) { budget = kPackets; out(M[j], 0, t, k, Pk{k, v, 0, len, true}, 0); }
    }
    void keyOff(long t, int k) override {
        for (int i = 0; i < ng; i++) if (g[i].k == k && g[i].end < 0) { g[i].end = (double)(t + g[i].shift); }
        release(t, k);
    }
    long nextOwn() override {
        double n = (double)kNever;
        for (int i = 0; i < ng; i++) n = std::min(n, g[i].end >= 0 && g[i].end <= g[i].next ? g[i].end : g[i].next);
        return n >= (double)kNever ? kNever : (long)std::ceil(n - 1e-6);
    }
    void own(long t) override {
        for (int i = 0; i < ng;) {
            Gen& q = g[i];
            if (q.end >= 0 && q.end <= q.next && q.end <= t + 1e-6) { q = g[--ng]; continue; }
            if (q.next <= t + 1e-6) {
                const Mod& m = M[(size_t)q.m];
                Pk x = q.x; x.held = false; x.len = std::max(1L, (long)(frames(m.p[0]) * .8));
                budget = kPackets;
                q.next += std::max(1.0, m.p[0] / c.bpf);
                q.x.p += (int)std::lround(m.p[3]); q.x.v *= 1 - m.p[2] / 100;
                if (x.v < .02 || x.p < 0 || x.p > 127) { q = g[--ng]; continue; }
                out(m, 0, t, q.k, x, 0);
            }
            i++;
        }
    }
};

}  // namespace midi
}  // namespace al
