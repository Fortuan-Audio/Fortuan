// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "files/stream_codec.h"

#include <opus.h>
#include <vorbis/codec.h>
#include <vorbis/vorbisenc.h>

#include <algorithm>
#include <cmath>

#include "../../dsp/al_hqsrc.h"

namespace fn::files {

const std::vector<StreamKind>& streamKinds() {
  static const std::vector<StreamKind> k = {
      {"spotify", "Spotify", "Ogg Vorbis, 320 kbit/s (best quality)", false, 320, 44100},
      {"spotifyLow", "Spotify, phone", "Ogg Vorbis, 96 kbit/s (normal on mobile data)", false, 96, 44100},
      {"youtube", "YouTube", "Opus, 128 kbit/s", true, 128, 48000},
  };
  return k;
}

namespace {

// through libvorbis and back, packet by packet (no container): the decoder gives the samples in step with what went in
bool vorbisRound(const Pcm& in, int kbps, Pcm& out, const std::function<bool(double)>& go) {
  const int ch = in.channels();
  vorbis_info vi;
  vorbis_info_init(&vi);
  if (vorbis_encode_init(&vi, ch, (long)std::lround(in.sr), -1, kbps * 1000L, -1) != 0) { vorbis_info_clear(&vi); return false; }
  vorbis_comment vc;
  vorbis_comment_init(&vc);
  vorbis_dsp_state enc, dec;
  vorbis_block eb, db;
  vorbis_analysis_init(&enc, &vi);
  vorbis_block_init(&enc, &eb);
  ogg_packet h[3];
  vorbis_analysis_headerout(&enc, &vc, &h[0], &h[1], &h[2]);
  vorbis_info di;
  vorbis_comment dc;
  vorbis_info_init(&di);
  vorbis_comment_init(&dc);
  bool ok = true;
  for (auto& p : h) ok = ok && vorbis_synthesis_headerin(&di, &dc, &p) == 0;
  ok = ok && vorbis_synthesis_init(&dec, &di) == 0;
  if (ok) vorbis_block_init(&dec, &db);
  const size_t n = in.frames();
  out.sr = in.sr;
  out.L.clear();
  out.R.clear();
  out.L.reserve(n + 8192);
  if (ch == 2) out.R.reserve(n + 8192);
  auto drain = [&] {
    ogg_packet op;
    while (vorbis_analysis_blockout(&enc, &eb) == 1) {
      vorbis_analysis(&eb, nullptr);
      vorbis_bitrate_addblock(&eb);
      while (vorbis_bitrate_flushpacket(&enc, &op)) {
        if (vorbis_synthesis(&db, &op) == 0) vorbis_synthesis_blockin(&dec, &db);
        float** pcm = nullptr;
        int got = 0;
        while ((got = vorbis_synthesis_pcmout(&dec, &pcm)) > 0) {
          out.L.insert(out.L.end(), pcm[0], pcm[0] + got);
          if (ch == 2) out.R.insert(out.R.end(), pcm[1], pcm[1] + got);
          vorbis_synthesis_read(&dec, got);
        }
      }
    }
  };
  for (size_t at = 0; ok && at < n; at += 4096) {
    const int m = (int)std::min<size_t>(4096, n - at);
    float** buf = vorbis_analysis_buffer(&enc, m);
    std::copy_n(in.L.data() + at, m, buf[0]);
    if (ch == 2) std::copy_n(in.R.data() + at, m, buf[1]);
    vorbis_analysis_wrote(&enc, m);
    drain();
    if (go && !go((double)at / (double)n)) ok = false;
  }
  if (ok) {
    vorbis_analysis_wrote(&enc, 0);
    drain();
    vorbis_block_clear(&db);
    vorbis_dsp_clear(&dec);
  }
  vorbis_block_clear(&eb);
  vorbis_dsp_clear(&enc);
  vorbis_comment_clear(&vc);
  vorbis_comment_clear(&dc);
  vorbis_info_clear(&vi);
  vorbis_info_clear(&di);
  out.L.resize(n);
  if (ch == 2) out.R.resize(n);
  return ok;
}

// through libopus and back, 20 ms at a time; the encoder's look-ahead is taken off the front
bool opusRound(const Pcm& in, int kbps, Pcm& out, const std::function<bool(double)>& go) {
  const int ch = in.channels();
  int err = 0;
  OpusEncoder* enc = opus_encoder_create(48000, ch, OPUS_APPLICATION_AUDIO, &err);
  if (!enc) return false;
  OpusDecoder* dec = opus_decoder_create(48000, ch, &err);
  if (!dec) { opus_encoder_destroy(enc); return false; }
  opus_encoder_ctl(enc, OPUS_SET_BITRATE(kbps * 1000));
  opus_int32 skip = 0;
  opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&skip));
  constexpr int kFrame = 960;
  const size_t n = in.frames();
  std::vector<float> src(kFrame * (size_t)ch), back(kFrame * (size_t)ch), all;
  all.reserve((n + 2 * kFrame) * (size_t)ch);
  std::vector<unsigned char> pkt(4000);
  bool ok = true;
  for (size_t at = 0; ok && at < n + (size_t)skip; at += kFrame) {
    for (int i = 0; i < kFrame; ++i) {
      const size_t s = at + (size_t)i;
      src[(size_t)(i * ch)] = s < n ? in.L[s] : 0;
      if (ch == 2) src[(size_t)(i * ch + 1)] = s < n ? in.R[s] : 0;
    }
    const int bytes = opus_encode_float(enc, src.data(), kFrame, pkt.data(), (opus_int32)pkt.size());
    const int got = bytes > 0 ? opus_decode_float(dec, pkt.data(), bytes, back.data(), kFrame, 0) : -1;
    if (got != kFrame) ok = false;
    else all.insert(all.end(), back.begin(), back.end());
    if (go && !go((double)at / (double)n)) ok = false;
  }
  opus_encoder_destroy(enc);
  opus_decoder_destroy(dec);
  if (!ok) return false;
  out.sr = 48000;
  out.L.assign(n, 0);
  out.R.assign(ch == 2 ? n : 0, 0);
  for (size_t i = 0; i < n; ++i) {
    const size_t s = (i + (size_t)skip) * (size_t)ch;
    if (s + (size_t)ch > all.size()) break;
    out.L[i] = all[s];
    if (ch == 2) out.R[i] = all[s + 1];
  }
  return true;
}

