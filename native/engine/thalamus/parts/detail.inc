// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// 421Thalamus (libthalamus), part of thalamus/engine.cpp: included there in order, not compiled alone.
// ---- Detail inside the song (31 Dec 2026, core/dev_detail.h): the detail sliders of Upsample File as a device on a track, a group, a
// return or the Master. What reaches the device is recorded once, while the song stands and nobody works, as the background freeze
// records a track. From then on a dial renders from the playhead on, on a thread of its own, about a second of sound in a few
// hundredths of a second, also while the song plays.
//
//   {"cmd":"detail","maxMB":1024}   one step, asked while the song stands: records what is missing (a device behind another one after
//       that one). Answer: "made":<how many> (ask again), "idle":true, "busy":true (not now), "dirty":true (knobs moved since the last
//       scene: send the scene first), "cancelled":true (somebody pressed Play or edited)
//   {"cmd":"detail","state":true}   every Detail device: "id", "node", "recorded" (it can be heard), "ready" (0..1 of the song rendered
//       with the dials as they stand), "seconds", "why" (it cannot be recorded), "place" (seconds)
//
// A recording is good as long as its signature is: everything in front of the device (on a group, a return and the Master: the whole
// song), its automation, the tempo, the rate and the sound files. An edit there takes the render away at once; Undo brings it back.
// An export records and renders in full before it starts, at its own rate, from its own copies of the song (dtlOffline).
static void frzFiles(const JValue& v, const std::string& dir, std::string& o);   // parts/freeze.inc

