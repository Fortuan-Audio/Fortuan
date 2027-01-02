// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: reads a Cubase project (see cpr_read.h). The file is "RIF2 NUND": named sections holding a tree of
// objects with their class names, and lists of named values. Numbers are big endian, times are ticks of 480 a beat,
// what an audio event measures in its file is samples at the project's rate. The layout was learned by comparing files
// Cubase 15 saved, with the public notes of cprlib (github.com/tphzz/cprlib, MIT) for the places of the fields.
#include "imports/cpr_read.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

#include "imports/sound_find.h"

namespace fs = std::filesystem;

namespace fn::imports {
namespace {

constexpr double kPpq = 480;
constexpr size_t kMany = 200000;  // no list of a real project is longer: a damaged file ends here

std::string U(const fs::path& p) { const auto s = p.generic_u8string(); return std::string(s.begin(), s.end()); }

struct Bytes {
  const std::string& d;
  bool has(size_t p, size_t n) const { return p <= d.size() && n <= d.size() - p; }
  uint64_t be(size_t p, int n) const {
    if (!has(p, (size_t)n)) return 0;
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v = v << 8 | (uint8_t)d[p + i];
    return v;
  }
  uint8_t u8(size_t p) const { return (uint8_t)be(p, 1); }
  uint16_t u16(size_t p) const { return (uint16_t)be(p, 2); }
  uint32_t u32(size_t p) const { return (uint32_t)be(p, 4); }
  uint64_t u64(size_t p) const { return be(p, 8); }
  double f64(size_t p) const { const uint64_t v = u64(p); double x; std::memcpy(&x, &v, 8); return std::isfinite(x) ? std::clamp(x, -1e12, 1e12) : 0; }
  float f32(size_t p) const { const uint32_t v = u32(p); float x; std::memcpy(&x, &v, 4); return std::isfinite(x) ? x : 0.f; }
  // u32 length, then the text with its end and sometimes a byte order mark
  bool str(size_t& p, size_t end, std::string& out) const {
    if (p + 4 > end || !has(p, 4)) return false;
    const uint32_t n = u32(p);
    if (n > end - p - 4 || n > 4096) return false;
    out = d.substr(p + 4, n);
    out = out.substr(0, out.find('\0'));
    p += 4 + n;
    return true;
  }
};

struct Obj {
  std::string cls;
  size_t head = 0, at = 0, end = 0;  // the header, the payload, after it
  explicit operator bool() const { return end != 0; }
};

struct Value;
using Bag = std::map<std::string, Value>;
struct Value {
  int64_t i = 0;
  double f = 0;
  std::string s;               // a text, or raw bytes
  Bag obj;
  std::vector<Bag> list;
  const Value* at(const char* k) const { const auto it = obj.find(k); return it == obj.end() ? nullptr : &it->second; }
  double num() const { return f != 0 ? f : (double)i; }
};
const Value* in(const Bag& b, const char* k) { const auto it = b.find(k); return it == b.end() ? nullptr : &it->second; }

struct Cpr {
  const Bytes b;
  size_t from, to;  // the section of the arrangement
  std::map<uint64_t, std::string> classes;  // a class's place in the section -> its name

  // an object's header at p: a chain of class definitions, or a reference to one, then the size
  Obj obj(size_t p, size_t end) {
    Obj o;
    if (p < from || end > to || p + 16 > end) return o;
    size_t q = p;
    if (b.u32(p) == 0xffffffffu) {
      for (int chain = 0; chain < 12; ++chain) {
        if (q + 12 > end || b.u32(q) != 0xffffffffu) return Obj{};
        const uint32_t kind = b.u32(q + 4);
        if (kind != 0xfffffffeu && kind != 0xffffffffu) return Obj{};
        const size_t def = q;
        q += 8;
        const uint32_t n = b.u32(q);
        if (n < 2 || n > 128 || q + 4 + n + 2 > end || b.u8(q + 3 + n) != 0) return Obj{};
        const std::string name = b.d.substr(q + 4, n - 1);
        for (char c : name) if ((uint8_t)c < 32 || (uint8_t)c > 126) return Obj{};
        classes[def - from] = name;
        q += 4 + n + 2;
        if (kind == 0xffffffffu) { o.cls = name; break; }
      }
      if (o.cls.empty() || q + 8 > end) return Obj{};
    } else {
      if (!(b.u32(p) & 0x80000000u)) return o;
      const auto it = classes.find(b.u64(p) & 0x7fffffffffffffffull);
      if (it == classes.end()) return o;
      o.cls = it->second;
      q = p + 8;
    }
    const uint64_t size = b.u64(q);
    if (size > end - q - 8) return Obj{};
    o.head = p;
    o.at = q + 8;
    o.end = q + 8 + size;
    return o;
  }
  // past an object, or past the 8 bytes that point back at one
  size_t skip(size_t p, size_t end) {
    if (Obj o = obj(p, end)) return o.end;
    return p + 8 <= end && !(b.u32(p) & 0x80000000u) ? p + 8 : 0;
  }
  // every class definition first: a reference may point at one in a part nobody walks
  void learn() {
    static const char mark[] = "\xff\xff\xff\xff\xff\xff\xff";
    for (size_t p = b.d.find(mark, from, 7); p != std::string::npos && p < to; p = b.d.find(mark, p + 1, 7)) obj(p, to);
  }
  // the first object of a class inside a span
  Obj first(const char* cls, size_t p, size_t end) {
    for (; p + 16 <= end; ++p) {
      const uint8_t c = b.u8(p);
      if (c != 0xff && c != 0x80) continue;
      if (Obj o = obj(p, end); o && o.cls == cls) return o;
    }
    return Obj{};
  }

