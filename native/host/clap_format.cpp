// CLAP plug-ins behind the AudioLab plug-in interface (plugin_api.h). CLAP (native/third_party/clap, MIT licence) is a plain C
// interface; what a plug-in expects of a host, and how it is kept here:
//   - Everything but processing happens on the main thread (vst3_nodes.cpp calls through plugUiSync). A plug-in may ask for a
//     call there later (request_callback) or regularly (timers): Pulse, one thread for all plug-ins that sleeps while no
//     plug-in wants anything, hands those calls to the main thread.
//   - A plug-in tells of its own changes (its window's knobs) in the events of a processed block. They go through a small ring
//     without locks; Pulse passes them on while a window is open.
//   - Parameters have plain ranges in CLAP; here they are 0..1, as in every other format.
#include "plugin_api.h"
#include "live_tools.h"
#include "win_load.h"
#include "../engine/mix/node_pool.h"
#include "../third_party/clap/clap/clap.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#ifdef __linux__
#include "../third_party/clap/clap/ext/posix-fd-support.h"
#include <poll.h>
#include "run_loop.h"
#endif

namespace al {
namespace {
std::mutex gPostM;
std::function<void(std::function<void()>)> gPost;
void postMain(std::function<void()> f) { postPluginMain(std::move(f)); }

thread_local bool tAudio = false;   // this thread is inside a plug-in's audio call
struct AudioMark { bool was = tAudio; AudioMark() { tAudio = true; } ~AudioMark() { tAudio = was; } };
std::thread::id gMain;              // the thread that made the plug-ins

// ---- threads for plug-ins that ask for some while they make a block (clap.thread-pool) -----------------------------------
// One small pool for all of them, made when the first such plug-in is loaded. One plug-in at a time: another one that asks
// meanwhile hears "no" and does its work itself, as CLAP foresees; the audio thread never waits for the pool.
std::mutex gHelperM;
std::function<bool()> gHelperEnter;
std::function<void()> gHelperLeave;
class Helpers {
public:
    static std::shared_ptr<Helpers> get() {
        static std::mutex m; static std::weak_ptr<Helpers> one;
        std::lock_guard<std::mutex> l(m);
        auto h = one.lock(); if (!h) one = h = std::make_shared<Helpers>();
        return h;
    }
    Helpers() {
        std::lock_guard<std::mutex> l(gHelperM);
        const int n = std::min(4, autoThreads());   // the one that asks is one of them
        any_ = std::getenv("FORTUAN_POOL_ANY") != nullptr;   // checks on a machine without real-time threads
        if ((!gHelperEnter && !any_) || n < 2) return;
        plan_.make(NodePool::MAXJ, {});
        pool_ = std::make_unique<NodePool>(n, NodePool::Hooks{
            [this, in = gHelperEnter](int) { tAudio = true; if (!in || !in()) slow_ = true; }, [out = gHelperLeave](int) { if (out) out(); }, nullptr});
    }
    bool run(const clap_plugin_t* plug, const clap_plugin_thread_pool_t* ext, uint32_t n) {
        if (!pool_ || n > (uint32_t)NodePool::MAXJ || (slow_.load() && !any_)) return false;   // slower than the audio thread: it would wait for them
        if (busy_.exchange(true, std::memory_order_acquire)) return false;
        plan_.order.resize(n);   // never more than it had when it was made: nothing is allocated
        for (uint32_t i = 0; i < n; i++) plan_.order[i] = (int)i;
        struct Job { const clap_plugin_t* p; const clap_plugin_thread_pool_t* e; } j{plug, ext};
        pool_->run(plan_, nullptr, [](void* c, int i, int) { auto* j = (Job*)c; j->e->exec(j->p, (uint32_t)i); }, &j, pool_->threads());
        busy_.store(false, std::memory_order_release);
        return true;
    }
private:
    std::atomic<bool> busy_{false}, slow_{false}; bool any_ = false; JobPlan plan_; std::unique_ptr<NodePool> pool_;
};

// ---- the library file ----------------------------------------------------------------------------------------------------
std::string programOf(const std::string& bundle) {
#ifdef __APPLE__
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::path(bundle) / "Contents" / "MacOS", named = dir / fs::path(bundle).stem();
    if (fs::is_regular_file(named, ec)) return named.string();
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) if (it->is_regular_file()) return it->path().string();
#endif
    return bundle;
}

struct Library {   // one per file, kept while a plug-in of it lives
    void* lib = nullptr;
    const clap_plugin_entry_t* entry = nullptr;
    const clap_plugin_factory_t* factory = nullptr;
    bool inited = false;
    ~Library() {
        if (inited) entry->deinit();
        if (!lib) return;
#ifdef _WIN32
        FreeLibrary((HMODULE)lib);
#else
        dlclose(lib);
#endif
    }
    static std::shared_ptr<Library> open(const std::string& path, std::string& err) {
        static std::map<std::string, std::weak_ptr<Library>> known;
        if (auto l = known[path].lock()) return l;
        auto l = std::make_shared<Library>();
#ifdef _WIN32
        l->lib = (void*)LoadLibraryExW(std::filesystem::u8path(path).wstring().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!l->lib) { err = winLoadError(GetLastError()); return nullptr; }
        l->entry = (const clap_plugin_entry_t*)(void*)GetProcAddress((HMODULE)l->lib, "clap_entry");
#else
        l->lib = dlopen(programOf(path).c_str(), RTLD_LOCAL | RTLD_NOW);
        if (!l->lib) { const char* e = dlerror(); err = e ? e : "the file could not be loaded"; return nullptr; }
        l->entry = (const clap_plugin_entry_t*)dlsym(l->lib, "clap_entry");
#endif
        if (!l->entry) { err = "no CLAP plug-in in this file"; return nullptr; }
        if (!clap_version_is_compatible(l->entry->clap_version)) { err = "made for a CLAP version from before 1.0"; return nullptr; }
        if (!l->entry->init(path.c_str())) { err = "the file refused to start"; return nullptr; }
        l->inited = true;
        l->factory = (const clap_plugin_factory_t*)l->entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
        if (!l->factory) { err = "no CLAP plug-in in this file"; return nullptr; }
        known[path] = l;
        return l;
    }
};

std::string str(const char* s) { return s ? asciiClean(s) : std::string(); }

// what the browser groups by, in VST3's words
PluginInfo infoOf(const clap_plugin_descriptor_t* d, const std::string& path) {
    PluginInfo p;
    p.format = "clap"; p.path = path; p.uid = d->id ? d->id : ""; p.name = str(d->name); p.vendor = str(d->vendor); p.version = str(d->version);
    p.sdk = "CLAP " + std::to_string(d->clap_version.major) + "." + std::to_string(d->clap_version.minor) + "." + std::to_string(d->clap_version.revision);
    static const struct { const char* feature; const char* group; } kGroups[] = {
        {CLAP_PLUGIN_FEATURE_EQUALIZER, "EQ"}, {CLAP_PLUGIN_FEATURE_FILTER, "Filter"}, {CLAP_PLUGIN_FEATURE_DEESSER, "Dynamics"}, {CLAP_PLUGIN_FEATURE_COMPRESSOR, "Dynamics"},
        {CLAP_PLUGIN_FEATURE_EXPANDER, "Dynamics"}, {CLAP_PLUGIN_FEATURE_GATE, "Dynamics"}, {CLAP_PLUGIN_FEATURE_LIMITER, "Dynamics"}, {CLAP_PLUGIN_FEATURE_TRANSIENT_SHAPER, "Dynamics"},
        {CLAP_PLUGIN_FEATURE_REVERB, "Reverb"}, {CLAP_PLUGIN_FEATURE_DELAY, "Delay"}, {CLAP_PLUGIN_FEATURE_DISTORTION, "Distortion"}, {CLAP_PLUGIN_FEATURE_CHORUS, "Modulation"},
        {CLAP_PLUGIN_FEATURE_FLANGER, "Modulation"}, {CLAP_PLUGIN_FEATURE_PHASER, "Modulation"}, {CLAP_PLUGIN_FEATURE_TREMOLO, "Modulation"}, {CLAP_PLUGIN_FEATURE_PITCH_SHIFTER, "Pitch Shift"},
        {CLAP_PLUGIN_FEATURE_PITCH_CORRECTION, "Pitch Shift"}, {CLAP_PLUGIN_FEATURE_RESTORATION, "Restoration"}, {CLAP_PLUGIN_FEATURE_MASTERING, "Mastering"},
        {CLAP_PLUGIN_FEATURE_ANALYZER, "Analyzer"}, {CLAP_PLUGIN_FEATURE_SAMPLER, "Sampler"}, {CLAP_PLUGIN_FEATURE_DRUM, "Drum"}, {CLAP_PLUGIN_FEATURE_DRUM_MACHINE, "Drum"},
        {CLAP_PLUGIN_FEATURE_SYNTHESIZER, "Synth"}};
    bool noteFx = false, fx = false;
    auto has = [&](const char* f) { for (auto x = d->features; x && *x; x++) if (!strcmp(*x, f)) return true; return false; };
    p.isInstrument = has(CLAP_PLUGIN_FEATURE_INSTRUMENT);
    fx = has(CLAP_PLUGIN_FEATURE_AUDIO_EFFECT) || has(CLAP_PLUGIN_FEATURE_ANALYZER); noteFx = has(CLAP_PLUGIN_FEATURE_NOTE_EFFECT);
    p.isEffect = fx || (!p.isInstrument && !noteFx);
    p.categories = p.isInstrument ? "Instrument" : "Fx";
    for (auto& g : kGroups) if (has(g.feature)) { p.categories += std::string("|") + g.group; break; }
    return p;
}

class Instance;

// ---- calls on the main thread that a plug-in asked for -------------------------------------------------------------------
class Pulse {
public:
    static Pulse& get() { static Pulse* p = new Pulse; return *p; }   // never destroyed: its thread may outlive main()
    void add(Instance* i) { std::lock_guard<std::mutex> g(m_); all_.push_back(i); }
    void remove(Instance* i) { std::lock_guard<std::mutex> g(m_); all_.erase(std::remove(all_.begin(), all_.end(), i), all_.end()); }
    void wake() {   // any thread
        if (!asked_.exchange(true)) cv_.notify_one();
    }
    void steady(int more) {   // timers and open windows (main thread): a look every 15 ms while there are any
        { std::lock_guard<std::mutex> g(m_); steady_ += more; if (!running_ && steady_ > 0) start(); }
        cv_.notify_one();
    }
    void ready() { std::lock_guard<std::mutex> g(m_); if (!running_) start(); }
private:
    void start() {
        running_ = true;
        std::thread([this] {
            std::unique_lock<std::mutex> l(m_);
            std::weak_ptr<int> posted;
            for (;;) {
                if (steady_ > 0) cv_.wait_for(l, std::chrono::milliseconds(15));
                else if (asked_.load()) cv_.wait_for(l, std::chrono::milliseconds(100));
                else cv_.wait_for(l, std::chrono::seconds(1), [this] { return asked_.load() || steady_ > 0; });   // (the second: a wake that came just before the wait)
                if ((!asked_.load() && steady_ <= 0) || !posted.expired()) continue;
                // Leave the request pending if the UI loop discards the job.
                auto job = std::make_shared<int>(0);
                posted = job;
                l.unlock();
                postMain([this, job = std::move(job)] {
                    (void)job;   // keep the post alive through its callbacks
                    asked_.exchange(false);
                    run();
                });
                l.lock();
            }
        }).detach();
    }
    void run();
    std::mutex m_;
    std::condition_variable cv_;
    std::vector<Instance*> all_;
    std::atomic<bool> asked_{false};
    int steady_ = 0;
    bool running_ = false;
};

struct Ev { uint8_t kind; uint32_t id; double v; };   // kind 0 a value, 1 a gesture begins, 2 it ends
const int kRing = 1024;

class Instance : public PluginInstance {
public:
    PluginInfo pinfo;
    std::shared_ptr<Library> lib;
    const clap_plugin_t* plug = nullptr;
    clap_host_t host{};