struct DtlAt { int node = -2, slot = 0; al::detail::Detail* dev = nullptr; std::string id; };   // node -2: the Master
// every Detail in the graph, the ones in front first (one that a scene has switched off is not in its graph)
static std::vector<DtlAt> dtlAll(BusGraph* g) {
    std::vector<DtlAt> o; if (!g) return o;
    auto of = [&](Chain* c, int node, const std::vector<std::string>& ids) {
        if (c) for (size_t k = 0; k < c->size(); k++) if (auto& s = c->slot(k); s.type == "detail")
            if (auto* d = dynamic_cast<al::detail::Detail*>(&s.dev->proc()); d && d->st) o.push_back({node, (int)k, d, k < ids.size() ? ids[k] : std::string()});
    };
    for (int i : g->topo) of(g->nodes[(size_t)i].chain.get(), i, g->nodes[(size_t)i].slotIds);
    of(g->masterChain.get(), -2, g->masterIds); return o;
}
static bool dtlAlone(const BusNode& n) {   // a track that hears nothing of the others: only its own part of the scene counts
    return n.planSource && n.in.empty() && n.keys.empty() && n.keyNames.empty() && n.kinSlots.empty() && n.instNoteSrc.empty() && n.fol.empty();
}
// the nodes whose sound or notes reach node `to` (-2: the Master, all of them)
static std::vector<uint8_t> dtlFeeds(BusGraph* g, int to, const std::vector<std::pair<int, int>>* ties = nullptr) {
    const size_t N = g->nodes.size(); std::vector<uint8_t> need(N, to < 0 ? 1 : 0); if (to < 0) return need;
    need[(size_t)to] = 1;
    for (bool more = true; more;) {
        const std::vector<uint8_t> was = need;
        for (size_t i = 0; i < N; i++) if (need[i]) {
            for (auto& c : g->nodes[i].in) need[(size_t)c.from] = 1;
            for (auto& k : g->nodes[i].keys) need[(size_t)k.second] = 1;
            for (auto& k : g->nodes[i].kinSlots) need[(size_t)k.second] = 1;
        }
        for (size_t i = 0; i < N; i++) for (auto& f : g->nodes[i].fol) if (need[(size_t)(f - g->nodes.data())]) need[i] = 1;
        if (ties) for (auto& t : *ties) if (t.first >= 0 && t.second >= 0 && need[(size_t)t.second]) need[(size_t)t.first] = 1;
        more = was != need;
    }
    return need;
}
static bool dtlBefore(BusGraph* g, const DtlAt& a, const DtlAt& b) {   // a's sound reaches b
    if (a.node == b.node) return a.slot < b.slot;
    return b.node < 0 || (a.node >= 0 && dtlFeeds(g, b.node)[(size_t)a.node]);
}
static std::string dtlSig(BusGraph* g, const DtlAt& at, const SceneDoc& doc, const JValue& lanes) {
    if (!doc.head || doc.nodes.size() != g->nodes.size()) return "";
    std::string o = "1|" + jnum(g->sr) + "|";
    auto front = [&](const JValue& fx, const std::vector<int>& map) { for (size_t k = 0; k < fx.a.size() && k < map.size() && map[k] != at.slot; k++) { stSig(fx.a[k], o); o += ';'; } };
    auto node = [&](int i) {
        const JValue& J = *doc.nodes[(size_t)i]; const bool own = i == at.node;
        for (auto& kv : J.o) { const std::string& k = kv.first;
            if (k == "name" || (own && (k == "vol" || k == "pan" || k == "panl" || k == "panr" || k == "nudgeUs" || k == "id"))) continue;
            o += k; o += '='; if (own && k == "fx") front(kv.second, g->nodes[(size_t)i].fxMap); else stSig(kv.second, o); }
        frzFiles(J, doc.dir, o); o += '|';
    };
    const std::string me = at.node < 0 ? "@master" : g->nodes[(size_t)at.node].id;
    auto lane = [&](const JValue& e) {   // what moves by automation in front of the device; its own lanes and those behind it do not count
        const std::string& k = e["k"].str(); if (e["n"].str() != me) return at.node < 0 || !dtlAlone(g->nodes[(size_t)at.node]);
        if (k == "inst" || (k == "gain" && at.node < 0) || (k == "send" && at.node >= 0)) return true;
        if (k != "fx") return false;
        const int s = fxSlot(g, at.node, e["d"].str(), (int)e["i"].num(-1)); return s >= 0 && s < at.slot;
    };
    const bool alone = at.node >= 0 && dtlAlone(g->nodes[(size_t)at.node]);
    for (auto& kv : doc.head->o) { const std::string& k = kv.first;
        if (k == "nodes" || k == "inputs" || k == "master" || k == "masterFx" || k == "masterBmono" || k == "nudgeLeadUs" || k == "frames" || k == "sigs" || k == "seed") continue;
        o += k; o += '='; stSig(kv.second, o); }
    for (auto& e : lanes.a) if (lane(e)) { stSig(e, o); o += ';'; }
    if (alone) node(at.node);
    else {
        for (size_t i = 0; i < doc.nodes.size(); i++) node((int)i);
        stSig((*doc.head)["inputs"], o);
        if (at.node < 0) { o += "|m="; stSig((*doc.head)["master"], o); stSig((*doc.head)["masterBmono"], o); front((*doc.head)["masterFx"], g->masterFxMap); }
    }
    uint64_t a = 1469598103934665603ULL, b = 0x9E3779B97F4A7C15ULL;
    for (unsigned char c : o) { a = (a ^ c) * 1099511628211ULL; b = (b + c) * 0xD6E8FEB86659FD93ULL; b ^= b >> 32; }
    char h[40]; snprintf(h, sizeof h, "%016llx%016llx", (unsigned long long)a, (unsigned long long)b); return h;
}
static JValue dtlLanes(const std::string& autoText) { JValue a; std::string err; if (!autoText.empty()) parseJson(autoText, a, err); return a; }

