// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The parts of the LV2 host that stand on their own (lv2_format.cpp puts them together): numbers for addresses, messages
// between threads without locks, work a plug-in does beside the sound, and its settings as one piece of memory.
#pragma once
#include "lv2_world.h"
#include "lv2/atom/atom.h"
#include "lv2/core/lv2.h"
#include "lv2/state/state.h"
#include "lv2/urid/urid.h"
#include "lv2/worker/worker.h"
#include <atomic>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace al::lv2 {

// ---- addresses as numbers: the same number for the same address in the whole program
LV2_URID mapUri(const char* uri);
const char* unmapUri(LV2_URID id);
extern LV2_URID_Map gMap;
extern LV2_URID_Unmap gUnmap;
struct Ids {   // those the host uses itself
    LV2_URID Bool, Chunk, Double, Float, Int, Long, Literal, Object, Blank, Path, Property, Resource, Sequence, String, Tuple, Uri, Urid, Vector, eventTransfer, atomTransfer, frameTime, floatProtocol, midi,
        patchSet, patchGet, patchPut, patchProperty, patchValue, patchBody, stateChanged, position, tFrame, tSpeed, tBar, tBarBeat, tBeat, tBeatUnit, tBeatsPerBar, tTempo,
        sampleRate, minBlock, maxBlock, nominalBlock, sequenceSize, scaleFactor, updateRate;
    static const Ids& get();
};
double numberOf(LV2_URID type, const void* body, uint32_t size, bool& ok);   // an atom's number

// ---- a pipe of messages from one thread to one other
class Pipe {
public:
    void size(size_t n) { b_.assign(n, 0); r_ = 0; w_ = 0; }   // (while nobody uses it)
    bool any() const { return r_.load(std::memory_order_relaxed) != w_.load(std::memory_order_acquire); }
    bool put(uint32_t a, uint32_t b, uint32_t n, const void* data) {
        const uint32_t head[3] = {n, a, b};
        const size_t w = w_.load(std::memory_order_relaxed), r = r_.load(std::memory_order_acquire);
        if (b_.size() < w - r + sizeof head + n) return false;
        in(w, head, sizeof head); in(w + sizeof head, data, n);
        w_.store(w + sizeof head + n, std::memory_order_release);
        return true;
    }
    // what is in it now. A block reads up to here: what is written meanwhile waits for the next block, or a busy window or
    // helper could keep the sound thread reading
    size_t now() const { return w_.load(std::memory_order_acquire); }
    // the next one, into memory that is large enough for the whole pipe; upTo: from now()
    bool get(uint32_t& a, uint32_t& b, uint32_t& n, void* data) { return get(a, b, n, data, now()); }
    bool get(uint32_t& a, uint32_t& b, uint32_t& n, void* data, size_t upTo) {
        const size_t r = r_.load(std::memory_order_relaxed);
        if (r == upTo) return false;
        uint32_t head[3]; out(r, head, sizeof head);
        n = head[0]; a = head[1]; b = head[2];
        out(r + sizeof head, data, n);
        r_.store(r + sizeof head + n, std::memory_order_release);
        return true;
    }
    size_t room() const { return b_.size(); }
private:
    void in(size_t at, const void* d, size_t n) { if (!n) return; at %= b_.size(); const size_t k = n < b_.size() - at ? n : b_.size() - at; memcpy(&b_[at], d, k); if (n > k) memcpy(&b_[0], (const char*)d + k, n - k); }
    void out(size_t at, void* d, size_t n) const { if (!n) return; at %= b_.size(); const size_t k = n < b_.size() - at ? n : b_.size() - at; memcpy(d, &b_[at], k); if (n > k) memcpy((char*)d + k, &b_[0], n - k); }
    std::vector<uint8_t> b_;
    std::atomic<size_t> r_{0}, w_{0};
};

class Sem {   // sleeps until it is told; telling it never waits
public:
    Sem(); ~Sem();
    void post(); void wait();
private:
    void* s_;
};

// ---- what a plug-in wants done beside the sound (loading a sample, planning a transform)
class Worker {
public:
    ~Worker() { stop(); }
    void start(LV2_Handle h, const LV2_Worker_Interface* i);
    void stop();
    bool on() const { return i_ != nullptr; }
    std::atomic<bool> now{false};              // an export: done at once
    LV2_Worker_Status ask(uint32_t n, const void* d);   // from its run()
    void answers();                            // after each run()
private:
    void loop();
    static LV2_Worker_Status respond(LV2_Worker_Respond_Handle h, uint32_t n, const void* d);
    LV2_Handle h_ = nullptr; const LV2_Worker_Interface* i_ = nullptr;
    Pipe todo_, done_; std::vector<uint64_t> mine_, theirs_;
    Sem sem_; std::atomic<bool> end_{false}; std::thread t_;
};

// ---- settings
struct Value { LV2_URID key = 0, type = 0; uint32_t flags = 0, size = 0; std::vector<uint64_t> data; const void* body() const { return data.data(); } };
void setBody(Value& v, const void* d, size_t n);
struct Settings {
    std::vector<std::pair<std::string, double>> controls;   // by symbol
    std::vector<std::pair<std::string, double>> params;     // by address
    std::vector<Value> values;
    std::vector<std::pair<std::string, std::string>> files; // made by the plug-in: name, content
    std::vector<uint8_t> pack() const;
    bool unpack(const uint8_t* d, size_t n);
};
void walkIds(LV2_URID type, void* body, uint32_t size, const std::function<LV2_URID(LV2_URID)>& f, const Ids& before);   // every number of an address inside an atom's body
bool atomOf(const ttl::Graph& g, const ttl::Node& n, Value& out, int depth = 0);                        // a value written as text (presets)
// A preset, or the plug-in's own first settings: the subject's ports and state
void settingsOf(const ttl::Graph& g, const std::string& subject, Settings& out);

// ---- the files of one plug-in: a folder of its own while it lives, and names in its settings that mean the same on another computer
class Files {
public:
    ~Files();
    std::string bundle;          // ends in a slash
    std::string make(const std::string& rel);
    std::string shorten(const std::string& path) const;
    std::string full(const std::string& name);
    bool take(Settings& s) const;       // its files into the settings; false (and none) when they are too large for a song
    void put(const Settings& s);        // and back
private:
    std::string dir();
    std::string dir_;
};
char* copyText(const std::string& s);
}  // namespace al::lv2