    ~Instance() override {
        closeEditor();
        Pulse::get().remove(this);
        for (size_t i = 0; i < timers_.size(); i++) Pulse::get().steady(-1);
        timers_.clear();
#ifdef __linux__
        for (auto& f : fds_) RunLoop::remove(f.second);
        fds_.clear();
#endif
        if (plug) { deactivate(); plug->destroy(plug); }
    }

    bool start(std::string& err) {
        host.clap_version = CLAP_VERSION;
        host.host_data = this; host.name = "Fortuan"; host.vendor = "Fortuan"; host.url = ""; host.version = "1";
        host.get_extension = [](const clap_host_t*, const char* id) -> const void* { return extension(id); };
        host.request_restart = [](const clap_host_t* h) { self(h)->reload_ = true; };
        host.request_process = [](const clap_host_t*) {};   // it is always called while the engine runs
        host.request_callback = [](const clap_host_t* h) { self(h)->callback_ = true; Pulse::get().wake(); };
        plug = lib->factory->create_plugin(lib->factory, &host, pinfo.uid.c_str());
        if (!plug) { err = "the plug-in could not be made"; return false; }
        Pulse::get().add(this); Pulse::get().ready();
        if (!plug->init(plug)) { err = "the plug-in failed to start"; plug->destroy(plug); plug = nullptr; return false; }
        params_ = (const clap_plugin_params_t*)plug->get_extension(plug, CLAP_EXT_PARAMS);
        state_ = (const clap_plugin_state_t*)plug->get_extension(plug, CLAP_EXT_STATE);
        latExt_ = (const clap_plugin_latency_t*)plug->get_extension(plug, CLAP_EXT_LATENCY);
        tailExt_ = (const clap_plugin_tail_t*)plug->get_extension(plug, CLAP_EXT_TAIL);
        gui_ = (const clap_plugin_gui_t*)plug->get_extension(plug, CLAP_EXT_GUI);
        timer_ = (const clap_plugin_timer_support_t*)plug->get_extension(plug, CLAP_EXT_TIMER_SUPPORT);
        workers_ = (const clap_plugin_thread_pool_t*)plug->get_extension(plug, CLAP_EXT_THREAD_POOL);
        if (workers_ && workers_->exec) helpers_ = Helpers::get();
        render_ = (const clap_plugin_render_t*)plug->get_extension(plug, CLAP_EXT_RENDER);
        readPorts();
        readParams();
        return true;
    }

