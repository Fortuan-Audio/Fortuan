// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Work that once came on the sound thread all at once: Metro far into a song, and the reverb of a device of your own while its
// time is turned. Played as the playing song is (RenderContext::taps), block by block; the longest block tells.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>
#include "../engine/mix/scene_load.h"
#include "../host/lv2_parts.h"
#include "../host/lv2_ttl.h"
using namespace al;
static int n = 0, bad = 0;
static void check(bool ok, const char* what, double v = 0) { n++; bad += !ok; printf("%s %s  %g\n", ok ? "ok  " : "FAIL", what, v); }
static std::string dir;
struct Notes : inst::Instrument {
    static std::vector<std::pair<long, int>>& log() { static std::vector<std::pair<long, int>> l; return l; }
    static long& clk() { static long c = 0; return c; }
    const std::vector<inst::ParamInfo>& params() const override { static std::vector<inst::ParamInfo> none; return none; }
    void onNoteOn(int p, double) override { log().push_back({clk(), p}); }
    void onNoteOff(int) override {}
    void onAllOff() override {}
    void renderSpan(float* L, float* R, int k) override { std::fill(L, L + k, 0.f); std::fill(R, R + k, 0.f); }
};
static std::unique_ptr<BusGraph> load(const std::string& json, bool live) {
    const std::string f = dir + "/s.json"; { std::ofstream o(f); o << json; }
    std::unique_ptr<BusGraph> g(new BusGraph()); size_t fr = 0; std::string err; SceneOpts o; o.quantum = 128; o.lenient = true; o.taps = live;
    if (!loadScene(f, *g, fr, {}, err, o)) check(false, ("load: " + err).c_str());
    return g;
}
static double play(BusGraph& g, long from, long to, std::vector<float>* out = nullptr, bool paced = false) {   // the longest block, in ms
    float l[128], r[128]; double worst = 0; auto next = std::chrono::steady_clock::now();
    for (long f = from; f < to; f += 128) {
        Notes::clk() = f; const auto t = std::chrono::steady_clock::now(); g.renderQuantum((size_t)f, l, r);
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        if (out) out->insert(out->end(), l, l + 128);
        if (paced) { next += std::chrono::microseconds(2667); std::this_thread::sleep_until(next); }
    }
    return worst;
}
int main() {
    {
        ttl::Graph good, badType;
        good.read(R"(@prefix types: <urn:types:> . <urn:plug> <urn:key> "gain"^^types:text, "level"^^<urn:types:text> .)", "descriptor.ttl");
        const auto values = good.get("urn:plug", "urn:key");
        check(good.wrong.empty() && values.size() == 2 && values[0].type == "urn:types:text" && values[1].type == "urn:types:text",
              "LV2 descriptor accepts prefixed and full datatype URIs");
        badType.read(R"(<urn:plug> <urn:key> "gain"^^"text" .)", "descriptor.ttl");
        check(!badType.wrong.empty(), "LV2 descriptor rejects a literal as a datatype");
    }
    const bool slow = std::getenv("AL_TEST_SLOW") != nullptr;
    dir = (std::filesystem::temp_directory_path() / "allatework").string(); std::filesystem::create_directories(dir);
    inst::instrumentRegistry()["nrec"] = [] { return std::unique_ptr<inst::Instrument>(new Notes()); };
    {   // three hours in, the shortest steps, a map with short ways that never starts again
        const std::string s = "{\"sr\":48000,\"bpm\":120,\"frames\":0,\"quantum\":128,\"nodes\":[{\"id\":\"a\",\"kind\":\"midi\",\"inst\":{\"preset\":\"nrec\"},\"fx\":[{\"id\":\"m\",\"type\":\"nmet\",\"on\":true,\"p\":{"
            "\"stations\":[0.1,0.28,5,0.12,0.2,7,0.14,0.2,8,0.16,0.36,10,0.18,0.38,6,0.2,0.36,3],\"lines\":[0,1,0,1,2,0,2,3,0,3,4,0,4,5,0,5,0,1,1,4,2,0,3,3],\"trains\":4,\"chg\":60,\"again\":\"never\",\"rate\":\"1/32\"}}],\"clips\":[]}],\"inputs\":{\"@master\":[{\"from\":\"a\"}]}}";
        const long at = 48000L * 3600 * 3; auto notes = [&](bool live, double& worst) { auto g = load(s, live); Notes::log().clear(); const auto t = std::chrono::steady_clock::now(); g->seek((size_t)at); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); worst = std::max(ms, play(*g, at, at + 48000 * 2, nullptr, live)); printf("     the jump itself %.2f ms\n", ms); return Notes::log(); };
        double w = 0, x = 0, worst2 = 0; const auto exact = notes(false, x), heard = notes(true, w);
        printf("     an export's longest block %.2f ms\n", x);
        check(w < 5 || slow, "Metro three hours in: the longest block (ms)", w);
        size_t miss = 0; while (miss < exact.size() && (heard.empty() || exact[miss] != heard[0])) miss++;
        {   // the marks: after a long play every jump gives the notes of a fresh start there, and a loop's start is there at once
            auto g = load(s, false), h = load(s, true); play(*g, 0, 48000L * 900); play(*h, 0, 48000L * 900); double jump = 0; bool same = true; size_t some = 0;
            for (long to : {48000L * 200, 48000L * 850, 48000L * 40, 48000L * 899, 48000L * 899, 48000L * 3000, 48000L * 512}) {
                auto one = [&](BusGraph& q) { Notes::log().clear(); const auto t = std::chrono::steady_clock::now(); q.seek((size_t)to); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); jump = std::max(jump, ms); play(q, to, to + 48000 * 2, nullptr, false); return Notes::log(); };
                auto f = load(s, false); const auto want = one(*f), a = one(*g); jump = 0; const auto b = one(*h); worst2 = std::max(worst2, jump);
                same &= a == want; if (to < 48000L * 900) same &= b == want; some += want.size();
            }
            check(same && some > 50, "after a long play, jumps and loops give the same notes as a fresh start; notes", (double)some);
            check(worst2 < 5 || slow, "the longest of those jumps (ms)", worst2);
        }
        check(!heard.empty() && miss < exact.size() && exact[miss].first - exact[0].first < 48000 * 3 / 10 && std::equal(heard.begin(), heard.end(), exact.begin() + (long)miss, exact.end()), "and then the notes of the export; silent at the start (ms)", miss < exact.size() ? (double)(exact[miss].first - exact[0].first) / 48 : -1);
    }
    {
        const std::string g0 = "\"g\":\"{\\\"b\\\":[[\\\"reverb\\\",\\\"\\\"]],\\\"w\\\":[[-1,0],[0,-2]]}\"";
        const std::string s = "{\"sr\":48000,\"bpm\":120,\"frames\":0,\"quantum\":128,\"nodes\":[{\"id\":\"a\",\"kind\":\"midi\",\"inst\":{\"preset\":\"analog\"},\"fx\":[{\"id\":\"x\",\"type\":\"xu\",\"on\":true,\"p\":{" + g0 + ",\"v\":[3]}}],"
            "\"clips\":[{\"s\":0,\"l\":16,\"off\":0,\"notes\":[{\"p\":60,\"s\":0,\"l\":16,\"v\":0.8}]}]}],\"inputs\":{\"@master\":[{\"from\":\"a\"}]}}";
        auto g = load(s, true); std::vector<float> y; play(*g, 0, 128 * 400, &y, true);
        Processor* p = nullptr; if (g->nodes[0].chain && g->nodes[0].chain->size()) p = &g->nodes[0].chain->slot(0).dev->proc();
        check(p != nullptr, "the device is there"); std::vector<double> turns; long f = 128 * 400;
        for (double v : {4.0, 5.0, 6.0, 2.0}) {
            JValue np; std::string e; parseJson("{" + g0 + ",\"v\":[" + std::to_string(v) + "]}", np, e);
            const auto t = std::chrono::steady_clock::now(); p->set(np); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
            turns.push_back(std::max(ms, play(*g, f, f + 128 * 150, &y, true))); f += 128 * 150;
        }
        // the fault was 17 ms at every turn: the second best turn tells it from another program that took the computer once
        std::sort(turns.begin(), turns.end());
        check(turns[1] < 4 || slow, "a reverb's time turned while it sounds: the longest block (ms)", turns[1]);
        double most = 0, step = 0; for (size_t i = 128 * 200 + 1; i < 128 * 399; i++) most = std::max(most, (double)std::fabs(y[i] - y[i - 1]));
        double quiet = 1e9, loud = 0; for (size_t i = 128 * 400; i + 2048 < y.size(); i += 2048) { double q = 0; for (size_t k = 0; k < 2048; k++) q += y[i + k] * y[i + k]; quiet = std::min(quiet, q); loud = std::max(loud, q); }
        for (size_t i = 128 * 399; i < y.size(); i++) step = std::max(step, (double)std::fabs(y[i] - y[i - 1]));
        check(most > 0 && step < 2 * most, "no click", step / std::max(1e-9, most)); check(quiet > 0 && loud / quiet < 30, "and the sound never falls away (loudest to quietest)", loud / std::max(1e-12, quiet));
    }
    {   // an LV2 plug-in's window that writes as fast as it is read: a block reads what was there when it began
        lv2::Pipe q; q.size(1 << 12); const int v = 7; for (int i = 0; i < 5; i++) q.put(1, 2, 4, &v);
        uint32_t a, b, k; int got = 0, x = 0; const size_t upTo = q.now(); while (got < 1000 && q.get(a, b, k, &x, upTo)) { got++; q.put(1, 2, 4, &v); }
        check(got == 5 && q.any(), "messages that come while a block reads wait for the next one", got);
    }
    printf("%d checks, %d failed\n", n, bad); return bad ? 1 : 0;
}