// ---- the render thread: the seconds that the dials as they stand do not have yet, the ones at the playhead first
struct DtlWork {
    std::thread th; std::mutex m; std::condition_variable cv; bool run = false, poke = false; std::atomic<bool> stop{false};
    std::vector<std::shared_ptr<al::detail::Store>> stores() {
        std::vector<std::shared_ptr<al::detail::Store>> o; auto& g = al::detail::registry(); std::lock_guard<std::mutex> l(g.m);
        for (auto& kv : g.by) if (auto s = kv.second.lock()) o.push_back(std::move(s));
        return o;
    }
    bool step() {   // one render; false: nothing to do
        for (int pass = 0; pass < 2; pass++) for (auto& s : stores()) {   // first the second under every playhead, then the rest
            const auto t = s->playing(); if (!t) continue;
            uint32_t gen = 0; const al::detail::Dials d = s->dials(gen); const int64_t at = s->place.load(std::memory_order_relaxed); size_t a = 0, b = 0;
            if (!al::detail::Store::next(*t, gen, at, 8, a, b)) continue;
            if (!pass && (at < 0 || (size_t)(at / t->len) + 1 < a || (size_t)(at / t->len) > a)) continue;
            t->render(a, b, d, gen, [&] { return !stop.load(std::memory_order_relaxed) && s->now.load() == t.get(); }); return true;
        }
        return false;
    }
    void wake() {
        std::lock_guard<std::mutex> l(m); poke = true;
        if (!run) { run = true; stop = false; th = std::thread([this] {
            NodeFloatState fp;
            while (true) {
                { std::unique_lock<std::mutex> l(m); cv.wait(l, [&] { return poke || !run; }); if (!run) return; poke = false; }
                while (!stop.load() && step()) {}
            } }); }
        cv.notify_one();
    }
    void end() { stop = true; { std::lock_guard<std::mutex> l(m); run = false; } cv.notify_one(); if (th.joinable()) th.join(); }
};
static DtlWork DTLW;
// the meter thread, 60 times a second (20 while the engine rests): a dial moved, or the playhead stands somewhere else
static void dtlTick() {
    static uint64_t was = 0; uint64_t now = 0; bool any = false;
    { auto& g = al::detail::registry(); std::lock_guard<std::mutex> l(g.m); for (auto& kv : g.by) if (auto s = kv.second.lock()) { any = true; now = now * 1000003 + s->wantGen.load(std::memory_order_acquire); } }
    if (any && now != was) { was = now; DTLW.wake(); }
}

// ---- what is heard always fits the song: after every new scene, every new automation and every value on its way (command thread)
static std::atomic<uint64_t> dtlEpoch{0};
static void valsMoved();   // parts/slots.inc
static void dtlNow() {
    BusGraph* g = E.graph; const std::vector<DtlAt> v = dtlAll(g); if (v.empty()) return;
    dtlEpoch.fetch_add(1); const JValue lanes = dtlLanes(E.autoText); bool put = false;
    std::vector<std::string> sigs; for (auto& a : v) sigs.push_back(E.pgOn ? std::string() : dtlSig(g, a, E.doc, lanes));   // a dial may move meanwhile: it does not wait for this
    std::unique_lock<std::mutex> vl(valM);
    for (size_t i = 0; i < v.size(); i++) {
        const DtlAt& a = v[i]; const std::string& sig = sigs[i]; std::shared_ptr<al::detail::Take> t, w;
        { std::lock_guard<std::mutex> l(a.dev->st->m); t = a.dev->st->take; w = a.dev->st->was; }
        if (t && t->rec->sig == sig) continue;
        const bool back = w && !sig.empty() && w->rec->sig == sig; a.dev->st->put(back ? w : nullptr); put |= back;
    }
    valsMoved(); vl.unlock();   // the dials that this scene does not have yet
    if (put) DTLW.wake();
}
static void dtlMoved(int node, int kind, int slot) {   // valM held, any thread but an audio one
    BusGraph* g = E.graph; if (al::detail::registry().none()) return;
    for (auto& a : dtlAll(g)) {
        if (node == a.node ? !(kind == PK_INST || (kind == PK_FX && slot < a.slot) || (node < 0 && kind == PK_MASTER) || kind == PK_SEND) : node < 0 || (a.node >= 0 && dtlAlone(g->nodes[(size_t)a.node]))) continue;
        dtlEpoch.fetch_add(1); a.dev->st->put(nullptr);
    }
}