    const PluginInfo& info() const override { return pinfo; }
    BusLayout buses() const override {
        BusLayout b;
        b.audioIns = (int)in_.size(); b.audioOuts = (int)out_.size(); b.eventIns = notesIn_ ? 1 : 0;
        b.mainInChannels = in_.empty() ? 0 : in_[0].channels; b.mainOutChannels = out_.empty() ? 0 : out_[0].channels;
        return b;
    }

    // ---- parameters
    std::vector<ParamInfo> params() const override { return shown_; }
    double getParam(uint32_t id) const override {
        const auto r = range_.find(id);
        if (r == range_.end()) return 0;
        {   // set a moment ago: the plug-in hears of it with its next block
            std::lock_guard<std::mutex> g(setM_);
            for (auto it = set_.rbegin(); it != set_.rend(); ++it) if (it->id == id) return r->second.norm(r->second.plain(it->v));
        }
        double v = r->second.def;
        if (!params_ || !params_->get_value(plug, id, &v)) return r->second.norm(r->second.def);
        return r->second.norm(v);
    }
    // values of lanes and modulators for the next block: written and read by the audio thread that plays this plug-in
    void automate(uint32_t id, double value) override {
        for (int i = 0; i < autoN_; i++) if (auto_[i].id == id) { auto_[i].v = value; return; }
        if (autoN_ < kAuto) auto_[autoN_++] = {id, value};
    }
    std::vector<std::pair<uint32_t, int>> modulatable() const override {
        std::vector<std::pair<uint32_t, int>> v;
        for (const auto& r : range_) if (r.second.mods) v.push_back({r.first, r.second.mods});
        return v;
    }
    void modulate(const ModVal& x) override {
        if (x.note >= 0) for (int32_t e : ended_) if (e == x.note) return;   // the plug-in has said that this note is over
        Mod* m = mods_.find(x);
        if (!m) { m = mods_.add(); if (!m) return; *m = Mod(); m->note = x.note; m->id = x.id; if (x.note < 0) m->said = 0; }
        m->channel = x.channel; m->key = x.key; m->amount = x.amount; m->idle = 0;
    }
    struct Mod : ModVal { double said = NAN; int idle = 0; };   // said: what the plug-in was told last; idle: frames since somebody last wanted it
    ModList<Mod, kMods> mods_;
    static constexpr int kIdle = 2048;
    int32_t ended_[64] = {}; unsigned endedAt_ = 0;   // the names begin at 1
    std::atomic<bool> modsAnew_{false};   // it was set up again or took other settings: it is told everything once more
    static constexpr int kAuto = 256;
    struct ParamValue { uint32_t id; double v; } auto_[kAuto];   // normalized until sent
    int autoN_ = 0;
    void setParam(uint32_t id, double value) override {
        if (!paramInfoDirty_.load() && range_.find(id) == range_.end()) return;
        touch(id);
        { std::lock_guard<std::mutex> g(setM_); if (set_.size() < 8192) set_.push_back({id, value}); }
        const int64_t now = (int64_t)nowNs();
        if (!active_ || now - lastNs_.load() > 100000000) flush();   // no block comes by itself (nothing plays)
    }
    std::string paramText(uint32_t id, double value) const override {
        const auto r = range_.find(id);
        char b[CLAP_NAME_SIZE] = {0};
        if (r == range_.end() || !params_ || !params_->value_to_text(plug, id, r->second.plain(value), b, sizeof b)) return "";
        b[sizeof b - 1] = 0;
        return asciiClean(b);
    }

    // ---- sound
    bool prepare(double sr, int block, bool offline, std::string& err) override {
        deactivate();
        readPorts();
        if (render_ && (offline || wasOffline_)) { render_->set(plug, offline ? CLAP_RENDER_OFFLINE : CLAP_RENDER_REALTIME); wasOffline_ = offline; }
        { std::lock_guard<std::mutex> g(procM_); refreshParams(); }
        why_ = "being set up";
        if (!plug->activate(plug, sr, 1, (uint32_t)block)) { err = why_ = "the plug-in refused to be switched on"; return false; }
        active_ = true; block_ = block; why_.clear(); processing_ = false; refused_ = false;
        for (auto* L : {&in_, &out_}) for (Port& p : *L) {
            p.data.assign((size_t)p.channels, std::vector<float>((size_t)block, 0.f));
            p.ptr.clear(); for (auto& c : p.data) p.ptr.push_back(c.data());
        }
        inBuf_.assign(in_.size(), {}); outBuf_.assign(out_.size(), {});
        for (size_t i = 0; i < in_.size(); i++) { inBuf_[i].data32 = in_[i].ptr.data(); inBuf_[i].channel_count = (uint32_t)in_[i].channels; }
        for (size_t i = 0; i < out_.size(); i++) { outBuf_[i].data32 = out_[i].ptr.data(); outBuf_[i].channel_count = (uint32_t)out_[i].channels; }
        latency_ = latExt_ ? plugLate(latExt_->get(plug)) : 0;
        blocks_ = 0; lastNs_ = 0; modsAnew_ = true;
        return true;
    }

    bool process(const float* const* in, int inCh, float** out, int outCh, int frames, const NoteEvent* notes, int noteCount, const ProcessContext& c) override {
        if (!active_ || refused_ || frames > block_ || frames < 1 || noteCount > kMaxPluginNotes) return false;
        if (!procM_.try_lock()) return false;   // its settings are being handed over right now
        std::lock_guard<std::mutex> g(procM_, std::adopt_lock);
        AudioMark mark;
        if (!processing_) {
            if (!plug->start_processing(plug)) { refused_ = true; return false; }
            processing_ = true;
        }
        events_.clear();
        takeSet();
        if (modsAnew_.exchange(false)) for (int i = 0; i < mods_.n; i++) mods_.m[i].said = NAN;
        putMods(false, frames);
        for (int i = 0; i < noteCount; i++) note(notes[i], frames);
        putMods(true, frames);
        for (size_t p = 0; p < in_.size(); p++) for (int ch = 0; ch < in_[p].channels; ch++) {
            float* d = in_[p].ptr[(size_t)ch];
            if (p == 0 && inCh > 0) memcpy(d, in[ch < inCh ? ch : inCh - 1], sizeof(float) * (size_t)frames);
            else memset(d, 0, sizeof(float) * (size_t)frames);
        }
        for (Port& p : out_) for (float* d : p.ptr) memset(d, 0, sizeof(float) * (size_t)frames);
        for (auto& b : inBuf_) b.constant_mask = 0;
        for (auto& b : outBuf_) b.constant_mask = 0;
        clap_event_transport_t t{};
        t.header = {sizeof t, 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_TRANSPORT, 0};
        const double secs = (double)c.samplePos / c.sampleRate, beats = c.beats();
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | CLAP_TRANSPORT_HAS_SECONDS_TIMELINE | CLAP_TRANSPORT_HAS_TIME_SIGNATURE | (c.playing ? CLAP_TRANSPORT_IS_PLAYING : 0);
        t.song_pos_beats = (clap_beattime)std::llround(beats * (double)CLAP_BEATTIME_FACTOR); t.song_pos_seconds = (clap_sectime)std::llround(secs * (double)CLAP_SECTIME_FACTOR);
        t.tempo = c.tempo; t.tsig_num = (uint16_t)c.sigN; t.tsig_denom = (uint16_t)c.sigD;
        auto beatTime = [](double b) { return (clap_beattime)std::llround(b * (double)CLAP_BEATTIME_FACTOR); };
        t.bar_number = (int32_t)c.bar(); t.bar_start = beatTime(c.barStart());
        if (c.loops()) {
            t.flags |= CLAP_TRANSPORT_IS_LOOP_ACTIVE; t.loop_start_beats = beatTime(c.loopA); t.loop_end_beats = beatTime(c.loopB);
            auto secAt = [&](double b) { return (clap_sectime)std::llround((secs + (b - beats) * 60 / c.tempo) * (double)CLAP_SECTIME_FACTOR); };   // at the tempo here
            t.loop_start_seconds = secAt(c.loopA); t.loop_end_seconds = secAt(c.loopB);
        }
        clap_process_t p{};
        p.steady_time = steady_; p.frames_count = (uint32_t)frames; p.transport = &t;
        p.audio_inputs = inBuf_.data(); p.audio_inputs_count = (uint32_t)inBuf_.size();
        p.audio_outputs = outBuf_.data(); p.audio_outputs_count = (uint32_t)outBuf_.size();
        const clap_input_events_t ie = events_.list(); const clap_output_events_t oe = outEvents();
        p.in_events = &ie; p.out_events = &oe;
        inBlock_.store(true, std::memory_order_relaxed);
        const clap_process_status r = plug->process(plug, &p);
        inBlock_.store(false, std::memory_order_relaxed);
        steady_ += frames; blocks_++; lastNs_ = (int64_t)nowNs();
        if (r == CLAP_PROCESS_ERROR || out_.empty()) return false;
        const Port& m = out_[0];
        for (int ch = 0; ch < outCh; ch++) {
            if (!m.channels) { memset(out[ch], 0, sizeof(float) * (size_t)frames); continue; }
            memcpy(out[ch], m.ptr[(size_t)std::min(ch, m.channels - 1)], sizeof(float) * (size_t)frames);
        }
        return true;
    }
    int latencySamples() const override { return latency_; }
    bool mapsController(int) const override { return midi_; }
    int perNote() const override { return clapNotes_ ? 2 : mpe_ ? 1 : 0; }
    int64_t tailSamples() const override { const uint32_t t = tailExt_ ? tailExt_->get(plug) : 0; return t >= 0x7fffffffu ? -1 : (int64_t)t; }

