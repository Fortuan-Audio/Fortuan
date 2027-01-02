// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// LV2 plug-ins behind the AudioLab plug-in interface (plugin_api.h). LV2 (native/third_party/lv2, ISC licence) is a small C
// interface; everything about a plug-in stands in text files beside its program (lv2_world.h). How Fortuan keeps to it:
//   - A plug-in is made for one sample rate and one largest block. When either changes it is made again, with its settings.
//   - Its dials are ports: a float each, which the host writes before a block. Newer ones take messages instead (patch:Set).
//     Both are 0..1 here, as in every other format.
//   - Notes, the song's place and messages go in one list of events for each port, ordered by time.
//   - One that has a single input and a single output is made twice, so that a stereo track stays stereo. The second one runs
//     from the first block on in which left and right differ.
//   - Its window is a second program beside it. It asks nothing by itself: some 30 times a second it is told what moved and is
//     given time, only while it is open.
#include "plugin_api.h"
#include "live_tools.h"
#include "win_load.h"
#include "lv2_parts.h"
#include "lv2_view.h"
#include "lv2/atom/util.h"
#include "lv2/buf-size/buf-size.h"
#include "lv2/data-access/data-access.h"
#include "lv2/event/event.h"
#include "lv2/instance-access/instance-access.h"
#include "lv2/log/log.h"
#include "lv2/options/options.h"
#include "lv2/resize-port/resize-port.h"
#include "lv2/ui/ui.h"
#include "lv2/uri-map/uri-map.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <limits>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"   // the way before atoms is spoken too
#endif