// ---- recording: the song from its first frame, with an ear in the Detail devices of `at` (each writes into its Rec)
// "" = made; else why not
static std::string dtlRecord(BusGraph* G, Eng::AutoSet* AS, const std::vector<DtlAt>& at, std::vector<std::shared_ptr<al::detail::Rec>>& out, size_t maxFrames, al::NodePool* pool, int threads, bool& cancelled) {
    al::npsg::quiet() = true;
    const size_t N = G->nodes.size(); std::vector<uint8_t> need(N, 0); const long late = G->sourceDelay(), more = (long)(20 * G->sr); long end = 0;
    for (auto& a : at) { const auto f = dtlFeeds(G, a.node, &AS->ties); for (size_t i = 0; i < N; i++) need[i] |= f[i]; }
    for (size_t i = 0; i < N; i++) if (need[i]) {
        const BusNode& n = G->nodes[i]; for (auto& e : n.notes) end = std::max(end, e.frame + std::max(0L, e.len)); for (auto& c : n.aclips) end = std::max(end, c.at + c.len);
        if (n.hasSrc) end = std::max(end, (long)n.srcL.size());
    }
    if (end <= 0) return "no clips";
    if ((size_t)(end + more) * at.size() > maxFrames) return "too long";
    G->unheard.clear(); if (std::count(need.begin(), need.end(), 0)) { G->unheard.assign(N, 0); for (size_t i = 0; i < N; i++) G->unheard[i] = !need[i]; }
    out.clear(); for (auto& a : at) { auto r = std::make_shared<al::detail::Rec>(); r->rate = G->sr; r->L.assign((size_t)(end + more), 0.f); r->R.assign((size_t)(end + more), 0.f); a.dev->into = r.get(); out.push_back(std::move(r)); }
    const int Q = G->quantum; std::vector<float> qL((size_t)Q), qR((size_t)Q); long done = 0;
    auto quiet = [&](long p) { const long b = std::max(0L, std::min(end + more, p - late)), a = std::max(0L, b - (long)(2 * G->sr)); for (auto& r : out) for (long i = a; i < b; i++) if (std::fabs(r->L[(size_t)i]) > 1e-5f || std::fabs(r->R[(size_t)i]) > 1e-5f) return false; return true; };
    G->seek(0);
    for (long p = 0; p < end + more + late; p += Q) {
        if (E.bounceCancel.load()) { cancelled = true; break; }
        if (p > end + late + (long)(2 * G->sr) && p - done >= (long)G->sr / 2) { done = p; if (quiet(p)) break; }
        applyAutoSet(AS, G, p, false, 0, nullptr, (double)p / G->sr);
        G->renderQuantum((size_t)p, qL.data(), qR.data(), pool, threads);
    }
    for (auto& a : at) a.dev->into = nullptr;
    if (cancelled) return "";
    for (auto& r : out) {
        size_t n = r->L.size(); while (n && std::fabs(r->L[n - 1]) < 3e-6f && std::fabs(r->R[n - 1]) < 3e-6f) n--;
        if (!n) { r->L.clear(); r->R.clear(); continue; }   // silent: no plan, so no render, and the others keep theirs
        r->L.resize(n); r->R.resize(n); r->L.shrink_to_fit(); r->R.shrink_to_fit();
        for (auto* v : {&r->L, &r->R}) for (float& x : *v) if (!std::isfinite(x)) return "not finite";
        const float* in[2] = {r->L.data(), r->R.data()};
        if (!dsp::planDetail(in, 2, n, r->rate, r->plan, [&](float) { return !E.bounceCancel.load(); })) { cancelled = E.bounceCancel.load(); return cancelled ? "" : "it could not be measured"; }
    }
    return "";
}

