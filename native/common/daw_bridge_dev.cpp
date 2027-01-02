// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Bridge as a sound card (daw_bridge_dev.h). While a plug-in in another DAW processes, its blocks are the clock:
// each one is made here as soon as it arrives. While none does, the card runs by itself at the same rate and what it makes
// is dropped, so the song, the meters and the transport behave as with any card.
#include "daw_bridge_dev.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#if defined(_WIN32)
#include <avrt.h>
#pragma comment(lib, "avrt.lib")
#elif defined(__APPLE__)
#include <mach/mach_time.h>
#include <mach/thread_act.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#else
#include <pthread.h>
#endif

namespace al::daw {
namespace {

constexpr uint32_t PIECE = 2048;
struct Device {
    std::mutex m;                                 // start and stop
    Memory mem; Signal go, made, hello, stopSaid;
    std::thread th, listener;
    std::atomic<bool> run{false}, listening{false};
    std::atomic<OutputStream*> out{nullptr};
    std::atomic<InputStream*> in{nullptr};
    std::atomic<WatchFn> watchFn{nullptr}; void* watchUser = nullptr;
    std::atomic<void (*)(void*)> changed{nullptr}; void* changedUser = nullptr;
    std::atomic<void (*)(void*, const uint8_t*, int)> heard{nullptr}; void* heardUser = nullptr;
    std::atomic<void (*)(const Block&)> transport{nullptr};
    std::atomic<uint32_t> lead{0};
    std::atomic<double> rate{48000};
    std::mutex midiM;                             // the app's threads that send
    Shared* shared() {
        std::lock_guard<std::mutex> g(m);
        return mem.open();
    }
    void tell() { if (auto f = changed.load()) f(changedUser); }
    ~Device() { quit(); }
    void quit() {
        run = false; go.set(); if (th.joinable()) th.join();
        listening = false; hello.set(); if (listener.joinable()) listener.join();
    }
};
Device& D() { static Device d; return d; }

bool plugThere(Shared& S) { return S.plugOwner.load() && S.plugLive.load() && alive(S.plugPid.load()); }

// one piece of at most PIECE frames: the input to the engine, the engine's output back. from: position of its first frame
void make(Shared* S, uint64_t from, uint32_t n, const Block* b) {
    static std::vector<float> L(PIECE), R(PIECE), iL(PIECE), iR(PIECE);
    for (uint32_t i = 0; i < n; i++) {
        float l = 0, r = 0;
        if (b) { const size_t k = (from + i) % N; l = S->in[k][0]; r = S->in[k][1]; S->echo[k][0] = l; S->echo[k][1] = r; }
        iL[i] = l; iR[i] = r;
    }
    InputStream* in = D().in.load(std::memory_order_acquire);
    if (in && in->fn) { const float* p[IN_CH] = {iL.data(), iR.data()}; in->fn(in->user, p, IN_CH, (int)n); in->callbacks++; in->framesTotal += n; }
    OutputStream* o = D().out.load(std::memory_order_acquire);
    if (!o || !o->fn) { std::fill(L.begin(), L.begin() + n, 0.f); std::fill(R.begin(), R.begin() + n, 0.f); }
    else {
        float* ch[2] = {L.data(), R.data()};
        const int64_t t0 = nowNs();
        o->fn(o->user, ch, 2, (int)n);
        const uint64_t took = (uint64_t)(nowNs() - t0);
        o->callbacks++; o->framesTotal += n; o->sumNs += took;
        if (took > o->worstNs.load()) o->worstNs = took;
        if (took > o->peakNs.load()) o->peakNs = took;
        if (n < o->minFrames.load()) o->minFrames = n;
        if (n > o->maxFrames.load()) o->maxFrames = n;
    }
    if (!b) return;
    const ChannelFn each = o ? o->each.load(std::memory_order_relaxed) : nullptr;
    const float* x[OUT_CH];
    for (int c = 0; c < OUT_CH; c++) {
        const float* e = each ? each(o->user, c, OUT_CH, (int)n).samples : nullptr;   // a track with speakers of its own (np_buses.h)
        x[c] = e ? e : c == 0 ? L.data() : c == 1 ? R.data() : nullptr;
    }
    for (uint32_t i = 0; i < n; i++) {
        const size_t k = (from + i) % N;
        for (int c = 0; c < OUT_CH; c++) S->out[k][c] = x[c] ? x[c][i] : 0.f;
        S->sum[k] = checkWord(S->out[k], OUT_CH);
    }
}

void takeMidiBefore(Shared* S, uint64_t until) {
    uint32_t r = S->midiInR.load(std::memory_order_relaxed);
    const uint32_t w = S->midiInW.load(std::memory_order_acquire);
    if (w - r > MIDIS) r = w - MIDIS;
    bool any = false;
    for (; r != w && S->midiIn[r % MIDIS].frame <= until; r++) {
        const Midi& m = S->midiIn[r % MIDIS];
        if (auto f = D().heard.load(); f && m.n >= 1 && m.n <= 3) { f(D().heardUser, m.b, m.n); any = true; }
    }
    S->midiInR.store(r, std::memory_order_release);
    if (any) D().tell();
}

// this thread makes the sound while another DAW is the card: it runs as the system's own sound threads do
void realtime(double periodSec) {
#if defined(_WIN32)
    (void)periodSec; DWORD task = 0; if (HANDLE h = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task)) AvSetMmThreadPriority(h, AVRT_PRIORITY_HIGH);
#elif defined(__APPLE__)
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    const double ticks = periodSec * 1e9 * tb.denom / tb.numer;
    thread_time_constraint_policy_data_t pol{(uint32_t)ticks, (uint32_t)(ticks * 0.5), (uint32_t)ticks, 1};
    thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&pol, THREAD_TIME_CONSTRAINT_POLICY_COUNT);
#else
    (void)periodSec; sched_param p{}; p.sched_priority = 60; pthread_setschedparam(pthread_self(), SCHED_FIFO, &p);   // refused without the right: as before
#endif
}

