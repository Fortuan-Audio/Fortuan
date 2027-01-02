// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 10): Standard MIDI File writer / small reader (see midi_file.h).
#include "pianoroll/midi_file.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "files/note_rec.h"
#include "pianoroll/glide.h"

namespace fn::pr {

namespace {
constexpr int TPQ = 480;
constexpr uint32_t kMaxDelta = 0x0fffffff;
void be32(std::string& o, uint32_t v) { for (int i = 3; i >= 0; --i) o += char((v >> (8 * i)) & 0xff); }
void be16(std::string& o, uint32_t v) { o += char((v >> 8) & 0xff); o += char(v & 0xff); }
void vlq(std::string& o, uint32_t v) {
  char b[5];
  int n = 0;
  b[n++] = char(v & 0x7f);
  while (v >>= 7) b[n++] = char((v & 0x7f) | 0x80);
  while (n--) o += b[n];
}
struct Ev { uint32_t t; int order; std::string bytes; };
// MPE: channel 1 is for the whole track (its plain notes), 2 to 16 are fingers, the one that has been up the longest plays next
void fingers(std::vector<Ev>& ev, std::vector<song::Song::ENote>& notes, int plain) {
  auto cc = [](int ch, int num, int v) { return std::string{char(0xB0 | ch), char(num), char(v)}; };
  for (Ev& e : ev) if (((uint8_t)e.bytes[0] & 15) == plain) e.bytes[0] = char((uint8_t)e.bytes[0] & 0xF0);
  for (const auto& [num, v] : {std::pair{101, 0}, {100, 6}, {6, 15}}) ev.push_back({0, -1, cc(0, num, v)});
  for (int ch = 1; ch < 16; ++ch) for (const auto& [num, v] : {std::pair{101, 0}, {100, 0}, {6, 48}}) ev.push_back({0, -1, cc(ch, num, v)});
  std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.s < b.s; });
  double up[16] = {};
  for (const auto& n : notes) {
    int ch = 1;
    for (int c = 2; c < 16; ++c) if (up[c] < up[ch]) ch = c;
    up[ch] = std::max(up[ch], n.s + n.l);
    const uint32_t t0 = (uint32_t)std::lround(n.s * TPQ), t1 = std::max(t0 + 1, (uint32_t)std::lround((n.s + n.l) * TPQ));
    const Glide bend = glideOf(n), pad = padOf(n);
    const Glide press = pressOf(n);
    int was[3] = {-1, -1, -1};
    for (uint32_t t = t0;; t += 8) {
      t = std::min(t, t1 - 1);  // (what comes with the note's end is the next note's)
      const double at = t == t0 ? 0 : t == t1 - 1 ? 1 : double(t - t0) / (t1 - t0);
      const int b = std::clamp((int)std::lround(8192 + glideAt(bend, at) / 48 * 8192), 0, 16383);
      const int p = press.empty() ? 0 : std::clamp((int)std::lround((padAt(press, at) - .45) / .55 * 127), 0, 127);  // as a keyboard sends it (ctl/hub.cpp, sendPress)
      const double s = padAt(pad, at);
      const int y = std::clamp((int)std::lround(s <= .5 ? 128 * s : 64 + 126 * (s - .5)), 0, 127);
      const int order = t == t0 ? 1 : 4;  // where the finger is, before its note
      if (b != was[0]) ev.push_back({t, order, {char(0xE0 | ch), char(b & 127), char(b >> 7)}});
      if (p != was[1] && (!press.empty() || was[1] < 0)) ev.push_back({t, order, {char(0xD0 | ch), char(p)}});
      if (y != was[2]) ev.push_back({t, order, cc(ch, 74, y)});
      was[0] = b, was[1] = p, was[2] = y;
      if (t == t1 - 1) break;
    }
    ev.push_back({t0, 3, {char(0x90 | ch), char(n.p), char(std::clamp((int)std::lround(n.v * 127), 1, 127))}});
    ev.push_back({t1, 0, {char(0x80 | ch), char(n.p), char(0)}});
  }
}
std::string chunk(const std::vector<Ev>& in, const std::string& name) {
  std::vector<Ev> ev = in;
  std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.t < b.t || (a.t == b.t && a.order < b.order); });
  std::string d;
  if (!name.empty()) { vlq(d, 0); d += "\xff\x03"; vlq(d, (uint32_t)name.size()); d += name; }
  uint32_t last = 0;
  for (const Ev& e : ev) {
    while (e.t - last > kMaxDelta) {
      vlq(d, kMaxDelta);
      d.append("\xff\x01\0", 3);  // an empty text event advances the clock across a long gap
      last += kMaxDelta;
    }
    vlq(d, e.t - last);
    last = e.t;
    d += e.bytes;
  }
  vlq(d, 0);
  d += std::string("\xff\x2f\x00", 3);
  std::string o = "MTrk";
  be32(o, (uint32_t)d.size());
  return o + d;
}
}  // namespace