    // ---- its settings
    bool getState(std::vector<uint8_t>& o) const override {
        if (!state_) return false;
        const_cast<Instance*>(this)->flushIfIdle();
        o.assign({'A', 'L', 'C', 'P'});
        clap_ostream_t s{&o, [](const clap_ostream_t* s, const void* b, uint64_t n) -> int64_t {
            auto& v = *(std::vector<uint8_t>*)s->ctx; v.insert(v.end(), (const uint8_t*)b, (const uint8_t*)b + n); return (int64_t)n; }};
        return state_->save(plug, &s);
    }
    bool setState(const std::vector<uint8_t>& in) override {
        if (!state_ || in.size() < 4 || memcmp(in.data(), "ALCP", 4)) return false;
        struct R { const uint8_t* p; size_t n; } r{in.data() + 4, in.size() - 4};
        clap_istream_t s{&r, [](const clap_istream_t* s, void* b, uint64_t n) -> int64_t {
            auto& r = *(R*)s->ctx; const size_t k = (size_t)std::min<uint64_t>(n, r.n); memcpy(b, r.p, k); r.p += k; r.n -= k; return (int64_t)k; }};
        { std::lock_guard<std::mutex> g(setM_); set_.clear(); }
        const bool ok = state_->load(plug, &s);
        restarts_++; modsAnew_ = true;
        if (sink_) sink_(evStateSet, (uint32_t)in.size());
        return ok;
    }

    // ---- its window
    bool hasEditor() override { return gui_ && gui_->is_api_supported(plug, api(), false); }
    bool openEditor(void* parent, int& w, int& h, std::function<void(int, int)> onResize, std::string& err) override {
        if (!hasEditor()) { err = "the plug-in has no window of its own"; return false; }
        closeEditor();
        if (!gui_->create(plug, api(), false)) { err = "the plug-in could not make its window"; return false; }
        open_ = true; resized_ = std::move(onResize);
#ifdef _WIN32
        if (parent) gui_->set_scale(plug, (double)GetDpiForWindow((HWND)parent) / 96.0);
#endif
        uint32_t uw = 0, uh = 0;
        if (gui_->get_size(plug, &uw, &uh)) { w = (int)uw; h = (int)uh; }
        clap_window_t cw{}; cw.api = api(); cw.ptr = parent;
        if (parent && !gui_->set_parent(plug, &cw)) { err = "the plug-in refused to attach its window"; closeEditor(); return false; }
        if (gui_->get_size(plug, &uw, &uh) && uw) { w = (int)uw; h = (int)uh; }
        gui_->show(plug);
        Pulse::get().steady(1);
        steadyGui_ = true;
        return true;
    }
    void closeEditor() override {
        if (steadyGui_) { Pulse::get().steady(-1); steadyGui_ = false; }
        if (!open_) return;
        open_ = false;
        gui_->hide(plug);
        gui_->destroy(plug);
        resized_ = nullptr;
    }
    bool editorCanResize() override { return open_ && gui_->can_resize(plug); }
    bool resizeEditor(int& w, int& h) override {
        if (!editorCanResize() || w < 1 || h < 1) return false;
        uint32_t uw = (uint32_t)w, uh = (uint32_t)h;
        gui_->adjust_size(plug, &uw, &uh);
        if (!uw || !uh || !gui_->set_size(plug, uw, uh)) return false;
        w = (int)uw; h = (int)uh;
        return true;
    }

    bool scaleEditor(double scale, int& w, int& h) override {
#ifdef __APPLE__
        (void)scale; (void)w; (void)h; return false;   // the Mac scales the view itself
#else
        if (!open_ || !(scale > 0) || !gui_->set_scale(plug, scale)) return false;
        uint32_t uw = 0, uh = 0;
        if (gui_->get_size(plug, &uw, &uh) && uw && uh) { w = (int)uw; h = (int)uh; }
        return true;
#endif
    }

    bool takeLatencyChanged() override { return latChanged_.exchange(false); }
    int editsFromEditor() const override { return edits_; }
    EditStats editStats() const override { EditStats s; s.performs = edits_; s.begins = begins_; s.ends = ends_; s.restarts = restarts_; s.valueRestarts = restarts_; return s; }
    void setEventSink(std::function<void(uint32_t, uint32_t)> f) override { sink_ = std::move(f); }
    std::set<uint32_t> takeTouchedParams() override { drain(); std::lock_guard<std::mutex> g(touchM_); std::set<uint32_t> t; t.swap(touched_); return t; }
    bool takeReloadAsked() override { return reload_.exchange(false); }
    RunState runState() const override {
        RunState r; r.active = active_; r.processing = processing_; r.blocks = blocks_; r.lastProcessNs = lastNs_; r.why = refused_ ? "the plug-in refused to start processing" : why_; return r;
    }

