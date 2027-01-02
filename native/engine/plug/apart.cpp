// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Plug-ins in processes of their own: see apart.h.
#include "plug_helpers.h"
#include "apart.h"
#include "plug_ui.h"
#include "../../host/live_tools.h"
#include "../../host/plugin_api.h"

#include "apart_sys.h"
#include "helper_net.h"
#include "plug_snap.h"
#include "ara_link.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <utility>
#include <set>

#include "../../common/json.h"
#include "../../common/coreaudio.h"
#ifdef __linux__
#include <poll.h>
#include <sys/eventfd.h>
#endif

namespace al {
namespace {
thread_local int64_t tlDue = 0; std::atomic<int64_t> gDueAhead{0};
constexpr int kFrames = 4096, kCh = 2, kNotes = 1024, kAutos = 256;
constexpr int64_t kHungNs = 3000000000ll;   // a block that is not back by then: the plug-in hangs
constexpr int64_t kLostNs = 1000000000ll;   // ... or the helper computer is gone: a pulled cable says nothing

struct AutoVal { uint32_t id; double v; };
// one plug-in's place in shared memory. req: the app has put a block there; ack: the plug-in is done with it
struct Shared {
    std::atomic<uint32_t> req, ack, asleep, latChanged, reload;   // asleep: the app's thread sleeps until the block is done
    std::atomic<int32_t> latency, prio;       // prio: the real-time priority of the thread that asks (0: none)
    std::atomic<uint32_t> plays, asked;       // a thread is inside the plug-in now (a block, a call): who it was when the process ends
    int32_t frames, inCh, outCh, nNotes, nAutos, ok;
    ProcessContext ctx;
    NoteEvent notes[kNotes];
    AutoVal autos[kAutos]; ModVal mods[kMods]; int32_t nMods;
    float in[kCh][kFrames], out[kCh][kFrames];
};
// What a process's sound threads wait at. Waking a thread costs far more than most plug-ins do in a block, so one that has just
// finished a block looks out for the next a moment longer, where that has paid off before: the plug-ins of a track come one after
// the other. bell: counts the blocks put anywhere; awake: threads that look out; asleep: threads to wake.
struct Door { std::atomic<uint32_t> bell, awake, asleep, joined; };   // joined: threads in the sound card's workgroup (Mac)
constexpr int64_t kLookNs = 40000;
// ---- the lines on the socket: length, kind, the plug-in's number, then the values in order
enum Op : uint32_t { opReply = 1, opEvent, opSize, opDoor, opCreate, opDestroy, opPrepare, opParams, opVals, opSet, opText, opGetState, opSetState,
                     opHasEditor, opOpen, opClose, opCanResize, opResize, opScale, opPresets, opLoadPreset, opStats, opTouched,
                     // ARA (apart_ara.inc). The last four: from the process to the app
                     opAraWindow, opAraBind, opAraUnbind, opAraClips, opAraSelect, opAraNotes, opAraSong, opAraEdits, opAraStore, opAraStatus,
                     opAraRead, opAraDrop, opAraEvent, opAraProgress,
                     // the windows, where they are the process's own (Mac, Windows)
                     opWinOpen, opWinClose, opWinFrame, opWinApp, opWinSize, opWinZoom, opWinSnap, opWinSized, opWinHand, opWinDrag, opWinShut, opWinKey };
struct Out {
    std::vector<uint8_t> b;
    template <class T> Out& v(const T& x) { const uint8_t* p = (const uint8_t*)&x; b.insert(b.end(), p, p + sizeof x); return *this; }
    Out& s(const std::string& x) { v((uint32_t)x.size()); b.insert(b.end(), x.begin(), x.end()); return *this; }
    Out& d(const std::vector<uint8_t>& x) { v((uint32_t)x.size()); b.insert(b.end(), x.begin(), x.end()); return *this; }
};
struct In {
    std::vector<uint8_t> b; size_t at = 0; bool bad = false;
    template <class T> T v() { T x{}; if (at + sizeof x > b.size()) { bad = true; return x; } std::memcpy(&x, b.data() + at, sizeof x); at += sizeof x; return x; }
    std::string s() { const uint32_t n = v<uint32_t>(); if (bad || at + n > b.size()) { bad = true; return ""; } std::string x((const char*)b.data() + at, n); at += n; return x; }
    std::vector<uint8_t> d() { const uint32_t n = v<uint32_t>(); if (bad || at + n > b.size()) { bad = true; return {}; } std::vector<uint8_t> x(b.begin() + (std::ptrdiff_t)at, b.begin() + (std::ptrdiff_t)(at + n)); at += n; return x; }
};
struct Head { uint32_t size, op, id; };

bool sendMsg(sys::Line& l, const Head& h, const std::vector<uint8_t>& body, const sys::Gift* g) {
    std::vector<uint8_t> all(sizeof h + body.size());
    std::memcpy(all.data(), &h, sizeof h);
    if (!body.empty()) std::memcpy(all.data() + sizeof h, body.data(), body.size());
    return l.send(all.data(), all.size(), g);
}
bool readMsg(sys::Line& l, Head& h, In& in, sys::Gift* g) {
    if (!l.read(&h, sizeof h, g) || h.size > (1u << 30)) return false;
    in = In(); in.b.resize(h.size);
    return !h.size || l.read(in.b.data(), h.size, g);
}
void put(Out& o, const PluginInfo& i) { o.s(i.format).s(i.path).s(i.uid).s(i.name).s(i.vendor).s(i.version).s(i.categories).s(i.sdk).v(i.isInstrument).v(i.isEffect); }
PluginInfo getInfo(In& in) {
    PluginInfo i; i.format = in.s(); i.path = in.s(); i.uid = in.s(); i.name = in.s(); i.vendor = in.s(); i.version = in.s(); i.categories = in.s(); i.sdk = in.s();
    i.isInstrument = in.v<bool>(); i.isEffect = in.v<bool>(); return i;
}

// ---- ARA: a piece of a sound for the plug-in's process
constexpr int kPiece = 65536, kPieces = 4;
struct Piece { std::atomic<uint32_t> done; float s[kCh][kPiece]; };
// ... and what the app holds for one process
struct AraBox {
    struct Sound { std::shared_ptr<const std::vector<float>> L, R; uint32_t given = 0; };   // given: how often a track was handed it
    std::mutex m; std::map<uint32_t, Sound> sounds; uint32_t next = 0;                     // m: the reader looks them up
    sys::Mem mem[kPieces]; bool open = false;
    std::set<std::string> factories; long song = -1, edits = -1, holds = -1;                // the tempo and edits it was told; holds: the opened song its sounds are of
    void read(In& in); void drop(In& in);
};

// ================================================================ the app's side
class Remote;
void winSaid(uint32_t op, In in);
// one process, for one maker's plug-ins. The last stand-in that lets go of it ends it
struct Proc {
    std::string maker; bool away = false, lost = false;   // away: its plug-ins run on the helper computer; lost: that one is gone (written before dead)
    sys::Line line; sys::Kid kid; sys::Mem doorMem; Door* door = nullptr;
    std::atomic<bool> dead{false};
    std::string why;                     // written before dead
    std::mutex sendM, callM, replyM, listM;
    std::condition_variable replyCv;
    bool replied = false; In reply;
    std::map<uint32_t, Remote*> list;    // listM; null: still being set up
    std::map<uint32_t, std::pair<Shared*, sys::Mem>> waits;   // listM: their shared memory
    std::thread reader; AraBox ara;

