// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Outboard, the instrument (30 Dec 2026): plays a synth that stands on the desk. The track's notes, the bend and the wheels go to a MIDI
// output, each at the moment its sample plays; what the synth plays comes back from the sound card's inputs. `delay` is how long all
// of that takes (Measure: six short notes), latency() tells delay compensation, so the synth stands on the song like any other sound.
// Without the sound card's thread (an export, a freeze) there is no synth: silence (engine/mix/outboard_hub.h).
#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "instrument.h"
#include "../engine/mix/outboard_hub.h"

namespace al::inst {
namespace {
using outb::Hub;

struct Outboard : Instrument {
    const std::vector<ParamInfo>& params() const override {
        static const std::vector<ParamInfo> v = {{"ch", "Channel", "", 1, 16, 1}, {"ret", "Return", "dB", -60, 24, 0}, {"delay", "Delay", "ms", 0, 500, 0}};
        return v;
    }
    ~Outboard() override {
        const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        for (int p = 0; p < 128; p++) if (down[p].port >= 0) {
            const Held& h = down[p];
            outb::hub().bye({std::max(now, h.ns), h.port, {(uint8_t)(0x80 | h.chan), (uint8_t)p, 0}});
        }
    }
    void setText(const std::string& k, const std::string& v) override {
        if (k == "port") port = v.empty() || v == "off" ? -1 : outb::hub().portOf(v);
        else if (k == "_nbid") id = outb::numberOf(v);
        else if (k == "in") {
            int n = 0; for (size_t i = 1; i < v.size(); i++) n = v[i] >= '0' && v[i] <= '9' && n < 99 ? n * 10 + v[i] - '0' : n;
            in0 = n < 1 || v == "off" ? -1 : v[0] == 'p' ? 2 * (n - 1) : n - 1; in1 = in0 < 0 ? -1 : v[0] == 'p' ? in0 + 1 : in0;
        }
    }
    void setLive(bool on) override { live = on; if (on) outb::hub().make(); }
    bool hardware() const override { return live; }
    bool restsExact() const override { return false; }     // the synth plays on by itself
    int latency() const override { return live && in0 >= 0 ? (int)std::llround(get("delay") * .001 * sampleRate()) : 0; }
    void changed(const std::string& k) override {
        if (k == "delay") outb::hub().moved.fetch_add(1, std::memory_order_relaxed);
        else if (k == "ch") next = std::clamp((int)std::lround(get("ch")), 1, 16) - 1;
    }
    bool control(int kind, int num, double v) override {
        Hub& H = outb::hub(); if (port < 0 || !H.carries()) return false;
        auto seven = [](double x) { return (uint8_t)std::clamp((int)std::lround(x * 127), 0, 127); };
        if (kind == 2) { const int b = std::clamp((int)std::lround((v + 1) * 8192), 0, 16383); H.play(H.timeOf(at()), port, (uint8_t)(0xe0 | chan), (uint8_t)(b & 127), (uint8_t)(b >> 7)); return true; }
        if (kind == 1 && num >= 0 && num < 120 && num != 64) { H.play(H.timeOf(at()), port, (uint8_t)(0xb0 | chan), (uint8_t)num, seven(v)); return true; }   // the pedal: the engine holds the notes
        if (kind == 3) { H.play(H.timeOf(at()), port, (uint8_t)(0xd0 | chan), seven(v), 0); return true; }
        return false;
    }
    int drRead(float* o, uint32_t& s) const override { s = seq; o[0] = (float)state; o[1] = sent; o[2] = back; return seq ? 3 : 0; }

protected:
    int at() const { return tick == outb::hub().tick ? off : 0; }
    void up(int off_, int p) {
        Held& h = down[p];
        if (h.port < 0) return;
        Hub& H = outb::hub();
        if (H.play(std::max(H.timeOf(off_), h.ns), h.port, (uint8_t)(0x80 | h.chan), (uint8_t)p, 0)) {
            h = {};
            pending.reset(p);
        } else {
            pending.set(p);
        }
    }
    void key(int off_, int p, double vel) {
        Hub& H = outb::hub();
        if (p < 0 || p > 127 || !H.carries()) return;
        if (vel <= 0) { up(off_, p); return; }
        if (port < 0) return;
        if (next != chan) { ups(off_); chan = next; }
        Held& h = down[p];
        if (pending[p] || (h.port >= 0 && h.port != port)) up(off_, p);
        if (pending[p]) return;   // keep the release ahead of another strike of this key
        const auto v = (uint8_t)std::clamp((int)std::lround(vel * 127), 1, 127);
        const int64_t ns = H.timeOf(off_);
        if (H.play(ns, port, (uint8_t)(0x90 | chan), (uint8_t)p, v)) {
            h = {port, chan, ns};
            lit = (float)vel;
        }
    }
    void ups(int off_) { if (outb::hub().carries()) for (int p = 0; p < 128; p++) up(off_, p); }
    void onNoteOn(int p, double vel) override { turn(); key(off, p, vel); }
    void onNoteOff(int p) override { turn(); key(off, p, 0); }
    void onAllOff() override { turn(); ups(off); }
    void turn() { const uint32_t t = outb::hub().tick; if (tick != t) { tick = t; off = 0; } }
    void renderSpan(float* L, float* R, int n) override {
        Hub& H = outb::hub(); turn(); const bool here = live && H.carries(), hear = here && in0 >= 0 && H.hasIn(in0) && H.hasIn(in1);
        if (here && pending.any()) for (int p = 0; p < 128; p++) if (pending[p]) up(off, p);
        const bool test = here && id && H.who.load(std::memory_order_relaxed) == id && H.notes.measures();
        const double want = get("ret") <= -60 ? 0 : std::pow(10, get("ret") / 20), k = 1 - std::exp(-1 / (.01 * sampleRate()));
        if (g < 0) g = want;
        for (int i = 0; i < n; i++) { L[i] = hear ? H.back(in0, off + i) : 0.f; R[i] = hear ? H.back(in1, off + i) : 0.f; }
        if (test) {
            float x[256];
            for (int a = 0; a < n; a += 256) { const int m = std::min(256, n - a); for (int i = 0; i < m; i++) x[i] = L[a + i] + R[a + i]; H.notes.block(x, m, [&](int o, bool on) { key(off + a + o, 60, on ? .8 : 0); }); }
        }
        for (int i = 0; i < n; i++) { g += (want - g) * k; L[i] *= (float)g; R[i] *= (float)g; pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i]))); }
        off += n;
        if ((count += n) >= (int)(sampleRate() / 30)) {
            count = 0; back = pk; pk = 0; bool any = false; for (const Held& h : down) any = any || h.port >= 0; sent = any ? lit : 0; seq++;
            state = (here && port >= 0 ? 1 : 0) | (hear ? 2 : 0) | (test ? 4 : 0) | 8;
        }
    }

private:
    struct Held { int port = -1, chan = 0; int64_t ns = 0; };
    Held down[128];
    std::bitset<128> pending;
    int port = -1, chan = 0, next = 0, in0 = -1, in1 = -1, off = 0, count = 0, state = 0; uint32_t tick = 0, id = 0, seq = 0;
    bool live = false; double g = -1; float lit = 0, sent = 0, back = 0, pk = 0;
};
REGISTER_AL_INSTRUMENT("outbi", Outboard);
}  // namespace
}  // namespace al::inst
