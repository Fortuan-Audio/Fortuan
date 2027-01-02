// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The helper computer (docs/native-ui/helper.md). Part of apart.cpp: the same messages as between the app and a plug-in's process,
// with a network in the middle.
//  - Bridge: the process of a plug-in that runs on the helper. The app talks to it as to any other (shared memory, one round trip a
//    block), it passes everything on: the sound thread of the app knows nothing of a network.
//  - Server, in the helper's app: for each such connection it starts a plug-in process of its own and passes on to it what came in.
// A block goes there and back within its own time, so a cable adds no delay; one that is late is left out, as for any slow plug-in.

constexpr uint32_t kOpHelper = 100, kOpBlock = 101, kOpDone = 102, kOpShow = 103, kOpCrashed = 104;
#ifdef _WIN32
constexpr int kAsCrashed = (int)0xC0000005u;   // how a bridge ends when its plug-in crashed over there, as a room would
#else
constexpr int kAsCrashed = 139;
#endif
constexpr uint32_t kHelperMost = 256u << 20;   // the largest message (a sampler's settings)
// both ends have to lay these out alike
std::string helperTongue() {
    return "fortuan-helper 1 " + std::to_string(sizeof(ProcessContext)) + " " + std::to_string(sizeof(NoteEvent)) + " " +
           std::to_string(sizeof(BusLayout)) + " " + std::to_string(sizeof(EditStats)) + " " + std::to_string(sizeof(AutoVal));
}
// another first line: who asks only wants to know what the helper can do. Also answered to another version of Fortuan
const char* const kAskAbout = "fortuan-about 1";
std::atomic<bool> gHold{false};   // helperHold
struct NetLine {
    net::Sock s = net::kNone; std::mutex m;
    bool send(uint32_t op, uint32_t id, const std::vector<uint8_t>& body) {
        const Head h{(uint32_t)body.size(), op, id};
        std::vector<uint8_t> all(sizeof h + body.size());
        std::memcpy(all.data(), &h, sizeof h);
        if (!body.empty()) std::memcpy(all.data() + sizeof h, body.data(), body.size());
        if (gHold.load(std::memory_order_relaxed)) return true;
        std::lock_guard<std::mutex> g(m);
        return net::sendAll(s, all.data(), all.size());
    }
    bool read(Head& h, In& in) {
        if (!net::readAll(s, &h, sizeof h) || h.size > kHelperMost) return false;
        in = In(); in.b.resize(h.size);
        return !h.size || net::readAll(s, in.b.data(), h.size);
    }
};
void putRaw(Out& o, const void* d, size_t n) { const uint8_t* p = (const uint8_t*)d; o.b.insert(o.b.end(), p, p + n); }
bool getRaw(In& in, void* d, size_t n) { if (in.at + n > in.b.size()) { in.bad = true; return false; } if (n) std::memcpy(d, in.b.data() + in.at, n); in.at += n; return true; }

// ---------------------------------------------------------------- on the main computer
std::string greeting(const std::string& first) { return first + std::string(96 - std::min<size_t>(first.size(), 96), ' '); }
// connects, and both sides prove that they know the code. From then on a read waits 5 s at most
bool greet(NetLine& wire, const std::string& host, int port, const std::string& key, const std::string& first, std::string& why) {
    wire.s = net::connectTo(host, port, 2000);
    if (wire.s == net::kNone) { why = "the helper computer does not answer"; return false; }
    net::limit(wire.s, 5000);
    const std::string mine = net::nonce(), hello = greeting(first);
    char theirs[16]; char back[33];
    if (!net::sendAll(wire.s, hello.data(), 96) || !net::readAll(wire.s, theirs, 16)) { why = "the helper computer does not answer"; return false; }
    const std::string say = mine + net::proof(key, "app" + std::string(theirs, 16) + mine);
    if (!net::sendAll(wire.s, say.data(), say.size()) || !net::readAll(wire.s, back, 33) || back[0] != 1) { why = "the helper computer refused: wrong code, or another Fortuan version"; return false; }
    if (std::string(back + 1, 32) != net::proof(key, "helper" + mine)) { why = "that helper computer does not know the code"; return false; }
    return true;
}
struct Bridge {
    NetLine wire; std::string why;   // why: it never got there
    sys::Line* app = nullptr; std::mutex* appM = nullptr; Door* door = nullptr; sys::Mem* doorMem = nullptr;
    struct One { Shared* sh = nullptr; sys::Mem mem; uint32_t sent = 0; };
    std::map<uint32_t, One> list; std::mutex listM;