std::string midiFile(const song::Song& s, const std::vector<std::string>& ids) {
  std::vector<std::string> trks;
  int count = 0;
  for (size_t ti = 0; ti < s.tracks.size(); ++ti) {
    const song::Track& t = s.tracks[ti];
    std::vector<Ev> ev;
    std::vector<song::Song::ENote> moved;  // at song beats: they bend, press or slide
    int ch = (int)(trks.size() % 16);
    if (ch == 9) ch = 10;  // keep channel 10 for drums out of the way
    for (const song::Clip& c : t.clips) {
      if (!c.midi || c.mute) continue;
      if (!ids.empty() && std::find(ids.begin(), ids.end(), c.id) == ids.end()) continue;
      for (const auto& n : s.clipNotes(c.id)) {
        if (n.m) continue;
        double a = std::max(n.s, c.off), b = std::min(n.s + n.l, c.off + c.len);
        if (b <= a) continue;
        double sb = c.start + (a - c.off), eb = c.start + (b - c.off);
        uint32_t t0 = (uint32_t)std::lround(sb * TPQ), t1 = std::max(t0 + 1, (uint32_t)std::lround(eb * TPQ));
        int v = std::clamp((int)std::lround(n.v * 127), 1, 127);
        if (n.raw.isObj() && n.raw.get("nex").isObj()) {
          moved.push_back(n);
          trimExpression(moved.back(), a, b);
          moved.back().s = sb;
          moved.back().l = eb - sb;
          ++count;
          continue;
        }
        ev.push_back({t0, 3, {char(0x90 | ch), char(n.p), char(v)}});
        ev.push_back({t1, 0, {char(0x80 | ch), char(n.p), char(0)}});
        ++count;
      }
    }
    if (!moved.empty()) fingers(ev, moved, ch);
    if (!ev.empty()) trks.push_back(chunk(ev, t.name));
  }
  if (!count) return "";
  // the tempo track
  std::vector<Ev> te;
  auto tempo = [&](double beat, double bpm) {
    const uint32_t us = std::min<uint32_t>(0xffffff, (uint32_t)std::lround(60e6 / std::max(1.0, bpm)));
    te.push_back({(uint32_t)std::lround(beat * TPQ), 0, {char(0xff), char(0x51), char(3), char((us >> 16) & 0xff), char((us >> 8) & 0xff), char(us & 0xff)}});
  };
  const std::vector<song::TempoPt>& T = s.tempo.pts;
  for (size_t i = 0; i < T.size(); ++i) {
    if (!T[i].ramp || i + 1 >= T.size()) { tempo(T[i].b, T[i].bpm); continue; }
    // a glide: the format only knows jumps, so steps whose length in time is the glide's own
    const double L = T[i + 1].b - T[i].b;
    const int k = std::max(1, (int)std::ceil(L * 4 - 1e-9));
    for (int j = 0; j < k; ++j) {
      const double a = T[i].b + L * j / k, b = T[i].b + L * (j + 1) / k;
      tempo(a, (b - a) * 60 / s.tempo.span(a, b));
    }
  }
  for (const song::SigPt& g : s.sigs.list)
    te.push_back({(uint32_t)std::lround(g.b * TPQ), 1, {char(0xff), char(0x58), char(4), char(g.n), char(std::clamp((int)std::lround(std::log2(std::max(1, g.d))), 0, 7)), char(24), char(8)}});
  std::string o = "MThd";
  be32(o, 6);
  be16(o, 1);
  be16(o, (uint32_t)trks.size() + 1);
  be16(o, TPQ);
  o += chunk(te, s.name);
  for (auto& t : trks) o += t;
  return o;
}