  // ---- lists of named values ----
  bool value(uint16_t t, size_t& p, size_t end, Value& v, int depth) {
    if (depth > 24) return false;
    if (t == 1 || t == 4) {
      if (p + 8 > end) return false;
      if (t == 1) v.i = (int64_t)b.u64(p); else v.f = b.f64(p);
      p += 8;
      return true;
    }
    if (t == 8) return b.str(p, end, v.s);
    if (t != 2 || p + 6 > end) return false;
    const uint16_t sub = b.u16(p);
    const uint32_t n = b.u32(p + 2);
    p += 6;
    if (n > end - p && sub != 6) return false;
    if (sub == 6) return bag(p, end, n, v.obj, depth + 1);
    if (sub == 5) {
      for (uint32_t i = 0; i < n; ++i) {
        if (p + 4 > end) return false;
        const uint32_t c = b.u32(p);
        p += 4;
        Bag one;
        const bool ok = bag(p, end, c, one, depth + 1);
        v.list.push_back(std::move(one));
        if (!ok) return false;
      }
      return true;
    }
    if (sub == 7) { v.s = b.d.substr(p, n); p += n; return true; }
    if (sub == 2) { if ((uint64_t)n * 8 > end - p) return false; p += (size_t)n * 8; return true; }
    if (sub == 4) { std::string s; for (uint32_t i = 0; i < n; ++i) if (!b.str(p, end, s)) return false; return true; }
    return false;
  }
  bool one(size_t& p, size_t end, Bag& out, int depth) {
    if (p + 4 > end) return false;
    const uint32_t n = b.u32(p);
    if (n < 2 || n > 96 || p + 4 + n + 2 > end || b.u8(p + 3 + n) != 0) return false;
    const std::string name = b.d.substr(p + 4, n - 1);
    p += 4 + n;
    const uint16_t t = b.u16(p);
    p += 2;
    Value v;
    const bool ok = value(t, p, end, v, depth);
    out.emplace(name, std::move(v));  // what was read of a broken one is kept
    return ok;
  }
  bool bag(size_t& p, size_t end, uint32_t n, Bag& out, int depth) {
    if (n > 4096) return false;
    for (uint32_t i = 0; i < n; ++i) if (!one(p, end, out, depth)) return false;
    return true;
  }
};

// Cubase's fader: the number it keeps (0 .. 32768) as a gain, measured 30 Dec 2026
double faderGain(double raw) {
  const double d = raw / 32768;
  if (d <= 0) return 0;
  if (d <= 0.570306) return 0.5 * (d / 0.570306) * (d / 0.570306);
  if (d <= 0.789087) return 0.5 + 0.5 * (d - 0.570306) / (0.789087 - 0.570306);
  return 1 + (d - 0.789087) / (1 - 0.789087);
}
double volumeOf(const Value* vol) {
  if (!vol) return 1;
  if (const Value* db = vol->at("AnchorValue"); db && std::isfinite(db->f)) return db->f <= -200 ? 0 : std::min(4.0, std::pow(10, db->f / 20));
  const Value* raw = vol->at("Value");
  return raw ? faderGain(raw->num()) : 1;
}
bool flag(const Value* v) { return v && v->num() != 0; }
int64_t inner(const Bag& c, const char* k) { const Value* v = in(c, k); const Value* w = v ? v->at("Value") : nullptr; return w ? w->i : 0; }

struct Channel {
  size_t at = 0;
  std::string name;
  Bag v;
  int type = -1;  // 1 audio, 2 group, 4 instrument, 6 effect, 7 input, 8 output
  int64_t uid = 0, out = 0;
};

struct Clip {  // a file in the pool
  std::string name, file, folder;
  double spt = 0;  // samples a tick, when it follows the tempo (musical mode), else 0
};

struct Reader {
  Project& P;
  bool deep;
  Cpr c;
  SoundFinder sounds;
  double rate = 44100;
  std::vector<std::pair<double, double>> tempo;  // beat -> bpm, the first at 0
  std::map<uint64_t, Clip> clips;                // by the place a reference points at
  struct MidiContent { std::string name; std::vector<FNote> notes; std::map<std::string, std::vector<FPt>> ccs; };
  std::map<uint64_t, MidiContent> midiParts;     // shared parts
  std::vector<Channel> channels;
  struct Track { int out = -1; int64_t uid = 0, to = 0; std::vector<std::pair<int64_t, std::pair<double, bool>>> sends; int type = -1; bool system = false; };
  std::vector<Track> extra;  // beside P.tracks
  size_t sendAuto = 0, inParts = 0, warpedClips = 0;
  std::map<std::string, int> channelsOf;  // of each recording found

  double seconds(double beat) const {
    double s = 0, at = 0, bpm = tempo.front().second;
    for (size_t i = 1; i < tempo.size() && tempo[i].first < beat; ++i) { s += (tempo[i].first - at) * 60 / bpm; at = tempo[i].first; bpm = tempo[i].second; }
    return s + (beat - at) * 60 / bpm;
  }
  double beatAt(double sec) const {
    double s = 0, at = 0, bpm = tempo.front().second;
    for (size_t i = 1; i < tempo.size(); ++i) {
      const double next = s + (tempo[i].first - at) * 60 / bpm;
      if (next >= sec) break;
      s = next; at = tempo[i].first; bpm = tempo[i].second;
    }
    return at + (sec - s) * bpm / 60;
  }