// which 10 ms stretches go over full scale, also between the samples (4x, a cubic through the four around)
std::vector<char> overs(const Pcm& p) {
  const size_t step = (size_t)(p.sr / 100), n = p.frames();
  std::vector<char> o(step ? n / step + 1 : 1, 0);
  for (const std::vector<float>* v : {&p.L, &p.R}) {
    const float* x = v->data();
    for (size_t i = 0; i < v->size(); ++i) {
      bool over = std::fabs(x[i]) > 1.f;
      if (!over && i >= 1 && i + 2 < v->size() && std::fabs(x[i]) > 0.7f) {
        const float a = x[i - 1], b = x[i], c = x[i + 1], d = x[i + 2];
        for (float t : {0.25f, 0.5f, 0.75f}) {
          const float y = b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
          over = over || std::fabs(y) > 1.f;
        }
      }
      if (over) o[i / step] = 1;
    }
  }
  return o;
}

}  // namespace

bool streamSound(const Pcm& in, const StreamKind& k, Streamed& out, std::string& err, const std::function<bool(double)>& go) {
  if (!in.frames()) { err = "the song is silent"; return false; }
  out = Streamed();
  out.yours = in;
  if (std::lround(in.sr) != k.rate) {
    al::dsp::HqConverter conv((int)std::lround(in.sr), k.rate, al::dsp::HqPreset::reference);
    const size_t m = conv.frames(in.frames());
    for (std::vector<float>* v : {&out.yours.L, &out.yours.R}) {
      if (v->empty()) continue;
      std::vector<float> to(m);
      if (!conv.convert(v->data(), v->size(), 1, to.data(), 1, [&](double) { return !go || go(0); })) { err = "stopped"; return false; }
      v->swap(to);
    }
    out.yours.sr = k.rate;
  }
  if (!(k.opus ? opusRound(out.yours, k.kbps, out.stream, go) : vorbisRound(out.yours, k.kbps, out.stream, go))) {
    err = "the stream's sound could not be made";
    return false;
  }
  out.lost = out.yours;
  for (size_t i = 0; i < out.lost.L.size(); ++i) out.lost.L[i] -= out.stream.L[i];
  for (size_t i = 0; i < out.lost.R.size(); ++i) out.lost.R[i] -= out.stream.R[i];
  out.before = measure(out.yours);
  out.after = measure(out.stream);
  const std::vector<char> a = overs(out.yours), b = overs(out.stream);
  for (size_t i = 0; i < b.size(); ++i) out.newPeaks += b[i] && !(i < a.size() && a[i]);
  out.turnedDown = std::min(0.0, -14 - out.after.integrated);
  return true;
}

}  // namespace fn::files
