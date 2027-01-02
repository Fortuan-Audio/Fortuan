// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// ASIO (Windows), see asio_host.h. How it is built:
//   thread    every call into a driver is made on one thread of its own (COM apartment, message loop, a window that is never
//             shown), as drivers expect it. The others wait for it with a time limit: a driver that hangs costs an error, not the app
//   sound     the driver calls block() on its own real-time thread. The input of a block is handed over first, then the render
//             function fills the output, written straight into the driver's buffer in the card's own format: no copy, no mixing,
//             no resampling and no thread in between. outputReady() saves a block of delay where the driver knows it
//             (only when upsampling is chosen do the filters of live_rate.h sit between the engine and the card)
//   one card  one ASIO driver runs at a time, its inputs and outputs on one clock. All its channels are open from the start, so an
//             input joins without a gap in the sound
//   presence  a driver stays installed when its card is unplugged. Only a driver that was chosen is ever loaded; one that does not
//             start is out of the list until Windows says that a device came
#if defined(_WIN32) && defined(AL_WASAPI)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <dbt.h>
#include "../third_party/asio/iasiodrv.h"
#include "asio_host.h"
#include "../engine/sample_convert.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace al {
namespace asio {
std::atomic<int>& patience() { static std::atomic<int> ms{15000}; return ms; }
namespace {

const double kRates[] = {44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000, 705600, 768000};
const uint32_t kMostFrames = 8192;   // what the engine renders in one go
const UINT kJob = WM_APP + 1, kReset = WM_APP + 2, kRate = WM_APP + 3, kLatency = WM_APP + 4;
const UINT_PTR kTick = 1, kArrived = 2;

int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string utf8(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string s((size_t)n - 1, '\0'); WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr); return s;
}
std::string text(HKEY k, const wchar_t* name) {   // a string value, "" when it is not there
    wchar_t b[1024]; DWORD n = sizeof b - sizeof(wchar_t), type = 0;
    if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)b, &n) != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return "";
    b[n / sizeof(wchar_t)] = 0;
    if (type == REG_EXPAND_SZ) { wchar_t e[1024]; const DWORD m = ExpandEnvironmentStringsW(b, e, 1024); if (m && m <= 1024) return utf8(e); }
    return utf8(b);
}
std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w((size_t)n - 1, L'\0'); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n); return w;
}

// ---- what is known of each driver; under gLock, never held while a driver is called
struct Entry {
    CLSID cls{}; DeviceInfo info; std::vector<uint32_t> sizes;   // sizes: the buffer sizes it takes, empty = every one from min to max
    uint32_t step = 0, want = 0; int bits = 32; bool isFloat = false;
    bool installed = false, known = false, gone = false, crashed = false;
};
std::mutex gLock;
std::vector<Entry> gAll;             // index + kFirstId = its number, for the life of the process
std::atomic<PostFn> gPost{nullptr};
int64_t gFirstScan = 0;
void say(const char* what, uint32_t dev) { if (PostFn f = gPost.load()) f(what, dev); }

// A driver that crashes takes the program with it. Its name is written down while it starts; found again at the next start, it is
// not opened by itself in the first moments, so Fortuan opens and another device can be chosen.
const wchar_t* const kMark = L"Software\\Fortuan";
void mark(const std::string& uid) {
    HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, kMark, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (uid.empty()) RegDeleteValueW(k, L"AsioStarting");
    else { const std::wstring w = wide(uid); RegSetValueExW(k, L"AsioStarting", 0, REG_SZ, (const BYTE*)w.c_str(), (DWORD)((w.size() + 1) * sizeof(wchar_t))); }
    RegCloseKey(k);
}
std::string marked() {
    HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, kMark, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return "";
    const std::string s = text(k, L"AsioStarting"); RegCloseKey(k); return s;
}
struct Marked { explicit Marked(const std::string& uid) { mark(uid); } ~Marked() { mark(""); } };