    void say(uint32_t op, uint32_t id, const std::vector<uint8_t>& body) { std::lock_guard<std::mutex> g(*appM); if (!sendMsg(*app, {(uint32_t)body.size(), op, id}, body, nullptr)) sys::leave(0); }
    bool open(const std::string& host, int port, const std::string& key) {
        if (!greet(wire, host, port, key, helperTongue(), why)) return false;
        net::limit(wire.s, 0);
        std::thread([this] { hear(); }).detach();
        std::thread([this] { blocks(); }).detach();
        return true;
    }
    // what the app asks
    void fromApp(const Head& h, In& in, sys::Gift gift) {
        if (h.op == opCreate) {
            const size_t at = in.at; getInfo(in);
#ifdef _WIN32
            const size_t end = in.at; for (uint64_t& x : gift.h) x = in.v<uint64_t>();
            in.b.resize(end);
#endif
            One o; if (o.mem.take(gift, sizeof(Shared))) o.sh = (Shared*)o.mem.p;
            if (why.empty() && !o.sh) why = "no shared memory";
            if (!why.empty()) { o.mem.end(sizeof(Shared)); return say(opReply, h.id, Out().v(false).s(why).b); }
            { std::lock_guard<std::mutex> g(listM); o.sent = o.sh->req.load(); list[h.id] = o; }
            in.at = at;
        }
        if (h.op == opDestroy) { std::lock_guard<std::mutex> g(listM); const auto it = list.find(h.id); if (it != list.end()) { it->second.mem.end(sizeof(Shared)); list.erase(it); } }
        if (h.op == opWinApp || h.op == opWinFrame || h.op == opWinClose) return;   // the window is on the helper's own screen
        if (!why.empty()) return say(opReply, h.id, {});
        if (!wire.send(h.op, h.id, in.b)) sys::leave(0);
    }
    void hear() {
        for (Head h{}; ; ) {
            In in; if (!wire.read(h, in)) sys::leave(0);   // gone: the app sees its process end and makes the plug-in grey
            if (h.op == kOpCrashed) sys::leave(kAsCrashed);
            if (h.op != kOpDone) { say(h.op, h.id, in.b); continue; }
            std::lock_guard<std::mutex> g(listM);
            const auto it = list.find(h.id); if (it == list.end()) continue;
            Shared* sh = it->second.sh;
            const uint32_t req = in.v<uint32_t>(); const int32_t ok = in.v<int32_t>(), latency = in.v<int32_t>(), changed = in.v<int32_t>(), reload = in.v<int32_t>(), frames = in.v<int32_t>(), outCh = in.v<int32_t>();
            if (frames < 0 || frames > kFrames || outCh < 0 || outCh > kCh) continue;
            for (int k = 0; k < outCh; k++) getRaw(in, sh->out[k], sizeof(float) * (size_t)frames);
            sh->ok = in.bad ? 0 : ok; sh->latency = latency; if (changed) sh->latChanged = 1; if (reload) sh->reload = 1;
            sh->plays.store(0, std::memory_order_release);
            sh->ack.store(req); if (sh->asleep.load()) it->second.mem.wake(sh->ack, 1);
        }
    }
    // the blocks the app put down go out as they come
    void blocks() {
        int32_t prio = 0;
        for (;;) {
            const uint32_t bell = door->bell.load();
            {
                std::lock_guard<std::mutex> g(listM);
                for (auto& kv : list) {
                    Shared* sh = kv.second.sh; const uint32_t req = sh->req.load();
                    if (req == kv.second.sent) continue;
                    kv.second.sent = req;
                    const int frames = std::clamp<int>(sh->frames, 0, kFrames), inCh = std::clamp<int>(sh->inCh, 0, kCh), outCh = std::clamp<int>(sh->outCh, 0, kCh);
                    const int notes = std::clamp<int>(sh->nNotes, 0, kNotes), autos = std::clamp<int>(sh->nAutos, 0, kAutos);
                    if (const int32_t want = sh->prio.load(); want != prio) { prio = want; sys::beUrgent(want, frames / std::max(1.0, sh->ctx.sampleRate)); }
                    Out o; o.b.reserve(64 + sizeof sh->ctx + (size_t)frames * 4 * (size_t)inCh);
                    o.v(req).v(sh->prio.load()).v(frames).v(inCh).v(outCh).v(notes).v(autos).v(sh->ctx);
                    putRaw(o, sh->notes, sizeof(NoteEvent) * (size_t)notes); putRaw(o, sh->autos, sizeof(AutoVal) * (size_t)autos);
                    for (int k = 0; k < inCh; k++) putRaw(o, sh->in[k], sizeof(float) * (size_t)frames);
                    sh->plays.store(1);
                    if (!wire.send(kOpBlock, kv.first, o.b)) sys::leave(0);
                }
            }
            ++door->asleep;
            if (door->bell.load() == bell) doorMem->wait(door->bell, bell, 0, 0);
            --door->asleep;
        }
    }
};

