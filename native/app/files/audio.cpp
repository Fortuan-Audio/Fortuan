// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 16): see audio.h.
#include "files/audio.h"

#include "loops/rex.h"
#include "../../common/wav64.h"
#include "../../dsp/al_level.h"
#include "../../dsp/al_loudness.h"
#include "../../dsp/al_noiseshape.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

#include "dr_libs/dr_flac.h"
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_libs/dr_mp3.h"
#include "files/m4a.h"
#include "files/ogg.h"

extern "C" {
#include "layer3.h"
}

namespace fn::files {
namespace {

constexpr double kPi = 3.14159265358979323846;

bool readFile(const std::string& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream s;
  s << f.rdbuf();
  out = s.str();
  return true;
}
bool writeFile(const std::string& p, const std::string& b) {
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(b.data(), (std::streamsize)b.size());
  f.close();
  return bool(f);
}
uint32_t rd32(const char* p) { return (uint32_t)(uint8_t)p[0] | (uint32_t)(uint8_t)p[1] << 8 | (uint32_t)(uint8_t)p[2] << 16 | (uint32_t)(uint8_t)p[3] << 24; }
uint16_t rd16(const char* p) { return (uint16_t)((uint8_t)p[0] | (uint8_t)p[1] << 8); }
void put32(std::string& o, uint32_t v) { for (int i = 0; i < 4; ++i) o += (char)(v >> (8 * i)); }
void put16(std::string& o, uint16_t v) { o += (char)v; o += (char)(v >> 8); }

// ---- dither: a small fast PRNG (xorshift32), TPDF = two uniforms
struct Rng {
  uint32_t s;
  explicit Rng(uint32_t seed) : s(seed ? seed : 1) {}
  uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
  double uni() { return (next() >> 8) * (1.0 / 16777216.0); }  // [0, 1)
};

// float -> integer samples (one channel): TPDF dither, or with `shape` the psychoacoustic shaper for this rate
void quantize(const std::vector<float>& in, int bits, bool dither, int shape, double sr, Rng& rng, std::vector<int32_t>& out) {
  const double scale = std::ldexp(1.0, bits - 1), lo = -scale, hi = scale - 1;
  out.resize(in.size());
  if (dither && shape > 0) {
    al::dsp::NoiseShaper ns;
    ns.prepare(shape > 1 ? al::dsp::DitherMode::Strong : al::dsp::DitherMode::Gentle, bits, sr, 1, rng.next());
    ns.process(0, in.data(), out.data(), (int)in.size());
    return;
  }
  for (size_t i = 0; i < in.size(); ++i) {
    const double d = dither ? rng.uni() - rng.uni() : 0;
    out[i] = (int32_t)std::clamp(std::floor((double)in[i] * scale + d + 0.5), lo, hi);
  }
}

// ---- FLAC encoder (subset: fixed predictors 0..4, Rice codes with one partition, verbatim and constant subframes)
struct Bits {
  std::string out;
  uint64_t acc = 0;
  int n = 0;
  void put(uint32_t v, int bits) {
    if (bits == 0) return;
    acc = (acc << bits) | (bits == 32 ? v : (v & ((1u << bits) - 1)));
    n += bits;
    while (n >= 8) { out += (char)(uint8_t)(acc >> (n - 8)); n -= 8; }
  }
  void sput(int64_t v, int bits) { put((uint32_t)(v & ((bits == 32) ? 0xffffffffu : ((1u << bits) - 1))), bits); }
  void zeros(uint64_t k) { while (k >= 32) { put(0, 32); k -= 32; } put(0, (int)k); }
  void align() { if (n) put(0, 8 - n); }
  void add(const Bits& o) {
    for (char c : o.out) put((uint8_t)c, 8);
    if (o.n) put((uint32_t)(o.acc & ((1u << o.n) - 1)), o.n);
  }
};
uint8_t crc8(const uint8_t* p, size_t n) {
  uint8_t c = 0;
  for (size_t i = 0; i < n; ++i) { c ^= p[i]; for (int k = 0; k < 8; ++k) c = (uint8_t)((c & 0x80) ? (c << 1) ^ 0x07 : c << 1); }
  return c;
}
uint16_t crc16(const uint8_t* p, size_t n) {
  uint16_t c = 0;
  for (size_t i = 0; i < n; ++i) { c ^= (uint16_t)(p[i] << 8); for (int k = 0; k < 8; ++k) c = (uint16_t)((c & 0x8000) ? (c << 1) ^ 0x8005 : c << 1); }
  return c;
}
void utf8Num(Bits& b, uint32_t v) {  // the frame number, coded as UTF-8 (up to 31 bits)
  if (v < 0x80) { b.put(v, 8); return; }
  int extra = v < 0x800 ? 1 : v < 0x10000 ? 2 : v < 0x200000 ? 3 : v < 0x4000000 ? 4 : 5;
  static const uint8_t lead[] = {0, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC};
  b.put(lead[extra] | (v >> (6 * extra)), 8);
  for (int i = extra - 1; i >= 0; --i) b.put(0x80 | ((v >> (6 * i)) & 0x3f), 8);
}
int64_t residual(const int32_t* x, size_t i, int order) {
  switch (order) {
    case 0: return x[i];
    case 1: return (int64_t)x[i] - x[i - 1];
    case 2: return (int64_t)x[i] - 2 * (int64_t)x[i - 1] + x[i - 2];
    case 3: return (int64_t)x[i] - 3 * (int64_t)x[i - 1] + 3 * (int64_t)x[i - 2] - x[i - 3];
    default: return (int64_t)x[i] - 4 * (int64_t)x[i - 1] + 6 * (int64_t)x[i - 2] - 4 * (int64_t)x[i - 3] + x[i - 4];
  }
}
inline uint64_t folded(int64_t r) { return (uint64_t)(r >= 0 ? 2 * r : -2 * r - 1); }
// a channel's block: the best of silence, plain samples and the five fixed predictors. parts = up to 2^parts Rice partitions,
// each with a parameter of its own (0 = one for the whole block)
void subframe(Bits& b, const int32_t* x, size_t n, int bps, int parts) {
  bool constant = true;
  for (size_t i = 1; i < n && constant; ++i) constant = x[i] == x[0];
  if (constant) { b.put(0, 8); b.sput(x[0], bps); return; }  // 0 | 000000 | 0, then the value
  int best = -1, bestP = 0;
  uint64_t bestBits = (uint64_t)n * bps;  // verbatim
  std::vector<int> bestK;
  const int maxOrder = (int)std::min<size_t>(4, n - 1);
  std::vector<uint64_t> u(n);
  std::vector<int> ks;
  for (int o = 0; o <= maxOrder; ++o) {
    for (size_t i = o; i < n; ++i) u[i] = folded(residual(x, i, o));
    for (int p = 0; p <= parts; ++p) {
      const size_t each = n >> p;
      if (each << p != n || each <= (size_t)o) break;
      uint64_t bits = 6 + 2 + 2 + 4 + (uint64_t)o * bps;
      ks.clear();
      for (size_t part = 0; part < (size_t)1 << p; ++part) {
        const size_t from = part ? part * each : (size_t)o, to = (part + 1) * each;
        uint64_t sum = 0, least = ~0ull;
        for (size_t i = from; i < to; ++i) sum += u[i];
        const double mean = (double)sum / (double)(to - from);
        const int k0 = mean > 1 ? (int)std::floor(std::log2(mean)) : 0;
        int kBest = 0;
        for (int k = std::max(0, k0 - 1); k <= std::min(30, k0 + 2); ++k) {
          uint64_t q = (uint64_t)(to - from) * (k + 1);
          for (size_t i = from; i < to; ++i) q += u[i] >> k;
          if (q < least) { least = q; kBest = k; }
        }
        ks.push_back(kBest);
        bits += 5 + least;
        if (bits >= bestBits) break;
      }
      if (bits < bestBits) { bestBits = bits; best = o; bestP = p; bestK = ks; }
    }
  }
  if (best < 0) {  // verbatim
    b.put(0x02, 8);  // 0 | 000001 | 0
    for (size_t i = 0; i < n; ++i) b.sput(x[i], bps);
    return;
  }
  b.put((uint32_t)((8 + best) << 1), 8);  // 0 | 001xxx | 0
  for (int i = 0; i < best; ++i) b.sput(x[i], bps);
  b.put(1, 2);                 // RICE2: 5-bit parameters
  b.put((uint32_t)bestP, 4);   // 2^bestP partitions
  const size_t each = n >> bestP;
  for (size_t part = 0; part < bestK.size(); ++part) {
    const int k = bestK[part];
    b.put((uint32_t)k, 5);
    for (size_t i = part ? part * each : (size_t)best; i < (part + 1) * each; ++i) {
      const uint64_t v = folded(residual(x, i, best));
      b.zeros(v >> k);
      b.put(1, 1);
      if (k) b.put((uint32_t)(v & ((1ull << k) - 1)), k);
    }
  }
}

}  // namespace

std::string encodeFlac(const Pcm& in, int bits) {
  WriteOpts o;
  o.bits = bits;
  o.flacBest = false;
  return encodeFlac(in, o);
}
std::string encodeFlac(const Pcm& in, const WriteOpts& o) {
  const int bits = o.bits <= 16 ? 16 : 24;
  const int ch = in.channels();
  const size_t frames = in.frames();
  const uint32_t block = 4096;
  Rng rng(o.seed);
  std::vector<int32_t> q[2];
  quantize(in.L, bits, o.dither, o.shape, in.sr, rng, q[0]);
  if (ch == 2) quantize(in.R, bits, o.dither, o.shape, in.sr, rng, q[1]);
  const int parts = o.flacBest ? 6 : 0;
  std::vector<int32_t> mid, side;
  Bits b;
  b.out = "fLaC";
  b.put(0x80, 8);  // last metadata block, STREAMINFO
  b.put(34, 24);
  b.put(block, 16);
  b.put(block, 16);
  b.put(0, 24);
  b.put(0, 24);
  b.put((uint32_t)std::lround(in.sr), 20);
  b.put((uint32_t)(ch - 1), 3);
  b.put((uint32_t)(bits - 1), 5);
  b.put((uint32_t)((uint64_t)frames >> 32), 4);
  b.put((uint32_t)frames, 32);
  for (int i = 0; i < 4; ++i) b.put(0, 32);  // MD5 unknown
  // the sample rate in every block, not only at the top of the file: macOS decodes nothing without it (hands-on test, 23 Dec 2026)
  static constexpr int kRates[] = {0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
  uint32_t rateCode = 0;
  for (uint32_t i = 1; i < 12; ++i) if (std::lround(in.sr) == kRates[i]) rateCode = i;
  if (!rateCode && in.sr > 0 && in.sr < 65535.5) rateCode = 13;  // another one: in Hz, at the end of the header
  uint32_t num = 0;
  for (size_t at = 0; at < frames; at += block, ++num) {
    const size_t n = std::min<size_t>(block, frames - at);
    // two channels: apart, or one of them (or their middle) with the difference, whichever is the shortest
    Bits sub[2];
    int how = ch - 1;
    if (ch == 2 && o.flacBest) {
      const int32_t *l = q[0].data() + at, *r = q[1].data() + at;
      mid.resize(n); side.resize(n);
      for (size_t i = 0; i < n; ++i) { side[i] = l[i] - r[i]; mid[i] = (int32_t)(((int64_t)l[i] + r[i]) >> 1); }
      Bits L, R, M, S;
      subframe(L, l, n, bits, parts); subframe(R, r, n, bits, parts);
      subframe(M, mid.data(), n, bits, parts); subframe(S, side.data(), n, bits + 1, parts);
      auto size = [](const Bits& a) { return a.out.size() * 8 + (size_t)a.n; };
      const size_t c[4] = {size(L) + size(R), size(L) + size(S), size(S) + size(R), size(M) + size(S)};
      const int k = (int)(std::min_element(c, c + 4) - c);
      how = k == 0 ? 1 : 7 + k;  // 8 left + side, 9 side + right, 10 middle + side
      sub[0] = std::move(k == 2 ? S : k == 3 ? M : L);
      sub[1] = std::move(k == 0 || k == 2 ? R : S);
    } else {
      for (int c = 0; c < ch; ++c) subframe(sub[c], q[c].data() + at, n, bits, parts);
    }
    const size_t start = b.out.size();
    b.put(0xFFF8, 16);                   // sync, fixed block size
    b.put(0x7, 4);                       // block size: 16 bits at the end of the header
    b.put(rateCode, 4);
    b.put((uint32_t)how, 4);
    b.put(bits == 16 ? 4 : 6, 3);
    b.put(0, 1);
    utf8Num(b, num);
    b.put((uint32_t)(n - 1), 16);
    if (rateCode == 13) b.put((uint32_t)std::lround(in.sr), 16);
    b.put(crc8((const uint8_t*)b.out.data() + start, b.out.size() - start), 8);
    for (int c = 0; c < ch; ++c) b.add(sub[c]);
    b.align();
    uint16_t crc = crc16((const uint8_t*)b.out.data() + start, b.out.size() - start);
    b.put(crc, 16);
  }
  return std::move(b.out);
}

namespace {
// the frames of a WAV file, a piece at a time: read(at, to, n) = n bytes of the file
template <class Read> bool wavSound(const al::wav64::Info& w, Read&& read, Pcm& out, std::string& err) {
  const int fmt = w.fmt, ch = w.ch, bits = w.bits;
  if (!w.at || !ch || !w.sr || !bits) { err = "the WAV file has no audio"; return false; }
  if (!(fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) && !(fmt == 3 && (bits == 32 || bits == 64))) {
    err = "this WAV sample format is not supported";
    return false;
  }
  const size_t bps = (size_t)bits / 8, each = bps * (size_t)ch, frames = (size_t)(w.len / each);
  out.sr = w.sr;
  out.L.assign(frames, 0);
  out.R.clear();
  if (ch > 1) out.R.assign(frames, 0);
  std::vector<char> buf(each * std::min<size_t>(frames, 65536 / each + 1));
  for (size_t at = 0; at < frames;) {
    const size_t n = std::min(frames - at, buf.size() / each);
    if (!read(w.at + at * each, buf.data(), n * each)) { err = "the WAV file could not be read to its end"; return false; }
    for (size_t i = 0; i < n; ++i)
      for (int c = 0; c < std::min(ch, 2); ++c) {
        const char* q = buf.data() + (i * (size_t)ch + (size_t)c) * bps;
        double v = 0;
        if (fmt == 3 && bits == 32) { float f; std::memcpy(&f, q, 4); v = f; }
        else if (fmt == 3) { double f; std::memcpy(&f, q, 8); v = f; }
        else if (bits == 8) v = ((int)(uint8_t)q[0] - 128) / 128.0;
        else if (bits == 16) v = (int16_t)rd16(q) / 32768.0;
        else if (bits == 24) v = (int32_t)(((uint32_t)(uint8_t)q[0] << 8 | (uint32_t)(uint8_t)q[1] << 16 | (uint32_t)(uint8_t)q[2] << 24)) / 2147483648.0;
        else v = (int32_t)rd32(q) / 2147483648.0;
        (c ? out.R : out.L)[at + i] = std::isfinite(v) ? (float)v : 0.f;
      }
    at += n;
  }
  return true;
}
const char* wavError(const char* e) { return std::strcmp(e, "not a WAV file") ? "the WAV file has no audio" : e; }
}  // namespace

bool parseWav(const std::string& s, Pcm& out, std::string& err) {
  auto read = [&s](uint64_t at, void* to, size_t n) { if (at > s.size() || n > s.size() - at) return false; std::memcpy(to, s.data() + at, n); return true; };
  al::wav64::Info w;
  if (const char* e = al::wav64::find(read, s.size(), w)) { err = wavError(e); return false; }
  return wavSound(w, read, out, err);
}

// a big WAV straight from the disk: a recording of hours is several GB, and there is no room for it twice
static bool readBigWav(std::FILE* f, Pcm& out, std::string& err) {
  al::wav64::Info w;
  if (const char* e = al::wav64::find(f, w)) { err = wavError(e); return false; }
  return wavSound(w, [f](uint64_t, void* to, size_t n) { return std::fread(to, 1, n, f) == n; }, out, err);  // one piece after the other
}

bool wavInfo(const std::string& path, WavInfo& out) {
  std::ifstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
  const std::streamoff size = f ? (std::streamoff)f.tellg() : 0;
  al::wav64::Info w;
  auto read = [&f](uint64_t at, void* to, size_t n) { f.clear(); f.seekg((std::streamoff)at); return bool(f.read((char*)to, (std::streamsize)n)); };
  if (size <= 0 || al::wav64::find(read, (uint64_t)size, w)) return false;
  const uint64_t each = (uint64_t)w.ch * (uint64_t)(w.bits / 8);
  if (!each || !w.sr) return false;
  out.channels = w.ch;
  out.rate = w.sr;
  out.secs = (double)(w.len / each) / w.sr;
  return true;
}
bool readAudioBytes(const std::string& s, Pcm& out, std::string& err) {
  out.loop.reset();
  if (const loops::LoopInfo i = loops::infoOf(s); i.any()) out.loop = std::make_shared<loops::LoopInfo>(i);
  if (loops::isRex(s)) {
    const auto loop = std::make_shared<loops::LoopInfo>();
    out.loop = loop;
    return loops::readRex(s, out.L, out.R, out.sr, *loop, err);
  }
  if (s.size() >= 4 && s.compare(0, 4, "fLaC") == 0) {
    unsigned int ch = 0, sr = 0;
    drflac_uint64 n = 0;
    float* f = drflac_open_memory_and_read_pcm_frames_f32(s.data(), s.size(), &ch, &sr, &n, nullptr);
    if (!f || !ch) { err = "the FLAC file could not be read"; return false; }
    out.sr = sr;
    out.L.resize(n);
    out.R.clear();
    if (ch > 1) out.R.resize(n);
    for (drflac_uint64 i = 0; i < n; ++i) { out.L[i] = f[i * ch]; if (ch > 1) out.R[i] = f[i * ch + 1]; }
    drflac_free(f, nullptr);
    return true;
  }
  if (isOgg(s)) {
    int64_t total = 0;
    return readOgg(s, INT64_MAX, out.L, out.R, out.sr, total, err);
  }
  if (isM4a(s)) {
    int64_t total = 0;
    return readM4a(s, INT64_MAX, out.L, out.R, out.sr, total, err);
  }
  if (isCaf(s)) {
    int64_t total = 0;
    return readCaf(s, INT64_MAX, out.L, out.R, out.sr, total, err);
  }
  const bool sync = s.size() >= 4 && (uint8_t)s[0] == 0xFF && ((uint8_t)s[1] & 0xE6) == 0xE2;  // a layer III frame
  if (sync || (s.size() >= 10 && s.compare(0, 3, "ID3") == 0)) {
    // the encoder's silence at both ends (LAME and Info tags) is taken off by dr_mp3, so loops stay in time
    drmp3_config c{};
    drmp3_uint64 n = 0;
    float* f = drmp3_open_memory_and_read_pcm_frames_f32(s.data(), s.size(), &c, &n, nullptr);
    if (!f || !c.channels || !n) { if (f) drmp3_free(f, nullptr); err = "the MP3 file could not be read"; return false; }
    out.sr = c.sampleRate;
    out.L.resize(n);
    out.R.clear();
    if (c.channels > 1) out.R.resize(n);
    for (drmp3_uint64 i = 0; i < n; ++i) { out.L[i] = f[i * c.channels]; if (c.channels > 1) out.R[i] = f[i * c.channels + 1]; }
    drmp3_free(f, nullptr);
    return true;
  }
  return parseWav(s, out, err);
}

bool readAudio(const std::string& path, Pcm& out, std::string& err) {
  if (std::FILE* f = std::fopen(path.c_str(), "rb")) {
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> own(f, &std::fclose);
    uint8_t h[12];
    if (al::wav64::size(f) > (256u << 20) && al::wav64::seek(f, 0) && std::fread(h, 1, 12, f) == 12 && al::wav64::isWav(h)) {
      out.loop.reset();  // nothing this long is a loop
      return readBigWav(f, out, err);
    }
  }
  std::string s;
  if (!readFile(path, s)) { err = "cannot read " + path; return false; }
  return readAudioBytes(s, out, err);
}

int shapeFor(const std::string& dither, Format format, int bits) {
  if (format == Format::Mp3) return 0;
  if (bits > 16) return 0;  // at 24 bit the noise is far below hearing: plain TPDF
  return dither == "strong" ? 2 : dither == "shaped" ? 1 : 0;
}

std::string formatExt(Format f) {
  switch (f) {
    case Format::Flac: return ".flac";
    case Format::Mp3: return ".mp3";
    case Format::Iamf: return ".iamf";
    case Format::Wav: return ".wav";
  }
  return ".wav";
}

bool wavFits(size_t frames, int channels, int bits) {
  const uint64_t each = (uint64_t)channels * (bits >= 32 ? 4 : bits <= 16 ? 2 : 3);
  return each == 0 || frames <= (0xffffffffull - 36) / each;
}

namespace {
// IAMF v1.1, sections 3 and 5: one Simple Profile sequence, one stereo audio element and one stereo mix.
// https://aomediacodec.github.io/iamf/v1.1.0.html
void putLeb128(std::string& out, uint32_t v) {
  while (v >= 128) {
    out += (char)((v & 127) | 128);
    v >>= 7;
  }
  out += (char)v;
}

void putBe(std::string& out, uint32_t v, int bytes) {
  for (int i = bytes - 1; i >= 0; --i) out += (char)(v >> (8 * i));
}

void putIamfObu(std::string& out, uint8_t header, const std::string& body) {
  out += (char)header;
  putLeb128(out, (uint32_t)body.size());
  out += body;
}

bool encodeIamf(const Pcm& in, const WriteOpts& o, std::string& out, std::string& err) {
  if (in.sr != kIamfRate || o.bits != kIamfBits || in.L.empty() || in.L.size() != in.R.size()) {
    err = "IAMF needs 48 kHz, 24-bit stereo";
    return false;
  }
  const auto finite = [](float sample) { return std::isfinite(sample); };
  if (!std::all_of(in.L.begin(), in.L.end(), finite) || !std::all_of(in.R.begin(), in.R.end(), finite)) {
    err = "IAMF input has invalid samples";
    return false;
  }

  constexpr size_t frameSamples = 960;  // 20 ms at 48 kHz
  constexpr uint8_t sequenceHeader = 31 << 3, codecConfig = 0 << 3, audioElement = 1 << 3;
  constexpr uint8_t mixPresentation = 2 << 3, delimiter = 4 << 3, frameId0 = 6 << 3, trimmed = 1 << 1;
  putIamfObu(out, sequenceHeader, {'i', 'a', 'm', 'f', 0, 0});  // primary and additional profiles: Simple
  std::string codec = {0, 'i', 'p', 'c', 'm'};                 // codec config ID 0, linear PCM
  putLeb128(codec, frameSamples);
  codec.append({0, 0, 1, kIamfBits});  // roll distance 0, little-endian samples, bit depth
  putBe(codec, kIamfRate, 4);
  putIamfObu(out, codecConfig, codec);
  putIamfObu(out, audioElement, {
    0, 0, 0, 1, 0, 0,  // element ID 0, channel-based, codec ID 0, one substream (ID 0), no parameters
    0x20, 0x10, 1, 1    // one stereo layer, one substream, coupled L/R
  });

  std::string mix = {0, 0, 1, 1, 0, 0, 0};  // mix ID 0, no labels, one submix/element (ID 0), stereo headphones, no extension
  for (char gainId : {0, 1}) {  // distinct parameter IDs for element and output gains
    mix += gainId;
    putLeb128(mix, kIamfRate);
    mix.append({(char)0x80, 0, 0});  // timing would come from parameter blocks, default gain 0 dB
  }
  mix.append({1, (char)0x80, 0});  // one loudness layout, stereo Sound System A, mandatory loudness fields only
  Rng rng(o.seed);
  std::vector<int32_t> left, right;
  quantize(in.L, kIamfBits, o.dither, 0, kIamfRate, rng, left);
  quantize(in.R, kIamfBits, o.dither, 0, kIamfRate, rng, right);
  constexpr double pcmScale = 1.0 / (1 << (kIamfBits - 1));
  const double lufs = al::dsp::integratedLufs(left.data(), right.data(), left.size(), kIamfRate, pcmScale);
  int32_t peakSample = 0;
  for (size_t i = 0; i < left.size(); ++i)
    peakSample = std::max({peakSample, std::abs(left[i]), std::abs(right[i])});
  const double peak = peakSample * pcmScale;
  const auto q78 = [](double d) { return (uint16_t)std::lround(256 * std::clamp(d, -128.0, 127.99609375)); };
  putBe(mix, q78(lufs), 2);
  putBe(mix, q78(peak > 0 ? 20 * std::log10(peak) : -128.0), 2);
  mix += (char)(o.madeBy ? 1 : 0);  // mix presentation tags
  if (o.madeBy) {
    mix.append("encoder", 8);  // NUL-terminated tag name and value
    mix.append(kMadeBy);
    mix += '\0';
  }
  putIamfObu(out, mixPresentation, mix);

  std::string frame;
  for (size_t at = 0; at < in.frames(); at += frameSamples) {
    putIamfObu(out, delimiter, {});
    frame.clear();
    const size_t count = std::min(in.frames() - at, frameSamples);
    const auto padding = (uint32_t)(frameSamples - count);
    if (padding) {
      putLeb128(frame, padding);  // trim at end
      putLeb128(frame, 0);        // trim at start
    }
    for (size_t i = at; i < at + count; ++i) {
      for (uint32_t sample : {(uint32_t)left[i], (uint32_t)right[i]})
        for (int byte = 0; byte < kIamfBits / 8; ++byte) frame += (char)(sample >> (8 * byte));
    }
    frame.append(padding * 2 * (kIamfBits / 8), '\0');
    putIamfObu(out, frameId0 | (padding ? trimmed : 0), frame);
  }
  return true;
}

void be32(std::string& s, uint32_t v) { for (int i = 3; i >= 0; --i) s += (char)(v >> (8 * i)); }
std::string pictureMime(const std::string& p) { return p.compare(0, 4, "\x89PNG") == 0 ? "image/png" : "image/jpeg"; }
// width and height out of the picture's head (PNG's IHDR, a JPEG's frame marker), 0 = not found: players ask the picture
std::pair<uint32_t, uint32_t> pictureSize(const std::string& p) {
  auto at = [&](size_t i) { return (uint32_t)(uint8_t)p[i]; };
  if (pictureMime(p) == "image/png") {
    if (p.size() < 24) return {0, 0};
    return {at(16) << 24 | at(17) << 16 | at(18) << 8 | at(19), at(20) << 24 | at(21) << 16 | at(22) << 8 | at(23)};
  }
  for (size_t i = 2; i + 9 < p.size() && at(i) == 0xff;) {
    const uint32_t m = at(i + 1);
    if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) return {at(i + 7) << 8 | at(i + 8), at(i + 5) << 8 | at(i + 6)};
    i += 2 + (at(i + 2) << 8 | at(i + 3));
  }
  return {0, 0};
}
std::string id3(const Tags& t, const std::string& app) {
  std::string body;
  auto syncsafe = [](std::string& s, uint32_t v) { for (int i = 3; i >= 0; --i) s += (char)((v >> (7 * i)) & 0x7f); };
  auto frame = [&](const char* id, const std::string& data) {
    body += id;
    syncsafe(body, (uint32_t)data.size());
    body += std::string(2, '\0');
    body += data;
  };
  auto text = [&](const char* id, const std::string& v) { if (!v.empty()) frame(id, std::string(1, '\3') + v); };  // 3 = UTF-8
  text("TIT2", t.title);
  text("TPE1", t.artist);
  if (t.bpm > 0) text("TBPM", std::to_string(t.bpm));
  text("TKEY", shortKey(t.key));
  text("TSSE", app);
  if (!t.picture.empty())  // front cover, no description
    frame("APIC", std::string(1, '\0') + pictureMime(t.picture) + std::string(1, '\0') + std::string(1, '\3') + std::string(1, '\0') + t.picture);
  std::string out{'I', 'D', '3', 4, 0, 0};
  syncsafe(out, (uint32_t)body.size());
  return out + body;
}
void addTags(std::string& b, Format format, const Tags& t, bool madeBy) {
  const std::string name = madeBy ? kMadeBy : "";
  if (name.empty() && !t.any()) return;
  auto le32 = [](std::string& s, uint32_t v) { for (int i = 0; i < 4; ++i) s += (char)(v >> (8 * i)); };
  if (format == Format::Flac) {  // a Vorbis comment block (and the picture) after STREAMINFO, which is then not the last one
    if (b.size() < 42) return;
    std::vector<std::string> entries;
    auto entry = [&](const char* k, const std::string& v) { if (!v.empty()) entries.push_back(std::string(k) + "=" + v); };
    entry("ENCODER", name);
    entry("TITLE", t.title);
    entry("ARTIST", t.artist);
    if (t.bpm > 0) entry("BPM", std::to_string(t.bpm));
    entry("INITIALKEY", shortKey(t.key));
    entry("KEY", t.key);
    std::string body;
    le32(body, (uint32_t)std::string(kMadeBy).size());
    body += kMadeBy;
    le32(body, (uint32_t)entries.size());
    for (auto& e : entries) { le32(body, (uint32_t)e.size()); body += e; }
    std::string picture;
    if (!t.picture.empty()) {
      const std::string mime = pictureMime(t.picture);
      const auto [w, h] = pictureSize(t.picture);
      be32(picture, 3);  // front cover
      be32(picture, (uint32_t)mime.size());
      picture += mime;
      be32(picture, 0);  // no description
      be32(picture, w);
      be32(picture, h);
      be32(picture, 24);
      be32(picture, 0);
      be32(picture, (uint32_t)t.picture.size());
      picture += t.picture;
      if (picture.size() > 0xffffff) picture.clear();  // a block's length holds 24 bits
    }
    auto block = [](int type, const std::string& data, bool last) {
      const uint32_t len = (uint32_t)data.size();
      return std::string{(char)(type | (last ? 0x80 : 0)), (char)(len >> 16), (char)(len >> 8), (char)len} + data;
    };
    b[4] = (char)(b[4] & 0x7f);
    b.insert(42, block(4, body, picture.empty()) + (picture.empty() ? std::string() : block(6, picture, true)));
  } else if (format == Format::Mp3) {
    b.insert(0, id3(t, name));
  } else {  // WAV: a LIST INFO chunk after the sound, and for what INFO has no place for an "id3 " chunk
    std::string list = "INFO";
    auto info = [&](const char* id, const std::string& v) {
      if (v.empty()) return;
      list += id;
      le32(list, (uint32_t)v.size() + 1);
      list += v;
      list += '\0';
      if (list.size() & 1) list += '\0';
    };
    info("ISFT", name);
    info("INAM", t.title);
    info("IART", t.artist);
    std::string add = "LIST";
    le32(add, (uint32_t)list.size());
    add += list;
    if (t.any()) {
      const std::string tag = id3(t, name);
      add += "id3 ";
      le32(add, (uint32_t)tag.size());
      add += tag;
      if (tag.size() & 1) add += '\0';
    }
    if ((uint64_t)b.size() + add.size() + 1 > 0xffffffffull) return;
    if (b.size() & 1) b += '\0';
    b += add;
    const uint32_t riff = (uint32_t)b.size() - 8;
    for (int i = 0; i < 4; ++i) b[4 + i] = (char)(riff >> (8 * i));
  }
}
bool encodeSound(const Pcm& in, const WriteOpts& o, std::string& b, std::string& err);
}  // namespace

std::string shortKey(const std::string& key) {
  size_t i = 0;
  while (i < key.size() && key[i] == ' ') ++i;
  if (i >= key.size()) return "";
  const char n = (char)std::toupper((unsigned char)key[i++]);
  if (n < 'A' || n > 'G') return "";
  std::string out(1, n);
  if (key.compare(i, 3, "\u266f") == 0) { out += '#'; i += 3; }
  else if (key.compare(i, 3, "\u266d") == 0) { out += 'b'; i += 3; }
  else if (i < key.size() && (key[i] == '#' || key[i] == 'b')) out += key[i++];
  std::string rest;
  for (; i < key.size(); ++i) if (key[i] != ' ') rest += (char)std::tolower((unsigned char)key[i]);
  if (rest == "m" || rest.rfind("min", 0) == 0) return out + "m";
  return rest.empty() || rest.rfind("maj", 0) == 0 ? out : "";
}

bool encodeAudio(const Pcm& in, const WriteOpts& o, std::string& b, std::string& err) {
  if (o.format == Format::Iamf) {
    b.clear();
    return encodeIamf(in, o, b, err);
  }
  if (!encodeSound(in, o, b, err)) return false;
  addTags(b, o.format, o.tags, o.madeBy);
  return true;
}

namespace {
bool encodeSound(const Pcm& in, const WriteOpts& o, std::string& b, std::string& err) {
  b.clear();
  const int ch = in.channels();
  const size_t n = in.frames();
  if (o.format == Format::Flac) { b = encodeFlac(in, o); return true; }
  if (o.format == Format::Mp3) {
    const int sr = (int)std::lround(in.sr);
    if (shine_check_config(sr, o.mp3Kbps) < 0) { err = "MP3 takes 32, 44.1 or 48 kHz (this export is at " + std::to_string(sr) + " Hz)"; return false; }
    shine_config_t cfg;
    shine_set_config_mpeg_defaults(&cfg.mpeg);
    cfg.wave.channels = ch == 2 ? PCM_STEREO : PCM_MONO;
    cfg.wave.samplerate = sr;
    cfg.mpeg.mode = ch == 2 ? JOINT_STEREO : MONO;
    cfg.mpeg.bitr = o.mp3Kbps;
    shine_t s = shine_initialise(&cfg);
    if (!s) { err = "the MP3 encoder did not start"; return false; }
    Rng rng(o.seed);
    std::vector<int32_t> qL, qR;
    // shine writes everything 9/8 (1.02 dB) too loud, at every pitch, level and bitrate: taken off here, so the MP3 has the
    // level and the true peak the export measured
    auto level = [](std::vector<float> v) { for (float& x : v) x *= 8.f / 9; return v; };
    quantize(level(in.L), 16, o.dither, 0, in.sr, rng, qL);  // never shaped: the encoder would spend its bits on the moved noise
    if (ch == 2) quantize(level(in.R), 16, o.dither, 0, in.sr, rng, qR);
    const int per = shine_samples_per_pass(s);
    std::vector<int16_t> buf((size_t)per * ch);
    for (size_t at = 0; at < n; at += per) {
      std::fill(buf.begin(), buf.end(), 0);
      for (size_t i = 0; i < (size_t)per && at + i < n; ++i) {
        buf[i * ch] = (int16_t)qL[at + i];
        if (ch == 2) buf[i * ch + 1] = (int16_t)qR[at + i];
      }
      int w = 0;
      unsigned char* d = shine_encode_buffer_interleaved(s, buf.data(), &w);
      b.append((const char*)d, (size_t)w);
    }
    int w = 0;
    unsigned char* d = shine_flush(s, &w);
    b.append((const char*)d, (size_t)w);
    shine_close(s);
    return true;
  }
  // WAV
  const bool flt = o.bits >= 32;
  const int bits = flt ? 32 : o.bits <= 16 ? 16 : 24;
  if (!wavFits(n, (int)ch, bits)) { err = "WAV cannot hold over 4 GB. Export FLAC or a shorter stretch"; return false; }
  const uint32_t bps = (uint32_t)bits / 8, dl = (uint32_t)(n * ch * bps);
  b.reserve(44 + dl);
  b += "RIFF";
  put32(b, 36 + dl);
  b += "WAVEfmt ";
  put32(b, 16);
  put16(b, flt ? 3 : 1);
  put16(b, (uint16_t)ch);
  put32(b, (uint32_t)std::lround(in.sr));
  put32(b, (uint32_t)std::lround(in.sr) * ch * bps);
  put16(b, (uint16_t)(ch * bps));
  put16(b, (uint16_t)bits);
  b += "data";
  put32(b, dl);
  if (flt) {
    for (size_t i = 0; i < n; ++i) {
      float l = in.L[i];
      b.append((const char*)&l, 4);
      if (ch == 2) { float r = in.R[i]; b.append((const char*)&r, 4); }
    }
    return true;
  }
  Rng rng(o.seed);
  std::vector<int32_t> qL, qR;
  quantize(in.L, bits, o.dither, o.shape, in.sr, rng, qL);
  if (ch == 2) quantize(in.R, bits, o.dither, o.shape, in.sr, rng, qR);
  for (size_t i = 0; i < n; ++i)
    for (int c = 0; c < ch; ++c) {
      uint32_t v = (uint32_t)(c ? qR[i] : qL[i]);
      for (uint32_t k = 0; k < bps; ++k) b += (char)(v >> (8 * k));
    }
  return true;
}
}  // namespace

bool writeAudio(const std::string& path, const Pcm& in, const WriteOpts& o, std::string& err) {
  std::string b;
  if (!encodeAudio(in, o, b, err)) return false;
  if (!writeFile(path, b)) { err = "cannot write " + path; return false; }
  return true;
}

// ---- loudness (ITU-R BS.1770-4) and true peak
namespace {
// 4x oversampled peak around every sample, both channels together
void peakEnvelope(const Pcm& in, std::vector<float>& env) {
  env.assign(in.frames(), 0.f);
  for (int c = 0; c < in.channels(); ++c) al::dsp::truePeakEnvelope(c ? in.R.data() : in.L.data(), in.frames(), env.data());
}
double db(double lin) { return lin > 1e-6 ? 20 * std::log10(lin) : -120; }
}  // namespace

Loudness measure(const Pcm& in) {
  Loudness r;
  r.integrated = std::max(-70.0, al::dsp::integratedLufs(in.L.data(), in.channels() > 1 ? in.R.data() : nullptr, in.frames(), in.sr));
  const float sp = std::max(al::dsp::peak(in.L.data(), in.L.size()), al::dsp::peak(in.R.data(), in.R.size()));
  r.samplePeak = db(sp);
  std::vector<float> env;
  peakEnvelope(in, env);
  float tp = sp;
  for (float v : env) tp = std::max(tp, v);
  r.truePeak = db(tp);
  return r;
}

PostReport postProcess(Pcm& io, const PostOpts& o) {
  PostReport rep;
  rep.before = measure(io);
  double g = 0;
  if (o.lufsTarget < 0 && rep.before.integrated > -70) g = o.lufsTarget - rep.before.integrated;
  else if (o.normalizePeak < 0.5 && rep.before.samplePeak > -120) g = o.normalizePeak - rep.before.samplePeak;
  rep.gainDb = g;
  if (g != 0) {
    const float k = (float)std::pow(10.0, g / 20.0);
    for (float& v : io.L) v *= k;
    for (float& v : io.R) v *= k;
  }
  if (o.limiter && !(o.allow > 0 && g == 0 && rep.before.truePeak <= o.ceiling + o.allow)) {
    const size_t n = io.frames();
    const double ceil = std::pow(10.0, o.ceiling / 20.0);
    std::vector<float> env;
    peakEnvelope(io, env);
    std::vector<float> need(n);
    bool any = false;
    for (size_t i = 0; i < n; ++i) { need[i] = env[i] > ceil ? (float)(ceil / env[i]) : 1.f; any |= need[i] < 1.f; }
    if (any) {
      const size_t W = (size_t)std::max(8.0, std::round(io.sr * 0.0015)), half = W / 2;
      // h = the smallest need within +-half (sliding minimum)
      std::vector<float> h(n);
      std::deque<size_t> dq;
      size_t next = 0;
      for (size_t i = 0; i < n; ++i) {
        while (next < n && next <= i + half) { while (!dq.empty() && need[dq.back()] >= need[next]) dq.pop_back(); dq.push_back(next++); }
        while (!dq.empty() && dq.front() + half < i) dq.pop_front();
        h[i] = need[dq.front()];
      }
      // release (back up over ~80 ms) never above h
      const float rel = (float)std::exp(-1.0 / (io.sr * 0.08));
      float s = 1;
      for (size_t i = 0; i < n; ++i) { s = std::min(h[i], 1.f - (1.f - s) * rel); h[i] = s; }
      // box average over the same window: at every sample the result stays at or below the need there
      double acc = 0;
      std::vector<float> gain(n);
      const size_t win = 2 * half + 1;
      for (size_t i = 0; i < n + half; ++i) {
        acc += h[std::min(i, n - 1)];
        if (i >= win) acc -= h[i - win];
        if (i >= half) {
          size_t at = i - half;
          size_t cnt = std::min(win, i + 1);
          gain[at] = (float)(acc / (double)cnt);  // (never the steps of h itself: they click)
        }
      }
      float lowest = 1;
      for (size_t i = 0; i < n; ++i) {
        io.L[i] *= gain[i];
        if (!io.R.empty()) io.R[i] *= gain[i];
        lowest = std::min(lowest, gain[i]);
      }
      rep.limitedDb = db(lowest);
      // last line of defence: samples (not between them) never above the ceiling
      const float c = (float)ceil;
      for (float& v : io.L) v = std::clamp(v, -c, c);
      for (float& v : io.R) v = std::clamp(v, -c, c);
    }
  }
  rep.after = measure(io);
  return rep;
}

std::string reportText(const std::string& title, const PostReport& r, const std::string& file) {
  char lim[64], b[1024];
  if (r.limitedDb < -0.05) std::snprintf(lim, sizeof lim, "%.1f dB at most", r.limitedDb);
  else std::snprintf(lim, sizeof lim, "did not touch it");
  std::snprintf(b, sizeof b,
                "%s\nFile: %s\nLoudness: %.1f LUFS (before %.1f)\nTrue peak: %.1f dBTP (before %.1f)\nSample peak: %.1f dBFS\n"
                "Gain: %+.1f dB\nLimiter: %s\n",
                title.c_str(), file.c_str(), r.after.integrated, r.before.integrated, r.after.truePeak, r.before.truePeak,
                r.after.samplePeak, r.gainDb, lim);
  return b;
}

}  // namespace fn::files

namespace fn::song {
std::string flacBytes(const std::vector<float>& L, const std::vector<float>& R, double sr, int bits) {
  files::Pcm p;
  p.L = L;
  p.R = R;
  p.sr = sr;
  files::WriteOpts o;
  o.bits = bits;
  o.flacBest = false;
  o.dither = bits != 16;  // 16-bit recordings come here rounded already (Song::addRecording)
  return files::encodeFlac(p, o);
}
}  // namespace fn::song