bool dllThere(const std::string& cls) {   // for this program's own kind: a 32-bit driver has no entry in the 64-bit view
    HKEY k; if (RegOpenKeyExW(HKEY_CLASSES_ROOT, wide("CLSID\\" + cls + "\\InprocServer32").c_str(), 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return false;
    std::string p = text(k, nullptr); RegCloseKey(k);
    if (p.size() > 1 && p[0] == '"') p = p.substr(1, p.find('"', 1) - 1);
    return !p.empty() && (p.find('\\') == std::string::npos || GetFileAttributesW(wide(p).c_str()) != INVALID_FILE_ATTRIBUTES);
}
void scan() {   // under gLock
    if (!gFirstScan) gFirstScan = nowMs();
    static const std::string crashed = marked();
    for (auto& e : gAll) e.installed = false;
    HKEY root; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &root) != ERROR_SUCCESS) return;
    wchar_t sub[256];
    for (DWORD i = 0;; i++) {
        DWORD n = 256; const LSTATUS r = RegEnumKeyExW(root, i, sub, &n, nullptr, nullptr, nullptr, nullptr);
        if (r != ERROR_SUCCESS) break;
        HKEY k; if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
        const std::string cls = text(k, L"CLSID"); std::string name = text(k, L"Description"); RegCloseKey(k);
        CLSID c; if (cls.empty() || FAILED(CLSIDFromString(wide(cls).c_str(), &c)) || !dllThere(cls)) continue;
        if (name.empty()) name = utf8(sub);
        const std::string uid = "asio:" + cls;
        auto e = std::find_if(gAll.begin(), gAll.end(), [&](const Entry& x) { return x.info.uid == uid; });
        if (e == gAll.end()) {
            if (gAll.size() >= 4096) break;
            Entry x; x.cls = c; x.info.id = kFirstId + (uint32_t)gAll.size(); x.info.uid = uid; x.info.transport = "ASIO";
            x.info.outChannels = x.info.inChannels = 2;   // until the driver was asked
            x.crashed = uid == crashed;
            gAll.push_back(x); e = gAll.end() - 1;
            if (x.crashed) mark("");
        }
        std::string low = name; for (char& ch : low) ch = (char)std::tolower((unsigned char)ch);
        e->info.name = low.find("asio") == std::string::npos ? name + " ASIO" : name;   // told apart from the same card through Windows
        e->installed = true;
    }
    RegCloseKey(root);
}
Entry* at(uint32_t dev) { return owns(dev) && dev - kFirstId < gAll.size() ? &gAll[dev - kFirstId] : nullptr; }   // under gLock
Entry copyOf(uint32_t dev) { std::lock_guard<std::mutex> g(gLock); Entry* e = at(dev); return e ? *e : Entry(); }
void setGone(uint32_t dev, bool gone) {
    bool was; { std::lock_guard<std::mutex> g(gLock); Entry* e = at(dev); if (!e) return; was = e->gone; e->gone = gone; }
    if (was != gone) say("devices", dev);
}
uint32_t nearest(const Entry& e, uint32_t f) {
    f = std::max(e.info.bufferMin, std::min(e.info.bufferMax, f));
    if (!e.sizes.empty()) {
        uint32_t b = e.sizes[0]; for (uint32_t s : e.sizes) if (std::abs((int64_t)s - f) < std::abs((int64_t)b - f)) b = s;
        return b;
    }
    if (e.step > 1) f = std::min(e.info.bufferMax, e.info.bufferMin + (f - e.info.bufferMin + e.step / 2) / e.step * e.step);
    if (f > e.info.bufferMin && e.step > 1) f = e.info.bufferMin + (f - e.info.bufferMin) / e.step * e.step;
    return f;
}

// ---- a channel's format
struct Fmt { SampleFormat f; bool dbl = false, ok = true; };
Fmt fmtOf(ASIOSampleType t) {
    Fmt r; auto in = [&](int bits, int bytes, bool high, bool big) { r.f.isFloat = false; r.f.bits = bits; r.f.bytes = bytes; r.f.alignedHigh = high; r.f.bigEndian = big; };
    switch (t) {
        case ASIOSTInt16LSB: in(16, 2, true, false); break;
        case ASIOSTInt24LSB: in(24, 3, true, false); break;
        case ASIOSTInt32LSB: in(32, 4, true, false); break;
        case ASIOSTFloat32LSB: break;
        case ASIOSTFloat64LSB: r.dbl = true; r.f.bits = 64; r.f.bytes = 8; break;
        case ASIOSTInt32LSB16: in(16, 4, false, false); break;
        case ASIOSTInt32LSB18: in(18, 4, false, false); break;
        case ASIOSTInt32LSB20: in(20, 4, false, false); break;
        case ASIOSTInt32LSB24: in(24, 4, false, false); break;
        case ASIOSTInt16MSB: in(16, 2, true, true); break;
        case ASIOSTInt24MSB: in(24, 3, true, true); break;
        case ASIOSTInt32MSB: in(32, 4, true, true); break;
        default: r.ok = false;   // DSD and the rare big-endian ones
    }
    return r;
}
void toDriver(const float* s, int n, void* d, const Fmt& f, Dither* dth) {
    if (f.dbl) { double* o = (double*)d; for (int i = 0; i < n; i++) o[i] = outputSample(s[i]); return; }
    writeChannel(s, n, (uint8_t*)d, f.f.bytes, f.f, dth);
}
void fromDriver(const void* s, int n, float* o, const Fmt& f) {
    if (f.dbl) { const double* p = (const double*)s; for (int i = 0; i < n; i++) o[i] = (float)p[i]; return; }
    if (f.f.isFloat) { memcpy(o, s, (size_t)n * 4); return; }
    const uint8_t* p = (const uint8_t*)s; const int B = f.f.bytes, up = 32 - (f.f.alignedHigh ? 8 * B : f.f.bits);
    for (int i = 0; i < n; i++, p += B) {
        uint32_t v = 0; for (int b = 0; b < B; b++) v |= (uint32_t)p[f.f.bigEndian ? B - 1 - b : b] << (8 * b);
        o[i] = (float)((double)(int32_t)(v << up) / 2147483648.0);
    }
}

