// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: reads a Logic Pro project (see logic_read.h). ProjectData is a flat run of objects with a 4 letter
// tag written backwards; numbers are little endian, a beat is 960 ticks. The layout is the one worked out and
// published by Evilander/logic2ableton (github.com/Evilander/logic2ableton, MIT), checked against Logic 10.6 and 11+.
// Read: tempo, signature, markers, tracks with their regions, notes, recordings, and the mixer's faders, pans, mutes,
// solos, outputs and buses. Not read yet: plug-ins and their settings, sends, automation, fades.
#include "imports/logic_read.h"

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

constexpr double kPpq = 960;
constexpr int64_t kBar1 = 38400, kStart = 34560;  // where markers and notes count from, and where regions do
constexpr uint32_t kNoLoop = 0x3fffffff;
constexpr size_t kMany = 400000;

std::string U(const fs::path& p) { const auto s = p.generic_u8string(); return std::string(s.begin(), s.end()); }
std::string lowerExt(const fs::path& p) {
  std::string e = U(p.extension());
  for (char& c : e) c = (char)std::tolower((unsigned char)c);
  return e;
}

struct Obj {
  std::string tag;
  size_t at = 0, end = 0;  // its header, and after it
  uint32_t id1 = 0, id2 = 0;
};

struct Ev {
  uint8_t status;
  uint32_t tick;
  size_t at, size;
};

struct Strip {
  int type = 0, number = 0, out = 0xffff, in = 0xffff, pan = 64, track = -1;
  bool stereo = false, stereoIn = false, mute = false, solo = false;
  double fader = 90;
  std::string label, name;
};

struct Seq {
  std::string name;
  uint32_t from = 0, length = 0;
  std::vector<FNote> notes;  // s from the region's content origin, beats
};

struct Place {
  bool midi = true;
  int64_t tick = 0;
  uint32_t flags = 0, track = 0, lane = 0, loop = kNoLoop, seq = 0, file = 0, region = 0, container = 4;
  int64_t until = INT64_MAX;  // the end of the take folder's pass
};

struct Data {
  const std::string d;
  std::vector<Obj> objs;

