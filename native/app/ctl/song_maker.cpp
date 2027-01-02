// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song file -> a loop for the pads (see song_maker.h).
#include "ctl/song_maker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <complex>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

#include "clipfx/audio.h"
#include "clipfx/pitch.h"

namespace fn::ctl {
namespace fs = std::filesystem;
namespace {
constexpr double kPi = 3.14159265358979323846, SR = 44100;
constexpr int LEAD = 132, XF = 132;  // a part begins 3 ms before its beat; its ends melt into the song over as much
using Row = std::vector<double>;
using Two = std::array<Row, 2>;

struct Biquad { double b0, b1, b2, a1, a2; };
Biquad pass(bool high, double hz, double q) {
  const double w = 2 * kPi * hz / SR, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al, k = high ? (1 + c) / 2 : (1 - c) / 2;
  return {k / a0, (high ? -2 : 2) * k / a0, k / a0, -2 * c / a0, (1 - al) / a0};
}
void run(const Biquad& f, Row& x) {
  double a = 0, b = 0;
  for (double& v : x) { const double y = f.b0 * v + a; a = f.b1 * v - f.a1 * y + b; b = f.b2 * v - f.a2 * y; v = y; }
}
void both(const Biquad& f, Row& x) { run(f, x); std::reverse(x.begin(), x.end()); run(f, x); std::reverse(x.begin(), x.end()); }  // no delay
void band(Row& x, double lo, double hi) { for (double q : {.5412, 1.3066}) both(pass(true, lo, q), x), both(pass(false, hi, q), x); }

double rms(const double* x, size_t n) { double s = 0; for (size_t i = 0; i < n; ++i) s += x[i] * x[i]; return n ? std::sqrt(s / (double)n) : 0; }
double rms(const Two& x) { return std::sqrt((std::pow(rms(x[0].data(), x[0].size()), 2) + std::pow(rms(x[1].data(), x[1].size()), 2)) / 2); }
double db(double v) { return 20 * std::log10(v / 32768 + 1e-9); }

constexpr int HOP = 64;
// how much louder it gets, every 64 samples
Row onsets(Row x, double lo, double hi) {
  band(x, lo, hi);
  Row d(x.size() / HOP);
  double last = 0;
  for (size_t i = 0; i < d.size(); ++i) {
    const double e = std::log(rms(&x[i * HOP], HOP) + 1e-3);
    d[i] = i ? std::max(0., e - last) : 0;
    last = e;
  }
  double m = 0;
  for (double v : d) m += v;
  for (double& v : d) v -= m / (double)std::max<size_t>(1, d.size());
  return d;
}
double score(const Row& d, double rate, double bpm) {
  double s = 0;
  for (auto [k, w] : {std::pair{1, 1.}, {2, 1.}, {4, .7}}) {
    const std::complex<double> step = std::polar(1., -2 * kPi * bpm / 60 * k / rate);
    std::complex<double> p = 1, t = 0;
    for (size_t i = 0; i < d.size(); ++i) { t += d[i] * p; p *= step; if (i % 1024 == 0) p /= std::abs(p); }
    s += std::abs(t) * w;
  }
  return s;
}
// where in a beat it gets louder: 400 places, smoothed
Row fold(const Row& d, double beat, double from = 0) {
  Row h(400, 0), s(400, 0);
  for (size_t i = 0; i < d.size(); ++i) h[(size_t)(std::fmod(from + (double)i * HOP, beat) / beat * 400) % 400] += std::max(0., d[i]);
  for (int i = 0; i < 400; ++i) for (int k = -2; k <= 2; ++k) s[(size_t)i] += h[(size_t)((i + k + 400) % 400)] / 5;
  return s;
}

Two part(const Two& x, long long at, long long n) {
  Two o;
  for (int c = 0; c < 2; ++c) o[(size_t)c].assign(x[(size_t)c].begin() + at, x[(size_t)c].begin() + at + n);
  return o;
}
// loudness as the ear weighs it (the two filters of BS.1770 at 44.1 kHz)
double loud(Two x) {
  for (auto& r : x) run({1.53084123, -2.65097999, 1.16907907, -1.66365511, .71259542}, r), run({1, -2, 1, -1.98916967, .98919903}, r);
  return rms(x);
}
// what a sound is like: eight pieces of time, eight bands, in logs
Row looks(const Two& x) {
  Row o;
  const size_t n = x[0].size() / 8;
  Row m(x[0].size());
  for (size_t i = 0; i < m.size(); ++i) m[i] = (x[0][i] + x[1][i]) / 2;
  for (double hz : {60., 130., 280., 600., 1300., 2800., 6000., 12000.}) {
    Row y = m;
    run(pass(true, hz / 1.4, .7), y); run(pass(false, hz * 1.4, .7), y);
    for (size_t k = 0; k < 8; ++k) o.push_back(std::log(rms(&y[k * n], n) + 30));
  }
  return o;
}
double apart(const Row& a, const Row& b) { double s = 0; for (size_t i = 0; i < a.size(); ++i) s += (a[i] - b[i]) * (a[i] - b[i]); return std::sqrt(s / (double)a.size()); }

// the period, 35 to 220 Hz, and how sure
std::pair<double, double> period(const Two& x) {
  Row m(x[0].size());
  double mean = 0;
  for (size_t i = 0; i < m.size(); ++i) mean += m[i] = (x[0][i] + x[1][i]) / 2;
  for (double& v : m) v -= mean / (double)m.size();
  const int hi = std::min<int>(1260, (int)m.size() / 2);
  auto at = [&](int k) { double s = 0; for (size_t i = 0; i + (size_t)k < m.size(); ++i) s += m[i] * m[i + (size_t)k]; return s / (double)(m.size() - (size_t)k); };
  Row r;
  for (int k = 199; k <= hi; ++k) r.push_back(at(k));
  size_t b = 1;
  for (size_t i = 1; i + 1 < r.size(); ++i) if (r[i] > r[b]) b = i;
  if (r.size() < 3) return {200, 0};
  const double u = r[b - 1] - 2 * r[b] + r[b + 1];
  return {199 + (double)b + (std::fabs(u) > 1e-12 ? std::clamp(.5 * (r[b - 1] - r[b + 1]) / u, -.5, .5) : 0), r[b] / (at(0) + 1e-9)};
}
// a bass note at another pitch, its length and its shape in time as they are: each period is read faster or slower
Two bassAt(const Two& src, long long off, long long n, double r, double P) {
  Two o{Row((size_t)n), Row((size_t)n)};
  for (size_t c = 0; c < 2; ++c) {
    const Row& x = src[c];
    for (long long t = 0; t < n; ++t) {
      const double k = std::floor((double)t / P), u = (double)t / P - k, ph = std::fmod((double)t * r / P, 1.);
      auto rd = [&](double kk) {
        const double p = std::clamp((double)off + (kk + ph) * P, 1., (double)x.size() - 4);
        const auto i = (size_t)p;
        const double f = p - (double)i, a = x[i - 1], b = x[i], d = x[i + 1], e = x[i + 2];
        return b + .5 * f * (d - a + f * (2 * a - 5 * b + 4 * d - e + f * (3 * (b - d) + e - a)));
      };
      const double w = std::clamp((ph - .85) / .15, 0., 1.);
      auto wr = [&](double kk) { return rd(kk) * (1 - w) + rd(kk - 1) * w; };
      o[c][(size_t)t] = wr(k) * (1 - u) + wr(k + 1) * u;
    }
  }
  return o;
}
Two pitched(const Two& src, long long at, long long n, double st) {
  const long long pad = 8192, a = std::max(0ll, at - pad), e = std::min<long long>((long long)src[0].size(), at + n + pad);
  clipfx::Buf b;
  b.sr = SR;
  for (auto& r : src) { b.ch.emplace_back(); for (long long i = a; i < e; ++i) b.ch.back().push_back((float)(r[(size_t)i] / 32768)); }
  clipfx::pitchShift(b, st, 0);
  Two o;
  for (size_t c = 0; c < 2; ++c) for (long long i = 0; i < n; ++i) o[c].push_back(b.ch[c][(size_t)(at - a + i)] * 32768.);
  return o;
}

// the stretch of a part that can go round when the song is slower: from, to, how alike its ends are
struct Hold { int a = 0, b = 0; double alike = -2; };
Hold holdOf(const Two& x) {
  const int n = (int)x[0].size(), W = 256;
  Hold best;
  if (n < 3000) return best;
  std::vector<float> m((size_t)n);
  for (int i = 0; i < n; ++i) m[(size_t)i] = (float)((x[0][(size_t)i] + x[1][(size_t)i]) / 2);
  auto alike = [&](int s, int e, int by) {
    float p = 0, q = 0, r = 0;
    for (int i = -W; i < W; i += by) { const float u = m[(size_t)(s + i)], v = m[(size_t)(e + i)]; p += u * v; q += u * u; r += v * v; }
    q = std::sqrt(q * (float)by); r = std::sqrt(r * (float)by);
    return (double)(p * (float)by / (q * r + 1e4f)) - .05 * std::fabs(20 * std::log10((q + 300) / (r + 300)));
  };
  for (int e = (int)(n * .62); e < n - XF - W; e += 74) {
    const int lo = std::max((int)(n * .12), W), hi = std::min((int)(n * .45), e - W - (int)(n * .2));
    int s0 = -1;
    double v0 = -2;
    for (int s = lo; s < hi; s += 6) if (const double v = alike(s, e, 8); v > v0) v0 = v, s0 = s;
    if (s0 < 0 || v0 < best.alike - .1) continue;
    for (int s = std::max(lo, s0 - 6); s < std::min(hi, s0 + 7); ++s) if (const double v = alike(s, e, 1); v > best.alike) best = {s, e, v};
  }
  return best;
}

void everywhere(size_t n, const std::function<void(size_t)>& f) {  // half of the computer's cores
  std::atomic<size_t> next{0};
  std::vector<std::thread> t;
  for (unsigned k = 0; k < std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u); ++k) t.emplace_back([&] { for (size_t i; (i = next++) < n;) f(i); });
  for (auto& x : t) x.join();
}

struct Piece { int id = 0, stem = 0, note = -1; const char* kind = ""; double from = 0, to = 0, level = 0; long long at = 0; Two x; Hold hold; std::vector<int> notes; };
struct Other { int id = 0, of = 0; const char* kind = ""; double amount = 0; Two x; Hold hold; };

// 24 bits hold all that is heard in a quarter less room; a sound above full scale keeps its float
bool save(const fs::path& to, const Two& x) {
  const bool one = x[0] == x[1];  // both sides alike: one is enough
  const size_t ch = one ? 1 : 2, n = x[0].size();
  double top = 0;
  for (auto& r : x) for (double v : r) top = std::max(top, std::fabs(v));
  const bool loud = !(top < 32767.99);
  const uint32_t by = loud ? 4 : 3, data = (uint32_t)(n * ch * by);
  std::string b;
  b.reserve(45 + data);
  auto put = [&](uint32_t v, int k) { for (int i = 0; i < k; ++i) b += (char)(v >> (8 * i) & 255); };
  b += "RIFF"; put(36 + data + (data & 1), 4); b += "WAVEfmt "; put(16, 4); put(loud ? 3 : 1, 2); put((uint32_t)ch, 2);
  put((uint32_t)SR, 4); put((uint32_t)SR * (uint32_t)ch * by, 4); put((uint32_t)ch * by, 2); put(by * 8, 2); b += "data"; put(data, 4);
  for (size_t i = 0; i < n; ++i)
    for (size_t c = 0; c < ch; ++c) {
      const float f = (float)(x[c][i] / 32768);
      uint32_t u = 0;
      if (loud) std::memcpy(&u, &f, 4); else u = (uint32_t)(int32_t)std::lround(x[c][i] * 256);
      put(u, (int)by);
    }
  if (data & 1) b += '\0';
  std::ofstream f(to, std::ios::binary);
  f.write(b.data(), (std::streamsize)b.size());
  f.close();
  return (bool)f;
}
std::string num(double v) { char b[40]; std::snprintf(b, sizeof b, "%.9g", v); for (char& c : b) if (c == ',') c = '.'; return b; }
std::string text(const Hold& h) { return h.b > h.a ? "[" + std::to_string(h.a) + "," + std::to_string(h.b) + "," + num(h.alike) + "]" : "null"; }
struct Line { std::string name; Two x; };                                            // one stem, in 16 bit steps
struct Place { int stem = 0; double from = 0, to = 0; const char* kind = ""; int note = -1; std::vector<int> notes = {}; };  // beats; notes: known ones, else they are heard
struct Ground { std::string name; double bpm = 120; int beats = 32; double pos = 0; int most = 9; };  // pos: the sample of beat 0; most: variations of a part
struct InKey { unsigned scale = 0xfff; };                                                // bit 0 = C

// half steps a sound may be moved by without leaving the key: an octave always, another step when every note of it stays in
bool fits(const InKey& k, const std::vector<int>& notes, int st) {
  return st % 12 == 0 || std::all_of(notes.begin(), notes.end(), [&](int n) { return k.scale >> (((n + st) % 12 + 12) % 12) & 1; });
}

// stems and the places of their parts -> the folder: every part, its variations, song.json. Everything a loop for the pads is
bool cutUp(const std::vector<Line>& Q, const std::vector<Place>& places, const Ground& g, const InKey& key, const std::string& folder,
           const std::function<void(double)>& say, const std::atomic<bool>& cancel, std::string& err) {
  auto fail = [&](const char* t) { err = t; return false; };
  const double beat = SR * 60 / g.bpm, bar = 4 * beat;
  const int NB = g.beats;
  auto sampleOf = [&](double b) { return (long long)std::llround(g.pos + b * beat); };
  std::vector<Piece> P;
  auto at = [&](double b) { return sampleOf(b) - LEAD; };
  for (auto& x : places) {
    Piece p;
    p.id = (int)P.size(); p.stem = x.stem; p.kind = x.kind; p.from = x.from; p.to = x.to; p.at = at(x.from); p.note = x.note; p.notes = x.notes;
    p.x = part(Q[(size_t)x.stem].x, p.at, at(x.to) - p.at);
    p.level = db(rms(p.x));
    P.push_back(std::move(p));
  }
  std::vector<std::vector<Other>> V(P.size());
  std::vector<Row> look(P.size());
  everywhere(P.size(), [&](size_t i) { look[i] = looks(P[i].x); });
  std::array<double, XF> up{};
  for (int i = 0; i < XF; ++i) up[(size_t)i] = std::pow(std::sin((double)i / (XF - 1) * kPi / 2), 2);
  auto from2 = [&](const Two& o, long long k, double g) {  // from sample k on it begins again
    Two y = o;
    for (size_t c = 0; c < 2; ++c) for (long long i = k; i < (long long)o[c].size(); ++i) { const double w = i - k < XF ? up[(size_t)(i - k)] : 1; y[c][(size_t)i] = y[c][(size_t)i] * (1 - w) + o[c][(size_t)(i - k)] * g * w; }
    return y;
  };
  std::atomic<size_t> done{0};
  everywhere(P.size(), [&](size_t i) {
    if (cancel) return;
    Piece& p = P[i];
    const Two& o = p.x;
    const auto L = (long long)o[0].size();
    const std::string kind = p.kind;
    const bool kick = kind == "kick", drum = kind == "perc" || kind == "snare" || kind == "hat", bass = kind == "bass";
    const Two& whole = Q[(size_t)p.stem].x;
    if (!kick) p.hold = holdOf(o);
    if (p.level > -30 && bass && p.note < 0) if (const auto [T, sure] = period(o); sure > .6) p.note = (int)std::lround(69 + 12 * std::log2(SR / T / 440));
    ++done;
    if (p.level < -38) return;
    auto var = [&](Two v) {
      if ((int)V[i].size() >= g.most) return;  // as loud as the part, no higher than it by much, its ends the song's
      const double g = loud(o) / (loud(v) + 1e-9);
      double top = 1, was = 1;
      for (size_t c = 0; c < 2; ++c) for (size_t k = 0; k < (size_t)L; ++k) top = std::max(top, std::fabs(v[c][k] * g)), was = std::max(was, std::fabs(o[c][k]));
      const double lim = g * std::min(1., 1.6 * was / top);
      for (size_t c = 0; c < 2; ++c)
        for (long long k = 0; k < L; ++k) { const long long e = std::min(k, L - 1 - k); const double w = e < XF ? up[(size_t)e] : 1; v[c][(size_t)k] = v[c][(size_t)k] * lim * w + o[c][(size_t)k] * (1 - w); }
      Other y;
      y.of = p.id; y.kind = p.kind; y.amount = apart(looks(v), look[i]);
      if (!kick) y.hold = holdOf(v);
      y.x = std::move(v);
      V[i].push_back(std::move(y));
    };
    if (kick) {
      const auto half = std::min((long long)std::llround(beat / 2), L / 2), q = half / 2;
      var(from2(o, half, .8));
      Two y = from2(o, half, .6);
      for (size_t c = 0; c < 2; ++c) for (long long k = half + q; k < L; ++k) { const double w = std::min(1., (double)(k - half - q) / XF); y[c][(size_t)k] = y[c][(size_t)k] * (1 - w) + o[c][(size_t)(k - half - q)] * .85 * w; }
      var(std::move(y));
      Two dull = o;
      for (auto& r : dull) both(pass(false, 220, .7071), r);
      var(std::move(dull));
    } else if (drum) {
      const Piece* far1 = nullptr;
      double d = -1;
      for (auto& t : P) if (t.stem == p.stem && kind == t.kind && t.id != p.id && std::fabs(t.level - p.level) < 6) if (const double a = apart(look[(size_t)t.id], look[i]); a > d) d = a, far1 = &t;
      if (far1) var(part(whole, far1->at, L));
      var(from2(o, L / 2, 1));
      Two r = o;
      for (auto& c : r) std::reverse(c.begin(), c.end());
      var(std::move(r));
    } else if (bass && p.note >= 0) {
      // a bass note whose wave can be followed is turned a period at a time; any other as the rest is
      const auto [T, sure] = period(o);
      for (int st : {12, 7, 5, -5}) {
        if (st == 5 && (p.notes.empty() || fits(key, p.notes, 7))) continue;  // a fourth where no fifth is in the key
        if (fits(key, p.notes, st)) var(sure > .6 ? bassAt(whole, p.at, L, std::pow(2, st / 12.), T) : pitched(whole, p.at, L, st));
      }
    } else if (!bass) {
      for (int st : {12, 7, 5}) if (fits(key, p.notes, st) && (st != 5 || (!p.notes.empty() && !fits(key, p.notes, 7)))) var(pitched(whole, p.at, L, st));
      var(part(whole, at(std::fmod(p.from + 2, NB)), L));
    }
    if (i % 8 == 0 && say) say(.65 + .3 * (double)done / (double)P.size());
  });
  if (cancel) return fail("Stopped");

  // how different a variation is, 0 to 1 among those of its kind
  int id = 1000;
  for (const char* k : {"kick", "perc", "snare", "hat", "bass", "lead", "chord", "vocal", "fx"}) {
    Row all;
    for (auto& v : V) for (auto& o : v) if (std::string(o.kind) == k) all.push_back(o.amount);
    if (all.empty()) continue;
    std::sort(all.begin(), all.end());
    const double top = all[(size_t)((double)(all.size() - 1) * .98)] + 1e-9;
    for (auto& v : V) for (auto& o : v) if (std::string(o.kind) == k) o.amount = std::min(1., o.amount / top);
  }

  // into a folder beside the place, which then gets its name: never half a song
  const fs::path to = fs::u8path(folder), tmp = fs::u8path(folder + ".part");
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp / "var", ec);
  const long long pre = (long long)std::llround(bar), len = (long long)std::llround(NB * beat);
  bool fine = !ec;
  std::string stems, slices, vary;
  for (size_t s = 0; s < Q.size(); ++s) {
    fine &= save(tmp / (Q[s].name + ".wav"), part(Q[s].x, sampleOf(0) - pre, len + 2 * pre));
    stems += std::string(s ? "," : "") + "{\"id\":\"" + Q[s].name + "\",\"file\":\"" + Q[s].name + ".wav\"}";
  }
  for (auto& p : P)
    slices += std::string(p.id ? ",\n" : "") + "{\"id\":" + std::to_string(p.id) + ",\"stem\":\"" + Q[(size_t)p.stem].name + "\",\"from\":" + num(p.from) + ",\"to\":" + num(p.to) + ",\"note\":" +
              std::to_string(p.note) + ",\"kind\":\"" + p.kind + "\",\"gain\":" + num(std::min(1., std::pow(10, (p.level + 6) / 20))) + ",\"hold\":" + text(p.hold) + "}";
  for (auto& v : V)
    for (auto& o : v) {
      o.id = id++;
      const std::string f = "var/v" + std::to_string(o.id) + ".wav";
      fine &= save(tmp / f, o.x);
      vary += std::string(vary.empty() ? "" : ",\n") + "{\"id\":" + std::to_string(o.id) + ",\"of\":" + std::to_string(o.of) + ",\"file\":\"" + f + "\",\"kind\":\"" + o.kind + "\",\"amount\":" + num(o.amount) + ",\"hold\":" + text(o.hold) + "}";
    }
  std::string name;
  for (char c : g.name) if ((unsigned char)c >= 32 && c != '"' && c != '\\') name += c;
  {
    std::ofstream s(tmp / "song.json", std::ios::binary), w(tmp / "variations.json", std::ios::binary);
    s << "{\"name\":\"" << name << "\",\"bpm\":" << num(g.bpm) << ",\"loop\":{\"samples\":" << len << ",\"preSamples\":" << pre << ",\"leadSamples\":" << LEAD << ",\"sr\":44100},\"sections\":[{\"id\":\"A\",\"from\":0,\"to\":"
      << NB << "}],\"stems\":[" << stems << "],\"slices\":[" << slices << "]}";
    w << "[" << vary << "]";
    s.close(); w.close();
    fine &= s.good() && w.good();
  }
  if (!fine) { fs::remove_all(tmp, ec); return fail("Disk is full or can't be written"); }
  fs::remove_all(to, ec);
  fs::rename(tmp, to, ec);
  if (ec) return fail("Loop could not be put in its place");
  if (say) say(1);
  return true;
}
}  // namespace