void loop() {
    realtime(512.0 / 48000);
    Shared* S = D().mem.p;
    if (!S) return;
    bool attached = false, saidPlaying = false; double saidBpm = 0;
    int64_t next = nowNs(), lastBlock = 0;
    while (D().run.load()) {
        const int64_t now = nowNs();
        S->appBeatNs.store(now, std::memory_order_relaxed);
        S->appLead.store(D().lead.load(std::memory_order_relaxed), std::memory_order_relaxed);
        const bool there = plugThere(*S) || (S->plugOwner.load() && alive(S->plugPid.load()) && now - S->plugBeatNs.load() < 300000000);
        uint32_t br = S->blockR.load(std::memory_order_relaxed);
        const uint32_t bw = S->blockW.load(std::memory_order_acquire);
        if (!attached || !there) {   // nothing old is made: from the newest block on
            if (bw != br) br = bw - (there ? 1 : 0);
            if (!there) br = bw;
            S->blockR.store(br);
            if (there) { const uint64_t f = br != bw ? S->block[br % BLOCKS].start : S->posted.load(); S->validFrom.store(f); S->done.store(f); S->midiInR.store(S->midiInW.load()); }
            if (attached != there) D().tell();   // a DAW that ended without a word is noticed here
            attached = there;
        }
        if (there && br != bw) {
            if (bw - br >= BLOCKS / 2) { br = bw - 1; S->validFrom.store(S->block[br % BLOCKS].start); }
            const Block b = S->block[br % BLOCKS];
            const uint32_t frames = std::min(b.frames, MAX_BLOCK);
            if (b.rate > 0 && b.rate != D().rate.load()) { D().rate = b.rate; if (auto f = D().watchFn.load()) f(D().watchUser, "rate", DEVICE); }
            if ((b.playing != 0) != saidPlaying || std::fabs(b.bpm - saidBpm) > 1e-9) { saidPlaying = b.playing != 0; saidBpm = b.bpm; D().tell(); }
            for (uint32_t at = 0; at < frames;) {
                uint32_t n = std::min(PIECE, frames - at);
                takeMidiBefore(S, b.start + at);
                const uint32_t mr = S->midiInR.load(), mw = S->midiInW.load(std::memory_order_acquire);
                if (mr != mw) { const uint64_t m = S->midiIn[mr % MIDIS].frame; if (m > b.start + at && m < b.start + at + n) n = (uint32_t)(m - b.start - at); }   // a note starts on its frame
                if (auto f = D().transport.load()) { Block piece = b; piece.start += at; piece.frames = n; piece.beat += b.bpm > 0 && b.rate > 0 ? at * b.bpm / (60 * b.rate) : 0; f(piece); }
                make(S, b.start + at, n, &b);
                at += n;
                S->done.store(b.start + at, std::memory_order_release);
            }
            S->blockR.store(br + 1, std::memory_order_release);
            D().made.set();
            lastBlock = now; next = now;
            continue;
        }
        if (there && now - lastBlock < 300000000) { D().go.wait(5); next = nowNs(); continue; }
        // nobody processes: the card runs by itself
        if (saidPlaying) { saidPlaying = false; if (auto f = D().transport.load()) { Block stop; stop.rate = D().rate.load(); f(stop); } D().tell(); }
        const double rate = std::max(8000.0, D().rate.load());
        constexpr uint32_t n = 512;
        if (now < next) { D().go.wait((int)std::max<int64_t>(1, (next - now) / 1000000)); continue; }
        make(S, 0, n, nullptr);
        next = std::max(next + (int64_t)(n / rate * 1e9), now - 100000000);
    }
}