    bool send(uint32_t op, uint32_t id, const Out& o, const sys::Gift* pass = nullptr) {
        if (dead.load()) return false;
        std::lock_guard<std::mutex> g(sendM);
        return line.open() && sendMsg(line, {(uint32_t)o.b.size(), op, id}, o.b, pass);
    }
    // a call that waits for its answer; one that takes longer than `secs` ends the process
    bool call(uint32_t op, uint32_t id, const Out& o, In& r, int secs, const sys::Gift* pass = nullptr) {
        std::lock_guard<std::mutex> one(callM);
        { std::lock_guard<std::mutex> g(replyM); replied = false; }
        if (!send(op, id, o, pass)) return false;
        std::unique_lock<std::mutex> g(replyM);
        if (!replyCv.wait_for(g, std::chrono::seconds(secs), [&] { return replied || dead.load(); })) { g.unlock(); end("does not answer"); return false; }
        if (!replied) return false;
        r = std::move(reply); return true;
    }
    void end(const char* w) { bool no = false; if (stopping.compare_exchange_strong(no, true)) { stopWhy = w; kid.kill(); } }
    std::atomic<bool> stopping{false}; std::atomic<const char*> stopWhy{nullptr};
    void read();
    ~Proc();
};
// never destroyed: a process's watcher may still lock them while the app quits (the Mac ends such a program)
std::mutex& gProcM = *new std::mutex;
std::map<std::string, std::weak_ptr<Proc>>& gProcs = *new std::map<std::string, std::weak_ptr<Proc>>;
std::atomic<int> gOn{-1};
// path|uid. gSplit: ended, or may have, since the app started
std::mutex& gRoomM = *new std::mutex; std::set<std::string>& gAlone = *new std::set<std::string>; std::set<std::string>& gProven = *new std::set<std::string>; std::set<std::string>& gSplit = *new std::set<std::string>; bool gMixed = false;
std::string fileOf(const PluginInfo& i) { return i.path + "|" + i.uid; }
// the helper computer (gRoomM): where it is, its code, and the plug-ins that run there
HelperUse& gHelp = *new HelperUse;
bool helped(const std::string& file) { std::lock_guard<std::mutex> g(gRoomM); return !gHelp.host.empty() && gHelp.files.count(file); }
std::string roomFor(const PluginInfo& i, const std::string& maker, int where) {
    const std::string me = fileOf(i), own = "new " + me;
    if (where < 0 ? helped(me) : where > 0) return "helper " + me;
    {
        std::lock_guard<std::mutex> g(gRoomM);
        if (gAlone.count(me) || gSplit.count(me)) return "alone " + me;
        if (gMixed && gProven.count(me)) return "proven";
        if (!gMixed) return maker.empty() ? i.path : maker;
    }
    // a new one: a room of its own while there are few of those, more on a computer with more cores. Every room costs a wake-up a block
    std::lock_guard<std::mutex> g(gProcM); int n = 0;
    for (auto& kv : gProcs) if (kv.first.compare(0, 4, "new ") == 0) if (auto p = kv.second.lock(); p && !p->dead.load()) { if (kv.first == own) return own; ++n; }
    return n < std::max(2, (int)std::thread::hardware_concurrency() / 2) || maker.empty() ? own : "maker " + maker;
}

// a stand-in's plug-in in one process: another one takes its place after a crash (revive)
struct Line {
    std::shared_ptr<Proc> proc; uint32_t id = 0; Shared* sh = nullptr; sys::Mem mem;
    ~Line() {
        if (proc) { { std::lock_guard<std::mutex> g(proc->listM); proc->list.erase(id); proc->waits.erase(id); } if (!proc->dead.load()) { In r; proc->call(opDestroy, id, {}, r, 10); } }
        mem.end(sizeof(Shared));
    }
};
constexpr uint32_t kShow = 103;
struct FarAra {   // the ARA side of a stand-in (FarLink)
    virtual ~FarAra() = default;
    virtual bool bindTo(Line& l, std::string& err) = 0;
    virtual std::string giveTo(Line& l) = 0;   // the track's clips
    virtual void analysed(float v) = 0;
};
std::mutex& gFarM = *new std::mutex;   // every FarAra, and what a process was told of the song. Held while one comes back after a crash
class Remote : public PluginInstance {
public:
    int where = -1; std::atomic<bool> came{false};   // where: as apartCreate says; came: from the helper, which was lost
    FarAra* ara = nullptr; bool araRoom = false;   // ara: gFarM and cbM
    std::string room() const { return araRoom ? "ara " + pinfo.path : roomFor(pinfo, maker, where); }   // one document per plug-in: all its tracks together
    std::shared_ptr<Line> line; mutable std::mutex lineM;   // the audio thread reads `line` under blockM, where revive changes it, too
    std::shared_ptr<Line> ln() const { std::lock_guard<std::mutex> g(lineM); return line; }
    std::string maker; double sr = 0; int block = 0; bool off = false;
    PluginInfo pinfo; BusLayout bl; HostDiag d;
    std::atomic<bool> prepared{false}, gone{false}, blamed{false};   // gone: no sound comes from it now; blamed: its process ended by it
    mutable std::atomic<int> lat{0};                   // its latency as last seen: asked for by the audio thread
    std::atomic<uint64_t> blocks{0}; std::atomic<int64_t> lastNs{0};
    std::atomic<int64_t> ranUs{0}; std::atomic<float> heavy{0};   // since the last apartRan(); heavy: the share of a block it takes
    int64_t tail = 0;
    bool maps[130] = {}; int fingers = 0; std::vector<std::pair<uint32_t, int>> canMod; mutable std::mutex modM;   // modM: canMod, nothing is called under it
    // audio thread
    AutoVal autos[kAutos]; int nAutos = 0; ModList<ModVal, kMods> mods;
    std::mutex blockM; bool pending = false; int64_t sentAt = 0; int32_t prioSet = -1; bool wasOffline = false; int64_t usual = 0; NoteEvent kept[kNotes]; int nKept = 0; bool took = false;   // kept: the notes of the blocks it was not asked for; usual: how long a block has taken of late
    // the parameters as the plug-in last told them
    mutable std::mutex valM; mutable std::vector<ParamInfo> par; mutable int parAt = -1; mutable std::map<uint32_t, double> vals; mutable int64_t valsAt = 0;
    std::mutex cbM; std::function<void(uint32_t, uint32_t)> sink; std::function<void(int, int)> onSize; std::shared_ptr<int> alive = std::make_shared<int>(0);

    ~Remote() override {   // its process may still speak: from here on nobody calls it, while everything the call needs is still there
        if (const auto l = ln(); l && l->proc) { std::lock_guard<std::mutex> g(l->proc->listM); const auto it = l->proc->list.find(l->id); if (it != l->proc->list.end() && it->second == this) it->second = nullptr; }
    }
    bool ask(uint32_t op, const Out& o, In& r, int secs = 10) const { const auto l = ln(); return l->proc->call(op, l->id, o, r, secs) && !r.bad; }
    bool dead() const override { return ln()->proc->dead.load(); }
    const PluginInfo& info() const override { return pinfo; }
    BusLayout buses() const override { return bl; }

    std::vector<ParamInfo> params() const override {
        const int at = editStats().restarts;   // it may have others after a restart
        std::lock_guard<std::mutex> g(valM);
        if (parAt == at) return par;
        In r; if (!ask(opParams, {}, r)) return par;
        par.assign(std::min<uint32_t>(r.v<uint32_t>(), 1u << 20), {});
        for (ParamInfo& p : par) { p.id = r.v<uint32_t>(); p.name = r.s(); p.units = r.s(); p.defaultValue = r.v<double>(); p.steps = r.v<int>(); p.automatable = r.v<bool>(); p.readOnly = r.v<bool>(); p.isBypass = r.v<bool>(); p.hidden = r.v<bool>(); if (r.bad) break; }
        parAt = at; return par;
    }
    double getParam(uint32_t pid) const override {   // all of them at once: a panel asks for hundreds
        std::lock_guard<std::mutex> g(valM);
        if ((int64_t)nowNs() - valsAt > 20000000) {
            In r;
            if (ask(opVals, {}, r)) { vals.clear(); for (uint32_t n = r.v<uint32_t>(); n-- && !r.bad;) { const uint32_t i = r.v<uint32_t>(); vals[i] = r.v<double>(); } }
            valsAt = (int64_t)nowNs();
        }
        const auto it = vals.find(pid); return it == vals.end() ? 0 : it->second;
    }
    void setParam(uint32_t pid, double v) override {
        const auto l = ln(); l->proc->send(opSet, l->id, Out().v(pid).v(v));
        std::lock_guard<std::mutex> g(valM); valsAt = 0;   // it may round it, or move others with it
    }
    void automate(uint32_t pid, double v) override {
        for (int i = 0; i < nAutos; i++) if (autos[i].id == pid) { autos[i].v = v; return; }
        if (nAutos < kAutos) autos[nAutos++] = {pid, v};
    }
    std::vector<std::pair<uint32_t, int>> modulatable() const override { std::lock_guard<std::mutex> g(modM); return canMod; }
    void modulate(const ModVal& x) override { if (ModVal* m = mods.find(x)) *m = x; else if ((m = mods.add())) *m = x; }
    std::string paramText(uint32_t pid, double v) const override { In r; return ask(opText, Out().v(pid).v(v), r) ? r.s() : ""; }