double songSpeed(const std::vector<float>& mono, double rate) {
  Row x(mono.begin(), mono.end());
  if (std::fabs(rate - SR) > 1 || x.size() < SR * 5) return 0;
  Row d = onsets(x, 35, 150);
  const Row h = onsets(std::move(x), 1500, 9000);
  for (size_t i = 0; i < d.size(); ++i) d[i] += h[i];
  Row slow(d.size() / 4);  // enough for the first look
  for (size_t i = 0; i < slow.size(); ++i) slow[i] = d[i * 4] + d[i * 4 + 1] + d[i * 4 + 2] + d[i * 4 + 3];
  const double fr = SR / HOP, T = (double)d.size() / fr, step = std::min(.25, 15 / T);
  double b = 120, most = -1;
  for (double v = 70; v < 180; v += step) if (const double s = score(slow, fr / 4, v) * std::exp(-.5 * std::pow(std::log2(v / 125) / .45, 2)); s > most) most = s, b = v;
  for (double st : {step / 10, step / 100, step / 1000}) {
    double at = b; most = -1;
    for (int k = -12; k <= 12; ++k) if (const double s = score(d, fr, b + k * st); s > most) most = s, at = b + k * st;
    b = at;
  }
  const double r = std::round(b);
  return std::fabs(b - r) < std::max(.03, 3 / T) && score(d, fr, r) > .96 * most ? r : b;
}

