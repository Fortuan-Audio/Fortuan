// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the rules that turn another app's devices into Fortuan's (see translate.h).
// Every rule names what it carries. Where the two devices work differently the rule says Close and the report shows it,
// so nobody thinks a sound is the same when it is not.
#include "imports/translate.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "devices/catalog.h"
#include "devices/song_link.h"
#include "edits.h"
#include "imports/plug_state.h"

namespace fn::imports {
namespace {
using fm::Value;

double dbOf(double gain) { return gain <= 1e-5 ? -100 : 20 * std::log10(gain); }
std::string hexOnly(const std::string& s) {
  std::string o;
  for (char c : s) if (std::isxdigit((unsigned char)c)) o.push_back((char)std::toupper((unsigned char)c));
  return o;
}

// a Fortuan device being filled in: its start values, then what the rule sets, each kept inside the dial's range
struct Dev {
  const dev::DeviceDef* def = nullptr;
  dev::DeviceState s;
  bool inst = false;
  Dev(const char* type, bool instrument) : inst(instrument) {
    def = dev::Catalog::get().find(type, instrument);
    if (!def) return;
    s = dev::DeviceState::begin(*def, instrument ? "inst" : "fx" + fm::edits::newId());
    if (instrument) s.read(*def, def->start, "preset");
  }
  explicit operator bool() const { return def != nullptr; }
  void num(const char* k, double v) {
    const dev::ParamDef* p = def->param(k);
    if (!std::isfinite(v)) return;
    s.v[k] = p ? std::clamp(v, std::min(p->lo, p->hi), std::max(p->lo, p->hi)) : v;
  }
  void pick(const char* k, const std::string& v) { s.s[k] = v; }
  void box(const char* k, bool on) { s.s[k] = on ? "1" : "0"; }
  // the choice whose number is nearest (choices that are no number stay out)
  void nearest(const char* k, double v) {
    const dev::ChoiceDef* c = def->choice(k);
    if (!c) return;
    double best = 1e300;
    std::string hit;
    for (auto& o : c->opts) {
      char* e = nullptr;
      const double x = std::strtod(o.first.c_str(), &e);
      if (e == o.first.c_str() || *e) continue;
      if (std::fabs(x - v) < best) { best = std::fabs(x - v); hit = o.first; }
    }
    if (!hit.empty()) s.s[k] = hit;
  }
  Made made(const FDevice& src) {
    Made m;
    m.src = &src;
    m.inst = inst;
    s.on = src.on;
    m.id = s.id;
    m.value = inst ? dev::instValue(Value(), s) : dev::fxValue(Value(), s);
    return m;
  }
};

Link link(const char* from, const char* key, std::function<double(double)> conv = [](double v) { return v; }) { return {from, key, std::move(conv)}; }

struct Ctx {
  std::vector<Made>& out;
  Report& rep;
  void say(Grade g, const FDevice& d) { ++(g == Grade::Same ? rep.same : g == Grade::Close ? rep.close : g == Grade::StandIn ? rep.standIn : rep.left)[d.name]; }
  void note(const std::string& s) { if (std::find(rep.notes.begin(), rep.notes.end(), s) == rep.notes.end()) rep.notes.push_back(s); }
};

using Rule = std::function<void(const FDevice&, Ctx&)>;

// ---------------------------------------------------------------- Ableton's effects
// EQ Eight -> Pro EQ. Carried: every band that is on (kind, frequency, gain, Q, slope of a cut), Output, Scale.
void eq8(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  e.s.bands.clear();
  const bool split = d.value("Mode") != 0;  // left / right or mid / side: the second half of each band is the other side
  for (int i = 0; i < 8; ++i) {
    for (const char* half : {"ParameterA", "ParameterB"}) {
      if (half[9] == 'B' && !split) continue;
      const std::string p = "Bands." + std::to_string(i) + "/" + half + "/";
      if (d.value(p + "IsOn") == 0 || !d.has(p + "Freq")) continue;
      dev::Band b;
      const int mode = (int)d.value(p + "Mode", 3);
      b.t = mode <= 1 ? "highpass" : mode == 2 ? "lowshelf" : mode == 3 ? "peaking" : mode == 4 ? "notch" : mode == 5 ? "highshelf" : "lowpass";
      b.sl = mode == 0 || mode == 7 ? 48 : 12;
      b.f = std::clamp(d.value(p + "Freq", 1000), 10.0, 22000.0);
      b.g = b.t == "peaking" || b.t == "lowshelf" || b.t == "highshelf" ? d.value(p + "Gain") : 0;
      b.q = std::clamp(d.value(p + "Q", 0.71), 0.1, 18.0);
      if (split) b.pl = d.value("Mode") == 2 ? (half[9] == 'A' ? "m" : "s") : "st";
      e.s.bands.push_back(b);
    }
  }
  e.num("out", d.value("GlobalGain"));
  e.num("gs", d.value("Scale", 1) * 100);
  Made m = e.made(d);
  m.links = {link("GlobalGain", "out"), link("Scale", "gs", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  if (split && d.value("Mode") == 1) c.note("EQ Eight left / right mode: both sides get all bands");
  c.say(Grade::Close, d);
}

// ReaEQ -> Pro EQ: the bands with their kind, place, gain and width (octaves there, Q here)
void reaEq(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  e.s.bands.clear();
  for (int i = 0, n = (int)d.value("Bands"); i < n; ++i) {
    const std::string p = "Bands." + std::to_string(i) + "/";
    if (d.value(p + "On") == 0) continue;
    const int type = (int)d.value(p + "Type", 8);
    if (type == 5 || type == 7) { c.note("ReaEQ all pass and band pass bands not carried"); continue; }
    dev::Band b;
    b.t = type == 0 ? "lowshelf" : type == 1 ? "highshelf" : type == 3 ? "lowpass" : type == 4 ? "highpass" : type == 6 ? "notch" : "peaking";
    b.sl = 12;
    b.f = std::clamp(d.value(p + "Freq", 1000), 10.0, 22000.0);
    b.g = b.t == "peaking" || b.t == "lowshelf" || b.t == "highshelf" ? dbOf(d.value(p + "Gain", 1)) : 0;
    const double oct = std::clamp(d.value(p + "Bw", 2), 0.01, 4.0);
    b.q = std::clamp(1 / (2 * std::sinh(std::log(2.0) / 2 * oct)), 0.1, 18.0);
    e.s.bands.push_back(b);
  }
  e.num("out", dbOf(d.value("Out", 1)));
  c.out.push_back(e.made(d));
  c.say(Grade::Close, d);
}

// Our compressor adds 0.6 of its reduction at full scale by itself (dev_comp.h). Others do not unless asked, so it is
// taken off again at the device's output
double compAdds(double thresholdDb, double ratio) { return 0.6 * std::max(0.0, -thresholdDb) * (1 - 1 / std::max(1.0, ratio)); }

// Compressor -> Compressor. Carried: threshold, ratio, attack, release, knee, make-up, dry / wet, look-ahead, peak or RMS.
void compressor(const FDevice& d, Ctx& c) {
  Dev e("comp", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("threshold", dbOf(d.value("Threshold", 1)));
  e.num("ratio", d.value("Ratio", 4));
  e.num("attack", d.value("Attack", 10));
  e.num("release", d.value("Release", 100));
  e.num("knee", d.value("Knee", 6));
  const double own = compAdds(dbOf(d.value("Threshold", 1)), d.value("Ratio", 4));
  e.num("makeup", 0);
  e.num("og", d.value("Gain") - own);
  e.num("mix", d.value("DryWet", 1) * 100);
  const int look = (int)d.value("LookAhead");
  e.num("look", look == 0 ? 0 : look == 1 ? 1 : 10);
  e.num("rms", d.value("Model") == 1 ? 100 : 0);
  Made m = e.made(d);
  m.links = {link("Threshold", "threshold", dbOf), link("Ratio", "ratio"), link("Attack", "attack"), link("Release", "release"), link("Knee", "knee"),
             link("Gain", "og", [own](double v) { return v - own; }), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  if (d.value("Model") == 2) c.note("Compressor in Expand mode plays as a compressor");
  if (d.value("GainCompensation") != 0) c.note("Compressor auto makeup not carried: check level");
  if (d.value("SideChain/OnOff") != 0) c.note("Sidechain inputs not connected yet");
  c.say(Grade::Close, d);
}

// Glue Compressor -> Glue Compressor. Carried: threshold, make-up, range, ratio, attack, release, dry / wet, soft clip.
void glue(const FDevice& d, Ctx& c) {
  Dev e("glue", false);
  if (!e) return c.say(Grade::Left, d);
  static const double att[] = {0.01, 0.1, 0.3, 1, 3, 10, 30}, rel[] = {0.1, 0.2, 0.4, 0.6, 0.8, 1.2};
  static const char* ratio[] = {"2", "4", "10"};
  e.num("thr", d.value("Threshold", -10));
  e.num("makeup", d.value("Makeup"));
  e.num("range", d.value("Range", 24));
  e.pick("ratio", ratio[std::clamp((int)d.value("Ratio", 1), 0, 2)]);
  e.nearest("att", att[std::clamp((int)d.value("Attack", 3), 0, 6)]);
  const int r = std::clamp((int)d.value("Release", 3), 0, 6);
  if (r == 6) e.pick("rel", "auto"); else e.nearest("rel", rel[r]);
  e.num("mix", d.value("DryWet", 1) * 100);
  e.box("clip", d.value("PeakClipIn") != 0);
  Made m = e.made(d);
  m.links = {link("Threshold", "thr"), link("Makeup", "makeup"), link("Range", "range"), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Limiter -> Limiter. Carried: gain, ceiling, release, look-ahead.
void limiter(const FDevice& d, Ctx& c) {
  Dev e("limit", false);
  if (!e) return c.say(Grade::Left, d);
  const double gain = d.value("Gain");
  e.num("gain", std::max(0.0, gain));
  if (gain < 0) e.num("og", gain);
  e.num("ceil", d.value("Ceiling", -0.3));
  e.num("rel", d.value("Release", 100));
  static const double look[] = {1.5, 3, 6};
  e.num("look", look[std::clamp((int)d.value("Lookahead"), 0, 2)]);
  Made m = e.made(d);
  m.links = {link("Gain", "gain"), link("Ceiling", "ceil"), link("Release", "rel")};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Utility -> Utility. Carried: gain, balance, width, mono, phase of each side, bass mono, mute.
void utility(const FDevice& d, Ctx& c) {
  Dev e("util", false);
  if (!e) return c.say(Grade::Left, d);
  const bool legacy = d.str("LegacyMode") == "true" || !d.has("Gain");
  double db = legacy ? d.value("LegacyGain") : dbOf(d.value("Gain", 1));
  if (d.value("Mute") != 0) db = -60;
  e.num("gain", db);
  e.num("pan", d.value("Balance"));
  e.num("width", d.value("StereoWidth", 1) * 100);
  e.box("mono", d.value("Mono") != 0);
  e.box("phl", d.value("PhaseInvertL") != 0);
  e.box("phr", d.value("PhaseInvertR") != 0);
  if (d.value("BassMono") != 0) e.nearest("bmf", d.value("BassMonoFrequency", 120)); else e.pick("bmf", "0");
  Made m = e.made(d);
  m.links = {link(legacy ? "LegacyGain" : "Gain", "gain", legacy ? std::function<double(double)>([](double v) { return v; }) : std::function<double(double)>(dbOf)),
             link("Balance", "pan"), link("StereoWidth", "width", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  const bool plain = d.value("ChannelMode", 1) == 1 && d.str("MidSideBalanceOn") != "true";
  if (!plain) c.note("Utility channel modes not carried");
  c.say(plain ? Grade::Same : Grade::Close, d);
}

// Gate -> Gate. Carried: threshold, attack, hold, release, return (hysteresis), floor, look-ahead.
void gate(const FDevice& d, Ctx& c) {
  Dev e("gate", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("thr", dbOf(d.value("Threshold", 0.01)));
  e.num("att", d.value("Attack", 1));
  e.num("hold", d.value("Hold", 10));
  e.num("rel", d.value("Release", 100));
  e.num("hyst", d.value("Return", 3));
  e.num("floor", d.value("Gain", -40));
  e.num("look", d.value("LookAhead") != 0 ? 1.5 : 0);
  e.pick("mode", "gate");
  Made m = e.made(d);
  m.links = {link("Threshold", "thr", dbOf), link("Attack", "att"), link("Hold", "hold"), link("Release", "rel"), link("Return", "hyst"), link("Gain", "floor")};
  c.out.push_back(std::move(m));
  if (d.value("FlipMode") != 0) c.note("Gate Flip not carried");
  if (d.value("SideChain/OnOff") != 0) c.note("Sidechain inputs not connected yet");
  c.say(Grade::Close, d);
}

// Reverb -> Hall. Carried: decay, pre-delay, size, input low cut, high damping, width, dry / wet, freeze.
void reverb(const FDevice& d, Ctx& c) {
  Dev e("hall", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("decay", d.value("DecayTime", 1200) / 1000);
  e.num("pdl", d.value("PreDelay", 2.5));
  const double room = std::clamp(d.value("RoomSize", 100), 0.222, 500.0);
  e.num("size", 0.5 * std::pow(4.0, std::log(room / 0.222) / std::log(500 / 0.222)));
  const double f = d.value("BandFreq", 830), w = d.value("BandWidth", 5.85);
  e.num("lowcut", d.value("BandLowOn") != 0 ? f / std::pow(2.0, w / 2) : 20);
  e.num("damp", d.value("ShelfHighOn") != 0 ? d.value("ShelfHiFreq", 4500) : 20000);
  e.num("diff", d.value("AllPassGain", 0.6) / 0.96 * 100);
  e.num("mod", d.value("ChorusOn") != 0 ? 35 : 0);
  e.num("width", d.value("StereoSeparation", 100) / 120 * 100);
  e.num("mix", d.value("MixDirect", 0.55) * 100);
  e.box("freeze", d.value("FreezeOn") != 0);
  Made m = e.made(d);
  m.links = {link("DecayTime", "decay", [](double v) { return v / 1000; }), link("PreDelay", "pdl"), link("MixDirect", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Delay -> Echo delay. Carried: time (free or synced, the left side's), feedback, the filter as low and high cut, ping-pong, dry / wet.
void delay(const FDevice& d, Ctx& c) {
  Dev e("delay", false);
  if (!e) return c.say(Grade::Left, d);
  static const int sixteenths[] = {1, 2, 3, 4, 5, 6, 8, 16};
  const bool sync = d.value("DelayLine_SyncL", 1) != 0;
  const int n = sixteenths[std::clamp((int)d.value("DelayLine_SyncedSixteenthL", 2), 0, 7)];
  const char* name = n == 1 ? "1/16" : n == 2 ? "1/8" : n == 3 ? "1/8 dotted" : n == 4 ? "1/4" : n == 6 ? "1/4 dotted" : n == 8 ? "1/2" : nullptr;
  bool tempoNote = false;
  if (sync && name) e.pick("sync", name);
  else {
    e.pick("sync", "free");
    e.num("time", sync ? n * 0.125 : d.value("DelayLine_TimeL", 0.25));  // 5 or 16 sixteenths: as seconds at 120, said below
    tempoNote = sync;
  }
  e.num("feedback", d.value("Feedback", 0.4) * 100);
  e.num("mix", d.value("DryWet", 0.5) * 100);
  e.box("ping", d.value("DelayLine_PingPong") != 0);
  if (d.value("Filter_On") != 0) {
    const double f = d.value("Filter_Frequency", 1000), w = d.value("Filter_Bandwidth", 9);
    e.num("lowcut", f / std::pow(2.0, w / 2));
    e.num("highcut", f * std::pow(2.0, w / 2));
  } else { e.num("lowcut", 20); e.num("highcut", 20000); }
  Made m = e.made(d);
  m.links = {link("Feedback", "feedback", [](double v) { return v * 100; }), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  if (tempoNote) c.note("Delay at 5 or 16 sixteenths plays a fixed time");
  const bool same = d.value("DelayLine_Link", 1) != 0 || (d.value("DelayLine_SyncedSixteenthL") == d.value("DelayLine_SyncedSixteenthR") && sync);
  if (!same) c.note("Delay plays its left time on both sides");
  c.say(Grade::Close, d);
}

void tuner(const FDevice& d, Ctx& c) {
  Dev e("tuner", false);
  if (!e) return c.say(Grade::Left, d);
  c.out.push_back(e.made(d));
  c.say(Grade::Same, d);
}
void spectrum(const FDevice& d, Ctx& c) {
  Dev e("spec", false);
  if (!e) return c.say(Grade::Left, d);
  c.out.push_back(e.made(d));
  c.say(Grade::Same, d);
}

// The next nine were measured against recordings made in Live 13 (2 Jan 2027, docs/imports/README.md).

// Saturator -> Clipper (Analog Clip, Digital Clip) or Drive (its curved types). Carried: drive, output, dry / wet.
void saturator(const FDevice& d, Ctx& c) {
  const int type = (int)d.value("Type");
  const double pre = d.value("PreDrive"), post = d.value("PostDrive");
  const bool clipper = (type == 0 || type == 5) && pre >= 0;
  Dev e(clipper ? "clip" : "drive", false);
  if (!e) return c.say(Grade::Left, d);
  Made m;
  if (clipper) {
    e.num("gain", pre);
    e.num("ceil", 0);
    e.num("knee", type == 0 ? 100 : 0);
    e.num("out", post);
    e.num("mix", d.value("DryWet", 1) * 100);
    m = e.made(d);
    m.links = {link("PreDrive", "gain"), link("PostDrive", "out"), link("DryWet", "mix", [](double v) { return v * 100; })};
  } else {
    e.pick("mode", type == 4 ? "sine" : type == 3 || type == 5 ? "clip" : "soft");
    e.num("drive", std::max(0.0, pre) / 36 * 100);
    e.num("out", post);
    e.num("mix", d.value("DryWet", 1) * 100);
    m = e.made(d);
    m.links = {link("PostDrive", "out"), link("DryWet", "mix", [](double v) { return v * 100; })};
  }
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Redux -> Bitcrusher. Carried: bits, sample rate, jitter, dry / wet.
void redux(const FDevice& d, Ctx& c) {
  Dev e("crush", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("bits", d.value("BitDepth", 16));
  e.num("rate", 44100 / std::max(20.0, d.value("SampleRate", 40000)));
  e.num("jit", d.value("Jitter") * 100);
  e.num("mix", d.value("DryWet", 1) * 100);
  Made m = e.made(d);
  m.links = {link("BitDepth", "bits"), link("SampleRate", "rate", [](double v) { return 44100 / std::max(20.0, v); }), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Auto Filter -> Auto Filter. Carried: kind, slope, frequency, resonance, LFO amount / rate / shape, envelope amount, dry / wet.
void autoFilter(const FDevice& d, Ctx& c) {
  Dev e("afilt", false);
  if (!e) return c.say(Grade::Left, d);
  const int type = (int)d.value("Filter_Type");
  const bool steep = d.value("Filter_Slope", 1) != 0;
  e.pick("type", type == 0 ? (steep ? "lp24" : "lp12") : type == 1 ? (steep ? "hp24" : "hp12") : type == 2 ? "bp" : type == 3 ? "notch" : "peak");
  e.num("freq", d.value("Filter_Frequency", 1000) * 1.1);
  const auto q = [](double r) { return 1.4 * std::pow(30.0, std::clamp(r, 0.0, 1.25)); };
  e.num("res", q(d.value("Filter_Resonance")));
  e.num("drive", d.value("Filter_Drive") / 24 * 100);
  e.num("lamt", d.value("Lfo_Amount") * 175);
  e.num("lrate", d.value("Lfo_Frequency", 1));
  const int wave = (int)d.value("Lfo_Waveform");
  e.pick("lshape", wave == 1 ? "triangle" : wave == 2 ? "sawtooth" : wave == 3 ? "square" : "sine");
  e.num("env", d.value("Envelope_Amount") * 100);
  e.num("erel", d.value("Envelope_Release", 0.2) * 1000);
  e.num("mix", d.value("DryWet", 1) * 100);
  Made m = e.made(d);
  m.links = {link("Filter_Frequency", "freq", [](double v) { return v * 1.1; }), link("Filter_Resonance", "res", q), link("Lfo_Amount", "lamt", [](double v) { return v * 175; }),
             link("Lfo_Frequency", "lrate"), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  if (d.value("Lfo_Amount") != 0 && d.value("Lfo_TimeMode") != 0) c.note("Auto Filter's synced LFO runs at a rate in Hz");
  c.say(Grade::Close, d);
}

// EQ Three -> Pro EQ: a low and a high shelf at its two splits, a bell between; a band that is off is cut away.
void eq3(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  e.s.bands.clear();
  const double lo = d.value("FreqLo", 250), hi = d.value("FreqHi", 2500), gl = dbOf(d.value("GainLo", 1)), gm = dbOf(d.value("GainMid", 1)), gh = dbOf(d.value("GainHi", 1));
  const bool lowOn = d.value("LowOn", 1) != 0, midOn = d.value("MidOn", 1) != 0, highOn = d.value("HighOn", 1) != 0;
  const auto band = [&](const char* t, double f, double g, double q, int sl) {
    dev::Band b;
    b.t = t, b.f = std::clamp(f, 10.0, 22000.0), b.g = std::max(-36.0, g), b.q = q, b.sl = sl;
    e.s.bands.push_back(b);
  };
  const int sl = d.value("Slope", 1) != 0 ? 48 : 24;
  const double base = midOn ? gm : -36;  // the middle's level is the level of everything, the shelves go from there
  if (!lowOn) band("highpass", lo, 0, 0.71, sl);
  else if (std::fabs(gl - base) > 0.05) band("lowshelf", lo, gl - base, 0.71, 12);
  if (!highOn) band("lowpass", hi, 0, 0.71, sl);
  else if (std::fabs(gh - base) > 0.05) band("highshelf", hi, gh - base, 0.71, 12);
  if (std::fabs(base) > 0.05) e.num("out", base);
  c.out.push_back(e.made(d));
  c.say(Grade::Close, d);
}

// Chorus-Ensemble -> Chorus. Carried: mode, rate, amount, feedback, width, high pass, dry / wet.
void chorus(const FDevice& d, Ctx& c) {
  Dev e("chorus", false);
  if (!e) return c.say(Grade::Left, d);
  const int mode = (int)d.value("Mode");
  const double fb = d.value("Feedback") * (d.value("InvertFeedback") != 0 ? -100 : 100);
  e.pick("mode", mode == 1 ? "ensemble" : "chorus");
  e.num("rate", d.value("Rate", 0.9));
  e.num("depth", d.value("Amount", 0.5) * 100);
  e.num("delay", 12);
  e.num("fb", fb);
  e.num("width", d.value("Width", 1) * 80);
  if (d.value("HighpassEnabled") != 0) e.num("lowcut", d.value("HighpassFrequency", 50));
  e.num("warm", d.value("Warmth") * 100);
  e.num("mix", mode == 2 ? 100 : d.value("DryWet", 0.5) * 70);
  Made m = e.made(d);
  m.links = {link("Rate", "rate"), link("Amount", "depth", [](double v) { return v * 100; }), link("DryWet", "mix", [](double v) { return v * 70; })};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Phaser-Flanger -> Phaser, or Chorus in its flanger mode. Carried: rate, amount, feedback, dry / wet.
void phaserFlanger(const FDevice& d, Ctx& c) {
  const int mode = (int)d.value("Mode");
  Dev e(mode == 0 ? "phaser" : "chorus", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("rate", d.value("Modulation_Frequency", 0.15));
  e.num("depth", d.value("Modulation_Amount", 1) * 100);
  e.num("fb", d.value("Feedback") * 100);
  Made m;
  if (mode == 0) {
    e.num("fb", d.value("Feedback") * 150);
    e.num("mix", d.value("DryWet", 1) * 30);
    m = e.made(d);
    m.links = {link("Modulation_Frequency", "rate"), link("Feedback", "fb", [](double v) { return v * 150; }), link("DryWet", "mix", [](double v) { return v * 30; })};
  } else {
    e.pick("mode", mode == 1 ? "flanger" : "chorus");
    e.num("delay", d.value(mode == 1 ? "FlangerDelayTime" : "DoublerDelayTime", 0.0025) * 1000);
    e.num("mix", d.value("DryWet", 1) * 50);
    m = e.made(d);
    m.links = {link("Modulation_Frequency", "rate"), link("DryWet", "mix", [](double v) { return v * 50; })};
  }
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Echo -> Echo delay. Carried: time (free or synced, the left side's), feedback, the two filters, ping-pong, dry / wet.
void echo(const FDevice& d, Ctx& c) {
  Dev e("delay", false);
  if (!e) return c.say(Grade::Left, d);
  bool fixedTime = false;
  if (d.value("Delay_SyncL", 1) != 0) {
    const int mode = (int)d.value("Delay_SyncModeL");
    const double note = 4 * std::pow(2.0, d.value("Delay_SyncedDivisionL", -3));
    const double beats = mode == 1 ? note * 2 / 3 : mode == 2 ? note * 1.5 : mode == 3 ? d.value("Delay_SyncedSixteenthL", 3) / 4 : note;
    const char* name = nullptr;
    static const std::pair<const char*, double> names[] = {{"1/16", 0.25}, {"1/8 triplet", 1.0 / 3}, {"1/8", 0.5}, {"1/8 dotted", 0.75},
                                                         {"1/4 triplet", 2.0 / 3}, {"1/4", 1}, {"1/4 dotted", 1.5}, {"1/2", 2}};
    for (auto& n : names) if (std::fabs(n.second - beats) < 0.01) name = n.first;
    if (name) e.pick("sync", name);
    else e.pick("sync", "free"), e.num("time", beats * 0.5), fixedTime = true;
  } else {
    e.pick("sync", "free");
    e.num("time", d.value("Delay_TimeL", 0.25));
  }
  e.num("feedback", d.value("Feedback", 0.5) * 100);
  const bool filt = d.value("Filter_On", 1) != 0;
  e.num("lowcut", filt ? d.value("Filter_HighPassFrequency", 50) : 20);
  e.num("highcut", filt ? d.value("Filter_LowPassFrequency", 5000) : 20000);
  e.box("ping", d.value("ChannelMode") == 1);
  e.num("mix", d.value("DryWet", 0.5) * 90);
  e.s.v["dry"] = (1 - d.value("DryWet", 0.5)) * 100;  // Echo turns the dry sound down as the repeats come up
  Made m = e.made(d);
  m.links = {link("Feedback", "feedback", [](double v) { return v * 100; }), link("DryWet", "mix", [](double v) { return v * 90; }),
             link("DryWet", "dry", [](double v) { return (1 - v) * 100; })};
  c.out.push_back(std::move(m));
  if (fixedTime) c.note("Echo's unusual note value plays a fixed time");
  if (d.value("Reverb_Level") != 0 || d.value("Modulation_AmountDelay") != 0 || d.value("Modulation_AmountFilter") != 0) c.note("Echo's reverb and modulation not carried");
  c.say(Grade::Close, d);
}

// Drum Buss -> Strip for drums. Carried: drive and its kind, crunch, damp, transients, boom and its pitch and decay, output, dry / wet.
void drumBuss(const FDevice& d, Ctx& c) {
  Dev e("dbus", false);
  if (!e) return c.say(Grade::Left, d);
  static const char* shape[] = {"soft", "medium", "hard"};
  e.pick("job", "drums");
  e.num("drive", d.value("DriveAmount", 0.2) * 100);
  e.pick("shape", shape[std::clamp((int)d.value("DriveType"), 0, 2)]);
  e.num("crunch", d.value("CrunchAmount") * 100);
  e.num("damp", d.value("DampingFrequency", 20000));
  e.num("trans", d.value("TransientShaping") * 100);
  e.num("boom", d.value("BoomAmount") * 100);
  e.num("freq", d.value("BoomFrequency", 50));
  e.num("decay", d.value("BoomDecay", 1) * 40);
  e.box("comp", d.value("EnableCompression") != 0);
  e.num("out", dbOf(d.value("OutputGain", 1)) + 23 * d.value("DriveAmount", 0.2));  // Drum Buss gets louder as it is driven
  e.num("mix", d.value("DryWet", 1) * 100);
  Made m = e.made(d);
  m.links = {link("DriveAmount", "drive", [](double v) { return v * 100; }), link("CrunchAmount", "crunch", [](double v) { return v * 100; }),
             link("BoomAmount", "boom", [](double v) { return v * 100; }), link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Multiband Dynamics that lifts the quiet and holds the loud (the OTT preset) -> OTT, any other -> Multiband Dynamics.
void multiband(const FDevice& d, Ctx& c) {
  const bool ott = d.value("BelowRatioMid") > 0.5 && d.value("AboveRatioMid") < -0.5;
  Dev e(ott ? "ott" : "mband", false);
  if (!e) return c.say(Grade::Left, d);
  Made m;
  if (ott) {
    e.num("depth", d.value("GlobalAmount", 1) * 100);
    e.num("time", d.value("GlobalTime", 1) * 120);
    e.num("lo", d.value("GainLow", 10.3) - 10.3);
    e.num("mid", d.value("GainMid", 5.7) - 5.7);
    e.num("hi", d.value("GainHigh", 10.3) - 10.3);
    e.num("up", 20);
    e.num("down", 50);
    e.num("out", d.value("OutputGain") - 9 * d.value("GlobalAmount", 1));
    m = e.made(d);
    m.links = {link("GlobalAmount", "depth", [](double v) { return v * 100; })};
  } else {
    e.num("x1", d.value("SplitLowMid", 120));
    e.num("x2", d.value("SplitMidHigh", 2500));
    const char* band[] = {"Low", "Mid", "High"};
    for (int i = 0; i < 3; ++i) {
      const std::string n = std::to_string(i + 1), b = band[i];
      e.num(("t" + n).c_str(), d.value("AboveThreshold" + b));
      e.num(("r" + n).c_str(), 1 / std::max(0.01, 1 + d.value("AboveRatio" + b)));
      e.num(("a" + n).c_str(), d.value("Attack" + b, 10));
      e.num(("l" + n).c_str(), d.value("Release" + b, 100));
      e.num(("g" + n).c_str(), d.value("Gain" + b) + d.value("InputGain" + b));
    }
    e.num("out", d.value("OutputGain"));
    m = e.made(d);
    m.links = {link("OutputGain", "out")};
    if (d.value("BelowRatioLow") != 0 || d.value("BelowRatioMid") != 0 || d.value("BelowRatioHigh") != 0) c.note("Multiband Dynamics: lifting or gating below the threshold not carried");
  }
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// The Auto Filter of Live 11 and before: its frequency counts in semitones (69 = 440 Hz).
void autoFilterOld(const FDevice& d, Ctx& c) {
  Dev e("afilt", false);
  if (!e) return c.say(Grade::Left, d);
  const auto hz = [](double n) { return 440 * std::pow(2.0, (n - 69) / 12); };
  const int type = (int)d.value("FilterType"), circuit = (int)d.value("CircuitLpHp");
  const bool steep = d.value("Slope", 1) != 0;
  std::string t = type == 0 ? (steep ? "lp24" : "lp12") : type == 1 ? (steep ? "hp24" : "hp12") : type == 2 ? "bp" : type == 3 ? "notch" : "peak";
  if (type == 0 && circuit == 2) t = "ms20";    // MS2
  if (type == 0 && circuit == 4) t = "ladder";  // PRD
  e.pick("type", t);
  const auto q = [](double r) { return 1.4 * std::pow(30.0, std::clamp(r, 0.0, 1.25)); };
  e.num("freq", hz(d.value("Cutoff", 135)));
  e.num("res", q(d.value("Resonance")));
  e.num("drive", d.value("Drive") / 24 * 100);
  e.num("lamt", d.value("LfoAmount") / 30 * 100);
  e.num("lrate", d.value("Lfo/Frequency", 1));
  e.num("env", d.value("ModHub") / 127 * 100);
  e.num("erel", d.value("Release", 200));
  Made m = e.made(d);
  m.links = {link("Cutoff", "freq", hz), link("Resonance", "res", q)};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Overdrive and Roar -> Drive, as hard as theirs (Live's band before the drive is not carried)
void overdrive(const FDevice& d, Ctx& c) {
  Dev e("drive", false);
  if (!e) return c.say(Grade::Left, d);
  e.pick("mode", "soft");
  e.num("drive", d.value("Drive", 50));
  e.num("mix", d.value("DryWet", 100));
  Made m = e.made(d);
  m.links = {link("Drive", "drive"), link("DryWet", "mix")};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}
void roar(const FDevice& d, Ctx& c) {
  Dev e("drive", false);
  if (!e) return c.say(Grade::Left, d);
  e.pick("mode", "soft");
  e.num("drive", d.value("Stage1_Shaper_Amount", 0.2) * 50);  // our drive bites far harder: set against Live's export
  e.num("mix", d.value("Output_DryWet", 1) * 100);
  c.out.push_back(e.made(d));
  c.say(Grade::StandIn, d);
}

// Hybrid Reverb -> Hall. Its recorded rooms are not carried: a hall of about the same length, as wet as theirs
void hybrid(const FDevice& d, Ctx& c) {
  Dev e("hall", false);
  if (!e) return c.say(Grade::Left, d);
  e.num("decay", std::max(d.value("Algorithm_Decay", 1.5), d.value("Convolution_IrDecayTime", 0)));
  e.num("pdl", d.value("PreDelay_Time", 0.01) * 1000);
  e.num("mix", d.value("DryWet", 0.5) * 100);
  Made m = e.made(d);
  m.links = {link("DryWet", "mix", [](double v) { return v * 100; })};
  c.out.push_back(std::move(m));
  c.say(Grade::StandIn, d);
}

// Channel EQ -> Pro EQ: its two shelves, its bell and its low cut
void channelEq(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  e.s.bands.clear();
  const auto band = [&](const char* t, double f, double g, int sl) {
    dev::Band b;
    b.t = t, b.f = std::clamp(f, 10.0, 22000.0), b.g = std::clamp(g, -36.0, 36.0), b.q = 0.71, b.sl = sl;
    e.s.bands.push_back(b);
  };
  if (d.value("HighpassOn") != 0) band("highpass", 80, 0, 12);
  if (const double g = dbOf(d.value("LowShelfGain", 1)); std::fabs(g) > 0.05) band("lowshelf", 100, g, 12);
  if (const double g = dbOf(d.value("MidGain", 1)); std::fabs(g) > 0.05) band("peaking", d.value("MidFrequency", 1500), g, 12);
  if (const double g = dbOf(d.value("HighShelfGain", 1)); std::fabs(g) > 0.05) band("highshelf", 5000, g, 12);
  e.num("out", dbOf(d.value("Gain", 1)));
  c.out.push_back(e.made(d));
  c.say(Grade::Close, d);
}

// ---------------------------------------------------------------- Ableton's instruments
std::string mark() { return "snd" + fm::edits::newId() + fm::edits::newId(); }  // one word of letters and digits (trackpresets::reId swaps whole words)

// Simpler / Sampler -> Sampler. Carried: the sound (several: as zones with their keys and velocities), start and end,
// reverse, transpose, level, attack / decay / sustain / release, one-shot or classic, loop.
void simpler(const FDevice& d, Ctx& c) {
  Dev e("sampler", true);
  std::vector<const FSample*> have;
  for (auto& s : d.samples) if (!s.file.empty()) have.push_back(&s);
  if (!e || have.empty()) {
    for (auto& s : d.samples) if (s.file.empty()) c.rep.missing.push_back(s.fileName);
    Dev k("keys", true);
    if (!k) return c.say(Grade::Left, d);
    c.out.push_back(k.made(d));
    c.note("Simpler or Sampler without its sound plays Soft keys");
    return c.say(Grade::StandIn, d);
  }
  Made m;
  const FSample& s0 = *have.front();
  const bool oneShot = d.value("Globals/PlaybackMode") == 1;
  e.pick("mode", oneShot ? "oneshot" : "classic");
  e.pick("ipre", "yplain");
  if (s0.frames > 1 && s0.end > s0.start) {
    e.num("start", s0.start / s0.frames);
    e.num("end", std::min(1.0, (s0.end + 1) / s0.frames));
  }
  e.box("rev", d.value("Player/Reverse") != 0);
  e.box("loop", s0.loop && !oneShot);
  e.num("tune", d.value("Pitch/TransposeKey") + d.value("Pitch/TransposeFine") / 100 + (60 - s0.root) + s0.tune);
  // Simpler's own level stands at -12 dB, the Sampler's at 0.6: the two starts are taken as the same loudness
  e.num("gain", 0.6 * std::pow(10.0, (d.value("VolumeAndPan/Volume", -12) + 12) / 20) * s0.gain);
  const char* env = "VolumeAndPan/Envelope/";
  e.num("a", d.value(std::string(env) + "AttackTime", 0.1) / 1000);
  e.num("d", d.value(std::string(env) + "DecayTime", 600) / 1000);
  e.num("s", d.value(std::string(env) + "SustainLevel", 1));
  e.num("r", d.value(std::string(env) + "ReleaseTime", 50) / 1000);
  bool filter = false;
  for (auto& [k, v] : d.num)
    if (k.rfind("Filter/", 0) == 0 && k.size() > 5 && k.compare(k.size() - 5, 5, "/Freq") == 0 && d.value("Filter/IsOn") != 0) { e.num("cut", v); filter = true; }
  if (!filter) e.pick("ftype", "off");
  m = e.made(d);
  const std::string mk = mark();
  m.sounds.push_back({mk, s0.file, s0.fileName});
  m.value = fm::objWith(m.value, fm::key("buf"), Value::str(mk));
  m.value = fm::objWith(m.value, fm::key("sname"), Value::str(s0.fileName));
  if (have.size() > 1) {  // several sounds over the keys
    std::vector<Value> zones;
    for (const FSample* s : have) {
      const std::string z = mark();
      m.sounds.push_back({z, s->file, s->fileName});
      fm::ObjBuilder o;
      o.set(fm::key("f"), Value::str(z));
      o.set(fm::key("lo"), Value::num(std::clamp(s->keyLo, 0, 127)));
      o.set(fm::key("hi"), Value::num(std::clamp(std::max(s->keyLo, s->keyHi), 0, 127)));
      o.set(fm::key("root"), Value::num(std::clamp(s->root, 0, 127)));
      o.set(fm::key("vlo"), Value::num(std::clamp(s->velLo, 0, 127)));
      o.set(fm::key("vhi"), Value::num(std::clamp(s->velHi, 0, 127)));
      o.set(fm::key("name"), Value::str(s->fileName));
      zones.push_back(o.build());
    }
    m.value = fm::objWith(m.value, fm::key("npz"), fm::makeArr(std::move(zones)));
  }
  for (auto& s : d.samples) if (s.file.empty()) c.rep.missing.push_back(s.fileName);
  m.links = {link("VolumeAndPan/Volume", "gain", [g = s0.gain](double v) { return 0.6 * std::pow(10.0, (v + 12) / 20) * g; }),
             link("Pitch/TransposeKey", "tune")};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// Live's own synths -> the nearest of Fortuan's, with their wave, filter, envelope and octave. Not the same sound,
// and the report says so; far nearer than one keyboard sound for all of them.
void synthMade(Dev& e, const FDevice& d, Ctx& c, double semitones, double level) {
  e.num("gain", level);  // set against Live's exports: ours at the start position is far louder than theirs
  Made m = e.made(d);
  m.shift = std::clamp((int)std::lround(semitones), -48, 48);
  c.out.push_back(std::move(m));
  c.note("Live's own synths play the nearest sound here: check by ear");
  c.say(Grade::StandIn, d);
}
void envelope(Dev& e, double a, double dec, double s, double r, const char* ka = "a", const char* kd = "d", const char* ks = "s", const char* kr = "r") {
  e.num(ka, a);
  e.num(kd, dec);
  e.num(ks, s);
  e.num(kr, r);
}

void drift(const FDevice& d, Ctx& c) {
  Dev e("wtab", true);
  if (!e) return c.say(Grade::Left, d);
  static const double wave[] = {0, 0.143, 0.22, 0.36, 0.286, 0.43, 0.57};  // sine, triangle, shark, saturated, saw, pulse, rectangle
  e.pick("wt", "basic");
  e.num("pos", wave[std::clamp((int)d.value("Oscillator1_Type"), 0, 6)]);
  envelope(e, d.value("Envelope1_Attack", 0.002), d.value("Envelope1_Decay", 0.6), d.value("Envelope1_Sustain", 0.7), d.value("Envelope1_Release", 0.2));
  e.num("cut", d.value("Filter_Frequency", 6000));
  e.num("res", std::max(1.0, d.value("Filter_Resonance") * 12));
  if (d.value("Envelope2_Sustain") < 0.5) e.num("fenv", std::max(0.0, d.value("Filter_ModAmount1")) * 100);
  const double o1 = d.value("Oscillator1_Transpose"), o2 = d.value("Oscillator2_Transpose");
  if (d.value("Mixer_OscillatorOn2", 1) != 0 && o2 < o1) e.num("sub", d.value("Mixer_OscillatorGain2", 0.5) * 60);
  if (d.value("Mixer_NoiseOn") != 0) e.num("noise", d.value("Mixer_NoiseLevel") * 40);
  const int voices = (int)d.value("Global_VoiceMode");
  if (voices >= 2) e.num("uni", voices == 3 ? 4 : 2), e.num("det", 10);
  synthMade(e, d, c, d.value("Global_Transpose") + 12 * o1, 0.5 * d.value("Global_Volume", 0.5));
}

void wavetable(const FDevice& d, Ctx& c) {
  Dev e("wtab", true);
  if (!e) return c.say(Grade::Left, d);
  std::string sprite = d.str("SpriteName1");
  std::transform(sprite.begin(), sprite.end(), sprite.begin(), [](unsigned char x) { return (char)std::tolower(x); });
  const auto has = [&](const char* w) { return sprite.find(w) != std::string::npos; };
  const char* wt = has("vocal") || has("formant") ? "vowel" : has("pwm") || has("pulse") ? "pwm" : has("bell") ? "bell" : has("organ") ? "organ" : has("metal") ? "metal" :
                   has("glass") ? "glass" : has("string") || has("sitar") ? "strings" : has("sync") ? "sync" : has("growl") ? "growl" : has("digi") ? "digital" : "basic";
  const double at = d.value("Voice_Oscillator1_Wavetables_WavePosition");
  e.pick("wt", wt);
  e.num("pos", std::string(wt) == "basic" ? at * 0.71 : at);
  const std::string env = "Voice_Modulators_AmpEnvelope_";
  envelope(e, d.value(env + "Times_Attack", 0.002), d.value(env + "Times_Decay", 0.6), d.value(env + "Sustain", 0.7), d.value(env + "Times_Release", 0.2));
  if (d.value("Voice_Filter1_On", 1) != 0) {
    const int type = (int)d.value("Voice_Filter1_Type");
    e.pick("ftype", type == 1 ? "highpass" : type == 2 ? "bandpass" : "lowpass");
    e.num("cut", d.value("Voice_Filter1_Frequency", 18000));
    e.num("res", std::max(1.0, d.value("Voice_Filter1_Resonance") * 12));
  } else
    e.num("cut", 18000);
  if (d.value("Voice_SubOscillator_On") != 0) e.num("sub", d.value("Voice_SubOscillator_Gain", 0.5) * 60);
  if (d.value("Voice_Unison_Mode") != 0) {
    e.num("uni", std::min(5.0, d.value("Voice_Unison_VoiceCount", 3)));
    e.num("det", d.value("Voice_Unison_Amount", 0.3) * 40);
  }
  synthMade(e, d, c, d.value("Voice_Global_Transpose") + d.value("Voice_Oscillator1_Pitch_Transpose"), 0.1);
}

void analog(const FDevice& d, Ctx& c) {
  Dev e("wtab", true);
  if (!e) return c.say(Grade::Left, d);
  static const double wave[] = {0, 0.286, 0.43, 0.9};  // sine, saw, square, noise-like
  e.pick("wt", "basic");
  e.num("pos", wave[std::clamp((int)d.value("SignalChain1/OscillatorWaveShape", 1), 0, 3)]);
  const auto secs = [](double v) { return 0.002 * std::pow(5000.0, std::clamp(v, 0.0, 1.0)); };
  const std::string env = "SignalChain1/Envelope.1/";  // the amplifier's
  envelope(e, secs(d.value(env + "AttackTime")), secs(d.value(env + "DecayTime", 0.6)), d.value(env + "SustainLevel", 0.7), secs(d.value(env + "ReleaseTime", 0.5)));
  const double open = d.value("SignalChain1/FilterCutoffFrequency", 1), byEnv = std::max(0.0, d.value("SignalChain1/FilterEnvCutoffMod"));
  e.num("cut", 60 * std::pow(300.0, std::clamp(open + 0.3 * byEnv, 0.0, 1.0)));
  e.num("fenv", byEnv * 60);
  synthMade(e, d, c, d.value("Transpose") + 12 * (d.value("Octave") + d.value("SignalChain1/OscillatorOct")) + d.value("SignalChain1/OscillatorSemi"), 0.1);
}

void meld(const FDevice& d, Ctx& c) {
  Dev e("wtab", true);
  if (!e) return c.say(Grade::Left, d);
  e.pick("wt", "basic");
  e.num("pos", 0.286);
  const std::string a = "MeldVoice_EngineA_", env = a + "AmpEnvelope_";
  envelope(e, d.value(env + "Times_Attack", 0.002), d.value(env + "Times_Decay", 0.6), d.value(env + "Sustain", 0.7), d.value(env + "Times_Release", 0.2));
  e.num("cut", 6000);
  synthMade(e, d, c, d.value(a + "Oscillator_Pitch_Transpose") + 12 * d.value(a + "Oscillator_Pitch_TransposeOctaves"), 0.15);
}

// Operator -> FM6. Its four operators A to D are ours 1 to 4; its loudness envelope is A's.
void operatorSynth(const FDevice& d, Ctx& c) {
  Dev e("fm6", true);
  if (!e) return c.say(Grade::Left, d);
  const int alg = (int)d.value("Globals/Algorithm");
  const bool allHeard = alg >= 10;
  bool modulated = false;
  for (int i = 0; i < 4; ++i) {
    const std::string op = "Operator." + std::to_string(i) + "/", n = std::to_string(i + 1);
    const bool on = d.value(op + "IsOn", 1) != 0;
    const double vol = d.value(op + "Volume", i == 0 ? 1 : 0), coarse = d.value(op + "Tune/Coarse", 1);
    const bool carrier = i == 0 || allHeard;
    // how hard an operator bends another is not measured: kept moderate, so nothing turns harsh
    e.num(("l" + n).c_str(), !on ? 0 : carrier ? (i == 0 ? 100 : vol * 100) : vol * 45);
    e.num(("r" + n).c_str(), coarse < 0.5 ? 0.5 : coarse);
    modulated = modulated || (!carrier && on && vol > 0.01);
  }
  e.num("l5", 0);
  e.num("l6", 0);
  e.pick("alg", allHeard ? "5" : alg == 0 ? "0" : "1");  // one stack, all heard, else two pairs
  const std::string env = "Operator.0/Envelope/";
  envelope(e, d.value(env + "AttackTime", 1) / 1000, d.value(env + "DecayTime", 600) / 1000, d.value(env + "SustainLevel", 1), d.value(env + "ReleaseTime", 50) / 1000,
           "att", "dec", "sus", "rel");
  if (modulated && d.value("Operator.1/Envelope/SustainLevel", 1) < 0.5) e.num("mf", 50);
  synthMade(e, d, c, d.value("Globals/Transpose"), 0.7);
}

// Pitch (the MIDI effect): the track's notes move with it
void pitcher(const FDevice& d, Ctx& c) {
  Made m;
  m.src = &d;
  m.noteFx = true;
  if (d.on) m.shift = std::clamp((int)std::lround(d.value("Pitch")), -48, 48);
  c.out.push_back(std::move(m));
  c.say(Grade::Same, d);
}

// Arpeggiator -> Arpeggiator. Carried: style, speed (free milliseconds become the nearest note value at the song's
// tempo), gate, how many times it climbs. Live's synced speeds are read from its list's number: 6 and 8 are the ones
// seen in sets, and are taken as 1/16 and 1/8
void arpeggiator(const FDevice& d, Ctx& c) {
  Dev e("arp", false);
  if (!e) return c.say(Grade::Left, d);
  static const char* kStyle[] = {"up", "down", "updownx", "downup", "updown", "downup", "conv", "div", "conv", "pinky", "pinky", "thumb", "thumb", "order", "chord", "rand", "rand", "rand"};
  e.pick("style", kStyle[std::clamp((int)d.value("Mode"), 0, 17)]);
  static const std::pair<const char*, double> kRate[] = {{"1/32", .125}, {"1/16", .25}, {"1/8 triplet", 1.0 / 3}, {"1/16 dotted", .375}, {"1/8", .5},
                                                        {"1/4 triplet", 2.0 / 3}, {"1/8 dotted", .75}, {"1/4", 1}, {"1/4 dotted", 1.5}, {"1/2", 2}, {"1 bar", 4}};
  std::string rate = "1/8";
  if (d.value("SyncState", 1) != 0) {
    if ((int)d.value("SyncedRate", 8) <= 6) rate = "1/16";
  } else {
    const double beats = std::max(1.0, d.value("FreeRate", 200)) * c.rep.tempo / 60000.0;
    double best = 1e9;
    for (auto& [name, b] : kRate)
      if (const double off = std::fabs(std::log(b / beats)); off < best) best = off, rate = name;
  }
  e.pick("rate", rate);
  e.num("gate", d.value("Gate", 50));
  e.num("oct", 1 + d.value("TransposeSteps"));
  Made m = e.made(d);
  m.links = {link("Gate", "gate")};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

const FDevice* firstInstrument(const std::vector<FDevice>& chain) {
  for (auto& d : chain) {
    if (d.kind == "ableton:OriginalSimpler" || d.kind == "ableton:MultiSampler" || d.kind == "flstudio:Sampler") return &d;
    if (!d.chains.empty()) for (auto& ch : d.chains) if (const FDevice* x = firstInstrument(ch.devices)) return x;
    if (d.instrument) return &d;
  }
  return nullptr;
}

// Drum Rack -> Drum kit. Each pad that plays a Simpler becomes a pad with that sound; the kit has 16 pads on the keys
// C1 to D#2, so the pads of the rack go there in the order of their keys and the notes of the track follow (Made::keys).
void drumRack(const FDevice& d, Ctx& c) {
  const dev::DeviceDef* def = dev::Catalog::get().inst("drums");
  if (!def) return c.say(Grade::Left, d);
  struct Pad { const FChain* ch; const FDevice* dev; const FSample* smp; };
  std::vector<Pad> pads;
  size_t other = 0;
  for (auto& ch : d.chains) {
    const FDevice* x = firstInstrument(ch.devices);
    const FSample* s = nullptr;
    if (x) for (auto& q : x->samples) if (!q.file.empty()) { s = &q; break; }
    if (x && !s) for (auto& q : x->samples) c.rep.missing.push_back(q.fileName);
    if (ch.note < 0) continue;
    if (!s) { ++other; }
    pads.push_back({&ch, x, s});
  }
  std::stable_sort(pads.begin(), pads.end(), [](const Pad& a, const Pad& b) { return a.ch->note < b.ch->note; });
  // when they all lie on C1 to D#2 they stay on their keys
  bool inPlace = true;
  for (auto& p : pads) inPlace = inPlace && p.ch->note >= 36 && p.ch->note < 52;
  if (pads.size() > 16) { c.note("Drum Rack: first 16 pads are in the kit"); pads.resize(16); }
  Made m;
  m.src = &d;
  m.inst = true;
  std::vector<Value> list(16);
  std::vector<bool> used(16, false);
  auto num = [](double v) { return Value::num(v); };
  for (size_t i = 0; i < pads.size(); ++i) {
    const Pad& p = pads[i];
    const int slot = inPlace ? p.ch->note - 36 : (int)i;
    if (used[slot]) continue;
    used[slot] = true;
    m.keys[p.ch->note] = 36 + slot;
    fm::ObjBuilder o;
    o.set(fm::key("type"), Value::str(p.smp ? "smp" : "off"));
    o.set(fm::key("name"), Value::str(p.ch->name.empty() ? "Pad" : p.ch->name));
    const double tune = p.dev ? p.dev->value("Pitch/TransposeKey") + p.dev->value("Pitch/TransposeFine") / 100 + (p.smp ? 60 - p.smp->root : 0) : 0;
    o.set(fm::key("tune"), num(std::clamp(tune, -24.0, 24.0)));
    o.set(fm::key("dec"), num(1));
    o.set(fm::key("tone"), num(.5));
    const double level = p.ch->vol * (p.dev ? std::pow(10.0, (p.dev->value("VolumeAndPan/Volume", -12) + 12) / 20) : 1);
    o.set(fm::key("lvl"), num(std::clamp(0.8 * level, 0.0, 1.0)));
    o.set(fm::key("pan"), num(std::clamp(p.ch->pan, -1.0, 1.0)));
    o.set(fm::key("mute"), Value::boolean(p.ch->mute));
    if (p.smp) {
      const std::string mk = mark();
      m.sounds.push_back({mk, p.smp->file, p.smp->fileName});
      o.set(fm::key("buf"), Value::str(mk));
    }
    list[slot] = o.build();
  }
  for (int i = 0; i < 16; ++i)
    if (!used[i]) {
      fm::ObjBuilder o;
      o.set(fm::key("type"), Value::str("off"));
      o.set(fm::key("name"), Value::str("Empty"));
      for (auto [k, v] : {std::pair{"tune", 0.0}, {"dec", 1.0}, {"tone", .5}, {"lvl", .8}, {"pan", 0.0}}) o.set(fm::key(k), num(v));
      o.set(fm::key("mute"), Value::boolean(false));
      list[i] = o.build();
    }
  Value inst = dev::newInst(*def);
  inst = fm::objWith(inst, fm::key("pads"), fm::makeArr(std::move(list)));
  inst = fm::objWith(inst, fm::key("psel"), num(0));
  m.value = inst;
  c.out.push_back(std::move(m));
  if (other) c.note("Drum Rack pads without a Simpler sound are silent");
  c.note("Effects inside Drum Rack pads not carried yet");
  c.say(Grade::Close, d);
}

// ---------------------------------------------------------------- DAWproject's own devices (each number in the unit the file names)
using Conv = std::function<double(double)>;
Conv plain() { return [](double v) { return v; }; }
Conv dbIn(const FDevice& d, const std::string& k) { const std::string u = d.str(k + ".unit"); return u == "linear" || u == "normalized" ? Conv(dbOf) : plain(); }
Conv msIn(const FDevice&, const std::string&) { return [](double v) { return v * 1000; }; }  // the format counts in seconds
// "percent": how much of what is over the threshold goes away (100 = a limiter); else the ratio itself
Conv ratioIn(const FDevice& d, const std::string& k) {
  const std::string u = d.str(k + ".unit");
  const double full = u == "percent" ? 100 : u == "normalized" ? 1 : 0;
  return [full](double v) { return full > 0 ? 1 / std::max(1e-3, 1 - std::clamp(v / full, 0.0, 1.0)) : v; };
}
// a dial from the file's number, and its automation
void take(Dev& e, std::vector<Link>& L, const FDevice& d, const std::string& from, const char* key, Conv conv) {
  if (!d.has(from)) return;
  e.num(key, conv(d.value(from)));
  L.push_back({from, key, std::move(conv)});
}
void finish(Dev& e, std::vector<Link>& L, const FDevice& d, Ctx& c) {
  Made m = e.made(d);
  m.links = std::move(L);
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

// FL Studio's Parametric EQ 2 -> Pro EQ: seven bands with their kind, place, gain and width, and the level after them
void flEq(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  if (!d.has("Main")) { c.note(d.name + " opens flat: its settings could not be read"); }
  e.s.bands.clear();
  for (int i = 0; i < 7; ++i) {
    const std::string p = "Band." + std::to_string(i) + "/";
    const int type = (int)d.value(p + "Type");
    if (type < 1 || type > 7) continue;  // 0 = off
    static const char* kinds[] = {"lowpass", "bandpass", "highpass", "notch", "lowshelf", "peaking", "highshelf"};
    dev::Band b;
    b.t = kinds[type - 1];
    b.f = std::clamp(20 * std::pow(1000.0, d.value(p + "Freq")), 10.0, 22000.0);
    b.g = b.t == "peaking" || b.t == "lowshelf" || b.t == "highshelf" ? std::clamp(d.value(p + "Level"), -30.0, 30.0) : 0;
    const double w = std::clamp(d.value(p + "Width"), 0.0, 1.0);
    const double q = b.t == "lowshelf" || b.t == "highshelf" ? 1.2 * (1 - w) : b.t == "lowpass" || b.t == "highpass" ? std::sqrt(1 / (2 * std::max(w, 0.02))) : 1 / (3 * w + 0.01);
    b.q = std::clamp(q, 0.1, 18.0);
    b.sl = d.value(p + "Order") >= 1 ? 24 : 12;
    e.s.bands.push_back(b);
  }
  e.num("out", d.value("Main"));
  Made m = e.made(d);
  m.links = {link("Main", "out")};
  c.out.push_back(std::move(m));
  c.say(Grade::Close, d);
}

void dawEq(const FDevice& d, Ctx& c) {
  Dev e("eq", false);
  if (!e) return c.say(Grade::Left, d);
  e.s.bands.clear();
  for (int i = 0; i < 64; ++i) {
    const std::string p = "Band." + std::to_string(i) + "/", type = d.str(p + "type");
    if (type.empty()) break;
    dev::Band b;
    b.t = type == "highPass" ? "highpass" : type == "lowPass" ? "lowpass" : type == "bandPass" ? "bandpass" : type == "highShelf" ? "highshelf" : type == "lowShelf" ? "lowshelf" : type == "notch" ? "notch" : "peaking";
    const double f = d.value(p + "Freq", 1000);
    b.f = std::clamp(d.str(p + "Freq.unit") == "semitones" ? 440 * std::pow(2.0, (f - 69) / 12) : f, 10.0, 22000.0);
    b.g = std::clamp(dbIn(d, p + "Gain")(d.value(p + "Gain")), -30.0, 30.0);
    b.q = std::clamp(d.value(p + "Q", 0.71), 0.1, 18.0);
    b.on = d.value(p + "Enabled", 1) != 0;
    e.s.bands.push_back(b);
  }
  std::vector<Link> L;
  const double in = d.has("InputGain") ? dbIn(d, "InputGain")(d.value("InputGain")) : 0;
  take(e, L, d, "OutputGain", "out", [in, f = dbIn(d, "OutputGain")](double v) { return f(v) + in; });
  if (!d.has("OutputGain")) e.num("out", in);
  finish(e, L, d, c);
}

void dawCompressor(const FDevice& d, Ctx& c) {
  Dev e("comp", false);
  if (!e) return c.say(Grade::Left, d);
  std::vector<Link> L;
  const double in = d.has("InputGain") ? dbIn(d, "InputGain")(d.value("InputGain")) : 0;  // louder into it = a lower threshold and as much more after it
  e.num("makeup", 0);
  take(e, L, d, "Threshold", "threshold", [in, f = dbIn(d, "Threshold")](double v) { return f(v) - in; });
  take(e, L, d, "Ratio", "ratio", ratioIn(d, "Ratio"));
  take(e, L, d, "Attack", "attack", msIn(d, "Attack"));
  take(e, L, d, "Release", "release", msIn(d, "Release"));
  const double out = in + (d.has("OutputGain") ? dbIn(d, "OutputGain")(d.value("OutputGain")) : 0);
  const double own = compAdds((d.has("Threshold") ? dbIn(d, "Threshold")(d.value("Threshold")) : -18) - in, d.has("Ratio") ? ratioIn(d, "Ratio")(d.value("Ratio")) : 4);
  take(e, L, d, "OutputGain", "og", [in, own, f = dbIn(d, "OutputGain")](double v) { return f(v) + in - own; });
  e.num("og", out - own);
  if (d.value("AutoMakeup") != 0) c.note("Compressor auto makeup not carried: check level");
  finish(e, L, d, c);
}

void dawGate(const FDevice& d, Ctx& c) {
  Dev e("gate", false);
  if (!e) return c.say(Grade::Left, d);
  std::vector<Link> L;
  take(e, L, d, "Threshold", "thr", dbIn(d, "Threshold"));
  take(e, L, d, "Attack", "att", msIn(d, "Attack"));
  take(e, L, d, "Release", "rel", msIn(d, "Release"));
  take(e, L, d, "Range", "floor", [f = dbIn(d, "Range")](double v) { return -std::fabs(f(v)); });
  const double ratio = d.has("Ratio") ? ratioIn(d, "Ratio")(d.value("Ratio")) : 100;
  e.pick("mode", ratio >= 20 ? "gate" : "expander");
  if (ratio < 20) take(e, L, d, "Ratio", "ratio", ratioIn(d, "Ratio"));
  finish(e, L, d, c);
}

void dawLimiter(const FDevice& d, Ctx& c) {
  Dev e("limit", false);
  if (!e) return c.say(Grade::Left, d);
  std::vector<Link> L;
  const double in = d.has("InputGain") ? dbIn(d, "InputGain")(d.value("InputGain")) : 0;
  if (in >= 0) take(e, L, d, "InputGain", "gain", dbIn(d, "InputGain")); else e.num("og", in);
  take(e, L, d, "Threshold", "ceil", dbIn(d, "Threshold"));
  take(e, L, d, "Release", "rel", msIn(d, "Release"));
  take(e, L, d, "OutputGain", "out", dbIn(d, "OutputGain"));
  finish(e, L, d, c);
}

std::string lower(std::string s) { for (char& x : s) x = (char)std::tolower((unsigned char)x); return s; }
bool isAu(const dev::DeviceDef& x) { return x.path.rfind("au:", 0) == 0; }
bool isClap(const dev::DeviceDef& x) { return x.path.size() > 5 && lower(x.path.substr(x.path.size() - 5)) == ".clap"; }

// a plug-in: the same plug-in with the settings the file holds, when it is installed here. Is it here in another format
// only, that one opens as it starts: the settings of one format mean nothing to the other
void plugin(const FDevice& d, Ctx& c) {
  const dev::DeviceDef *hit = nullptr, *twin = nullptr;
  const std::string hex = hexOnly(d.plugId), name = lower(d.name);
  const uint32_t code = d.plugFormat == "vst2" ? vst2Code(d.plugId) : 0;
  for (const dev::DeviceDef* def : dev::Catalog::installed()) {
    const dev::DeviceDef& x = *def;
    const bool named = !name.empty() && lower(x.name) == name;
    const bool it = d.plugFormat == "vst3" ? !isAu(x) && !isClap(x) && hex.size() == 32 && hexOnly(x.uid) == hex
                  : d.plugFormat == "clap" ? isClap(x) && (d.plugId.empty() ? named : x.uid == d.plugId)
                  : d.plugFormat == "au" ? isAu(x) && (named || (hex.size() == 24 && hexOnly(x.path.substr(3)) == hex))
                  : code ? !isAu(x) && !isClap(x) && vst3Follows(hexOnly(x.uid), code) : false;
    if (it && !hit) hit = &x;
    if (named && !twin && x.inst == d.instrument) twin = &x;
  }
  const bool other = !hit && twin;
  if (other) { hit = twin; c.note(d.name + ": here in another plug-in format, opens with its start settings"); }
  if (!hit) {
    c.note(d.plugFormat == "vst2" ? "VST2 plug-ins are not loaded: install their VST3, CLAP or Audio Unit version"
                                  : "Plug-ins not installed here are left out");
    if (d.instrument) {
      Dev k("keys", true);
      if (k) { c.out.push_back(k.made(d)); return c.say(Grade::StandIn, d); }
    }
    return c.say(Grade::Left, d);
  }
  Made m;
  m.src = &d;
  m.inst = hit->inst;
  m.id = "fx" + fm::edits::newId();
  m.value = hit->inst ? dev::newInst(*hit) : dev::newFx(*hit, m.id);
  if (!hit->inst) m.value = fm::objWith(m.value, fm::key("on"), Value::boolean(d.on));
  const Value p = hit->inst ? m.value.get("vst3") : m.value.get("p");
  m.plugKey = std::string(p.get("key").str());
  if (other || (d.plugState.empty() && d.plugControl.empty())) {
    // as it starts
  } else if (isClap(*hit)) m.plugState = "ALCP" + d.plugState;
  else if (isAu(*hit)) m.plugState = "ALAU" + d.plugState;
  else {  // the engine's own packing: "ALV3", the sound part, the window part, each with its length
    auto put = [&](uint32_t v) { for (int i = 0; i < 4; ++i) m.plugState.push_back((char)(v >> (8 * i))); };
    const std::string sound = code ? vst2ForVst3(d.plugState) : d.plugState;
    m.plugState = "ALV3";
    put((uint32_t)sound.size());
    m.plugState += sound;
    put((uint32_t)d.plugControl.size());
    m.plugState += d.plugControl;
  }
  if (!other) for (auto& [id, key] : d.knob) if (key.size() > 1 && key[0] == 'p') m.links.push_back(link(key.c_str(), key.c_str()));
  c.out.push_back(std::move(m));
  const bool asSaved = d.str("state") != "unread" && !(d.plugState.empty() && d.plugControl.empty());
  if (!other && !asSaved) c.note(d.name + " opens with its start settings");
  c.say(!other && asSaved ? Grade::Same : Grade::Close, d);
}

void chainInto(const std::vector<FDevice>& chain, bool wantsInstrument, Ctx& c, int depth);

// Bitwig: a plug-in has a place for devices behind it
void bitwigPlugin(const FDevice& d, Ctx& c) {
  plugin(d, c);
  if (d.on) for (auto& ch : d.chains) if (!ch.mute) chainInto(ch.devices, false, c, 1);
}

// Tool -> Utility. Its Gain counts in dB, its Volume dial is the cube root of a gain
void bitwigTool(const FDevice& d, Ctx& c) {
  Dev e("util", false);
  if (!e) return c.say(Grade::Left, d);
  const double v = std::max(0.0, d.value("VOLUME", 1));
  e.num("gain", d.value("AMPLITUDE") + dbOf(v * v * v));
  e.num("pan", d.value("PAN"));
  e.num("width", d.value("WIDTH", 1) * 100);
  e.box("phl", d.value("INVERT_LEFT") != 0);
  e.box("phr", d.value("INVERT_RIGHT") != 0);
  c.out.push_back(e.made(d));
  const bool plain = d.value("PAN_SWAP") == 0;
  if (!plain) c.note("Tool with left and right swapped: not carried");
  c.say(plain ? Grade::Same : Grade::Close, d);
}

const std::unordered_map<std::string, Rule>& rules() {
  static const std::unordered_map<std::string, Rule> r = {
      {"ableton:Eq8", eq8},
      {"flstudio:Fruity Parametric EQ 2", flEq},
      {"ableton:Compressor2", compressor},
      {"ableton:GlueCompressor", glue},
      {"ableton:Limiter", limiter},
      {"ableton:StereoGain", utility},
      {"ableton:Gate", gate},
      {"ableton:Reverb", reverb},
      {"ableton:Delay", delay},
      {"ableton:Saturator", saturator},
      {"ableton:Redux2", redux},
      {"ableton:AutoFilter2", autoFilter},
      {"ableton:FilterEQ3", eq3},
      {"ableton:Chorus2", chorus},
      {"ableton:PhaserNew", phaserFlanger},
      {"ableton:Echo", echo},
      {"ableton:DrumBuss", drumBuss},
      {"ableton:MultibandDynamics", multiband},
      {"ableton:AutoFilter", autoFilterOld},
      {"ableton:Overdrive", overdrive},
      {"ableton:Roar", roar},
      {"ableton:Hybrid", hybrid},
      {"ableton:ChannelEq", channelEq},
      {"ableton:Drift", drift},
      {"ableton:InstrumentVector", wavetable},
      {"ableton:UltraAnalog", analog},
      {"ableton:InstrumentMeld", meld},
      {"ableton:Operator", operatorSynth},
      {"ableton:MidiPitcher", pitcher},
      {"ableton:MidiArpeggiator", arpeggiator},
      {"ableton:Tuner", tuner},
      {"ableton:SpectrumAnalyzer", spectrum},
      {"ableton:OriginalSimpler", simpler},
      {"ableton:MultiSampler", simpler},
      {"ableton:DrumGroupDevice", drumRack},
      {"ableton:PluginDevice", plugin},
      {"ableton:AuPluginDevice", plugin},
      {"daw:Equalizer", dawEq},
      {"daw:Compressor", dawCompressor},
      {"daw:NoiseGate", dawGate},
      {"daw:Limiter", dawLimiter},
      {"daw:plugin", plugin},
      {"bitwig:plugin", bitwigPlugin},
      {"bitwig:Tool", bitwigTool},
      {"reaper:ReaEQ", reaEq},
      {"flstudio:Sampler", simpler},
  };
  return r;
}

void one(const FDevice& d, bool wantsInstrument, Ctx& c, int depth);

void chainInto(const std::vector<FDevice>& chain, bool wantsInstrument, Ctx& c, int depth) {
  for (auto& d : chain) one(d, wantsInstrument, c, depth);
}

void one(const FDevice& d, bool wantsInstrument, Ctx& c, int depth) {
  if (auto r = rules().find(d.kind); r != rules().end()) { r->second(d, c); return; }
  // racks: one chain is that chain; several chains in parallel have no place yet, the first that plays is taken
  if (!d.chains.empty() && depth < 6) {
    const FChain* use = nullptr;
    if (!d.instrument && d.chains.size() > 1)  // a chain with nothing in it is the untouched sound: the others only add to it
      for (auto& ch : d.chains) if (!ch.mute && ch.devices.empty() && ch.vol > 0.05) { use = &ch; break; }
    if (!use) for (auto& ch : d.chains) if (!ch.mute && !ch.devices.empty() && (!d.instrument || firstInstrument(ch.devices))) { use = &ch; break; }
    if (!use) for (auto& ch : d.chains) if (!ch.devices.empty()) { use = &ch; break; }
    if (d.chains.size() > 1) c.note(d.instrument ? "Instrument Rack with layers plays its first layer" : "Effect Rack with parallel chains plays its first chain");
    if (use) {
      chainInto(use->devices, wantsInstrument, c, depth + 1);
      if (std::fabs(use->vol - 1) > 0.01) {  // the chain's own fader
        Dev e("util", false);
        if (e) { e.num("gain", dbOf(use->vol)); c.out.push_back(e.made(d)); }
      }
      return;
    }
    return c.say(Grade::Left, d);
  }
  if (d.instrument && wantsInstrument) {  // an instrument without a rule yet: the notes are heard on Soft keys
    Dev k("keys", true);
    if (k) { c.out.push_back(k.made(d)); return c.say(Grade::StandIn, d); }
  }
  c.say(Grade::Left, d);
}
}  // namespace

void translateChain(const std::vector<FDevice>& chain, bool wantsInstrument, std::vector<Made>& out, Report& rep) {
  Ctx c{out, rep};
  chainInto(chain, wantsInstrument, c, 0);
}

std::vector<std::string> Report::lines() const {
  std::vector<std::string> L;
  auto list = [](const std::map<std::string, int>& m) {
    std::string o;
    size_t i = 0;
    for (auto& [name, n] : m) {
      if (i == 8 && m.size() > 9) { o += " and " + std::to_string(m.size() - 8) + " more"; break; }
      o += (i ? ", " : "") + name + (n > 1 ? " \xC3\x97" + std::to_string(n) : "");
      ++i;
    }
    return o;
  };
  if (!same.empty()) L.push_back("Same: " + list(same));
  if (!close.empty()) L.push_back("Close, check by ear: " + list(close));
  if (!standIn.empty()) L.push_back("Plays another sound: " + list(standIn));
  if (!left.empty()) L.push_back("Left out: " + list(left));
  if (soundsMissing) {
    std::string o = std::to_string(soundsMissing) + (soundsMissing == 1 ? " sound not found: " : " sounds not found: ");
    std::set<std::string> names(missing.begin(), missing.end());
    size_t i = 0;
    for (auto& n : names) { if (i == 5 && names.size() > 6) { o += " and " + std::to_string(names.size() - 5) + " more"; break; } o += (i ? ", " : "") + n; ++i; }
    L.push_back(o);
  }
  for (auto& n : notes) L.push_back(n);
  return L;
}

}  // namespace fn::imports