    // what a process says about a plug-in it has set up
    struct Setup { bool ok = false; std::string err; BusLayout bl; int64_t tail = 0; bool maps[130] = {}; int fingers = 0; std::vector<std::string> lines; std::vector<std::pair<uint32_t, int>> mods; };
    static Setup setUp(Line& l, double sr, int block, bool offline) {
        Setup s; In r;
        if (!l.proc->call(opPrepare, l.id, Out().v(sr).v(block).v(offline), r, 60) || r.bad) { s.err = l.proc->dead.load() ? l.proc->why : "it ended while it was being set up"; return s; }
        s.ok = r.v<bool>(); s.err = r.s(); s.bl = r.v<BusLayout>(); s.tail = r.v<int64_t>();
        for (bool& m : s.maps) m = r.v<bool>();
        s.fingers = r.v<int>();
        s.lines.assign(std::min<uint32_t>(r.v<uint32_t>(), 1000), ""); for (auto& x : s.lines) x = r.s();
        s.mods.assign(std::min<uint32_t>(r.v<uint32_t>(), 65536), {}); for (auto& x : s.mods) { x.first = r.v<uint32_t>(); x.second = r.v<int>(); }
        return s;
    }
    void take(Setup& s) { bl = s.bl; tail = s.tail; std::copy(s.maps, s.maps + 130, maps); fingers = s.fingers; d.setup = std::move(s.lines); std::lock_guard<std::mutex> g(modM); canMod = std::move(s.mods); }
    bool prepare(double r, int b, bool offline, std::string& err) override {
        prepared = false; sr = r; block = b; off = offline;
        Setup s = setUp(*ln(), r, b, offline); err = s.err; if (!s.ok) return false;
        take(s); lat = ln()->sh->latency.load(); prepared = true; return true;
    }
    static bool restoreState(Line& l, const std::vector<uint8_t>& state, std::string* err = nullptr) {
        In reply;
        if (!l.proc->call(opSetState, l.id, Out().d(state), reply, 60)) {
            if (err) {
                if (l.proc->dead.load()) *err = l.proc->why;
                else if (const char* why = l.proc->stopWhy.load()) *err = why;
                else *err = "plug-in did not answer while restoring settings";
            }
            return false;
        }
        if (reply.b.size() != 1 || reply.b.front() > 1) {
            if (err) *err = "plug-in host sent an invalid settings reply";
            return false;
        }
        if (reply.b.front() == 1) return true;
        if (err) *err = "plug-in refused its saved settings";
        return false;
    }

    bool home() const override { return came.load(); }
    // Its process ended. The replacement takes over after it accepts the saved settings. One whose helper computer is gone goes on
    // here at once: asking that one again could take seconds while the song plays
    bool revive(const std::vector<uint8_t>& state, std::string& err) override {
        if (!dead()) return true;
        const bool there = away();
        if (!there || !ln()->proc->lost) { if (again(state, err)) return true; if (!there) return false; }
        const int was = where; where = 0;
        if (again(state, err)) { came = true; return true; }
        where = was; return false;
    }
    bool again(const std::vector<uint8_t>& state, std::string& err) {
        std::unique_lock<std::mutex> away(gFarM, std::defer_lock); if (araRoom) away.lock();
        PluginInfo same = pinfo;   // (the reader of the old one may still be saying whose doing it was)
        std::shared_ptr<Line> l = lineOf(same, room(), err, nullptr, nullptr); if (!l) return false;
        if (ara && !ara->bindTo(*l, err)) return false;
        Setup s = setUp(*l, sr, block, off); err = s.err; if (!s.ok) return false;
        if (!state.empty() && !restoreState(*l, state, &err)) return false;
        if (ara) ara->giveTo(*l);
        if (l->proc->dead.load()) { err = l->proc->why; return false; }
        { std::lock_guard<std::mutex> g(l->proc->listM); l->proc->list[l->id] = this; }
        {
            std::lock_guard<std::mutex> b(blockM); std::lock_guard<std::mutex> g(lineM);
            const int before = lat;
            line.swap(l); take(s); lat = line->sh->latency.load(); if (lat != before) line->sh->latChanged = 1;   // (a new plan of the delays only when it is needed)
            gone = false; pending = false; nKept = 0; prioSet = -1; nAutos = 0; mods.n = mods.at = 0; prepared = true;
        }
        { std::lock_guard<std::mutex> g(valM); valsAt = 0; parAt = -1; }
        return true;   // (the old line ends here, off the audio thread)
    }
    static std::shared_ptr<Line> lineOf(PluginInfo& info, const std::string& maker, std::string& err, Remote* to, BusLayout* bl);
    bool process(const float* const* in, int inCh, float** out, int outCh, int frames, const NoteEvent* notes, int noteCount, const ProcessContext& c) override {
        took = false;
        if (!prepared.load(std::memory_order_acquire) || frames < 1 || frames > kFrames || !blockM.try_lock()) return false;
        std::lock_guard<std::mutex> one(blockM, std::adopt_lock);
        Proc* const proc = line->proc.get(); Shared* const sh = line->sh; auto dead = [proc] { return proc->dead.load(); };
        struct Say { std::atomic<bool>& g; bool ok = false; ~Say() { g.store(!ok, std::memory_order_relaxed); } } say{gone};
        if (dead()) return false;
        const uint32_t was = sh->req.load(std::memory_order_relaxed);
        if (pending && c.offline) for (int i = 0; i < 3000 && sh->ack.load(std::memory_order_acquire) != was && !dead(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));   // an export leaves nothing out
        if (pending) {   // the last block took too long
            if (sh->ack.load(std::memory_order_acquire) != was) { if ((int64_t)nowNs() - sentAt > (proc->away ? kLostNs : kHungNs)) proc->end("does not answer");
                for (int k = 0; k < noteCount && nKept < kNotes; k++) if (!notes[k].on || nKept < kNotes / 2) { kept[nKept] = notes[k]; kept[nKept++].offset = 0; }   // or a key would hang: the ends of notes always
                took = true;
                return false;
            }
            pending = false;
        }
        if (prioSet < 0 || c.offline != wasOffline) { wasOffline = c.offline; prioSet = sys::urgency(c.offline); sh->prio = prioSet; }
        inCh = std::min(inCh, kCh); const int oc = std::min(outCh, kCh);
        sh->frames = frames; sh->inCh = inCh; sh->outCh = oc; sh->ctx = c;
        if (nKept) std::memcpy(sh->notes, kept, sizeof(NoteEvent) * (size_t)nKept);
        const int more = std::min(std::max(noteCount, 0), kNotes - nKept); if (more > 0) std::memcpy(sh->notes + nKept, notes, sizeof(NoteEvent) * (size_t)more);
        sh->nNotes = nKept + more; nKept = 0;
        sh->nAutos = nAutos; if (nAutos) std::memcpy(sh->autos, autos, sizeof(AutoVal) * (size_t)nAutos);
        nAutos = 0;
        sh->nMods = mods.n; for (int i = 0; i < mods.n; i++) sh->mods[i] = mods.m[i];
        mods.n = mods.at = 0;
        for (int k = 0; k < inCh; k++) std::memcpy(sh->in[k], in[k], sizeof(float) * (size_t)frames);
        const uint32_t my = was + 1; sentAt = (int64_t)nowNs();
        sh->req.store(my); proc->door->bell.fetch_add(1); took = true;
        if (!proc->door->awake.load() && proc->door->asleep.load()) proc->doorMem.wake(proc->door->bell, 0, false);
        int64_t until = sentAt + (c.offline ? 30000000000ll : std::max<int64_t>(25000000, (int64_t)(4e9 * frames / c.sampleRate)));
        if (!c.offline) {   // while it plays: as long as the block has; one that came to a late block still gets what it usually needs
            const int64_t due = tlDue ? tlDue : gDueAhead.load(std::memory_order_relaxed);
            if (due) until = std::min(until, std::max(due, sentAt + std::max<int64_t>(1000000, usual * 3)));
        }
        const int64_t look = sentAt + (usual < kLookNs ? std::max<int64_t>(4000, usual * 3 / 2) : 4000);   // a short one is not worth a sleep
        for (;;) {
            const uint32_t a = sh->ack.load(std::memory_order_acquire); if (a == my) break;
            if (dead()) return false;
            const int64_t now = (int64_t)nowNs();
            if (now < look) { for (int i = 0; i < 8; i++) sys::pause(); continue; }
            if (now >= until) { pending = true; return false; }
            sh->asleep = 1;
            if (sh->ack.load() == a) line->mem.wait(sh->ack, a, until - now, 1);
            sh->asleep = 0;
        }
        usual += ((int64_t)nowNs() - sentAt - usual) / 8;
        if (!c.offline) {
            const double blockNs = 1e9 * frames / std::max(1.0, c.sampleRate);
            ranUs.fetch_add((int64_t)(blockNs / 1000), std::memory_order_relaxed); heavy.store((float)(usual / blockNs), std::memory_order_relaxed);
        }
        if (dead()) return false;
        for (int k = 0; k < outCh; k++) std::memcpy(out[k], sh->out[std::min(k, kCh - 1)], sizeof(float) * (size_t)frames);
        blocks.fetch_add(1, std::memory_order_relaxed); lastNs.store((int64_t)nowNs(), std::memory_order_relaxed); say.ok = true;
        return sh->ok != 0;
    }
    int latencySamples() const override { return lat.load(std::memory_order_relaxed); }
    bool tookNotes() const override { return took; }
    bool stuck() const override { return gone.load(std::memory_order_relaxed); }
    bool mapsController(int k) const override { return k >= 0 && k < 130 && maps[k]; }
    int perNote() const override { return fingers; }
    int64_t tailSamples() const override { return tail; }
    bool getState(std::vector<uint8_t>& o) const override { In r; if (!ask(opGetState, {}, r, 30) || !r.v<bool>()) return false; o = r.d(); return !r.bad; }
    bool setState(const std::vector<uint8_t>& s) override {
        { std::lock_guard<std::mutex> g(valM); valsAt = 0; }
        return restoreState(*ln(), s);
    }