bool makePadSong(const ai::Audio& song, const SongCut& cut, const std::string& folder, const SongSplit& split,
                 const std::function<void(double)>& say, const std::atomic<bool>& cancel, SongGrid& grid, std::string& err) {
  auto fail = [&](const char* t) { err = t; return false; };
  auto told = [&](double p) { if (say) say(p); return !cancel.load(); };
  if (song.ch.empty() || std::fabs(song.sr - SR) > 1) return fail("Song must come at 44.1 kHz");
  const long long N = (long long)song.frames();
  std::vector<float> mono((size_t)N);
  for (long long i = 0; i < N; ++i) mono[(size_t)i] = (song.L()[i] + song.R()[i]) / 2;
  grid.bpm = cut.bpm > 0 ? cut.bpm : songSpeed(mono, SR);
  if (grid.bpm <= 0) return fail("Too short");
  if (!told(.1)) return fail("Stopped");
  const double beat = SR * 60 / grid.bpm, bar = 4 * beat;
  int bars = cut.bars;
  while (bars > 1 && (double)N < (bars + 4.3) * bar) bars /= 2;
  if ((double)N < (bars + 4.3) * bar) return fail("Too short: 8 bars at least");
  grid.bars = bars;

  // the beat, roughly: where the low sounds begin
  const Row low = onsets(Row(mono.begin(), mono.end()), 35, 130);
  const Row h = fold(low, beat);
  double off = (double)(std::max_element(h.begin(), h.end()) - h.begin()) / 400 * beat;
  const double lowest = 2.1 * bar, most = (double)N - (bars + 2.1) * bar;
  double first;
  if (cut.start >= 0) first = off + std::round((cut.start * SR - off) / beat) * beat;
  else {  // the bars whose quietest one is loudest
    double best = -1;
    first = off + std::ceil((lowest - off) / bar) * bar;
    for (double f = first; f <= most; f += bar) {
      double least = 1e9;
      for (int k = 0; k < bars; ++k) {
        double s = 0;
        for (long long i = (long long)(f + k * bar), e = (long long)(f + (k + 1) * bar); i < e; ++i) s += mono[(size_t)i] * mono[(size_t)i];
        least = std::min(least, s);
      }
      if (least > best * 1.02) best = least, first = f;
    }
  }
  while (first < lowest) first += bar;
  while (first > most) first -= beat;

  // these bars and two on each side, in 16 bit
  const long long from = (long long)(first - 2.05 * bar), n = (long long)((bars + 4.1) * bar);
  Two x;
  ai::Audio in;
  in.sr = SR; in.ch.resize(2);
  for (size_t c = 0; c < 2; ++c)
    for (long long i = 0; i < n; ++i) {
      const double v = std::clamp(std::round((double)(c ? song.R() : song.L())[from + i] * 32768), -32768., 32767.);
      x[c].push_back(v); in.ch[c].push_back((float)(v / 32768));
    }
  std::vector<ai::Audio> four;
  if (!split(in, four, err)) return false;
  if (four.size() < 3) return fail("Song could not be split");
  if (!told(.6)) return fail("Stopped");
  auto stem = [&](size_t k) {
    Two o{Row((size_t)n, 0), Row((size_t)n, 0)};
    if (k < four.size() && !four[k].ch.empty())
      for (size_t c = 0; c < 2; ++c) { const float* p = c ? four[k].R() : four[k].L(); for (size_t i = 0; i < std::min((size_t)n, four[k].frames()); ++i) o[c][i] = std::round((double)p[i] * 32768); }
    return o;
  };
  const Two drums = stem(0), bass = stem(1);

  // the beat on the drums alone: a bass can fool the look above. Then the foot of the kick, to the sample
  double pos = first - (double)from;  // of the loop's bar 1, in the piece
  {
    Row m((size_t)n), lowDrums;
    for (size_t i = 0; i < m.size(); ++i) m[i] = (drums[0][i] + drums[1][i]) / 65536;
    lowDrums = m;
    band(lowDrums, 35, 130);
    Row d(lowDrums.size() / HOP);
    for (size_t i = 1; i < d.size(); ++i) d[i] = std::max(0., rms(&lowDrums[i * HOP], HOP) - rms(&lowDrums[(i - 1) * HOP], HOP));
    const Row f = fold(d, beat);
    const auto top = std::max_element(f.begin(), f.end());
    Row sorted = f;
    std::sort(sorted.begin(), sorted.end());
    grid.steady = (float)std::min(99., *top / (sorted[200] + 1e-9));
    if (grid.steady > 3 && rms(m.data(), m.size()) > .003) {
      const double c = ((double)(top - f.begin()) + .5) / 400 * beat;
      const int w = (int)(.09 * SR), w2 = (int)(.02 * SR);
      Row e((size_t)(w + w2), 0);
      for (double p = c + beat * std::ceil((w - c) / beat); p + w2 < (double)n; p += beat)
        for (int i = 0; i < w + w2; ++i) e[(size_t)i] += m[(size_t)((long long)std::round(p) - w + i)] * m[(size_t)((long long)std::round(p) - w + i)];
      Row l(e.size());
      double peak = 0, s = 0;
      for (size_t i = 0; i < e.size(); ++i) { s += e[i] - (i >= 32 ? e[i - 32] : 0); l[i] = std::sqrt(std::max(0., s) / 32) + 1e-6; peak = std::max(peak, l[i]); }
      for (double& v : l) v = std::log(v + .03 * peak);
      size_t z = 64;
      for (size_t i = 64; i + 128 < l.size(); ++i) if (l[i + 128] - l[i] > l[z + 128] - l[z]) z = i;
      size_t foot = 0;
      while (foot < 128 && l[z + foot] <= l[z] + .15 * (l[z + 128] - l[z])) ++foot;
      const double at = c - w + (double)(z + foot) - 24;  // the window above ends at its sample
      pos = at + std::round((pos - at) / beat) * beat;
    }
  }
  while (pos < 1.1 * bar) pos += beat;
  grid.first = (double)from + pos;
  auto sampleOf = [&](double b) { return (long long)std::llround(pos + b * beat); };
  const int NB = bars * 4;

  // the kick out of the drums: the middle of all kicks, laid under each beat that has one
  Two kick{Row((size_t)n, 0), Row((size_t)n, 0)};
  const auto H = (long long)(.5 * beat);
  std::vector<int> beats;
  for (int b = -8; b < NB + 8; ++b) if (sampleOf(b) > LEAD && sampleOf(b) + (long long)beat < n) beats.push_back(b);
  auto middle = [&](const std::vector<int>& of) {
    Two T{Row((size_t)H, 0), Row((size_t)H, 0)};
    Row v(of.size());
    if (!of.empty())
      for (size_t c = 0; c < 2; ++c)
        for (long long i = 0; i < H; ++i) {
          for (size_t k = 0; k < of.size(); ++k) v[k] = drums[c][(size_t)(sampleOf(of[k]) - LEAD + i)];
          std::nth_element(v.begin(), v.begin() + (long)(v.size() / 2), v.end());
          T[c][(size_t)i] = v[v.size() / 2];
        }
    return T;
  };
  auto fits = [&](int b, const Two& T, double& gain) {
    double p = 0, q = 0, r = 0;
    for (size_t c = 0; c < 2; ++c) for (long long i = 0; i < H; ++i) { const double u = drums[c][(size_t)(sampleOf(b) - LEAD + i)], v = T[c][(size_t)i]; p += u * v; q += u * u; r += v * v; }
    gain = p / (r + 1e-9);
    return p / (std::sqrt(q * r) + 1e-9);
  };
  {
    std::vector<int> even, good;
    for (int b : beats) if (b % 2 == 0) even.push_back(b);
    const Two ref = middle(even);
    double g = 0;
    for (int b : even) if (fits(b, ref, g) > .95) good.push_back(b);
    if (good.size() >= 4) {
      Two T = middle(good);
      for (auto& r : T) {
        Row lo = r;
        both(pass(false, 1200, .5412), lo); both(pass(false, 1200, 1.3066), lo);
        for (long long i = 0; i < H; ++i) {
          const double w = i < 1100 ? 1 : i < 1900 ? .5 + .5 * std::cos(kPi * (double)(i - 1100) / 800) : 0;            // the hats of the usual pattern stay in the tops
          const double end = i < H - 1500 ? 1 : .5 + .5 * std::cos(kPi * (double)(i - H + 1500) / 1500);
          r[(size_t)i] = (lo[(size_t)i] + (r[(size_t)i] - lo[(size_t)i]) * w) * end;
        }
      }
      for (int b : beats)
        if (double gain; fits(b, ref, g) > .6 && (fits(b, T, gain), true))
          for (size_t c = 0; c < 2; ++c) for (long long i = 0; i < H; ++i) kick[c][(size_t)(sampleOf(b) - LEAD + i)] += std::round(T[c][(size_t)i] * std::clamp(gain, 0., 1.1));
    }
  }
  std::array<Two, 4> Q;  // kick, tops, bass, and everything else: together they are the song
  Q[0] = kick; Q[1] = drums; Q[2] = bass; Q[3] = x;
  for (size_t c = 0; c < 2; ++c) for (size_t i = 0; i < (size_t)n; ++i) { Q[1][c][i] -= kick[c][i]; Q[3][c][i] -= drums[c][i] + bass[c][i]; }
  if (!told(.65)) return fail("Stopped");

  static const char* kinds[] = {"kick", "tops", "bass", "synth"};
  std::vector<Place> parts;
  for (int b = 0; b < NB; ++b) {
    parts.push_back({0, (double)b, b + 1., "kick"});
    for (int k = 0; k < 2; ++k) parts.push_back({1, b + k * .5, b + k * .5 + .5, k ? "hat" : b % 2 ? "snare" : "perc"});
    for (int k = 0; k < 4; ++k) parts.push_back({2, b + k * .25, b + k * .25 + .25, "bass"});
    for (int k = 0; k < 2; ++k) parts.push_back({3, b + k * .5, b + k * .5 + .5, "lead"});
  }
  std::vector<Line> lines;
  for (size_t k = 0; k < 4; ++k) lines.push_back({kinds[k], std::move(Q[k])});
  return cutUp(lines, parts, {cut.name, grid.bpm, NB, pos}, {}, folder, say, cancel, err);
}

