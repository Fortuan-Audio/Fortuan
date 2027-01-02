// Fortuan Native (task NUI stage 16): audio files in and out. Reads WAV (16/24/32-bit int, 32/64-bit float), FLAC and MP3,
// writes WAV (16 / 24 bit, 32-bit float), FLAC (16 / 24 bit), MP3 (shine, 44.1 / 48 / 32 kHz) and stereo IAMF
// (24-bit / 48 kHz LPCM). Export post-processing includes loudness, peak normalise, true-peak limiting and TPDF dither.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "loops/loop_info.h"

namespace fn::files {

struct Pcm {
  std::vector<float> L, R;  // R empty = mono
  double sr = 48000;
  std::shared_ptr<const loops::LoopInfo> loop;  // what the file says about tempo, key and cuts; null = nothing
  size_t frames() const { return L.size(); }
  int channels() const { return R.empty() ? 1 : 2; }
};

// reading: WAV, FLAC, OGG (stb_vorbis), M4A and CAF (FAAD2, own Apple Lossless) or MP3 (dr_mp3), told apart by the file's first bytes
bool readAudio(const std::string& path, Pcm& out, std::string& err);
bool readAudioBytes(const std::string& bytes, Pcm& out, std::string& err);
struct WavInfo { double secs = 0, rate = 0; int channels = 0; };
bool wavInfo(const std::string& path, WavInfo& out);  // from the head of a WAV file, without reading its sound

enum class Format { Wav, Flac, Mp3, Iamf };
inline constexpr int kIamfRate = 48000;
inline constexpr int kIamfBits = 24;
// what an exported file says about the song in it: phones and players show it. Empty = not written
struct Tags {
  std::string title, artist, key;  // key as it is shown, "F# minor"
  int bpm = 0;
  std::string picture;             // a JPEG or PNG
  bool any() const { return !title.empty() || !artist.empty() || !key.empty() || bpm > 0 || !picture.empty(); }
};
struct WriteOpts {
  Format format = Format::Wav;
  int bits = 24;            // 16, 24, 32 (= float, WAV only; FLAC takes 24)
  int mp3Kbps = 320;
  bool dither = true;       // TPDF when the bits go down (16 / 24 bit)
  int shape = 0;            // noise shaping on top: 0 = none, 1 = gentle, 2 = strong (al_noiseshape.h; not for MP3)
  bool flacBest = true;     // FLAC: the smaller file, a little slower
  uint32_t seed = 0x2f6b3a1u;  // the dither's noise (a fixed seed: the same export twice = the same file)
  bool madeBy = false;      // writes kMadeBy into the file's standard tag (exports)
  Tags tags;                // the song's own, beside it (exports; not IAMF)
};
// the tag of an exported file: WAV = LIST INFO ISFT, FLAC = Vorbis comment ENCODER, MP3 = ID3v2 TSSE. It says which app
// wrote the file, not who made the sounds in it (docs/native-ui/ears.md). The song's Tags go into the same places:
// WAV = LIST INFO INAM IART and an "id3 " chunk (BPM, key, picture), FLAC = comments and a PICTURE block, MP3 = ID3v2.4.
// "F# minor" -> "F#m", as TKEY wants it; "" = not a key
inline constexpr const char* kMadeBy = "Fortuan 4:2:1";
std::string shortKey(const std::string& key);
// whether that many frames fit a WAV file: its two size fields hold 32 bits
bool wavFits(size_t frames, int channels, int bits);
// encodes to bytes; false + err (MP3 at a rate it cannot take, ...)
bool encodeAudio(const Pcm& in, const WriteOpts& o, std::string& bytes, std::string& err);
bool writeAudio(const std::string& path, const Pcm& in, const WriteOpts& o, std::string& err);
std::string formatExt(Format f);
// the noise shaping (WriteOpts::shape) for a Dither choice "tpdf" | "shaped" | "strong" | "off": 16 bit only, never MP3
int shapeFor(const std::string& dither, Format format, int bits);
// FLAC alone (the song file's audio parts use it too)
std::string encodeFlac(const Pcm& in, int bits);
std::string encodeFlac(const Pcm& in, const WriteOpts& o);

// ---- loudness and post-processing
struct Loudness {
  double integrated = -70;  // LUFS (ITU-R BS.1770-4, gated)
  double samplePeak = -120; // dBFS
  double truePeak = -120;   // dBTP (4x oversampled)
};
Loudness measure(const Pcm& in);

struct PostOpts {
  double lufsTarget = 0;    // 0 = off, else e.g. -14
  double normalizePeak = 1; // 1 = off, else the peak in dBFS (e.g. -1.0)
  bool limiter = true;      // true-peak safety limiter
  double allow = 0;         // dB: a file that a Limiter on the Master holds already may be this much over the ceiling and stays as it is
  double ceiling = -1.0;    // dBTP
};
struct PostReport {
  Loudness before, after;
  double gainDb = 0;        // gain applied before the limiter
  double limitedDb = 0;     // the limiter's deepest reduction (negative)
};
PostReport postProcess(Pcm& io, const PostOpts& o);

// a short text report (loudness, peaks, what was done), one item per line
std::string reportText(const std::string& title, const PostReport& r, const std::string& file);

// int / float WAV files the engine writes (header and data, any size)
bool parseWav(const std::string& bytes, Pcm& out, std::string& err);

}  // namespace fn::files