    bool away() const { return ln()->proc->away; }
    bool showAway(std::string& err) {   // its window opens on the helper's screen
        In r; if (!ask(kShow, {}, r, 30)) { err = "the helper computer does not answer"; return false; }
        const bool ok = r.v<bool>(); err = r.s(); return ok;
    }
    bool hasEditor() override { In r; return ask(opHasEditor, {}, r) && r.v<bool>(); }
    bool openEditor(void* parent, int& w, int& h, std::function<void(int, int)> f, std::string& err) override {
        { std::lock_guard<std::mutex> g(cbM); onSize = std::move(f); }
        In r; if (!ask(opOpen, Out().v((uint64_t)parent), r, 30)) { err = "it ended while its window opened"; return false; }
        const bool ok = r.v<bool>(); w = r.v<int>(); h = r.v<int>(); err = r.s(); return ok;
    }
    void closeEditor() override { { std::lock_guard<std::mutex> g(cbM); onSize = nullptr; } In r; if (!dead()) ask(opClose, {}, r); }
    bool editorCanResize() override { In r; return ask(opCanResize, {}, r) && r.v<bool>(); }
    bool resizeEditor(int& w, int& h) override { return sized(opResize, Out().v(w).v(h), w, h); }
    bool scaleEditor(double s, int& w, int& h) override { return sized(opScale, Out().v(s).v(w).v(h), w, h); }
    bool sized(uint32_t op, const Out& o, int& w, int& h) { In r; if (!ask(op, o, r)) return false; const bool ok = r.v<bool>(); const int a = r.v<int>(), b = r.v<int>(); if (ok) { w = a; h = b; } return ok; }