  void timeline() {
    if (Obj o = c.first("MTempoTrackEvent", c.from, c.to)) {
      const uint32_t n = c.b.u32(o.at);
      size_t p = o.at + 4;
      if (n <= 10000 && (size_t)n * 22 <= o.end - p) for (uint32_t i = 0; i < n; ++i, p += 22) {
        const double spb = c.b.f32(p), beat = c.b.f64(p + 12) / kPpq;
        if (spb > 0) tempo.push_back({std::max(0.0, beat), std::clamp(60 / spb, 20.0, 999.0)});
      }
      if (tempo.empty()) if (const double bpm = c.b.f32(p); bpm >= 20 && bpm <= 999) tempo.push_back({0, bpm});
    }
    if (tempo.empty()) tempo.push_back({0, 120});
    tempo.front().first = 0;
    for (auto& t : tempo) t.second = std::round(t.second * 1000) / 1000;
    P.bpm = tempo.front().second;
    P.tempoRamp0 = false;
    for (size_t i = 1; i < tempo.size(); ++i) P.tempo.push_back({tempo[i].first, tempo[i].second, false});
    if (Obj o = c.first("MSignatureTrackEvent", c.from, c.to)) {
      const uint32_t n = c.b.u32(o.at);
      size_t p = o.at + 4;
      if (n <= 10000 && (size_t)n * 16 <= o.end - p) for (uint32_t i = 0; i < n; ++i, p += 16) {
        const int num = c.b.u16(p + 4), den = c.b.u16(p + 6);
        if (num < 1 || num > 64 || den < 1 || den > 64) continue;
        if (i == 0) { P.sigN = num; P.sigD = den; }
        else P.sigs.push_back({c.b.u32(p) / kPpq, num, den});
      }
    }
    for (size_t p = c.from; p + 16 < c.to;) {
      Obj o = c.first("MMarkerEvent", p, c.to);
      if (!o) break;
      p = o.end;
      std::string name;
      size_t q = o.at;
      if (!c.b.str(q, o.end, name) || q + 22 > o.end) continue;
      const double at = c.b.f64(q + 6) / kPpq, end = c.b.f64(q + 14) / kPpq;
      if (end > at) { P.loopA = at; P.loopB = end; continue; }  // a cycle marker: the loop's place
      if (at >= 0) P.markers.push_back({at, name, 0});
    }
    std::stable_sort(P.markers.begin(), P.markers.end(), [](const FMarker& a, const FMarker& z) { return a.b < z.b; });
  }

  // the mixer: each channel is a list of named values, found by how it starts
  void mixer() {
    static const std::string anchor("\0\0\0\x05Name\0\0\x02\0\x06\0\0\0\x01\0\0\0\x07String\0\0\x08", 30);
    std::vector<size_t> at;
    for (size_t p = c.b.d.find(anchor, c.from); p != std::string::npos && p < c.to && at.size() < 4096; p = c.b.d.find(anchor, p + 1)) at.push_back(p);
    for (size_t i = 0; i < at.size(); ++i) {
      const size_t end = i + 1 < at.size() ? at[i + 1] : c.to;
      Channel ch;
      ch.at = at[i];
      for (size_t p = at[i]; p + 10 < end;) if (!c.one(p, end, ch.v, 0)) break;
      if (const Value* n = in(ch.v, "Name"); n) if (const Value* s = n->at("String")) ch.name = s->s;
      if (const Value* t = in(ch.v, "Type")) ch.type = (int)t->i;
      if (const Value* o = in(ch.v, "OwnInputBus")) if (const Value* id = o->at("Bus UID")) ch.uid = id->i;
      ch.out = inner(ch.v, "OutputBusValue");
      channels.push_back(std::move(ch));
    }
  }
  const Channel* channelIn(size_t a, size_t z) const {
    for (const Channel& ch : channels) if (ch.at >= a && ch.at < z) return &ch;
    return nullptr;
  }

  // a plug-in in a slot: its VST3 class id is the GUID, its state the two blobs
  bool plugin(const Value* p, FDevice& d) const {
    if (!p) return false;
    const Value* uid = p->at("Plugin UID");
    const Value* guid = uid ? uid->at("GUID") : nullptr;
    if (!guid || guid->s.size() != 32) return false;
    if (const Value* n = p->at("Plugin Name")) d.name = n->s;
    d.kind = "cubase:" + d.name;
    d.plugFormat = "vst3";
    d.plugId = guid->s;
    if (deep) {
      if (const Value* s = p->at("audioComponent")) d.plugState = s->s;
      if (const Value* s = p->at("editController")) d.plugControl = s->s;
    }
    return true;
  }
  void inserts(const Channel& ch, std::vector<FDevice>& out) {
    const Value* folder = in(ch.v, "InsertFolder");
    const Value* slots = folder ? folder->at("Slot") : nullptr;
    if (!slots) return;
    for (const Bag& s : slots->list) {
      FDevice d;
      if (!plugin(in(s, "Plugin"), d)) continue;
      d.on = !flag(folder->at("Bypass")) && !flag(in(s, "Bypass"));
      out.push_back(std::move(d));
    }
  }
  // the instruments rack stands apart from the tracks; its slots are in the tracks' order
  std::vector<FDevice> rack() {
    std::vector<FDevice> out;
    static const std::string mark("Synth Slot\0", 11);
    for (size_t p = c.b.d.find(mark); p != std::string::npos && out.size() < 512; p = c.b.d.find(mark, p + 1)) {
      const size_t stop = std::min(c.b.d.size(), p + 4096);
      const size_t at = c.b.d.find(std::string("\0\0\0\x07Plugin\0\0\x02\0\x06", 15), p);
      if (at == std::string::npos || at >= stop) continue;
      Cpr all{c.b, 0, c.b.d.size(), {}};
      Bag bag;
      size_t q = at;
      all.one(q, c.b.d.size(), bag, 0);
      FDevice d;
      if (plugin(in(bag, "Plugin"), d)) { d.instrument = true; out.push_back(std::move(d)); }
    }
    return out;
  }

