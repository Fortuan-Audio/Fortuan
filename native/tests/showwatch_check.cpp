// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The microphone that listens along (dsp/al_showwatch.h) in a made-up hall: speakers with a room behind them, people who talk and sing.
// No real microphone yet: what only a real one can show is listed in docs/native-ui/listening-mic.md.
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <random>
#include <string>

#include "../dsp/al_biquad.h"
#include "../dsp/al_showwatch.h"

using namespace al::show;
namespace {
int bad = 0;
void check(bool ok, const char* what, double a = 0, double b = 0) { std::printf("%s %s  %.3g %.3g\n", ok ? "ok  " : "FAIL", what, a, b); bad += !ok; }
constexpr double kRate = 48000;

struct Hall {
    std::mt19937 rnd{7}; std::normal_distribution<float> N{0, 1};
    std::vector<float> hl, hr, past[2]; size_t at = 0; double late = .018;
    al::dsp::Biquad shelf[2], pinkL, pinkR, crowd[2]; double beat = 0, tone = 0; double treble = 0, gain = 1, people = 0, voice = 0, sing = 0; bool plays = true;
    Hall() { make(); pinkL = pinkR = al::dsp::Biquad::lowpass(900, .5, kRate); crowd[0] = al::dsp::Biquad::lowpass(1500, .6, kRate); set(0); }
    void make() {                                                  // the direct sound and a tail of half a second, thinned out so that it is quick
        hl.assign(600, 0); hr.assign(600, 0); hl[0] = .5f; hr[14] = .5f;
        taps.clear(); for (int i = 0; i < 260; i++) { const double t = .004 + .45 * std::pow((double)i / 260, 1.2); taps.push_back({(size_t)(t * kRate), .16f * (float)std::exp(-t * 9) * N(rnd), .16f * (float)std::exp(-t * 9) * N(rnd)}); }
        for (auto& p : past) p.assign(1 << 17, 0.f);
    }
    const std::vector<float>* songs = nullptr; float song = 1;
    struct Tap { size_t d; float l, r; }; std::vector<Tap> taps;
    void set(double db) { treble = db; shelf[0] = al::dsp::Biquad::trueBell(5000, .5, db == 0 ? -.001 : db, kRate); }
    void run(Listener& w, double seconds, Heard* out = nullptr) {
        const size_t M = past[0].size() - 1, block = (size_t)(kRate / 4); std::vector<float> l(block), r(block), m(block);
        for (int b = 0; b < (int)(seconds * 4); b++) {
            for (size_t i = 0; i < block; i++) {
                // a song: soft noise, drums, a bass, a bit different left and right
                const double t = (double)at / kRate, q = std::fmod(t, .5); float x = 0, y = 0;
                if (songs) {                                       // real songs, one after the other (soak)
                    const size_t k = at % (songs->size() / 2); x = (*songs)[2 * k] * song; y = (*songs)[2 * k + 1] * song;
                } else if (plays) {
                    const float hit = (float)std::exp(-q * 14), a = N(rnd), c = N(rnd), d = N(rnd);
                    const float bass = (float)(.12 * std::sin(2 * M_PI * (55 + 20 * std::floor(std::fmod(t, 4))) * t) + .05 * std::sin(2 * M_PI * 110 * t));
                    x = (float)pinkL.run(a * .16f + c * .05f) + a * .012f + hit * d * .09f + bass; y = (float)pinkR.run(a * .16f - c * .05f) + a * .012f + hit * d * .09f + bass;
                }
                past[0][at & M] = x; past[1][at & M] = y; l[i] = x; r[i] = y;
                const size_t L0 = (size_t)(late * kRate); double v = 0;
                const auto p = [&](int c, size_t back) { return past[c][(at - back) & M]; };
                v = .5 * p(0, L0) + .45 * p(1, L0 + 14); for (const Tap& k : taps) v += k.l * p(0, L0 + k.d) + k.r * p(1, L0 + k.d);
                v = shelf[0].run(v) * gain;
                const float talk = (float)crowd[0].run(N(rnd)) * (float)(people * (.6 + .4 * std::sin(t * 9)));
                v += talk + sing * .2 * std::sin(2 * M_PI * 220 * t + 3 * std::sin(2 * M_PI * 5 * t)) + .0005 * N(rnd);
                m[i] = (float)v; at++;
            }
            w.feed(l.data(), r.data(), m.data(), block); if ((b & 3) == 3) { const Heard h = w.look(); if (out) *out = h; if (each) each(h); }
        }
    }
    std::function<void(const Heard&)> each;
};
}  // namespace

