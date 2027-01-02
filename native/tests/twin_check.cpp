// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The spare computer (engine/thalamus/parts/twin.inc) as two programs on one computer, over its own network. The engine is compiled in
// and its device callback is called by hand in real time. The leader plays the song and live notes, then ends as asked; the follower
// must make the same samples at the same places of the song, stay silent while the leader lives, and be heard after.
//   altwincheck lead   song.json out.bin seconds stop|die|freeze|edit
//   altwincheck follow -         out.bin seconds -
//   tools/native-lab/twin_check.py runs both and judges.
#include <csignal>
#include "../engine/thalamus/engine.cpp"

struct Rec { int64_t pos, ns; uint32_t epoch, took; float peak; float made[256]; };
int main(int argc, char** argv) {
    if (argc < 6) return 2;
    const bool leads = std::string(argv[1]) == "lead";
    const double secs = atof(argv[4]); const std::string end = argv[5];
    const int port = 4297;
    thal::setSink([](const std::string&) {}, [] {});
    E.rate = 48000; E.isOpen = true; SincTable::get();   // no sound card: this program asks for the blocks
    std::atomic<bool> done{false};
    FILE* f = fopen(argv[3], "wb"); if (!f) return 2;
    std::thread card([&] {
        std::vector<float> L(128), R(128); float* o[2] = {L.data(), R.data()};
        auto next = std::chrono::steady_clock::now();
        for (long k = 0; !done.load(); k++) {
            next += std::chrono::nanoseconds(2666667); std::this_thread::sleep_until(next);
            render(nullptr, o, 2, 128);
            Rec r{}; r.pos = E.playing.load() ? twin::S.pos.load() : -1; r.ns = steadyNs(); r.epoch = twin::S.epoch.load(); r.took = twin::S.took.load();
            const uint64_t w = E.mrW.load();   // what the song made, before the follower's gate
            for (int i = 0; i < 128 && w >= 128; i++) { const size_t at = (size_t)(w - 128 + (uint64_t)i) & (Eng::MRN - 1); r.made[2 * i] = E.mrL[at]; r.made[2 * i + 1] = E.mrR[at]; }
            for (int i = 0; i < 128; i++) r.peak = std::max(r.peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
            fwrite(&r, sizeof r, 1, f);
            if (k % 64 == 0) fflush(f);
        }
    });
    auto sleep = [](double s) { std::this_thread::sleep_for(std::chrono::duration<double>(s)); };
    if (!leads) {
        if (!thal::spareFollow(true, "TWINCHECKKEY", {}, port)) { printf("the port is taken\n"); _Exit(1); }
        sleep(secs);
        const thal::SpareNow n = thal::spareNow();
        printf("follow took=%d late=%llu slips=%llu unknown=%llu\n", n.took ? 1 : 0, (unsigned long long)n.late, (unsigned long long)n.slips, (unsigned long long)E.liveUnknown.load());
        done = true; card.join(); fclose(f); fflush(stdout); thal::spareFollow(false, "", {}, port); _Exit(0);
    }
    const std::string r = thal::loadProject(argv[2]);
    if (r.compare(0, 9, "\"ok\":true") != 0) { printf("load: %s\n", r.c_str()); _Exit(1); }
    thal::spareLead("127.0.0.1", "TWINCHECKKEY", port);
    for (int i = 0; i < 500 && !thal::spareNow().joined; i++) sleep(0.01);
    if (!thal::spareNow().joined) { printf("no spare\n"); _Exit(1); }
    sleep(2.0);   // the song and its files cross, and the spare loads it
    thal::loop(true, 0, 12); thal::play(0, 0);
    const std::string track = E.graph->nodes[0].id;
    const std::string big = std::string(argv[2]) + ".big";   // an edit that makes the song a long one while it plays: sending it takes a while
    for (int k = 0; k < (int)(secs / 0.533); k++) {
        if (end == "edit" && k == (int)(secs / 0.533) / 2) { const std::string e = thal::loadProject(big.c_str()); if (e.compare(0, 9, "\"ok\":true") != 0) { printf("load: %s\n", e.c_str()); _Exit(1); } }
        thal::live(track, thal::Live::On, 48 + k % 24, 0.9f); sleep(0.24);
        thal::live(track, thal::Live::Off, 48 + k % 24, 0.f); sleep(0.2933);
    }
    printf("lead ends: %s at %lld\n", end.c_str(), (long long)steadyNs()); fflush(stdout);
    if (end == "die") { done = true; card.join(); fclose(f); _Exit(0); }   // as a crash: no goodbye
    if (end == "freeze") { fflush(f); raise(SIGSTOP); }                    // alive, connected, and no sound asked for
    thal::stop(); sleep(0.5); thal::spareLead("", "", port);               // stopped and switched off on purpose
    sleep(0.5); done = true; card.join(); fclose(f); _Exit(0);
}