  // ---- the pool's files ----
  void fnpath(const Obj& o, std::string& name, std::string& dir) {
    size_t p = o.at;
    std::string s;
    if (!c.b.str(p, o.end, name)) return;
    p += 4;
    for (int i = 0; i < 3; ++i) if (!c.b.str(p, o.end, s)) return;
    p += 6;
    c.b.str(p, o.end, dir);
  }
  uint64_t audioClip(const Obj& o) {
    Clip k;
    size_t p = o.at;
    const uint64_t key = o.at - 8 - c.from;
    auto done = [&] { clips[key] = k; clips[o.head - c.from] = k; return key; };
    if (!c.b.str(p, o.end, k.name)) return done();
    if (o.cls != "PAudioClip") return done();
    // then either how long one sample lasts, or two references (both kinds seen)
    if (const double sample = c.b.f64(p + 4); sample > 1.0 / 800000 && sample < 1.0 / 4000) p += 12;
    else p += 20;
    if (p + 4 > o.end) return done();
    const uint32_t hits = c.b.u32(p);
    p += 4;
    for (uint32_t i = 0; i < hits && i < kMany && p; ++i) p = c.skip(p, o.end);
    if (!p) return done();
    if (Obj fn = c.obj(p, o.end)) { fnpath(fn, k.file, k.folder); p = fn.end; }
    else {  // clips cut from one recording share its path: a reference to it
      if (const uint64_t ref = c.b.u64(p); ref + 8 < c.to - c.from) {
        const size_t at = c.from + ref + 8;
        if (const uint64_t size = c.b.u64(at - 8); size <= std::min<uint64_t>(8192, c.to - at)) fnpath(Obj{"FNPath", at, at, at + size}, k.file, k.folder);
      }
      p = c.skip(p, o.end);
    }
    // warping: its two points say how many samples a tick has
    if (p) if (const size_t w = c.b.d.find(std::string("Warpscale\0", 10), p); w != std::string::npos && w < o.end) {
      if (Obj ws = c.obj(w + 12, o.end)) {
        const uint32_t n = c.b.u32(ws.at);
        if (n >= 2 && n <= 100000 && (size_t)n * 16 <= ws.end - ws.at - 4) {
          const double s0 = c.b.f64(ws.at + 4), t0 = c.b.f64(ws.at + 12), s1 = c.b.f64(ws.at + 4 + (n - 1) * 16), t1 = c.b.f64(ws.at + 12 + (n - 1) * 16);
          if (s1 > s0 && t1 > t0) k.spt = (s1 - s0) / (t1 - t0);
        }
      }
    }
    return done();
  }
  double fadeLength(const Obj& o) {
    const Obj curve = c.obj(o.at, o.end);
    if (!curve || curve.end - curve.at < 20) return 0;
    const uint32_t n = c.b.u32(curve.at);
    const size_t sum = curve.at + 4 + (size_t)n * 16;
    return n <= 4096 && sum + 16 <= curve.end ? std::max(0.0, c.b.f64(sum + 8)) : 0;
  }

