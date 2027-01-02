// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Plug-ins kept apart, checked and timed on every system: al-apart-check <Fortuan Trouble.clap> [time] [quick] [nowindows]
//  al-apart-check <a VST3 with ARA> ara: see aracheck.inc
//  - every kind of trouble the test effect makes stays in its own process, and it can be loaded again in place;
//  - its window (Mac, Windows) opens over there, takes places and sizes, and goes when it crashes;
//  - "time": what a block costs inside and apart, for one plug-in and for many, at 64 to 512 frames, in real time.
#include "../../engine/plug/apart.h"
#include "../../engine/plug/ara_link.h"
#include "../../engine/plug/apart_sys.h"
#include "../../engine/plug/plug_hooks.h"
#include "../../engine/plug/plug_ui.h"
#include "../../engine/plug/vst3_nodes.h"
#include "../../host/live_tools.h"
#include "../../host/lv2_parts.h"
#include "../../host/plugin_api.h"
#include "../../common/json.h"
#include "../../common/coreaudio.h"
#ifdef __APPLE__
#include <algorithm>
#include <CoreAudio/CoreAudio.h>
#endif
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <vector>
#ifdef _WIN32
#include <psapi.h>
#else
#include <csignal>
#endif
using namespace al;
namespace {
int bad = 0;
bool need(bool ok, const std::string& w) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", w.c_str()); std::fflush(stdout); bad += !ok; return ok; }
void rest(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
double ms(int64_t from) { return (double)((int64_t)nowNs() - from) / 1e6; }
constexpr int kN = 128;
void lv2StateDepth() {
    const auto& ids = lv2::Ids::get();
    const auto stateWithTuples = [&](unsigned depth) {
        std::vector<uint32_t> body;
        for (unsigned i = depth; i > 0; --i) {
            body.push_back((i - 1) * 8);
            body.push_back(ids.Tuple);
        }
        lv2::Value value;
        value.key = lv2::mapUri("urn:fortuan:test:tuples");
        value.type = ids.Tuple;
        lv2::setBody(value, body.data(), body.size() * sizeof(uint32_t));
        lv2::Settings result;
        result.values.push_back(std::move(value));
        return result;
    };
    const auto normal = stateWithTuples(3).pack();
    lv2::Settings reopened;
    need(!normal.empty() && reopened.unpack(normal.data(), normal.size()) && reopened.values.size() == 1,
         "nested LV2 state round-trips");
    need(stateWithTuples(201).pack().empty(), "LV2 state beyond the nesting limit is refused");
}

struct Sound {
    std::vector<float> l, r, a, b; float *out[2]; const float* in[2]; ProcessContext c;
    explicit Sound(int n) : l(n, .25f), r(n, .25f), a(n), b(n) { out[0] = a.data(); out[1] = b.data(); in[0] = l.data(); in[1] = r.data(); }
    bool block(PluginInstance& p, int n) { const bool ok = p.process(in, 2, out, 2, n, nullptr, 0, c) && plugSane(out, 2, n); c.samplePos += n; return ok; }
};

void troubleAt(const char* where) {   // for the processes that start from here on
#ifdef _WIN32
    _putenv_s("FORTUAN_TROUBLE_AT", where);
#else
    if (*where) setenv("FORTUAN_TROUBLE_AT", where, 1); else unsetenv("FORTUAN_TROUBLE_AT");
#endif
}
// before the first block: while its file is looked at, while it is made and switched on; and one that answers nonsense
void early(const PluginInfo& info, const std::string& self) {
    auto scan = [&](const char* where, int secs) { troubleAt(where); const int64_t t0 = (int64_t)nowNs(); ScanResult r = scanOutOfProcess(self, info.path, secs); char s[200]; std::snprintf(s, sizeof s, "%s: %.0f ms, %s", *where ? where : "well again", ms(t0), r.error.c_str()); return std::make_pair(r, std::string(s)); };
    { auto [r, s] = scan("scan-crash", 20); need(!r.ok && r.crashed && r.plugins.empty(), s); }
    { auto [r, s] = scan("scan-hang", 2); need(!r.ok && r.timedOut && r.plugins.empty() && r.seconds < 6, s); }
    { auto [r, s] = scan("scan-no", 20); need(!r.ok && !r.crashed && !r.timedOut && !r.error.empty(), s); }
    { auto [r, s] = scan("", 20); need(r.ok && r.plugins.size() == 1, s); }
    Sound s(kN);
    for (const char* where : {"make-crash", "init-crash", "init-no", "on-crash", "on-no", "start-no", "block-no"}) {
        troubleAt(where); std::string err; std::shared_ptr<PluginInstance> p; bool set = false, sound = false; const int64_t t0 = (int64_t)nowNs();
        plugUiSync([&] { p = apartCreate(info, "Trouble", err); set = p && p->prepare(48000, 512, false, err); });
        if (set) for (int i = 0; i < 20; i++) sound |= s.block(*p, kN);
        const std::string w = where; const bool made = w[0] == 'o' || w[0] == 's' || w[0] == 'b', on = w == "start-no" || w == "block-no"; const double took = ms(t0);
        char line[200]; std::snprintf(line, sizeof line, "%s: no sound, said in %.0f ms (%s)", where, took, err.empty() && p ? p->runState().why.c_str() : err.c_str());
        need((bool)p == made && set == on && !sound && took < 5000 && (on || !err.empty()), line);
        plugUiSync([&] { p.reset(); });
    }
    troubleAt("odd"); std::string err; std::shared_ptr<PluginInstance> p; bool set = false, sane = true;
    plugUiSync([&] { p = apartCreate(info, "Trouble", err); set = p && p->prepare(48000, 512, false, err); });
    if (need(set, "odd: loaded " + err)) {
        bool sound = true; for (int i = 0; i < 100; i++) { sound &= s.block(*p, kN); if (i == 20) for (uint32_t k = 5; k < 8; k++) { p->setParam(k, .7); ModVal m; m.id = k; m.amount = .5; p->modulate(m); } }
        plugUiSync([&] {
            for (auto& i : p->params()) { const double v = p->getParam(i.id); sane &= v >= 0 && v <= 1 && i.defaultValue >= 0 && i.defaultValue <= 1 && i.steps >= 0 && i.name.size() < 1100; p->paramText(i.id, v); }
            sane &= p->params().size() == 7; p->takeTouchedParams();
        });
        need(sound && !p->dead(), "odd: it sounds, whatever it says beside that");
        need(sane, "odd: every knob has a place between 0 and 1");
        need(p->latencySamples() == 0, "odd: a delay of hours is none (" + std::to_string(p->latencySamples()) + ")");
    }
    plugUiSync([&] { p.reset(); }); troubleAt("");
    need(apartJson() == "[]", "no process is left of these");
}

void trouble(const PluginInfo& info, bool all) {
    std::string err; std::shared_ptr<PluginInstance> p, other;
    plugUiSync([&] { p = apartCreate(info, "Trouble", err); other = apartCreate(info, "Another maker", err); });
    if (!need(p && other, "loaded in two processes " + err)) return;
    plugUiSync([&] { need(p->prepare(48000, 512, false, err) && other->prepare(48000, 512, false, err), "set up " + err); });
    Sound s(kN), t(kN);
    need(s.block(*p, kN) && std::fabs(s.a[5] - .25f) < 1e-6f, "sound goes through");
    p->setParam(2, .5); rest(100); s.block(*p, kN); s.block(*p, kN);
    need(std::fabs(s.a[5] - .125f) < 1e-4f, "a dial works");
    std::vector<uint8_t> quiet; plugUiSync([&] { need(p->getState(quiet), "its settings are read"); });
    std::atomic<int> told{0};
    plugUiSync([&] { p->setEventSink([&](uint32_t k, uint32_t) { if (k == evCrashed) ++told; }); });
    const char* what[] = {"", "crash in the audio thread", "hang in the audio thread", "", "", "crash on the main thread", "hang on the main thread", "end of its program"};
    for (int k : {1, 2, 5, 6, 7}) {
        if (!all && (k == 2 || k == 6)) continue;
        told = 0; const int64_t t0 = (int64_t)nowNs(); double longest = 0; int fine = 0, blocks = 0;
        p->setParam(1, k / 7.0);
        if (k == 6) { std::thread ask([p] { rest(300); p->paramText(1, 0); }); ask.detach(); }   // whoever asks it something notices
        while (!p->dead() && ms(t0) < 15000) {
            const int64_t a = (int64_t)nowNs(); s.block(*p, kN); longest = std::max(longest, ms(a));
            fine += t.block(*other, kN) && std::fabs(t.a[5] - .25f) < 1e-6f; ++blocks; rest(2);
        }
        char line[200]; std::snprintf(line, sizeof line, "%s: noticed after %.0f ms, the longest block %.1f ms, the other maker's sounded in %d of %d blocks", what[k], ms(t0), longest, fine, blocks);
        need(p->dead() && fine == blocks && longest < 60, line);
        for (int i = 0; i < 100 && !told; i++) rest(5);
        need(told == 1 && !s.block(*p, kN) && p->stuck(), "it says so, once (" + p->runState().why + ")");
        const int64_t t1 = (int64_t)nowNs(); bool back = false;
        plugUiSync([&] { back = p->revive(quiet, err); });
        std::snprintf(line, sizeof line, "loaded again in %.0f ms", ms(t1)); need(back, line + err);
        s.block(*p, kN); need(s.block(*p, kN) && std::fabs(s.a[5] - .125f) < 1e-4f, "with its settings");
    }
    for (int k : {3, 4}) {
        p->setParam(1, k / 7.0); rest(150); s.block(*p, kN);
        need(!s.block(*p, kN) && !p->dead(), k == 3 ? "numbers that are none do not come through" : "sound that is far too loud does not come through");
        p->setParam(1, 0); rest(150); s.block(*p, kN); s.block(*p, kN);
        need(std::fabs(s.a[5] - .125f) < 1e-4f, "and it sounds again after");
    }
    {   // one that stops to think for 30 ms now and then, in a song whose blocks last 2.7 ms
        p->setParam(3, .3); rest(150); s.block(*p, kN);
        int lost = 0;   // blocks whose notes it neither has nor gets later
        int over = 0; double lazy = 0;   // over: blocks that were held up; lazy: how late this computer woke this thread by itself, without any plug-in
        auto play = [&](bool due, int count, double& longest, int& gone) {
            longest = 0; gone = 0; over = 0; lazy = 0; int64_t at = (int64_t)nowNs();
            for (int i = 0; i < count; i++) {
                if (due) apartDue() = at + 1900000;
                const int64_t a = (int64_t)nowNs(); const bool ok = s.block(*p, kN); gone += !ok; lost += !p->tookNotes(); longest = std::max(longest, ms(a)); over += ms(a) > 5; apartDue() = 0;
                at += 2666667; const int64_t left = at - (int64_t)nowNs(); if (left > 0) std::this_thread::sleep_for(std::chrono::nanoseconds(left)), lazy = std::max(lazy, ms(at)); else at = (int64_t)nowNs();
            }
        };
        double longest; int gone; char line[200];
        play(false, 200, longest, gone); std::snprintf(line, sizeof line, "a slow one, nobody says how long there is: the longest block %.1f ms, left out of %d", longest, gone); need(longest > 20, line);
        play(true, 400, longest, gone); std::snprintf(line, sizeof line, "a slow one in a song: the longest block %.1f ms, left out of %d of 400, %d held up; this computer itself was up to %.1f ms late", longest, gone, over, lazy);
        // (a hosted machine sometimes takes the processor away for 20 ms: that is one block. A wait that does not end in time holds up each of the ten or more)
        need((longest < 12 || over < 3) && gone > 20 && gone < 250 && !p->dead(), line); need(!lost, "and it gets every note, once");
        s.c.offline = true; play(false, 100, longest, gone); s.c.offline = false; need(!gone && longest > 20, "an export waits for it");
        p->setParam(3, 0); rest(150); s.block(*p, kN); rest(50); s.block(*p, kN); need(s.block(*p, kN) && std::fabs(s.a[5] - .125f) < 1e-4f, "and it sounds again after");
    }
    const std::string poison = "ALCPcrash"; bool took = true;
    plugUiSync([&] { took = p->setState(std::vector<uint8_t>(poison.begin(), poison.end())); });
    for (int i = 0; i < 200 && !p->dead(); i++) rest(5);
    need(!took && p->dead(), "broken settings end its process alone");
    plugUiSync([&] { need(!p->revive(std::vector<uint8_t>(poison.begin(), poison.end()), err), "and with them it does not come back (" + err + ")"); });
    const std::vector<uint8_t> refused{'A', 'L', 'C', 'P', 'n', 'o', 'p', 'e'};   // the CLAP stream is too short for the test plug-in
    bool back = false;
    plugUiSync([&] { back = p->revive(refused, err); });
    need(!back && p->dead() && err.find("refused") != std::string::npos, "refused settings leave the plug-in down (" + err + ")");
    need(!s.block(*p, kN), "no sound from a replacement with default settings");
    plugUiSync([&] { back = p->revive(quiet, err); });
    s.block(*p, kN);
    need(back && !p->dead() && s.block(*p, kN) && std::fabs(s.a[5] - .125f) < 1e-4f, "a retry with valid settings restores its saved level");
    plugUiSync([&] { p.reset(); other.reset(); });
    need(apartJson() == "[]", "no process is left");
    {   // taken away while they call the app without a break: once a call came to one that was half gone (31 Dec 2026)
        std::atomic<int> calls{0}, lost{0}; int made = 0; const int n = 150;
        plugUiSync([&] { other = apartCreate(info, "Trouble", err); });   // keeps the process
        for (int i = 0; i < n; i++) {
            plugUiSync([&] { p = apartCreate(info, "Trouble", err); if (p && p->prepare(48000, 512, false, err)) { ++made; p->setEventSink([&, live = std::make_shared<int>(1)](uint32_t, uint32_t) { ++calls; rest(1); lost += *live != 1; }); p->setParam(4, 1); } });
            const int had = calls; for (int k = 0; k < 40 && calls < had + 3; k++) { if (p) s.block(*p, kN); rest(1); }
            plugUiSync([&] { p.reset(); });
        }
        plugUiSync([&] { other.reset(); });
        need(made == n && calls > n && !lost, std::to_string(n) + " taken away while they call the app (" + std::to_string(calls) + " calls)");
    }
    // two of one maker: whose doing it was, and one that ends often in a process of its own
    std::shared_ptr<PluginInstance> a, b; bool set = false;
    plugUiSync([&] { a = apartCreate(info, "One maker", err); b = apartCreate(info, "One maker", err); set = a && b && a->prepare(48000, 512, false, err) && b->prepare(48000, 512, false, err); });
    need(set && apartPids().size() == 1, "two of one maker share a process " + err);
    a->setParam(1, 1 / 7.0);
    for (int i = 0; i < 500 && !a->dead(); i++) { s.block(*a, kN); if (!a->dead()) t.block(*b, kN); rest(2); }
    rest(50);
    need(a->dead() && b->dead() && a->runState().mine && !b->runState().mine, "both end, and it is known which one did it");
    plugUiSync([&] { set = a->revive({}, err) && b->revive({}, err); });
    need(set && apartJson().find("\"alone ") != std::string::npos, "one that ended comes back in a process of its own " + err);
    plugUiSync([&] { a.reset(); b.reset(); });
    // the rooms: a new one has its own, proven ones share whoever made them
    const std::string file = info.path + "|" + info.uid;
    apartByMaker(); apartRooms({}, {});
    plugUiSync([&] { a = apartCreate(info, "One maker", err); }); need(a && apartJson().find("\"new ") != std::string::npos, "a new one has a room of its own " + err);
    apartRooms({}, {file});
    plugUiSync([&] { a.reset(); a = apartCreate(info, "One maker", err); b = apartCreate(info, "Another maker", err); set = a && b && a->prepare(48000, kN, false, err); });
    need(set && apartPids().size() == 1 && apartJson().find("\"proven\"") != std::string::npos, "proven ones of two makers share a room " + err);
    for (int i = 0; i < 375; i++) s.block(*a, kN);
    const std::string ran = apartRan(); need((ran.find("\"s\":0.99") != std::string::npos || ran.find("\"s\":1.0") != std::string::npos) && ran.find(jstr(file)) != std::string::npos && apartRan().empty(), "how long it ran is told once");
    apartByMaker(); plugUiSync([&] { a.reset(); b.reset(); });
}

void engineRecovery(const PluginInfo& info, bool withWindows) {
    vst3Install();
    apartSet(true);
    const std::string key = "recovery";
    const std::string refused = "QUxDUG5vcGU=", poison = "QUxDUGNyYXNo";   // ALCPnope, ALCPcrash
    RenderContext ctx;
    int gone = 0, back = 0;
    std::atomic<int> crashes{0};
    std::function<void()> onClose;
    vst3SetEventOut([&](const std::string& line) {
        if (line.find("\"k\":\"crash\"") != std::string::npos) ++crashes;
        if (line.find("\"k\":\"gone\"") != std::string::npos) ++gone;
        if (line.find("\"k\":\"back\"") != std::string::npos) ++back;
        if (line == "{\"ev\":\"editor\",\"key\":\"recovery\",\"open\":false,\"ended\":true}" && onClose) onClose();
    });
    auto load = [&](int song, const std::string& state = "") {
        JValue spec; std::string err;
        parseJson("{\"key\":" + jstr(key) + ",\"path\":" + jstr(info.path) + ",\"uid\":" + jstr(info.uid) +
                  ",\"open\":" + std::to_string(song) + ",\"state\":" + jstr(state) + "}", spec, err);
        return plugHooks().makeFx(spec, ctx, err);
    };
    auto save = [&] {
        JValue reply; std::string err;
        parseJson("{" + vst3StateJson(key, true) + "}", reply, err);
        return reply["states"][key]["state"].str();
    };
    auto spoil = [&] {
        vst3SetJson(key, true, 1, 3 / 7.0, "");
        return save() == refused;
    };
    auto stop = [&] {
        const int before = crashes;
        vst3LoadJson(key, poison);
        for (int i = 0; i < 200 && crashes == before; i++) rest(5);
        return crashes > before && vst3IsDead(key);
    };

    auto old = load(1);
    vst3SetJson(key, true, 2, .5, "");
    const std::string corrected = save();
    if (need(old && !corrected.empty() && spoil() && stop(), "engine cached settings the dead plug-in will refuse")) {
        vst3Revive();
        need(vst3IsDead(key) && gone == 1 && back == 0, "automatic recovery leaves the device off after refusal");
        vst3TakeLog();
        load(1, poison);
        need(vst3IsDead(key) && back == 0 && vst3TakeLog().find("could not be loaded again") != std::string::npos,
             "a different bad state is tried and the device stays off");
        load(1, poison);
        need(vst3TakeLog() == "[]", "an unchanged scene does not retry the same bad correction");
        need(vst3Renew(key).find("refused its saved settings") != std::string::npos, "a failed correction keeps the previous cached state");
        auto fixed = load(1, corrected);
        const auto* p = fixed ? static_cast<const PluginInstance*>(fixed->shared()) : nullptr;
        need(p && fixed->shared() == old->shared() && !p->dead() && back == 1 && std::fabs(p->getParam(2) - .5) < 1e-4,
             "a corrected state in the same song restores the device with its saved level");
        need(stop() && vst3Renew(key).find("\"ok\":true") != std::string::npos, "Load Again uses the accepted correction");
    }
    old.reset(); vst3BeginLoad(); vst3Sweep();

    if (withWindows && sys::kOwnWindows && plugUiWindows()) {
        old = load(2);
        PlugEditorArgs args; args.inApp = true;
        const bool opened = old && vst3EditorJson(key, "open", {}, args).find("\"ok\":true") != std::string::npos;
        if (need(opened && spoil() && stop(), "a dead plug-in with refused settings has an editor to close")) {
            std::unique_ptr<Processor> replacement;
            const int before = gone;
            // Recovery has captured the old device when it reports the closed editor. Swap songs before its restore finishes.
            onClose = [&] { replacement = load(3, corrected); };
            vst3Revive();
            onClose = {};
            need(replacement && replacement->shared() != old->shared() && !vst3IsDead(key) && gone == before,
                 "a superseded refusal cannot send gone for the replacement");
            ctx.sampleRate = 44100;
            auto reconfigured = load(3, corrected);
            need(replacement && reconfigured && reconfigured->shared() != replacement->shared(), "the replacement can still change sample rate");
        }
        old.reset(); vst3BeginLoad(); vst3Sweep();
    }
    vst3SetEventOut({});
    apartSet(false);
}

void windows(const PluginInfo& info) {
    if (!sys::kOwnWindows || !plugUiWindows()) return;
    std::string err; std::shared_ptr<PluginInstance> p; int w = 0, h = 0; std::atomic<int> sw{0}; bool ok = false;
    plugUiSync([&] {
        winSizeSink([&](const std::string& k, int a, int) { if (k == "w") sw = a; });
        p = apartCreate(info, "Trouble", err);
        ok = p && p->prepare(48000, 512, false, err) && winOpen("w", "Trouble", p, [] {}, w, h, err, true);
    });
    need(ok && w == 320 && h == 200, "its window opens: " + std::to_string(w) + " x " + std::to_string(h) + " " + err);
    PlugFrame f; f.x = 200; f.y = 200; f.w = w; f.h = h; int64_t t0 = 0; double cost = 0;
    plugUiSync([&] { t0 = (int64_t)nowNs(); for (int i = 0; i < 100; i++) { f.x = 200 + i; ok = ok && winFrame("w", f, w, h, err); } cost = ms(t0) / 100; });
    need(ok && cost < 1, "it is moved, " + std::to_string(cost) + " ms for the app each time");
    w = 400; h = 260; plugUiSync([&] { ok = winResize("w", w, h, err); });
    for (int i = 0; i < 100 && sw != 400; i++) rest(10);
    need(ok && w == 400 && h == 260 && sw == 400, "it takes a size: " + std::to_string(w) + " x " + std::to_string(h) + ", told " + std::to_string(sw) + " " + err);
    rest(500);
#ifdef _WIN32
    HWND at = FindWindowW(L"FortuanPlugPanel", nullptr); RECT r{}; if (at) GetWindowRect(at, &r);
    DWORD pid = 0; if (at) GetWindowThreadProcessId(at, &pid);
    need(at && IsWindowVisible(at) && r.left == 299 && r.top == 200 && apartPids() == std::vector<unsigned long>{pid}, "it stands where the app wants it, in the other process");
    plugUiSync([] { winApp(false); }); rest(300); need(!IsWindowVisible(at), "it hides with the app");
    plugUiSync([] { winApp(true); }); rest(300); need(IsWindowVisible(at), "and comes back with it");
#endif
    plugUiSync([&] { ok = winSnap("w", "apart-check.fnpx", err, [](const std::function<void()>& g) { g(); }) || err.size(); });
    p->setParam(1, 1 / 7.0); Sound s(kN); for (int i = 0; i < 500 && !p->dead(); i++) { s.block(*p, kN); rest(2); }
    need(p->dead(), "it crashes with its window open");
    plugUiSync([&] { ok = winClose("w") && winOpenKeys().empty() && p->revive({}, err) && winOpen("w", "Trouble", p, [] {}, w, h, err, true); });
    need(ok, "loaded again, its window opens again " + err);
    plugUiSync([&] { winClose("w"); p.reset(); });
    need(apartJson() == "[]", "its process ends with it");
}

double cpuMs() {   // this program and its helpers that have ended
#ifdef _WIN32
    FILETIME a, b, k, u; GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u); auto n = [](FILETIME f) { return (double)(((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime) / 1e4; }; return n(k) + n(u);
#else
    double t = 0; for (int w : {RUSAGE_SELF, RUSAGE_CHILDREN}) { rusage r; getrusage(w, &r); t += r.ru_utime.tv_sec * 1e3 + r.ru_utime.tv_usec / 1e3 + r.ru_stime.tv_sec * 1e3 + r.ru_stime.tv_usec / 1e3; } return t;
#endif
}
#ifdef __APPLE__
// the sound card runs, silent, so that its workgroup ticks
struct Card {
    uint32_t dev = defaultOutputDevice(); AudioDeviceIOProcID io = nullptr; bool on = false;
    static OSStatus still(AudioObjectID, const AudioTimeStamp*, const AudioBufferList*, const AudioTimeStamp*, AudioBufferList* out, const AudioTimeStamp*, void*) {
        for (UInt32 i = 0; out && i < out->mNumberBuffers; i++) std::memset(out->mBuffers[i].mData, 0, out->mBuffers[i].mDataByteSize);
        return noErr;
    }
    Card() { on = dev && AudioDeviceCreateIOProcID(dev, still, nullptr, &io) == noErr && AudioDeviceStart(dev, io) == noErr; }
    ~Card() { if (on) AudioDeviceStop(dev, io); if (io) AudioDeviceDestroyIOProcID(dev, io); }
};
#else
struct Card { uint32_t dev = 0; bool on = false; };
#endif
// with `group` the plug-ins' processes are in the sound card's workgroup, as in the app; the asking thread is in it both times
void timing(const PluginInfo& info, bool quick, bool group, bool alone = false) {
    Card card; if ((group || alone) && !card.on) { std::printf("no sound card here: nothing to compare\n"); return; }
    if (alone) std::printf("without it\n");
    if (group) std::printf("with the sound card's workgroup in the plug-ins' processes\n");
    std::printf("frames plug-ins where   per plug-in and block: middle  99 %%   worst (microseconds)   share of the block   processor time\n");
    const bool many_ = !group && !alone;
    for (int n : {64, 128, 512}) for (int many : {1, 8, 32}) for (int way = 0; way < 3; way++) {   // way: 0 inside, 1 apart in one process, 2 apart, four makers
        if (!many_ && (n != 128 || many == 8 || way != (many == 1 ? 1 : 2))) continue;   // the comparison: one plug-in, and 32 of four makers
        if ((quick && (n == 512 || many == 32)) || (way == 2 && many < 8)) continue;
        std::string err; std::vector<std::shared_ptr<PluginInstance>> v;
        const double cpu0 = cpuMs();
        plugUiSync([&] { for (int i = 0; i < many; i++) { std::shared_ptr<PluginInstance> p = way ? apartCreate(info, "Maker " + std::to_string(way == 2 ? i % 4 : 0), err) : formatOf(info.path)->create(info, err); if (p && p->prepare(48000, n, false, err)) v.push_back(p); } });
        if (group && way) { bool in = false; std::thread t([&] { sys::beUrgent(1, n / 48000.0); Sound s(n); for (int i = 0; i < 200 && !in; i++) { apartGroup(card.dev); for (auto& p : v) s.block(*p, n); rest(5); in = apartGroup(card.dev) > 0; } }); t.join(); need(in, "their sound threads are in it"); }
        if ((int)v.size() != many) { need(false, "timing: " + err); return; }
        const double secs = quick ? 1 : 4; std::vector<double> us; double load = cpuMs(), wall = 0;
        std::thread audio([&] {
#ifdef __linux__
            sys::beUrgent(20, 0);
#else
            sys::beUrgent(1, n / 48000.0);
#endif
#ifdef __APPLE__
            WorkgroupJoin wj; std::string why; if (card.on) joinDeviceWorkgroup(card.dev, n / 48000.0, wj, why);
#endif
            Sound s(n); const int blocks = (int)(secs * 48000 / n); us.reserve((size_t)blocks);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; b++) {
                std::this_thread::sleep_until(t0 + std::chrono::nanoseconds((int64_t)(1e9 * b * n / 48000)));
                const int64_t a = (int64_t)nowNs(); for (auto& p : v) s.block(*p, n); us.push_back((double)((int64_t)nowNs() - a) / 1e3 / many);
            }
            wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
#ifdef __APPLE__
            leaveDeviceWorkgroup(wj);
#endif
        });
        audio.join();
        plugUiSync([&] { v.clear(); });
        load = cpuMs() - cpu0; std::sort(us.begin(), us.end());
        std::printf("%6d %8d %-8s %27.1f %7.1f %7.1f %23.1f %% %14.1f %%\n", n, many, way == 0 ? "inside" : way == 1 ? "apart" : "apart x4", us[us.size() / 2], us[us.size() * 99 / 100], us.back(), us[us.size() / 2] * many / (1e4 * n / 48000), 100 * load / wall);
        std::fflush(stdout);
    }
}
// The plug-ins of this computer, no window opened: each one runs apart, takes sound, gives its settings and takes them again.
// No names are written: the log is public
#include "aracheck.inc"
void real(const std::string& self, int seconds) {
    const int64_t t0 = (int64_t)nowNs(); int n = 0, good = 0; std::map<std::string, int> why; std::vector<PluginInfo> not_; double load = 0; int araN = 0, araGood = 0, araPlays = 0;
    auto one = [&](const PluginInfo& i) {
        std::string err, step = "load"; std::shared_ptr<PluginInstance> p; std::vector<uint8_t> st; bool ok = false; const int64_t t1 = (int64_t)nowNs(); ++n;
        plugUiSync([&] { p = apartCreate(i, i.vendor, err); });
        if (p) { step = "set up"; plugUiSync([&] { ok = p->prepare(48000, 512, false, err); }); load += ms(t1); }
        if (ok) { step = "sound"; Sound s(kN); for (int k = 0; k < 50 && !p->dead(); k++) { s.block(*p, kN); rest(1); } ok = !p->dead(); }
        if (ok) { step = "settings"; plugUiSync([&] { ok = p->getState(st) && p->setState(st); }); ok = ok && !p->dead(); }
        if (i.ara && i.isEffect) { ++araN; const int k = araReal(i); araGood += k > 0; araPlays += k > 1; }
        if (ok) ++good; else { ++why[i.format + ": " + step]; not_.push_back(i); }
        plugUiSync([&] { p.reset(); });
    };
    for (PluginFormat* F : pluginFormats()) {
        if (F->listsAll()) { for (const ScanResult& r : F->listAll()) for (const PluginInfo& i : r.plugins) if (ms(t0) < seconds * 1e3 && i.vendor != "Apple") one(i); continue; }
        for (const std::string& b : F->findBundles(F->defaultFolders())) {
            if (ms(t0) > seconds * 1e3) break;
            const ScanResult r = scanOutOfProcess(self, b, 20); if (r.ok && !r.plugins.empty()) one(r.plugins[0]);
        }
    }
    std::printf("%d plug-ins of this computer: %d run apart, %.0f ms each to load\n", n, good, n ? load / n : 0.0);
    std::printf("%d ARA plug-ins of this computer: %d sound apart as in the app, also after their process ended, %d play the clip at once\n", araN, araGood, araPlays);
    for (auto& w : why) std::printf("     not: %s, %d\n", w.first.c_str(), w.second);
    std::fflush(stdout);
    for (const PluginInfo& i : not_) {   // do they do better inside?
        std::string err; bool made = false, set = false, got = false, took = false; std::vector<uint8_t> st;
        plugUiSync([&] { std::shared_ptr<PluginInstance> p = formatOf(i.path)->create(i, err); made = p != nullptr; set = p && p->prepare(48000, 512, false, err); got = set && p->getState(st); took = got && p->setState(st); });
        std::printf("     inside: made %d, set up %d, settings read %d, taken %d\n", made, set, got, took); std::fflush(stdout);
    }
}
// a second computer (apart.h, helper): this program is both, over this computer's own network
void helper(const PluginInfo& info) {
    const std::string key = helperNewKey(), file = info.path + "|" + info.uid;
    const int port = 4299;
    std::string err;
    need(helperServe(port, key, {{info.uid + "\n" + info.path, info.path}}, err), "it helps " + err);
    std::string low = key.substr(0, 4) + "-" + key.substr(4); for (char& c : low) c = (char)std::tolower((unsigned char)c);
    helperUse({"127.0.0.1", low, port, {file}});
    need(apartHelped(info), "this one runs there");
    std::shared_ptr<PluginInstance> p;
    plugUiSync([&] { p = apartCreate(info, "Trouble", err); });
    if (!need(p != nullptr, "loaded over the network, the code typed with a dash and small letters " + err)) return;
    need(p->info().path == info.path, "the song keeps this computer's path");
    bool set = false; plugUiSync([&] { set = p->prepare(48000, 512, false, err); });
    need(set && !p->params().empty(), "set up " + err);
    Sound s(kN);
    need(s.block(*p, kN) && std::fabs(s.a[5] - .25f) < 1e-6f, "sound goes there and back in one block");
    p->setParam(2, .5); rest(100); s.block(*p, kN); s.block(*p, kN);
    need(std::fabs(s.a[5] - .125f) < 1e-4f, "a dial works");
    std::vector<uint8_t> quiet; plugUiSync([&] { need(p->getState(quiet) && !quiet.empty(), "its settings are read"); need(p->setState(quiet), "and written"); });
    s.c.sampleRate = 48000;
    std::vector<double> took;
    for (int i = 0; i < 2000; i++) { const int64_t a = (int64_t)nowNs(); if (s.block(*p, kN)) took.push_back(ms(a)); rest(1); }
    std::sort(took.begin(), took.end());
    char line[200]; std::snprintf(line, sizeof line, "%zu of 2000 blocks of 2.7 ms came back: half within %.3f ms, 99 of 100 within %.3f ms", took.size(), took.empty() ? 0 : took[took.size() / 2], took.empty() ? 0 : took[took.size() * 99 / 100]);
    need(took.size() > 1900, line);
    std::atomic<int> told{0}, blamed{0};
    plugUiSync([&] { p->setEventSink([&](uint32_t k, uint32_t a) { if (k == evCrashed) { blamed += (int)a; ++told; } }); });
    p->setParam(1, 1 / 7.0);   // it crashes over there
    for (int i = 0; i < 1000 && !p->dead(); i++) { s.block(*p, kN); rest(2); }
    for (int i = 0; i < 100 && !told; i++) rest(5);
    need(p->dead() && told == 1 && blamed == 1 && !s.block(*p, kN) && p->runState().why.find("crashed") == 0, "a crash over there is a crash here (" + p->runState().why + ")");
    bool back = false; plugUiSync([&] { back = p->revive(quiet, err); });
    need(back, "loaded again on the helper " + err);
    plugUiSync([&] { p->setEventSink([&](uint32_t k, uint32_t a) { if (k == evCrashed) blamed += (int)a; }); });
    blamed = 0;
    s.block(*p, kN); need(s.block(*p, kN) && std::fabs(s.a[5] - .125f) < 1e-4f, "with its settings");
    helperStop();
    for (int i = 0; i < 400 && !p->dead(); i++) { s.block(*p, kN); rest(2); }
    need(p->dead() && blamed == 0, "the helper switched off: noticed, nobody blamed (" + p->runState().why + ")");
    plugUiSync([&] { need(p->revive(quiet, err) && p->home(), "and it goes on here " + err); p.reset(); });
    plugUiSync([&] { p = apartCreate(info, "Trouble", err); });
    need(!p && err.find("does not answer") != std::string::npos, "no helper: " + err);
    need(helperServe(port, key, {}, err), "it helps again " + err);
    std::string errNot; plugUiSync([&] { p = apartCreate(info, "Trouble", errNot); });
    bool same = false;
    need(helperAbout("127.0.0.1", low, port, same, err).empty() && err.find("says nothing") != std::string::npos, "asked what it can do, with nothing to say: " + err);
    need(helperServe(port, key, {}, err, "{\"cores\":8}") && helperAbout("127.0.0.1", low, port, same, err) == "{\"cores\":8}" && same, "it says what it can do " + err);
    need(helperAbout("127.0.0.1", "WRONGWRONGWR", port, same, err).empty() && err.find("refused") != std::string::npos, "but not without the code");
    need(!p && errNot.find("not installed") != std::string::npos, "only its own plug-ins are loaded: " + errNot);
    helperUse({"127.0.0.1", "WRONGWRONGWR", port, {file}});
    plugUiSync([&] { p = apartCreate(info, "Trouble", err); });
    need(!p && err.find("refused") != std::string::npos, "a wrong code is refused: " + err);
    helperStop();
    helperUse({});
    need(apartJson() == "[]", "no process is left");
}
// the same through the engine's list of plug-ins: a song goes on when the helper is not there, goes away, or its cable is pulled
void helperEngine(const PluginInfo& info) {
    vst3Install(); apartByMaker(); apartSet(true);
    const std::string key = helperNewKey(), file = info.path + "|" + info.uid; const int port = 4299;
    std::string err; RenderContext ctx; std::mutex m; std::vector<std::string> said;
    vst3SetEventOut([&](const std::string& line) { std::lock_guard<std::mutex> g(m); said.push_back(line); });
    auto heard = [&](const char* k) { std::lock_guard<std::mutex> g(m); for (auto& l : said) if (l.find(std::string("\"k\":\"") + k + "\"") != std::string::npos) return true; return false; };
    auto forget = [&] { std::lock_guard<std::mutex> g(m); said.clear(); };
    auto load = [&](const std::string& k, bool away) {
        JValue spec; parseJson("{\"key\":" + jstr(k) + ",\"path\":" + jstr(info.path) + ",\"uid\":" + jstr(info.uid) + (away ? ",\"away\":true" : "") + ",\"open\":1}", spec, err);
        return plugHooks().makeFx(spec, ctx, err);
    };
    auto plug = [](const std::unique_ptr<Processor>& p) { return p ? (PluginInstance*)p->shared() : nullptr; };
    auto there = [&](const char* k) { const std::string l = vst3ListJson(); const size_t at = l.find("\"key\":" + jstr(k)); return at != std::string::npos && l.compare(l.find("\"helper\":", at) + 9, 4, "true") == 0; };
    Sound s(kN);
    auto sounds = [&](PluginInstance* p) { for (int i = 0; i < 50; i++) { if (s.block(*p, kN)) return true; rest(2); } return false; };

    helperUse({"127.0.0.1", key, port, {file}});
    auto one = load("one", false);
    need(one && sounds(plug(one)) && heard("here") && !there("one"), "no helper when the song opens: it runs here " + err);
    one.reset(); vst3BeginLoad(); vst3Sweep(); forget();

    helperUse({"127.0.0.1", key, port, {}});
    one = load("one", true);
    need(one && sounds(plug(one)) && !there("one"), "nobody answers: it runs here " + err);
    one.reset(); vst3BeginLoad(); vst3Sweep(); forget();
    need(helperServe(port, key, {{info.uid + "\n" + info.path, info.path}}, err), "it helps " + err);
    one = load("one", true);
    need(one && !there("one"), "the song's next plug-in does not wait for it again");
    one.reset(); vst3BeginLoad(); vst3Sweep(); forget();
    HelperUse ask{"127.0.0.1", key, port, {}}; ask.again = 7; helperUse(ask);
    one = load("one", true); auto two = load("two", false);
    need(one && two && there("one") && !there("two") && sounds(plug(one)) && sounds(plug(two)), "one instance runs there, another of the same plug-in here " + err);
    vst3SetJson("one", true, 2, .5, ""); rest(50); vst3StateJson("one", true);
    PluginInstance* p = plug(one);
    helperStop();
    for (int i = 0; i < 400 && !p->dead(); i++) { s.block(*p, kN); rest(2); }
    s.block(*p, kN);
    need(p->dead() && p->stuck(), "the helper is gone: it is silent and says so, which lets the recording in");
    int64_t t0 = (int64_t)nowNs(); vst3Revive(); double took = ms(t0);
    need(!p->dead() && sounds(p) && !there("one") && heard("here") && !heard("gone") && std::fabs(p->getParam(2) - .5) < 1e-4, "it goes on here with its settings, after " + std::to_string((int)took) + " ms");
    auto same = load("one", true);
    need(plug(same) == p, "an edit of the song does not send it away again");
    same.reset(); need(helperServe(port, key, {{info.uid + "\n" + info.path, info.path}}, err), "the helper is back " + err);
    HelperUse again{"127.0.0.1", key, port, {}}; again.again = 1; helperUse(again);
    auto back = load("one", true);
    need(back && there("one") && sounds(plug(back)) && std::fabs(plug(back)->getParam(2) - .5) < 1e-4, "and when asked it runs there again");
    helperHold(true);   // a pulled cable: nothing comes any more, nobody says goodbye
    p = plug(back); t0 = (int64_t)nowNs(); bool quiet = false; double first = 0;
    for (int i = 0; i < 3000 && !p->dead(); i++) { s.block(*p, kN); if (!quiet && p->stuck()) { quiet = true; first = ms(t0); } rest(2); }
    need(quiet && first < 100 && p->dead() && ms(t0) < 2500, "a pulled cable: noticed after " + std::to_string((int)first) + " ms, given up after " + std::to_string((int)ms(t0)) + " ms");
    forget(); vst3Revive();
    need(!p->dead() && sounds(p) && !there("one") && heard("here"), "and it goes on here");
    helperHold(false); helperStop(); helperUse({});
    one.reset(); two.reset(); back.reset(); vst3BeginLoad(); vst3Sweep(); vst3SetEventOut({}); apartSet(false);
    need(apartJson() == "[]", "no process is left");
}

}  // namespace

int main(int argc, char** argv) {
    int code = 0; if (scannerChildMain(argc, argv, code) || apartChild(argc, argv, code)) return code;
    if (argc < 2) return 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    bool net = false; for (int i = 2; i < argc; i++) net |= !std::strcmp(argv[i], "helper");
    bool withAra = false, all = false, time = false, quick = false, bare = false; for (int i = 2; i < argc; i++) { withAra |= !std::strcmp(argv[i], "ara"); all |= !std::strcmp(argv[i], "real"); time |= !std::strcmp(argv[i], "time"); quick |= !std::strcmp(argv[i], "quick"); bare |= !std::strcmp(argv[i], "nowindows"); }
    const std::string path = argv[1], self = std::filesystem::absolute(argv[0]).string();
    return plugUiMain([=] {
        setPluginMainPost([](std::function<void()> f) { plugUiPost(std::move(f)); });
        const ScanResult r = formatOf(path)->scanInProcess(path);
        if (!need(r.ok && !r.plugins.empty(), "found " + path + " " + r.error)) return 1;
        const PluginInfo info = r.plugins[0];
        if (net) { helper(info); helperEngine(info); } else if (withAra) ara(info); else if (all) real(self, 100); else if (!time) { lv2StateDepth(); trouble(info, !quick); engineRecovery(info, !bare); early(info, self);   // (last: a file that ended once gets one room for all of its own)
            if (!bare) windows(info); } else { timing(info, quick, false); if (sys::kOwnWindows) for (int i = 0; i < 6; i++) timing(info, quick, i % 2, !(i % 2)); }
        std::printf("%s\n", bad ? "NOT OK" : "all good");
        std::fflush(stdout);
        return bad ? 1 : 0;
    });
}