// Songs for a long evening with nothing wrong: how often does it warn for nothing? Then with something wrong: does it say so?
//   alshowwatchcheck soak SONGS.f32 MINUTES SEED     (48 kHz, stereo, 32-bit float without a header)
int soak(const char* path, double minutes, unsigned seed) {
    std::vector<float> v; if (FILE* f = std::fopen(path, "rb")) { float b[4096]; size_t n; while ((n = std::fread(b, 4, 4096, f)) > 0) v.insert(v.end(), b, b + n); std::fclose(f); }
    if (v.size() < 96000 * 30) { std::printf("no songs\n"); return 1; }
    std::mt19937 g(seed); std::uniform_real_distribution<double> U(0, 1); Hall hall; hall.rnd.seed(seed); hall.make(); hall.taps.resize(90); hall.songs = &v; hall.at = (size_t)(U(g) * (double)v.size() / 2);
    Listener w(kRate); Heard h; Check c; Watchman man; Learner learner; std::vector<Warning> fresh; int came = 0, looked = 0, compared = 0, moved = 0;
    hall.people = .002; hall.run(w, 25, &h);
    for (int k = 0; k < 20 && h.state != Heard::Watching; k++) hall.run(w, 5, &h);
    c.ok = true; for (int b = 0; b < kBands; b++) c.level[b] = h.level[b], c.sure[b] = h.sure[b];
    w.forgetMoved(); std::string what;
    hall.each = [&](const Heard& q) { const Differs d = differs(q, c); looked++; compared += d.ok; const bool calm = man.look(d, 1, &fresh).empty(); learner.look(c, q, d, calm && !q.moved, 1); for (auto& f : fresh) { came++; char t[80]; std::snprintf(t, sizeof t, " %s %.1f at %d min", f.id.c_str(), f.db, looked / 60); what += t; } if (q.moved) moved++, w.forgetMoved(); };
    for (double at = 0; at < minutes * 60; at += 20) {             // every 20 seconds something else: how loud the song is, how loud the people are
        hall.song = (float)std::pow(10, -12 * U(g) / 20); hall.people = .1 * std::pow(U(g), 3); hall.sing = U(g) < .1 ? .1 : 0; hall.run(w, 20, &h);
    }
    const int falsely = came; std::printf("nothing wrong, %.0f minutes: %d warnings%s. Compared %.0f %% of the time, thought it was moved %d times\n", minutes, falsely, what.c_str(), 100. * compared / std::max(1, looked), moved);
    hall.people = .01; hall.sing = 0; hall.song = .7f; int found = 0;
    for (int k = 0; k < 2; k++) { man.reset(); what.clear(); if (k) hall.set(0), hall.gain = .5; else hall.set(-9); hall.run(w, 180, &h); const bool right = what.find(k ? "level" : "treble") != std::string::npos; found += right; std::printf("%s: %s%s\n", k ? "6 dB quieter" : "treble 9 dB down", right ? "said" : "MISSED", what.c_str()); }
    hall.gain = 1; hall.run(w, 30); man.reset(); what.clear(); moved = 0; hall.late = .024; hall.run(w, 60, &h);
    std::printf("moved by 2 m: %s%s\n", moved ? "noticed" : "MISSED", what.c_str());
    return falsely > 0 || found < 2 || !moved;
}

int main(int argc, char** argv) {
    if (argc > 4 && std::string(argv[1]) == "soak") return soak(argv[2], std::atof(argv[3]), (unsigned)std::atoi(argv[4]));
    Hall hall; Listener w(kRate); Heard h; Check c; Watchman man; std::vector<Warning> fresh, now; int came = 0; std::string last;
    hall.plays = false; hall.people = .02; hall.run(w, 5, &h);
    check(h.state == Heard::Silent, "nothing plays: it says so", h.state);
    hall.plays = true; hall.people = .002; hall.run(w, 16, &h);
    check(h.state == Heard::Watching && std::fabs(h.lateMs - 18) < .5, "it finds when the sound arrives (18 ms)", h.state, h.lateMs);
    int sure = 0; for (bool b : h.sure) sure += b; check(sure >= 15 && h.share > .6, "most bands are sure, in a hall with an echo", sure, h.share);
    c.ok = true; for (int b = 0; b < kBands; b++) c.level[b] = h.level[b], c.sure[b] = h.sure[b];
    h.moved = false; w.forgetMoved();
    hall.each = [&](const Heard& q) { now = man.look(differs(q, c), 1, &fresh); for (auto& f : fresh) { came++; last = f.id; } };
    hall.run(w, 30, &h); Differs d = differs(h, c); double most = 0; for (int b = 0; b < kBands; b++) if (d.sure[b]) most = std::max(most, std::fabs(d.off[b]));
    check(came == 0 && d.ok && std::fabs(d.level) < 1 && most < 3, "the same again: no warning, and hardly a difference (dB)", d.level, most);
    hall.people = .03; hall.run(w, 30, &h); d = differs(h, c);
    check(came == 0 && std::fabs(d.level) < 1.5, "people come in and talk: that is not the speakers", d.level, h.share);
    hall.sing = .5; hall.run(w, 25, &h); check(came == 0, "they sing along on one note: still no warning", came, h.share); hall.sing = 0;
    hall.set(-9); hall.run(w, 45, &h); d = differs(h, c);
    check(came == 1 && last == "treble" && now.size() == 1 && now[0].db < -4, "the treble goes (a full hall, or a dead tweeter): one warning, the right one", came, now.empty() ? 0 : now[0].db);
    hall.set(0); hall.run(w, 40, &h); check(now.empty(), "it comes back: the warning goes", (double)now.size());
    hall.gain = .5; came = 0; hall.run(w, 40, &h); check(came >= 1 && last == "level" && now.size() == 1 && std::fabs(now[0].db + 6) < 1.5, "everything 6 dB quieter: said as one thing", came, now.empty() ? 0 : now[0].db); hall.gain = 1; hall.run(w, 30);
    came = 0; man.reset(); hall.people = 2.5; hall.run(w, 30, &h); check(came == 0 && h.state == Heard::Unsure, "a crowd far louder than the music: it holds back", h.state, h.share); hall.people = .002; hall.run(w, 15);
    w.forgetMoved(); hall.late = .027; came = 0; hall.run(w, 30, &h); check(came == 0 && h.moved && std::fabs(h.lateMs - 27) < .5, "the microphone was moved by 3 m: it notices", h.moved, h.lateMs);
    w.gap(); hall.run(w, 8, &h); check(h.state == Heard::Watching && std::fabs(h.lateMs - 27) < .5, "after a gap it finds its place again", h.state, h.lateMs);
    std::printf("%d failed\n", bad); return bad != 0;
}