namespace al {
namespace {
using namespace lv2;
namespace fs = std::filesystem;

// ---- a program file
void* openFile(const std::string& path, std::string& err) {
#ifdef _WIN32
    void* l = (void*)LoadLibraryExW(fs::u8path(path).wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!l) err = winLoadError(GetLastError());
#else
    void* l = dlopen(path.c_str(), RTLD_LOCAL | RTLD_NOW);
    if (!l) { const char* e = dlerror(); err = e ? e : "the file could not be loaded"; }
#endif
    return l;
}
void* symbolOf(void* lib, const char* name) {
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

uint32_t oldId(LV2_URI_Map_Callback_Data, const char*, const char* uri) { return mapUri(uri); }
LV2_URI_Map_Feature gOldMap{nullptr, oldId};
LV2_Event_Feature gEvents{nullptr, [](LV2_Event_Callback_Data, LV2_Event*) -> uint32_t { return 1; }, [](LV2_Event_Callback_Data, LV2_Event*) -> uint32_t { return 0; }};
int quiet(LV2_Log_Handle, LV2_URID, const char*, ...) { return 0; }
int quietV(LV2_Log_Handle, LV2_URID, const char*, va_list) { return 0; }
LV2_Log_Log gLog{nullptr, quiet, quietV};
LV2_State_Free_Path gFree{nullptr, [](LV2_State_Free_Path_Handle, char* p) { free(p); }};
const LV2_Feature kMap{LV2_URID__map, &gMap}, kUnmap{LV2_URID__unmap, &gUnmap}, kOldMap{LV2_URI_MAP_URI, &gOldMap}, kLog{LV2_LOG__log, &gLog}, kFree{LV2_STATE__freePath, &gFree};

struct Library {   // one per file, kept while a plug-in of it lives
    void* lib = nullptr;
    LV2_Descriptor_Function each = nullptr;
    const LV2_Lib_Descriptor* all = nullptr;
    ~Library() {
        if (all && all->cleanup) all->cleanup(all->handle);
        if (!lib) return;
#ifdef _WIN32
        FreeLibrary((HMODULE)lib);
#else
        dlclose(lib);
#endif
    }
    static std::shared_ptr<Library> open(const std::string& file, const std::string& bundle, std::string& err) {
        static std::map<std::string, std::weak_ptr<Library>> known;
        const std::string key = file + "\n" + bundle;
        if (auto l = known[key].lock()) return l;
        auto l = std::make_shared<Library>();
        l->lib = openFile(file, err); if (!l->lib) return nullptr;
        if (auto f = (LV2_Lib_Descriptor_Function)symbolOf(l->lib, "lv2_lib_descriptor")) { static const LV2_Feature* const list[] = {&kMap, &kUnmap, &kLog, nullptr}; l->all = f(bundle.c_str(), list); }
        l->each = (LV2_Descriptor_Function)symbolOf(l->lib, "lv2_descriptor");
        if (!l->all && !l->each) { err = "no LV2 plug-in in this file"; return nullptr; }
        known[key] = l;
        return l;
    }
    const LV2_Descriptor* find(const std::string& uri) const {
        for (uint32_t i = 0; i < 100000; i++) {
            const LV2_Descriptor* d = all ? all->get_plugin(all->handle, i) : each(i);
            if (!d) break;
            if (d->URI && uri == d->URI) return d;
        }
        return nullptr;
    }
};

std::vector<std::string> folders() {
    std::vector<std::string> v;
    if (const char* p = getenv("LV2_PATH")) {
#ifdef _WIN32
        const char sep = ';';
#else
        const char sep = ':';
#endif
        std::string s = p, one;
        for (char c : s + sep) { if (c != sep) { one += c; continue; } if (!one.empty()) v.push_back(one); one.clear(); }
    }
#if defined(__APPLE__)
    if (const char* home = getenv("HOME")) { v.push_back(std::string(home) + "/Library/Audio/Plug-Ins/LV2"); v.push_back(std::string(home) + "/.lv2"); }
    v.push_back("/Library/Audio/Plug-Ins/LV2"); v.push_back("/usr/local/lib/lv2"); v.push_back("/opt/homebrew/lib/lv2");
#elif defined(_WIN32)
    if (const char* d = getenv("APPDATA")) v.push_back(std::string(d) + "\\LV2");
    if (const char* d = getenv("CommonProgramFiles")) v.push_back(std::string(d) + "\\LV2");
#else
    if (const char* home = getenv("HOME")) v.push_back(std::string(home) + "/.lv2");
    v.push_back("/usr/lib/lv2"); v.push_back("/usr/lib64/lv2"); v.push_back("/usr/local/lib/lv2"); v.push_back("/usr/local/lib64/lv2");
    for (const char* a : {"x86_64-linux-gnu", "aarch64-linux-gnu"}) v.push_back(std::string("/usr/lib/") + a + "/lv2");
    if (getenv("FLATPAK_ID")) v.push_back("/app/extensions/Plugins/lv2");   // the plug-ins Flathub has
#endif
    return v;
}

uint32_t numberFor(const std::string& s) { uint32_t h = 2166136261u; for (char c : s) h = (h ^ (uint8_t)c) * 16777619u; return h; }   // FNV-1a: the same dial, the same number, always

PluginInfo infoOf(const Plug& d, const std::string& path) {
    PluginInfo p;
    p.format = "lv2"; p.path = path; p.uid = d.uri; p.name = d.name; p.vendor = d.maker; p.version = d.version; p.categories = d.cats; p.sdk = "LV2";
    p.isInstrument = d.instrument; p.isEffect = d.effect;
    return p;
}

// one dial, wherever it lives
struct Dial {
    uint32_t id = 0; int port = -1; LV2_URID uri = 0, type = 0; std::string name, unit;
    double lo = 0, hi = 1, def = 0; bool log = false, whole = false, toggled = false, listed = false, perRate = false, hidden = false;
    std::vector<std::pair<float, std::string>> points;
    std::atomic<double> want{0}, live{0};            // set by the hand; what plays (a lane may move it elsewhere)
    std::atomic<uint32_t> seq{0}, seen{0};           // a value set, and heard by the audio thread
    double lane = 0; bool fromLane = false;          // audio thread: a message still to send
    double told = std::numeric_limits<double>::quiet_NaN(); bool held = false; uint64_t until = 0;   // main thread: its window

    double norm(double v) const {
        if (!(hi > lo)) return 0;
        if (listed) return points.size() > 1 ? (double)nearest(v) / (double)(points.size() - 1) : 0;
        v = std::clamp(v, lo, hi);
        return log ? std::log(v / lo) / std::log(hi / lo) : (v - lo) / (hi - lo);
    }
    double plain(double n) const {
        n = std::isfinite(n) ? std::clamp(n, 0.0, 1.0) : 0;
        if (toggled) return n >= 0.5 ? hi : lo;
        if (listed) return points[(size_t)std::lround(n * (double)(points.size() - 1))].first;
        const double v = log ? lo * std::pow(hi / lo, n) : lo + n * (hi - lo);
        return whole ? std::clamp(std::round(v), lo, hi) : v;
    }
    size_t nearest(double v) const { size_t b = 0; for (size_t i = 1; i < points.size(); i++) if (std::fabs(points[i].first - v) < std::fabs(points[b].first - v)) b = i; return b; }
    int steps() const { return toggled ? 1 : listed ? (int)points.size() - 1 : whole ? (int)std::clamp(std::round(hi - lo), 1.0, 100000.0) : 0; }
    double shown() const { return seq.load(std::memory_order_acquire) != seen.load(std::memory_order_acquire) ? want.load() : live.load(); }
    std::string text(double n) const {
        const double v = plain(n);
        if (!points.empty()) { const size_t i = nearest(v); if (listed || std::fabs(points[i].first - v) <= 1e-6 * std::max(1.0, std::fabs(v))) if (!points[i].second.empty()) return points[i].second; }
        if (toggled) return n >= 0.5 ? "On" : "Off";
        const double a = std::fabs(v); char b[64];
        std::snprintf(b, sizeof b, whole || a >= 1000 ? "%.0f" : a >= 100 ? "%.1f" : a >= 1 || a == 0 ? "%.2f" : "%.3f", v);
        return unit.empty() ? b : std::string(b) + (unit == "%" ? "" : " ") + unit;
    }
};

// ---- a list of events for a port
struct Seq {
    const Port* p = nullptr; std::vector<uint64_t> mem; uint32_t cap = 0;
    LV2_Event_Buffer old{};   // the way before atoms
    LV2_Atom_Sequence* s() { return (LV2_Atom_Sequence*)mem.data(); }
    const LV2_Atom_Sequence* s() const { return (const LV2_Atom_Sequence*)mem.data(); }
    void size(uint32_t n) { cap = n; mem.assign(n / 8 + 1, 0); }
    void* where() { return p->kind == Port::Event ? (void*)&old : (void*)mem.data(); }
    void clear() {
        if (p->kind == Port::Event) { old = {}; old.data = (uint8_t*)mem.data(); old.header_size = sizeof old; old.capacity = cap; return; }
        s()->atom.type = Ids::get().Sequence; s()->atom.size = sizeof(LV2_Atom_Sequence_Body); s()->body.unit = 0; s()->body.pad = 0;
    }
    void offer() {   // to be written
        if (p->kind == Port::Event) { clear(); return; }
        s()->atom.type = Ids::get().Chunk; s()->atom.size = cap - (uint32_t)sizeof(LV2_Atom); s()->body.unit = 0; s()->body.pad = 0;
    }
    bool add(int64_t frame, uint32_t type, uint32_t n, const void* body) {
        if (p->kind == Port::Event) {
            const uint32_t all = (uint32_t)(sizeof(LV2_Event) + n + 7) & ~7u;
            if (type > 65535 || n > 65535 || old.size + all > cap) return false;
            LV2_Event e{}; e.frames = (uint32_t)frame; e.type = (uint16_t)type; e.size = (uint16_t)n;
            memcpy(old.data + old.size, &e, sizeof e); memcpy(old.data + old.size + sizeof e, body, n);
            old.size += all; old.event_count++;
            return true;
        }
        const uint32_t at = (uint32_t)sizeof(LV2_Atom) + s()->atom.size, all = ((uint32_t)sizeof(LV2_Atom_Event) + n + 7) & ~7u;
        if (at + (size_t)all > cap) return false;
        uint8_t* q = (uint8_t*)mem.data() + at; LV2_Atom_Event e{}; e.time.frames = frame; e.body.size = n; e.body.type = type;
        memcpy(q, &e, sizeof e); if (n) memcpy(q + sizeof e, body, n);
        s()->atom.size += all;
        return true;
    }
};

// a small object as an atom, made without memory of its own
struct Object {
    alignas(8) uint8_t b[512]; uint32_t n = 8;
    explicit Object(LV2_URID type) { const LV2_URID h[2] = {0, type}; memcpy(b, h, 8); }
    template <class T> void add(LV2_URID key, LV2_URID type, T v) {
        static_assert(sizeof(T) <= 8, "");
        if (n + 24 > sizeof b) return;
        const uint32_t h[4] = {key, 0, (uint32_t)sizeof(T), type}; memset(b + n, 0, 24); memcpy(b + n, h, 16); memcpy(b + n + 16, &v, sizeof v); n += 24;
    }
    void number(LV2_URID key, LV2_URID type, double v) {
        const Ids& k = Ids::get();
        if (type == k.Float) add(key, type, (float)v); else if (type == k.Double) add(key, type, v); else if (type == k.Long) add(key, type, (int64_t)std::llround(v)); else add(key, type, (int32_t)std::lround(v));
    }
};

double gRate = 48000; int gBlock = 1024;   // as the last plug-in was asked for: a new one starts with these

class Instance : public PluginInstance {
public:
    PluginInfo pinfo;
    Plug d;
    std::shared_ptr<Library> lib;
    const LV2_Descriptor* desc = nullptr;

    ~Instance() override { closeEditor(); std::lock_guard<std::mutex> g(procM_); drop(); }

    bool start(const ttl::Graph& g, std::string& err) {
        files_.bundle = d.dir;
        desc = lib->find(d.uri); if (!desc) { err = "no such plug-in in this file"; return false; }
        const size_t n = d.ports.size();
        ctl_.assign(n, 0); spare_.assign(n, 0); out_ = std::vector<std::atomic<float>>(n);
        for (const Port& p : d.ports) {
            if (p.kind == Port::Control) {
                ctl_[p.index] = p.def;
                if (p.in && p.fed == Port::No) dialOf(p); else if (!p.in) outs_.push_back(p.index);
                if (p.fed == Port::Latency) latPort_ = (int)p.index;
            } else if (p.kind == Port::Audio) {
                if (!p.in) audioOut_.push_back(p.index); else if (!p.side) audioIn_.push_back(p.index);
            } else if (p.kind == Port::Atom || p.kind == Port::Event) {
                seqs_.emplace_back(); Seq& s = seqs_.back(); s.p = &p; s.size(std::max(p.room, 1u << 16) + 64);
                if (p.in && p.midi && (!notes_ || (p.main && !notes_->p->main))) notes_ = &s;
                if (p.in && p.kind == Port::Atom && (!hears_ || (p.main && !hears_->p->main))) hears_ = &s;
                if (!p.in && p.kind == Port::Atom && says_ < 0) says_ = (int)p.index;
            }
        }
        if (hears_) for (const Param& p : d.params) dialOf(p);
        for (Dial& x : dials_) index_[x.id] = &x;
        twice_ = audioIn_.size() == 1 && audioOut_.size() == 1;
        fromUi_.size(1 << 18); toUi_.size(1 << 19); inMsg_.assign((1 << 18) / 8 + 1, 0); uiMsg_.assign((1 << 19) / 8 + 1, 0);
        state_ = desc->extension_data ? (const LV2_State_Interface*)desc->extension_data(LV2_STATE__interface) : nullptr;
        {
            std::lock_guard<std::mutex> l(procM_);
            if (!make(gRate, gBlock, err)) return false;
        }
        if (d.hasDefaultState) { Settings s; settingsOf(g, d.uri, s); s.controls.clear(); apply(s); }
        return true;
    }

    const PluginInfo& info() const override { return pinfo; }
    BusLayout buses() const override {
        BusLayout b;
        b.mainInChannels = (int)std::min<size_t>(audioIn_.size(), 2); b.mainOutChannels = (int)std::min<size_t>(audioOut_.size(), 2);
        if (twice_) b.mainInChannels = b.mainOutChannels = 2;
        b.audioIns = b.mainInChannels ? 1 : 0; if (audioOut_.empty()) b.mainOutChannels = b.mainInChannels;
        b.audioOuts = b.mainOutChannels ? 1 : 0; b.eventIns = notes_ ? 1 : 0;
        return b;
    }

    // ---- dials
    std::vector<ParamInfo> params() const override {
        std::vector<ParamInfo> v;
        for (const Dial& x : dials_) { ParamInfo p; p.id = x.id; p.name = x.name; p.units = x.unit; p.defaultValue = x.norm(x.def); p.steps = x.steps(); p.hidden = x.hidden; v.push_back(std::move(p)); }
        return v;
    }
    double getParam(uint32_t id) const override { const Dial* x = find(id); return x ? x->norm(x->want) : 0; }
    std::string paramText(uint32_t id, double v) const override { const Dial* x = find(id); return x ? x->text(v) : std::string(); }
    void setParam(uint32_t id, double v) override {
        Dial* x = find(id); if (!x) return;
        touch(id); set(*x, x->plain(v));
    }
    void automate(uint32_t id, double v) override {
        Dial* x = find(id); if (!x) return;
        const double p = x->plain(v);
        if (x->port >= 0) ctl_[(size_t)x->port] = value(*x, p);
        else { x->fromLane = x->fromLane || p != x->live.load(std::memory_order_relaxed); x->lane = p; }
        x->live.store(p, std::memory_order_relaxed);
    }

    // ---- sound
    bool prepare(double sr, int block, bool offline, std::string& err) override {
        gRate = sr; gBlock = block = std::max(block, 16);
        const bool again = !copies_[0].h || sr != rate_ || block > block_;
        void* parent = parent_; auto resized = resized_; double scale = scale_;
        if (again) {
            Settings s; const bool had = copies_[0].h != nullptr; if (had) read(s);
            const bool open = gui_.h != nullptr;
            closeEditor();
            { std::lock_guard<std::mutex> g(procM_); if (!make(sr, block, err)) { why_ = err; return false; } }
            if (had) apply(s);
            if (open) { int w = 0, h = 0; std::string e; scale_ = scale; if (openEditor(parent, w, h, resized, e) && resized_) resized_(w, h); }
        }
        std::lock_guard<std::mutex> g(procM_);
        offline_ = offline;
        for (Copy& c : copies_) c.work.now = offline;
        off();
        on();
        run(std::min(64, block_), ProcessContext(), true);   // silent: the plug-in tells its latency in its first block
        off(); on();
        latChanged_ = false; second_ = false; placed_ = false; blocks_ = 0; lastNs_ = 0; why_.clear();
        return true;
    }
    bool process(const float* const* in, int inCh, float** out, int outCh, int frames, const NoteEvent* notes, int noteCount, const ProcessContext& c) override {
        if (!active_ || frames > block_ || frames < 1) return false;
        if (!procM_.try_lock()) return false;   // it is being set up right now
        std::lock_guard<std::mutex> g(procM_, std::adopt_lock);
        const size_t bytes = sizeof(float) * (size_t)frames;
        const auto from = [&](int ch) { return in[ch < inCh ? ch : inCh - 1]; };
        if (inCh > 0 && twice_) {
            if (!second_ && inCh > 1 && memcmp(in[0], in[1], bytes)) second_ = true;
            memcpy(audio_[audioIn_[0]], in[0], bytes); if (second_) memcpy(left_, from(1), bytes);
        } else if (inCh > 1 && audioIn_.size() == 1) {   // one input, several outputs: the middle of both sides
            float* m = audio_[audioIn_[0]]; for (int i = 0; i < frames; i++) m[i] = 0.5f * (in[0][i] + in[1][i]);
        } else for (size_t k = 0; k < audioIn_.size(); k++) {
            if (inCh > 0 && k < 2) memcpy(audio_[audioIn_[k]], from((int)k), bytes); else memset(audio_[audioIn_[k]], 0, bytes);
        }
        for (Seq& s : seqs_) if (s.p->in) s.clear();
        place(c, frames);
        messages();
        for (int i = 0; i < noteCount; i++) note(notes[i], frames);
        run(frames, c, false);
        blocks_++; lastNs_ = (int64_t)nowNs();
        for (int ch = 0; ch < outCh; ch++) {
            if (audioOut_.empty()) { if (inCh > 0) memcpy(out[ch], from(ch), bytes); else memset(out[ch], 0, bytes); continue; }   // a meter: the sound goes past it
            const float* o = twice_ ? (ch == 1 && second_ ? right_ : audio_[audioOut_[0]]) : audio_[audioOut_[std::min((size_t)ch, std::min<size_t>(audioOut_.size(), 2) - 1)]];
            memcpy(out[ch], o, bytes);
        }
        return true;
    }
    int latencySamples() const override { return latency_; }
    bool mapsController(int) const override { return notes_ != nullptr; }
    int64_t tailSamples() const override { return 0; }   // LV2 does not say

    // ---- its settings
    bool getState(std::vector<uint8_t>& o) const override {
        Settings s;
        if (!const_cast<Instance*>(this)->read(s)) return false;
        auto bytes = s.pack();
        if (bytes.empty()) return false;
        o = std::move(bytes);
        return true;
    }
    bool setState(const std::vector<uint8_t>& in) override {
        Settings s; if (!s.unpack(in.data(), in.size())) return false;
        apply(s);
        restarts_++; if (sink_) sink_(evStateSet, (uint32_t)in.size());
        return true;
    }
    std::vector<PresetInfo> presets() override {
        if (!looked_) {
            looked_ = true;
            std::vector<std::string> f = folders(); std::string own = bundleOf(pinfo.path); while (!own.empty() && (own.back() == '/' || own.back() == '\\')) own.pop_back();
            f.push_back(own);
            std::vector<std::string> all = findPluginFiles(f, ".lv2"); if (std::find(all.begin(), all.end(), own) == all.end()) all.push_back(own);
            presets_ = lv2::presets(all, d.uri);
        }
        std::vector<PresetInfo> v;
        for (size_t i = 0; i < presets_.size(); i++) { PresetInfo p; p.name = presets_[i].bank.empty() ? presets_[i].name : presets_[i].bank + ": " + presets_[i].name; p.source = "program list"; p.index = (int)i; v.push_back(std::move(p)); }
        return v;
    }
    bool loadPreset(const PresetInfo& p, std::string& err) override {
        const std::vector<PresetInfo> l = presets();
        size_t i = (size_t)p.index;
        if (i >= l.size() || l[i].name != p.name) for (i = 0; i < l.size() && l[i].name != p.name; i++) {}
        if (i >= l.size()) { err = "the preset is not there"; return false; }
        ttl::Graph g; if (!readPreset(presets_[i], g)) { err = "the preset can not be read"; return false; }
        Settings s; settingsOf(g, presets_[i].uri, s);
        apply(s);
        restarts_++; if (sink_) sink_(evPresetLoaded, (uint32_t)i);
        return true;
    }

    // ---- its window
    bool hasEditor() override { return !d.uis.empty(); }
    bool openEditor(void* parent, int& w, int& h, std::function<void(int, int)> onResize, std::string& err) override {
        if (d.uis.empty()) { err = "the plug-in has no window of its own"; return false; }
        closeEditor();
        if (!parent) { err = "there is no window to put it in"; return false; }
        if (!(scale_ > 0)) scale_ = viewScale(parent);
        parent_ = parent; resized_ = std::move(onResize);
        for (const Ui& u : d.uis) if (openUi(u, w, h, err)) return true;
        parent_ = nullptr; resized_ = nullptr;
        return false;
    }
    void closeEditor() override {
        if (beat_.joinable()) { beatEnd_ = true; beat_.join(); }
        beats_.reset();
        if (gui_.h) {
            for (Dial& x : dials_) if (x.held) release(x);
            uiOpen_ = false;
            viewTake(gui_.u->kind, gui_.kept, gui_.widget);
            LV2UI_Handle h = gui_.h; gui_.h = nullptr;
            gui_.d->cleanup(h);
            viewDrop(gui_.u->kind, gui_.kept);
        }
        gui_ = Gui(); parent_ = nullptr; resized_ = nullptr;
    }
    bool editorCanResize() override { return gui_.h && !gui_.u->fixed; }
    bool resizeEditor(int& w, int& h) override {
        if (!editorCanResize() || w < 1 || h < 1) return false;
        bool ok = false;
        if (gui_.size && gui_.size->ui_resize) ok = gui_.size->ui_resize(gui_.h, w, h) == 0;
        return viewSize(gui_.u->kind, gui_.kept, gui_.widget, w, h) || ok;
    }
    bool scaleEditor(double scale, int& w, int& h) override {
#ifdef __APPLE__
        (void)scale; (void)w; (void)h; return false;   // the Mac scales the view itself
#else
        if (!gui_.h || !gui_.u->scales || !(scale > 0)) return false;
        if (std::fabs(scale - scale_) < 0.01) return true;
        void* p = parent_; auto r = resized_; std::string err;
        closeEditor(); scale_ = scale;
        return openEditor(p, w, h, std::move(r), err);
#endif
    }

    bool takeLatencyChanged() override { return latChanged_.exchange(false); }
    int editsFromEditor() const override { return edits_; }
    EditStats editStats() const override { EditStats s; s.performs = edits_; s.begins = begins_; s.ends = ends_; s.restarts = restarts_; s.valueRestarts = restarts_; return s; }
    void setEventSink(std::function<void(uint32_t, uint32_t)> f) override { sink_ = std::move(f); }
    std::set<uint32_t> takeTouchedParams() override { tell(); std::lock_guard<std::mutex> g(touchM_); std::set<uint32_t> t; t.swap(touched_); return t; }
    RunState runState() const override { RunState r; r.active = active_; r.processing = active_; r.blocks = blocks_; r.lastProcessNs = lastNs_; r.why = why_; return r; }

private:
    struct Copy {   // the plug-in, or its second one for the right side
        Instance* in = nullptr; LV2_Handle h = nullptr; Worker work;
        LV2_Worker_Schedule ask{}; LV2_Feature schedule{};
    };
    struct Gui { const Ui* u = nullptr; const LV2UI_Descriptor* d = nullptr; LV2UI_Handle h = nullptr; LV2UI_Widget widget = nullptr; void* kept = nullptr; const LV2UI_Idle_Interface* idle = nullptr; const LV2UI_Resize* size = nullptr; int w = 0, h2 = 0, turns = 0; bool asked = false; };

    // ---- made, joined up, let go
    void dialOf(const Port& p) {
        dials_.emplace_back(); Dial& x = dials_.back();
        x.port = (int)p.index; x.name = p.name; x.unit = p.unit; x.lo = p.lo; x.hi = p.hi; x.def = p.def; x.whole = p.whole; x.toggled = p.toggled; x.listed = p.listed; x.perRate = p.perRate; x.hidden = p.hidden; x.points = p.points;
        x.log = p.log && p.lo > 0 && p.hi > p.lo;
        finish(x, p.symbol);
    }
    void dialOf(const Param& p) {
        dials_.emplace_back(); Dial& x = dials_.back();
        x.uri = mapUri(p.uri.c_str()); x.type = mapUri(p.type.c_str()); x.name = p.name; x.unit = p.unit; x.lo = p.lo; x.hi = p.hi; x.def = p.def; x.whole = p.whole; x.toggled = p.toggled;
        finish(x, p.uri);
    }
    void finish(Dial& x, const std::string& name) {
        x.id = numberFor(name); while (x.id == 0xffffffffu || !ids_.insert(x.id).second) x.id++;
        x.want = x.live = x.def;
        if (x.port >= 0) x.seq = 1;
    }
    float value(const Dial& x, double v) const { return (float)(x.perRate ? v * rate_ : v); }
    Dial* find(uint32_t id) { const auto i = index_.find(id); return i == index_.end() ? nullptr : i->second; }
    const Dial* find(uint32_t id) const { const auto i = index_.find(id); return i == index_.end() ? nullptr : i->second; }
    void set(Dial& x, double v) { x.want.store(v); x.seq.fetch_add(1, std::memory_order_release); moves_.fetch_add(1, std::memory_order_release); }

    bool make(double sr, int block, std::string& err) {   // under procM_
        drop();
        rate_ = sr; block_ = block;
        const Ids& k = Ids::get();
        fRate_ = (float)sr; minBlock_ = 1; maxBlock_ = block; seqSize_ = 1 << 16; fps_ = 30;
        options_ = {{LV2_OPTIONS_INSTANCE, 0, k.sampleRate, 4, k.Float, &fRate_}, {LV2_OPTIONS_INSTANCE, 0, k.minBlock, 4, k.Int, &minBlock_}, {LV2_OPTIONS_INSTANCE, 0, k.maxBlock, 4, k.Int, &maxBlock_},
                    {LV2_OPTIONS_INSTANCE, 0, k.nominalBlock, 4, k.Int, &maxBlock_}, {LV2_OPTIONS_INSTANCE, 0, k.sequenceSize, 4, k.Int, &seqSize_}, {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr}};
        const size_t each = ((size_t)block + 16 + 15) & ~(size_t)15;
        arena_.assign(each * (d.ports.size() + 3) + 16, 0.f);
        float* a = (float*)(((uintptr_t)arena_.data() + 63) & ~(uintptr_t)63);
        audio_.assign(d.ports.size(), nullptr);
        for (const Port& p : d.ports) { audio_[p.index] = a; if (p.kind == Port::Cv && p.in) std::fill(a, a + each, p.def); a += each; }
        left_ = a; right_ = a + each; trash_ = a + 2 * each;
        for (int n = 0; n < (twice_ ? 2 : 1); n++) {
            Copy& c = copies_[n]; c.in = this;
            c.ask = {&c, [](LV2_Worker_Schedule_Handle h, uint32_t n, const void* d) { return ((Copy*)h)->work.ask(n, d); }};
            c.schedule = {LV2_WORKER__schedule, &c.ask};
            const LV2_Feature opts{LV2_OPTIONS__options, options_.data()}, bounded{LV2_BUF_SIZE__boundedBlockLength, nullptr}, path{LV2_STATE__makePath, &makePath_}, defState{LV2_STATE__loadDefaultState, nullptr},
                resize{LV2_RESIZE_PORT__resize, &resizePort_}, events{LV2_EVENT_URI, &gEvents};
            const LV2_Feature* const list[] = {&kMap, &kUnmap, &kOldMap, &kLog, &opts, &bounded, &path, &kFree, &defState, &resize, &events, &c.schedule, nullptr};
            c.h = desc->instantiate(desc, sr, d.dir.c_str(), list);
            if (!c.h) { drop(); err = "the plug-in could not be made"; return false; }
            c.work.start(c.h, desc->extension_data ? (const LV2_Worker_Interface*)desc->extension_data(LV2_WORKER__interface) : nullptr);
            for (const Port& p : d.ports) {
                void* to = nullptr;
                switch (p.kind) {
                case Port::Control: to = n && !p.in ? &spare_[p.index] : &ctl_[p.index]; break;
                case Port::Audio: to = !n || (p.in && p.side) ? audio_[p.index] : p.in ? left_ : right_; break;
                case Port::Cv: to = n && !p.in ? trash_ : audio_[p.index]; break;
                case Port::Atom: case Port::Event: for (Seq& s : seqs_) if (s.p == &p) to = s.where(); break;
                case Port::Other: break;
                }
                desc->connect_port(c.h, p.index, to);
            }
        }
        for (Dial& x : dials_) if (x.port >= 0) ctl_[(size_t)x.port] = value(x, x.want);
        for (const Port& p : d.ports) if (p.kind == Port::Control && p.in && p.fed == Port::Enabled) ctl_[p.index] = 1;
        return true;
    }
    void on() { for (Copy& c : copies_) if (c.h && desc->activate) desc->activate(c.h); active_ = true; askAll_ = true; }
    void off() { if (!active_) return; active_ = false; for (Copy& c : copies_) if (c.h && desc->deactivate) desc->deactivate(c.h); }
    void drop() {
        off();
        for (Copy& c : copies_) { c.work.stop(); if (c.h && desc->cleanup) desc->cleanup(c.h); c.h = nullptr; }
    }

    // ---- one block (audio thread, or the main thread while none runs; under procM_)
    void run(int frames, const ProcessContext& c, bool silent) {
        if (silent) { for (Seq& s : seqs_) if (s.p->in) s.clear(); for (uint32_t i : audioIn_) memset(audio_[i], 0, sizeof(float) * (size_t)frames); memset(left_, 0, sizeof(float) * (size_t)frames); messages(); }
        feed(c);
        for (int n = 0; n < (twice_ && second_ ? 2 : 1); n++) {
            for (Seq& s : seqs_) if (!s.p->in) s.offer();
            Copy& p = copies_[n];
            desc->run(p.h, (uint32_t)frames);
            p.work.answers();
            if (n == 0) heard();
        }
        if (latPort_ >= 0) { const float l = ctl_[(size_t)latPort_]; const int v = std::isfinite(l) ? (int)std::clamp(l, 0.f, 1e7f) : 0; if (v != latency_.exchange(v)) latChanged_ = true; }
        if (uiOpen_) for (uint32_t i : outs_) out_[i].store(ctl_[i], std::memory_order_relaxed);
    }
    void feed(const ProcessContext& c) {   // the ports the host itself answers
        for (const Port& p : d.ports) {
            float v;
            switch (p.fed) {
            case Port::Enabled: v = 1; break;
            case Port::FreeWheel: v = offline_ ? 1.f : 0.f; break;
            case Port::Tempo: v = (float)c.tempo; break;
            case Port::BeatsPerBar: v = (float)c.sigN; break;
            case Port::BeatUnit: v = (float)c.sigD; break;
            case Port::Bar: v = (float)c.bar(); break;
            case Port::BarBeat: v = (float)((c.beats() - c.barStart()) * c.sigD / 4); break;
            case Port::Beat: v = (float)(c.beats() * c.sigD / 4); break;
            case Port::Frame: v = (float)c.samplePos; break;
            case Port::Speed: v = c.playing ? 1.f : 0.f; break;
            default: continue;
            }
            ctl_[p.index] = v;
        }
    }
    void place(const ProcessContext& c, int frames) {   // where the song is: told when it is not where it would be by itself
        const double beat = c.beats();
        const bool same = placed_ && c.playing == was_.playing && c.tempo == was_.tempo && c.sigN == was_.sigN && c.sigD == was_.sigD && std::fabs(beat - next_) < 1e-3;
        next_ = beat + (c.playing ? frames / c.sampleRate * c.tempo / 60 : 0);
        was_ = c; placed_ = true;
        if (same) return;
        const Ids& k = Ids::get(); Object o(k.position);
        o.add(k.tFrame, k.Long, (int64_t)c.samplePos); o.add(k.tSpeed, k.Float, c.playing ? 1.f : 0.f);
        o.add(k.tBar, k.Long, (int64_t)c.bar()); o.add(k.tBarBeat, k.Float, (float)((beat - c.barStart()) * c.sigD / 4)); o.add(k.tBeat, k.Double, beat * c.sigD / 4);
        o.add(k.tBeatUnit, k.Int, (int32_t)c.sigD); o.add(k.tBeatsPerBar, k.Float, (float)c.sigN); o.add(k.tTempo, k.Float, (float)c.tempo);
        for (Seq& s : seqs_) if (s.p->in && s.p->time) s.add(0, k.Object, o.n, o.b);
    }
    void sendSet(const Dial& x, double v) { const Ids& k = Ids::get(); Object o(k.patchSet); o.add(k.patchProperty, k.Urid, x.uri); o.number(k.patchValue, x.type, v); hears_->add(0, k.Object, o.n, o.b); }
    void messages() {   // what the hand, a lane and its window want, into this block
        const uint32_t m = moves_.load(std::memory_order_acquire);
        if (m != heardMoves_) {
            heardMoves_ = m;
            for (Dial& x : dials_) {
                const uint32_t s = x.seq.load(std::memory_order_acquire);
                if (s == x.seen.load(std::memory_order_relaxed)) continue;
                const double v = x.want.load();
                if (x.port >= 0) ctl_[(size_t)x.port] = value(x, v); else { sendSet(x, v); x.fromLane = false; }
                x.live.store(v, std::memory_order_relaxed); x.seen.store(s, std::memory_order_release);
            }
        }
        if (!hears_) return;
        for (Dial& x : dials_) if (x.fromLane) { sendSet(x, x.lane); x.fromLane = false; }
        uint32_t port, type, n;
        const size_t upTo = fromUi_.now();
        while (fromUi_.get(port, type, n, inMsg_.data(), upTo)) for (Seq& s : seqs_) if (s.p->in && s.p->index == port) s.add(0, type, n, inMsg_.data());
        if (askAll_.exchange(false) && !d.params.empty()) { const Ids& k = Ids::get(); Object o(k.patchGet); hears_->add(0, k.Object, o.n, o.b); }
    }
    void note(const NoteEvent& n, int frames) {
        if (!notes_) return;
        const int ch = n.channel & 15, key = n.pitch & 127, v = std::clamp((int)std::lround(n.velocity * 127), 0, 127);
        uint8_t b[3] = {0, (uint8_t)key, (uint8_t)v}; uint32_t size = 3;
        switch (n.kind) {
        case 0: b[0] = (uint8_t)((n.on ? 0x90 : 0x80) | ch); b[2] = (uint8_t)(n.on ? std::max(1, v) : 0); break;
        case 1: b[0] = (uint8_t)(0xB0 | ch); break;
        case 3: b[0] = (uint8_t)(0xD0 | ch); b[1] = (uint8_t)v; size = 2; break;
        default: { const int w = std::clamp((int)std::lround((n.velocity + 1) * 8192), 0, 16383); b[0] = (uint8_t)(0xE0 | ch); b[1] = (uint8_t)(w & 127); b[2] = (uint8_t)(w >> 7); }
        }
        notes_->add(std::clamp(n.offset, 0, frames - 1), Ids::get().midi, size, b);
    }
    void heard() {   // what it says after a block
        const Ids& k = Ids::get();
        for (const Seq& q : seqs_) {
            if (q.p->in || q.p->kind != Port::Atom || q.s()->atom.type != k.Sequence || q.s()->atom.size > q.cap - sizeof(LV2_Atom)) continue;
            LV2_ATOM_SEQUENCE_FOREACH (q.s(), e) {
                if ((const uint8_t*)(e + 1) + e->body.size > (const uint8_t*)q.mem.data() + q.cap) break;
                if ((e->body.type == k.Object || e->body.type == k.Blank) && e->body.size >= sizeof(LV2_Atom_Object_Body)) {
                    const LV2_Atom_Object* o = (const LV2_Atom_Object*)&e->body;
                    if (o->body.otype == k.stateChanged) stateChanged_ = true;
                    double v; if (Dial* x = setIn(o, v)) if (x->seq.load() == x->seen.load() && std::fabs(v - x->live.load()) > 1e-9 * (x->hi - x->lo)) { x->want.store(v); x->live.store(v); }
                }
                if (uiOpen_) toUi_.put(q.p->index, e->body.type, e->body.size, e + 1);
            }
        }
    }
    Dial* setIn(const LV2_Atom_Object* o, double& v) {   // the dial a patch:Set is about
        const Ids& k = Ids::get();
        if (o->body.otype != k.patchSet) return nullptr;
        const LV2_Atom *p = nullptr, *x = nullptr;
        LV2_ATOM_OBJECT_FOREACH (o, e) { if (e->key == k.patchProperty) p = &e->value; if (e->key == k.patchValue) x = &e->value; }
        if (!p || !x || p->type != k.Urid) return nullptr;
        const LV2_URID uri = ((const LV2_Atom_URID*)p)->body;
        for (Dial& a : dials_) if (a.uri == uri && a.port < 0) { bool ok; v = numberOf(x->type, x + 1, x->size, ok); return ok ? &a : nullptr; }
        return nullptr;
    }

    // ---- settings
    bool read(Settings& s) {   // main thread; it may play meanwhile; false: its files did not fit
        for (const Port& p : d.ports) if (p.kind == Port::Control && p.in) for (const Dial& x : dials_) if (x.port == (int)p.index) s.controls.emplace_back(p.symbol, x.want);
        for (const Dial& x : dials_) if (x.port < 0) if (const char* u = unmapUri(x.uri)) s.params.emplace_back(u, x.want);
        if (state_ && state_->save && copies_[0].h) {
            const LV2_Feature map{LV2_STATE__mapPath, &mapPath_}, make{LV2_STATE__makePath, &makePath_};
            const LV2_Feature* const list[] = {&kMap, &kUnmap, &map, &make, &kFree, nullptr};
            state_->save(copies_[0].h, [](LV2_State_Handle h, uint32_t key, const void* v, size_t n, uint32_t type, uint32_t flags) {
                if (!key || !type || !v || n > (512u << 20)) return LV2_STATE_ERR_UNKNOWN;
                if (!(flags & LV2_STATE_IS_POD)) return LV2_STATE_ERR_BAD_FLAGS;
                auto& l = ((Settings*)h)->values; Value x; x.key = key; x.type = type; x.flags = flags; setBody(x, v, n);
                for (Value& o : l) if (o.key == key) { o = std::move(x); return LV2_STATE_SUCCESS; }
                l.push_back(std::move(x));
                return LV2_STATE_SUCCESS;
            }, &s, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE, list);
        }
        return files_.take(s);
    }
    void apply(const Settings& s) {   // main thread
        files_.put(s);
        for (const Port& p : d.ports) if (p.kind == Port::Control && p.in) for (Dial& x : dials_) if (x.port == (int)p.index)
            for (auto& e : s.controls) if (e.first == p.symbol && std::isfinite(e.second)) set(x, std::clamp(e.second, x.lo, x.hi));
        for (Dial& x : dials_) if (x.port < 0) { const char* u = unmapUri(x.uri); for (auto& e : s.params) if (u && e.first == u && std::isfinite(e.second)) set(x, std::clamp(e.second, x.lo, x.hi)); }
        if (state_ && state_->restore && !s.values.empty()) {
            std::lock_guard<std::mutex> g(procM_);
            for (Copy& c : copies_) {
                if (!c.h) continue;
                const LV2_Feature map{LV2_STATE__mapPath, &mapPath_}, make{LV2_STATE__makePath, &makePath_}, safe{LV2_STATE__threadSafeRestore, nullptr};
                const LV2_Feature* const list[] = {&kMap, &kUnmap, &map, &make, &kFree, &c.schedule, &safe, nullptr};
                state_->restore(c.h, [](LV2_State_Handle h, uint32_t key, size_t* n, uint32_t* type, uint32_t* flags) -> const void* {
                    for (const Value& v : ((const Settings*)h)->values) if (v.key == key) { if (n) *n = v.size; if (type) *type = v.type; if (flags) *flags = v.flags; return v.body(); }
                    return nullptr;
                }, (LV2_State_Handle)&s, 0, list);
            }
        }
        askAll_ = true;
    }
    LV2_State_Map_Path mapPath_{this, [](LV2_State_Map_Path_Handle h, const char* p) { return copyText(((Instance*)h)->files_.shorten(p ? p : "")); }, [](LV2_State_Map_Path_Handle h, const char* p) { return copyText(((Instance*)h)->files_.full(p ? p : "")); }};
    LV2_State_Make_Path makePath_{this, [](LV2_State_Make_Path_Handle h, const char* p) { return copyText(((Instance*)h)->files_.make(p ? p : "")); }};
    LV2_Resize_Port_Resize resizePort_{this, [](LV2_Resize_Port_Feature_Data, uint32_t, size_t n) { return n <= (1u << 16) ? LV2_RESIZE_PORT_SUCCESS : LV2_RESIZE_PORT_ERR_NO_SPACE; }};

    // ---- its window (main thread)
    void touch(uint32_t id) { std::lock_guard<std::mutex> g(touchM_); if (touched_.size() < 100000) touched_.insert(id); }
    void grab(Dial& x) { if (x.held) return; x.held = true; begins_++; if (sink_) sink_(evGestureBegin, x.id); }
    void release(Dial& x) { if (!x.held) return; x.held = false; x.until = 0; ends_++; if (sink_) sink_(evGestureEnd, x.id); }
    void edited(Dial& x, double v) {   // its window moved a dial; one that does not say when the hand lets go is let go of soon after
        if (!x.held) { grab(x); x.until = 1; }
        if (x.until) x.until = nowNs() + 300000000ull;
        x.told = v; edits_++; touch(x.id);
    }
    void write(uint32_t port, uint32_t n, uint32_t protocol, const void* data) {
        const Ids& k = Ids::get();
        if (protocol == 0 || protocol == k.floatProtocol) {
            if (n != 4) return;
            float f; memcpy(&f, data, 4); if (!std::isfinite(f)) return;
            for (Dial& x : dials_) if (x.port == (int)port) {
                const double v = x.perRate ? f / rate_ : f; if (!x.held && value(x, x.shown()) == f) continue;   // (some repeat what they are told)
                edited(x, v); set(x, v);
            }
        } else if (protocol == k.eventTransfer || protocol == k.atomTransfer) {
            if (n < sizeof(LV2_Atom)) return;
            const LV2_Atom* a = (const LV2_Atom*)data; if (a->size > n - sizeof(LV2_Atom)) return;
            fromUi_.put(port, a->type, a->size, a + 1);
            double v; if ((a->type == k.Object || a->type == k.Blank) && a->size >= sizeof(LV2_Atom_Object_Body)) {
                const LV2_Atom_Object* o = (const LV2_Atom_Object*)a;
                if (Dial* x = setIn(o, v)) { edited(*x, v); x->want.store(v); x->live.store(v); }
                else if (o->body.otype == k.patchSet || o->body.otype == k.patchPut) stateChanged_ = true;   // a file it was given, for one
            }
        }
    }
    bool openUi(const Ui& u, int& w, int& h, std::string& err) {
        if (std::string e = viewReady(u.kind); !e.empty()) { err = e; return false; }
        static std::map<std::string, void*>* open = new std::map<std::string, void*>;   // they stay loaded: a toolkit does not like to be let go
        void*& l = (*open)[u.file];
        if (!l) l = openFile(u.file, err);
        if (!l) return false;
        const auto f = (LV2UI_DescriptorFunction)symbolOf(l, "lv2ui_descriptor");
        const LV2UI_Descriptor* ud = nullptr;
        for (uint32_t i = 0; f && !ud; i++) { const LV2UI_Descriptor* x = f(i); if (!x) break; if (x->URI && u.uri == x->URI) ud = x; }
        if (!ud) { err = "its window is not in its file"; return false; }
        const Ids& k = Ids::get();
        gui_ = Gui(); gui_.u = &u; gui_.d = ud;
        fScale_ = (float)scale_;
        const LV2_Options_Option opts[] = {{LV2_OPTIONS_INSTANCE, 0, k.sampleRate, 4, k.Float, &fRate_}, {LV2_OPTIONS_INSTANCE, 0, k.updateRate, 4, k.Float, &fps_}, {LV2_OPTIONS_INSTANCE, 0, k.scaleFactor, 4, k.Float, &fScale_}, {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr}};
        LV2UI_Resize resize{this, [](LV2UI_Feature_Handle h, int w, int hh) { return ((Instance*)h)->sized(w, hh); }};
        const LV2UI_Touch touch{this, [](LV2UI_Feature_Handle h, uint32_t port, bool on) { Instance* s = (Instance*)h; for (Dial& x : s->dials_) if (x.port == (int)port) { if (on) { s->grab(x); x.until = 0; } else s->release(x); } }};
        const LV2UI_Port_Map ports{this, [](LV2UI_Feature_Handle h, const char* sym) -> uint32_t { for (const Port& p : ((Instance*)h)->d.ports) if (sym && p.symbol == sym) return p.index; return LV2UI_INVALID_PORT_INDEX; }};
        const LV2UI_Port_Subscribe subs{this, [](LV2UI_Feature_Handle, uint32_t, uint32_t, const LV2_Feature* const*) -> uint32_t { return 0; }, [](LV2UI_Feature_Handle, uint32_t, uint32_t, const LV2_Feature* const*) -> uint32_t { return 0; }};
        // (they have to stay while the window does)
        uiResize_ = resize; uiTouch_ = touch; uiPorts_ = ports; uiSubs_ = subs; uiOptions_.assign(std::begin(opts), std::end(opts)); access_.data_access = desc->extension_data;
        const LV2_Feature all[] = {kMap, kUnmap, kOldMap, kLog, {LV2_OPTIONS__options, uiOptions_.data()}, {LV2_UI__parent, parent_}, {LV2_UI__resize, &uiResize_}, {LV2_UI__touch, &uiTouch_}, {LV2_UI__portMap, &uiPorts_}, {LV2_UI__portSubscribe, &uiSubs_},
            {LV2_UI__idleInterface, nullptr}, {LV2_UI__noUserResize, nullptr}, {LV2_UI__fixedSize, nullptr}, {LV2_UI_PREFIX "makeResident", nullptr}, {LV2_UI_PREFIX "makeSONameResident", nullptr}, {LV2_INSTANCE_ACCESS_URI, copies_[0].h}, {LV2_DATA_ACCESS_URI, &access_}};
        uiFeatures_.assign(std::begin(all), std::end(all)); uiList_.clear();
        for (const LV2_Feature& x : uiFeatures_) if (access_.data_access || strcmp(x.URI, LV2_DATA_ACCESS_URI)) uiList_.push_back(&x);
        uiList_.push_back(nullptr);
        gui_.h = ud->instantiate(ud, d.uri.c_str(), u.dir.c_str(), [](LV2UI_Controller c, uint32_t port, uint32_t n, uint32_t protocol, const void* data) { ((Instance*)c)->write(port, n, protocol, data); }, this, &gui_.widget, uiList_.data());
        if (!gui_.h) { err = "the plug-in could not make its window"; gui_ = Gui(); return false; }
        int vw = gui_.w, vh = gui_.h2;
        gui_.kept = viewPut(u.kind, parent_, gui_.widget, vw, vh);
        if (gui_.asked && u.kind != Ui::Gtk2 && u.kind != Ui::Gtk3) { if (u.kind == Ui::X11) viewSize(u.kind, gui_.kept, gui_.widget, gui_.w, gui_.h2); vw = gui_.w; vh = gui_.h2; }   // the size it asked for itself; some leave the rest to the host
        if (vw > 0 && vh > 0) { w = vw; h = vh; }
        gui_.w = w; gui_.h2 = h;
        if (ud->extension_data) { gui_.idle = (const LV2UI_Idle_Interface*)ud->extension_data(LV2_UI__idleInterface); gui_.size = (const LV2UI_Resize*)ud->extension_data(LV2_UI__resize); }
        for (Dial& x : dials_) x.told = std::numeric_limits<double>::quiet_NaN();
        outTold_.assign(d.ports.size(), std::numeric_limits<float>::quiet_NaN());
        uint32_t a, b, n; while (toUi_.get(a, b, n, uiMsg_.data())) {}
        uiOpen_ = true;
        show();
        beatEnd_ = false; beats_ = std::make_shared<std::atomic<bool>>(false);
        beat_ = std::thread([this, w = std::weak_ptr<std::atomic<bool>>(beats_)] {
            while (!beatEnd_) {
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
                const auto p = w.lock(); if (!p || p->exchange(true)) continue;   // the main thread has not come to the last one yet
                postPluginMain([this, w] { if (const auto q = w.lock()) { *q = false; turn(); } });
            }
        });
        return true;
    }
    int sized(int w, int h) {   // its window wants another size
        if (w < 1 || h < 1) return 1;
        gui_.asked = true;
        const bool same = w == gui_.w && h == gui_.h2;
        gui_.w = w; gui_.h2 = h;
        if (gui_.h && uiOpen_ && !same) { if (gui_.u->kind == Ui::X11) viewSize(gui_.u->kind, gui_.kept, gui_.widget, w, h); if (resized_) resized_(w, h); }
        return 0;
    }
    void show() {   // what moved, to its window
        if (!gui_.d->port_event) return;
        const Ids& k = Ids::get();
        for (Dial& x : dials_) {
            const double v = x.shown();
            if (v == x.told || x.held) continue;
            const bool first = std::isnan(x.told); x.told = v;
            if (x.port >= 0) { const float f = value(x, v); gui_.d->port_event(gui_.h, (uint32_t)x.port, 4, 0, &f); }
            else if (!first && says_ >= 0) {
                Object o(k.patchSet); o.add(k.patchProperty, k.Urid, x.uri); o.number(k.patchValue, x.type, v);
                alignas(8) uint8_t b[sizeof o.b + 8]; const uint32_t head[2] = {o.n, k.Object}; memcpy(b, head, 8); memcpy(b + 8, o.b, o.n);
                gui_.d->port_event(gui_.h, (uint32_t)says_, o.n + 8, k.eventTransfer, b);
            }
        }
        for (uint32_t i : outs_) { const float v = out_[i].load(std::memory_order_relaxed); if (v == outTold_[i]) continue; outTold_[i] = v; gui_.d->port_event(gui_.h, i, 4, 0, &v); }
        uint32_t port, type, n; uint8_t* m = (uint8_t*)uiMsg_.data();
        while (toUi_.get(port, type, n, m + 8)) { const uint32_t head[2] = {n, type}; memcpy(m, head, 8); gui_.d->port_event(gui_.h, port, n + 8, k.eventTransfer, m); }
    }
    void turn() {   // some 30 times a second while its window is open
        if (!gui_.h) return;
        if ((fromUi_.any() || moves_.load() != heardMoves_) && active_ && (int64_t)nowNs() - lastNs_ > 100000000 && procM_.try_lock()) {   // nothing plays: a silent block, so that it hears its window
            std::lock_guard<std::mutex> g(procM_, std::adopt_lock);
            ProcessContext c = was_; c.playing = false; run(std::min(64, block_), c, true);
        }
        tell();
        const uint64_t now = nowNs();
        for (Dial& x : dials_) if (x.held && x.until && now > x.until) release(x);
        show();
        viewTurn(gui_.u->kind);
        if (gui_.idle && gui_.idle->idle) gui_.idle->idle(gui_.h);
        if (!gui_.asked && gui_.u->kind == Ui::X11 && (++gui_.turns == 4 || gui_.turns == 20)) { int w = gui_.w, h = gui_.h2; viewPut(gui_.u->kind, parent_, gui_.widget, w, h); if (w != gui_.w || h != gui_.h2) { gui_.w = w; gui_.h2 = h; if (resized_) resized_(w, h); } }
    }
    void tell() { if (stateChanged_.exchange(false)) { edits_++; if (sink_) sink_(evGestureEnd, 0xffffffffu); } }   // something no dial shows

    std::deque<Dial> dials_; std::unordered_map<uint32_t, Dial*> index_; std::set<uint32_t> ids_;
    std::vector<float> ctl_, spare_, arena_, outTold_; std::vector<std::atomic<float>> out_;
    std::vector<float*> audio_; float *left_ = nullptr, *right_ = nullptr, *trash_ = nullptr;   // the second one's input and output
    std::vector<uint32_t> audioIn_, audioOut_, outs_;
    std::deque<Seq> seqs_; Seq *notes_ = nullptr, *hears_ = nullptr; int says_ = -1, latPort_ = -1;
    Copy copies_[2]; bool twice_ = false, second_ = false, offline_ = false, placed_ = false, looked_ = false;
    double rate_ = 48000, next_ = 0; int block_ = 0; ProcessContext was_;
    float fRate_ = 48000, fScale_ = 1, fps_ = 30; int32_t minBlock_ = 1, maxBlock_ = 0, seqSize_ = 0;
    std::vector<LV2_Options_Option> options_;
    const LV2_State_Interface* state_ = nullptr; Files files_; std::vector<Preset> presets_;
    std::mutex procM_, touchM_; std::set<uint32_t> touched_;
    std::atomic<uint32_t> moves_{1}; std::atomic<uint32_t> heardMoves_{0};
    std::atomic<bool> active_{false}, latChanged_{false}, stateChanged_{false}, uiOpen_{false}, askAll_{false}, beatEnd_{false};
    std::atomic<int> latency_{0}, edits_{0}, begins_{0}, ends_{0}, restarts_{0}; std::atomic<uint64_t> blocks_{0}; std::atomic<int64_t> lastNs_{0};
    Pipe fromUi_, toUi_; std::vector<uint64_t> inMsg_, uiMsg_;
    Gui gui_; void* parent_ = nullptr; double scale_ = 0; std::function<void(int, int)> resized_; std::function<void(uint32_t, uint32_t)> sink_; std::string why_;
    std::thread beat_; std::shared_ptr<std::atomic<bool>> beats_;
    LV2UI_Resize uiResize_{}; LV2UI_Touch uiTouch_{}; LV2UI_Port_Map uiPorts_{}; LV2UI_Port_Subscribe uiSubs_{}; LV2_Extension_Data_Feature access_{};
    std::vector<LV2_Options_Option> uiOptions_; std::vector<LV2_Feature> uiFeatures_; std::vector<const LV2_Feature*> uiList_;
};

class Lv2Format : public PluginFormat {
public:
    std::string name() const override { return "lv2"; }
    std::vector<std::string> defaultFolders() const override { return folders(); }
    std::vector<std::string> findBundles(const std::vector<std::string>& f) const override {
        std::vector<std::string> v;
        for (std::string& b : findPluginFiles(f, ".lv2")) if (offers(b)) v.push_back(std::move(b));   // (many only hold presets or words)
        for (const std::string& d : f) {   // a folder may have any name
            std::error_code ec; std::vector<std::string> more;
            for (fs::directory_iterator i(fs::u8path(d), ec), end; !ec && i != end; i.increment(ec)) {
                std::error_code e; const std::string b = i->path().u8string();
                if (i->path().extension() != ".lv2" && i->is_directory(e) && offers(b)) more.push_back((i->path() / "manifest.ttl").u8string());
            }
            std::sort(more.begin(), more.end());
            for (std::string& m : more) if (std::find(v.begin(), v.end(), m) == v.end()) v.push_back(std::move(m));
        }
        return v;
    }
    ScanResult scanInProcess(const std::string& path) override {
        ScanResult r; r.path = path; r.archs = bundleArchs(path);
        const std::string dir = bundleOf(path);
        const std::vector<std::string> all = lv2::plugins(dir, r.error);
        if (!r.error.empty()) return r;
        std::string why;
        for (const std::string& uri : all) {
            Plug d; ttl::Graph g; std::string e;
            if (!describe(dir, uri, d, g, e)) { why = e; continue; }
            if (!d.wants.empty()) { why = "it needs " + d.wants; continue; }
            const auto lib = Library::open(d.file, d.dir, e);
            if (!lib) { why = e; continue; }
            keep_.push_back(lib);
            if (!lib->find(uri)) { why = "no such plug-in in its file"; continue; }
            if (d.instrument || d.effect) r.plugins.push_back(infoOf(d, path));
        }
        if (r.plugins.empty() && !why.empty()) { r.error = why; return r; }
        r.ok = true;
        return r;
    }
    std::unique_ptr<PluginInstance> create(const PluginInfo& info, std::string& err) override {
        std::string uri = info.uid; const std::string dir = bundleOf(info.path);
        if (uri.empty()) for (const std::string& u : lv2::plugins(dir, err)) {
            Plug d; ttl::Graph g; std::string e;
            if (describe(dir, u, d, g, e) && (info.name.empty() || d.name == info.name)) { uri = u; break; }
        }
        if (uri.empty()) { if (err.empty()) err = "no such plug-in in this file"; return nullptr; }
        auto p = std::make_unique<Instance>(); ttl::Graph g;
        if (!describe(dir, uri, p->d, g, err)) return nullptr;
        if (!p->d.wants.empty()) { err = "it needs " + p->d.wants; return nullptr; }
        p->lib = Library::open(p->d.file, p->d.dir, err);
        if (!p->lib) return nullptr;
        p->pinfo = infoOf(p->d, info.path);
        if (!p->start(g, err)) return nullptr;
        return p;
    }
private:
    std::vector<std::shared_ptr<Library>> keep_;   // the scanner looks at many plug-ins of one file
};
}  // namespace

PluginFormat* lv2Format() { static Lv2Format f; return &f; }
}  // namespace al