// ---- the sound: set up on the driver's thread while nothing runs, read by the driver's real-time thread
struct Sound {
    std::atomic<OutputStream*> out{nullptr}; std::atomic<InputStream*> in{nullptr};
    std::atomic<int> busy{0};                 // the driver is inside block()
    std::atomic<int64_t> last{0};             // when it last was, in ms
    std::atomic<uint64_t> blocks{0};
    IASIO* drv = nullptr; int nIn = 0, nOut = 0; uint32_t frames = 0; double rate = 0; bool ready = false;
    std::vector<ASIOBufferInfo> buf; std::vector<Fmt> fmt;   // the inputs, then the outputs
} S;

void block(int half, const ASIOTime* t) {
    if (S.busy.fetch_add(1) != 0) {   // the driver comes again while the last block is not finished
        if (OutputStream* o = S.out.load()) o->overloads++;
        S.busy.fetch_sub(1); return;
    }
    half &= 1;
    const auto t0 = std::chrono::steady_clock::now();
    const int n = (int)S.frames;
    if (InputStream* s = S.nIn > 0 ? S.in.load() : nullptr) {
        for (int k = 0; k < S.nIn; k++) fromDriver(S.buf[(size_t)k].buffers[half], n, s->scratch.data() + (size_t)k * S.frames, S.fmt[(size_t)k]);
        if (s->fn) s->hand(n);   // at the engine's rate, also while the card runs faster (upsampling)
    }
    if (OutputStream* s = S.out.load()) {
        if (t && (t->timeInfo.flags & kSamplePositionValid)) {
            double at = (double)(((uint64_t)t->timeInfo.samplePosition.hi << 32) | t->timeInfo.samplePosition.lo);
            if (std::fabs(at - s->nextSample) < 0.5 * n) at = s->nextSample;   // some drivers only estimate it: a real gap is a whole block
            s->clock(at, S.frames);
        }
        float* ch[2] = {s->scratch[0].data(), s->scratch[1].data()};
        const auto r0 = std::chrono::steady_clock::now();
        const bool ups = s->up.on();   // the engine's frames are fewer then (live_rate.h)
        const int made = s->render(ups, ch, S.nOut, n);
        const uint64_t ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - r0).count();
        s->callbacks++; s->framesTotal += (uint64_t)made; s->sumNs += ns;
        if (ns > s->worstNs.load()) s->worstNs = ns;
        if ((uint32_t)made < s->minFrames.load()) s->minFrames = (uint32_t)made;
        if ((uint32_t)made > s->maxFrames.load()) s->maxFrames = (uint32_t)made;
        const int c0 = outFirst(S.nOut); const ChannelFn ef = s->each.load(std::memory_order_relaxed);
        Dither d; d.s = s->ditherState;
        for (int k = 0; k < S.nOut; k++) {
            const float* src = ups ? s->up.out(k) : ef ? ef(s->user, k, S.nOut, n) : nullptr;
            if (!ups && !src && k >= c0 && k < c0 + std::min(2, S.nOut)) src = ch[k - c0];
            const Fmt& f = S.fmt[(size_t)(S.nIn + k)]; void* to = S.buf[(size_t)(S.nIn + k)].buffers[half];
            if (src) toDriver(src, n, to, f, !f.f.isFloat && f.f.bits <= 16 && (s->dither16 || ups) ? &d : nullptr);
            else memset(to, 0, (size_t)n * (size_t)f.f.bytes);
        }
        s->ditherState = d.s;
        // the whole block took longer than it lasts: the driver had to play the old one again
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * S.rate > n) s->overloads++;
    } else {
        for (int k = 0; k < S.nOut; k++) memset(S.buf[(size_t)(S.nIn + k)].buffers[half], 0, (size_t)n * (size_t)S.fmt[(size_t)(S.nIn + k)].f.bytes);
    }
    if (S.ready) S.drv->outputReady();
    S.blocks++; S.last = nowMs();
    S.busy.fetch_sub(1);
}
void waitOut() {   // until the driver is not in block() with a stream that was just taken off
    for (int64_t end = nowMs() + 2000; S.busy.load() && nowMs() < end;) std::this_thread::sleep_for(std::chrono::microseconds(100));
}