    void pulse() {   // main thread
        if (callback_.exchange(false)) plug->on_main_thread(plug);
        if (rescans_.load()) {
            std::unique_lock<std::mutex> g(procM_, std::try_to_lock);
            if (g.owns_lock()) {
                const auto flags = rescans_.exchange(0);
                refreshParams();
                g.unlock();
                restarts_++;
                if (sink_) sink_(evRestart, flags);
            } else {
                Pulse::get().wake();
            }
        }
        if (timer_ && !timers_.empty()) {
            const int64_t now = (int64_t)nowNs();
            std::vector<clap_id> due;   // (a timer may be taken away or added while one is called)
            for (Timer& t : timers_) if (now >= t.next) { t.next = now + t.every; due.push_back(t.id); }
            for (clap_id id : due) if (std::any_of(timers_.begin(), timers_.end(), [&](const Timer& t) { return t.id == id; })) timer_->on_timer(plug, id);
        }
        if (flushAsked_.exchange(false)) flushIfIdle();
        if (open_ && (int64_t)nowNs() - lastNs_ > 100000000) flushIfIdle();   // no blocks: its window's changes come this way
        drain();
    }

private:
    struct Range { double lo = 0, hi = 1, def = 0; void* cookie = nullptr; double norm(double v) const { return hi > lo && std::isfinite(v) ? std::clamp((v - lo) / (hi - lo), 0.0, 1.0) : 0; } bool step = false; int mods = 0; double plain(double n) const { const double v = lo + std::clamp(n, 0.0, 1.0) * (hi - lo); return step ? std::round(v) : v; } };
    struct Port { int channels = 0; std::vector<std::vector<float>> data; std::vector<float*> ptr; };
    struct Timer { clap_id id; int64_t every, next; };
    union Any { clap_event_header_t h; clap_event_note_t note; clap_event_param_value_t param; clap_event_midi_t midi; clap_event_note_expression_t expr; clap_event_param_mod_t mod; };
    struct Events {
        static constexpr int kParams = 1024;
        static constexpr int kMax = kParams + 4 * kMaxPluginNotes;   // a finger's note-on may emit three expressions
        std::vector<Any> v = std::vector<Any>((size_t)kMax);
        int n = 0;
        void clear() { n = 0; }
        bool room() const { return n < kMax; }
        clap_input_events_t list() {
            return {this, [](const clap_input_events_t* l) { return (uint32_t)((Events*)l->ctx)->n; },
                    [](const clap_input_events_t* l, uint32_t i) -> const clap_event_header_t* { return &((Events*)l->ctx)->v[i].h; }};
        }
    };

    static Instance* self(const clap_host_t* h) { return (Instance*)h->host_data; }
    static const char* api() {
#if defined(__APPLE__)
        return CLAP_WINDOW_API_COCOA;
#elif defined(_WIN32)
        return CLAP_WINDOW_API_WIN32;
#else
        return CLAP_WINDOW_API_X11;
#endif
    }

    void readPorts() {
        in_.clear(); out_.clear();
        auto* a = (const clap_plugin_audio_ports_t*)plug->get_extension(plug, CLAP_EXT_AUDIO_PORTS);
        for (int d = 0; a && d < 2; d++) {
            const uint32_t n = std::min<uint32_t>(a->count(plug, d == 0), 64);
            for (uint32_t i = 0; i < n; i++) {
                clap_audio_port_info_t pi{};
                Port p; if (a->get(plug, i, d == 0, &pi)) p.channels = (int)std::min<uint32_t>(pi.channel_count, 64);
                (d == 0 ? in_ : out_).push_back(std::move(p));
            }
        }
        notesIn_ = midi_ = mpe_ = false; clapNotes_ = false;
        auto* np = (const clap_plugin_note_ports_t*)plug->get_extension(plug, CLAP_EXT_NOTE_PORTS);
        if (np && np->count(plug, true) > 0) {
            clap_note_port_info_t ni{};
            if (np->get(plug, 0, true, &ni)) {
                notesIn_ = true;
                clapNotes_ = (ni.supported_dialects & CLAP_NOTE_DIALECT_CLAP) != 0;
                mpe_ = !clapNotes_ && (ni.supported_dialects & CLAP_NOTE_DIALECT_MIDI_MPE) != 0;
                midi_ = (ni.supported_dialects & (CLAP_NOTE_DIALECT_MIDI | CLAP_NOTE_DIALECT_MIDI_MPE)) != 0;
            }
        }
    }
    void refreshParams() {   // main thread, with procM_ held
        if (paramInfoDirty_.exchange(false)) readParams();
    }
    void readParams() {
        shown_.clear(); range_.clear();
        const uint32_t n = params_ ? std::min<uint32_t>(params_->count(plug), 65536) : 0;
        for (uint32_t i = 0; i < n; i++) {
            clap_param_info_t pi{};
            if (!params_->get_info(plug, i, &pi)) continue;
            pi.name[sizeof pi.name - 1] = 0;
            if (!(std::isfinite(pi.min_value) && std::isfinite(pi.max_value) && pi.max_value > pi.min_value)) pi.min_value = pi.max_value = std::isfinite(pi.default_value) ? pi.default_value : 0;   // no range: a knob that stays where it is
            Range r; r.lo = pi.min_value; r.hi = pi.max_value; r.def = pi.default_value; r.cookie = pi.cookie; r.step = (pi.flags & CLAP_PARAM_IS_STEPPED) != 0;
            // each note by its own name: one that only knows keys or channels gets the amount for all of them
            if (pi.flags & CLAP_PARAM_IS_MODULATABLE) r.mods = pi.flags & CLAP_PARAM_IS_MODULATABLE_PER_NOTE_ID && clapNotes_ ? 2 : 1;
            range_[pi.id] = r;
            ParamInfo p;
            p.id = pi.id; p.name = str(pi.name); p.defaultValue = r.norm(r.def); p.steps = r.step ? (int)std::min(100000.0, std::max(1.0, std::round(r.hi - r.lo))) : 0;
            p.automatable = (pi.flags & CLAP_PARAM_IS_AUTOMATABLE) != 0; p.readOnly = (pi.flags & CLAP_PARAM_IS_READONLY) != 0;
            p.isBypass = (pi.flags & CLAP_PARAM_IS_BYPASS) != 0; p.hidden = (pi.flags & CLAP_PARAM_IS_HIDDEN) != 0;
            shown_.push_back(std::move(p));
        }
    }
    void touch(uint32_t id) { std::lock_guard<std::mutex> g(touchM_); if (touched_.size() < 100000) touched_.insert(id); }