  // one audio event: `base` is where its part begins (beats), `lo` / `hi` the part's window
  void audioEvent(const Obj& o, double base, double lo, double hi, bool partMuted, std::vector<FClip>& out) {
    if (o.end - o.at < 34) return;
    const uint16_t flags = c.b.u16(o.at);
    const double pos = c.b.f64(o.at + 2), len = c.b.f64(o.at + 10), off = c.b.f64(o.at + 18);
    if (len <= 0 || off < 0) return;
    size_t p = o.at + 26;
    uint64_t key = 0;
    if (Obj clip = c.obj(p, o.end)) { key = clip.cls == "PAudioClip" ? audioClip(clip) : 0; p = clip.end; }
    else { key = c.b.u64(p); p += 8; }
    auto it = clips.find(key);
    if (it == clips.end() && key + 8 < c.to - c.from) {  // a clip of the pool, which no walk passed: read it where the reference points
      const size_t at = c.from + key + 8;
      if (const uint64_t size = c.b.u64(at - 8); size <= c.to - at) { audioClip(Obj{"PAudioClip", at - 8, at, at + size}); it = clips.find(key); }
    }
    const Clip k = it == clips.end() ? Clip{} : it->second;
    FClip f;
    f.midi = false;
    f.name = k.name;
    f.mute = partMuted || (flags & 2);
    f.fileName = k.file;
    if (deep) f.file = sounds.find(k.folder.empty() ? std::string() : U(fs::u8path(k.folder) / fs::u8path(k.file)), k.file);
    const double start = base + pos / kPpq;
    const double t0 = seconds(start);
    double fadeIn = 0, fadeOut = 0;  // in the event's own unit
    // after the clip: fade in, fade out, the envelope, the event's name, its gain
    if (p + 8 <= o.end) {
      p += 8;
      if (Obj a = c.obj(p, o.end)) { if (a.cls == "MFadeIn") fadeIn = fadeLength(a); p = a.end; } else p = c.skip(p, o.end);
      if (p) { if (Obj a = c.obj(p, o.end)) { if (a.cls == "MFadeOut") fadeOut = fadeLength(a); p = a.end; } else p = c.skip(p, o.end); }
      if (p) p = c.skip(p, o.end);
      std::string name;
      if (p && c.b.str(p, o.end, name)) {
        if (!name.empty()) f.name = name;
        if (p + 8 <= o.end && c.b.u32(p) == 0) if (const float g = c.b.f32(p + 4); g >= 0 && g < 64) f.gain = g;
      }
    }
    // Cubase plays a mono recording 3 dB down on its two sides (measured against its own export)
    if (!f.file.empty()) {
      auto [at, fresh] = channelsOf.insert({f.file, 0});
      if (fresh) at->second = soundInfo(f.file).channels;
      if (at->second == 1) f.gain *= 0.7071067811865476;
    }
    double beats, offBeats;
    if (k.spt > 0) {  // musical mode: the event counts in ticks and the file stretches with the tempo
      beats = len / kPpq;
      offBeats = off / kPpq;
      f.warped = true;
      f.warpMode = "cx";
      const double bpm = k.spt > 0 ? rate * 60 / (k.spt * kPpq) : P.bpm;
      f.warp = {{0, 0}, {60 / bpm * 16, 16}};
      f.fi = fadeIn / kPpq;
      f.fo = fadeOut / kPpq;
      ++warpedClips;
    } else {  // samples: it plays at its own speed
      beats = beatAt(t0 + len / rate) - start;
      offBeats = off / rate * P.bpm / 60;  // not warped: the offset counts seconds of the first tempo
      f.fi = fadeIn > 0 ? beatAt(t0 + fadeIn / rate) - start : 0;
      f.fo = fadeOut > 0 ? start + beats - beatAt(t0 + (len - fadeOut) / rate) : 0;
    }
    const double a = std::max(start, lo), z = std::min(start + beats, hi);
    if (z - a <= 1e-9) return;
    if (a > start + 1e-9) { offBeats += f.warped ? a - start : (seconds(a) - t0) * P.bpm / 60; f.fi = 0; }
    if (z < start + beats - 1e-9) f.fo = 0;
    f.start = a;
    f.len = z - a;
    f.off = offBeats;
    out.push_back(std::move(f));
  }

  // past the names and two references that open a list of events; 0 = not as expected
  size_t listStart(const Obj& o, std::string& name) {
    size_t p = o.at;
    if (!c.b.str(p, o.end, name)) return 0;
    p += 4;
    for (int i = 0; i < 2 && p; ++i) p = c.skip(p, o.end);
    return p && p + 4 <= o.end ? p : 0;
  }

  bool midiContent(size_t p, size_t end, MidiContent& out) {
    Obj part = c.obj(p, end);
    if (!part) {
      const auto it = midiParts.find(p + 8 <= end ? c.b.u64(p) : ~0ull);
      if (it == midiParts.end()) return false;
      out = it->second;
      return true;
    }
    if (part.cls != "MMidiPart") return false;
    size_t q = listStart(part, out.name);
    if (!q || q + 5 > part.end) return false;
    const uint32_t count = c.b.u32(q);
    const uint8_t protos = c.b.u8(q + 4);
    q += 5;
    for (int i = 0; i < protos && q; ++i) q = c.skip(q, part.end);
    if (!q) return false;
    // named values of an event (note expression and the like): counted, each name, type, value
    auto skipProps = [&](size_t r, size_t stop) -> size_t {
      if (r + 4 > stop) return 0;
      const uint32_t n = c.b.u32(r);
      r += 4;
      if (n > 256) return 0;
      for (uint32_t i = 0; i < n && r; ++i) {
        if (r + 6 > stop) return 0;
        const uint16_t tag = c.b.u16(r + 4);
        r += 6;
        if (tag == 1 || tag == 4) r += 8;
        else if (tag == 8) { std::string s; if (!c.b.str(r, stop, s)) return 0; }
        else r = c.skip(r, stop);
      }
      return r && r <= stop ? r : 0;
    };
    for (uint32_t i = 0; i < count && i < kMany && q && q < part.end; ++i) {
      uint8_t tag = c.b.u8(q);
      size_t at = q + 1, stop = part.end;
      bool object = false;
      if (tag == 0) {
        Obj e = c.obj(q + 1, part.end);
        if (!e) break;
        tag = e.cls == "MMidiNote" ? 0x90 : e.cls == "MMidiController" ? 0xb0 : 0;
        at = e.at;
        stop = e.end;
        q = e.end;
        object = true;
        if (!tag) continue;
      }
      if (tag < 0x80 || tag > 0xef) break;
      const double pos = c.b.f64(at) / kPpq;
      const int d1 = c.b.u8(at + 9), d2 = c.b.u8(at + 10);
      if (tag >= 0x90 && tag <= 0x9f) {
        size_t r = skipProps(at + 13, stop);
        if (!r || r + 25 > stop) break;
        FNote n;
        n.s = pos;
        n.l = std::max(1 / kPpq, c.b.f64(r) / kPpq);
        n.p = std::clamp(d1, 0, 127);
        n.v = std::clamp(d2 / 127.0, 0.0, 1.0);
        out.notes.push_back(n);
        if (!object) q = r + 25;
      } else {
        // controllers carry the same start: number, value
        if (tag >= 0xb0 && tag <= 0xbf) out.ccs[std::to_string(d1 & 127)].push_back({pos, std::min(127, d2) / 127.0, true});
        if (!object) {
          const size_t r = skipProps(tag >= 0xb0 && tag <= 0xbf ? at + 13 : q + 14, stop);
          if (!r) break;
          q = r;
        }
      }
    }
    midiParts[part.at - 8 - c.from] = out;
    midiParts[part.head - c.from] = out;
    return true;
  }