// ---- the driver's thread
struct Job { std::mutex m; std::condition_variable cv; bool done = false, left = false; std::function<void(Job&)> run; std::string err; bool ok = false; };
struct Ctl {
    HWND win = nullptr; DWORD tid = 0;
    IASIO* drv = nullptr; uint32_t dev = 0;             // the driver that is loaded
    bool made = false, running = false, panelSeen = false;
    int64_t idle = 0, started = 0, moved = -100000; int again = 0;       // again: resets in a row
    ASIOCallbacks cb{};
} C;
std::mutex gThreadLock; std::thread gThread; std::atomic<bool> gHung{false};

void cbSwitch(ASIOInt32 half, ASIOBool) { block(half, nullptr); }
ASIOTime* cbSwitchTime(ASIOTime* t, ASIOInt32 half, ASIOBool) { block(half, t); return nullptr; }
void cbRate(ASIOSampleRate) { PostMessageW(C.win, kRate, 0, 0); }
ASIOInt32 cbMessage(ASIOInt32 what, ASIOInt32 value, void*, double*) {   // often on the real-time thread: only written down here
    switch (what) {
        case kAsioSelectorSupported:
            return value == kAsioEngineVersion || value == kAsioResetRequest || value == kAsioResyncRequest || value == kAsioLatenciesChanged || value == kAsioSupportsTimeInfo || value == kAsioOverload;
        case kAsioEngineVersion: return 2;
        case kAsioResetRequest: PostMessageW(C.win, kReset, 0, 0); return 1;
        case kAsioResyncRequest: return 1;   // the next block's position says what was lost
        case kAsioLatenciesChanged: PostMessageW(C.win, kLatency, 0, 0); return 1;
        case kAsioSupportsTimeInfo: return 1;
        case kAsioOverload: if (OutputStream* o = S.out.load()) o->overloads++; return 1;
        default: return 0;
    }
}

std::string driverSays(IASIO* d, const char* what) {
    char m[256] = ""; d->getErrorMessage(m); m[255] = 0;
    return m[0] ? std::string(what) + ": " + m : what;
}
IASIO* open(const Entry& e, std::string& err) {
    IASIO* d = nullptr;
    if (FAILED(CoCreateInstance(e.cls, nullptr, CLSCTX_INPROC_SERVER, e.cls, (void**)&d)) || !d) { err = "the ASIO driver does not load"; return nullptr; }   // the class id is the interface id too
    if (d->init(C.win) == ASIOTrue) return d;
    err = driverSays(d, "the ASIO driver finds no device"); d->Release(); return nullptr;
}
bool learn(IASIO* d, uint32_t dev) {   // what the driver says about its card
    ASIOInt32 in = 0, out = 0, mn = 0, mx = 0, pref = 0, step = 0, li = 0, lo = 0; ASIOSampleRate r = 0;
    if (d->getChannels(&in, &out) != ASE_OK || in + out <= 0 || d->getBufferSize(&mn, &mx, &pref, &step) != ASE_OK || pref <= 0) return false;
    if (d->getSampleRate(&r) != ASE_OK) r = 0;
    std::vector<double> rates; for (double x : kRates) if (d->canSampleRate(x) == ASE_OK) rates.push_back(x);
    if (r > 0 && std::find(rates.begin(), rates.end(), r) == rates.end()) rates.push_back(r);
    ASIOChannelInfo ci{}; ci.channel = 0; ci.isInput = out > 0 ? ASIOFalse : ASIOTrue;
    Fmt f; if (d->getChannelInfo(&ci) == ASE_OK) f = fmtOf(ci.type);
    const bool lat = C.made && d == C.drv && d->getLatencies(&li, &lo) == ASE_OK;
    bool fresh;
    {
        std::lock_guard<std::mutex> g(gLock); Entry* e = at(dev); if (!e) return false;
        DeviceInfo& i = e->info; fresh = !e->known; e->known = true;
        i.inChannels = in; i.outChannels = out; i.rate = r; i.rates = rates; i.rateSettable = rates.size() > 1;
        if (mx < mn) mx = mn;
        i.bufferMax = std::min<uint32_t>((uint32_t)std::max(mx, pref), kMostFrames); i.bufferMin = std::min<uint32_t>((uint32_t)std::max(1, std::min(mn, pref)), i.bufferMax);
        e->sizes.clear(); e->step = step > 0 ? (uint32_t)step : 0;
        if (step < 0) for (uint32_t s = i.bufferMin; s <= i.bufferMax; s *= 2) e->sizes.push_back(s);
        else if (step == 0) { e->sizes = {i.bufferMin, std::min<uint32_t>((uint32_t)pref, i.bufferMax), i.bufferMax}; }
        i.bufferSettable = i.bufferMin < i.bufferMax;
        i.buffer = C.made && d == C.drv ? S.frames : e->want ? nearest(*e, e->want) : std::min<uint32_t>((uint32_t)pref, i.bufferMax);
        // the reported delay has the block in it; the engine adds that itself
        if (lat) { i.latency = (uint32_t)std::max<int64_t>(0, (int64_t)lo - (int64_t)S.frames); }
        e->bits = f.f.bits; e->isFloat = f.f.isFloat;
        char rt[32]; snprintf(rt, sizeof rt, "%.0f", r);
        i.physicalFormat = (f.f.isFloat ? std::to_string(f.f.bits) + "-bit float" : std::to_string(f.f.bits) + "-bit integer") + ", " + std::to_string(out) + " ch, " + rt + " Hz, ASIO (Windows does not mix)";
        i.physicalFormats = 1;
    }
    if (fresh) say("devices", dev);   // the lists show its real channels now
    return true;
}