    bool takeLatencyChanged() override { const auto l = ln(); if (!l->sh->latChanged.exchange(0)) return false; lat = l->sh->latency.load(); return true; }
    bool takeReloadAsked() override { return ln()->sh->reload.exchange(0) != 0; }
    int editsFromEditor() const override { return editStats().performs; }
    mutable EditStats last;
    EditStats editStats() const override { In r; if (ask(opStats, {}, r)) { const EditStats s = r.v<EditStats>(); std::lock_guard<std::mutex> g(valM); last = s; } std::lock_guard<std::mutex> g(valM); return last; }
    HostDiag diag() const override { return d; }
    std::vector<PresetInfo> presets() override {
        std::vector<PresetInfo> v; In r; if (!ask(opPresets, {}, r, 30)) return v;
        v.resize(std::min<uint32_t>(r.v<uint32_t>(), 100000)); for (PresetInfo& p : v) { p.name = r.s(); p.source = r.s(); p.index = r.v<int>(); if (r.bad) break; }
        return v;
    }
    bool loadPreset(const PresetInfo& p, std::string& err) override {
        { std::lock_guard<std::mutex> g(valM); valsAt = 0; }
        In r; if (!ask(opLoadPreset, Out().s(p.name).s(p.source).v(p.index), r, 60)) { err = "it ended while it loaded the preset"; return false; }
        const bool ok = r.v<bool>(); err = r.s(); return ok;
    }
    void setEventSink(std::function<void(uint32_t, uint32_t)> f) override { std::lock_guard<std::mutex> g(cbM); sink = std::move(f); }
    std::set<uint32_t> takeTouchedParams() override {
        std::set<uint32_t> t; In r; if (ask(opTouched, {}, r)) for (uint32_t n = r.v<uint32_t>(); n-- && !r.bad;) t.insert(r.v<uint32_t>());
        if (!t.empty()) { std::lock_guard<std::mutex> g(valM); valsAt = 0; }
        return t;
    }
    RunState runState() const override {
        RunState s; s.active = s.processing = prepared.load() && !dead(); s.blocks = blocks.load(); s.lastProcessNs = lastNs.load();
        s.mine = blamed.load(); if (dead()) s.why = ln()->proc->why; else if (!s.active) s.why = "being set up";
        return s;
    }
    void event(uint32_t kind, uint32_t arg) { std::lock_guard<std::mutex> g(cbM); if (sink) sink(kind, arg); }
};

void Proc::read() {
    for (;;) {
        Head h{}; In in;
        if (!readMsg(line, h, in, nullptr)) break;
        if (h.op == opReply) { { std::lock_guard<std::mutex> g(replyM); reply = std::move(in); replied = true; } replyCv.notify_all(); continue; }
        if (h.op == opAraRead) { ara.read(in); continue; }
        if (h.op == opAraDrop) { ara.drop(in); continue; }
        if (h.op == opAraEvent) { araSay(in.s()); continue; }
        if (h.op >= opWinSized) { winSaid(h.op, std::move(in)); continue; }
        std::lock_guard<std::mutex> g(listM);
        const auto it = list.find(h.id); if (it == list.end() || !it->second) continue;
        Remote* r = it->second;
        if (h.op == opEvent) { const uint32_t k = in.v<uint32_t>(), a = in.v<uint32_t>(); r->event(k, a); }
        else if (h.op == opAraProgress) { const float v = in.v<float>(); std::lock_guard<std::mutex> c(r->cbM); if (r->ara) r->ara->analysed(v); }
        else if (h.op == opSize) {
            const int w = in.v<int>(), hh = in.v<int>();
            plugUiPost([r, w, hh, a = std::weak_ptr<int>(r->alive)] { if (a.expired()) return; std::function<void(int, int)> f; { std::lock_guard<std::mutex> c(r->cbM); f = r->onSize; } if (f) f(w, hh); });
        }
    }
    kid.ended();
    { bool no = false; stopping.compare_exchange_strong(no, true); }
    why = kid.why(); if (const char* w = stopWhy.load()) why = w;
    lost = away && (why == "ended by itself" || why == "does not answer");   // the network, not a plug-in: none is counted as one that crashes
    if (lost) why = "lost the helper computer";
    dead = true;
    { std::lock_guard<std::mutex> g(replyM); } replyCv.notify_all();
    std::lock_guard<std::mutex> g(listM);
    for (auto& w : waits) { w.second.first->ack.fetch_xor(0x80000000u); w.second.second.wake(w.second.first->ack, 1); }   // whoever waits for a block goes on at once
    // whose doing it was: the ones a thread was in. Nobody (a thread of a plug-in's own): any of them could be. Then each comes back
    // in a room of its own and none is counted: if it happens again it is known who it was
    auto in = [&](uint32_t id) { const auto w = waits.find(id); return w != waits.end() && (w->second.first->plays.load() || w->second.first->asked.load()); };
    bool some = false; for (auto& w : waits) some |= in(w.first);
    std::set<std::string> files; for (auto& kv : list) if (kv.second) files.insert(fileOf(kv.second->pinfo));
    const bool sure = some || files.size() < 2;
    auto mine = [&](uint32_t id) { return !lost && sure && (!some || in(id)); };
    { std::lock_guard<std::mutex> r(gRoomM); for (auto& kv : list) if (!lost && kv.second && (!sure || mine(kv.first))) gSplit.insert(fileOf(kv.second->pinfo)); }
    for (auto& kv : list) if (kv.second) { kv.second->blamed = mine(kv.first); kv.second->event(evCrashed, mine(kv.first)); }
}
Proc::~Proc() {
    { std::lock_guard<std::mutex> g(sendM); line.cut(); }   // it leaves when its line is cut; one that hangs is ended
    if (kid.lives()) {
        for (int i = 0; i < 100 && !dead.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (!dead.load()) end("closed");
    }
    if (reader.joinable()) { if (reader.get_id() == std::this_thread::get_id()) reader.detach(); else reader.join(); }
    line.end(); doorMem.end(sizeof(Door)); if (ara.open) for (auto& m : ara.mem) m.end(sizeof(Piece));
}

std::shared_ptr<Proc> procOf(const std::string& maker, std::string& err) {
    std::lock_guard<std::mutex> g(gProcM);
    if (auto it = gProcs.find(maker); it != gProcs.end()) if (auto p = it->second.lock(); p && !p->dead.load() && !p->stopping.load()) return p;
    auto p = std::make_shared<Proc>(); p->maker = maker;
    if (!p->doorMem.make(sizeof(Door))) { err = "no shared memory"; return nullptr; }
    p->door = (Door*)p->doorMem.p;
    if (!p->kid.start(p->line, maker)) { err = "could not start its process"; return nullptr; }
    Proc* raw = p.get(); p->reader = std::thread([raw] { raw->read(); });
    const sys::Gift pass = p->kid.give(p->doorMem); Out o;
#ifdef _WIN32
    o.v(pass.h[0]).v(pass.h[1]).v(pass.h[2]);
#endif
    p->send(opDoor, 0, o, &pass); p->doorMem.shared();
    if (maker.compare(0, 7, "helper ") == 0) {
        p->away = true;
        std::lock_guard<std::mutex> r(gRoomM);
        p->send(100 /* kOpHelper */, 0, Out().s(gHelp.host).v(gHelp.port).s(gHelp.key));
    }
    gProcs[maker] = p;
    return p;
}

// ================================================================ the plug-ins' side
struct Hosted {
    std::shared_ptr<PluginInstance> p; Shared* sh = nullptr; sys::Mem mem; uint32_t id = 0; std::string key;   // key: its open window's
    std::shared_ptr<AraLink> link; float analysed = -1;
    std::atomic<uint32_t> taken{0}; int place = -1;   // taken: the block a thread has begun
    void block(uint32_t r) {
        for (int i = 0; i < sh->nAutos; i++) p->automate(sh->autos[i].id, sh->autos[i].v);
        for (int i = 0, n = std::clamp(sh->nMods, 0, kMods); i < n; i++) p->modulate(sh->mods[i]);
        const float* in[kCh]; float* out[kCh];
        for (int k = 0; k < kCh; k++) { in[k] = sh->in[std::min(k, std::max(0, sh->inCh - 1))]; out[k] = sh->out[k]; }
        sh->plays.store(1);
        if (link && !link->enter()) { for (int k = 0; k < kCh; k++) std::memset(out[k], 0, sizeof(float) * (size_t)sh->frames); sh->ok = 1; }   // its clips change at this moment
        else { sh->ok = p->process(in, sh->inCh, out, sh->outCh, sh->frames, sh->notes, sh->nNotes, sh->ctx) ? 1 : 0; if (link) link->leave(); }
        sh->plays.store(0, std::memory_order_release);
        sh->ack.store(r); if (sh->asleep.load()) mem.wake(sh->ack, 1);
    }
    void news() { if (!p) return; if (p->takeLatencyChanged()) { sh->latency = p->latencySamples(); sh->latChanged = 1; } if (p->takeReloadAsked()) sh->reload = 1; }
    ~Hosted() { if (!key.empty()) plugUiClose(key); link.reset(); p.reset(); mem.end(sizeof(Shared)); }
};
// the threads that play a process's plug-ins: whichever is free takes the next block, of whatever plug-in
struct Players {
    struct Place { std::atomic<Hosted*> h{nullptr}; std::atomic<int> in{0}; } at[512];
    std::atomic<int> top{0}; int threads = 0; sys::Mem mem; Door* door = nullptr;
    static bool waits(Hosted* h) { return h->sh->req.load() != h->taken.load(); }
    bool any() { for (int i = 0, n = top.load(); i < n; i++) { ++at[i].in; Hosted* h = at[i].h.load(); const bool w = h && waits(h); --at[i].in; if (w) return true; } return false; }
#ifdef __APPLE__
    using InGroup = sys::InGroup;
#else
    struct InGroup { void follow(bool) {} };
#endif
    bool play(int32_t& prio, InGroup& group) {
        for (int i = 0, n = top.load(); i < n; i++) {
            Place& a = at[i]; ++a.in; Hosted* h = a.h.load(); uint32_t was = h ? h->taken.load() : 0; const uint32_t r = h ? h->sh->req.load() : 0;
            const bool mine = h && r != was && h->taken.compare_exchange_strong(was, r);
            if (mine) {
                --door->awake; if (door->asleep.load() && any()) mem.wake(door->bell, 0, false);   // there is work for another one
                if (const int32_t want = h->sh->prio.load(); want != prio) { prio = want; if (want <= 0) group.follow(false); sys::beUrgent(want, h->sh->frames / std::max(1.0, h->sh->ctx.sampleRate)); }
                group.follow(prio > 0);
                h->block(r); ++door->awake;
            }
            --a.in; if (mine) return true;
        }
        return false;
    }
    void run() {
        InGroup group; int32_t prio = 0; int paid = 0, turn = 0;   // paid: how often looking out has found something of late
        ++door->awake;
        for (;;) {
            while (play(prio, group)) {}
#ifdef __APPLE__
            door->joined.store(sys::group().joined.load(), std::memory_order_relaxed);
#endif
            if (paid > 0 || ++turn % 256 == 0) {
                const int64_t end = (int64_t)nowNs() + kLookNs; bool got = false;
                while (!got && (int64_t)nowNs() < end) { for (int i = 0; i < 8; i++) sys::pause(); got = play(prio, group); }
                paid = std::clamp(paid + (got ? 2 : -1), 0, 8);
                if (got) continue;
            }
            const uint32_t b = door->bell.load(); ++door->asleep; --door->awake;
            if (!any()) mem.wait(door->bell, b, 0, 0);
            ++door->awake; --door->asleep;
        }
    }
    void add(Hosted* h) {   // main thread
        h->taken = h->sh->req.load();
        if (h->place < 0) for (int i = 0; i < 512 && h->place < 0; i++) if (!at[i].h.load() && !at[i].in.load()) h->place = i;
        if (h->place < 0) return;
        at[h->place].h = h; if (top.load() <= h->place) top = h->place + 1;
        int have = 0; for (int i = 0; i < top.load(); i++) have += at[i].h.load() != nullptr;
        for (const int most = std::max(2, (int)std::thread::hardware_concurrency()); threads < std::min(have, most); threads++) std::thread([this] { run(); }).detach();
    }
    void remove(Hosted* h) {   // when it returns no thread is in the plug-in
        if (h->place < 0) return;
        Place& a = at[h->place]; a.h = nullptr; while (a.in.load()) std::this_thread::sleep_for(std::chrono::microseconds(200));
        h->place = -1; h->sh->ack.store(h->sh->req.load()); if (h->sh->asleep.load()) h->mem.wake(h->sh->ack, 1);
    }
};
#include "apart_helper.inc"
struct Child {
    Players players; std::unique_ptr<Bridge> bridge;
    sys::Line line; std::mutex sendM;
    std::map<uint32_t, std::unique_ptr<Hosted>> list; std::mutex listM; std::condition_variable listCv;   // listM: news() on its own thread
#ifdef __linux__
    int wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC); std::mutex qM; std::deque<std::function<void()>> q;
    void post(std::function<void()> f) { { std::lock_guard<std::mutex> g(qM); q.push_back(std::move(f)); } const uint64_t one = 1; const ssize_t n = write(wake, &one, sizeof one); (void)n; }
#endif
    void say(uint32_t op, uint32_t id, const Out& o) { std::lock_guard<std::mutex> g(sendM); if (!sendMsg(line, {(uint32_t)o.b.size(), op, id}, o.b, nullptr)) sys::leave(0); }
    void one(const Head& h, In& in, sys::Gift gift);
    bool ara(const Head& h, In& in, sys::Gift gift);   // apart_ara.inc
    void araNews();                                    // main thread, a few times a second
    int run();
};
Out layout(PluginInstance& p, bool ok, const std::string& err) {
    Out o; o.v(ok).s(err).v(p.buses()).v(p.tailSamples()); for (int i = 0; i < 130; i++) o.v(p.mapsController(i));
    o.v(p.perNote());
    const HostDiag d = p.diag(); o.v((uint32_t)d.setup.size()); for (auto& l : d.setup) o.s(l);
    const auto m = p.modulatable(); o.v((uint32_t)std::min<size_t>(m.size(), 65536)); for (size_t i = 0; i < m.size() && i < 65536; i++) o.v(m[i].first).v(m[i].second);
    return o;
}
void Child::one(const Head& h, In& in, sys::Gift gift) {
    if (bridge) return bridge->fromApp(h, in, gift);
    if (h.op == kOpHelper) {
        const std::string host = in.s(); const int port = in.v<int>(); const std::string key = in.s();
        bridge = std::make_unique<Bridge>(); bridge->app = &line; bridge->appM = &sendM; bridge->door = players.door; bridge->doorMem = &players.mem;
        bridge->open(host, port, key);   // a helper that can't be reached is told when the plug-in is made
        return;
    }
    if (h.op == opCreate) {
        const PluginInfo info = getInfo(in); std::string err;
#ifdef _WIN32
        for (uint64_t& x : gift.h) x = in.v<uint64_t>();
#endif
        auto H = std::make_unique<Hosted>(); H->id = h.id; if (H->mem.take(gift, sizeof(Shared))) H->sh = (Shared*)H->mem.p;
        if (H->sh) H->p = formatOf(info.path)->create(info, err); else err = "no shared memory";
        const bool ok = H->p != nullptr; Out o; o.v(ok).s(err);
        if (ok) {
            put(o, H->p->info()); o.v(H->p->buses());
            const uint32_t id = h.id; H->sh->latency = H->p->latencySamples();
            H->p->setEventSink([this, id](uint32_t k, uint32_t a) { say(opEvent, id, Out().v(k).v(a)); });
            { std::lock_guard<std::mutex> g(listM); list[id] = std::move(H); }
            listCv.notify_all();
        }
        return say(opReply, h.id, o);
    }
    if (h.op == opDoor) {
#ifdef _WIN32
        for (uint64_t& x : gift.h) x = in.v<uint64_t>();
#endif
        if (!players.mem.take(gift, sizeof(Door))) sys::leave(1);
        players.door = (Door*)players.mem.p; return;
    }
    if (h.op == opWinApp) { const bool shown = in.v<bool>(), behind = in.v<bool>(); plugUiBehind(behind); plugUiApp(shown); return; }
    if (h.op >= opAraWindow && h.op <= opAraStatus && ara(h, in, gift)) return;
    const auto it = list.find(h.id); Hosted* H = it == list.end() ? nullptr : it->second.get();
    if (!H) { if (h.op != opSet && h.op != opWinFrame && h.op != opWinClose) say(opReply, h.id, {}); return; }
    PluginInstance& p = *H->p; Out o; std::string err;
    struct Inside { Shared* s; Inside(Shared* x) : s(x) { if (s) s->asked = 1; } ~Inside() { if (s) s->asked = 0; } } inside(h.op == opDestroy ? nullptr : H->sh);
    switch (h.op) {
        case opDestroy: { std::unique_ptr<Hosted> gone; { std::lock_guard<std::mutex> g(listM); gone = std::move(it->second); list.erase(it); } players.remove(gone.get()); break; }
        case opPrepare: {
            const double sr = in.v<double>(); const int block = in.v<int>(); const bool off = in.v<bool>();
            players.remove(H); const bool ok = p.prepare(sr, std::min(block, kFrames), off, err);
            H->sh->latency = p.latencySamples(); H->sh->prio = 0;
            if (ok) players.add(H);
            o = layout(p, ok, err); break;
        }
        case opParams: { const auto v = p.params(); o.v((uint32_t)v.size()); for (auto& i : v) o.v(i.id).s(i.name).s(i.units).v(i.defaultValue).v(i.steps).v(i.automatable).v(i.readOnly).v(i.isBypass).v(i.hidden); break; }
        case opVals: { const auto v = p.params(); o.v((uint32_t)v.size()); for (auto& i : v) o.v(i.id).v(p.getParam(i.id)); break; }
        case opSet: { const uint32_t i = in.v<uint32_t>(); const double v = in.v<double>(); p.setParam(i, v); return; }
        case opText: { const uint32_t i = in.v<uint32_t>(); const double v = in.v<double>(); o.s(p.paramText(i, v)); break; }
        case opGetState: { std::vector<uint8_t> b; const bool ok = p.getState(b); o.v(ok).d(b); break; }
        case opSetState: { const auto state = in.d(); o.v(uint8_t(!in.bad && p.setState(state))); break; }
        case opHasEditor: o.v(p.hasEditor()); break;
        case opOpen: {
            void* w = (void*)in.v<uint64_t>(); int x = 0, y = 0; const uint32_t id = h.id;
            const bool ok = p.openEditor(w, x, y, [this, id](int a, int b) { say(opSize, id, Out().v(a).v(b)); }, err);
            o.v(ok).v(x).v(y).s(err); break;
        }
        case opClose: p.closeEditor(); break;
        case opCanResize: o.v(p.editorCanResize()); break;
        case opResize: { int w = in.v<int>(), y = in.v<int>(); const bool ok = p.resizeEditor(w, y); o.v(ok).v(w).v(y); break; }
        case opScale: { const double s = in.v<double>(); int w = in.v<int>(), y = in.v<int>(); const bool ok = p.scaleEditor(s, w, y); o.v(ok).v(w).v(y); break; }
        case opPresets: { const auto v = p.presets(); o.v((uint32_t)v.size()); for (auto& i : v) o.s(i.name).s(i.source).v(i.index); break; }
        case opLoadPreset: { PresetInfo i; i.name = in.s(); i.source = in.s(); i.index = in.v<int>(); const bool ok = p.loadPreset(i, err); o.v(ok).s(err); break; }
        case opStats: o.v(p.editStats()); break;
        case opTouched: { const auto t = p.takeTouchedParams(); o.v((uint32_t)t.size()); for (uint32_t i : t) o.v(i); break; }
        case opWinOpen: {
            const std::string key = in.s(), title = in.s(); int w = 0, y = 0;
            const bool ok = plugUiOpen(key, title, H->p, [this, H, key] { H->key.clear(); say(opWinShut, 0, Out().s(key)); }, w, y, err, true);
            if (ok) H->key = key;
            o.v(ok).v(w).v(y).s(err).v(ok && plugUiCanResize(key)).v(ok && plugUiHasRoom(key)); break;
        }
        case opWinClose: if (!H->key.empty()) plugUiClose(std::exchange(H->key, "")); return;
        case opWinFrame: { PlugFrame f; f.x = in.v<double>(); f.y = in.v<double>(); f.w = in.v<double>(); f.h = in.v<double>(); f.show = in.v<bool>(); f.cuts = in.s(); int w, y; plugUiFrame(H->key, f, w, y, err); return; }
        case opWinSize: { int w = in.v<int>(), y = in.v<int>(); const bool ok = plugUiResize(H->key, w, y, err); o.v(ok).v(w).v(y).s(err).v(plugUiZoomOf(H->key)); break; }
        case opWinZoom: { int w = 0, y = 0; const bool ok = plugUiZoom(H->key, in.v<double>(), w, y, err); o.v(ok).v(w).v(y).s(err).v(plugUiZoomOf(H->key)); break; }
        default: break;
    }
    say(opReply, h.id, o);
}
int Child::run() {
#ifdef __linux__
    for (;;) {
        pollfd f[2] = {{line.fd, POLLIN, 0}, {wake, POLLIN, 0}};
        if (poll(f, 2, list.empty() ? -1 : 200) < 0 && errno != EINTR) return 0;
        if (f[1].revents) { uint64_t x; const ssize_t n = ::read(wake, &x, sizeof x); (void)n; }
        std::deque<std::function<void()>> now; { std::lock_guard<std::mutex> g(qM); now.swap(q); }
        for (auto& c : now) c();
        if (f[0].revents) { Head h{}; In in; sys::Gift g; if (!readMsg(line, h, in, &g)) return 0; one(h, in, g); }
        for (auto& kv : list) kv.second->news();
        araNews();
    }
#else   // the main thread runs the window loop (plugUiMain); this one reads what the app asks and hands it over
    std::thread([this] {
        for (std::unique_lock<std::mutex> l(listM);;) {
            if (list.empty()) listCv.wait(l);
            for (auto& kv : list) kv.second->news();
            l.unlock(); if (araAny()) plugUiSync([this] { araNews(); }); std::this_thread::sleep_for(std::chrono::milliseconds(200)); l.lock();
        }
    }).detach();
    for (;;) {
        Head h{}; In in; sys::Gift g;
        if (!readMsg(line, h, in, &g)) sys::leave(0);
        if (h.op == opWinSnap) {   // not on the main thread: the Mac's window server answers there
            const std::string key = in.s(), file = in.s(); std::string err;
            const bool ok = plugSnapOpen(key, file, err, [](const std::function<void()>& f) { plugUiSync(f); });
            say(opReply, h.id, Out().v(ok).s(err)); continue;
        }
        plugUiSync([&] { one(h, in, g); });
    }
#endif
}
Child* gChild = nullptr;
// a plug-in made in its maker's process; `to`: whom its events go to from the start
std::shared_ptr<Line> Remote::lineOf(PluginInfo& info, const std::string& maker, std::string& err, Remote* to, BusLayout* bl) {
    auto proc = procOf(maker, err); if (!proc) return nullptr;
    sys::Mem mem;
    if (!mem.make(sizeof(Shared))) { mem.end(sizeof(Shared)); err = "no shared memory"; return nullptr; }
    static std::atomic<uint32_t> next{0};
    auto l = std::make_shared<Line>(); l->proc = proc; l->id = ++next; l->sh = (Shared*)mem.p; l->mem = mem;
    { std::lock_guard<std::mutex> g(proc->listM); proc->list[l->id] = to; proc->waits[l->id] = {l->sh, mem}; }
    Out o; put(o, info); In in;
    const sys::Gift g = proc->kid.give(mem);
#ifdef _WIN32
    o.v(g.h[0]).v(g.h[1]).v(g.h[2]);
#endif
    const bool said = proc->call(opCreate, l->id, o, in, 120, &g); l->mem.shared();
    if (!said) { err = proc->dead.load() ? proc->why + " while it was loading" : "it ended while it was loading"; return nullptr; }
    const bool ok = in.v<bool>(); err = in.s(); if (!ok) return nullptr;
    info = getInfo(in); const BusLayout b = in.v<BusLayout>(); if (bl) *bl = b;
    return l;
}
#include "apart_ara.inc"
}  // namespace
#include "apart_ara_song.inc"

bool apartOn() {
    int o = gOn.load();
    if (o < 0) { const char* e = getenv("AL_PLUG_APART"); gOn = o = e && *e && *e != '0'; }
    return o > 0;
}
void apartSet(bool on) { gOn = on ? 1 : 0; }
void apartRooms(std::set<std::string> alone, std::set<std::string> proven) { std::lock_guard<std::mutex> g(gRoomM); gAlone = std::move(alone); gProven = std::move(proven); gMixed = true; }
bool apartHelped(const PluginInfo& info) { return helped(fileOf(info)); }
std::atomic<int64_t> gNoHelper{0};   // when the helper did not answer: the song's other plug-ins do not each wait for it again (the main thread waits)
constexpr int64_t kNoHelperNs = 60000000000ll;
void helperUse(const HelperUse& u) {
    std::lock_guard<std::mutex> g(gRoomM);
    const std::string key = net::tidyKey(u.key);
    if (u.host != gHelp.host || key != gHelp.key || u.port != gHelp.port || u.again != gHelp.again) gNoHelper = 0;
    gHelp = u; gHelp.key = key;
}
int apartAgain() { std::lock_guard<std::mutex> g(gRoomM); return gHelp.again; }
std::string helperAbout(const std::string& host, const std::string& key, int port, bool& same, std::string& err) {
    NetLine wire; same = false;
    if (!greet(wire, host, port, net::tidyKey(key), kAskAbout, err)) { net::close(wire.s); return ""; }
    Head h{}; In in; const bool got = wire.read(h, in);
    net::close(wire.s);
    const std::string tongue = in.s(), about = in.s();
    if (!got || in.bad || about.empty()) { err = "the helper computer says nothing about itself"; return ""; }
    same = tongue == helperTongue(); return about;
}
void helperHold(bool on) { gHold = on; }
std::vector<std::string> helperFind(int port) { return net::findHelpers(port, 400); }
std::string helperNewKey() { return net::newKey(); }
void helperStop() {
    Server& S = server();
    {
        std::lock_guard<std::mutex> g(S.m); if (!S.on) return; S.on = false;
        net::shut(S.tcp); net::shut(S.udp); for (net::Sock s : S.open) net::shut(s);
    }
#ifdef _WIN32
    net::close(S.tcp); net::close(S.udp);   // Windows: only closing ends a waiting accept
#endif
    if (S.accepts.joinable()) S.accepts.join();
    if (S.answers.joinable()) S.answers.join();
#ifndef _WIN32
    net::close(S.tcp); net::close(S.udp);
#endif
    std::unique_lock<std::mutex> g(S.m); S.cv.wait(g, [&] { return S.live == 0; });
}
bool helperServe(int port, const std::string& key, std::map<std::string, std::string> here, std::string& err, std::string about) {
    Server& S = server();
    { std::lock_guard<std::mutex> g(S.m); S.here = std::move(here); S.about = std::move(about); if (S.on && S.key == net::tidyKey(key)) return true; }
    helperStop();
    const net::Sock tcp = net::openAt(port, false), udp = net::openAt(port, true);
    if (tcp == net::kNone || udp == net::kNone) { net::close(tcp); net::close(udp); err = "port " + std::to_string(port) + " is in use"; return false; }
    std::lock_guard<std::mutex> g(S.m);
    S.tcp = tcp; S.udp = udp; S.key = net::tidyKey(key); S.on = true;
    S.accepts = std::thread([tcp] {
        Server& S = server();
        for (;;) {
            sockaddr_in from{}; socklen_t len = sizeof from;
            const net::Sock s = accept(tcp, (sockaddr*)&from, &len);
            std::lock_guard<std::mutex> g(S.m);
            if (!S.on) { net::close(s); return; }
            if (s == net::kNone) continue;
            if (!net::homeAddress(ntohl(from.sin_addr.s_addr)) || S.live >= 64) { net::close(s); continue; }
            net::ready(s); S.open.insert(s); ++S.live;
            std::thread([s] {
                serveOne(s);
                Server& S = server(); std::lock_guard<std::mutex> g(S.m); S.open.erase(s); net::close(s); --S.live; S.cv.notify_all();
            }).detach();
        }
    });
    S.answers = std::thread([udp] {
        Server& S = server(); const std::string me = "fortuan-helper!" + net::thisName();
        for (;;) {
            char b[64]; sockaddr_in from{}; socklen_t len = sizeof from;
            const auto k = recvfrom(udp, b, sizeof b, 0, (sockaddr*)&from, &len);
            { std::lock_guard<std::mutex> g(S.m); if (!S.on) return; }
            if (k == 15 && !std::strncmp(b, "fortuan-helper?", 15) && net::homeAddress(ntohl(from.sin_addr.s_addr))) sendto(udp, me.data(), (int)me.size(), 0, (sockaddr*)&from, len);
        }
    });
    return true;
}
void apartByMaker() { std::lock_guard<std::mutex> g(gRoomM); gAlone.clear(); gProven.clear(); gSplit.clear(); gMixed = false; }
int64_t& apartDue() { return tlDue; }
void apartDueAhead(int64_t ns) { gDueAhead.store(ns, std::memory_order_relaxed); }
int apartGroup(uint32_t device) {
#ifdef __APPLE__
    static std::mutex m; static os_workgroup_t wg = nullptr; static uint32_t of = 0, no = 0;
    static const bool off = [] { const char* e = getenv("AL_NO_WORKGROUP"); return e && *e == '1'; }();
    if (off || !device) return 0;
    std::vector<std::shared_ptr<Proc>> all; { std::lock_guard<std::mutex> g(gProcM); for (auto& kv : gProcs) if (auto p = kv.second.lock(); p && !p->dead.load()) all.push_back(std::move(p)); }
    if (all.empty()) return 0;
    int in = 0; std::lock_guard<std::mutex> one(m);
    if (__builtin_available(macOS 11.0, *)) {
        if (of != device || (wg && os_workgroup_testcancel(wg))) {
            if (wg) os_release(wg);
            wg = (os_workgroup_t)deviceWorkgroup(device); of = device; ++no;
        }
        if (wg) for (auto& p : all) { p->kid.tellGroup(wg, no); in += (int)p->door->joined.load(); }
    }
    return in;
#else
    (void)device; return 0;
#endif
}
std::string apartRan() {
    std::vector<std::shared_ptr<Proc>> all; { std::lock_guard<std::mutex> g(gProcM); for (auto& kv : gProcs) if (auto p = kv.second.lock()) all.push_back(std::move(p)); }
    struct R { double s = 0, load = 0; }; std::map<std::string, R> by;
    for (auto& p : all) {
        std::lock_guard<std::mutex> l(p->listM);
        for (auto& kv : p->list) if (kv.second) if (const int64_t us = kv.second->ranUs.exchange(0); us > 0) {
            R& r = by[fileOf(kv.second->pinfo)]; r.s = std::max(r.s, us / 1e6); r.load = std::max(r.load, (double)kv.second->heavy.load());
        }
    }
    std::string s; for (auto& kv : by) s += (s.empty() ? "[" : ",") + std::string("{\"file\":") + jstr(kv.first) + ",\"s\":" + std::to_string(kv.second.s) + ",\"load\":" + std::to_string(kv.second.load) + "}";
    return s.empty() ? s : s + "]";
}

std::unique_ptr<PluginInstance> apartCreate(const PluginInfo& info, const std::string& maker, std::string& err, bool ara, int where) {
    auto r = std::make_unique<Remote>(); r->maker = maker; r->where = where; r->pinfo = info; r->araRoom = ara;
    if (const int64_t no = gNoHelper; where == 1 && no && (int64_t)nowNs() - no < kNoHelperNs) { err = "the helper computer does not answer"; return nullptr; }
    r->line = Remote::lineOf(r->pinfo, r->room(), err, r.get(), &r->bl);
    if (!r->line) { if (where == 1 && err.find("helper computer does not answer") != std::string::npos) gNoHelper = (int64_t)nowNs(); return nullptr; }
    r->lat = r->line->sh->latency.load();
    return r;
}

bool apartChild(int argc, char** argv, int& code) {
    if (argc < 2 || std::strcmp(argv[1], "--al-plug-host")) return false;
    static Child c;   // never taken apart: many plug-ins crash while they are unloaded
    plugHelpersOn();
    code = 1;
    if (!sys::childLine(argc, argv, c.line)) return true;
    gChild = &c;
    sys::watchApp(c.line);
#ifdef __APPLE__
    sys::groupListen();
#endif
#ifdef __linux__
    setPluginMainPost([](std::function<void()> f) { c.post(std::move(f)); });
    plugUiAttach();   // (X11's error messages do not end this process)
    std::thread([] { for (;;) { pollfd f{c.line.fd, POLLRDHUP, 0}; if (poll(&f, 1, -1) > 0 && (f.revents & (POLLRDHUP | POLLHUP | POLLERR | POLLNVAL))) { std::this_thread::sleep_for(std::chrono::milliseconds(300)); _exit(0); } } }).detach();   // the app is gone, whatever a plug-in is doing
    code = c.run();
#else
    setPluginMainPost([](std::function<void()> f) { plugUiPost(std::move(f)); });
    plugUiSizeSink([](const std::string& k, int w, int h) { c.say(opWinSized, 0, Out().s(k).v(w).v(h)); });
    plugUiGuest([](const PlugKey& k) { c.say(opWinKey, 0, Out().v(k.vk).v(k.mods).v(k.rep).s(k.chars)); });
    code = plugUiMain([] { return c.run(); });
#endif
    sys::leave(code);
    return true;
}
bool apartSaysHand(const std::string& key) { if (gChild) gChild->say(opWinHand, 0, Out().s(key)); return gChild; }
bool apartSaysDrag(const std::string& key, double dx, double dy, bool end) { if (gChild) gChild->say(opWinDrag, 0, Out().s(key).v(dx).v(dy).v(end)); return gChild; }

std::vector<unsigned long> apartPids() {
    std::lock_guard<std::mutex> g(gProcM); std::vector<unsigned long> v;
    for (auto& kv : gProcs) if (auto p = kv.second.lock(); p && !p->dead.load()) v.push_back((unsigned long)p->kid.pid);
    return v;
}

std::string apartJson() {
    std::lock_guard<std::mutex> g(gProcM); std::string s = "["; bool first = true;
    for (auto& kv : gProcs) if (auto p = kv.second.lock(); p && !p->dead.load()) {
        std::lock_guard<std::mutex> l(p->listM);
        s += std::string(first ? "" : ",") + "{\"room\":" + jstr(kv.first) + ",\"pid\":" + std::to_string(p->kid.pid) + ",\"plugins\":" + std::to_string(p->list.size()) + "}"; first = false;
    }
    return s + "]";
}

// ================================================================ the windows, seen from the app (main thread)
namespace {
// one whose window is in its own process; the others are plug_ui.h's
struct Far { std::shared_ptr<PluginInstance> p; Remote* r; std::function<void()> onClosed; int w = 0, h = 0; bool resize = false, room = false; double zoom = 1; };
std::map<std::string, Far> gFar;
bool gFarShown = true, gFarBehind = false, gFarSheet = false;
std::function<void(const std::string&, int, int)> gFarSize;
Far* far_(const std::string& key) { const auto it = gFar.find(key); return it == gFar.end() ? nullptr : &it->second; }
void tellState(Proc& p) { p.send(opWinApp, 0, Out().v(gFarShown && !gFarSheet).v(gFarBehind)); }
int tellAll() {
    std::set<std::shared_ptr<Proc>> to; for (auto& kv : gFar) to.insert(kv.second.r->ln()->proc);
    for (auto& p : to) tellState(*p);
    return (int)gFar.size();
}
void winSaid(uint32_t op, In in) {   // the reader's thread
    const std::string key = op == opWinKey ? "" : in.s();
    if (op == opWinSized) { const int w = in.v<int>(), h = in.v<int>(); plugUiPost([=] { if (Far* f = far_(key)) { f->w = w; f->h = h; if (gFarSize) gFarSize(key, w, h); } }); }
    else if (op == opWinHand) plugUiPost([=] { if (far_(key)) plugUiHand(key); });
    else if (op == opWinDrag) { const double x = in.v<double>(), y = in.v<double>(); const bool end = in.v<bool>(); plugUiPost([=] { if (far_(key)) plugUiDrag(key, x, y, end); }); }
    else if (op == opWinShut) plugUiPost([=] { const auto it = gFar.find(key); if (it == gFar.end()) return; const auto f = std::move(it->second.onClosed); gFar.erase(it); if (f) f(); });
    else if (op == opWinKey) { PlugKey k; k.down = true; k.vk = in.v<int>(); k.mods = in.v<unsigned>(); k.rep = in.v<bool>(); k.chars = in.s(); plugUiPost([k] { plugUiMenuKey(k); }); }
}
bool farSized(Far& f, uint32_t op, const Out& o, int& w, int& h, std::string& err) {
    In r; if (!f.r->ask(op, o, r, 30)) { err = "this plug-in has stopped"; return false; }
    const bool ok = r.v<bool>(); const int a = r.v<int>(), b = r.v<int>(); err = r.s(); f.zoom = r.v<double>();
    if (ok) { f.w = w = a; f.h = h = b; }
    return ok;
}
}  // namespace

bool winOpen(const std::string& key, const std::string& title, std::shared_ptr<PluginInstance> p, std::function<void()> onClosed, int& w, int& h, std::string& err, bool inApp) {
    if (Remote* a = dynamic_cast<Remote*>(p.get()); a && a->away()) {
        std::string why; if (a->showAway(why)) why = "its window is open on the helper computer"; else if (why.empty()) why = "its window can't open on the helper computer";
        err = why; return false;
    }
    Remote* r = sys::kOwnWindows && plugUiWindows() ? dynamic_cast<Remote*>(p.get()) : nullptr;
    if (!r) return plugUiOpen(key, title, std::move(p), std::move(onClosed), w, h, err, inApp);
    if (Far* f = far_(key)) { w = f->w; h = f->h; return true; }
    tellState(*r->ln()->proc);
    In a; if (!r->ask(opWinOpen, Out().s(key).s(title), a, 60)) { err = "it ended while its window opened"; return false; }
    const bool ok = a.v<bool>(); w = a.v<int>(); h = a.v<int>(); err = a.s(); if (!ok) return false;
    Far f; f.p = std::move(p); f.r = r; f.onClosed = std::move(onClosed); f.w = w; f.h = h; f.resize = a.v<bool>(); f.room = a.v<bool>();
    gFar[key] = std::move(f);
    return true;
}
bool winClose(const std::string& key) {
    const auto it = gFar.find(key); if (it == gFar.end()) return plugUiClose(key);
    const Far f = std::move(it->second); gFar.erase(it);
    const auto l = f.r->ln(); l->proc->send(opWinClose, l->id, {});
    return true;
}
void winCloseAll() { for (const std::string& k : winOpenKeys()) winClose(k); }
std::vector<std::string> winOpenKeys() { std::vector<std::string> v = plugUiOpenKeys(); for (auto& kv : gFar) v.push_back(kv.first); return v; }
int winBehind(bool b) { gFarBehind = b; return plugUiBehind(b) + tellAll(); }
int winApp(bool shown) { gFarShown = shown; return plugUiApp(shown) + tellAll(); }
void winSheet(bool up) { gFarSheet = up; tellAll(); }
bool winFrame(const std::string& key, const PlugFrame& f, int& w, int& h, std::string& err) {
    Far* q = far_(key); if (!q) return plugUiFrame(key, f, w, h, err);
    if (!plugFrameOk(f, err)) return false;
    const auto l = q->r->ln(); w = q->w; h = q->h;   // (nothing to wait for: a size that changes is told)
    if (!l->proc->send(opWinFrame, l->id, Out().v(f.x).v(f.y).v(f.w).v(f.h).v(f.show).s(f.cuts))) { err = "this plug-in has stopped"; return false; }
    return true;
}
bool winResize(const std::string& key, int& w, int& h, std::string& err) { Far* f = far_(key); return f ? farSized(*f, opWinSize, Out().v(w).v(h), w, h, err) : plugUiResize(key, w, h, err); }
bool winZoom(const std::string& key, double z, int& w, int& h, std::string& err) { Far* f = far_(key); return f ? farSized(*f, opWinZoom, Out().v(z), w, h, err) : plugUiZoom(key, z, w, h, err); }
bool winCanResize(const std::string& key) { Far* f = far_(key); return f ? f->resize : plugUiCanResize(key); }
bool winHasRoom(const std::string& key) { Far* f = far_(key); return f ? f->room : plugUiHasRoom(key); }
double winZoomOf(const std::string& key) { Far* f = far_(key); return f ? f->zoom : plugUiZoomOf(key); }
bool winSnap(const std::string& key, const std::string& file, std::string& err, const std::function<void(const std::function<void()>&)>& onMain) {
    std::shared_ptr<PluginInstance> p; Remote* r = nullptr;
    onMain([&] { if (Far* f = far_(key)) { p = f->p; r = f->r; } });
    if (!r) return plugSnapOpen(key, file, err, onMain);
    In a; const bool ok = r->ask(opWinSnap, Out().s(key).s(file), a, 20) && a.v<bool>(); err = a.s();
    onMain([&] { p.reset(); });   // (if it was the last to hold it)
    return ok;
}
void winSizeSink(std::function<void(const std::string&, int, int)> f) { gFarSize = f; plugUiSizeSink(std::move(f)); }
}  // namespace al