  bool has(size_t p, size_t n) const { return p <= d.size() && n <= d.size() - p; }
  uint64_t le(size_t p, int n) const {
    if (!has(p, (size_t)n)) return 0;
    uint64_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = v << 8 | (uint8_t)d[p + i];
    return v;
  }
  uint8_t u8(size_t p) const { return (uint8_t)le(p, 1); }
  uint16_t u16(size_t p) const { return (uint16_t)le(p, 2); }
  uint32_t u32(size_t p) const { return (uint32_t)le(p, 4); }
  uint64_t u64(size_t p) const { return le(p, 8); }
  static size_t even(size_t n) { return n + (n & 1); }
  std::string text(size_t p, size_t limit) const {
    const size_t n = u16(p);
    if (!n || n > limit || !has(p + 2, n)) return "";
    return d.substr(p + 2, n);
  }
  std::string text16(size_t p, size_t limit) const {
    const size_t n = u16(p);
    if (!n || n > limit || !has(p + 2, n * 2)) return "";
    std::u16string s;
    for (size_t i = 0; i < n; ++i) s.push_back((char16_t)u16(p + 2 + i * 2));
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
      uint32_t c = s[i];
      if (c >= 0xd800 && c < 0xdc00 && i + 1 < s.size()) c = 0x10000 + ((c - 0xd800) << 10) + (s[++i] - 0xdc00);
      if (c < 0x80) out += (char)c;
      else if (c < 0x800) { out += (char)(0xc0 | c >> 6); out += (char)(0x80 | (c & 63)); }
      else if (c < 0x10000) { out += (char)(0xe0 | c >> 12); out += (char)(0x80 | (c >> 6 & 63)); out += (char)(0x80 | (c & 63)); }
      else { out += (char)(0xf0 | c >> 18); out += (char)(0x80 | (c >> 12 & 63)); out += (char)(0x80 | (c >> 6 & 63)); out += (char)(0x80 | (c & 63)); }
    }
    return out;
  }

  // every object; a project saved with its undo history has old copies after a second "Song": those are left out
  void scan() {
    static const char* tags[] = {"qSvE", "karT", "qeSM", "qSxT", "gRuA", "lFuA", "ivnE", "OCuA", "UCuA", "nCuA", "lytS",
                                 "tSxT", "rpyH", "OgnS", "MroC", "vEuA", "gnoS", "tSnI", "snrT", "ryaL", "tScS", "ediV"};
    int songs = 0;
    static const std::string mark("\x02\0\0\0", 4);
    for (size_t m = d.find(mark, 22); m != std::string::npos && objs.size() < kMany; m = d.find(mark, m + 1)) {
      const size_t p = m - 22;
      if (!has(p, 32)) break;
      const uint32_t sentinel = u32(p + 18);
      if (sentinel != 0xffffffffu && sentinel != 0x7fffffffu) continue;
      if (u8(p + 27) != 0 || (u8(p + 26) != 1 && u8(p + 26) != 2)) continue;
      const char* tag = nullptr;
      for (const char* t : tags) if (d.compare(p, 4, t) == 0) { tag = t; break; }
      if (!tag) continue;
      std::string name(tag, 4);
      std::reverse(name.begin(), name.end());
      if (name == "Song" && ++songs > 1) break;
      Obj o;
      o.tag = name;
      o.at = p;
      o.end = std::min(d.size(), p + 32 + (size_t)u32(p + 28));
      o.id1 = u32(p + 10);
      o.id2 = u32(p + 14);
      objs.push_back(std::move(o));
    }
  }
  // an event sequence: chains of 16 byte units, the further ones marked by the top bit of their eighth byte
  std::vector<Ev> events(const Obj& o) const {
    std::vector<Ev> out;
    for (size_t p = o.at + 36; p + 16 <= o.end && out.size() < kMany;) {
      const uint32_t status = u32(p), tick = u32(p + 4);
      if (status == 0xf1 || (status == 0 && tick == kNoLoop)) break;
      size_t n = 16;
      while (p + n + 16 <= o.end && (u8(p + n + 7) & 0x80)) n += 16;
      if (!(u8(p + 7) & 0x80)) out.push_back({(uint8_t)(status & 0xff), tick, p, n});
      p += n;
    }
    return out;
  }
  // a marker's name is rich text
  std::string rtf(size_t p, size_t end) const {
    const size_t a = d.find("{\\rtf1", p);
    if (a == std::string::npos || a >= end) return "";
    size_t z = a;  // its closing brace: what stands after it belongs to the next object
    for (int depth = 0; z < std::min(end, d.size()); ++z) {
      if (d[z] == '\\') ++z;
      else if (d[z] == '{') ++depth;
      else if (d[z] == '}' && --depth == 0) break;
    }
    if (z >= std::min(end, d.size())) return "";
    std::string s = d.substr(a, z - a + 1);
    if (const size_t cf = s.rfind("\\cf"); cf != std::string::npos) s = s.substr(cf);
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
      if (s[i] == '{' || s[i] == '}' || s[i] == '\n' || s[i] == '\r') continue;
      if (s[i] != '\\') { out += s[i]; continue; }
      if (i + 1 >= s.size()) break;
      if (s[i + 1] == '\'' && i + 3 < s.size()) { out += (char)std::strtol(s.substr(i + 2, 2).c_str(), nullptr, 16); i += 3; continue; }
      if (s[i + 1] == '\\' || s[i + 1] == '{' || s[i + 1] == '}') { out += s[++i]; continue; }
      while (i + 1 < s.size() && std::isalpha((unsigned char)s[i + 1])) ++i;
      while (i + 1 < s.size() && (std::isdigit((unsigned char)s[i + 1]) || s[i + 1] == '-')) ++i;
      if (i + 1 < s.size() && s[i + 1] == ' ') ++i;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    return out;
  }
};

double faderGain(double v) { return v <= 0 ? 0 : (v / 90) * (v / 90); }  // Logic's law: dB = 40 log10(value / 90)