void endSound() {
    if (C.running) { C.running = false; C.drv->stop(); waitOut(); }
    if (C.made) { C.made = false; C.drv->disposeBuffers(); }
    S.buf.clear(); S.fmt.clear(); S.nIn = S.nOut = 0; C.idle = nowMs();
}
void unload() {
    if (!C.drv) return;
    endSound(); C.drv->Release(); C.drv = nullptr; C.dev = 0; C.panelSeen = false; S.drv = nullptr; KillTimer(C.win, kTick);
}
bool load(uint32_t dev, std::string& err) {
    if (C.drv && C.dev == dev) return true;
    const Entry e = copyOf(dev); if (!e.installed) { err = "no such device"; return false; }
    unload();
    Marked m(e.info.uid);
    IASIO* d = open(e, err);
    if (d && !learn(d, dev)) { err = driverSays(d, "the ASIO driver finds no device"); d->Release(); d = nullptr; }
    if (!d) { setGone(dev, true); return false; }
    C.drv = d; C.dev = dev; C.idle = nowMs(); C.again = 0; SetTimer(C.win, kTick, 500, nullptr);
    setGone(dev, false); return true;
}
// is its card there? Another driver that is playing goes on
bool look(uint32_t dev) {
    std::string err; if (!C.made) return load(dev, err);
    if (C.dev == dev) return true;
    const Entry e = copyOf(dev); if (!e.installed) return false;
    Marked m(e.info.uid);
    IASIO* d = open(e, err); const bool ok = d && learn(d, dev);
    if (d) d->Release();
    setGone(dev, !ok); return ok;
}

