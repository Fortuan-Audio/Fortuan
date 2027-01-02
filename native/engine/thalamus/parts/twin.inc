// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// Spare computer (docs/native-ui/spare.md): a second computer plays the same song a hair behind and stays silent. When the first one's
// sound card stops asking for sound (crash, freeze, power, cable), the second opens its output.
// One computer leads, one follows, over TCP, both proving the same code (helper_net.h). The leader sends the song with its sound files,
// Play, Stop, loop, dials and every played note with the sample it was taken at, counted in song samples since Play. Because the follower
// runs behind, a note is there before its sample comes.
namespace twin {
using al::net::Sock; using al::net::kNone;
constexpr int PORT = 4214, LAG_MS = 40, DEAD_MS = 120, NOTES = 1024;
enum : uint8_t { T_SONG = 1, T_FILE, T_AUTO, T_LOOP, T_PLAY, T_STOP, T_VALUES, T_BASE, T_NOTE, T_BEAT, T_BYE, T_CLIPS };
struct Head { uint32_t len; uint8_t type, pad[3]; uint32_t epoch, rate; int64_t at; };
struct Note { int64_t at; uint32_t epoch; int32_t kind, a, channel; float v; uint32_t player; char id[64]; };
struct Ring {   // one writer, one reader, no lock
    Note q[NOTES]; std::atomic<uint64_t> w{0}, r{0};
    bool put(const Note& n) { const uint64_t at = w.load(std::memory_order_relaxed); if (at - r.load(std::memory_order_acquire) >= NOTES) return false; q[at % NOTES] = n; w.store(at + 1, std::memory_order_release); return true; }
    const Note* front() const { const uint64_t at = r.load(std::memory_order_relaxed); return at == w.load(std::memory_order_acquire) ? nullptr : &q[at % NOTES]; }
    void pop() { r.store(r.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
};
struct Out { uint8_t type; int64_t at; uint32_t epoch; std::string body; SceneDoc doc; };

struct State {
    std::mutex m;                                   // start and stop
    std::thread thread; std::atomic<bool> quit{false};
    std::atomic<int> role{0};                       // 0 off, 1 leads, 2 follows
    std::atomic<bool> joined{false}, armed{false}, took{false}, badRate{false};
    std::atomic<uint32_t> epoch{0};                 // which Play
    std::atomic<uint64_t> calls{0};                 // blocks the card asked for
    // where the song is (lead: its own; follow: the leader's, with the moment it was read here)
    std::atomic<int64_t> pos{0}, posNs{0}, leadPos{0}, leadNs{0}; std::atomic<uint32_t> leadEpoch{0}; std::atomic<bool> leadRolls{false};
    Ring notes;
    std::mutex outM; std::deque<Out> out;           // lead: what is to be sent
    std::mutex leaveM; std::set<std::string> leave; // follow: plug-in files not to load here
    float gate = 0;                                 // the device's thread only
    uint64_t lateNotes = 0;
    std::atomic<uint64_t> slips{0};              // blocks in which the follower gained or gave back samples
};
static State S;

// put: what a text value becomes; it is called before every value, so a very long song is no silence
template <class Put> static void jsonText(const JValue& v, std::string& o, Put&& put) {
    auto str = [&o](const std::string& s) {
        o += '"';
        for (const char c : s) {
            if (c == '"' || c == '\\') { o += '\\'; o += c; }
            else if ((unsigned char)c < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
            else o += c;
        }
        o += '"';
    };
    const std::string& s = put(v);
    switch (v.t) {
        case JValue::Bool: o += v.b ? "true" : "false"; break;
        case JValue::Number: { char b[40]; snprintf(b, sizeof b, "%.17g", std::isfinite(v.n) ? v.n : 0.0); o += b; break; }
        case JValue::String: str(s); break;
        case JValue::Array: o += '['; for (size_t i = 0; i < v.a.size(); i++) { if (i) o += ','; jsonText(v.a[i], o, put); } o += ']'; break;
        case JValue::Object: o += '{'; for (size_t i = 0; i < v.o.size(); i++) { if (i) o += ','; str(v.o[i].first); o += ':'; jsonText(v.o[i].second, o, put); } o += '}'; break;
        default: o += "null";
    }
}
static void jsonText(const JValue& v, std::string& o) { jsonText(v, o, [](const JValue& x) -> const std::string& { return x.s; }); }
static int64_t songPos() { return S.pos.load(std::memory_order_relaxed); }
static void send(uint8_t type, std::string body) {
    if (S.role.load() != 1 || !S.joined.load()) return;
    std::lock_guard<std::mutex> l(S.outM);
    if (S.out.size() < 20000) S.out.push_back({type, songPos(), S.epoch.load(), std::move(body), {}});
}
static void sendSong(const SceneDoc& d) {
    if (S.role.load() != 1 || !S.joined.load() || !d.head) return;
    std::lock_guard<std::mutex> l(S.outM);
    S.out.push_back({T_SONG, songPos(), S.epoch.load(), {}, d});
}
static bool wire(Sock s, uint8_t type, int64_t at, uint32_t epoch, const void* d, size_t n) {
    Head h{(uint32_t)n, type, {0, 0, 0}, epoch, (uint32_t)std::llround(E.rate.load()), at};
    return al::net::sendAll(s, &h, sizeof h) && (!n || al::net::sendAll(s, d, n));
}
// the leader's sign of life: where the song is, while the card asks for sound. Every 5 ms, also between the pieces of a long send
struct Beat {
    uint64_t seen = 0; int64_t seenNs = 0, sentNs = 0;
    bool operator()(Sock s) {
        const int64_t t = steadyNs();
        if (const uint64_t c = S.calls.load(); c != seen) { seen = c; seenNs = t; }
        const int64_t cs = E.cmdSinceNs.load(std::memory_order_relaxed);   // a command that takes long is not a dead computer
        const bool alive = (seenNs && t - seenNs < 40000000) || (cs && t - cs < 5000000000LL);
        if (!alive || t - sentNs < 5000000) return true;
        sentNs = t;
        const bool rolls = E.playing.load(std::memory_order_relaxed);
        const int64_t at = songPos() + (rolls && S.posNs.load() ? (int64_t)((t - S.posNs.load()) * 1e-9 * E.rate.load()) : 0);
        const uint8_t r = rolls ? 1 : 0;
        return wire(s, T_BEAT, at, S.epoch.load(), &r, 1);
    }
};
// the song as text, each sound file it names sent first and named by its place in the other computer's folder
static bool wireSong(Sock s, const Out& m, std::map<std::string, std::string>& sent, Beat& beat) {
    namespace fs = std::filesystem;
    bool ok = true;
    auto file = [&](const std::string& path) -> std::string {
        std::error_code ec;
        const fs::path p = fs::u8path(path);
        if (!fs::is_regular_file(p, ec)) return {};
        const std::string ext = p.extension().string();
        if (ext == ".vst3" || ext == ".clap" || ext == ".component" || ext == ".dll" || ext == ".so") return {};   // a plug-in is the other computer's own
        const uint64_t size = (uint64_t)fs::file_size(p, ec);
        if (ec || size > (1u << 30)) return {};
        const std::string key = path + "|" + std::to_string(size) + "|" + std::to_string((long long)fs::last_write_time(p, ec).time_since_epoch().count());
        if (const auto it = sent.find(key); it != sent.end()) return it->second;
        const auto u8 = p.filename().u8string();   // char8_t in C++20
        const std::string name = "t" + std::to_string(sent.size()) + "_" + std::string(u8.begin(), u8.end());
        std::ifstream f(p, std::ios::binary);
        std::string body = name; body.push_back('\0');
        std::vector<char> piece(1 << 20);
        while (ok && f) { f.read(piece.data(), (std::streamsize)piece.size()); body.append(piece.data(), (size_t)f.gcount()); ok = beat(s); }
        ok = ok && wire(s, T_FILE, m.at, m.epoch, body.data(), body.size());
        return sent[key] = name;
    };
    // the song is never copied: a copy of a very long one takes longer than the spare waits for a sign of life
    int quiet = 0; std::string name;
    auto put = [&](const JValue& v) -> const std::string& {
        const bool named = v.t == JValue::String && !v.s.empty() && v.s.size() < 1024;
        if (named || ++quiet >= 256) { quiet = 0; ok = ok && beat(s); }
        if (!named) return v.s;
        const std::string at = al::sceneRel(m.doc.dir, v.s);
        if (std::string n = file(at); !n.empty()) name = n;
        else if (std::string w = file(at + ".wav"); !w.empty()) name = w.substr(0, w.size() - 4);   // a zone: <key>.wav beside the song
        else return v.s;
        return name;
    };
    std::string text = "{";
    for (const auto& kv : m.doc.head->o) {
        if (text.size() > 1) text += ',';
        JValue key; key.t = JValue::String; key.s = kv.first; jsonText(key, text); text += ':';
        if (kv.first != "nodes") { jsonText(kv.second, text, put); continue; }
        text += '[';
        for (size_t i = 0; i < m.doc.nodes.size(); i++) { if (i) text += ','; jsonText(*m.doc.nodes[i], text, put); }
        text += ']';
    }
    text += '}';
    return ok && wire(s, T_SONG, m.at, m.epoch, text.data(), text.size());
}

// ---- who may talk: each side proves it knows the code (helper_net.h), nothing of the code is sent ----
static bool shake(Sock s, const std::string& key, bool lead) {
    al::net::limit(s, 2000);
    const std::string mine = al::net::nonce(); std::string theirs(16, 0), got(32, 0);
    if (!al::net::sendAll(s, mine.data(), 16) || !al::net::readAll(s, &theirs[0], 16)) return false;
    const std::string say = al::net::proof(key, (lead ? "lead" : "follow") + theirs);
    if (!al::net::sendAll(s, say.data(), 32) || !al::net::readAll(s, &got[0], 32)) return false;
    return got == al::net::proof(key, (lead ? "follow" : "lead") + mine);
}
static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ---- the leader ----------------------------------------------------------------------------------------------------
static void lead(std::string host, std::string key, int port) {
    while (!S.quit.load()) {
        Sock s = al::net::connectTo(host, port, 500);
        if (s == kNone || !shake(s, key, true)) { al::net::close(s); for (int i = 0; i < 10 && !S.quit.load(); i++) nap(50); continue; }
        al::net::limit(s, 15000);   // the spare may be loading a song before it reads on
        std::map<std::string, std::string> sent;
        Beat beat;
        { std::lock_guard<std::mutex> l(S.outM); S.out.clear(); }
        S.notes.r.store(S.notes.w.load());
        S.joined = true;
        {   // all it needs to stand where this one stands
            SceneDoc d; std::string autos; double fpb; long long a, b;
            { std::lock_guard<std::mutex> l(E.cmdM); d = E.doc; autos = E.autoText; fpb = framesPerBeat(); a = E.loopA.load(); b = E.loopB.load(); }
            sendSong(d);
            send(T_AUTO, autos);
            if (a >= 0 && b > a && fpb > 0) twinSayLoop(true, a / fpb, b / fpb);
        }
        bool ok = true;
        while (ok && !S.quit.load()) {
            std::deque<Out> now;
            { std::lock_guard<std::mutex> l(S.outM); now.swap(S.out); }
            for (const Out& m : now) ok = ok && (m.type == T_SONG ? wireSong(s, m, sent, beat) : wire(s, m.type, m.at, m.epoch, m.body.data(), m.body.size()));
            while (const Note* n = S.notes.front()) { ok = ok && wire(s, T_NOTE, n->at, n->epoch, n, sizeof *n); S.notes.pop(); }
            ok = ok && beat(s);
            nap(1);
        }
        if (ok) wire(s, T_BYE, 0, 0, nullptr, 0);   // switched off or quit on purpose: the spare stays silent
        S.joined = false;
        al::net::close(s);
    }
}

// ---- the follower --------------------------------------------------------------------------------------------------
static std::vector<JValue> listOf(const std::string& text) {
    JValue v; std::string err;
    if (!al::parseJson(text, v, err)) return {};
    if (v.t == JValue::Array) return v.a;
    return {v};
}
struct Held { uint8_t type; int64_t at; uint32_t epoch; std::string body; };   // applied when this song gets to where the leader was
static void apply(const Held& m, uint64_t& stamp) {
    if (m.type == T_STOP) { std::lock_guard<std::mutex> l(E.cmdM); RestPoke rp; stopNow(!m.body.empty() && m.body[0] == '1'); }
    else if (m.type == T_VALUES) { RestPoke rp; valsNow(listOf(m.body), ++stamp, 1, true); }
    else if (m.type == T_BASE) { RestPoke rp; for (const JValue& e : listOf(m.body)) valBase(e, ++stamp, 1, true); }
}
static void follow(Sock door, std::string key) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path box = fs::temp_directory_path(ec) / ("fortuan-spare-" + std::to_string((int)getpid()));
    fs::create_directories(box, ec);
    uint64_t stamp = 0;
    while (!S.quit.load()) {
        fd_set r; FD_ZERO(&r); FD_SET(door, &r); timeval tv{0, 100000};
        if (select((int)door + 1, &r, nullptr, nullptr, &tv) != 1) continue;
        sockaddr_in from{}; socklen_t len = sizeof from;
        const Sock s = accept(door, (sockaddr*)&from, &len);
        if (s == kNone) continue;
        al::net::ready(s);
        if (S.took.load() || !al::net::homeAddress(ntohl(from.sin_addr.s_addr)) || !shake(s, key, false)) { al::net::close(s); continue; }
        al::net::limit(s, DEAD_MS);
        S.joined = true;
        std::deque<Held> held;
        bool bye = false, fresh = true;
        int64_t aliveNs = steadyNs();
        auto flush = [&] { for (const Held& m : held) apply(m, stamp); held.clear(); };
        while (!S.quit.load()) {
            fd_set in; FD_ZERO(&in); FD_SET(s, &in); timeval t{0, 2000};
            const int got = select((int)s + 1, &in, nullptr, nullptr, &t);
            while (!held.empty() && (held.front().epoch != S.epoch.load() || !E.playing.load() || songPos() >= held.front().at)) { apply(held.front(), stamp); held.pop_front(); }
            if (got != 1) { if (S.armed.load() && steadyNs() - aliveNs > (int64_t)DEAD_MS * 1000000) break; continue; }
            Head h;
            if (!al::net::readAll(s, &h, sizeof h) || h.len > (1u << 30) + 4096) break;
            std::string body(h.len, 0);
            bool whole = true;
            for (size_t at = 0; at < body.size() && whole; at += 65536) whole = al::net::readAll(s, &body[at], std::min<size_t>(65536, body.size() - at));
            if (!whole) break;
            S.badRate = E.isOpen.load() && h.rate != (uint32_t)std::llround(E.rate.load());
            if (h.type == T_BYE) { bye = true; break; }
            if (h.type == T_BEAT) {
                S.leadPos = h.at; S.leadNs = steadyNs(); S.leadEpoch = h.epoch; S.leadRolls = !body.empty() && body[0];
                S.armed = !S.badRate.load();   // from now on, silence from there means it is gone
            } else if (h.type == T_NOTE && body.size() == sizeof(Note)) {
                Note n; memcpy(&n, body.data(), sizeof n); n.id[sizeof n.id - 1] = 0;
                if (n.at >= 0) S.notes.put(n);
                else pushLive(n.id, n.kind, n.a, n.v, 0, n.player, n.channel);   // the song stands: at once
            } else if (h.type == T_FILE) {
                const std::string name = body.c_str();
                if (!name.empty() && name.find_first_of("/\\") == std::string::npos && name != ".." && name.size() < body.size()) {
                    std::ofstream f(box / fs::u8path(name), std::ios::binary);
                    f.write(body.data() + name.size() + 1, (std::streamsize)(body.size() - name.size() - 1));
                }
            } else if (h.type == T_SONG) {
                flush();
                SceneDoc d; auto head = std::make_shared<JValue>(); std::string err;
                if (al::parseJson(body, *head, err)) {
                    const auto u8 = box.u8string(); d.dir.assign(u8.begin(), u8.end());
                    std::set<std::string> leave;
                    { std::lock_guard<std::mutex> l(S.leaveM); leave = S.leave; }
                    std::function<void(JValue&)> walk = [&](JValue& v) { if (v.t == JValue::String && leave.count(v.s)) v.s.clear(); for (auto& x : v.a) walk(x); for (auto& x : v.o) walk(x.second); };
                    if (!leave.empty()) walk(*head);
                    for (auto& kv : head->o) if (kv.first == "nodes") { for (auto& n : kv.second.a) d.nodes.push_back(std::make_shared<JValue>(std::move(n))); kv.second.a.clear(); }
                    d.head = std::move(head);
                    if (!E.isOpen.load()) thal::openOutput("");
                    std::lock_guard<std::mutex> l(E.cmdM); RestPoke rp;
                    valPlan(1, stamp);
                    ::applyScene(d, fresh);
                    fresh = false;
                }
            } else if (h.type == T_AUTO) {
                std::lock_guard<std::mutex> l(E.cmdM); RestPoke rp; ::setAuto(body, ++stamp);
            } else if (h.type == T_LOOP) {
                double a = -1, b = -1; int on = 0;
                if (sscanf(body.c_str(), "%d %lg %lg", &on, &a, &b) == 3) { std::lock_guard<std::mutex> l(E.cmdM); loopSet(on != 0, a, b); }
            } else if (h.type == T_CLIPS) {   // a track's clips swapped while it plays
                const size_t a = body.find('\n'), b = a == std::string::npos ? a : body.find('\n', a + 1);
                JValue node; std::string err;
                if (b != std::string::npos && al::parseJson(body.substr(b + 1), node, err)) {
                    std::lock_guard<std::mutex> l(E.cmdM); RestPoke rp;
                    clipsPut(body.substr(0, a), node, atof(body.c_str() + a + 1));
                }
            } else if (h.type == T_PLAY) {
                flush();
                double beat = 0, inMs = 0;
                if (sscanf(body.c_str(), "%lg %lg", &beat, &inMs) == 2) {
                    { std::lock_guard<std::mutex> l(E.cmdM); S.pos = 0; playAt(beat, inMs + LAG_MS); }
                    S.epoch = h.epoch;   // after the count is at zero: this Play's notes are taken from here on
                }
            } else if (h.type == T_STOP || h.type == T_VALUES || h.type == T_BASE) {
                held.push_back({h.type, h.at, h.epoch, std::move(body)});
            }
            aliveNs = steadyNs();
        }
        flush();
        S.joined = false;
        if (!bye && !S.quit.load() && S.armed.load()) { S.took = true; say("{\"ev\":\"spare\",\"took\":true}"); }
        S.armed = false; S.leadRolls = false;
        al::net::close(s);
    }
    al::net::close(door);
    fs::remove_all(box, ec);
}

static void off() {   // S.m held
    S.quit = true;
    if (S.thread.joinable()) S.thread.join();
    S.quit = false; S.role = 0; S.joined = false; S.armed = false; S.took = false; S.badRate = false; S.leadRolls = false;
}
static std::string gWant;   // what runs: asked again with the same, nothing happens
static void lead(const std::string& host, const std::string& key, int port, bool) {
    std::lock_guard<std::mutex> l(S.m);
    const std::string want = host.empty() || key.empty() ? std::string() : "L " + host + " " + key + " " + std::to_string(port);
    if (S.role.load() == 2 || want == gWant) return;
    off(); gWant = want;
    if (want.empty()) return;
    S.role = 1; S.thread = std::thread([host, key, port] { lead(host, key, port); });
}
static bool follow(bool on, const std::string& key, int port) {
    std::lock_guard<std::mutex> l(S.m);
    const std::string want = on && !key.empty() ? "F " + key + " " + std::to_string(port) : std::string();
    if (want == gWant) return true;
    if (want.empty() && S.role.load() != 2) return true;
    off(); gWant.clear();
    if (want.empty()) return true;
    const Sock door = al::net::openAt(port, false);
    if (door == kNone) return false;
    gWant = want; S.role = 2; S.thread = std::thread([door, key] { follow(door, key); });
    return true;
}
static void end() { std::lock_guard<std::mutex> l(S.m); off(); gWant.clear(); }
// the spare does what the leader says: this computer's own app is not heard until it has taken over
static bool holds() { return S.role.load(std::memory_order_relaxed) == 2 && !S.took.load(std::memory_order_relaxed); }
}  // namespace twin

// ---- the hooks (parts/twin_hooks.inc) ------------------------------------------------------------------------------
static void twinAlive() { twin::S.calls.fetch_add(1, std::memory_order_relaxed); }
static void twinNote(const Eng::LiveEv& e, int off, bool rolling) {
    if (twin::S.role.load(std::memory_order_relaxed) != 1 || !twin::S.joined.load(std::memory_order_relaxed)) return;
    twin::Note n{};
    n.at = rolling && E.graph ? (int64_t)E.modQ.load(std::memory_order_relaxed) * E.graph->quantum + off : -1;
    n.epoch = twin::S.epoch.load(std::memory_order_relaxed);
    n.kind = e.kind; n.a = e.a; n.channel = e.channel; n.v = e.v; n.player = e.player;
    const size_t len = std::min(sizeof n.id - 1, strlen(e.id)); memcpy(n.id, e.id, len);
    twin::S.notes.put(n);
}
static void twinDue(BusGraph* g, int sample, long position) {
    twin::State& S = twin::S;
    if (S.role.load(std::memory_order_relaxed) != 2 || !g) return;
    const int64_t base = (int64_t)E.modQ.load(std::memory_order_relaxed) * g->quantum;
    const uint32_t epoch = S.epoch.load(std::memory_order_acquire);
    while (const twin::Note* n = S.notes.front()) {
        if (n->epoch > epoch) break;                                   // its Play is not here yet
        if (n->epoch < epoch || S.took.load(std::memory_order_relaxed)) { S.notes.pop(); continue; }
        int ni = -1;
        for (size_t i = 0; i < g->nodes.size(); i++) if (strcmp(g->nodes[i].id.c_str(), n->id) == 0) { ni = (int)i; break; }
        if (ni >= 0 && ni < Eng::TBN) { E.tbLastNote[ni] = steadyNs(); E.tbDyn[ni].store(1, std::memory_order_relaxed); }   // its track is made live in time
        if (n->at >= base + g->quantum) break;
        if (n->at < base) S.lateNotes++;
        Eng::LiveEv e;
        memcpy(e.id, n->id, std::min(sizeof e.id, sizeof n->id)); e.id[sizeof e.id - 1] = 0;
        e.kind = n->kind; e.a = n->a; e.v = n->v; e.channel = n->channel; e.player = n->player;
        e.ns = steadyNs(); e.at = e.ns; e.ahead = true;
        applyLiveTo(g, e, e.ns, (int)std::max<int64_t>(0, n->at - base), position);
        S.notes.pop();
    }
    (void)sample;
}
static void twinSayPlay(double beat, double inMs) {
    if (twin::S.role.load() != 1) return;
    twin::S.pos = 0; twin::S.posNs = 0; ++twin::S.epoch;
    char b[80]; snprintf(b, sizeof b, "%.17g %.17g", beat, inMs); twin::send(twin::T_PLAY, b);
}
static void twinSayStop(bool hush) { if (twin::S.role.load() == 1) twin::send(twin::T_STOP, hush ? "1" : "0"); }
static void twinSayLoop(bool on, double a, double b) {
    if (twin::S.role.load() != 1) return;
    char t[80]; snprintf(t, sizeof t, "%d %.17g %.17g", on ? 1 : 0, a, b); twin::send(twin::T_LOOP, t);
}
// the follower stays LAG_MS behind the leader, whatever the two cards' clocks do: a few samples more or fewer in a block
static int twinChase(int frames) {
    twin::State& S = twin::S;
    if (S.role.load(std::memory_order_relaxed) != 2 || S.took.load(std::memory_order_relaxed) || !S.leadRolls.load(std::memory_order_relaxed)) return 0;
    if (S.leadEpoch.load() != S.epoch.load() || !E.playing.load(std::memory_order_relaxed) || E.waitFrames.load(std::memory_order_relaxed) > 0) return 0;
    const double rate = E.rate.load(std::memory_order_relaxed);
    const int64_t here = S.pos.load(std::memory_order_relaxed);
    const double want = (double)S.leadPos.load() + (double)(steadyNs() - S.leadNs.load()) * 1e-9 * rate - twin::LAG_MS * 1e-3 * rate;
    const double err = want - (double)here;
    if (here <= 0 || std::fabs(err) < rate * 0.004 || std::fabs(err) > rate) return 0;   // 4 ms of play before it is touched
    const int most = std::min(16, std::max(1, frames / 64));
    S.slips.fetch_add(1, std::memory_order_relaxed);
    return err > 0 ? most : -most;
}
static void twinEnd(float** out, int frames) {
    twin::State& S = twin::S;
    const int role = S.role.load(std::memory_order_relaxed);
    if (!role) { S.gate = 0; return; }
    if (BusGraph* g = E.graph; g && E.playing.load(std::memory_order_relaxed)) {
        S.pos.store(std::max<int64_t>(0, (int64_t)E.modQ.load(std::memory_order_relaxed) * g->quantum - (E.qFill - E.qRead)), std::memory_order_relaxed);
        S.posNs.store(steadyNs(), std::memory_order_relaxed);
    }
    if (role != 2) return;
    const float want = S.took.load(std::memory_order_relaxed) ? 1.f : 0.f;
    if (S.gate == 1.f && want == 1.f) return;
    for (int i = 0; i < frames; i++) {
        if (S.gate != want) S.gate = want > S.gate ? std::min(want, S.gate + 1.f / 240) : std::max(want, S.gate - 1.f / 240);
        out[0][i] *= S.gate; out[1][i] *= S.gate;
    }
}