// ---------------------------------------------------------------- on the helper
struct Server {
    std::mutex m; std::condition_variable cv;
    net::Sock tcp = net::kNone, udp = net::kNone; std::string key; std::map<std::string, std::string> here;   // uid\npath -> path
    std::string about;   // what it says about itself
    std::set<net::Sock> open; int live = 0; bool on = false;
    std::thread accepts, answers;
};
Server& server() { static Server* s = new Server; return *s; }

struct Served {   // one plug-in of one connection
    Shared* sh = nullptr; sys::Mem mem; std::thread waits; std::atomic<bool> stop{false}; std::string key; PluginInfo asked;
    void end(sys::Mem&) {
        stop = true; if (sh) { sh->ack.fetch_xor(0x40000000u); mem.wake(sh->ack, 1); }
        if (waits.joinable()) waits.join();
        mem.end(sizeof(Shared));
    }
};
void serveOne(net::Sock s) {
    Server& S = server();
    NetLine wire; wire.s = s;
    net::limit(s, 5000);
    std::string key; { std::lock_guard<std::mutex> g(S.m); key = S.key; }
    char hello[96], said[48];
    const std::string tongue = helperTongue(), theirs = net::nonce();
    const std::string want = greeting(tongue), look = greeting(kAskAbout);
    if (!net::readAll(s, hello, 96) || !net::sendAll(s, theirs.data(), 16) || !net::readAll(s, said, 48)) return;
    const std::string mine(said, 16);
    const bool known = std::string(said + 16, 32) == net::proof(key, "app" + theirs + mine) && (std::string(hello, 96) == want || std::string(hello, 96) == look);
    const std::string back = std::string(1, known ? 1 : 0) + (known ? net::proof(key, "helper" + mine) : std::string(32, 0));
    if (!known) std::this_thread::sleep_for(std::chrono::milliseconds(500));   // guessing the code is slow
    if (!net::sendAll(s, back.data(), back.size()) || !known) return;
    if (std::string(hello, 96) == look) { Out o; { std::lock_guard<std::mutex> g(S.m); o.s(tongue).s(S.about); } wire.send(opReply, 0, o.b); return; }
    net::limit(s, 0);

    // the plug-in's process here, spoken to as the app speaks to its own
    sys::Line line; sys::Kid kid; sys::Mem doorMem; std::mutex lineM;
    if (!doorMem.make(sizeof(Door))) return;
    Door* door = (Door*)doorMem.p;
    if (!kid.start(line, "helper")) { doorMem.end(sizeof(Door)); return; }
    auto tell = [&](uint32_t op, uint32_t id, const Out& o, const sys::Gift* g) { std::lock_guard<std::mutex> l(lineM); return sendMsg(line, {(uint32_t)o.b.size(), op, id}, o.b, g); };
    { const sys::Gift g = kid.give(doorMem); Out o;
#ifdef _WIN32
      o.v(g.h[0]).v(g.h[1]).v(g.h[2]);
#endif
      tell(opDoor, 0, o, &g); doorMem.shared(); }
    std::map<uint32_t, std::unique_ptr<Served>> list; std::mutex listM;
    struct Asked { uint32_t op, id; }; std::deque<Asked> asked; std::mutex askedM;   // calls not answered yet, in their order
    std::atomic<bool> closing{false};
    std::thread fromRoom([&] {
        for (Head h{}; ; ) {
            In in; if (!readMsg(line, h, in, nullptr)) break;
            if (h.op == opEvent) { wire.send(h.op, h.id, in.b); continue; }
            if (h.op != opReply) continue;   // windows stay on this computer
            Asked a{0, 0}; { std::lock_guard<std::mutex> g(askedM); if (!asked.empty()) { a = asked.front(); asked.pop_front(); } }
            if (a.op == kOpShow) {
                const bool ok = in.v<bool>(); in.v<int>(); in.v<int>(); const std::string err = in.s();
                wire.send(opReply, h.id, Out().v(ok).s(err).b); continue;
            }
            if (a.op == opCreate && in.v<bool>()) {   // the app keeps its own path, not this computer's
                in.s(); getInfo(in); const BusLayout bl = in.v<BusLayout>();
                std::lock_guard<std::mutex> g(listM); const auto it = list.find(h.id);
                if (it != list.end()) { Out o; o.v(true).s(""); put(o, it->second->asked); o.v(bl); wire.send(opReply, h.id, o.b); continue; }
            }
            wire.send(h.op, h.id, in.b);
        }
        if (!closing.load()) wire.send(kOpCrashed, 0, {});   // the process here ended by itself
        net::shut(s);
    });
    int32_t prio = 0;
    for (Head h{}; ; ) {
        In in; if (!wire.read(h, in)) break;
        if (h.op == kOpBlock) {
            std::lock_guard<std::mutex> g(listM); const auto it = list.find(h.id); if (it == list.end() || !it->second->sh) continue;
            Shared* sh = it->second->sh;
            const uint32_t req = in.v<uint32_t>(); const int32_t want = in.v<int32_t>(), frames = in.v<int32_t>(), inCh = in.v<int32_t>(), outCh = in.v<int32_t>(), notes = in.v<int32_t>(), autos = in.v<int32_t>();
            const ProcessContext ctx = in.v<ProcessContext>();
            if (frames < 1 || frames > kFrames || inCh < 0 || inCh > kCh || outCh < 0 || outCh > kCh || notes < 0 || notes > kNotes || autos < 0 || autos > kAutos) break;
            getRaw(in, sh->notes, sizeof(NoteEvent) * (size_t)notes); getRaw(in, sh->autos, sizeof(AutoVal) * (size_t)autos);
            for (int k = 0; k < inCh; k++) getRaw(in, sh->in[k], sizeof(float) * (size_t)frames);
            if (in.bad) break;
            if (want != prio) { prio = want; sys::beUrgent(want, frames / std::max(1.0, ctx.sampleRate)); }
            sh->frames = frames; sh->inCh = inCh; sh->outCh = outCh; sh->nNotes = notes; sh->nAutos = autos; sh->ctx = ctx; sh->prio = want;
            sh->req.store(req); door->bell.fetch_add(1);
            if (!door->awake.load() && door->asleep.load()) doorMem.wake(door->bell, 0, false);
            continue;
        }
        // only what a plug-in needs: nothing with a pointer or a path of the other computer's
        const bool quiet = h.op == opSet || h.op == opWinClose;
        const bool fine = h.op == opCreate || h.op == opDestroy || (h.op >= opPrepare && h.op <= opHasEditor) || h.op == opClose || (h.op >= opCanResize && h.op <= opTouched) || h.op == kOpShow || h.op == opSet;
        if (!fine) { wire.send(opReply, h.id, {}); continue; }
        if (h.op == opCreate) {
            PluginInfo info = getInfo(in); if (in.bad) break;
            auto one = std::make_unique<Served>(); one->asked = info;
            std::string path;   // from this computer's own list, never from the network
            { std::lock_guard<std::mutex> g(S.m); const std::string is = info.uid + "\n";
              for (auto it = S.here.lower_bound(is); it != S.here.end() && !it->first.compare(0, is.size(), is) && path.empty(); ++it) if (formatOf(it->second)->name() == info.format) path = it->second; }
            if (path.empty()) { wire.send(opReply, h.id, Out().v(false).s(info.name + " is not installed on the helper computer").b); continue; }
            if (!one->mem.make(sizeof(Shared))) { one->mem.end(sizeof(Shared)); wire.send(opReply, h.id, Out().v(false).s("the helper computer has no memory for it").b); continue; }
            one->sh = (Shared*)one->mem.p; one->key = "helper " + std::to_string(h.id);
            info.path = path;
            Out o; put(o, info); const sys::Gift g = kid.give(one->mem);
#ifdef _WIN32
            o.v(g.h[0]).v(g.h[1]).v(g.h[2]);
#endif
            Served* p = one.get();
            p->waits = std::thread([p, &wire, id = h.id] {
                uint32_t last = p->sh->ack.load(); int32_t mine = 0;
                for (;;) {
                    p->sh->asleep = 1;
                    while (!p->stop.load() && p->sh->ack.load() == last) p->mem.wait(p->sh->ack, last, 200000000, 1);
                    if (p->stop.load()) return;
                    last = p->sh->ack.load();
                    Shared* sh = p->sh;
                    if (const int32_t want = sh->prio.load(); want != mine) { mine = want; sys::beUrgent(want, sh->frames / std::max(1.0, sh->ctx.sampleRate)); }
                    const int frames = std::clamp<int>(sh->frames, 0, kFrames), outCh = std::clamp<int>(sh->outCh, 0, kCh);
                    Out o; o.b.reserve(32 + (size_t)frames * 4 * (size_t)outCh);
                    o.v(last).v((int32_t)sh->ok).v(sh->latency.load()).v((int32_t)sh->latChanged.exchange(0)).v((int32_t)sh->reload.exchange(0)).v((int32_t)frames).v((int32_t)outCh);
                    for (int k = 0; k < outCh; k++) putRaw(o, sh->out[k], sizeof(float) * (size_t)frames);
                    wire.send(kOpDone, id, o.b);
                }
            });
            { std::lock_guard<std::mutex> a(askedM); asked.push_back({opCreate, h.id}); }
            { std::lock_guard<std::mutex> l(listM); list[h.id] = std::move(one); }
            tell(opCreate, h.id, o, &g);
            continue;
        }
        Out o; o.b = in.b; uint32_t op = h.op;
        if (op == kOpShow) { std::lock_guard<std::mutex> g(listM); const auto it = list.find(h.id); if (it == list.end()) { wire.send(opReply, h.id, {}); continue; }
            o = Out().s(it->second->key).s(it->second->asked.name + " (helping)"); op = opWinOpen; }
        const bool known = [&] { std::lock_guard<std::mutex> g(listM); return list.count(h.id) != 0; }();
        if (!known) { if (!quiet) wire.send(opReply, h.id, {}); continue; }
        if (!quiet) { std::lock_guard<std::mutex> a(askedM); asked.push_back({h.op, h.id}); }
        tell(op, h.id, o, nullptr);
        if (h.op == opDestroy) {
            std::unique_ptr<Served> gone; { std::lock_guard<std::mutex> g(listM); const auto it = list.find(h.id); gone = std::move(it->second); list.erase(it); }
            gone->end(doorMem);
        }
    }
    closing = true; line.cut();
    fromRoom.join();
    for (int i = 0; i < 100; i++) { if (i == 99) kid.kill(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    kid.ended(); kid.why();
    for (auto& kv : list) kv.second->end(doorMem);
    line.end(); doorMem.end(sizeof(Door));
}