void fitOut(OutputStream* s) {
    for (auto& v : s->scratch) if (v.size() < kMostFrames) v.assign(kMostFrames, 0.f);
    if (S.nOut > 0) { const Fmt& f = S.fmt[(size_t)S.nIn]; s->vFloat = f.f.isFloat; s->vBits = f.f.bits; s->vBytes = f.f.bytes; s->vAlignedHigh = f.f.alignedHigh; s->vBigEndian = f.f.bigEndian; }
    s->formatText = copyOf(C.dev).info.physicalFormat; s->nextSample = -1;
}
void fitIn(InputStream* s) {
    ASIOInt32 li = 0, lo = 0; if (C.drv->getLatencies(&li, &lo) != ASE_OK) li = (ASIOInt32)S.frames;
    s->dev = C.dev; s->channels = S.nIn; s->rate = S.rate; s->latencyFrames = (uint32_t)std::max<ASIOInt32>(0, li);
    s->scratch.assign((size_t)S.frames * (size_t)S.nIn, 0.f); s->ptrs.resize((size_t)S.nIn);
    for (int k = 0; k < S.nIn; k++) s->ptrs[(size_t)k] = s->scratch.data() + (size_t)k * S.frames;
    s->rated((int)kMostFrames);
}
bool tryBuffers(int in, int out, uint32_t frames) {
    S.buf.assign((size_t)(in + out), ASIOBufferInfo{});
    for (int k = 0; k < in + out; k++) { S.buf[(size_t)k].isInput = k < in ? ASIOTrue : ASIOFalse; S.buf[(size_t)k].channelNum = k < in ? k : k - in; }
    S.nIn = in; S.nOut = out; S.frames = frames;
    return C.drv->createBuffers(S.buf.data(), in + out, (ASIOInt32)frames, &C.cb) == ASE_OK;
}
// the loaded driver's channels are opened and it runs; streams that are on already go on
bool begin(std::string& err) {
    const Entry e = copyOf(C.dev); const int in = e.info.inChannels, out = e.info.outChannels;
    ASIOInt32 mn = 0, mx = 0, pref = 0, step = 0; C.drv->getBufferSize(&mn, &mx, &pref, &step);
    const uint32_t p = std::min<uint32_t>((uint32_t)std::max(1, pref), kMostFrames), want = e.want ? nearest(e, e.want) : p;
    Marked m(e.info.uid);
    C.cb.bufferSwitch = cbSwitch; C.cb.sampleRateDidChange = cbRate; C.cb.asioMessage = cbMessage; C.cb.bufferSwitchTimeInfo = cbSwitchTime;
    S.drv = C.drv; S.ready = false;
    ASIOSampleRate r = 0; S.rate = C.drv->getSampleRate(&r) == ASE_OK && r > 0 ? r : e.info.rate;
    // everything at the size asked for, at the driver's own size, then only the first pair each way
    bool ok = tryBuffers(in, out, want) || (want != p && tryBuffers(in, out, p)) || tryBuffers(std::min(2, in), std::min(2, out), p);
    if (!ok) { err = driverSays(C.drv, "the ASIO driver gives no buffers"); S.buf.clear(); return false; }
    C.made = true; S.fmt.clear();
    for (auto& b : S.buf) {
        ASIOChannelInfo ci{}; ci.channel = b.channelNum; ci.isInput = b.isInput;
        const Fmt f = C.drv->getChannelInfo(&ci) == ASE_OK ? fmtOf(ci.type) : Fmt{SampleFormat(), false, false};
        if (!f.ok || !b.buffers[0] || !b.buffers[1]) { err = "the ASIO driver uses a sample format that Fortuan does not play"; endSound(); return false; }
        S.fmt.push_back(f);
        if (!b.isInput) for (void* h : b.buffers) memset(h, 0, (size_t)S.frames * (size_t)f.f.bytes);
    }
    S.ready = C.drv->outputReady() == ASE_OK;
    learn(C.drv, C.dev);
    if (OutputStream* s = S.out.load()) fitOut(s);
    if (InputStream* s = S.in.load()) fitIn(s);
    S.last = nowMs(); S.blocks = 0; C.started = nowMs(); C.running = true;
    if (C.drv->start() != ASE_OK) { err = driverSays(C.drv, "the ASIO driver does not start"); C.running = false; endSound(); return false; }
    return true;
}
// the driver asked for it, or it fell silent: from the start, with the size its own window was set to
void again(bool newSize) {
    const uint32_t dev = C.dev; if (!dev) return;
    if (!S.out.load() && !S.in.load()) { if (!C.panelSeen) unload(); else learn(C.drv, dev); return; }   // read again at the next use
    if (C.again && nowMs() - C.started > 10000) C.again = 0;
    if (++C.again > 5) return;   // a driver that asks at every start
    const int tries = C.again; const bool seen = C.panelSeen; const Entry was = copyOf(dev);
    unload();
    if (newSize) { std::lock_guard<std::mutex> g(gLock); if (Entry* e = at(dev)) e->want = 0; }
    std::string err; bool ok = load(dev, err) && begin(err);
    C.again = tries; C.panelSeen = seen;
    if (!ok) { unload(); setGone(dev, true); return; }
    const Entry is = copyOf(dev);
    if (is.info.rate != was.info.rate) say("rate", dev);
    if (is.info.buffer != was.info.buffer) say("buffer", dev);
    if (is.info.physicalFormat != was.info.physicalFormat) say("format", dev);
}
void tick() {
    if (!C.drv) return;
    const int64_t now = nowMs();
    if (C.running) {
        if (!S.out.load() && !S.in.load()) { endSound(); return; }   // whoever asked for it did not wait
        if (S.busy.load()) return;
        const bool moved = now - C.moved < 5000;   // a device came or went just now: silence may mean that it was this one
        if (now - S.last.load() < (moved && !C.again ? 500 : 2000)) return;
        if (C.again < 2) { again(false); return; }   // back from sleep, mostly; a card that was pulled does not open and is gone there
        const uint32_t dev = C.dev; unload(); setGone(dev, true);
    } else if (!C.panelSeen && now - C.idle > 3000) unload();
}