// ---- an export: every Detail in it gets the whole render first. One copy of the song for each row of devices that stand behind one
// another; the ones whose recording from the playing song still fits need none
struct DtlPass { std::unique_ptr<BusGraph> G; std::unique_ptr<Eng::AutoSet> AS; std::unique_ptr<ParamTable> XT; };
struct DtlJob { std::vector<std::shared_ptr<al::detail::Rec>> rec; std::vector<int> row; int rows = 0; std::vector<DtlPass> pass; };   // by dtlAll's order; row -1: recorded already
static void dtlPlan(DtlJob& j, BusGraph* g, const SceneDoc& doc, const std::string& autoText, bool graph) {
    const auto v = dtlAll(g); j.rec.resize(v.size()); j.row.assign(v.size(), 0); if (v.empty()) return;
    const JValue lanes = dtlLanes(autoText); std::map<std::string, std::shared_ptr<const al::detail::Rec>> have;
    for (auto& s : DTLW.stores()) { std::lock_guard<std::mutex> l(s->m); for (auto& t : {s->take, s->was}) if (t) have[t->rec->sig] = t->rec; }
    for (size_t i = 0; i < v.size(); i++) {
        if (!graph) if (auto it = have.find(dtlSig(g, v[i], doc, lanes)); it != have.end()) { j.rec[i] = std::const_pointer_cast<al::detail::Rec>(it->second); j.row[i] = -1; continue; }
        for (size_t k = 0; k < i; k++) if (j.row[k] >= 0 && dtlBefore(g, v[k], v[i])) j.row[i] = std::max(j.row[i], j.row[k] + 1);
        j.rows = std::max(j.rows, j.row[i] + 1);
    }
}
static std::string dtlOffline(DtlJob& j, BusGraph* G, int threads, bool& cancelled) {
    const auto all = dtlAll(G); if (all.empty() || all.size() != j.rec.size()) return "";
    std::vector<std::shared_ptr<al::detail::Take>> take(all.size());
    auto fill = [&](size_t i) {   // the whole song with this device's dials, on every core
        auto t = std::make_shared<al::detail::Take>(j.rec[i]); uint32_t gen = 0; const al::detail::Dials d = all[i].dev->st->dials(gen);
        std::atomic<size_t> next{0}; std::vector<std::thread> team;
        auto work = [&] { NodeFloatState fp; for (size_t a; (a = next.fetch_add(8)) < t->count;) if (!t->render(a, a + 8, d, gen, [&] { return !E.bounceCancel.load(); })) return; };
        for (int k = 1; k < threads && (size_t)k * 8 < t->count; k++) team.emplace_back(work);
        work(); for (auto& x : team) x.join();
        cancelled |= E.bounceCancel.load(); take[i] = std::move(t);
    };
    auto give = [&](BusGraph* g) { const auto v = dtlAll(g); for (size_t i = 0; i < v.size() && i < take.size(); i++) if (take[i]) v[i].dev->st->put(take[i]); };
    for (size_t i = 0; i < all.size() && !cancelled; i++) if (j.row[i] < 0) fill(i);
    for (int r = 0; r < j.rows && !cancelled; r++) {
        DtlPass& P = j.pass[(size_t)r]; give(P.G.get());
        const auto v = dtlAll(P.G.get()); std::vector<DtlAt> at; std::vector<size_t> who; for (size_t i = 0; i < v.size(); i++) if (j.row[i] == r) { at.push_back(v[i]); who.push_back(i); }
        if (P.XT) { int direct = 0; for (int s : P.XT->used) pvTake(P.XT.get(), P.G.get(), s, 1, direct); }
        std::unique_ptr<al::NodePool> pool; if (threads > 1 && P.G->nodes.size() > 1) { al::NodePool::Hooks h; h.begin = [](int) { al::npsg::quiet() = true; }; pool.reset(new al::NodePool(threads, h)); }
        std::vector<std::shared_ptr<al::detail::Rec>> got; const std::string why = dtlRecord(P.G.get(), P.AS.get(), at, got, (size_t)1 << 31, pool.get(), threads, cancelled);
        pool.reset(); P.G.reset(); P.AS.reset(); P.XT.reset(); if (cancelled) return "";
        if (!why.empty() && why != "no clips") return why;
        for (size_t q = 0; q < who.size(); q++) if (q < got.size() && got[q]->plan.ok()) { j.rec[who[q]] = got[q]; fill(who[q]); }
    }
    if (!cancelled) give(G);
    return "";
}