  // the events of one track
  void events(const Obj& t, FTrack& tr) {
    const Obj list = c.obj(t.at + 26, t.end);
    if (!list || list.cls != "MListNode") return;
    std::string name;
    size_t p = listStart(list, name);
    if (!p) return;
    const uint32_t count = c.b.u32(p);
    p += 4;
    for (uint32_t i = 0; i < count && i < kMany; ++i) {
      const Obj e = c.obj(p, list.end);
      if (!e) break;
      p = e.end;
      if (e.cls == "MAudioEvent") audioEvent(e, 0, -1e9, 1e12, false, tr.clips);
      else if ((e.cls == "MAudioPartEvent" || e.cls == "MMidiPartEvent") && e.end - e.at >= 26) {
        const uint16_t flags = c.b.u16(e.at);
        const double pos = c.b.f64(e.at + 2) / kPpq, len = c.b.f64(e.at + 10) / kPpq, off = c.b.f64(e.at + 18) / kPpq;
        if (len <= 0) continue;
        if (e.cls == "MMidiPartEvent") {
          MidiContent m;
          if (!midiContent(e.at + 26, e.end, m)) continue;
          FClip f;
          f.name = m.name;
          f.mute = flags & 2;
          f.start = pos;
          f.len = len;
          f.off = off;
          if (deep) { f.notes = std::move(m.notes); f.ccs = std::move(m.ccs); }
          tr.clips.push_back(std::move(f));
        } else {
          const Obj part = c.obj(e.at + 26, e.end);
          std::string pn;
          size_t q = part ? listStart(part, pn) : 0;
          if (!q) { ++inParts; continue; }  // a copy that points at a part read elsewhere
          const uint32_t n = c.b.u32(q);
          q += 4;
          std::vector<Obj> inside;
          for (uint32_t j = 0; j < n && j < kMany; ++j) {
            const Obj a = c.obj(q, part.end);
            if (!a) break;
            q = a.end;
            if (a.cls == "MAudioEvent" && a.end - a.at >= 34) inside.push_back(a);
          }
          // the events of a part count from the part's content, or (seen in an imported project) from the song's start:
          // the reading under which more of them lies inside the part's window is the one meant
          double fromPart = 0, fromSong = 0;
          for (const Obj& a : inside) {
            const double at = c.b.f64(a.at + 2) / kPpq, sec = c.b.f64(a.at + 10) / rate;
            const double length = sec * P.bpm / 60;
            fromPart += std::max(0.0, std::min(pos - off + at + length, pos + len) - std::max(pos - off + at, pos));
            fromSong += std::max(0.0, std::min(at + length, pos + len) - std::max(at, pos));
          }
          const double base = fromSong > fromPart + 1e-6 ? 0 : pos - off;
          const size_t had = tr.clips.size();
          for (const Obj& a : inside) audioEvent(a, base, pos, pos + len, flags & 2, tr.clips);
          for (size_t j = had; j < tr.clips.size(); ++j) if (tr.clips[j].name.empty()) tr.clips[j].name = pn;
        }
      }
    }
  }

  // automation: a node holds lanes; a lane holds its dots, then which control it moves
  void automation(size_t a, size_t z, FTrack& tr) {
    for (size_t p = a; p + 16 < z;) {
      const Obj lane = c.first("MAutomationTrackEvent", p, z);
      if (!lane) break;
      p = lane.end;
      const Obj list = c.obj(lane.at + 26, lane.end);
      if (!list || list.cls != "MAutoListNode") continue;
      std::string name;
      size_t q = listStart(list, name);
      if (!q) continue;
      const uint32_t n = c.b.u32(q);
      q += 4;
      std::vector<FPt> pts;
      for (uint32_t i = 0; i < n && i < kMany; ++i) {
        const Obj e = c.obj(q, list.end);
        if (!e) break;
        q = e.end;
        if (e.cls == "MParamEvent" && e.end - e.at >= 12) pts.push_back({c.b.f64(e.at) / kPpq, c.b.f32(e.at + 8), false});
      }
      if (pts.empty() || lane.end - list.end < 8) continue;
      const uint32_t id = c.b.u32(lane.end - 8);
      std::string device;  // "" = the channel's own, else "Panner", "Sends\Slot 0", ...
      if (const Obj at = c.obj(list.end + 4, lane.end - 8); at && at.cls == "MAutomationTrack" && c.b.u16(at.at + 4) == 7 && at.end - at.at >= 10) {
        size_t s = at.at + 6;
        c.b.str(s, at.end, device);
      }
      if (std::all_of(pts.begin(), pts.end(), [&](const FPt& v) { return std::fabs(v.v - pts[0].v) < 1e-6; })) continue;  // it moves nothing
      FAuto au;
      au.pts = std::move(pts);
      if (device.empty() && id == 0x04010000) { au.target = "vol"; au.conv = [](double v) { return faderGain(v * 32768); }; }   // colour: none, the number Cubase gives this setting
      else if (device.empty() && id == 0x04030000) { au.target = "mute"; for (auto& v : au.pts) v.hold = true; }   // colour: none, the number Cubase gives this setting
      else if (device == "Panner" && id == 0x10690000) { au.target = "pan"; au.conv = [](double v) { return std::clamp(v * 2 - 1, -1.0, 1.0); }; }   // colour: none, the number Cubase gives this setting
      else { ++sendAuto; continue; }
      tr.autos.push_back(std::move(au));
    }
  }