std::vector<MidiNote> readMidi(const std::string& b, double* bpm, MidiTime* time) {
  std::vector<MidiNote> r;
  auto u8 = [&](size_t i) { return i < b.size() ? (uint8_t)b[i] : 0; };
  if (b.size() < 14 || b.compare(0, 4, "MThd")) return r;
  int ntr = u8(10) << 8 | u8(11), tpq = u8(12) << 8 | u8(13);
  if (tpq <= 0 || (tpq & 0x8000)) return r;  // frames instead of beats: no song position to read
  MidiTime tm;
  size_t p = 14;
  for (int tr = 0; tr < ntr && p + 8 <= b.size(); ++tr) {
    uint32_t len = uint32_t(u8(p + 4)) << 24 | u8(p + 5) << 16 | u8(p + 6) << 8 | u8(p + 7);
    size_t q = p + 8;
    const size_t end = q + std::min<size_t>(len, b.size() - q);
    auto readVlq = [&](uint32_t& v) {
      v = 0;
      for (int i = 0; i < 4 && q < end; ++i) {
        const uint8_t c = u8(q++);
        v = (v << 7) | (c & 0x7f);
        if (!(c & 0x80)) return true;
      }
      return false;
    };
    uint64_t t = 0;
    uint8_t run = 0;
    std::map<int, std::vector<std::pair<int, uint64_t>>> on;  // channel and key: velocity, tick
    const size_t first = r.size();
    std::vector<int> chOf;                                    // of each of this track's notes
    struct Move { uint64_t t; int kind; float v; };           // 0 bend (-1..1), 1 pressure, 2 slide
    std::vector<Move> moves[16];
    int range[16], hi[16], lo[16];
    std::fill(range, range + 16, 48);
    std::fill(hi, hi + 16, 127);
    std::fill(lo, lo + 16, 127);
    bool mpe = false;                                         // it says so
    while (q < end) {
      uint32_t d = 0;
      if (!readVlq(d) || q == end) break;
      t += d;
      uint8_t st = u8(q);
      if (st & 0x80) ++q; else st = run;
      if (st == 0xff || st == 0xf0 || st == 0xf7) {
        run = 0;
        if (st == 0xff && q == end) break;
        const uint8_t ty = st == 0xff ? u8(q++) : 0;
        uint32_t l;
        if (!readVlq(l) || l > end - q) break;
        if (ty == 0x2f) break;
        if (ty == 0x51 && l >= 3) {
          const int us = u8(q) << 16 | u8(q + 1) << 8 | u8(q + 2);
          if (us > 0) tm.tempo.push_back({t / double(tpq), 60e6 / us, false, 0});
        }
        if (ty == 0x58 && l >= 2 && u8(q) > 0 && u8(q + 1) <= 6) tm.sigs.push_back({t / double(tpq), u8(q), 1 << u8(q + 1), 0});
        q += l;
        continue;
      }
      if (st < 0x80 || st >= 0xf0) break;
      run = st;
      const size_t data = (st & 0xf0) == 0xc0 || (st & 0xf0) == 0xd0 ? 1 : 2;
      if (data > end - q) break;
      const uint8_t k = u8(q++), v = data == 2 ? u8(q++) : 0;
      if ((k | v) & 0x80) break;
      const int ch = st & 15, key = ch << 7 | k;
      if ((st & 0xf0) == 0x90 && v) on[key].push_back({v, t});
      else if (((st & 0xf0) == 0x80 || (st & 0xf0) == 0x90) && !on[key].empty()) {
        auto [vel, t0] = on[key].front();
        on[key].erase(on[key].begin());
        r.push_back({tr, t0 / double(tpq), std::max<uint64_t>(1, t - t0) / double(tpq), k, vel});
        chOf.push_back(ch);
      } else if ((st & 0xf0) == 0xe0) moves[ch].push_back({t, 0, (float)(((v & 127) << 7 | (k & 127)) - 8192) / 8192.f});
      else if ((st & 0xf0) == 0xd0) moves[ch].push_back({t, 1, .45f + .55f * (k & 127) / 127.f});
      else if ((st & 0xf0) == 0xb0) {
        if (k == 74) moves[ch].push_back({t, 2, v <= 64 ? v / 128.f : .5f + (v - 64) / 126.f});
        else if (k == 101) hi[ch] = v;
        else if (k == 100) lo[ch] = v;
        else if (k == 6 && hi[ch] == 0 && lo[ch] == 0) range[ch] = std::min<int>(v, 96);
        else if (k == 6 && hi[ch] == 0 && lo[ch] == 6 && ch == 0) mpe = v > 0;
      }
    }
    // the notes of an MPE track, each with what its channel did while it sounded
    if (mpe) for (size_t i = first; i < r.size(); ++i) {
      const int ch = chOf[i - first];
      if (ch == 0) continue;
      files::RecNote n;
      n.s = r[i].beat;
      n.e = r[i].beat + std::max(1e-6, r[i].len);
      float now[3] = {0, .45f, .5f};
      auto add = [&](double b, int kind, float x) { (kind == 0 ? n.bend : kind == 1 ? n.press : n.slide).emplace_back(b, kind == 0 ? std::clamp(x * range[ch], -48.f, 48.f) : x); };
      bool begun = false, pressed = false;
      auto begin = [&] { if (!begun) for (int k = 0; k < 3; ++k) add(n.s, k, now[k]); begun = true; };
      for (const Move& m : moves[ch]) {
        const double b = m.t / double(tpq);
        if (b >= n.e - 1e-9) break;
        if (b <= n.s + 1e-9) { now[m.kind] = m.v; continue; }
        begin();
        add(b, m.kind, m.v);
      }
      begin();
      for (auto& x : n.press) pressed = pressed || x.second > .451f;
      if (!pressed) n.press.clear();
      r[i].raw = files::exprOf(n);
    }
    p = end;
  }
  auto byBeat = [](const auto& x, const auto& y) { return x.b < y.b; };
  std::stable_sort(tm.tempo.begin(), tm.tempo.end(), byBeat);
  std::stable_sort(tm.sigs.begin(), tm.sigs.end(), byBeat);
  if (!tm.tempo.empty() && tm.tempo[0].b > 0) tm.tempo.insert(tm.tempo.begin(), {0, 120, false, 0});  // the format's own defaults
  if (!tm.sigs.empty() && tm.sigs[0].b > 0) tm.sigs.insert(tm.sigs.begin(), {0, 4, 4, 0});
  if (bpm && !tm.tempo.empty()) *bpm = tm.tempo[0].bpm;
  if (time) *time = std::move(tm);
  return r;
}

}  // namespace fn::pr