// where the parts of a track begin: at its notes, where it has some; a recording is cut on the grid
static std::vector<Place> placesOf(const PadPart& p, int stem, int beats, std::vector<std::vector<int>>& chords) {
  static constexpr const char* known[] = {"kick", "snare", "hat", "perc", "bass", "chord", "lead", "vocal", "fx"};
  const char* kind = "fx";
  for (auto* k : known) if (p.kind == k) kind = k;
  const std::string k = kind;
  const bool drum = k == "kick" || k == "snare" || k == "hat" || k == "perc";
  std::vector<Place> out;
  if (p.notes.empty() && !p.recorded) return out;  // nothing begins here: what still rings goes on by itself
  if (p.notes.empty()) {
    const double step = k == "kick" || k == "vocal" ? 1 : k == "bass" ? .25 : k == "fx" ? 4 : .5;
    for (int i = 0; i * step < beats - 1e-9; ++i) out.push_back({stem, i * step, std::min<double>(beats, (i + 1) * step), kind});
    return out;
  }
  auto notes = p.notes;
  std::sort(notes.begin(), notes.end(), [](auto& a, auto& b) { return a.at < b.at; });
  constexpr double near = .1, most = 4;  // beats: a strum is one part; a longer part begins again, it is the same sound that goes on
  struct On { double at; std::vector<int> p; };
  std::vector<On> on;
  for (auto& n : notes) {
    if (n.at >= beats - near / 2 || n.at + n.len <= 0 || (n.at < -near && n.at + n.len < near)) continue;
    const double a = std::max(0., n.at);
    if (on.empty() || a - on.back().at >= near) on.push_back({a, {}});
    on.back().p.push_back(n.pitch);
  }
  for (auto& o : on) { std::sort(o.p.begin(), o.p.end()); o.p.erase(std::unique(o.p.begin(), o.p.end()), o.p.end()); }
  if (on.empty()) return out;
  if (on[0].at < near) on[0].at = 0;  // before a later first note nothing is hit: what still rings there goes on by itself
  for (size_t i = 0; i < on.size(); ++i) {
    const double to = i + 1 < on.size() ? on[i + 1].at : beats;
    int note = -1;
    if (!drum && on[i].p.size() == 1) note = on[i].p[0];
    else if (!drum) {  // a chord is known by its number, above all notes
      const auto c = std::find(chords.begin(), chords.end(), on[i].p);
      note = kChordNote + (int)(c - chords.begin());
      if (c == chords.end()) chords.push_back(on[i].p);
    }
    for (double a = on[i].at; a < to - 1e-9; a += most) {
      const double e = to - a - most < near ? to : a + most;
      out.push_back({stem, a, e, kind, note, drum ? std::vector<int>{} : on[i].p});
      if (e == to) break;
    }
  }
  return out;
}