  std::string nameOf(const Obj& t) {
    const Obj list = c.obj(t.at + 26, t.end);
    std::string name;
    size_t p = list ? list.at : 0;
    if (list) c.b.str(p, list.end, name);
    return name;
  }

  // a list of tracks: name, 18 bytes, how many, then the tracks; a folder holds a list of its own
  void trackList(size_t p, size_t end, int parent, bool system, int depth) {
    const Obj list = c.obj(p, end);
    if (!list || list.cls != "MTrackList" || depth > 24) return;
    size_t q = list.at;
    std::string name;
    if (!c.b.str(q, list.end, name) || q + 18 > list.end) return;
    const uint32_t count = c.b.u32(q + 14);
    q += 18;
    const bool sys = system || (depth == 1 && (name == "Input/Output" || name == "VCA"));
    int own = parent;
    if (depth > 0 && !sys) {
      own = (int)P.tracks.size();
      FTrack g;
      g.kind = FTrack::Group;
      g.id = "cpr" + std::to_string(own);
      g.name = name;
      g.parent = parent;
      P.tracks.push_back(std::move(g));
      extra.push_back({});
    }
    for (uint32_t i = 0; i < count && i < 4096; ++i) {
      const Obj t = c.obj(q, list.end);
      if (!t) {
        if (q + 8 <= list.end && c.b.u64(q) < q) { q += 8; continue; }
        break;
      }
      q = t.end;
      if (t.cls == "MFolderTrack") trackList(t.at + 26, t.end, own, sys, depth + 1);
      else track(t, own, sys);
    }
  }

  void track(const Obj& t, int parent, bool system) {
    const bool audio = t.cls == "MAudioTrackEvent", inst = t.cls == "MInstrumentTrackEvent", midi = t.cls == "MMidiTrackEvent", device = t.cls == "MDeviceTrackEvent";
    if (!audio && !inst && !midi && !device) return;  // tempo, markers, chords, video
    const Channel* ch = channelIn(t.head, t.end);
    FTrack tr;
    tr.id = "cpr" + std::to_string(P.tracks.size());
    tr.name = nameOf(t);
    tr.kind = audio ? FTrack::Audio : FTrack::Midi;
    tr.parent = parent;
    Track x;
    x.system = system;
    if (ch) {
      x.type = ch->type;
      x.uid = ch->uid;
      x.to = ch->out;
      tr.vol = volumeOf(in(ch->v, "Volume"));
      tr.mute = flag(in(ch->v, "SoloFlag"));
      tr.solo = flag(in(ch->v, "Solo"));
      if (const Value* pan = in(ch->v, "Panner")) if (const Value* blob = pan->at("audioComponent"); blob && (blob->s.size() == 8 || blob->s.size() == 20)) {
        float left;  // little endian here: the plug-in's own bytes
        std::memcpy(&left, blob->s.data(), 4);
        if (left >= 0 && left <= 1) tr.pan = std::abs(left - 0.5f) < 1e-4f ? 0 : left * 2 - 1;
      }
      if (const Value* folder = in(ch->v, "SendFolder")) if (const Value* slots = folder->at("Slot")) for (const Bag& s : slots->list) {
        const Value* out = in(s, "Output");
        const Value* to = out ? out->at("Value") : nullptr;
        if (!to || to->i <= 0) continue;
        const Value* on = in(s, "On");
        const double level = on && flag(on) ? volumeOf(in(s, "Volume")) : 0;
        x.sends.push_back({to->i, {level, flag(in(s, "Pre"))}});
      }
      inserts(*ch, tr.devices);
    }
    events(t, tr);
    automation(t.at, t.end, tr);
    if (device) {
      // Cubase's group, effect and output channels. The output is the Master.
      if (!ch) return;
      if (ch->type == 8) { P.masterVol = tr.vol; P.masterDevices = std::move(tr.devices); P.masterAutos = std::move(tr.autos); return; }
      if (ch->type != 2 && ch->type != 6) return;
      tr.kind = ch->type == 6 ? FTrack::Return : FTrack::Audio;
      if (tr.name.empty()) tr.name = ch->name;
    } else if (system) return;
    if (tr.name.empty()) tr.name = "Track " + std::to_string(P.tracks.size() + 1);
    P.tracks.push_back(std::move(tr));
    extra.push_back(std::move(x));
  }

