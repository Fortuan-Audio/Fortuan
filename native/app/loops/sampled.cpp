// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "loops/sampled.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

#include "files/audio.h"
#include "files/ogg.h"
#include "samples/library.h"

namespace fs = std::filesystem;

namespace fn::loops {
namespace {
constexpr size_t kMostFloats = 64u << 20;  // 256 MB of sound: it goes into the song and into memory
constexpr size_t kMostZones = 4096;

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
std::string low(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string endOf(const std::string& path) { return low(str(u8(path).extension())); }

uint16_t u16(const char* p) { return (uint16_t)((uint8_t)p[0] | (uint8_t)p[1] << 8); }
uint32_t u32(const char* p) { return (uint32_t)u16(p) | (uint32_t)u16(p + 2) << 16; }

size_t floatsOf(const SampleSound& s) { return s.L.size() + s.R.size(); }

// Loudness steps, then keys, are left out until the sound fits; the neighbour takes over what the one left out played.
// `size(sound)` = how many numbers a sound takes
template <class Size> bool thin(std::vector<SampledZone>& z, Size size) {
  auto total = [&] {
    std::set<int> seen;
    size_t n = 0;
    for (const auto& a : z) if (seen.insert(a.sound).second) n += size(a.sound);
    return n;
  };
  // the two neighbours that are the narrowest together: always the narrowest one alone would join all of them to the lowest
  auto closest = [](const std::vector<std::pair<int, int>>& v) {
    size_t k = 1;
    for (size_t i = 2; i < v.size(); ++i) if (v[i].second - v[i - 1].first < v[k].second - v[k - 1].first) k = i;
    return k;
  };
  bool any = false;
  while (total() > kMostFloats) {
    std::map<std::pair<int, int>, std::set<std::pair<int, int>>> steps;  // keys -> loudness steps
    for (const auto& a : z) steps[{a.lo, a.hi}].insert({a.vlo, a.vhi});
    auto most = std::max_element(steps.begin(), steps.end(), [](auto& a, auto& b) { return a.second.size() < b.second.size(); });
    if (most != steps.end() && most->second.size() > 1) {
      const std::vector<std::pair<int, int>> v(most->second.begin(), most->second.end());
      const size_t k = closest(v);
      const auto gone = v[k], next = v[k - 1];
      const auto keys = most->first;
      std::erase_if(z, [&](auto& a) { return a.lo == keys.first && a.hi == keys.second && a.vlo == gone.first && a.vhi == gone.second; });
      for (auto& a : z)
        if (a.lo == keys.first && a.hi == keys.second && a.vlo == next.first && a.vhi == next.second) { a.vlo = std::min(a.vlo, gone.first); a.vhi = std::max(a.vhi, gone.second); }
    } else if (steps.size() > 1) {
      std::vector<std::pair<int, int>> v;
      for (auto& s : steps) v.push_back(s.first);
      const size_t k = closest(v);
      const auto gone = v[k], next = v[k - 1];
      std::erase_if(z, [&](auto& a) { return a.lo == gone.first && a.hi == gone.second; });
      for (auto& a : z) if (a.lo == next.first && a.hi == next.second) a.hi = std::max(a.hi, gone.second);
    } else return any;
    any = true;
  }
  return any;
}

// ------------------------------------------------------------------------------------------------ SoundFont

struct Header { char name[21] = {}; int program = 0, bank = 0; size_t bag = 0; };
struct Shdr { std::string name; uint32_t start = 0, end = 0, ls = 0, le = 0, rate = 0; int root = 60, fine = 0, type = 0; };
struct Font {
  std::ifstream f;
  uint64_t smpl = 0, smplLen = 0;
  std::vector<Header> presets, insts;        // the last one only ends the list
  std::vector<std::array<uint16_t, 2>> pbag, ibag, pgen, igen;
  std::vector<Shdr> samples;
};

bool openFont(const std::string& path, Font& o, std::string& err) {
  err = "this SoundFont could not be read";
  o.f.open(u8(path), std::ios::binary);
  char h[12];
  if (!o.f.read(h, 12) || std::memcmp(h, "RIFF", 4) || std::memcmp(h + 8, "sfbk", 4)) return false;
  std::error_code ec;
  const uint64_t size = fs::file_size(u8(path), ec);
  std::string pdta;
  for (uint64_t at = 12; at + 12 <= size;) {
    o.f.clear();
    o.f.seekg((std::streamoff)at);
    if (!o.f.read(h, 12)) break;
    const uint64_t len = std::min<uint64_t>(u32(h + 4), size - at - 8);
    if (!std::memcmp(h + 8, "sdta", 4)) {
      for (uint64_t k = at + 12; k + 8 <= at + 8 + len;) {
        char c[8];
        o.f.seekg((std::streamoff)k);
        if (!o.f.read(c, 8)) break;
        if (!std::memcmp(c, "smpl", 4)) { o.smpl = k + 8; o.smplLen = std::min<uint64_t>(u32(c + 4), size - k - 8); }
        k += 8 + (uint64_t)u32(c + 4) + (u32(c + 4) & 1);
      }
    } else if (!std::memcmp(h + 8, "pdta", 4) && len >= 4 && len < 64u << 20) {
      pdta.resize((size_t)len - 4);
      if (!o.f.read(pdta.data(), (std::streamsize)pdta.size())) return false;
    }
    at += 8 + len + (len & 1);
  }
  if (pdta.empty() || !o.smplLen) return false;
  auto heads = [](const char* p, size_t n, size_t each, bool preset) {
    std::vector<Header> v;
    for (size_t i = 0; i < n; ++i, p += each) {
      Header a;
      std::memcpy(a.name, p, 20);
      if (preset) { a.program = u16(p + 20); a.bank = u16(p + 22); a.bag = u16(p + 24); } else a.bag = u16(p + 20);
      v.push_back(a);
    }
    return v;
  };
  auto pairs = [](const char* p, size_t n) {
    std::vector<std::array<uint16_t, 2>> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = {u16(p + i * 4), u16(p + i * 4 + 2)};
    return v;
  };
  for (size_t at = 0; at + 8 <= pdta.size();) {
    const char* p = pdta.data() + at;
    const size_t len = std::min<size_t>(u32(p + 4), pdta.size() - at - 8);
    const std::string id(p, 4);
    p += 8;
    if (id == "phdr") o.presets = heads(p, len / 38, 38, true);
    else if (id == "inst") o.insts = heads(p, len / 22, 22, false);
    else if (id == "pbag") o.pbag = pairs(p, len / 4);
    else if (id == "ibag") o.ibag = pairs(p, len / 4);
    else if (id == "pgen") o.pgen = pairs(p, len / 4);
    else if (id == "igen") o.igen = pairs(p, len / 4);
    else if (id == "shdr") {
      for (size_t i = 0; i < len / 46; ++i, p += 46) {
        Shdr s;
        s.name.assign(p, strnlen(p, 20));
        s.start = u32(p + 20); s.end = u32(p + 24); s.ls = u32(p + 28); s.le = u32(p + 32); s.rate = u32(p + 36);
        s.root = (uint8_t)p[40]; s.fine = (int8_t)p[41]; s.type = u16(p + 44);
        o.samples.push_back(std::move(s));
      }
    }
    at += 8 + len + (len & 1);
  }
  if (o.presets.size() < 2 || o.insts.size() < 2 || o.samples.empty()) { err = "this SoundFont has no instruments"; return false; }
  err.clear();
  return true;
}

std::vector<size_t> order(const Font& f) {  // presets by bank and program, the end mark left out
  std::vector<size_t> v;
  for (size_t i = 0; i + 1 < f.presets.size(); ++i) v.push_back(i);
  std::stable_sort(v.begin(), v.end(), [&](size_t a, size_t b) { return std::pair(f.presets[a].bank, f.presets[a].program) < std::pair(f.presets[b].bank, f.presets[b].program); });
  return v;
}

using Gens = std::map<int, int>;  // generator -> value (ranges: low byte = from, high byte = to)

// the zones of a preset or an instrument: `last` = the generator that names what a zone plays; one without it, in front, is for all
std::vector<Gens> bagsOf(const std::vector<std::array<uint16_t, 2>>& bags, const std::vector<std::array<uint16_t, 2>>& gens, size_t from, size_t to, int last) {
  std::vector<Gens> out;
  Gens all;
  for (size_t b = from; b < to && b + 1 < bags.size(); ++b) {
    Gens g = all;
    bool named = false;
    for (size_t k = bags[b][0]; k < bags[b + 1][0] && k < gens.size(); ++k) {
      const int id = gens[k][0];
      g[id] = id == 43 || id == 44 || id == last ? (int)gens[k][1] : (int)(int16_t)gens[k][1];
      if (id == last) { named = true; break; }
    }
    if (named) out.push_back(std::move(g));
    else if (b == from) all = std::move(g);
  }
  return out;
}

double secs(int tc) { return tc <= -12000 ? 0 : std::exp2(std::min(tc, 8000) / 1200.0); }

struct Piece {  // a zone before its sound is read
  SampledZone z;
  int sample = 0, right = -1;  // the font's sample, and the one for the right side
};

void piecesOf(const Font& f, size_t preset, std::vector<Piece>& out) {
  for (const Gens& P : bagsOf(f.pbag, f.pgen, f.presets[preset].bag, f.presets[preset + 1].bag, 41)) {
    const size_t inst = (size_t)P.at(41);
    if (inst + 1 >= f.insts.size()) continue;
    const size_t first = out.size();
    for (const Gens& I : bagsOf(f.ibag, f.igen, f.insts[inst].bag, f.insts[inst + 1].bag, 53)) {
      const size_t sm = (size_t)I.at(53);
      if (sm >= f.samples.size() || out.size() >= kMostZones) continue;
      const Shdr& s = f.samples[sm];
      if (s.type & 0x8000 || s.end <= s.start || s.rate < 400) continue;  // in a synthesizer's own memory, or empty
      auto own = [&](int id, int def) { auto i = I.find(id); return i == I.end() ? def : i->second; };
      auto sum = [&](int id, int def) { auto p = P.find(id); return own(id, def) + (p == P.end() ? 0 : p->second); };  // a preset adds to its instrument
      auto range = [&](int id, int& lo, int& hi) {
        const int a = own(id, 127 << 8);
        lo = a & 255;
        hi = a >> 8;
        if (auto p = P.find(id); p != P.end()) { lo = std::max(lo, p->second & 255); hi = std::min(hi, p->second >> 8); }
        hi = std::min(hi, 127);
      };
      Piece a;
      SampledZone& z = a.z;
      a.sample = (int)sm;
      range(43, z.lo, z.hi);
      range(44, z.vlo, z.vhi);
      z.vlo = std::max(1, z.vlo);
      if (z.lo > z.hi || z.vlo > z.vhi) continue;
      const int root = own(58, -1);
      z.root = root >= 0 && root < 128 ? root : s.root < 128 ? s.root : 60;
      z.cents = 100.0 * sum(51, 0) + sum(52, 0) + s.fine;
      z.perKey = sum(56, 100);
      z.db = -0.04 * std::clamp(sum(48, 0), 0, 1440);  // the format's own synthesizers count 0.4 of what is written
      z.pan = std::clamp(sum(17, 0) / 500.0, -1.0, 1.0);
      z.group = std::max(0, own(57, 0));
      const double rate = s.rate;
      const bool packed = s.type & 0x10;  // .sf3: the loop counts from the sample's start
      const int64_t from = own(0, 0) + 32768LL * own(4, 0), base = packed ? 0 : s.start;
      z.from = std::max<int64_t>(0, from) / rate;
      const int mode = own(54, 0) & 3;
      const double ls = (double)((int64_t)s.ls - base + own(2, 0) + 32768LL * own(45, 0)), le = (double)((int64_t)s.le - base + own(3, 0) + 32768LL * own(50, 0));
      if ((mode == 1 || mode == 3) && ls >= 0 && le > ls + 1) { z.loop = mode == 3 ? 2 : 1; z.ls = ls / rate; z.le = le / rate; }
      // its envelopes fall 100 dB in the time that is written; the Sampler's fall 26 dB (three time constants) in theirs
      z.env[0] = secs(sum(33, -12000)) + secs(sum(34, -12000));
      z.env[1] = secs(sum(35, -12000));
      z.env[2] = 0.26 * secs(sum(36, -12000));
      z.env[3] = std::pow(10.0, -std::clamp(sum(37, 0), 0, 1440) / 200.0);
      z.env[4] = 0.26 * secs(sum(38, -12000));
      if (const int fc = sum(8, 13500); fc < 13500) { z.fc = 8.176 * std::exp2(std::max(1500, fc) / 1200.0); z.fq = std::clamp(sum(9, 0), 0, 960) / 10.0; }
      // two halves of one stereo sound
      bool joined = false;
      for (size_t k = first; k < out.size() && !joined; ++k) {
        Piece& o = out[k];
        const Shdr& t = f.samples[(size_t)o.sample];
        if (o.right >= 0 || o.z.pan * z.pan > -0.9 || o.z.lo != z.lo || o.z.hi != z.hi || o.z.vlo != z.vlo || o.z.vhi != z.vhi || o.z.root != z.root ||
            std::fabs(o.z.cents - z.cents) > 0.5 || o.z.loop != z.loop || std::fabs(o.z.ls - z.ls) * rate > 1.5 || std::fabs(o.z.le - z.le) * rate > 1.5 || t.rate != s.rate || o.z.from != z.from ||
            (!packed && t.end - t.start != s.end - s.start) || std::fabs(o.z.db - z.db) > 0.1)
          continue;
        o.right = z.pan > 0 ? a.sample : o.sample;
        if (z.pan < 0) o.sample = a.sample;
        o.z.pan = 0;
        o.z.db += 3.01;  // each half was at one side: as loud there as before
        joined = true;
      }
      if (!joined) out.push_back(std::move(a));
    }
  }
}

bool fontSound(Font& f, const Shdr& s, std::vector<float>& x, double& rate) {
  rate = s.rate;
  f.f.clear();
  if (s.type & 0x10) {  // .sf3: Ogg Vorbis, places in bytes
    if (s.end > f.smplLen) return false;
    std::string b(s.end - s.start, '\0');
    f.f.seekg((std::streamoff)(f.smpl + s.start));
    if (!f.f.read(b.data(), (std::streamsize)b.size())) return false;
    std::vector<float> r;
    int64_t total = 0;
    std::string err;
    return files::readOgg(b, INT64_MAX, x, r, rate, total, err);
  }
  if ((uint64_t)s.end * 2 > f.smplLen) return false;
  std::vector<char> b((size_t)(s.end - s.start) * 2);
  f.f.seekg((std::streamoff)(f.smpl + (uint64_t)s.start * 2));
  if (!f.f.read(b.data(), (std::streamsize)b.size())) return false;
  x.resize(b.size() / 2);
  for (size_t i = 0; i < x.size(); ++i) x[i] = (float)(int16_t)u16(b.data() + i * 2) / 32768.f;
  return true;
}

// ------------------------------------------------------------------------------------------------ SFZ

using Ops = std::map<std::string, std::string>;

bool textOf(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream s;
  s << f.rdbuf();
  out = s.str();
  return out.size() < 32u << 20;
}

// #include and #define worked out, comments gone
// every $NAME once, from left to right: what was put in is not looked through again, or two names could make each other forever
std::string named(const std::string& l, const std::vector<std::pair<std::string, std::string>>& defs) {
  std::string o;
  for (size_t i = 0; i < l.size() && o.size() < 1u << 16;) {
    const auto d = l[i] != '$' ? defs.end() : std::find_if(defs.begin(), defs.end(), [&](const auto& q) { return l.compare(i, q.first.size(), q.first) == 0; });
    if (d == defs.end()) { o += l[i++]; continue; }
    o += d->second;
    i += d->first.size();
  }
  return o;
}

void unfold(const fs::path& root, const std::string& text, std::vector<std::pair<std::string, std::string>>& defs, std::string& out, int depth) {
  size_t at = 0;
  bool note = false;
  while (at < text.size() && out.size() < 32u << 20) {
    size_t e = text.find_first_of("\r\n", at);
    if (e == std::string::npos) e = text.size();
    std::string l = text.substr(at, e - at);
    at = e + 1;
    std::string clean;
    for (size_t i = 0; i < l.size(); ++i) {
      if (note) { if (l.compare(i, 2, "*/") == 0) { note = false; ++i; } continue; }
      if (l.compare(i, 2, "/*") == 0) { note = true; ++i; continue; }
      if (l.compare(i, 2, "//") == 0) break;
      clean += l[i];
    }
    l = std::move(clean);
    const size_t b = l.find_first_not_of(" \t");
    if (b == std::string::npos) continue;
    if (l.compare(b, 8, "#include") == 0) {
      const size_t q = l.find('"', b), z = q == std::string::npos ? q : l.find('"', q + 1);
      if (z == std::string::npos || depth > 8) continue;
      std::string name = named(l.substr(q + 1, z - q - 1), defs), t;
      std::replace(name.begin(), name.end(), '\\', '/');
      if (textOf(root / u8(name), t)) unfold(root, t, defs, out, depth + 1);
      continue;
    }
    if (l.compare(b, 7, "#define") == 0) {
      std::istringstream s(l.substr(b + 7));
      std::string k, v;
      s >> k >> v;
      v = named(v, defs);  // a name made of other names
      if (k.size() > 1 && k[0] == '$' && v.size() < 4096) {
        std::erase_if(defs, [&](auto& d) { return d.first == k; });
        defs.push_back({k, v});
        std::stable_sort(defs.begin(), defs.end(), [](auto& x, auto& y) { return x.first.size() > y.first.size(); });  // $KEYS before $KEY
      }
      continue;
    }
    out += l.find('$') == std::string::npos ? l : named(l, defs);
    out += '\n';
  }
}

bool word(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

// calls head(name) for <name> and op(key, value) for key=value; a value may hold spaces
template <class Head, class Op> void sfzParts(const std::string& t, Head head, Op op) {
  size_t at = 0;
  while (at < t.size()) {
    if (std::isspace((unsigned char)t[at])) { ++at; continue; }
    if (t[at] == '<') {
      const size_t e = t.find('>', at);
      if (e == std::string::npos) return;
      head(low(t.substr(at + 1, e - at - 1)));
      at = e + 1;
      continue;
    }
    size_t k = at;
    while (k < t.size() && word(t[k])) ++k;
    if (k == at || k >= t.size() || t[k] != '=') { while (at < t.size() && !std::isspace((unsigned char)t[at]) && (t[at] != '<' || at == k)) ++at; continue; }
    size_t e = t.find('\n', k);
    if (e == std::string::npos) e = t.size();
    size_t end = e;
    for (size_t i = k + 1; i < e; ++i) {
      if (t[i] == '<') { end = i; break; }
      if (t[i] != ' ' && t[i] != '\t') continue;
      size_t j = i + 1;
      while (j < e && word(t[j])) ++j;
      if (j < e && j > i + 1 && t[j] == '=') { end = i; break; }
    }
    std::string v = t.substr(k + 1, end - k - 1);
    while (!v.empty() && std::isspace((unsigned char)v.back())) v.pop_back();
    while (!v.empty() && std::isspace((unsigned char)v.front())) v.erase(v.begin());
    op(low(t.substr(at, k - at)), v);
    at = end;
  }
}

int noteOf(const std::string& s, int def) {
  if (s.empty()) return def;
  if (std::isdigit((unsigned char)s[0]) || s[0] == '-') return std::atoi(s.c_str());
  static const int k[7] = {9, 11, 0, 2, 4, 5, 7};
  const char c = (char)std::tolower((unsigned char)s[0]);
  if (c < 'a' || c > 'g') return def;
  size_t i = 1;
  int p = k[c - 'a'];
  if (i < s.size() && s[i] == '#') { ++p; ++i; } else if (i < s.size() && s[i] == 'b') { --p; ++i; }
  return i < s.size() ? p + 12 * (std::atoi(s.c_str() + i) + 1) : def;
}

// the file as it is named, or named with other capitals (files made on Windows)
fs::path findFile(const fs::path& p) {
  std::error_code ec;
  if (fs::is_regular_file(p, ec)) return p;
  fs::path at = p.root_path();
  for (const fs::path& part : p.relative_path()) {
    if (part == "..") { at = at.parent_path(); continue; }
    if (part == "." || part.empty()) continue;
    fs::path next = at / part;
    if (!fs::exists(next, ec)) {
      const std::string want = low(str(part));
      bool found = false;
      for (fs::directory_iterator it(at, ec), z; !ec && it != z; it.increment(ec)) if (low(str(it->path().filename())) == want) { next = it->path(); found = true; break; }
      if (!found) return {};
    }
    at = next;
  }
  return fs::is_regular_file(at, ec) ? at : fs::path();
}

bool readSound(const fs::path& p, files::Pcm& a) {
  std::string err;
  if (endOf(str(p)).rfind(".aif", 0) == 0) {
    smp::Pcm s;
    if (!smp::decodeFile(str(p), s, 600, &err)) return false;
    a.sr = s.sr;
    a.L = std::move(s.L);
    if (s.ch > 1) a.R = std::move(s.R);
    a.loop = s.loop;
    return true;
  }
  std::string b;
  return textOf(p, b) ? files::readAudioBytes(b, a, err) && !a.L.empty() : files::readAudio(str(p), a, err) && !a.L.empty();
}

void finish(Sampled& out, std::vector<SampledZone> z, std::vector<SampleSound> sounds) {  // only the sounds that are played
  std::map<int, int> to;
  for (auto& a : z) {
    auto [i, fresh] = to.insert({a.sound, (int)out.sounds.size()});
    if (fresh) out.sounds.push_back(std::move(sounds[(size_t)a.sound]));
    a.sound = i->second;
  }
  out.zones = std::move(z);
}
}  // namespace

bool isSoundFont(const std::string& path) { const std::string e = endOf(path); return e == ".sf2" || e == ".sf3"; }
bool isSampled(const std::string& path) { return isSoundFont(path) || endOf(path) == ".sfz"; }

std::vector<SampledPreset> soundFontPresets(const std::string& path, std::string& err) {
  std::vector<SampledPreset> v;
  Font f;
  if (!openFont(path, f, err)) return v;
  for (size_t i : order(f)) {
    std::string n = f.presets[i].name;
    std::erase_if(n, [](char c) { return (uint8_t)c < 32 || (uint8_t)c > 126; });
    while (!n.empty() && n.back() == ' ') n.pop_back();
    v.push_back({n.empty() ? "Preset " + std::to_string(f.presets[i].program + 1) : n, f.presets[i].bank, f.presets[i].program});
  }
  return v;
}

bool readSoundFont(const std::string& path, size_t preset, Sampled& out, std::string& err) {
  out = Sampled();
  Font f;
  if (!openFont(path, f, err)) return false;
  const std::vector<size_t> by = order(f);
  if (preset >= by.size()) { err = "this SoundFont has no such preset"; return false; }
  std::vector<Piece> p;
  piecesOf(f, by[preset], p);
  std::map<std::pair<int, int>, int> known;
  std::vector<std::pair<int, int>> which;
  std::vector<SampledZone> z;
  for (Piece& a : p) {
    auto [i, fresh] = known.insert({{a.sample, a.right}, (int)which.size()});
    if (fresh) which.push_back({a.sample, a.right});
    a.z.sound = i->second;
    a.z.layer = (int)z.size() + 1;
    z.push_back(a.z);
  }
  auto len = [&](int s) {  // .sf3 is about a tenth of its size once packed
    const Shdr& h = f.samples[(size_t)s];
    return (size_t)(h.end - h.start) * (h.type & 0x10 ? 5 : 1);
  };
  out.thinned = thin(z, [&](int s) { return len(which[(size_t)s].first) + (which[(size_t)s].second >= 0 ? len(which[(size_t)s].second) : 0); });
  std::vector<SampleSound> sounds(which.size());
  std::vector<uint8_t> good(which.size(), 0), tried(which.size(), 0);
  std::erase_if(z, [&](const SampledZone& a) {
    const size_t i = (size_t)a.sound;
    if (!tried[i]) {
      tried[i] = 1;
      const Shdr& s = f.samples[(size_t)which[i].first];
      double rate = 0;
      sounds[i].name = s.name;
      good[i] = fontSound(f, s, sounds[i].L, sounds[i].sr) && !sounds[i].L.empty();
      if (good[i] && which[i].second >= 0 && fontSound(f, f.samples[(size_t)which[i].second], sounds[i].R, rate)) sounds[i].R.resize(sounds[i].L.size(), 0.f);
      else sounds[i].R.clear();
    }
    return !good[i];
  });
  if (z.empty()) { err = "this preset has no sounds that can be read"; return false; }
  finish(out, std::move(z), std::move(sounds));
  out.name = f.presets[by[preset]].name;
  while (!out.name.empty() && out.name.back() == ' ') out.name.pop_back();
  err.clear();
  return true;
}

bool readSfz(const std::string& path, Sampled& out, std::string& err) {
  out = Sampled();
  err = "this SFZ file could not be read";
  const fs::path file = u8(path), dir = file.parent_path();
  std::string raw, t;
  if (!textOf(file, raw)) return false;
  std::vector<std::pair<std::string, std::string>> defs;
  unfold(dir, raw, defs, t, 0);
  // what each level says goes down to the regions in it
  Ops control, level[4];  // global, master, group, region
  std::map<int, int> cc = {{7, 100}, {10, 64}, {11, 127}};
  std::vector<Ops> regions;
  int now = -2;  // -1 = control
  bool ignore = true;
  std::string prefix;
  auto flush = [&] {
    if (now != 3 || regions.size() >= kMostZones) return;
    Ops o;
    for (const Ops& l : level) for (auto& [k, v] : l) o[k] = v;
    if (auto s = o.find("sample"); s != o.end() && !s->second.empty() && s->second[0] != '*') s->second = prefix + s->second;
    regions.push_back(std::move(o));
  };
  sfzParts(t, [&](const std::string& h) {
    flush();
    static const char* const names[4] = {"global", "master", "group", "region"};
    now = -2;
    ignore = true;
    if (h == "control") { now = -1; ignore = false; }
    for (int i = 0; i < 4; ++i) if (h == names[i]) { now = i; ignore = false; for (int k = i; k < 4; ++k) level[k].clear(); }
  }, [&](std::string k, const std::string& v) {
    if (ignore) return;
    static const std::map<std::string, std::string> same = {{"loopmode", "loop_mode"}, {"loopstart", "loop_start"}, {"loopend", "loop_end"}, {"pitch", "tune"}, {"gain", "volume"}, {"filtype", "fil_type"}};
    if (auto s = same.find(k); s != same.end()) k = s->second;
    if (now == -1) {
      control[k] = v;
      if (k == "default_path") prefix = v;
      if (k.rfind("set_cc", 0) == 0) cc[std::atoi(k.c_str() + 6)] = std::atoi(v.c_str());
      return;
    }
    if (k == "key") { level[now]["lokey"] = level[now]["hikey"] = level[now]["pitch_keycenter"] = v; return; }
    level[now][k] = v;
  });
  flush();
  if (regions.empty()) { err = "this SFZ file has no sounds in it"; return false; }

  const int shift = std::atoi(control["note_offset"].c_str()) + 12 * std::atoi(control["octave_offset"].c_str());
  std::set<int> stopped;  // groups that another one turns off
  for (const Ops& o : regions) if (auto i = o.find("off_by"); i != o.end()) stopped.insert(std::atoi(i->second.c_str()));
  struct Want { fs::path p; int64_t end = -1; std::string name; };
  std::vector<Want> want;
  std::map<std::string, int> known;
  std::vector<SampledZone> z;
  std::vector<Ops> ops;
  std::map<std::string, int> turns;
  int swDefault = -1;
  bool haveSw = false;
  for (const Ops& o : regions) if (auto i = o.find("sw_default"); i != o.end()) { swDefault = noteOf(i->second, -1); haveSw = true; }
  for (const Ops& o : regions) if (!haveSw) if (auto i = o.find("sw_last"); i != o.end()) { swDefault = noteOf(i->second, -1); haveSw = true; }  // else the first one
  for (const Ops& o : regions) {
    auto has = [&](const char* k) { return o.count(k) > 0; };
    auto txt = [&](const char* k) { auto i = o.find(k); return i == o.end() ? std::string() : i->second; };
    auto num = [&](const char* k, double def) { auto i = o.find(k); if (i == o.end()) return def; const double v = std::atof(i->second.c_str()); return std::isfinite(v) ? std::clamp(v, -1e9, 1e9) : def; };
    const std::string trig = txt("trigger");
    if (trig == "release" || trig == "release_key" || trig == "legato") continue;
    if (has("sw_last") && noteOf(txt("sw_last"), -1) != swDefault) continue;
    if (num("end", 0) < 0 || txt("sample").empty() || txt("sample")[0] == '*') continue;
    bool off = false;
    for (auto& [k, v] : o) {  // only what sounds with the controllers as they stand at the start
      if (k.rfind("on_locc", 0) == 0 || k.rfind("on_hicc", 0) == 0) off = true;
      else if (k.rfind("locc", 0) == 0) off |= cc[std::atoi(k.c_str() + 4)] < std::atoi(v.c_str());
      else if (k.rfind("hicc", 0) == 0) off |= cc[std::atoi(k.c_str() + 4)] > std::atoi(v.c_str());
    }
    if (off) continue;
    SampledZone a;
    a.lo = noteOf(txt("lokey"), 0) + shift;
    a.hi = noteOf(txt("hikey"), 127) + shift;
    if (a.hi < 0 || a.lo > 127 || a.hi < a.lo) continue;
    a.lo = std::max(0, a.lo);
    a.hi = std::min(127, a.hi);
    a.vlo = std::clamp((int)num("lovel", 1), 1, 127);
    a.vhi = std::clamp((int)num("hivel", 127), 0, 127);
    if (a.vhi < a.vlo) continue;
    a.root = txt("pitch_keycenter") == "sample" ? -1 : noteOf(txt("pitch_keycenter"), 60);
    if (a.root >= 0) a.root = std::clamp(a.root + shift, 0, 127);
    a.cents = num("tune", 0) + 100 * num("transpose", 0);
    a.perKey = num("pitch_keytrack", 100);
    a.db = num("volume", 0) + num("global_volume", 0) + num("master_volume", 0) + num("group_volume", 0);
    if (has("amplitude")) a.db += 20 * std::log10(std::max(1e-4, num("amplitude", 100) / 100));
    a.pan = std::clamp(num("pan", 0) / 100, -1.0, 1.0);
    a.velTrack = std::clamp(num("amp_veltrack", 100) / 100, 0.0, 1.0);
    a.env[0] = std::max(0.0, num("ampeg_delay", 0) + num("ampeg_attack", 0));
    a.env[1] = std::max(0.0, num("ampeg_hold", 0));
    a.env[2] = std::max(0.0, num("ampeg_decay", 0)) / 3;
    a.env[3] = std::clamp(num("ampeg_sustain", 100) / 100, 0.0, 1.0);
    a.env[4] = std::max(0.0, num("ampeg_release", 0)) / 3;
    const std::string ft = txt("fil_type");
    if (has("cutoff") && (ft.empty() || ft.rfind("lpf", 0) == 0) && num("cutoff", 0) > 0) { a.fc = std::clamp(num("cutoff", 0), 20.0, 20000.0); a.fq = std::clamp(num("resonance", 0), 0.0, 40.0); }
    const int group = (int)num("group", num("polyphony_group", 0));
    if (has("off_by")) a.group = std::max(0, (int)num("off_by", 0));
    else if (group > 0 && stopped.count(group)) a.group = group;
    // those that take turns share a layer; every other one sounds with the rest
    const bool random = has("lorand") || has("hirand");
    if (random || num("seq_length", 1) > 1) {
      out.random |= random;
      const std::string range = std::to_string(a.lo) + "/" + std::to_string(a.hi) + "/" + std::to_string(a.vlo) + "/" + std::to_string(a.vhi) + "/";
      a.layer = 100000 + turns[range + txt("seq_position") + "/" + txt("lorand")]++;
    } else a.layer = (int)z.size() + 1;
    std::string name = txt("sample");
    std::replace(name.begin(), name.end(), '\\', '/');
    const int64_t end = has("end") ? (int64_t)num("end", 0) + 1 : -1;
    const std::string id = name + "|" + std::to_string(end);
    auto k = known.find(id);
    if (k == known.end()) {
      k = known.insert({id, (int)want.size()}).first;
      want.push_back({findFile((dir / u8(name)).lexically_normal()), end, str(u8(name).stem())});
      if (want.back().p.empty()) ++out.missing;
    }
    a.sound = k->second;
    if (want[(size_t)a.sound].p.empty()) continue;
    z.push_back(a);
    ops.push_back(o);
  }
  if (z.empty()) { err = out.missing ? "its samples were not found beside it" : "this SFZ file has no sounds that can be played"; return false; }
  // the values that need the sound itself; each file is read once, and what is too much is left out before
  std::vector<size_t> guess(want.size());
  for (size_t i = 0; i < want.size(); ++i) {
    std::error_code ec;
    const std::string e = endOf(str(want[i].p));
    const uintmax_t n = want[i].p.empty() ? 0 : fs::file_size(want[i].p, ec);
    guess[i] = ec ? 0 : (size_t)(e == ".wav" || e.rfind(".aif", 0) == 0 ? n * 2 / 5 : e == ".flac" ? n * 2 / 3 : n * 5);
  }
  // (each zone keeps its place in `ops` through what is left out)
  std::vector<SampledZone> keep = z;
  for (size_t i = 0; i < keep.size(); ++i) keep[i].from = (double)i;
  out.thinned = thin(keep, [&](int s) { return guess[(size_t)s]; });
  std::vector<SampleSound> sounds(want.size());
  std::vector<std::shared_ptr<const LoopInfo>> info(want.size());
  std::vector<uint8_t> tried(want.size(), 0);
  std::vector<SampledZone> done;
  for (SampledZone a : keep) {
    const Ops& o = ops[(size_t)a.from];
    const size_t s = (size_t)a.sound;
    a.from = 0;
    if (!tried[s]) {
      tried[s] = 1;
      files::Pcm p;
      if (readSound(want[s].p, p)) {
        if (want[s].end > 0 && (size_t)want[s].end < p.L.size()) { p.L.resize((size_t)want[s].end); if (!p.R.empty()) p.R.resize((size_t)want[s].end); }
        sounds[s] = {want[s].name, std::move(p.L), std::move(p.R), p.sr};
        info[s] = p.loop;
      } else ++out.missing;
    }
    const SampleSound& snd = sounds[s];
    if (snd.L.empty()) continue;
    auto num = [&](const char* k, double def) { auto i = o.find(k); return i == o.end() ? def : std::atof(i->second.c_str()); };
    if (a.root < 0) a.root = info[s] && info[s]->key >= 0 ? info[s]->key : 60;
    const double secs = (double)snd.L.size() / snd.sr;
    a.from = std::clamp(num("offset", 0) / snd.sr, 0.0, secs);
    const bool own = info[s] && info[s]->loopB > 0;
    a.ls = o.count("loop_start") ? num("loop_start", 0) / snd.sr : own ? info[s]->loopA : 0;
    a.le = o.count("loop_end") ? (num("loop_end", 0) + 1) / snd.sr : own ? info[s]->loopB : secs;
    auto m = o.find("loop_mode");
    const std::string mode = m != o.end() ? low(m->second) : own ? "loop_continuous" : "no_loop";
    a.loop = mode == "loop_continuous" ? 1 : mode == "loop_sustain" ? 2 : mode == "one_shot" ? 3 : 0;
    if ((a.loop == 1 || a.loop == 2) && !(a.ls >= 0 && a.le <= secs + 1e-9 && a.le > a.ls)) a.loop = 0;
    done.push_back(a);
  }
  if (done.empty()) { err = "its samples could not be read"; return false; }
  finish(out, std::move(done), std::move(sounds));
  out.name = str(file.stem());
  err.clear();
  return true;
}

fm::Value zoneValue(const SampledZone& z, const std::string& buf, const std::string& name) {
  using fm::Value;
  fm::ObjBuilder o;
  auto n = [&](const char* k, double v) { o.set(fm::key(k), Value::num(v)); };
  o.set(fm::key("f"), Value::str(buf));
  n("lo", z.lo); n("hi", z.hi); n("root", z.root); n("vlo", z.vlo); n("vhi", z.vhi);
  o.set(fm::key("name"), Value::str(name));
  n("ly", z.layer);
  if (z.group) n("xg", z.group);
  if (z.cents != 0) n("ct", z.cents);
  if (z.perKey != 100) n("kt", z.perKey);
  if (z.db != 0) n("db", z.db);
  if (z.pan != 0) n("pan", z.pan);
  n("vt", z.velTrack);
  n("lm", z.loop);
  if (z.from > 0) n("o", z.from);
  if (z.loop == 1 || z.loop == 2) { n("ls", z.ls); n("le", z.le); }
  if (z.fc > 0) { n("fc", z.fc); if (z.fq > 0) n("fq", z.fq); }
  std::vector<Value> e;
  for (double v : z.env) e.push_back(Value::num(v));
  o.set(fm::key("env"), fm::makeArr(std::move(e)));
  return o.build();
}

}  // namespace fn::loops
