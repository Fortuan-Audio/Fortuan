// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: reads an FL Studio project. The file is a header and a row of events: a number that says what it is, then
// 1, 2 or 4 bytes, or a length and that many. What the numbers mean follows the public work of PyFLP (GPL-3) and DawVert
// (GPL-3); no code of theirs is here.
//
// FL Studio keeps sounds in channels, not in tracks: the playlist holds patterns (notes for any channel) and sound clips.
// Here every channel that plays becomes a track, a mixer insert that several channels go to becomes a group around them.
#include "imports/flp_read.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

#include "imports/common.h"
#include "imports/plug_state.h"

namespace fs = std::filesystem;

namespace fn::imports {
namespace {

uint32_t le(const std::string& s, size_t at, int n) {
  uint32_t v = 0;
  for (int i = 0; i < n && at + i < s.size(); ++i) v |= (uint32_t)(uint8_t)s[at + i] << (8 * i);
  return v;
}
void put8(std::string& o, uint32_t c) {
  if (c < 0x80) o += (char)c;
  else if (c < 0x800) { o += (char)(0xc0 | c >> 6); o += (char)(0x80 | (c & 63)); }
  else if (c < 0x10000) { o += (char)(0xe0 | c >> 12); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
  else { o += (char)(0xf0 | c >> 18); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
}
uint32_t colorOf(uint32_t v) { return 0xff000000u | (v & 0xff) << 16 | (v & 0xff00) | (v >> 16 & 0xff); }  // the file: red first

struct Plug { std::string internal, name, data; uint32_t color = 0; };
struct Channel {
  int iid = 0, type = 0, insert = 0;
  Plug plug;
  std::string sample;
  bool on = true;
  double vol = 10000, pan = 6400, pitch = 0;
  int root = 60;
};
struct Note { uint32_t pos = 0, len = 0; int flags = 0, channel = 0, key = 60, pan = 64, vel = 100; };
struct Pattern { std::string name; uint32_t color = 0, len = 0; std::vector<Note> notes; };
struct Item { uint32_t pos = 0, len = 0; int base = 20480, index = 0, track = 0, flags = 0; uint32_t from = 0, to = 0; };
struct Track { std::string name; uint32_t color = 0; bool on = true; };
struct Arrangement { std::string name; std::string playlist; std::vector<Item> items; std::map<int, Track> tracks; };
struct Slot { Plug plug; bool on = true; };
struct Insert { std::string name; uint32_t color = 0; std::vector<Slot> slots; double vol = 12800, pan = 0; std::string route; };  // route: a byte for each insert it goes to
// an automation clip: dots of a curve (beats from its start, 0 .. 1, how the line INTO the dot bends), the part of the
// target's range it covers, and what it turns
struct Dot { double x = 0, v = 0, tension = 0; int curve = 0; };
struct Link { int param = 0, dest = 0; };
struct Auto { std::vector<Dot> dots; std::vector<Link> links; double lo = 0, hi = 1; };
struct Use { double start = 0, len = 0, from = 0; };  // one place of an automation clip in the playlist
struct Marker { uint32_t pos = 0; int type = 0; std::string name; };

double faderGain(double v) { return v <= 0 ? 0 : std::pow(v / 12800.0, 2.89); }  // 80 % = -5.6 dB, 125 % = +5.6 dB
double channelGain(double v) { return v <= 0 ? 0 : std::pow(v / 12800.0, 1.5); }

std::string hexOf(const std::string& b) {
  static const char* h = "0123456789ABCDEF";
  std::string o;
  for (unsigned char c : b) { o += h[c >> 4]; o += h[c & 15]; }
  return o;
}

// what a wrapped plug-in's event holds: records of a number, a length and that many bytes. 51 the VST2 letters, 52 the
// VST3 class id (in Windows' byte order, on a Mac too), 53 the settings, 54 the name, 58 the CLAP id. The settings say
// themselves which kind they are: a VST3's are parts (3 the sound, 2 the window, 4 the parameters' ids in FL's order),
// a VST2's are a marker and then the block the plug-in wrote, an Audio Unit's are its property list
void wrapped(const std::string& d, FDevice& out) {
  std::string code, guid, name, st, clap;
  for (size_t at = 4; at + 12 <= d.size();) {
    const uint32_t id = le(d, at, 4);
    const uint64_t n = le(d, at + 4, 4);
    if (le(d, at + 8, 4) != 0 || n > d.size() - at - 12) break;
    const std::string v = d.substr(at + 12, (size_t)n);
    if (id == 51) code = v;
    else if (id == 52) guid = v;
    else if (id == 53) st = v;
    else if (id == 54) name = v.c_str();
    else if (id == 58) clap = v.c_str();
    at += 12 + (size_t)n;
  }
  if (!name.empty()) out.name = name;
  const bool vst3 = st.size() >= 80 && le(st, 0, 4) == 1 && le(st, 4, 4) == 1 && le(st, 8, 4) == 0x40;
  if (vst3 || (st.empty() && guid.size() == 16 && le(code, 0, 4) == 0)) {
    out.plugFormat = "vst3";
    if (guid.size() == 16) {
      for (int a : {0, 1, 2}) { const int from = a == 0 ? 0 : a == 1 ? 4 : 6, len = a == 0 ? 4 : 2; std::reverse(guid.begin() + from, guid.begin() + from + len); }
      out.plugId = hexOf(guid);
    }
    for (size_t at = 80; vst3 && at + 12 <= st.size();) {
      const uint32_t id = le(st, at, 4);
      const uint64_t n = le(st, at + 4, 4);
      if (le(st, at + 8, 4) != 0 || n > st.size() - at - 12) break;
      if (id == 3) out.plugState = st.substr(at + 12, (size_t)n);
      else if (id == 2) out.plugControl = st.substr(at + 12, (size_t)n);
      else if (id == 4) out.text["flparams"] = st.substr(at + 12, (size_t)n);
      at += 12 + (size_t)n;
    }
  } else if (!clap.empty()) {
    out.plugFormat = "clap";
    out.plugId = clap;
    if (st.size() > 4 && le(st, 0, 4) == 0) out.plugState = st.substr(4);
  } else if (st.size() > 18 && st.compare(12, 6, "bplist") == 0) {
    out.plugFormat = "au";
    out.plugState = st.substr(12, (size_t)std::min<uint64_t>(le(st, 4, 4), st.size() - 12));
  } else {
    out.plugFormat = "vst2";
    const uint32_t c = le(code, 0, 4);
    out.plugId = std::to_string(c);
    // -9, a byte (8 = one block, not a list of numbers), then the block's length; -2 there: the length follows, and 8 zeros
    if (c && st.size() > 13 && le(st, 0, 4) == 0xfffffff7u && (st[4] & 8)) {
      size_t from = 13;
      uint64_t n = le(st, 5, 4);
      if (n == 0xfffffffeu) { n = le(st, 9, 4); from = 21; }
      if (from <= st.size() && n && n <= st.size() - from) out.plugState = vst2Bank(c, 1, st.substr(from, (size_t)n));
    }
  }
  if (out.plugState.empty() && out.plugControl.empty()) out.text["state"] = "unread";
}

FDevice device(const Plug& p, bool on, bool instrument) {
  FDevice d;
  d.on = on;
  d.instrument = instrument;
  d.name = !p.name.empty() ? p.name : p.internal;
  if (lowered(p.internal) == "fruity wrapper") {
    d.kind = "daw:plugin";
    wrapped(p.data, d);
  } else d.kind = "flstudio:" + p.internal;
  // Parametric EQ 2: after 4 bytes, seven numbers each of level (1/100 dB), place, width, kind and slope, then the level
  if (p.internal == "Fruity Parametric EQ 2" && p.data.size() >= 148) {
    auto at = [&](int i) { return (int32_t)le(p.data, 4 + (size_t)i * 4, 4); };
    for (int i = 0; i < 7; ++i) {
      const std::string b = "Band." + std::to_string(i) + "/";
      d.num[b + "Level"] = at(i) / 100.0;
      d.num[b + "Freq"] = at(7 + i) / 65536.0;
      d.num[b + "Width"] = at(14 + i) / 65536.0;
      d.num[b + "Type"] = at(21 + i);
      d.num[b + "Order"] = at(28 + i);
    }
    d.num["Main"] = at(35) / 100.0;
  }
  return d;
}

// how far a line has come at part x of its way: FL bends it by the tension of the dot it goes to (below 0: slow at first)
double bent(double x, double tension) {
  const double k = -tension * 6;
  return std::fabs(k) < 0.05 ? x : std::expm1(k * x) / std::expm1(k);
}

double valueAt(const std::vector<Dot>& d, double x) {
  if (d.empty()) return 0;
  if (x <= d.front().x) return d.front().v;
  for (size_t i = 1; i < d.size(); ++i)
    if (x < d[i].x) {
      if (d[i].curve == 2) return d[i - 1].v;
      return d[i - 1].v + (d[i].v - d[i - 1].v) * bent((x - d[i - 1].x) / (d[i].x - d[i - 1].x), d[i].tension);
    }
  return d.back().v;
}

// a clip's curve as dots in the song: conv makes the target's unit from 0 .. 1. fine: conv or a bend is no straight line
std::vector<FPt> series(const Auto& a, std::vector<Use> uses, const std::function<double(double)>& conv, bool curved) {
  std::vector<FPt> out;
  std::sort(uses.begin(), uses.end(), [](const Use& x, const Use& y) { return x.start < y.start; });
  auto unit = [&](double v) { return conv(a.lo + v * (a.hi - a.lo)); };
  for (size_t u = 0; u < uses.size() && out.size() < 20000; ++u) {
    const Use& use = uses[u];
    double len = use.len;
    if (u + 1 < uses.size()) len = std::min(len, uses[u + 1].start - use.start);
    if (len <= 0) continue;
    const double x0 = use.from, x1 = use.from + len;
    auto put = [&](double x, double v, bool hold) { out.push_back({use.start + (x - x0), unit(v), hold}); };
    double x = x0;
    put(x0, valueAt(a.dots, x0), false);
    for (size_t i = 1; i < a.dots.size(); ++i) {
      const Dot &p = a.dots[i - 1], &q = a.dots[i];
      if (q.x <= x0 || p.x >= x1) continue;
      const double from = std::max(p.x, x0), to = std::min(q.x, x1);
      if (q.curve == 2) {
        if (!out.empty()) out.back().hold = true;
        if (to == q.x) put(to, q.v, false);
        x = to;
        continue;
      }
      if ((curved || std::fabs(q.tension) > 0.01) && std::fabs(q.v - p.v) > 1e-4) {
        const int n = (int)std::clamp(std::ceil((to - from) * 8), 2.0, 48.0);
        for (int k = 1; k < n; ++k) { const double at = from + (to - from) * k / n; put(at, valueAt(a.dots, std::min(at, q.x - 1e-9)), false); }
      }
      put(to, to == q.x ? q.v : valueAt(a.dots, to), false);
      x = to;
    }
    if (x < x1 - 1e-9) put(x1, valueAt(a.dots, x1), false);
    out.back().hold = true;  // it stays there until the next clip
  }
  return out;
}

struct Reader {
  Project& P;
  bool deep;
  double ppq = 96;
  bool wide = false;    // text in two bytes a letter (FL 11.5 on)
  int version = 20;
  std::map<int, Channel> channels;
  std::map<int, Pattern> patterns;
  std::map<int, Arrangement> arrs;
  std::vector<Insert> inserts;
  std::vector<Marker> markers;
  int current = 0;
  size_t slides = 0;
  std::map<int, Auto> autos;                    // by the automation channel
  std::map<int, std::vector<Use>> uses;         // where each lies
  std::map<int, std::vector<Link>> links;       // what each turns
  bool newMixer = false;                        // FL 24.2 on counts the mixer's places from 0x7000
  std::map<std::string, int> lost;              // automation that could not be carried, by what it turns

  std::string text(const std::string& v) const {
    std::string o;
    if (!wide) { o = v.c_str(); return o; }
    for (size_t i = 0; i + 1 < v.size(); i += 2) {
      uint32_t c = le(v, i, 2);
      if (!c) break;
      if (c >= 0xd800 && c < 0xdc00 && i + 3 < v.size()) { c = 0x10000 + ((c - 0xd800) << 10) + (le(v, i + 2, 2) - 0xdc00); i += 2; }
      put8(o, c);
    }
    return o;
  }

  void parse(const std::string& d, size_t at) {
    Channel* ch = nullptr;
    Pattern* pat = nullptr;
    Arrangement* arr = nullptr;
    Insert ins;
    Plug slot;
    bool slotOn = true, inMixer = false;
    int curTempo = 0, track = -1;
    double fine = 0;
    while (at < d.size()) {
      const int id = (uint8_t)d[at++];
      uint32_t v = 0;
      std::string s;
      if (id == 172 && version >= 25) { at += 3; continue; }  // FL 25: three bytes, not four
      if (id < 64) { v = le(d, at, 1); at += 1; }
      else if (id < 128) { v = le(d, at, 2); at += 2; }
      else if (id < 192) { v = le(d, at, 4); at += 4; }
      else {
        uint64_t n = 0;
        for (int shift = 0; at < d.size() && shift < 42; shift += 7) {
          const uint8_t b = (uint8_t)d[at++];
          n |= (uint64_t)(b & 127) << shift;
          if (b < 128) break;
        }
        if (n > d.size() - at) break;
        s = d.substr(at, (size_t)n);
        at += (size_t)n;
      }
      switch (id) {
        case 199: {  // the version of FL Studio, always one byte a letter
          const std::string ver = s.c_str();
          P.app = "FL Studio " + ver.substr(0, ver.find('.', ver.find('.') + 1));
          version = std::atoi(ver.c_str());
          const size_t dot = ver.find('.');
          wide = version > 11 || (version == 11 && dot != std::string::npos && std::atoi(ver.c_str() + dot + 1) >= 5);
          break;
        }
        case 156: if (v >= 10000 && v <= 999000) P.bpm = v / 1000.0; break;
        case 66: curTempo = (int)v; if (curTempo >= 10 && curTempo <= 999) P.bpm = curTempo + fine; break;
        case 93: fine = v / 1000.0; if (curTempo) P.bpm = curTempo + fine; break;
        case 17: if (v >= 1 && v <= 64) P.sigN = (int)v; break;
        case 18: if (v == 2 || v == 4 || v == 8 || v == 16) P.sigD = (int)v; break;
        // channels
        case 64: ch = &channels[(int)v]; ch->iid = (int)v; inMixer = false; break;
        case 21: if (ch) ch->type = (int)v; break;
        case 0: if (ch) ch->on = v != 0; break;
        case 22: if (ch) ch->insert = (int8_t)v; break;
        case 196: if (ch) ch->sample = text(s); break;
        case 135: if (ch && v < 128) ch->root = (int)v; break;
        case 219:
          if (ch && s.size() >= 12) { ch->pan = (int32_t)le(s, 0, 4); ch->vol = le(s, 4, 4); ch->pitch = (int32_t)le(s, 8, 4); }
          break;
        case 201: (inMixer ? slot : ch ? ch->plug : slot).internal = text(s); break;
        case 203: (inMixer ? slot : ch ? ch->plug : slot).name = text(s); break;
        case 213: (inMixer ? slot : ch ? ch->plug : slot).data = s; break;
        case 128: (inMixer ? slot : ch ? ch->plug : slot).color = colorOf(v); break;
        // automation: an automation channel's curve, and (before the channels) what each of them turns
        case 234:
          if (ch && s.size() >= 21) {
            Auto& a = autos[ch->iid];
            a.dots.clear();
            double x = 0;
            const uint32_t n = std::min<uint32_t>(le(s, 17, 4), 5000);
            for (uint32_t i = 0; i < n && 21 + (size_t)i * 24 + 24 <= s.size(); ++i) {
              const size_t o = 21 + (size_t)i * 24;
              double dx = 0, val = 0;
              float t = 0;
              std::memcpy(&dx, &s[o], 8);
              std::memcpy(&val, &s[o + 8], 8);
              std::memcpy(&t, &s[o + 16], 4);
              if (!std::isfinite(dx) || !std::isfinite(val) || !std::isfinite(t) || dx < 0 || dx > 1e6) break;
              x += dx;
              a.dots.push_back({x, std::clamp(val, 0.0, 1.0), std::clamp((double)t, -1.0, 1.0), (uint8_t)s[o + 20]});
            }
          }
          break;
        case 227:
          if (s.size() >= 12) links[(int)le(s, 2, 2)].push_back({(int)le(s, 8, 2), (int)le(s, 10, 2)});
          break;
        // patterns
        case 65: pat = &patterns[(int)v]; break;
        case 193: if (pat) pat->name = text(s); break;
        case 150: if (pat) pat->color = colorOf(v); break;
        case 164: if (pat) pat->len = v; break;
        case 224:
          if (pat) for (size_t i = 0; i + 24 <= s.size() && pat->notes.size() < 200000; i += 24) {
            Note n;
            n.pos = le(s, i, 4);
            n.flags = (int)le(s, i + 4, 2);
            n.channel = (int)le(s, i + 6, 2);
            n.len = le(s, i + 8, 4);
            n.key = (int)le(s, i + 12, 2);
            n.vel = (uint8_t)s[i + 21];
            pat->notes.push_back(n);
          }
          break;
        // markers (of the first arrangement)
        case 148: if (arrs.size() <= 1) markers.push_back({v & 0xffffff, (int)(v >> 24), ""}); break;
        case 205: if (arrs.size() <= 1 && !markers.empty()) markers.back().name = text(s); break;
        // arrangements
        case 99: arr = &arrs[(int)v]; track = -1; break;
        case 100: current = (int)v; break;
        case 241: if (arr) arr->name = text(s); break;
        case 233: if (arr) arr->playlist = s; break;
        case 238: if (arr && s.size() >= 13) { track = (int)le(s, 0, 4) - 1; Track& t = arr->tracks[track]; t.color = colorOf(le(s, 4, 4)); t.on = s[12] != 0; } break;
        case 239: if (arr && track >= 0) arr->tracks[track].name = text(s); break;
        // the mixer: an insert is everything up to its output
        case 236: inMixer = true; ch = nullptr; slot = Plug(); slotOn = true; break;
        case 204: ins.name = text(s); inMixer = true; break;
        case 149: ins.color = colorOf(v); break;
        case 98:
          if (!slot.internal.empty()) {
            if (ins.slots.size() < v + 1 && v < 16) ins.slots.resize(v + 1);
            if (v < ins.slots.size()) ins.slots[v] = {slot, slotOn};
          }
          slot = Plug();
          break;
        case 235: ins.route = s; break;
        case 147: inserts.push_back(ins); ins = Insert(); slot = Plug(); break;
        case 225:  // the mixer's numbers, 12 bytes each
          for (size_t i = 0; i + 12 <= s.size(); i += 12)
            if ((uint8_t)s[i + 4] == 192 && le(s, i + 6, 2) >= 0x7000) newMixer = true;
          for (size_t i = 0; i + 12 <= s.size(); i += 12) {
            const int what = (uint8_t)s[i + 4], where = (int)le(s, i + 6, 2), n = insertOf(where), sl = where & 63;
            const int32_t val = (int32_t)le(s, i + 8, 4);
            if (n < 0 || n >= (int)inserts.size()) continue;
            if (what == 192) inserts[n].vol = val;
            else if (what == 193) inserts[n].pan = val;
            else if (what == 0 && sl < (int)inserts[n].slots.size()) inserts[n].slots[sl].on = val != 0;
          }
          break;
        default: break;
      }
    }
  }

  double beats(double ticks) const { return ticks / ppq; }

  // which mixer insert and slot a place number means: (insert << 6) + slot from a start that moved in FL 24.2
  int insertOf(int where) const {
    if (!newMixer) return where >= 0x2000 && where < 0x4000 ? (where - 0x2000) >> 6 : -1;
    if ((where & ~63) == 0xED40) return (int)inserts.size() - 1;
    return where >= 0x7000 ? (where - 0x7000) >> 6 : -1;
  }

  void playlists(Arrangement& a) {
    // an item is 32 bytes, from FL 21 on 60, from FL 25 on 80, from FL 26 on 88. A pattern's start number is at
    // byte 4 of each: the size is the one at which it is there every time
    const std::string& pl = a.playlist;
    size_t size = version >= 26 ? 88 : version >= 25 ? 80 : version >= 21 ? 60 : 32;
    auto fits = [&](size_t n) {
      if (pl.empty() || pl.size() % n) return false;
      for (size_t i = 0; i < pl.size(); i += n) if (le(pl, i + 4, 2) != 20480) return false;
      return true;
    };
    if (!fits(size))
      for (size_t n : {32, 60, 80, 88}) if (fits(n)) { size = n; break; }
    for (size_t i = 0; i + size <= a.playlist.size() && a.items.size() < 100000; i += size) {
      const std::string& s = a.playlist;
      Item it;
      it.pos = le(s, i, 4);
      it.base = (int)le(s, i + 4, 2);
      it.index = (int)le(s, i + 6, 2);
      it.len = le(s, i + 8, 4);
      it.track = (version >= 13 || (version == 12 && a.tracks.size() > 199) ? 499 : 198) - (int)le(s, i + 12, 2);
      it.flags = (int)le(s, i + 18, 2);
      it.from = le(s, i + 24, 4);
      it.to = le(s, i + 28, 4);
      a.items.push_back(it);
    }
  }

  FNote note(const Note& n) const {
    FNote o;
    o.s = beats(n.pos);
    o.l = beats(n.len ? n.len : ppq / 4);  // the step sequencer writes no length
    o.p = std::clamp(n.key, 0, 127);
    o.v = std::clamp(n.vel / 128.0, 0.0, 1.0);
    return o;
  }

  void run() {
    for (auto& [id, a] : arrs) playlists(a);
    Arrangement* a = nullptr;
    if (auto i = arrs.find(current); i != arrs.end()) a = &i->second;
    else if (!arrs.empty()) a = &arrs.begin()->second;
    const bool arranged = a && !a->items.empty();
    if (arrs.size() > 1) P.notes.push_back(arrs.size() == 2 ? "the second arrangement" : "the other " + std::to_string(arrs.size() - 1) + " arrangements");

    std::map<int, std::vector<FClip>> clips;  // a channel's clips
    auto muted = [&](const Item& it) { auto t = a->tracks.find(it.track); return (it.flags & 0x1000) != 0 || (t != a->tracks.end() && !t->second.on); };
    auto notesOf = [&](const Pattern& p, int iid) {
      FClip c;
      c.name = p.name;
      c.color = p.color;
      for (const Note& n : p.notes) if (n.channel == iid) { c.notes.push_back(note(n)); if (n.flags & 8) ++slides; }
      return c;
    };
    auto longOf = [&](const Pattern& p) {
      double end = p.len;
      if (end <= 0) for (const Note& n : p.notes) end = std::max(end, (double)n.pos + (n.len ? n.len : ppq / 4));
      const double bar = P.sigN * 4.0 / P.sigD;
      return std::max(bar, std::ceil(beats(end) / bar - 1e-6) * bar);
    };
    if (arranged) {
      for (const Item& it : a->items) {
        const double start = beats(it.pos), len = beats(it.len);
        if (len <= 0) continue;
        if (it.index > it.base) {  // a pattern
          auto p = patterns.find(it.index - it.base);
          if (p == patterns.end()) continue;
          for (auto& [iid, ch] : channels) {
            FClip c = notesOf(p->second, iid);
            if (c.notes.empty()) continue;
            c.start = start;
            c.len = len;
            c.off = it.from != 0xffffffffu && it.from != 0xbf800000u ? beats(it.from) : 0;
            c.mute = muted(it);
            clips[iid].push_back(std::move(c));
          }
        } else {
          auto i = channels.find(it.index);
          if (i == channels.end()) continue;
          if (i->second.type == 5) {
            float from = 0;  // here in beats
            std::memcpy(&from, &it.from, 4);
            if (!muted(it)) uses[it.index].push_back({start, len, std::isfinite(from) && from > 0 ? (double)from : 0});
            continue;
          }
          FClip c;
          c.midi = false;
          c.start = start;
          c.len = len;
          float from = 0;  // where in the sound it starts, in milliseconds
          std::memcpy(&from, &it.from, 4);
          if (std::isfinite(from) && from > 0) c.off = from / 1000.0 * P.bpm / 60;
          c.mute = muted(it);
          c.file = deep ? resolve(i->second.sample, c.fileName) : "";
          if (!deep) c.fileName = i->second.sample;
          if (c.fileName.empty()) continue;
          c.name = !i->second.plug.name.empty() ? i->second.plug.name : c.fileName;
          c.pitch = i->second.pitch / 100;
          clips[it.index].push_back(std::move(c));
        }
      }
    } else {  // no playlist: each pattern is a scene
      int row = 0;
      for (auto& [id, p] : patterns) {
        bool any = false;
        for (auto& [iid, ch] : channels) {
          FClip c = notesOf(p, iid);
          if (c.notes.empty()) continue;
          c.scene = row;
          c.len = longOf(p);
          c.loop = true;
          c.loopB = c.len;
          clips[iid].push_back(std::move(c));
          any = true;
        }
        if (any) { P.scenes.push_back({p.name.empty() ? "Pattern " + std::to_string(id) : p.name, 0, p.color}); ++row; }
      }
    }

    // ---- the channels and their mixer inserts
    // where an insert goes on: the mixer insert that is its bus, 0 = the Master
    auto next = [&](int n) {
      const std::string& r = inserts[n].route;
      if (r.empty() || r[0]) return 0;
      for (int k = 1; k < (int)r.size() && k < (int)inserts.size(); ++k) if (r[k] && k != n) return k;
      return 0;
    };
    auto effects = [&](const Insert& in, std::vector<FDevice>& out) {
      for (const Slot& s : in.slots) if (!s.plug.internal.empty()) out.push_back(device(s.plug, s.on, false));
    };
    const bool silent = clips.empty();  // nothing is arranged yet: every channel still opens, as an empty track
    if (silent) {
      for (auto& [iid, ch] : channels) if (ch.type != 5) clips[iid];
      P.notes.push_back("no notes or sound clips in this project yet");
    }
    std::map<int, std::vector<int>> trackOf;             // channel -> its tracks
    std::map<std::pair<int, int>, std::pair<int, int>> slotAt;  // insert, slot -> track (-1 Master), device
    std::map<int, int> insertTrack;                       // insert -> the track that has its level
    auto slotsOf = [&](int n, const Insert& in, const std::vector<FDevice>& out, int track) {
      int at = (int)out.size();
      for (const Slot& s : in.slots) at -= s.plug.internal.empty() ? 0 : 1;
      for (int sl = 0; sl < (int)in.slots.size(); ++sl) if (!in.slots[sl].plug.internal.empty()) slotAt[{n, sl}] = {track, at++};
    };
    std::map<int, int> group;  // insert -> the index of its group (a bus, or an insert several tracks share)
    // how many tracks and buses go into each insert
    std::map<int, int> users;
    {
      std::map<int, bool> seen;
      for (auto& [iid, ch] : channels) {
        if (!clips.count(iid) || ch.insert <= 0 || ch.insert >= (int)inserts.size()) continue;
        ++users[ch.insert];
        for (int n = ch.insert; !seen[n]; ) {
          seen[n] = true;
          const int to = next(n);
          if (!to) break;
          users[to] += 2;  // a bus is a group, also when one thing goes in
          n = to;
        }
      }
    }
    std::function<int(int, int)> bus = [&](int n, int deep) -> int {
      if (auto g = group.find(n); g != group.end()) return g->second;
      const Insert& in = inserts[n];
      FTrack g;
      g.kind = FTrack::Group;
      g.id = "flins" + std::to_string(n);
      g.name = !in.name.empty() ? in.name : "Insert " + std::to_string(n);
      g.color = in.color;
      g.vol = faderGain(in.vol);
      g.pan = std::clamp(in.pan / 6400, -1.0, 1.0);
      effects(in, g.devices);
      const int at = (int)P.tracks.size();
      group[n] = insertTrack[n] = at;
      slotsOf(n, in, g.devices, at);
      P.tracks.push_back(std::move(g));
      if (const int to = next(n); to && deep < 16) { const int up = bus(to, deep + 1); 
        int q = up;  // an insert that leads back to itself stays outside
        for (int k = 0; q >= 0 && q != at && k < 64; ++k) q = P.tracks[q].parent;
        if (q != at) P.tracks[at].parent = up; }
      return at;
    };
    for (auto& [iid, ch] : channels) {
      auto mine = clips.find(iid);
      if (mine == clips.end()) continue;
      const Insert* in = ch.insert > 0 && ch.insert < (int)inserts.size() ? &inserts[ch.insert] : nullptr;
      const bool shared = in && users[ch.insert] > 1;
      if (shared) bus(ch.insert, 0);
      FTrack t;
      t.id = "flch" + std::to_string(iid);
      bool notes = false, sound = false;
      for (auto& c : mine->second) (c.midi ? notes : sound) = true;
      t.kind = notes ? FTrack::Midi : FTrack::Audio;
      t.name = !ch.plug.name.empty() ? ch.plug.name : in && !in->name.empty() ? in->name : !ch.plug.internal.empty() ? ch.plug.internal : "Channel " + std::to_string(iid + 1);
      if (t.name == "Fruity Wrapper")  // a channel nobody renamed: the plug-in's own name
        if (const std::string own = device(ch.plug, true, true).name; !own.empty()) t.name = own;
      t.color = ch.plug.color;
      t.mute = !ch.on;
      t.vol = channelGain(ch.vol);
      t.pan = std::clamp((ch.pan - 6400) / 6400, -1.0, 1.0);
      if (notes) {
        if (!ch.plug.internal.empty()) t.devices.push_back(device(ch.plug, true, true));
        else if (!ch.sample.empty()) {
          FDevice d;
          d.kind = "flstudio:Sampler";
          d.name = "Sampler";
          d.instrument = true;
          FSample sm;
          sm.file = deep ? resolve(ch.sample, sm.fileName) : "";
          if (!deep) sm.fileName = ch.sample;
          sm.root = ch.root;
          d.samples.push_back(sm);
          d.num["Globals/PlaybackMode"] = 1;
          d.num["VolumeAndPan/Volume"] = -12;
          t.devices.push_back(d);
        }
      }
      if (shared) t.parent = group[ch.insert];
      else if (in) {  // its own insert: the insert's level, pan and effects are the track's
        t.vol *= faderGain(in->vol);
        t.pan = std::clamp(t.pan + in->pan / 6400, -1.0, 1.0);
        effects(*in, t.devices);
        if (const int to = next(ch.insert); to) t.parent = bus(to, 0);
      }
      // a channel with both notes and sound clips: the clips go to a track of their own
      FTrack extra;
      if (notes && sound) {
        extra = t;
        extra.kind = FTrack::Audio;
        extra.id += "a";
        extra.devices.clear();
        for (auto& c : mine->second) if (!c.midi) extra.clips.push_back(c);
      }
      for (auto& c : mine->second) if (c.midi == notes) t.clips.push_back(std::move(c));
      if (!shared && in) { insertTrack[ch.insert] = (int)P.tracks.size(); slotsOf(ch.insert, *in, t.devices, (int)P.tracks.size()); }
      trackOf[iid].push_back((int)P.tracks.size());
      if (notes && sound) trackOf[iid].push_back((int)P.tracks.size() + 1);
      P.tracks.push_back(std::move(t));
      if (notes && sound) P.tracks.push_back(std::move(extra));
    }
    if (!inserts.empty()) {
      P.masterVol = std::clamp(faderGain(inserts[0].vol), 0.0, 4.0);
      effects(inserts[0], P.masterDevices);
      slotsOf(0, inserts[0], P.masterDevices, -1);
    }
    automate(trackOf, insertTrack, slotAt);
    inOrder();
    // buses nothing plays into (they only take sends): their effects stay behind
    int left = 0;
    for (int n = 1; n < (int)inserts.size(); ++n)
      if (!insertTrack.count(n) && users.count(n) == 0)
        for (const Slot& s : inserts[n].slots) if (!s.plug.internal.empty()) { ++left; break; }
    if (left) P.notes.push_back("effects on " + std::to_string(left) + (left == 1 ? " mixer insert" : " mixer inserts") + " no channel goes into (send buses)");
    for (const Marker& m : markers) if (m.type == 0) P.markers.push_back({beats(m.pos), m.name, 0});
    std::stable_sort(P.markers.begin(), P.markers.end(), [](const FMarker& x, const FMarker& y) { return x.b < y.b; });
    std::string gone;
    for (auto& [what, n] : lost) gone += (gone.empty() ? "" : ", ") + what + (n > 1 ? " \xc3\x97" + std::to_string(n) : "");
    if (!gone.empty()) P.notes.push_back("automation of " + gone);
    if (slides) P.notes.push_back("slide notes play as notes");
    P.notes.push_back("sends between mixer inserts: check levels");
  }

  // each group directly before what is in it
  void inOrder() {
    std::vector<int> order, at(P.tracks.size(), -1);
    std::function<void(int)> add = [&](int parent) {
      for (int i = 0; i < (int)P.tracks.size(); ++i)
        if (P.tracks[i].parent == parent && at[i] < 0) { at[i] = (int)order.size(); order.push_back(i); add(i); }
    };
    add(-1);
    for (int i = 0; i < (int)P.tracks.size(); ++i) if (at[i] < 0) { at[i] = (int)order.size(); order.push_back(i); }
    std::vector<FTrack> out;
    for (int i : order) {
      out.push_back(std::move(P.tracks[i]));
      if (out.back().parent >= 0) out.back().parent = at[out.back().parent];
    }
    P.tracks = std::move(out);
  }

  // every automation clip that lies in the playlist, on the knob it turns
  void automate(const std::map<int, std::vector<int>>& trackOf, const std::map<int, int>& insertTrack,
                const std::map<std::pair<int, int>, std::pair<int, int>>& slotAt) {
    int serial = 0;
    for (auto& [iid, where] : uses) {
      auto a = autos.find(iid);
      auto l = links.find(iid);
      if (a == autos.end() || a->second.dots.empty()) continue;
      if (auto c = channels.find(iid); c != channels.end()) {  // its part of the target's range is where a channel keeps pan and level
        a->second.lo = std::clamp(c->second.pan / 12800.0, 0.0, 1.0);
        a->second.hi = std::clamp(c->second.vol / 12800.0, 0.0, 1.0);
      }
      if (l == links.end()) { ++lost["unlinked knobs"]; continue; }
      for (const Link& k : l->second) {
        const bool plug = (k.param & 0x8000) != 0;
        const int n = k.param & 0x7fff;
        auto put = [&](std::vector<FAuto>& to, const std::string& target, const std::function<double(double)>& conv, bool curved) {
          FAuto f;
          f.target = target;
          f.pts = series(a->second, where, conv, curved);
          if (!f.pts.empty()) to.push_back(std::move(f));
        };
        // a plug-in's parameter n: FL counts them in its own order, the VST3 settings say which id each one is
        auto knob = [&](FDevice& d, std::vector<FAuto>& to) {
          if (d.kind == "flstudio:Fruity Parametric EQ 2") {
            if (n != 35) { ++lost["EQ band sweeps"]; return; }
            d.knob["flpeq"] = "Main";
            put(to, "flpeq", [](double v) { return v * 36 - 18; }, false);
            return;
          }
          const std::string ids = d.str("flparams");
          if (d.plugFormat != "vst3" || ids.size() < 4 || (uint32_t)n >= le(ids, 0, 4) || 4 + (size_t)n * 4 + 4 > ids.size()) {
            ++lost[d.kind == "daw:plugin" ? "plug-in knobs (not VST3)" : d.name + " knobs"];
            return;
          }
          const std::string target = "flp" + std::to_string(++serial);
          d.knob[target] = "p" + std::to_string(le(ids, 4 + (size_t)n * 4, 4));
          put(to, target, [](double v) { return v; }, false);
        };
        if (k.dest < 0x1000) {  // a channel
          auto t = trackOf.find(k.dest);
          if (t == trackOf.end()) { ++lost["silent channels"]; continue; }
          const Channel& ch = channels[k.dest];
          if (plug) {
            FTrack& tr = P.tracks[t->second.front()];
            if (!tr.devices.empty() && tr.devices.front().instrument) knob(tr.devices.front(), tr.autos);
            else ++lost["instrument knobs"];
          } else if (n == 0 || n == 1) {
            for (int i : t->second) {
              FTrack& tr = P.tracks[i];
              // the track's level also holds its insert's: keep that part
              const double rest = channelGain(ch.vol) > 0 ? tr.vol / channelGain(ch.vol) : 1;
              const double panRest = tr.pan - std::clamp((ch.pan - 6400) / 6400, -1.0, 1.0);
              if (n == 0) put(tr.autos, "vol", [rest](double v) { return channelGain(v * 12800) * rest; }, true);
              else put(tr.autos, "pan", [panRest](double v) { return std::clamp(v * 2 - 1 + panRest, -1.0, 1.0); }, false);
            }
          } else ++lost[n == 4 ? "channel pitch" : "other channel knobs"];
        } else if (k.dest == 0x4000) {  // the song itself
          if (k.param != 5) { ++lost[k.param == 2 ? "master pitch" : "song knobs"]; continue; }
          const std::vector<FPt> pts = series(a->second, where, [](double v) { return 10 + v * 512; }, false);
          if (pts.empty()) continue;
          for (const FPt& q : pts)
            if (q.b <= 1e-9) P.bpm = q.v;
            else P.tempo.push_back({q.b, q.v, !q.hold});
          P.tempoRamp0 = !pts.front().hold;
        } else {
          const int ins = insertOf(k.dest), sl = k.dest & 63;
          if (ins < 0 || ins >= (int)inserts.size()) { ++lost["other knobs"]; continue; }
          if (plug) {
            auto s = slotAt.find({ins, sl});
            if (s == slotAt.end()) {
              if (sl < (int)inserts[ins].slots.size() && !inserts[ins].slots[sl].plug.internal.empty()) ++lost["effects on send buses"];
              continue;  // else the slot is empty: it turns nothing in FL either
            }
            const auto [track, dev] = s->second;
            std::vector<FDevice>& chain = track < 0 ? P.masterDevices : P.tracks[track].devices;
            if (dev >= 0 && dev < (int)chain.size()) knob(chain[dev], track < 0 ? P.masterAutos : P.tracks[track].autos);
          } else if (n == 0x1fc0 || n == 0x1fc1) {
            auto t = insertTrack.find(ins);
            if (t == insertTrack.end()) { ++lost[ins == 0 ? "Master level or pan" : "send bus level or pan"]; continue; }
            FTrack& tr = P.tracks[t->second];
            const Insert& in = inserts[ins];
            const double rest = faderGain(in.vol) > 0 ? tr.vol / faderGain(in.vol) : 1;
            const double panRest = tr.pan - std::clamp(in.pan / 6400, -1.0, 1.0);
            if (n == 0x1fc0) put(tr.autos, "vol", [rest](double v) { return faderGain(v * 16000) * rest; }, true);
            else put(tr.autos, "pan", [panRest](double v) { return std::clamp(v * 2 - 1 + panRest, -1.0, 1.0); }, false);
          } else ++lost[n == 0x1f01 ? "effect mix" : n == 0x1f00 ? "effect on/off" : n >= 0x1f40 && n < 0x1fc0 ? "send levels" : "mixer EQ and other mixer knobs"];
        }
      }
    }
  }

  // FL writes "%FLStudioFactoryData%/..." for its own sounds
  std::string resolve(std::string file, std::string& name) const {
    std::replace(file.begin(), file.end(), '\\', '/');
    if (!file.empty() && file[0] == '%') {
      const size_t e = file.find('%', 1);
      const std::string key = file.substr(1, e == std::string::npos ? 0 : e - 1), rest = e == std::string::npos ? "" : file.substr(e + 1);
      std::vector<std::string> roots;
      const char* home = std::getenv("HOME");
      if (key == "FLStudioFactoryData") roots = {"/Applications/FL Studio 2024.app/Contents/Resources/FL", "/Applications/FL Studio 2025.app/Contents/Resources/FL",
                                                 "/Applications/FL Studio.app/Contents/Resources/FL", "C:/Program Files/Image-Line/FL Studio 2024", "C:/Program Files/Image-Line/FL Studio 2025"};
      else if (home) roots = {std::string(home) + "/Documents/Image-Line/FL Studio"};
      // what follows the %folder% stays inside it: one that climbs out is looked for by its name in the project only
      if (("/" + rest + "/").find("/../") != std::string::npos) return findSound(P.folder, bareName(file), name);
      std::error_code ec;
      for (auto& r : roots) if (fs::is_regular_file(fs::u8path(r + rest), ec)) { file = r + rest; break; }
    }
    return findSound(P.folder, file, name);
  }
};
}  // namespace

bool isFlStudioProject(const std::string& path) { return endsIn(path, ".flp"); }

bool readFlStudio(const std::string& path, Project& out, std::string& err, bool deep) {
  std::string d;
  if (!readBytes(path, d)) { err = "cannot be read"; return false; }
  if (d.size() < 22 || d.compare(0, 4, "FLhd") != 0 || d.compare(14, 4, "FLdt") != 0) { err = "is not an FL Studio project"; return false; }
  const uint32_t ppq = le(d, 12, 2);
  if (ppq < 1) { err = "is damaged"; return false; }
  const fs::path file = fs::u8path(path);
  out.app = "FL Studio";
  out.name = utf8(file.stem());
  out.file = path;
  out.folder = utf8(fs::absolute(file).parent_path());
  Reader r{out, deep};
  r.ppq = ppq;
  r.parse(d, 22);
  r.run();
  if (out.tracks.empty()) { err = "has no channels"; return false; }
  return true;
}

}  // namespace fn::imports