struct Reader {
  Project& P;
  bool deep;
  Data x;
  SoundFinder sounds;
  std::vector<std::pair<double, double>> tempo;  // beat -> bpm
  std::map<uint32_t, Seq> seqs;
  std::map<uint32_t, std::string> envNames, files;
  std::map<uint32_t, int> trackStrip;
  std::map<int, Strip> strips;                   // by Logic's channel number
  struct Region { uint64_t off = 0, len = 0; std::string name; };
  std::map<std::pair<uint32_t, uint32_t>, Region> regions;
  std::vector<Place> places;
  std::map<int, int> sizes;                      // strips of each type
  int64_t projectStart = 0;                      // ticks from bar 1
  std::map<std::string, double> rates;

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
    std::map<uint32_t, std::string> texts;
    for (size_t i = 0; i < x.objs.size(); ++i) if (x.objs[i].tag == "TxSq") {
      const size_t bound = i + 1 < x.objs.size() ? x.objs[i + 1].at : x.d.size();
      const std::string s = x.rtf(x.objs[i].at, std::max(bound, x.objs[i].end));
      if (!s.empty()) texts[x.objs[i].id1] = s;
    }
    bool haveTempo = false, haveSig = false;
    std::set<std::pair<uint32_t, uint32_t>> marked;
    for (const Obj& o : x.objs) {
      if (o.tag != "EvSq") continue;
      std::vector<std::pair<double, double>> tm;
      std::vector<std::pair<double, std::pair<int, int>>> sg;
      for (const Ev& e : x.events(o)) {
        if (e.status == 0x60 && e.size >= 32 && x.u8(e.at + 23) == 0x88) {
          const double bpm = x.u32(e.at + 16) / 10000.0;
          if (bpm >= 5 && bpm <= 999) tm.push_back({((int64_t)e.tick - kBar1) / kPpq, bpm});
        } else if (e.status == 0x30 && e.size >= 48 && x.u8(e.at + 23) == 0x88) {
          const int num = x.u8(e.at + 12), pow = x.u8(e.at + 11);
          if (num >= 1 && num <= 64 && pow <= 6) sg.push_back({((int64_t)e.tick - kBar1) / kPpq, {num, 1 << pow}});
        } else if (e.status == 0x12 && e.size >= 48 && x.u8(e.at + 23) == 0x88) {
          const uint32_t id = x.u32(e.at + 16);
          const double b = ((int64_t)e.tick - kBar1) / kPpq;
          if (b >= 0 && marked.insert({id, e.tick}).second) P.markers.push_back({b, texts.count(id) ? texts[id] : "Marker " + std::to_string(P.markers.size() + 1), 0});
        }
      }
      if (!haveTempo && !tm.empty()) { haveTempo = true; std::stable_sort(tm.begin(), tm.end()); tempo = tm; }
      if (!haveSig && !sg.empty()) {
        haveSig = true;
        std::sort(sg.begin(), sg.end());
        P.sigN = sg[0].second.first;
        P.sigD = sg[0].second.second;
        for (size_t i = 1; i < sg.size(); ++i) P.sigs.push_back({std::max(0.0, sg[i].first), sg[i].second.first, sg[i].second.second});
      }
    }
    // the song starts at bar 1: of the tempos before it, the last one is the first
    if (tempo.empty()) tempo.push_back({0, 120});
    double first = tempo.front().second;
    std::vector<std::pair<double, double>> later;
    for (auto& t : tempo) if (t.first <= 1e-9) first = t.second; else later.push_back(t);
    tempo = {{0, first}};
    tempo.insert(tempo.end(), later.begin(), later.end());
    P.bpm = first;
    P.tempoRamp0 = false;
    for (size_t i = 1; i < tempo.size(); ++i) P.tempo.push_back({tempo[i].first, tempo[i].second, false});
    std::stable_sort(P.markers.begin(), P.markers.end(), [](const FMarker& a, const FMarker& z) { return a.b < z.b; });
  }

  void sequences() {
    std::vector<const Obj*> chain;
    for (const Obj& o : x.objs) if (o.tag == "MSeq" || o.tag == "Trak" || o.tag == "EvSq") chain.push_back(&o);
    for (size_t i = 0; i < chain.size(); ++i) {
      const Obj& o = *chain[i];
      if (o.tag != "MSeq") continue;
      const size_t n = x.u16(o.at + 52), base = o.at + 54 + Data::even(n);
      if (base + 64 > x.d.size()) continue;
      Seq s;
      s.name = x.text(o.at + 52, 255);
      s.from = x.u32(base + 4);
      s.length = x.u32(base + 60);
      for (size_t j = i + 1; j < chain.size() && j < i + 3; ++j) {
        if (chain[j]->tag == "MSeq") break;
        if (chain[j]->tag != "EvSq") continue;
        for (const Ev& e : x.events(*chain[j])) {
          if (e.status != 0x90 || e.size < 32 || x.u8(e.at + 23) != 0x89) continue;
          const int vel = x.u8(e.at + 11), pitch = x.u8(e.at + 12);
          const uint32_t dur = x.u32(e.at + 28);
          if (vel < 1 || vel > 127 || pitch > 127 || !dur) continue;
          FNote note;
          note.s = ((int64_t)e.tick - kBar1) / kPpq;
          note.l = dur / kPpq;
          note.p = pitch;
          note.v = vel / 127.0;
          s.notes.push_back(note);
        }
        break;
      }
      seqs[o.id1] = std::move(s);
    }
    // where the project starts stands in the arrangement's own sequence
    const Obj* last = nullptr;
    for (const Obj& o : x.objs) {
      if (o.tag == "MSeq") last = &o;
      else if (o.tag == "EvSq" && o.id1 == 4 && last) {
        const auto ev = x.events(o);
        if (std::none_of(ev.begin(), ev.end(), [](const Ev& e) { return e.status == 0x20 || e.status == 0x24; })) continue;
        const size_t at = last->at + 54 + Data::even(x.u16(last->at + 52)) + 224;
        if (at + 4 <= last->end) if (const int32_t v = (int32_t)x.u32(at); v >= -kBar1 && v <= 1000 * 3840) projectStart = v;
        break;
      }
    }
  }

  void placements() {
    for (const Obj& o : x.objs) {
      if (o.tag != "EvSq") continue;
      for (const Ev& e : x.events(o)) {
        if ((e.status != 0x20 && e.status != 0x24) || e.size < 80) continue;
        const bool midi = e.status == 0x20;
        if (x.u8(e.at + 23) != 0x89 || x.u8(e.at + 39) != (midi ? 0x88 : 0xbc)) continue;
        Place p;
        p.midi = midi;
        p.tick = e.tick;
        p.flags = x.u32(e.at + 12);
        p.track = x.u32(e.at + 16);
        p.lane = x.u8(e.at + 20);
        p.loop = x.u32(e.at + 28);
        if (midi) p.seq = x.u32(e.at + 32);
        else { p.region = x.u32(e.at + 40); p.file = x.u32(e.at + 44); }
        p.container = o.id1;
        places.push_back(p);
      }
    }
    // take folders: a region on the arrangement whose sequence holds regions of its own; the takes themselves stay out
    std::map<uint32_t, std::vector<Place>> inside;
    std::vector<Place> top;
    for (const Place& p : places) {
      if (p.container == 4) top.push_back(p);
      else inside[p.container].push_back(p);
    }
    std::vector<Place> out;
    size_t folders = 0;
    for (const Place& f : top) {
      const auto in = f.midi ? inside.find(f.seq) : inside.end();
      if (in == inside.end()) { out.push_back(f); continue; }
      ++folders;
      const int64_t len = seqs.count(f.seq) ? seqs[f.seq].length : 0;
      const bool looped = (f.flags & 0x200) && f.loop != kNoLoop && f.loop;
      const int64_t span = looped && len ? f.loop : len;
      for (int64_t start = 0; out.size() < kMany && (start == 0 || start < span); start += std::max<int64_t>(len, 1)) {
        for (const Place& c : in->second) {
          if (c.flags & 0x10) continue;
          const int64_t offset = c.tick - kStart;
          if (len && offset >= len) continue;
          Place n = c;
          n.tick = f.tick + start + offset;
          n.track = f.track;
          n.lane = f.lane;
          n.flags |= f.flags & 1;
          n.loop = kNoLoop;
          n.container = 4;
          if (len) n.until = f.tick + std::min(start + len, span);
          out.push_back(n);
        }
        if (!len) break;
      }
    }
    places = std::move(out);
    if (folders) P.notes.push_back(folders == 1 ? "A take folder: its chosen take plays" : "Take folders: their chosen takes play");
  }

  void mixer() {
    for (const Obj& o : x.objs) {
      if (o.tag == "Envi") {
        const std::string n = x.text(o.at + 194, 63);
        if (!n.empty()) envNames[o.id1] = n;
      } else if (o.tag == "AuFl") {
        const std::string n = x.text16(o.at + 44, 1024);
        if (!n.empty()) files[o.id1] = n;
      } else if (o.tag == "AuRg" && o.at + 112 <= x.d.size()) {
        regions[{o.id1, o.id2}] = {x.u64(o.at + 42), x.u64(o.at + 58), x.text(o.at + 110, 255)};
      }
    }
    // the strips: one owner has them all
    std::vector<const Obj*> cands;
    std::map<uint32_t, int> owners;
    for (const Obj& o : x.objs) if (o.tag == "AuCO" && o.end - o.at >= 32 + 124) { cands.push_back(&o); ++owners[o.id1]; }
    if (cands.empty()) return;
    uint32_t pool = 0;
    int most = 0;
    for (auto& [id, n] : owners) if (n > most) { pool = id; most = n; }
    std::map<std::pair<int, int>, Strip> found;
    for (const Obj* o : cands) {
      if (o->id1 != pool) continue;
      Strip s;
      s.type = x.u16(o->at + 40);
      s.number = x.u16(o->at + 42);
      if (found.count({s.type, s.number}) || s.number > 4096) continue;
      if (x.has(o->at + 96, 16)) { s.label = x.d.substr(o->at + 96, 16); s.label = s.label.substr(0, s.label.find('\0')); }
      const uint8_t state = x.u8(o->at + 126);
      s.stereo = x.u8(o->at + 114) & 4;
      s.mute = state & 1;
      s.solo = x.u8(o->at + 124) & 1;
      s.fader = std::min(127.0, x.u32(o->at + 152) / 16777216.0);
      s.pan = std::min<int>(127, x.u8(o->at + 125));
      s.out = x.u16(o->at + 128);
      s.in = x.u16(o->at + 130);
      s.stereoIn = x.u8(o->at + 122) & 1;
      found[{s.type, s.number}] = std::move(s);
    }
    for (auto& [k, s] : found) sizes[k.first] = std::max(sizes[k.first], k.second + 1);
    for (const Obj& o : x.objs) {
      if (o.tag != "AuCn" || o.id1 != pool || o.at + 96 > x.d.size()) continue;
      int total = 0;
      for (int i = 0; i < 16; ++i) total += x.u16(o.at + 64 + 2 * i);
      if (total != x.u16(o.at + 62)) continue;
      for (int i = 0; i < 16; ++i) if (const int n = x.u16(o.at + 64 + 2 * i)) sizes[0x40 + i] = std::max(sizes[0x40 + i], n);
      break;
    }
    std::map<int, int> firstOf;
    int total = 0;
    for (auto& [type, n] : sizes) { firstOf[type] = total; total += n; }
    for (auto& [k, s] : found) strips[firstOf[k.first] + k.second] = s;
    // which track object plays through which strip
    for (const Obj& o : x.objs) {
      if (o.tag != "Envi" || o.at + 196 > x.d.size() || x.u8(o.at + 117) != 0x11) continue;
      const std::string name = x.text(o.at + 194, 63);
      if (name.empty()) continue;
      const size_t at = o.at + 196 + Data::even(x.u16(o.at + 194));
      if (at + 2 > o.end) continue;
      const auto s = strips.find((int)x.u16(at) - 1);
      if (s == strips.end() || trackStrip.count(o.id1)) continue;
      trackStrip[o.id1] = s->first;
      if (s->second.track < 0) { s->second.track = (int)o.id1; s->second.name = name; }
    }
  }

  // an output: [stereo outputs, buses, mono outputs]; the bus number from 0, or -1
  int busOut(const Strip& s) {
    const int stereo = sizes[0x4c], buses = sizes[0x45];
    return s.out != 0xffff && s.out >= stereo && s.out < stereo + buses ? s.out - stereo : -1;
  }
  int busIn(const Strip& s) {
    const int first = sizes[s.stereoIn ? 0x49 : 0x41], buses = sizes[0x45];
    return s.in >= first && s.in < first + buses ? s.in - first : -1;
  }
  void apply(const Strip& s, FTrack& t) {
    t.vol = faderGain(s.fader);
    t.pan = s.pan == 64 ? 0 : std::clamp((s.pan - 64) / (s.pan < 64 ? 64.0 : 63.0), -1.0, 1.0);
    t.mute = s.mute;
    t.solo = s.solo;
  }

  void clip(const Place& p, FTrack& t) {
    const double start = (double)(p.tick - kStart + projectStart) / kPpq;
    const double until = p.until == INT64_MAX ? 1e12 : (double)(p.until - kStart + projectStart) / kPpq;
    const bool looped = (p.flags & 0x200) && p.loop != kNoLoop && p.loop;
    FClip c;
    c.mute = p.flags & 1;
    if (p.midi) {
      const auto it = seqs.find(p.seq);
      if (it == seqs.end() || it->second.name.rfind("*", 0) == 0 || !it->second.length) return;  // automation and other inner things
      const Seq& s = it->second;
      const double from = s.from / kPpq, len = s.length / kPpq;
      c.name = s.name;
      c.start = start;
      c.len = looped ? p.loop / kPpq : len;
      c.off = from;
      if (looped && c.len > len + 1e-9) { c.loop = true; c.loopA = from; c.loopB = from + len; }
      if (deep) for (const FNote& n : s.notes) if (n.s >= from - 1e-9 && n.s < from + len) c.notes.push_back(n);
    } else {
      const auto r = regions.find({p.file, p.region});
      const auto f = files.find(p.file);
      c.midi = false;
      c.fileName = f == files.end() ? "" : f->second;
      if (r == regions.end()) return;
      c.name = r->second.name.empty() ? c.fileName : r->second.name;
      if (deep && !c.fileName.empty()) c.file = sounds.find("", c.fileName);
      double rate = 0;
      if (!c.file.empty()) {
        auto& kept = rates[c.file];
        if (!kept) kept = soundInfo(c.file).rate;
        rate = kept;
      }
      if (!(rate >= 8000 && rate <= 768000)) rate = 44100;
      const double t0 = seconds(start), dur = (double)r->second.len / rate;
      const double len = beatAt(t0 + dur) - start;
      c.start = start;
      c.off = (double)r->second.off / rate * P.bpm / 60;  // a recording at its own speed counts seconds of the first tempo
      c.len = looped ? std::max(len, p.loop / kPpq) : len;
      if (looped && c.len > len + 1e-9) { c.loop = true; c.loopA = c.off; c.loopB = c.off + dur * P.bpm / 60; }
    }
    c.len = std::min(c.len, until - c.start);
    if (c.len > 1e-9) t.clips.push_back(std::move(c));
  }

  void build() {
    // the tracks the arrangement shows, in its order; then every other bus's channel that something plays into
    std::map<uint32_t, std::vector<const Place*>> byTrack;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> order;
    for (const Place& p : places) {
      if (p.midi) { const auto s = seqs.find(p.seq); if (s == seqs.end() || s->second.name.rfind("*", 0) == 0) continue; }
      byTrack[p.track].push_back(&p);
    }
    for (auto& [id, list] : byTrack) {
      uint32_t lane = 255;
      for (const Place* p : list) lane = std::min(lane, p->lane);
      order[{lane, id}] = id;
    }
    std::vector<const Strip*> of;
    for (auto& [key, id] : order) {
      std::vector<const Place*> list = byTrack[id];
      std::stable_sort(list.begin(), list.end(), [](const Place* a, const Place* z) { return a->tick < z->tick; });
      const auto ts = trackStrip.find(id);
      const Strip* s = ts == trackStrip.end() ? nullptr : &strips[ts->second];
      FTrack t;
      t.id = "lgc" + std::to_string(id);
      t.name = envNames.count(id) ? envNames[id] : "";
      if (t.name.empty() || t.name[0] == '@') t.name = s && !s->label.empty() ? s->label : "Track " + std::to_string(P.tracks.size() + 1);  // "@ (=Context Name)": Logic's stand-in
      t.kind = list.front()->midi ? FTrack::Midi : FTrack::Audio;
      if (s) apply(*s, t);
      for (const Place* p : list) clip(*p, t);
      P.tracks.push_back(std::move(t));
      of.push_back(s);
    }
    // the output
    for (auto& [n, s] : strips) if (s.type == 0x4c && s.number == 0) { P.masterVol = faderGain(s.fader); break; }
    // buses: the aux on the mixer that listens to one is where it goes
    std::set<int> used;
    for (size_t i = 0; i < of.size(); ++i) if (of[i]) if (const int b = busOut(*of[i]); b >= 0) used.insert(b);
    std::map<int, int> busTrack;
    for (int round = 0; round < 8; ++round) {
      bool more = false;
      for (auto& [n, s] : strips) {
        if (s.type != 0x42 || s.track < 0) continue;
        const int b = busIn(s);
        if (b < 0 || !used.count(b) || busTrack.count(b)) continue;
        FTrack t;
        t.id = "lgcb" + std::to_string(b);
        t.kind = FTrack::Audio;
        t.name = s.name.empty() ? s.label : s.name;
        apply(s, t);
        busTrack[b] = (int)P.tracks.size();
        P.tracks.push_back(std::move(t));
        of.push_back(&s);
        if (const int next = busOut(s); next >= 0 && !used.count(next)) { used.insert(next); more = true; }
      }
      if (!more) break;
    }
    for (size_t i = 0; i < of.size(); ++i) if (of[i]) if (const int b = busOut(*of[i]); b >= 0) if (const auto t = busTrack.find(b); t != busTrack.end() && t->second != (int)i) P.tracks[i].out = t->second;
  }

  bool run(std::string& err) {
    x.scan();
    if (x.objs.empty()) { err = "is a Logic project of a kind Fortuan cannot read yet"; return false; }
    timeline();
    sequences();
    mixer();
    placements();
    build();
    P.notes.push_back("Logic's plug-ins, instruments and their settings");
    P.notes.push_back("Sends, automation and fades");
    return true;
  }
};