LRESULT CALLBACK proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
        case kJob: {
            std::unique_ptr<std::shared_ptr<Job>> p((std::shared_ptr<Job>*)b); Job& j = **p;
            j.run(j);
            { std::lock_guard<std::mutex> g(j.m); j.done = true; } j.cv.notify_all(); gHung = false; return 0;
        }
        case kReset: { MSG x; while (PeekMessageW(&x, w, kReset, kReset, PM_REMOVE)) {} again(true); return 0; }
        case kRate:
            if (C.drv) {
                ASIOSampleRate r = 0; const double was = copyOf(C.dev).info.rate;
                if (C.drv->getSampleRate(&r) == ASE_OK && r > 0 && r != was) { S.rate = r; learn(C.drv, C.dev); if (InputStream* s = S.in.load()) s->rate = r; say("rate", C.dev); }
            }
            return 0;
        case kLatency:
            if (C.made) {
                learn(C.drv, C.dev); ASIOInt32 li = 0, lo = 0;
                if (InputStream* s = S.in.load()) if (C.drv->getLatencies(&li, &lo) == ASE_OK) s->latencyFrames = (uint32_t)std::max<ASIOInt32>(0, li) / (uint32_t)s->down.factor() + (uint32_t)s->down.delay();
                say("latency", C.dev);
            }
            return 0;
        case WM_TIMER:
            if (a == kTick) tick();
            if (a == kArrived) {
                KillTimer(w, kArrived); std::vector<uint32_t> away;
                { std::lock_guard<std::mutex> g(gLock); for (auto& e : gAll) if (e.gone && !e.crashed) away.push_back(e.info.id); }
                for (uint32_t d : away) look(d);
            }
            return 0;
        case WM_DEVICECHANGE: if (a == DBT_DEVNODES_CHANGED || a == DBT_DEVICEARRIVAL) { C.moved = nowMs(); SetTimer(w, kArrived, 1500, nullptr); } return TRUE;   // drivers need a moment after the plug
        case WM_CLOSE: unload(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, a, b);
}
bool ensureThread() {
    std::lock_guard<std::mutex> g(gThreadLock);
    if (C.win) return true;
    std::mutex m; std::condition_variable cv; bool up = false;
    gThread = std::thread([&] {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        WNDCLASSW wc{}; wc.lpfnWndProc = proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"FortuanAsio"; RegisterClassW(&wc);
        // a top window, so that Windows tells it about devices; it is never shown
        const HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, L"FortuanAsio", L"", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
        { std::lock_guard<std::mutex> l(m); C.win = w; C.tid = GetCurrentThreadId(); up = true; cv.notify_all(); }
        MSG x; while (w && GetMessageW(&x, nullptr, 0, 0) > 0) { TranslateMessage(&x); DispatchMessageW(&x); }
        if (w) DestroyWindow(w);
        CoUninitialize();
    });
    { std::unique_lock<std::mutex> l(m); cv.wait(l, [&] { return up; }); }
    if (!C.win) { gThread.join(); return false; }
    return true;
}
// runs f on the driver's thread; false when it does not come back in time (f then finds job.left and undoes its work)
bool ask(int ms, std::function<void(Job&)> f, std::string& err) {
    if (gHung.load() || !ensureThread()) { err = "the ASIO driver does not answer"; return false; }
    auto j = std::make_shared<Job>(); j->run = std::move(f);
    auto* p = new std::shared_ptr<Job>(j);
    if (!PostMessageW(C.win, kJob, 0, (LPARAM)p)) { delete p; err = "the ASIO driver does not answer"; return false; }
    std::unique_lock<std::mutex> l(j->m);
    if (!j->cv.wait_for(l, std::chrono::milliseconds(ms), [&] { return j->done; })) { j->left = true; gHung = true; err = "the ASIO driver does not answer"; return false; }
    if (!j->ok) err = j->err;
    return j->ok;
}
void stopIfUnused() {
    std::string e;
    if (!S.out.load() && !S.in.load()) ask(5000, [](Job& j) { if (!S.out.load() && !S.in.load()) endSound(); j.ok = true; }, e);
}
bool known(uint32_t dev) {   // the driver was asked at least once, now if need be; false: its card is not there
    Entry e = copyOf(dev);
    if (!e.installed || e.gone) return false;
    if (e.known) return true;
    if (e.crashed) {
        if (nowMs() - gFirstScan < 20000) return false;
        std::lock_guard<std::mutex> g(gLock); at(dev)->crashed = false;
    }
    std::string err; return ask(patience(), [dev](Job& j) { j.ok = look(dev); }, err);
}
}  // namespace

void onChange(PostFn f) { gPost = f; }

void list(std::vector<DeviceInfo>& out) {
    std::lock_guard<std::mutex> g(gLock); scan();
    for (auto& e : gAll) if (e.installed && !e.gone) out.push_back(e.info);
}
uint32_t byUid(const std::string& uid) {
    uint32_t id = 0;
    { std::lock_guard<std::mutex> g(gLock); scan(); for (auto& e : gAll) if (e.installed && e.info.uid == uid) id = e.info.id; }
    return id && known(id) ? id : 0;
}
DeviceInfo info(uint32_t dev) { return known(dev) ? copyOf(dev).info : DeviceInfo(); }
bool present(uint32_t dev) { const Entry e = copyOf(dev); return e.installed && !e.gone; }