  // group channels, effect channels and where everything plays, once all tracks are in
  void routing() {
    const size_t n = P.tracks.size();
    std::vector<int> into((size_t)n, -1);  // a group channel merged into the folder of its name
    for (size_t g = 0; g < n; ++g) {
      if (extra[g].type != 2) continue;
      for (size_t f = 0; f < n; ++f)
        if (P.tracks[f].kind == FTrack::Group && extra[f].type < 0 && P.tracks[f].name == P.tracks[g].name) {
          FTrack& F = P.tracks[f];
          FTrack& G = P.tracks[g];
          F.vol = G.vol; F.pan = G.pan; F.mute = G.mute; F.solo = G.solo;
          F.devices = std::move(G.devices);
          F.autos = std::move(G.autos);
          const int parent = extra[f].out;
          extra[f] = extra[g];
          extra[f].out = parent;
          into[g] = (int)f;
          break;
        }
    }
    // the returns go last; merged group channels go away
    std::vector<size_t> order;
    for (size_t i = 0; i < n; ++i) if (into[i] < 0 && P.tracks[i].kind != FTrack::Return) order.push_back(i);
    const size_t firstReturn = order.size();
    for (size_t i = 0; i < n; ++i) if (into[i] < 0 && P.tracks[i].kind == FTrack::Return) order.push_back(i);
    std::vector<int> place(n, -1);
    for (size_t i = 0; i < order.size(); ++i) place[order[i]] = (int)i;
    std::map<int64_t, int> bus;
    for (size_t i = 0; i < n; ++i) if (extra[i].uid > 0 && (extra[i].type == 2 || extra[i].type == 6)) bus[extra[i].uid] = place[into[i] >= 0 ? (size_t)into[i] : i];
    std::vector<FTrack> tracks;
    for (size_t i : order) {
      FTrack t = std::move(P.tracks[i]);
      if (t.parent >= 0) t.parent = place[(size_t)t.parent];
      t.sends.assign(order.size() - firstReturn, 0);
      t.sendPre.assign(t.sends.size(), false);
      for (auto& [uid, how] : extra[i].sends) if (const auto b = bus.find(uid); b != bus.end() && b->second >= (int)firstReturn) {
        t.sends[(size_t)b->second - firstReturn] = std::min(1.0, how.first);
        t.sendPre[(size_t)b->second - firstReturn] = how.second;
      }
      const int up = t.parent < 0 ? -1 : (int)order[(size_t)t.parent];  // t.parent counts in the new order
      if (const auto b = bus.find(extra[i].to); b != bus.end()) { if (b->second != place[i] && b->second != t.parent) t.out = b->second; }
      else if (up >= 0 && extra[(size_t)up].type == 2 && extra[i].to > 0 && extra[i].to != extra[(size_t)up].uid) t.out = -1;  // in the group's folder, playing past its channel
      tracks.push_back(std::move(t));
    }
    P.tracks = std::move(tracks);
  }

  bool run(std::string& err) {
    const size_t at = c.b.d.find("AudioSampleRate");
    if (at != std::string::npos) {
      const size_t f = c.b.d.find(std::string("Float\0\0\x04", 8), at);
      if (f != std::string::npos && f < at + 96) if (const double r = c.b.f64(f + 8); r >= 8000 && r <= 768000) rate = r;
    }
    c.learn();
    const Obj arr = c.obj(c.from, c.to);
    const Obj root = arr && arr.cls == "PArrangement" ? c.obj(arr.at, arr.end) : Obj{};
    if (!root || root.cls != "MRoot") { err = "is a Cubase project of a kind Fortuan cannot read yet"; return false; }
    timeline();
    mixer();
    trackList(root.at + 26, root.end, -1, false, 0);
    routing();
    std::vector<FDevice> synths = rack();
    size_t next = 0;
    for (auto& t : P.tracks) if (t.kind == FTrack::Midi && next < synths.size()) t.devices.insert(t.devices.begin(), std::move(synths[next++]));
    auto many = [](size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
    if (warpedClips) P.notes.push_back(many(warpedClips, "recording in musical mode: check its timing", "recordings in musical mode: check their timing"));
    if (inParts) P.notes.push_back(many(inParts, "copied audio part", "copied audio parts"));
    if (sendAuto) P.notes.push_back("Automation of sends and effects");
    P.notes.push_back("Cubase's own effects and instruments");
    return true;
  }
};

}  // namespace

bool isCubaseProject(const std::string& path) {
  std::string e = U(fs::u8path(path).extension());
  for (char& c : e) c = (char)std::tolower((unsigned char)c);
  return e == ".cpr" || e == ".npr";
}

bool readCubase(const std::string& path, Project& out, std::string& err, bool deep) {
  const fs::path file = fs::u8path(path);
  std::error_code ec;
  if (fs::file_size(file, ec) > 1024u * 1024 * 1024) { err = "is too big"; return false; }
  std::ifstream f(file, std::ios::binary);
  if (!f) { err = "cannot be read"; return false; }
  const std::string d((std::istreambuf_iterator<char>(f)), {});
  if (d.compare(0, 4, "RIFF") == 0) { err = "was saved by a Cubase older than version 5: save it again in a newer one"; return false; }
  const Bytes b{d};
  if (d.compare(0, 4, "RIF2") != 0 || d.size() < 16 || d.compare(12, 4, "NUND") != 0) { err = "is not a Cubase project"; return false; }
  // sections: a ROOT that names what the ARCH after it holds
  size_t p = 16, from = 0, to = 0;
  bool arrangement = false;
  while (p + 12 <= d.size()) {
    const uint64_t n = b.u64(p + 4);
    if (n > d.size() - p - 12) break;
    const std::string tag = d.substr(p, 4);
    if (tag == "ROOT") arrangement = d.substr(p + 12, n).find("PArrangement") != std::string::npos;
    else if (tag == "ARCH" && arrangement) { from = p + 12; to = from + n; break; }
    p += 12 + n;
  }
  if (!from) { err = "holds no arrangement"; return false; }
  out.app = "Cubase";
  out.name = U(file.stem());
  out.file = path;
  out.folder = U(fs::absolute(file).parent_path());
  out.panLaw = 5;  // al::PanLaw::Cubase: the other side goes down, a mono sound 3 dB under
  Reader r{out, deep, Cpr{b, from, to, {}}, {}};
  r.sounds.root = fs::u8path(out.folder);
  return r.run(err);
}

}  // namespace fn::imports