bool makePadParts(const ai::Audio& mix, std::vector<PadPart> parts, const PadGround& g, const std::string& folder,
                  const std::function<void(double)>& say, const std::atomic<bool>& cancel, std::string& err, std::vector<std::vector<int>>* known) {
  auto fail = [&](const char* t) { err = t; return false; };
  const double beat = SR * 60 / std::max(1., g.bpm);
  const auto n = (long long)mix.frames();
  if (g.bpm < 20 || g.bpm > 400 || g.beats < 1) return fail("Too short");
  if (mix.ch.empty() || std::fabs(mix.sr - SR) > 1) return fail("Song must come at 44.1 kHz");
  if (g.first < 4 * beat + LEAD + 2 || (double)n < g.first + (g.beats + 4) * beat + 2) return fail("Too short");
  auto whole = [&](const ai::Audio& a) {
    Two x;
    for (size_t c = 0; c < 2; ++c) {
      x[c].assign((size_t)n, 0);
      if (a.ch.empty()) continue;
      const float* p = c ? a.R() : a.L();
      for (size_t i = 0; i < std::min((size_t)n, a.frames()); ++i) x[c][i] = (double)p[i] * 32768;  // not rounded: 32-bit files keep it all
    }
    return x;
  };
  Two rest = whole(mix);
  const double all = rms(rest);
  if (all < 1 && !known) return fail("Nothing sounds here");  // in a whole song a silent part is a part
  std::vector<Line> lines;
  std::vector<Place> places;
  std::vector<std::vector<int>> mine, &chords = known ? *known : mine;
  for (auto& p : parts) {
    Two x = whole(p.sound);
    p.sound = {};
    const auto a = (long long)g.first, len = (long long)(g.beats * beat);
    if (rms(part(x, a, len)) < 3 || (int)lines.size() >= 15) continue;  // silent here; what does not fit stays in the rest
    for (size_t c = 0; c < 2; ++c) for (size_t i = 0; i < (size_t)n; ++i) rest[c][i] -= x[c][i];
    for (auto& q : placesOf(p, (int)lines.size(), g.beats, chords)) places.push_back(std::move(q));
    lines.push_back({p.name, std::move(x)});
  }
  if (lines.empty() && !known) return fail("No track plays here");
  if (say) say(.65);
  // what the tracks alone do not add up to: the Master's own work, sounds no track owns. No pad plays it, it runs along
  if (rms(rest) >= .02 || lines.empty()) lines.push_back({"rest", std::move(rest)});
  return cutUp(lines, places, {g.name, g.bpm, g.beats, g.first, g.most}, {g.scale}, folder, say, cancel, err);
}
}  // namespace fn::ctl
