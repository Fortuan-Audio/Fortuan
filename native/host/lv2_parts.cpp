// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// See lv2_parts.h.
#include "lv2_parts.h"
#include "lv2/atom/util.h"
#include "lv2/buf-size/buf-size.h"
#include "lv2/midi/midi.h"
#include "lv2/parameters/parameters.h"
#include "lv2/patch/patch.h"
#include "lv2/presets/presets.h"
#include "lv2/time/time.h"
#include "lv2/ui/ui.h"
#include <algorithm>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <dispatch/dispatch.h>
#include <unistd.h>
#else
#include <cerrno>
#include <semaphore.h>
#include <unistd.h>
#endif

namespace al::lv2 {
namespace fs = std::filesystem;

// ---- addresses
namespace {
struct Uris { std::mutex m; std::unordered_map<std::string, LV2_URID> ids; std::deque<std::string> names; };
Uris& uris() { static Uris* u = new Uris; return *u; }   // stays: plug-ins may outlive main()
}
LV2_URID mapUri(const char* uri) {
    if (!uri) return 0;
    Uris& u = uris(); std::lock_guard<std::mutex> g(u.m);
    const auto i = u.ids.find(uri); if (i != u.ids.end()) return i->second;
    u.names.emplace_back(uri);
    return u.ids[u.names.back()] = (LV2_URID)u.names.size();
}
const char* unmapUri(LV2_URID id) { Uris& u = uris(); std::lock_guard<std::mutex> g(u.m); return id && id <= u.names.size() ? u.names[id - 1].c_str() : nullptr; }
LV2_URID_Map gMap{nullptr, [](LV2_URID_Map_Handle, const char* s) { return mapUri(s); }};
LV2_URID_Unmap gUnmap{nullptr, [](LV2_URID_Unmap_Handle, LV2_URID id) { return unmapUri(id); }};

const Ids& Ids::get() {
    static const Ids* all = [] {
        Ids* i = new Ids;
#define M(n, u) i->n = mapUri(u)
        M(Bool, LV2_ATOM__Bool); M(Chunk, LV2_ATOM__Chunk); M(Double, LV2_ATOM__Double); M(Float, LV2_ATOM__Float); M(Int, LV2_ATOM__Int); M(Long, LV2_ATOM__Long); M(Literal, LV2_ATOM__Literal);
        M(Object, LV2_ATOM__Object); M(Blank, LV2_ATOM__Blank); M(Path, LV2_ATOM__Path); M(Property, LV2_ATOM__Property); M(Resource, LV2_ATOM__Resource); M(Sequence, LV2_ATOM__Sequence);
        M(String, LV2_ATOM__String); M(Tuple, LV2_ATOM__Tuple); M(Uri, LV2_ATOM__URI); M(Urid, LV2_ATOM__URID); M(Vector, LV2_ATOM__Vector); M(eventTransfer, LV2_ATOM__eventTransfer);
        M(atomTransfer, LV2_ATOM__atomTransfer); M(frameTime, LV2_ATOM__frameTime); M(floatProtocol, LV2_UI__floatProtocol); M(midi, LV2_MIDI__MidiEvent);
        M(patchSet, LV2_PATCH__Set); M(patchGet, LV2_PATCH__Get); M(patchPut, LV2_PATCH__Put); M(patchProperty, LV2_PATCH__property); M(patchValue, LV2_PATCH__value); M(patchBody, LV2_PATCH__body);
        M(stateChanged, LV2_STATE_PREFIX "StateChanged"); M(position, LV2_TIME__Position); M(tFrame, LV2_TIME__frame); M(tSpeed, LV2_TIME__speed); M(tBar, LV2_TIME__bar); M(tBarBeat, LV2_TIME__barBeat);
        M(tBeat, LV2_TIME__beat); M(tBeatUnit, LV2_TIME__beatUnit); M(tBeatsPerBar, LV2_TIME__beatsPerBar); M(tTempo, LV2_TIME__beatsPerMinute); M(sampleRate, LV2_PARAMETERS__sampleRate);
        M(minBlock, LV2_BUF_SIZE__minBlockLength); M(maxBlock, LV2_BUF_SIZE__maxBlockLength); M(nominalBlock, LV2_BUF_SIZE__nominalBlockLength); M(sequenceSize, LV2_BUF_SIZE__sequenceSize);
        M(scaleFactor, LV2_UI__scaleFactor); M(updateRate, LV2_UI__updateRate);
#undef M
        return i;
    }();
    return *all;
}
double numberOf(LV2_URID t, const void* b, uint32_t n, bool& ok) {
    const Ids& i = Ids::get(); ok = true;
    if ((t == i.Int || t == i.Bool) && n >= 4) { int32_t v; memcpy(&v, b, 4); return v; }
    if (t == i.Float && n >= 4) { float v; memcpy(&v, b, 4); return v; }
    if (t == i.Double && n >= 8) { double v; memcpy(&v, b, 8); return v; }
    if (t == i.Long && n >= 8) { int64_t v; memcpy(&v, b, 8); return (double)v; }
    ok = false; return 0;
}

// ---- sleeping
#ifdef _WIN32
Sem::Sem() : s_(CreateSemaphoreW(nullptr, 0, 0x7fffffff, nullptr)) {}
Sem::~Sem() { CloseHandle((HANDLE)s_); }
void Sem::post() { ReleaseSemaphore((HANDLE)s_, 1, nullptr); }
void Sem::wait() { WaitForSingleObject((HANDLE)s_, INFINITE); }
#elif defined(__APPLE__)
Sem::Sem() : s_((void*)dispatch_semaphore_create(0)) {}
Sem::~Sem() { dispatch_release((dispatch_semaphore_t)s_); }
void Sem::post() { dispatch_semaphore_signal((dispatch_semaphore_t)s_); }
void Sem::wait() { dispatch_semaphore_wait((dispatch_semaphore_t)s_, DISPATCH_TIME_FOREVER); }
#else
Sem::Sem() : s_(new sem_t) { sem_init((sem_t*)s_, 0, 0); }
Sem::~Sem() { sem_destroy((sem_t*)s_); delete (sem_t*)s_; }
void Sem::post() { sem_post((sem_t*)s_); }
void Sem::wait() { while (sem_wait((sem_t*)s_) != 0 && errno == EINTR) {} }
#endif

// ---- work
void Worker::start(LV2_Handle h, const LV2_Worker_Interface* i) {
    stop();
    h_ = h; i_ = i; if (!i || !i->work) { i_ = nullptr; return; }
    todo_.size(1 << 16); done_.size(1 << 16); mine_.assign((1 << 16) / 8, 0); theirs_.assign((1 << 16) / 8, 0);
    end_ = false;
    t_ = std::thread([this] { loop(); });
}
void Worker::stop() {
    if (t_.joinable()) { end_ = true; sem_.post(); t_.join(); }
    i_ = nullptr;
}
void Worker::loop() {
    for (;;) {
        sem_.wait();
        if (end_) return;
        uint32_t a, b, n;
        while (!end_ && todo_.get(a, b, n, theirs_.data())) i_->work(h_, respond, this, n, theirs_.data());
    }
}
LV2_Worker_Status Worker::respond(LV2_Worker_Respond_Handle h, uint32_t n, const void* d) { return ((Worker*)h)->done_.put(0, 0, n, d) ? LV2_WORKER_SUCCESS : LV2_WORKER_ERR_NO_SPACE; }
LV2_Worker_Status Worker::ask(uint32_t n, const void* d) {
    if (!i_) return LV2_WORKER_ERR_UNKNOWN;
    if (now && !todo_.any()) return i_->work(h_, respond, this, n, d);
    if (!todo_.put(0, 0, n, d)) return LV2_WORKER_ERR_NO_SPACE;
    sem_.post();
    return LV2_WORKER_SUCCESS;
}
void Worker::answers() {
    if (!i_) return;
    uint32_t a, b, n;
    const size_t upTo = done_.now();
    if (i_->work_response) while (done_.get(a, b, n, mine_.data(), upTo)) i_->work_response(h_, n, mine_.data());
    if (i_->end_run) i_->end_run(h_);
}

// ---- settings
void setBody(Value& v, const void* d, size_t n) { v.size = (uint32_t)n; v.data.assign(n / 8 + 1, 0); if (n) memcpy(v.data.data(), d, n); }

// 'before' are the numbers the atom's own types have: those of the program that wrote it
static bool walkIds(LV2_URID type, void* body, uint32_t size, const std::function<LV2_URID(LV2_URID)>& f, const Ids& k, unsigned depth = 0) {
    if (depth > 200) return false;
    bool ok = true;
    uint8_t* b = (uint8_t*)body;
    const auto change = [&](size_t at) { LV2_URID v; memcpy(&v, b + at, 4); if (v) { v = f(v); memcpy(b + at, &v, 4); } };
    const auto id = [&](size_t at) { LV2_URID v; memcpy(&v, b + at, 4); return v; };
    // an atom (its size, its type, its body) at 'at'; answers where the next begins
    const auto inside = [&](size_t at) -> size_t {
        if (at + 8 > size) return size;
        const uint32_t n = id(at), t = id(at + 4);
        if (n > size - at - 8) return size;
        if (!walkIds(t, b + at + 8, n, f, k, depth + 1)) { ok = false; return size; }
        change(at + 4);
        return at + 8 + (((size_t)n + 7) & ~(size_t)7);
    };
    if (type == k.Urid) { if (size >= 4) change(0); }
    else if (type == k.Literal) { if (size >= 8) { change(0); change(4); } }
    else if (type == k.Vector) {
        if (size < 8) return true;
        const uint32_t each = id(0), t = id(4);
        if (t == k.Urid && each == 4) for (size_t at = 8; at + 4 <= size; at += 4) change(at);
        change(4);
    }
    else if (type == k.Tuple) for (size_t at = 0; at < size;) at = inside(at);
    else if (type == k.Object || type == k.Blank || type == k.Resource) {
        if (size < 8) return true;
        change(0); change(4);
        for (size_t at = 8; at + 16 <= size;) { change(at); change(at + 4); at = inside(at + 8); }
    }
    else if (type == k.Sequence) {
        if (size < 8) return true;
        change(0);
        for (size_t at = 8; at + 16 <= size;) at = inside(at + 8);
    }
    return ok;
}

namespace {
struct Out {
    std::vector<uint8_t> v;
    void raw(const void* d, size_t n) { v.insert(v.end(), (const uint8_t*)d, (const uint8_t*)d + n); }
    void u32(uint32_t x) { raw(&x, 4); }
    void num(double x) { raw(&x, 8); }
    void str(const std::string& s) { u32((uint32_t)s.size()); raw(s.data(), s.size()); }
};
struct In {
    const uint8_t* p; size_t n; bool ok = true;
    const uint8_t* raw(size_t k) { if (k > n) { ok = false; return nullptr; } const uint8_t* q = p; p += k; n -= k; return q; }
    uint32_t u32() { const uint8_t* q = raw(4); uint32_t x = 0; if (q) memcpy(&x, q, 4); return x; }
    double num() { const uint8_t* q = raw(8); double x = 0; if (q) memcpy(&x, q, 8); return x; }
    std::string str() { const uint32_t k = u32(); const uint8_t* q = raw(k); return q ? std::string((const char*)q, k) : std::string(); }
};
// The numbers of addresses only count while this program runs: a list of the addresses goes along.
const std::pair<LV2_URID Ids::*, const char*> kShapes[] = {{&Ids::Urid, LV2_ATOM__URID}, {&Ids::Literal, LV2_ATOM__Literal}, {&Ids::Vector, LV2_ATOM__Vector}, {&Ids::Tuple, LV2_ATOM__Tuple}, {&Ids::Object, LV2_ATOM__Object},
    {&Ids::Blank, LV2_ATOM__Blank}, {&Ids::Resource, LV2_ATOM__Resource}, {&Ids::Sequence, LV2_ATOM__Sequence}};
}  // namespace

std::vector<uint8_t> Settings::pack() const {
    std::set<LV2_URID> used;
    const auto see = [&](LV2_URID id) { used.insert(id); return id; };
    for (const Value& v : values) {
        used.insert(v.key); used.insert(v.type);
        std::vector<uint64_t> copy = v.data;
        if (!walkIds(v.type, copy.data(), v.size, see, Ids::get())) return {};
    }
    used.erase(0);
    Out o; o.raw("ALV2", 4); o.u32(1);
    std::vector<std::pair<LV2_URID, std::string>> names;
    for (LV2_URID id : used) if (const char* s = unmapUri(id)) names.emplace_back(id, s);
    o.u32((uint32_t)names.size()); for (auto& e : names) { o.u32(e.first); o.str(e.second); }
    for (auto* l : {&controls, &params}) { o.u32((uint32_t)l->size()); for (auto& e : *l) { o.str(e.first); o.num(e.second); } }
    o.u32((uint32_t)values.size());
    for (const Value& v : values) { o.u32(v.key); o.u32(v.type); o.u32(v.flags); o.u32(v.size); o.raw(v.body(), v.size); }
    o.u32((uint32_t)files.size()); for (auto& f : files) { o.str(f.first); o.str(f.second); }
    return o.v;
}
bool Settings::unpack(const uint8_t* d, size_t n) {
    In i{d, n};
    const uint8_t* head = i.raw(4); if (!head || memcmp(head, "ALV2", 4) || i.u32() != 1) return false;
    std::map<LV2_URID, LV2_URID> now; Ids shapes{};
    for (uint32_t k = i.u32(); k && i.ok; k--) { const LV2_URID was = i.u32(); const std::string s = i.str(); if (!i.ok) break; now[was] = mapUri(s.c_str()); for (auto& e : kShapes) if (s == e.second) shapes.*e.first = was; }
    for (auto& e : kShapes) if (!(shapes.*e.first)) shapes.*e.first = 0xffffffffu;   // not in it
    for (auto* l : {&controls, &params}) for (uint32_t k = i.u32(); k && i.ok; k--) { std::string s = i.str(); const double v = i.num(); if (i.ok) l->emplace_back(std::move(s), v); }
    const auto to = [&](LV2_URID id) { const auto e = now.find(id); return e == now.end() ? 0u : e->second; };
    for (uint32_t k = i.u32(); k && i.ok; k--) {
        Value v; const LV2_URID key = i.u32(), type = i.u32(); v.flags = i.u32(); const uint32_t size = i.u32();
        const uint8_t* b = i.raw(size); if (!i.ok) break;
        setBody(v, b, size);
        if (!walkIds(type, v.data.data(), size, to, shapes)) return false;
        v.key = to(key); v.type = to(type);
        if (v.key && v.type) values.push_back(std::move(v));
    }
    for (uint32_t k = i.u32(); k && i.ok; k--) { std::string a = i.str(), b = i.str(); if (i.ok) files.emplace_back(std::move(a), std::move(b)); }
    return i.ok;
}

// ---- values written as text
namespace {
std::string base64(const std::string& s) {
    std::string o; uint32_t v = 0; int bits = 0;
    for (char c : s) {
        const int k = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (k < 0) continue;
        v = v << 6 | (uint32_t)k; bits += 6;
        if (bits >= 8) { bits -= 8; o += (char)(v >> bits & 255); }
    }
    return o;
}
void append(std::vector<uint8_t>& o, const Value& v) {   // as an atom, filled up to 8 bytes
    const uint32_t head[2] = {v.size, v.type};
    o.insert(o.end(), (const uint8_t*)head, (const uint8_t*)head + 8);
    o.insert(o.end(), (const uint8_t*)v.body(), (const uint8_t*)v.body() + v.size);
    while (o.size() % 8) o.push_back(0);
}
template <class T> void plain(Value& v, LV2_URID type, T x) { v.type = type; setBody(v, &x, sizeof x); }
bool member(const std::string& p) { const std::string m = std::string(ttl::kRdf) + "_"; return p.compare(0, m.size(), m) == 0; }
}  // namespace

bool atomOf(const ttl::Graph& g, const ttl::Node& n, Value& o, int depth) {
    const Ids& k = Ids::get();
    if (depth > 20) return false;
    if (n.kind == ttl::Node::Uri) {
        const std::string p = pathOf(n.v);
        if (!p.empty()) { o.type = k.Path; setBody(o, p.c_str(), p.size() + 1); }
        else plain(o, k.Urid, mapUri(n.v.c_str()));
        return true;
    }
    if (n.kind == ttl::Node::Text) {
        double x = 0; const std::string xs = ttl::kXsd; const std::string& t = n.type;
        const auto is = [&](std::initializer_list<const char*> l) { return t.compare(0, xs.size(), xs) == 0 && std::any_of(l.begin(), l.end(), [&](const char* s) { return t.compare(xs.size(), std::string::npos, s) == 0; }); };
        const bool num = ttl::number(n.v, x);
        if (is({"int", "integer", "short", "byte", "nonNegativeInteger", "positiveInteger", "unsignedInt"}) || t == LV2_ATOM__Int) { if (!num) return false; plain(o, k.Int, (int32_t)x); return true; }
        if (is({"long"}) || t == LV2_ATOM__Long) { if (!num) return false; plain(o, k.Long, (int64_t)std::strtoll(n.v.c_str(), nullptr, 10)); return true; }
        if (is({"float"}) || t == LV2_ATOM__Float) { if (!num) return false; plain(o, k.Float, (float)x); return true; }
        if (is({"double", "decimal"}) || t == LV2_ATOM__Double) { if (!num) return false; plain(o, k.Double, x); return true; }
        if (is({"boolean"}) || t == LV2_ATOM__Bool) { plain(o, k.Bool, (int32_t)(n.v == "true" || n.v == "1")); return true; }
        if (is({"base64Binary"})) { const std::string b = base64(n.v); o.type = k.Chunk; setBody(o, b.data(), b.size()); return true; }
        if (t == LV2_MIDI__MidiEvent) {
            std::string b; for (size_t i = 0; i + 1 < n.v.size(); i += 2) b += (char)std::strtol(n.v.substr(i, 2).c_str(), nullptr, 16);
            o.type = k.midi; setBody(o, b.data(), b.size()); return true;
        }
        std::string s = n.v;
        if (t == LV2_ATOM__Path) { o.type = k.Path; if (const std::string p = pathOf(s); !p.empty()) s = p; }
        else o.type = t.empty() || is({"string"}) ? k.String : mapUri(t.c_str());
        setBody(o, s.c_str(), s.size() + 1);
        return true;
    }
    const ttl::Props* p = n.kind == ttl::Node::Blank ? g.of(n.v) : nullptr;
    if (!p) return false;
    const std::string type = std::string(ttl::kRdf) + "type", value = std::string(ttl::kRdf) + "value";
    const bool vec = g.isA(n.v, LV2_ATOM__Vector), tup = g.isA(n.v, LV2_ATOM__Tuple);
    const ttl::Node inner = g.one(n.v, value);
    if (vec || tup || std::any_of(p->begin(), p->end(), [](auto& e) { return member(e.first); })) {
        const ttl::Props* l = (vec || tup) && inner ? g.of(inner.v) : p;
        std::vector<uint8_t> b; uint32_t each = 0; LV2_URID kind = 0;
        const std::string child = g.one(n.v, LV2_ATOM__childType).v;
        if (vec) b.resize(8);
        if (l) for (auto& e : *l) {
            if (!member(e.first)) continue;
            Value v; ttl::Node c = e.second; if (vec && !child.empty() && c.kind == ttl::Node::Text) c.type = child;
            if (!atomOf(g, c, v, depth + 1)) return false;
            if (!vec) { append(b, v); continue; }
            if (kind && (v.type != kind || v.size != each)) return false;
            kind = v.type; each = v.size; b.insert(b.end(), (const uint8_t*)v.body(), (const uint8_t*)v.body() + v.size);
        }
        if (vec) { if (!kind) kind = mapUri(child.c_str()); memcpy(&b[0], &each, 4); memcpy(&b[4], &kind, 4); }
        o.type = vec ? k.Vector : k.Tuple; setBody(o, b.data(), b.size());
        return true;
    }
    if (inner) { ttl::Node c = inner; if (c.kind == ttl::Node::Text) c.type = g.one(n.v, type).v; return atomOf(g, c, o, depth + 1); }   // [ a atom:Path ; rdf:value "..." ]
    std::vector<uint8_t> b(8);
    if (const ttl::Node t = g.one(n.v, type)) { const LV2_URID id = mapUri(t.v.c_str()); memcpy(&b[4], &id, 4); }
    for (auto& e : *p) {
        Value v; if (e.first == type || !atomOf(g, e.second, v, depth + 1)) continue;
        const LV2_URID head[2] = {mapUri(e.first.c_str()), 0};
        b.insert(b.end(), (const uint8_t*)head, (const uint8_t*)head + 8); append(b, v);
    }
    o.type = k.Object; setBody(o, b.data(), b.size());
    return true;
}
void settingsOf(const ttl::Graph& g, const std::string& s, Settings& o) {
    for (const ttl::Node& p : g.get(s, LV2_CORE__port)) {
        double v; const std::string sym = g.text(p.v, LV2_CORE__symbol);
        if (!sym.empty() && (g.num(p.v, LV2_PRESETS__value, v) || g.num(p.v, LV2_CORE__default, v))) o.controls.emplace_back(sym, v);
    }
    for (const ttl::Node& st : g.get(s, LV2_STATE__state)) if (const ttl::Props* p = g.of(st.v)) for (auto& e : *p) {
        Value v; if (e.first == std::string(ttl::kRdf) + "type" || !atomOf(g, e.second, v)) continue;
        v.key = mapUri(e.first.c_str()); v.flags = LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE;
        o.values.push_back(std::move(v));
    }
}

// ---- files
char* copyText(const std::string& s) { char* p = (char*)malloc(s.size() + 1); if (p) memcpy(p, s.c_str(), s.size() + 1); return p; }
namespace {
const char kFile[] = "fortuan-file:", kBundle[] = "fortuan-bundle:";
bool within(const std::string& path, const std::string& dir) { return !dir.empty() && path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0; }
bool plainName(const std::string& rel) {   // stays inside the folder, whatever a song says
    const fs::path p = fs::u8path(rel);
    return !rel.empty() && p.is_relative() && !p.has_root_name() && std::none_of(p.begin(), p.end(), [](const fs::path& x) { return x == ".."; });
}
std::string slashes(std::string s) { for (char& c : s) if (c == '\\') c = '/'; return s; }
}  // namespace
Files::~Files() { std::error_code ec; if (!dir_.empty()) fs::remove_all(fs::u8path(dir_), ec); }
std::string Files::dir() {
    if (!dir_.empty()) return dir_;
    static std::atomic<int> n{0}; std::error_code ec;
#ifdef _WIN32
    const unsigned long me = GetCurrentProcessId();
#else
    const long me = (long)getpid();
#endif
    fs::path p;
    for (int i = 0; i < 100; i++) {
        p = fs::temp_directory_path(ec) / ("fortuan-lv2-" + std::to_string(me) + "-" + std::to_string(++n));
        if (fs::create_directory(p, ec)) break;   // (false when it is there already)
    }
    fs::permissions(p, fs::perms::owner_all, ec);
    return dir_ = (p / "").u8string();
}
std::string Files::make(const std::string& rel) {
    if (!plainName(rel)) return dir() + "file";
    const fs::path p = fs::u8path(dir()) / fs::u8path(rel); std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    return p.u8string();
}
std::string Files::shorten(const std::string& p) const {
    if (within(p, dir_)) return kFile + slashes(p.substr(dir_.size()));
    if (within(p, bundle)) return kBundle + slashes(p.substr(bundle.size()));
    return p;
}
std::string Files::full(const std::string& n) {
    if (n.compare(0, sizeof kFile - 1, kFile) == 0) return make(n.substr(sizeof kFile - 1));
    if (n.compare(0, sizeof kBundle - 1, kBundle) == 0) return (fs::u8path(bundle) / fs::u8path(n.substr(sizeof kBundle - 1))).u8string();
    return n;
}
bool Files::take(Settings& s) const {
    if (dir_.empty()) return true;
    std::error_code ec; const fs::path d = fs::u8path(dir_); uintmax_t sum = 0;
    for (fs::recursive_directory_iterator i(d, ec), end; !ec && i != end; i.increment(ec)) if (i->is_regular_file(ec)) sum += i->file_size(ec);
    if (sum > (256u << 20)) return false;   // all of them or none: a part of them would take the place of the whole in the song
    for (fs::recursive_directory_iterator i(d, ec), end; !ec && i != end; i.increment(ec)) {
        if (!i->is_regular_file(ec)) continue;
        std::ifstream f(i->path(), std::ios::binary); std::ostringstream o; o << f.rdbuf();
        s.files.emplace_back(slashes(i->path().u8string().substr(dir_.size())), o.str());
    }
    return true;
}
void Files::put(const Settings& s) { for (auto& f : s.files) if (plainName(f.first)) { std::ofstream o(fs::u8path(make(f.first)), std::ios::binary | std::ios::trunc); o.write(f.second.data(), (std::streamsize)f.second.size()); } }
}  // namespace al::lv2