// ---- the playing song (command thread)
static std::map<std::string, std::string> dtlNo;   // the signatures that cannot be recorded, and why
static std::mutex dtlNoM;
static std::string dtlState() {
    BusGraph* g = E.graph; std::string o = "\"ok\":true,\"devices\":["; const auto v = dtlAll(g); const JValue lanes = v.empty() ? JValue() : dtlLanes(E.autoText);
    for (size_t i = 0; i < v.size(); i++) {
        auto& s = *v[i].dev->st; const auto t = s.playing(); uint32_t gen = 0; s.dials(gen); size_t n = 0; if (t) for (size_t k = 0; k < t->count; k++) { al::detail::Readers::In in(t->in); n += t->genOf(k) == gen; }
        std::string why; if (E.pgOn) why = "modulated"; else if (!t) { std::lock_guard<std::mutex> l(dtlNoM); auto it = dtlNo.find(dtlSig(g, v[i], E.doc, lanes)); if (it != dtlNo.end()) why = it->second; }
        o += std::string(i ? "," : "") + "{\"id\":" + jstr(v[i].id) + ",\"node\":" + jstr(v[i].node < 0 ? "@master" : g->nodes[(size_t)v[i].node].id) + ",\"recorded\":" + tf((bool)t) + ",\"ready\":" + jnum(t && t->count ? std::floor((double)n / (double)t->count * 1000) / 1000 : 0) +
             ",\"seconds\":" + jnum(t ? std::round((double)t->rec->frames() / t->rec->rate * 1000) / 1000 : 0) + ",\"place\":" + jnum(std::round((double)s.place.load() / g->sr * 1000) / 1000) + ",\"why\":" + jstr(why) + "}";
    }
    return o + "]";
}
static std::string detailCmd(const Msg& m, const std::string& re) {
    if (m.flag("state")) return dtlState();
    BusGraph* g = E.graph; const std::string busy = "\"ok\":true,\"busy\":true", idle = "\"ok\":true,\"idle\":true";
    if (!g || !E.doc.head || E.doc.nodes.size() != g->nodes.size() || E.source.load() != 4 || E.lvOn.load()) return busy;
    if (E.playing.load() || E.recRun.load() || E.bouncing.load() || steadyNs() - E.liveLastNs.load() < 1000000000LL) return busy;
    if (E.pgOn) return idle;
    const uint64_t epoch = dtlEpoch.load();   // before the look at what moved: a dial from here on makes this recording void
    std::vector<uint8_t> marks; { std::lock_guard<std::mutex> l(valM); marks = E.dirty; }
    const auto v = dtlAll(g); if (v.empty()) return idle;
    const JValue lanes = dtlLanes(E.autoText); std::vector<std::string> sig(v.size()); std::vector<size_t> now; bool waits = false, dirty = false; size_t held = 0;
    std::vector<uint8_t> miss(v.size(), 0);
    auto off = [&](const DtlAt& a) {   // switched off by hand: it is recorded when it is on again
        const JValue& fx = a.node < 0 ? (*E.doc.head)["masterFx"] : (*E.doc.nodes[(size_t)a.node])["fx"]; const std::vector<int>& map = a.node < 0 ? g->masterFxMap : g->nodes[(size_t)a.node].fxMap;
        for (size_t k = 0; k < fx.a.size() && k < map.size(); k++) if (map[k] == a.slot) return fx.a[k]["on"].t == JValue::Bool && !fx.a[k]["on"].b;
        return false;
    };
    for (size_t i = 0; i < v.size(); i++) {
        if (off(v[i])) continue;
        const auto t = v[i].dev->st->playing(); if (t) { held += t->bytes(); continue; }
        sig[i] = dtlSig(g, v[i], E.doc, lanes); miss[i] = 1; { std::lock_guard<std::mutex> l(dtlNoM); if (dtlNo.count(sig[i])) continue; }
        bool first = true;
        for (size_t k = 0; k < i; k++) if (dtlBefore(g, v[k], v[i])) {
            if (miss[k]) { std::lock_guard<std::mutex> l(dtlNoM); if (!dtlNo.count(sig[k])) first = false; continue; }
            const auto u = v[k].dev->st->playing(); uint32_t gen = 0; v[k].dev->st->dials(gen);
            if (u) { al::detail::Readers::In in(u->in); for (size_t c = 0; c < u->count; c++) if (u->genOf(c) != gen) { first = false; waits = true; break; } }
        }
        if (!first) continue;
        // values that the scene does not have: on the way to this device, or its own
        const auto need = dtlFeeds(g, v[i].node); bool d = v[i].node < 0 && marks.size() && marks.back(); for (size_t k = 0; k < need.size() && k < marks.size(); k++) d |= need[k] && marks[k];
        if (d) { dirty = true; continue; }
        now.push_back(i);
    }
    if (now.empty()) return dirty ? "\"ok\":true,\"dirty\":true" : waits ? busy : idle;
    auto G = std::make_shared<BusGraph>(); size_t frames = 0; std::string err, miss2; std::vector<std::string> skipped;
    SceneOpts o; o.lenient = true; o.sr = g->sr; o.quantum = g->quantum; o.skipped = &skipped; o.cache = &E.audioCache;
    if (!loadScene(E.doc, *G, frames, {}, err, o)) return "\"ok\":false,\"error\":" + jstr(err);
    std::shared_ptr<Eng::AutoSet> AS(resolveAuto(E.autoText, G.get(), miss2, err, nullptr)); if (!AS) return "\"ok\":false,\"error\":" + jstr(err); AS->offline = true;
    const auto w2 = dtlAll(G.get()); std::vector<DtlAt> w(v.size());   // the same devices there; one that is off is missing
    for (size_t i = 0; i < v.size(); i++) for (auto& x : w2) if (x.id == v[i].id && x.node == v[i].node) w[i] = x;
    for (size_t i : now) if (!w[i].dev) return idle;
    std::vector<DtlAt> at; std::vector<std::string> sg; std::vector<std::shared_ptr<al::detail::Store>> to;
    for (size_t i = 0; i < v.size(); i++) if (auto t = v[i].dev->st->playing(); t && w[i].dev) w[i].dev->st->put(t);   // the ones in front play as they are heard
    for (size_t i : now) { at.push_back(w[i]); sg.push_back(sig[i]); to.push_back(v[i].dev->st); }
    bool plug = false; for (auto& nd : G->nodes) plug |= nd.plug; if (al::Chain* c = G->masterChain.get()) for (size_t k = 0; k < c->size(); k++) plug |= c->slot(k).type == "vst3";
    const double maxMB = m.num("maxMB", 1024); const size_t room = (size_t)std::max(0.0, maxMB * 1048576.0 - (double)held) / (4 * sizeof(float));
    if (E.bounceThread.joinable()) E.bounceThread.join();
    E.bounceAlone = false; E.bounceShares = plug; E.bounceBg = true; E.bounceCancel = false; E.bouncing = true;
    E.bounceThread = std::thread([=]() mutable {
        al::aj::lowPriority(); const auto t0 = std::chrono::steady_clock::now(); bool cancelled = false; int made = 0;
        std::vector<std::shared_ptr<al::detail::Rec>> rec; const std::string why = dtlRecord(G.get(), AS.get(), at, rec, room, nullptr, 1, cancelled);
        at.clear(); G.reset(); AS.reset();
        if (!cancelled) for (size_t i = 0; i < sg.size(); i++) {
            if (i >= rec.size() || !rec[i]->plan.ok()) { std::lock_guard<std::mutex> l(dtlNoM); dtlNo[sg[i]] = why.empty() ? "silent" : why; continue; }
            rec[i]->sig = sg[i]; auto t = std::make_shared<al::detail::Take>(rec[i]);
            std::lock_guard<std::mutex> l(valM);
            if (dtlEpoch.load() == epoch) { to[i]->put(t); made++; }   // an edit in between waits for this thread (bounceYield) and looks again (dtlNow)
        }
        to.clear(); E.bouncing = false; if (made) DTLW.wake();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (cancelled) say(re + "\"ok\":true,\"cancelled\":true}");
        else say(re + "\"ok\":true,\"made\":" + std::to_string(made) + ",\"why\":" + jstr(why) + ",\"ms\":" + jnum(std::round(ms)) + "}");
    });
    return "";   // answered by the thread
}
// ---- end Detail inside the song ----