    void putValue(uint32_t id, void* cookie, double plain) {
        Any& e = events_.v[(size_t)events_.n++];
        e.param = {};
        e.param.header = {sizeof(clap_event_param_value_t), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0};
        e.param.param_id = id; e.param.cookie = cookie;
        e.param.note_id = -1; e.param.port_index = -1; e.param.channel = -1; e.param.key = -1; e.param.value = plain;
    }
    void takeSet() {   // the values set by the app, into this block (audio thread: never waits)
        if (paramInfoDirty_.load()) return;   // keep the values until the main thread has fresh ranges and cookies
        for (int i = 0; i < autoN_ && events_.n < Events::kParams; i++)
            if (const auto r = range_.find(auto_[i].id); r != range_.end()) putValue(auto_[i].id, r->second.cookie, r->second.plain(auto_[i].v));
        autoN_ = 0;
        if (!setM_.try_lock()) return;
        size_t k = 0;
        for (; k < set_.size() && events_.n < Events::kParams; k++) {
            if (const auto r = range_.find(set_[k].id); r != range_.end()) putValue(set_[k].id, r->second.cookie, r->second.plain(set_[k].v));
        }
        set_.erase(set_.begin(), set_.begin() + (std::ptrdiff_t)k);   // (keeps its memory)
        setM_.unlock();
    }
    // the amounts beside the values, where they changed. Those of one note come after the note itself, so `notes` last; in order of time
    void putMods(bool notes, int frames) {
        const uint32_t at = notes && events_.n ? events_.v[(size_t)events_.n - 1].h.time : 0;
        for (int i = 0; i < mods_.n; i++) {
            Mod& m = mods_.m[i]; if ((m.note >= 0) != notes) continue;
            const bool gone = m.idle > kIdle; const double want = gone ? 0 : m.amount;
            m.idle += frames;
            if (want != m.said) {
                const auto r = range_.find(m.id);
                if (r != range_.end() && r->second.mods && std::isfinite(want)) {
                    if (!events_.room()) { m.idle -= frames; continue; }   // with the next block
                    Any& e = events_.v[(size_t)events_.n++]; e.mod = {};
                    e.mod.header = {sizeof(clap_event_param_mod_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_MOD, 0};
                    e.mod.param_id = m.id; e.mod.cookie = r->second.cookie; e.mod.amount = want * (r->second.hi - r->second.lo);
                    e.mod.note_id = m.note; e.mod.port_index = (int16_t)(notes ? 0 : -1); e.mod.channel = m.channel; e.mod.key = m.key;
                }
                m.said = want;
            }
            if (gone) { m = mods_.m[--mods_.n]; mods_.at = 0; i--; }
        }
    }
    // a finger's bend, pressure or slide (channels 2 to 16, see plugin_api.h): CLAP has them for each note. What comes before the finger's
    // note waits for it
    void express(int ch, int w, uint32_t at) {
        if (!events_.room()) return;
        static const clap_note_expression id[3] = {CLAP_NOTE_EXPRESSION_TUNING, CLAP_NOTE_EXPRESSION_PRESSURE, CLAP_NOTE_EXPRESSION_BRIGHTNESS};
        const Finger& f = finger_[ch];
        Any& e = events_.v[(size_t)events_.n++];
        e.expr = {}; e.expr.header = {sizeof(clap_event_note_expression_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION, CLAP_EVENT_IS_LIVE};
        e.expr.expression_id = id[w]; e.expr.note_id = f.id; e.expr.port_index = 0; e.expr.channel = (int16_t)ch; e.expr.key = (int16_t)f.key; e.expr.value = f.v[w];
    }
    void note(const NoteEvent& n, int frames) {
        if (!notesIn_ || !events_.room()) return;
        const uint32_t at = (uint32_t)std::clamp(n.offset, 0, frames - 1);
        const int ch = n.channel & 15, key = n.pitch & 127;
        Any& e = events_.v[(size_t)events_.n];
        auto midi = [&](int a, int b, int c) {
            e.midi = {}; e.midi.header = {sizeof(clap_event_midi_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_MIDI, CLAP_EVENT_IS_LIVE};
            e.midi.data[0] = (uint8_t)(a | ch); e.midi.data[1] = (uint8_t)std::clamp(b, 0, 127); e.midi.data[2] = (uint8_t)std::clamp(c, 0, 127);
            events_.n++;
        };
        if (ch > 0 && clapNotes_ && (n.kind >= 2 || (n.kind == 1 && n.pitch == 74))) {
            const int w = n.kind == 2 ? 0 : n.kind == 3 ? 1 : 2;
            finger_[ch].v[w] = w ? std::clamp((double)n.velocity, 0.0, 1.0) : n.velocity * 48.0;
            if (finger_[ch].key >= 0) express(ch, w, at);
            return;
        }
        if (n.kind == 0 && clapNotes_) {
            e.note = {}; e.note.header = {sizeof(clap_event_note_t), at, CLAP_CORE_EVENT_SPACE_ID, (uint16_t)(n.on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF), CLAP_EVENT_IS_LIVE};
            e.note.note_id = -1; e.note.port_index = 0; e.note.channel = (int16_t)ch; e.note.key = (int16_t)key; e.note.velocity = n.on ? std::clamp((double)n.velocity, 0.0, 1.0) : 0;
            if (n.on) e.note.note_id = n.id;   // (its end names no note: it ends every one of that key)
            events_.n++;
            if (ch > 0) {   // a finger's note has a name of its own, so its moves reach it alone
                Finger& f = finger_[ch];
                if (n.on && n.id >= 0) { f.id = n.id; f.key = key; }
                else if (n.on) { f.id = nextId_; nextId_ = nextId_ >= 0x3fffffff ? 1 : nextId_ + 1; f.key = key; }
                e.note.note_id = f.key == key ? f.id : -1;
                if (n.on) { for (int w = 0; w < 3; w++) express(ch, w, at); }
                else if (f.key == key) f.key = -1;
            }
        } else if (n.kind == 0) midi(n.on ? 0x90 : 0x80, key, n.on ? std::max(1, (int)std::lround(n.velocity * 127)) : 0);
        else if (midi_ && n.kind == 1) midi(0xB0, key, (int)std::lround(n.velocity * 127));
        else if (midi_ && n.kind == 3) midi(0xD0, (int)std::lround(n.velocity * 127), 0);
        else if (midi_) { const int b = std::clamp((int)std::lround((n.velocity + 1) * 8192), 0, 16383); midi(0xE0, b & 127, b >> 7); }
        else if (n.kind >= 2) {   // CLAP's own way: bend and pressure of every note
            e.expr = {}; e.expr.header = {sizeof(clap_event_note_expression_t), at, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION, CLAP_EVENT_IS_LIVE};
            e.expr.expression_id = n.kind == 2 ? CLAP_NOTE_EXPRESSION_TUNING : CLAP_NOTE_EXPRESSION_PRESSURE;
            e.expr.note_id = -1; e.expr.port_index = -1; e.expr.channel = -1; e.expr.key = -1; e.expr.value = n.kind == 2 ? n.velocity * 2.0 : n.velocity;
            events_.n++;
        }
    }
    void noteOver(int32_t id) {   // (audio thread, or a flush while no block runs)
        if (id < 0) return;
        ended_[endedAt_++ & 63] = id;
        for (int i = 0; i < mods_.n; i++) if (mods_.m[i].note == id) { mods_.m[i] = mods_.m[--mods_.n]; i--; }
        mods_.at = 0;
    }
    clap_output_events_t outEvents() {
        return {this, [](const clap_output_events_t* l, const clap_event_header_t* h) -> bool {
            Instance* s = (Instance*)l->ctx;
            if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) return true;
            if (h->type == CLAP_EVENT_NOTE_END) { s->noteOver(((const clap_event_note_t*)h)->note_id); return true; }
            Ev e{};
            if (h->type == CLAP_EVENT_PARAM_VALUE) { auto* p = (const clap_event_param_value_t*)h; e = {0, p->param_id, p->value}; }
            else if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || h->type == CLAP_EVENT_PARAM_GESTURE_END) e = {(uint8_t)(h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? 1 : 2), ((const clap_event_param_gesture_t*)h)->param_id, 0};
            else return true;
            const uint32_t w = s->wr_.load(std::memory_order_relaxed);
            if (w - s->rd_.load(std::memory_order_acquire) >= (uint32_t)kRing) return true;   // full: the values are read again at the end of the gesture
            s->ring_[w % kRing] = e;
            s->wr_.store(w + 1, std::memory_order_release);
            return true;
        }};
    }
    void drain() {   // main thread
        uint32_t r = rd_.load(std::memory_order_relaxed);
        const uint32_t w = wr_.load(std::memory_order_acquire);
        for (; r != w; r++) {
            const Ev e = ring_[r % kRing];
            touch(e.id);
            if (e.kind == 0) edits_++;
            else { (e.kind == 1 ? begins_ : ends_)++; if (sink_) sink_(e.kind == 1 ? evGestureBegin : evGestureEnd, e.id); }
        }
        rd_.store(r, std::memory_order_release);
    }
    void flushIfIdle() {
        bool any; { std::lock_guard<std::mutex> g(setM_); any = !set_.empty(); }
        if (any || open_) if ((int64_t)nowNs() - lastNs_ > 50000000) flush();
    }
    void flush() {   // main thread, while no block runs
        if (!params_) return;
        std::lock_guard<std::mutex> g(procM_);
        refreshParams();
        events_.clear(); takeSet();
        const clap_input_events_t ie = events_.list(); const clap_output_events_t oe = outEvents();
        if (active_) { AudioMark m; params_->flush(plug, &ie, &oe); }
        else params_->flush(plug, &ie, &oe);
    }
    void deactivate() {
        if (!active_) return;
        std::lock_guard<std::mutex> g(procM_);
        if (processing_) { AudioMark m; plug->stop_processing(plug); processing_ = false; }
        plug->deactivate(plug);
        active_ = false;
    }

    // ---- what the plug-in may ask the host
    static const void* extension(const char* id) {
        static const clap_host_log_t log = {[](const clap_host_t*, clap_log_severity, const char*) {}};
        static const clap_host_thread_check_t thread = {[](const clap_host_t*) { return !tAudio && std::this_thread::get_id() == gMain; }, [](const clap_host_t*) { return tAudio; }};
        static const clap_host_latency_t latency = {[](const clap_host_t* h) { Instance* s = self(h); if (s->latExt_) s->latency_ = plugLate(s->latExt_->get(s->plug)); s->latChanged_ = true; }};
        static const clap_host_tail_t tail = {[](const clap_host_t*) {}};
        static const clap_host_state_t state = {[](const clap_host_t* h) { Instance* s = self(h); s->edits_++; if (s->sink_) s->sink_(evGestureEnd, CLAP_INVALID_ID); }};   // something no parameter shows
        static const clap_host_params_t params = {
            [](const clap_host_t* h, clap_param_rescan_flags f) {
                Instance* s = self(h);
                // A plug-in can ask from inside a locked call such as an inactive parameter flush.
                if (f & (CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_ALL)) s->paramInfoDirty_ = true;
                s->rescans_.fetch_or(f);
                Pulse::get().wake();
            },
            [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
            [](const clap_host_t* h) { self(h)->flushAsked_ = true; Pulse::get().wake(); }};
        static const clap_host_audio_ports_t ports = {[](const clap_host_t*, uint32_t) { return false; }, [](const clap_host_t* h, uint32_t) { self(h)->reload_ = true; }};
        static const clap_host_note_ports_t notePorts = {[](const clap_host_t*) -> uint32_t { return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI | CLAP_NOTE_DIALECT_MIDI_MPE; }, [](const clap_host_t*, uint32_t) {}};
        static const clap_host_timer_support_t timers = {
            [](const clap_host_t* h, uint32_t ms, clap_id* id) {
                Instance* s = self(h); ms = std::max<uint32_t>(ms, 15);
                *id = s->nextTimer_++; s->timers_.push_back({*id, (int64_t)ms * 1000000, (int64_t)nowNs() + (int64_t)ms * 1000000});
                Pulse::get().steady(1); return true;
            },
            [](const clap_host_t* h, clap_id id) {
                Instance* s = self(h);
                for (size_t i = 0; i < s->timers_.size(); i++) if (s->timers_[i].id == id) { s->timers_.erase(s->timers_.begin() + (std::ptrdiff_t)i); Pulse::get().steady(-1); return true; }
                return false;
            }};
#ifdef __linux__
        static const clap_host_posix_fd_support_t fds = {
            [](const clap_host_t* h, int fd, clap_posix_fd_flags_t f) {
                Instance* s = self(h);
                const auto* ext = (const clap_plugin_posix_fd_support_t*)s->plug->get_extension(s->plug, CLAP_EXT_POSIX_FD_SUPPORT);
                if (!ext || !ext->on_fd || s->fds_.count(fd)) return false;
                s->fds_[fd] = RunLoop::addFd(fd, pollOf(f), [s, ext, fd](short r) {
                    ext->on_fd(s->plug, fd, (clap_posix_fd_flags_t)((r & POLLIN ? CLAP_POSIX_FD_READ : 0) | (r & POLLOUT ? CLAP_POSIX_FD_WRITE : 0) | (r & (POLLERR | POLLHUP) ? CLAP_POSIX_FD_ERROR : 0)));
                });
                return true;
            },
            [](const clap_host_t* h, int fd, clap_posix_fd_flags_t f) { Instance* s = self(h); auto it = s->fds_.find(fd); return it != s->fds_.end() && RunLoop::setEvents(it->second, pollOf(f)); },
            [](const clap_host_t* h, int fd) { Instance* s = self(h); auto it = s->fds_.find(fd); if (it == s->fds_.end()) return false; RunLoop::remove(it->second); s->fds_.erase(it); return true; }};
#endif
        static const clap_host_gui_t gui = {
            [](const clap_host_t*) {},
            [](const clap_host_t* h, uint32_t w, uint32_t hh) { Instance* s = self(h); postMainFor(s, [s, w, hh] { if (s->open_ && s->resized_) s->resized_((int)w, (int)hh); }); return true; },
            [](const clap_host_t*) { return false; }, [](const clap_host_t*) { return false; },
            [](const clap_host_t*, bool) {}};
        static const clap_host_thread_pool_t pool = {[](const clap_host_t* h, uint32_t n) {   // only from inside a block
            Instance* s = self(h);
            if (!tAudio || !s->helpers_ || !s->inBlock_.load(std::memory_order_relaxed)) return false;
            return n == 0 || s->helpers_->run(s->plug, s->workers_, n);
        }};
        static const struct { const char* id; const void* p; } all[] = {
            {CLAP_EXT_THREAD_POOL, &pool},
            {CLAP_EXT_LOG, &log}, {CLAP_EXT_THREAD_CHECK, &thread}, {CLAP_EXT_LATENCY, &latency}, {CLAP_EXT_TAIL, &tail}, {CLAP_EXT_STATE, &state}, {CLAP_EXT_PARAMS, &params},
            {CLAP_EXT_AUDIO_PORTS, &ports}, {CLAP_EXT_NOTE_PORTS, &notePorts}, {CLAP_EXT_TIMER_SUPPORT, &timers}, {CLAP_EXT_GUI, &gui},
#ifdef __linux__
            {CLAP_EXT_POSIX_FD_SUPPORT, &fds},
#endif
        };
        for (auto& e : all) if (!strcmp(id, e.id)) return e.p;
        return nullptr;
    }
    // now on the main thread, else there a moment later when the plug-in still lives
    static void postMainFor(Instance* s, std::function<void()> f) {
        if (std::this_thread::get_id() == gMain) { f(); return; }
        postMain([w = std::weak_ptr<int>(s->alive_), f = std::move(f)] { if (w.lock()) f(); });
    }

    const clap_plugin_params_t* params_ = nullptr;
    const clap_plugin_state_t* state_ = nullptr;
    const clap_plugin_latency_t* latExt_ = nullptr;
    const clap_plugin_tail_t* tailExt_ = nullptr;
    const clap_plugin_gui_t* gui_ = nullptr;
    const clap_plugin_timer_support_t* timer_ = nullptr;
    const clap_plugin_render_t* render_ = nullptr;
    const clap_plugin_thread_pool_t* workers_ = nullptr;
    std::shared_ptr<Helpers> helpers_;
    std::atomic<bool> inBlock_{false};
    std::vector<ParamInfo> shown_;
    std::map<uint32_t, Range> range_;
    std::vector<Port> in_, out_;
    std::vector<clap_audio_buffer_t> inBuf_, outBuf_;
    Events events_;
    std::mutex procM_;             // a block, or the settings handed over outside one
    mutable std::mutex setM_;
    std::vector<ParamValue> set_;
    std::mutex touchM_;
    std::set<uint32_t> touched_;
    Ev ring_[kRing];
    std::atomic<uint32_t> rd_{0}, wr_{0};
    std::atomic<clap_param_rescan_flags> rescans_{0};
    std::atomic<bool> paramInfoDirty_{false};
    std::atomic<bool> callback_{false}, flushAsked_{false}, reload_{false}, latChanged_{false}, active_{false}, processing_{false}, refused_{false};
    std::atomic<int> edits_{0}, begins_{0}, ends_{0}, restarts_{0}, latency_{0};
    std::atomic<uint64_t> blocks_{0};
    std::atomic<int64_t> lastNs_{0};
    int64_t steady_ = 0;
    int block_ = 0;
    struct Finger { int key = -1; int32_t id = -1; double v[3] = {0, 0, 64.0 / 127}; };   // the note a finger holds; bend in semitones, pressure, slide
    Finger finger_[16]; int32_t nextId_ = 1; bool mpe_ = false;
    bool notesIn_ = false, clapNotes_ = false, midi_ = false, open_ = false, steadyGui_ = false, wasOffline_ = false;
    std::vector<Timer> timers_;
#ifdef __linux__
    static short pollOf(clap_posix_fd_flags_t f) { return (short)((f & CLAP_POSIX_FD_READ ? POLLIN : 0) | (f & CLAP_POSIX_FD_WRITE ? POLLOUT : 0)); }
    std::map<int, int> fds_;   // the plug-in's descriptors, their numbers in the loop
#endif
    clap_id nextTimer_ = 1;
    std::string why_;
    std::function<void(uint32_t, uint32_t)> sink_;
    std::function<void(int, int)> resized_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

void Pulse::run() {
    std::vector<Instance*> L;
    { std::lock_guard<std::mutex> g(m_); L = all_; }
    for (Instance* i : L) {
        bool here; { std::lock_guard<std::mutex> g(m_); here = std::find(all_.begin(), all_.end(), i) != all_.end(); }
        if (here) i->pulse();   // (plug-ins are made and let go on this thread, so it stays while this runs)
    }
}

class ClapFormat : public PluginFormat {
public:
    std::string name() const override { return "clap"; }
    std::vector<std::string> defaultFolders() const override {
        std::vector<std::string> v;
        if (const char* p = getenv("CLAP_PATH")) {
#ifdef _WIN32
            const char sep = ';';
#else
            const char sep = ':';
#endif
            std::string s = p, one;
            for (char c : s + sep) { if (c != sep) { one += c; continue; } if (!one.empty()) v.push_back(one); one.clear(); }
        }
#if defined(__APPLE__)
        if (const char* home = getenv("HOME")) v.push_back(std::string(home) + "/Library/Audio/Plug-Ins/CLAP");
        v.push_back("/Library/Audio/Plug-Ins/CLAP");
#elif defined(_WIN32)
        if (const char* d = getenv("LOCALAPPDATA")) v.push_back(std::string(d) + "\\Programs\\Common\\CLAP");
        if (const char* d = getenv("CommonProgramFiles")) v.push_back(std::string(d) + "\\CLAP");
#else
        if (const char* home = getenv("HOME")) v.push_back(std::string(home) + "/.clap");
        v.push_back("/usr/lib/clap"); v.push_back("/usr/lib64/clap"); v.push_back("/usr/local/lib/clap");
        if (getenv("FLATPAK_ID")) v.push_back("/app/extensions/Plugins/clap");   // the plug-ins Flathub has
#endif
        return v;
    }
    std::vector<std::string> findBundles(const std::vector<std::string>& folders) const override { return findPluginFiles(folders, ".clap"); }
    ScanResult scanInProcess(const std::string& path) override {
        ScanResult r; r.path = path; r.archs = bundleArchs(path);
        gMain = std::this_thread::get_id();
        auto lib = Library::open(path, r.error);
        if (!lib) return r;
        const uint32_t n = lib->factory->get_plugin_count(lib->factory);
        for (uint32_t i = 0; i < n; i++) {
            const clap_plugin_descriptor_t* d = lib->factory->get_plugin_descriptor(lib->factory, i);
            if (!d || !d->id) continue;
            PluginInfo p = infoOf(d, path);
            if (p.isInstrument || p.isEffect) r.plugins.push_back(std::move(p));
        }
        r.ok = true;
        return r;
    }
    std::unique_ptr<PluginInstance> create(const PluginInfo& info, std::string& err) override {
        gMain = std::this_thread::get_id();
        auto lib = Library::open(info.path, err);
        if (!lib) return nullptr;
        auto p = std::make_unique<Instance>();
        p->lib = lib; p->pinfo = info; p->pinfo.format = "clap";
        const uint32_t n = lib->factory->get_plugin_count(lib->factory);
        bool found = false;
        for (uint32_t i = 0; i < n && !found; i++) {
            const clap_plugin_descriptor_t* d = lib->factory->get_plugin_descriptor(lib->factory, i);
            if (!d || !d->id || (info.uid.empty() ? !info.name.empty() && str(d->name) != info.name : info.uid != d->id)) continue;
            p->pinfo = infoOf(d, info.path); found = true;
        }
        if (!found) { err = "no such plug-in in this file"; return nullptr; }
        if (!p->start(err)) return nullptr;
        return p;
    }
};
}  // namespace

void setPluginHelper(std::function<bool()> enter, std::function<void()> leave) {
    std::lock_guard<std::mutex> g(gHelperM); gHelperEnter = std::move(enter); gHelperLeave = std::move(leave);
}
void setPluginMainPost(std::function<void(std::function<void()>)> post) {
#ifdef __linux__
    RunLoop::setPost(post);
#endif
    std::lock_guard<std::mutex> g(gPostM); gPost = std::move(post);
}
void postPluginMain(std::function<void()> f) {
    std::function<void(std::function<void()>)> p;
    { std::lock_guard<std::mutex> g(gPostM); p = gPost; }
    if (p) p(std::move(f));
}
PluginFormat* clapFormat() { static ClapFormat f; return &f; }

}  // namespace al