// the .logicx folder of a path that is it, or lies inside it
fs::path bundleOf(const std::string& path) {
  fs::path p = fs::u8path(path);
  if (!p.has_filename()) p = p.parent_path();
  if (lowerExt(p) == ".logicx") return p;
  if (U(p.filename()) == "ProjectData")
    for (fs::path up = p.parent_path(); up.has_relative_path(); up = up.parent_path())
      if (lowerExt(up) == ".logicx") return up;
  return {};
}

}  // namespace

bool isLogicProject(const std::string& path) { return !bundleOf(path).empty(); }

std::string logicData(const std::string& path) {
  if (U(fs::u8path(path).filename()) == "ProjectData") return path;
  std::error_code ec;
  fs::path data;
  fs::file_time_type newest{};
  for (fs::directory_iterator it(bundleOf(path) / "Alternatives", ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path p = it->path() / "ProjectData";
    std::error_code e2;
    const auto at = fs::last_write_time(p, e2);
    if (!e2 && (data.empty() || at > newest)) { data = p; newest = at; }
  }
  return data.empty() ? std::string() : U(data);
}

bool readLogic(const std::string& path, Project& out, std::string& err, bool deep) {
  const fs::path bundle = bundleOf(path);
  std::error_code ec;
  const std::string found = logicData(path);
  const fs::path data = found.empty() ? fs::path() : fs::u8path(found);
  if (data.empty()) { err = "holds no song"; return false; }
  if (fs::file_size(data, ec) > 1024u * 1024 * 1024) { err = "is too big"; return false; }
  std::ifstream f(data, std::ios::binary);
  if (!f) { err = "cannot be read"; return false; }
  std::string d((std::istreambuf_iterator<char>(f)), {});
  if (d.compare(0, 4, "\x23\x47\xc0\xab") != 0) { err = "is not a Logic project"; return false; }
  out.app = "Logic";
  out.name = U(bundle.stem());
  out.file = U(bundle);
  out.folder = U(fs::absolute(bundle).parent_path());
  out.panLaw = 4;  // al::PanLaw::Logic
  Reader r{out, deep, Data{std::move(d), {}}, {}};
  r.sounds.root = bundle;
  return r.run(err);
}

}  // namespace fn::imports
