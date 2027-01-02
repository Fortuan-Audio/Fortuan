// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Outboard without a sound card (mix/outboard_hub.h, core/dev_outboard.h, instruments/outbi.cpp): two streams with clocks of their own
// that start at any moment, a cable that takes a while, and a synth that answers notes.
#include <algorithm>
#include <cstdio>
#include "../engine/core/graph.h"
#include "../engine/core/dev_outboard.h"
#include "../instruments/instrument.h"
using namespace al;
static int good = 0, bad = 0;
static void check(bool ok, const std::string& what, double v = 0) { (ok ? good : bad)++; printf("%s %s (%.4g)\n", ok ? "ok  " : "FAIL", what.c_str(), v); }
constexpr double SR = 48000; constexpr int Q = 128;

// a card: output and input callbacks of `B` frames; what the output plays arrives in the input `WAY` samples later
struct Card {
    int B, way; double start, inStart; int64_t out = 0, in = 0; std::vector<float> sent[2] = {}, ring = std::vector<float>(65536 * 8, 0.f); uint64_t w = 0; double qRead = Q;
    std::vector<float> qL = std::vector<float>(Q), qR = std::vector<float>(Q), mL, mR; unsigned rnd = 1; std::vector<double> synth[2]; std::vector<outb::Hub::Note> got;
    Card(int b, int way_, double s, double i) : B(b), way(way_), start(s), inStart(i) {}
    double late() { rnd = rnd * 1103515245u + 12345u; return ((rnd >> 16) & 255) / 255. * 3e-4; }   // a callback never runs early
    template <class Song> void run(double sec, Song&& song) {
        outb::Hub& H = outb::hub(); const int64_t end = out + (int64_t)(sec * SR);
        while (out < end) {
            const double tOut = start + (double)(out + B) / SR, tIn = inStart + (double)(in + B) / SR;
            if (tIn <= tOut) {   // the input: what left the output `way` samples before
                H.heard(w, B, (int64_t)((tIn + late()) * 1e9), SR);
                for (int i = 0; i < B; i++) for (int c = 0; c < 2; c++) {
                    const int64_t from = (int64_t)std::llround(((double)(in + i) / SR + inStart - start) * SR) - way; float v = from >= 0 && from < (int64_t)sent[c].size() ? sent[c][(size_t)from] : 0;
                    for (double t : synth[c]) { const double d = ((double)(in + i) / SR + inStart - t) * SR; if (d >= 0 && d < 400) v += (float)(.5 * std::sin(d * .4) * (1 - d / 400)); }
                    ring[((w + (uint64_t)i) % 65536) * 8 + (size_t)c] = v;
                }
                w += (uint64_t)B; in += B; continue;
            }
            H.begin(B, (int64_t)((tOut + late()) * 1e9), SR, ring.data(), 65536, 8, 2, w);
            for (int i = 0; i < B; i++) { if (qRead >= Q) { H.quantum(i, Q); song(qL.data(), qR.data()); qRead = 0; } mL.push_back(qL[(size_t)qRead]); mR.push_back(qR[(size_t)qRead]); H.put(i, (int)qRead, 1); qRead++; }
            for (int c = 0; c < 2; c++) { const float* x = H.channel(2 + c, 4, B, 0); for (int i = 0; i < B; i++) sent[c].push_back(x ? x[i] : 0.f); }
            std::vector<outb::Hub::Note> v; H.take(v); for (auto& n : v) { got.push_back(n); if ((n.b[0] & 0xf0) == 0x90) for (auto& s : synth) s.push_back((double)n.ns * 1e-9 + .0123); }   // the synth takes 12.3 ms
            out += B;
        }
    }
};
static double loudAt(const std::vector<float>& x, size_t from) { size_t b = from; for (size_t i = from; i < x.size(); i++) if (std::fabs(x[i]) > std::fabs(x[b])) b = i; return (double)b; }