bool setRate(uint32_t dev, double rate, double& now, std::string& err) {
    now = info(dev).rate; if (now == rate) return true;
    const bool ok = ask(patience(), [dev, rate](Job& j) {
        if (C.made && C.dev != dev) { j.err = "another ASIO device is in use"; return; }
        if (!load(dev, j.err)) return;
        if (C.drv->canSampleRate(rate) != ASE_OK) { j.err = "the device does not take this rate"; return; }
        const bool was = C.made; endSound();
        const ASIOError r = C.drv->setSampleRate(rate);
        if (r != ASE_OK) j.err = r == ASE_InvalidMode ? "the device follows an external clock" : driverSays(C.drv, "the rate is not taken");
        learn(C.drv, dev);
        std::string e; if (was && !begin(e)) { j.err = e; return; }
        j.ok = r == ASE_OK;
    }, err);
    now = copyOf(dev).info.rate; return ok && now == rate;
}
bool setBuffer(uint32_t dev, uint32_t frames, uint32_t& now, std::string& err) {   // taken at the next start of the output
    if (!known(dev)) { now = 0; err = "no such device"; return false; }
    std::lock_guard<std::mutex> g(gLock); Entry* e = at(dev);
    now = e->info.buffer = e->want = nearest(*e, frames);
    if (now != frames) err = "the driver's nearest size is " + std::to_string(now);
    return now == frames;
}
std::vector<PhysFormat> formats(uint32_t dev) {
    std::vector<PhysFormat> v; if (!known(dev)) return v;
    const Entry e = copyOf(dev);
    for (double r : e.info.rates) { PhysFormat p; p.rate = r; p.bits = e.bits; p.isFloat = e.isFloat; p.mixable = false; p.channels = e.info.outChannels; v.push_back(p); }
    return v;
}
int bits(uint32_t dev) { const Entry e = copyOf(dev); return e.isFloat ? 0 : e.bits; }
bool panel(uint32_t dev, std::string& err) {   // not waited for: many drivers come back only when the window is closed
    if (!known(dev)) { err = "the device is not connected"; return false; }
    if (gHung.load() || !ensureThread()) { err = "the ASIO driver does not answer"; return false; }
    auto j = std::make_shared<Job>();
    j->run = [dev](Job&) { std::string e; if (C.made && C.dev != dev) return; if (load(dev, e)) { C.panelSeen = true; C.drv->controlPanel(); } };
    auto* p = new std::shared_ptr<Job>(j);
    if (PostMessageW(C.win, kJob, 0, (LPARAM)p)) return true;
    delete p; err = "the ASIO driver does not answer"; return false;
}

bool startOut(OutputStream* s, std::string& err) {
    const uint32_t dev = s->dev;
    const bool ok = ask(patience(), [s, dev](Job& j) {
        if (C.made && C.dev != dev) endSound();   // only an input can still be on another driver: the output decides
        if (!load(dev, j.err)) return;
        const Entry e = copyOf(dev);
        if (C.made && (e.want ? nearest(e, e.want) != S.frames : false)) endSound();   // another size was chosen meanwhile
        s->up.begin(copyOf(dev).info.outChannels, (int)kMostFrames);   // once a start: filters that the engine ended stay ended at a driver's restart
        if (C.made) fitOut(s);
        { std::lock_guard<std::mutex> g(j.m); if (j.left) return; S.out = s; }
        if (!C.made && !begin(j.err)) { S.out = nullptr; return; }
        if (S.nOut < 1) { S.out = nullptr; j.err = "this device has no outputs"; return; }
        j.ok = true;
    }, err);
    if (!ok) stopOut(s);
    s->running = ok; return ok;
}
bool startIn(InputStream* s, std::string& err) {
    const uint32_t dev = s->dev;
    const bool ok = ask(patience(), [s, dev](Job& j) {
        if (C.made && C.dev != dev) { j.err = "one ASIO device at a time: record from the one that plays"; return; }
        if (!load(dev, j.err)) return;
        if (copyOf(dev).info.inChannels < 1) { j.err = "this device has no inputs"; return; }
        if (C.made) fitIn(s);
        { std::lock_guard<std::mutex> g(j.m); if (j.left) return; S.in = s; }
        if (!C.made && !begin(j.err)) { S.in = nullptr; return; }
        j.ok = true;
    }, err);
    if (!ok) stopIn(s);
    s->running = ok; return ok;
}
void stopOut(OutputStream* s) { OutputStream* x = s; if (S.out.compare_exchange_strong(x, nullptr)) { waitOut(); stopIfUnused(); } }
void stopIn(InputStream* s) { InputStream* x = s; if (S.in.compare_exchange_strong(x, nullptr)) { waitOut(); stopIfUnused(); } }

void shutdown() {
    std::lock_guard<std::mutex> g(gThreadLock);
    if (!C.win) return;
    const HANDLE h = (HANDLE)gThread.native_handle();
    PostMessageW(C.win, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(h, 3000) == WAIT_OBJECT_0) gThread.join(); else gThread.detach();   // a driver that hangs does not keep the program open
    C.win = nullptr;
}

}  // namespace asio
}  // namespace al
#endif  // _WIN32 && AL_WASAPI