void startThread() {   // under m
    if (D().run.load()) return;
    D().go.open("go"); D().made.open("done");
    D().run = true;
    D().th = std::thread(loop);
}
}  // namespace

bool listed() {
    Shared* S = D().shared();
    return S && (D().out.load() || plugThere(*S));
}
DeviceInfo info() {
    DeviceInfo i;
    Shared* S = D().shared();
    if (S && S->rate.load() > 0) D().rate = S->rate.load();
    i.id = DEVICE; i.uid = UID; i.name = NAME; i.transport = "virtual"; i.manufacturer = "Fortuan";
    i.outChannels = OUT_CH; i.inChannels = IN_CH;
    i.rate = D().rate.load(); i.rates = {i.rate};
    i.buffer = S && S->maxBlock.load() ? S->maxBlock.load() : 512; i.bufferMin = i.bufferMax = i.buffer;
    i.physicalFormat = "32-bit float, 8 ch, from the other DAW"; i.physicalFormats = 1;
    return i;
}
bool startOut(OutputStream* s, std::string& err) {
    Shared* S = D().shared();
    if (!S) { err = "Fortuan Bridge could not share memory with other programs"; return false; }
    std::lock_guard<std::mutex> g(D().m);
    const uint32_t other = S->appPid.load();
    if (other && other != myPid() && alive(other) && nowNs() - S->appBeatNs.load() < 1000000000) { err = "another Fortuan uses Fortuan Bridge"; return false; }
    S->appPid = myPid();
    s->formatText = "32-bit float"; s->vFloat = true; s->running = true;
    D().out.store(s, std::memory_order_release);
    startThread();
    return true;
}
void stopOut(OutputStream* s) {
    std::lock_guard<std::mutex> g(D().m);
    if (D().out.load() != s) return;
    D().run = false; D().go.set();
    if (D().th.joinable()) D().th.join();
    D().out = nullptr; s->running = false;
    if (Shared* S = D().mem.p) { uint32_t me = myPid(); S->appPid.compare_exchange_strong(me, 0); }
}
bool startIn(InputStream* s, std::string&) {
    std::lock_guard<std::mutex> g(D().m);
    s->channels = IN_CH; s->rate = D().rate.load(); s->latencyFrames = 0; s->running = true;
    D().in.store(s, std::memory_order_release);
    return true;
}
void stopIn(InputStream* s) {
    std::lock_guard<std::mutex> g(D().m);
    InputStream* mine = s;
    if (D().in.compare_exchange_strong(mine, nullptr) && D().run.load()) {   // until the sound thread is past it
        OutputStream* o = D().out.load();
        const uint64_t was = o ? o->callbacks.load() : 0;
        for (int k = 0; o && k < 100 && o->callbacks.load() < was + 2; k++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    s->running = false;
}
void watch(WatchFn f, void* user) { D().watchUser = user; D().watchFn = f; }
State state() {
    State r;
    Shared* S = D().shared();
    if (!S) return r;
    r.there = plugThere(*S);
    r.rate = S->rate.load(); r.block = S->maxBlock.load();
    if (const uint32_t w = S->blockW.load(std::memory_order_acquire); w && r.there) {
        const Block b = S->block[(w - 1) % BLOCKS];
        r.playing = b.playing && nowNs() - S->plugBeatNs.load() < 300000000; r.bpm = b.bpm; r.beat = b.beat;
    }
    return r;
}
void listen(void (*changed)(void*), void* user) {
    if (!D().shared()) return;
    D().changedUser = user; D().changed = changed;
    if (D().listening.exchange(true)) return;
    D().hello.open("hello");
    D().listener = std::thread([] {
        D().tell();   // a DAW that was there first
        while (D().listening.load()) if (D().hello.wait(-1) && D().listening.load()) D().tell();
    });
}
void midiHook(void (*heard)(void*, const uint8_t*, int), void* user) { D().heardUser = user; D().heard = heard; }
void sendMidi(const uint8_t* b, int n) {
    Shared* S = D().mem.p;
    if (!S || n < 1 || n > 3 || !D().run.load()) return;
    std::lock_guard<std::mutex> g(D().midiM);
    const uint32_t w = S->midiOutW.load(std::memory_order_relaxed);
    if (w - S->midiOutR.load(std::memory_order_acquire) >= MIDIS) return;
    Midi& m = S->midiOut[w % MIDIS]; m.frame = S->done.load(); m.n = (uint8_t)n; std::memcpy(m.b, b, (size_t)n);
    S->midiOutW.store(w + 1, std::memory_order_release);
}
void transportHook(void (*at)(const Block&)) { D().transport = at; }
void setLead(uint32_t frames) { D().lead = frames; }
}  // namespace al::daw