int main() {
    outb::hub().make(); outb::Hub& H = outb::hub(); double first = 0;
    for (int B : {64, 128, 480, 1024}) for (int turn = 0; turn < 2; turn++) {   // twice: the streams start at other moments
        RenderContext c; c.sampleRate = SR; c.quantum = Q; c.taps = true; Card card(B, 700, 100 + B + turn * .3171, 100.0123 + B + turn * .3089);
        auto put = [&](outb::Outboard& d, double delay, double mix) { JValue j, e; std::string err; parseJson("{\"out\":\"p2\",\"in\":\"p1\",\"send\":0,\"ret\":0,\"mix\":" + std::to_string(mix) + ",\"delay\":" + std::to_string(delay) + ",\"_nbid\":\"x\"}", j, err); d.init(j); d.ready(); };
        auto d = std::make_unique<outb::Outboard>(c); put(*d, 0, 100); float z[Q] = {}, o[Q], r[Q];
        card.run(1.2, [&](float* L, float* R) { d->process(z, z, L, R, Q); });
        H.who = outb::numberOf("x"); H.trip.arm(SR, SR, -1);
        card.run(3.6, [&](float* L, float* R) { d->process(z, z, L, R, Q); });
        H.trip.disarm(); H.who = 0; const auto m = H.trip.measure();
        check(m.ok && m.found == 6 && m.spread < .03, "buffer " + std::to_string(B) + ": six chirps come back, ms", m.ms);
        if (turn) check(std::fabs(m.ms - first) < .25, "  the same way after another start, ms apart", m.ms - first); else first = m.ms;
        // with that Delay: the click through the cable stands where the dry one stands
        auto e = std::make_unique<outb::Outboard>(c); put(*e, m.ms, 100); long n = 0; const size_t from = card.mL.size();
        card.run(.6, [&](float* L, float* R) { float x[Q] = {}; if (n == 100) x[37] = 1; n++; e->process(x, x, L, R, Q); });
        const double lat = e->lookAhead(), at = loudAt(card.mL, from) - (double)from, want = 100 * Q + 37 + lat, slack = std::fmod((double)from, Q) ? Q : 0;
        check(std::fabs(at - want) <= slack + 2, "  the click is in time, samples off", at - want);
        // half dry: no comb filter, one click of full height
        auto h = std::make_unique<outb::Outboard>(c); put(*h, m.ms, 50); n = 0; const size_t f2 = card.mL.size();
        card.run(.6, [&](float* L, float* R) { float x[Q] = {}; if (n == 100) for (int i = 20; i < 40; i++) x[i] = .8f; n++; h->process(x, x, L, R, Q); });
        double top = 0; for (size_t i = f2; i < card.mL.size(); i++) top = std::max(top, (double)std::fabs(card.mL[i])); check(top > .75 && top < .85, "  half dry adds up", top);
    }
    {   // no card's thread, an export: the sound as it is
        RenderContext c; c.sampleRate = SR; c.quantum = Q; c.taps = false; outb::Outboard d(c); JValue j; std::string err; parseJson("{\"out\":\"p2\",\"in\":\"p1\",\"delay\":20,\"mix\":100}", j, err); d.init(j); d.ready();
        float x[Q], y[Q], L[Q], R[Q]; for (int i = 0; i < Q; i++) x[i] = y[i] = (float)i / Q; d.process(x, y, L, R, Q); double off = 0; for (int i = 0; i < Q; i++) off = std::max(off, (double)std::fabs(L[i] - x[i]));
        check(off == 0 && d.lookAhead() == 0, "an export has the track without the hardware", off);
    }
    {   // the synth
        Card card(256, 0, 5000, 5000.0123); auto i = inst::makeInstrument("outbi"); check(i != nullptr, "the instrument is there"); i->setLive(true); i->setText("port", "Desk"); i->setText("in", "p1"); i->setText("_nbid", "t1"); i->set("ch", 3); i->prepare(SR);
        auto play = [&](float* L, float* R) { i->process(L, R, Q); };
        card.run(1.2, play); H.who = outb::numberOf("t1"); H.notes.arm(SR); card.run(4.6, play); H.notes.disarm(); H.who = 0; const auto m = H.notes.measure();
        check(m.ok && m.found == 6 && m.spread < 1, "six notes come back, ms", m.ms);
        check(card.got.size() == 12 && card.got[0].b[0] == 0x92 && card.got[1].b[0] == 0x82 && H.portName(card.got[0].port) == "Desk", "on their channel, each one ends", (double)card.got.size());
        i->set("delay", m.ms); card.got.clear(); long n = 0; const size_t from = card.mL.size();
        card.run(.8, [&](float* L, float* R) { if (n == 50) i->noteOn(77, 48, .9); if (n == 90) i->noteOff(5, 48); n++; i->process(L, R, Q); });
        size_t on = from; while (on < card.mL.size() && std::fabs(card.mL[on]) < .05) on++;
        check(std::fabs((double)(on - from) - (50 * Q + 77 + i->latency())) < Q + 12, "a note sounds in time, samples off", (double)(on - from) - (50 * Q + 77 + i->latency()));
        check(card.got.size() == 2 && std::fabs((double)(card.got[1].ns - card.got[0].ns) * 1e-9 * SR - (40 * Q - 72)) < 20, "it is as long as in the clip, samples off", card.got.size() == 2 ? (double)(card.got[1].ns - card.got[0].ns) * 1e-9 * SR - (40 * Q - 72) : -1);
        i->noteOn(0, 59, .5);
        card.run(.02, play);
        bool filled = false;
        const int desk = H.portOf("Desk");
        card.run(.02, [&](float* L, float* R) {
            if (!filled) {
                for (int k = 0; k < 2048; ++k) H.play(H.timeOf(0), desk, 0xb2, 1, 0);
                i->noteOff(0, 59);
                filled = true;
            }
            play(L, R);
        });
        check(std::count_if(card.got.begin(), card.got.end(), [&](const auto& event) {
            return event.b[0] == 0x82 && event.b[1] == 59 && event.port == desk;
        }) == 1, "a full MIDI queue delays the release and sends it once to its original output");
        card.got.clear(); i->noteOn(0, 60, .5); card.run(.1, play); i.reset(); std::vector<outb::Hub::Note> v; H.take(v); check(v.size() == 1 && v[0].b[0] == 0x82 && v[0].b[1] == 60, "a key that is down ends when the track goes", (double)v.size());
    }
    printf("%d of %d passed\n", good, good + bad); return bad != 0;
}
