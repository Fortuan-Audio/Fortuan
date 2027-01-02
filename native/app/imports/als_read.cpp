// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Ableton Live Set reader (see als_read.h). The names in quotes are the file's own element names.
#include "imports/als_read.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <unordered_map>

#include "imports/common.h"
#include "rest/dawproject.h"  // the XML reader
#include "zip.h"

namespace fs = std::filesystem;

namespace fn::imports {
namespace {
using rest::XmlNode;

std::string U(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }

const XmlNode* at(const XmlNode* n, std::initializer_list<const char*> path) {
  for (const char* p : path) { if (!n) return nullptr; n = n->child(p); }
  return n;
}
bool hasVal(const XmlNode* n) { if (!n) return false; for (auto& a : n->attrs) if (a.first == "Value") return true; return false; }
std::string val(const XmlNode* n, const char* k, const std::string& def = "") { const XmlNode* c = n ? n->child(k) : nullptr; return hasVal(c) ? c->attr("Value") : def; }
double toNum(const std::string& s, double def = 0) {
  if (s == "true") return 1;
  if (s == "false") return 0;
  if (s.empty()) return def;
  char* e = nullptr;
  const double v = std::strtod(s.c_str(), &e);
  return e == s.c_str() || !std::isfinite(v) ? def : v;
}
bool isNumText(const std::string& s) {
  if (s == "true" || s == "false") return true;
  if (s.empty()) return false;
  char* e = nullptr;
  std::strtod(s.c_str(), &e);
  return e && *e == 0;
}
double numOf(const XmlNode* n, const char* k, double def = 0) { return toNum(val(n, k), def); }
bool yes(const XmlNode* n, const char* k, bool def = false) { const std::string v = val(n, k); return v.empty() ? def : v == "true"; }
// a knob: <Volume><Manual Value="1"/>...</Volume>
double manual(const XmlNode* knob, double def = 0) { return knob ? numOf(knob, "Manual", def) : def; }

// Live's faders between two dots of automation, measured from its exports: 40 dB from end to end of the dial, and below 40 % of
// the way down to silence on a curve. A dot is kept as a place on the dial (0 .. 1), so the line between two is Live's line.
double faderGain(double n, double top) {  // top: the level at 1, in dB (a track 6, a send 0)
  if (n <= 0) return 0;
  const double low = std::max(0.0, 0.405 - n);
  return std::pow(10, (40 * (n - 1) + top - 200 * low * low) / 20);
}
double faderPlace(double g, double top) {
  if (g <= 0.000317) return 0;
  const double at = (20 * std::log10(g) - top) / 40 + 1;
  if (at >= 0.405) return at;
  double a = 0, b = 0.405;
  for (int i = 0; i < 40; ++i) { const double m = (a + b) / 2; (faderGain(m, top) < g ? a : b) = m; }
  return (a + b) / 2;
}

constexpr double kBefore = -1e6;  // the event "before the song" (-63072000) only says where the knob stood

// Live 10 to 12: 70 colours, 14 in a row
const uint32_t kColors[70] = {
    0xFF94A6, 0xFFA529, 0xCC9927, 0xF7F47C, 0xBFFB00, 0x1AFF2F, 0x25FFA8, 0x5CFFE8, 0x8BC5FF, 0x5480E4, 0x92A7FF, 0xD86CE4, 0xE553A0, 0xFFFFFF,
    0xFF3636, 0xF66C03, 0x99724B, 0xFFF034, 0x87FF67, 0x3DC300, 0x00BFAF, 0x19E9FF, 0x10A4EE, 0x007DC0, 0x886CE4, 0xB677C6, 0xFF39D4, 0xD0D0D0,
    0xE2675A, 0xFFA374, 0xD3AD71, 0xEDFFAE, 0xD2E498, 0xBAD074, 0x9BC48D, 0xD4FDE1, 0xCDF1F8, 0xB9C1E3, 0xCDBBE4, 0xAE98E5, 0xE5DCE1, 0xA9A9A9,
    0xC6928B, 0xB78256, 0x99836A, 0xBFBA69, 0xA6BE00, 0x7DB04D, 0x88C2BA, 0x9BB3C4, 0x85A5C2, 0x8393CC, 0xA595B5, 0xBF9FBE, 0xBC7196, 0x7B7B7B,
    0xAF3333, 0xA95131, 0x724F41, 0xDBC300, 0x85961F, 0x539F31, 0x0A9C8E, 0x236384, 0x1A2F96, 0x2F52A2, 0x624BAD, 0xA34BAD, 0xCC2E6E, 0x3C3C3C};

uint32_t colorOf(const XmlNode* n) {
  const std::string c = val(n, "Color", val(n, "ColorIndex"));
  if (c.empty()) return 0;
  const int i = (int)toNum(c, -1);
  return i < 0 ? 0 : abletonColor(i);
}

// the names its owner knows the devices by
const char* shownName(const std::string& tag) {
  static const std::unordered_map<std::string, const char*> m = {
      {"Eq8", "EQ Eight"}, {"FilterEQ3", "EQ Three"}, {"Compressor2", "Compressor"}, {"GlueCompressor", "Glue Compressor"}, {"Limiter", "Limiter"},
      {"Gate", "Gate"}, {"MultibandDynamics", "Multiband Dynamics"}, {"StereoGain", "Utility"}, {"Reverb", "Reverb"}, {"Delay", "Delay"},
      {"Echo", "Echo"}, {"PingPongDelay", "Ping Pong Delay"}, {"CrossDelay", "Simple Delay"}, {"FilterDelay", "Filter Delay"}, {"GrainDelay", "Grain Delay"},
      {"AutoFilter", "Auto Filter"}, {"AutoFilter2", "Auto Filter"}, {"AutoPan", "Auto Pan"}, {"AutoPan2", "Auto Pan-Tremolo"}, {"Chorus", "Chorus"},
      {"Chorus2", "Chorus-Ensemble"}, {"Phaser", "Phaser"}, {"PhaserNew", "Phaser-Flanger"}, {"Flanger", "Flanger"}, {"Saturator", "Saturator"},
      {"Overdrive", "Overdrive"}, {"Pedal", "Pedal"}, {"Amp", "Amp"}, {"Cabinet", "Cabinet"}, {"Redux", "Redux"}, {"Redux2", "Redux"},
      {"Erosion", "Erosion"}, {"Vinyl", "Vinyl Distortion"}, {"DrumBuss", "Drum Buss"}, {"Tube", "Dynamic Tube"}, {"FrequencyShifter", "Frequency Shifter"},
      {"Shifter", "Shifter"}, {"Resonator", "Resonators"}, {"Corpus", "Corpus"}, {"Vocoder", "Vocoder"}, {"BeatRepeat", "Beat Repeat"},
      {"Looper", "Looper"}, {"Tuner", "Tuner"}, {"SpectrumAnalyzer", "Spectrum"}, {"Hybrid", "Hybrid Reverb"}, {"Spectral", "Spectral Resonator"},
      {"SpectralTime", "Spectral Time"}, {"Transmute", "Spectral Resonator"}, {"Roar", "Roar"}, {"ChannelEq", "Channel EQ"}, {"Delay2", "Delay"},
      {"OriginalSimpler", "Simpler"}, {"MultiSampler", "Sampler"}, {"Operator", "Operator"}, {"UltraAnalog", "Analog"}, {"Collision", "Collision"},
      {"LoungeLizard", "Electric"}, {"StringStudio", "Tension"}, {"InstrumentVector", "Wavetable"}, {"Drift", "Drift"}, {"InstrumentMeld", "Meld"},
      {"InstrumentImpulse", "Impulse"}, {"DrumSampler", "Drum Sampler"}, {"InstrumentGroupDevice", "Instrument Rack"}, {"DrumGroupDevice", "Drum Rack"},
      {"AudioEffectGroupDevice", "Audio Effect Rack"}, {"MidiEffectGroupDevice", "MIDI Effect Rack"}, {"MidiArpeggiator", "Arpeggiator"},
      {"MidiChord", "Chord"}, {"MidiNoteLength", "Note Length"}, {"MidiPitcher", "Pitch"}, {"MidiRandom", "Random"}, {"MidiScale", "Scale"},
      {"MidiVelocity", "Velocity"}, {"MxDeviceAudioEffect", "Max for Live effect"}, {"MxDeviceInstrument", "Max for Live instrument"},
      {"MxDeviceMidiEffect", "Max for Live MIDI effect"}, {"PluginDevice", "Plug-in"}, {"AuPluginDevice", "Audio Unit plug-in"}};
  auto i = m.find(tag);
  return i == m.end() ? nullptr : i->second;
}
bool isInstrumentTag(const std::string& t) {
  static const std::set<std::string> s = {"OriginalSimpler", "MultiSampler", "Operator", "UltraAnalog", "Collision", "LoungeLizard", "StringStudio",
                                          "InstrumentVector", "Drift", "InstrumentMeld", "InstrumentImpulse", "DrumSampler", "InstrumentGroupDevice",
                                          "DrumGroupDevice", "MxDeviceInstrument", "DrumCell", "Granulator"};
  return s.count(t) > 0;
}

struct Reader {
  Project& P;
  bool deep;
  double bps = 2;
  fs::path folder;                                   // where the set lies
  std::vector<fs::path> roots;                       // where its sounds are looked for by name
  bool indexed = false;
  std::unordered_map<std::string, std::string> byName;  // a file's name in small letters -> its path
  std::unordered_map<std::string, std::string> found;   // what a reference came to (by its key)
  size_t clipEnvelopes = 0, takeLanes = 0, frozen = 0, mpe = 0;

  void index() {
    if (indexed) return;
    indexed = true;
    size_t n = 0;
    for (const fs::path& r : roots) {
      std::error_code ec;
      for (fs::recursive_directory_iterator it(r, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (++n > 60000) return;
        if (it.depth() > 6) { it.disable_recursion_pending(); continue; }
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        byName.emplace(lower(U(it->path().filename())), U(it->path()));
      }
    }
  }
  static bool there(const fs::path& p) { std::error_code ec; return !p.empty() && fs::is_regular_file(p, ec); }

  // <FileRef>: where the sound is on this computer ("" = nowhere), and its name
  std::string sound(const XmlNode* ref, std::string& name) {
    name.clear();
    if (!ref) return "";
    std::string abs = val(ref, "Path"), rel;
    const XmlNode* rp = ref->child("RelativePath");
    if (hasVal(rp)) rel = rp->attr("Value");  // Live 11 and later: one text
    else if (rp) {                             // before: one element for each folder, an empty one = one folder up
      for (auto& e : rp->kids) if (e.name == "RelativePathElement") rel += (e.attr("Dir").empty() ? std::string("..") : e.attr("Dir")) + "/";
      rel += val(ref, "Name");
    }
    name = val(ref, "Name");
    if (name.empty()) { const std::string& from = abs.empty() ? rel : abs; const size_t s = from.find_last_of("/\\"); name = s == std::string::npos ? from : from.substr(s + 1); }
    if (name.empty() || !deep) return "";
    const std::string key = abs + "|" + rel + "|" + name;
    if (auto f = found.find(key); f != found.end()) return f->second;
    std::string hit;
    std::vector<fs::path> tries;
    if (!abs.empty()) tries.push_back(fs::u8path(abs));
    if (!rel.empty()) {
      tries.push_back(folder / fs::u8path(rel));
      tries.push_back(folder.parent_path() / fs::u8path(rel));  // a set inside the project's Backup folder
    }
    for (auto& t : tries) if (there(t)) { hit = U(t.lexically_normal()); break; }
    if (hit.empty()) { index(); if (auto i = byName.find(lower(name)); i != byName.end()) hit = i->second; }
    found.emplace(key, hit);
    return hit;
  }

  // ---- automation
  struct Bend { double x1 = 0, y1 = 0, x2 = 1, y2 = 1; };  // a curved line to the next dot: two handles in its box
  static double bent(const Bend& c, double x) {
    double a = 0, b = 1;
    for (int i = 0; i < 40; ++i) { const double u = (a + b) / 2, w = 1 - u; (3 * u * w * w * c.x1 + 3 * u * u * w * c.x2 + u * u * u < x ? a : b) = u; }
    const double u = (a + b) / 2, w = 1 - u;
    return 3 * u * w * w * c.y1 + 3 * u * u * w * c.y2 + u * u * u;
  }
  // target: a fader's dots become places on its dial, with a.conv back to a gain
  std::vector<FPt> events(const XmlNode* ev, const std::string& target = "") {
    const bool vol = target == "vol", send = target.rfind("send:", 0) == 0;
    std::map<size_t, Bend> bends;
    std::vector<FPt> pts;
    if (!ev) return pts;
    bool any = false;
    double first = 0;
    for (auto& e : ev->kids) {
      if (e.name != "FloatEvent" && e.name != "BoolEvent" && e.name != "EnumEvent") continue;
      const double t = e.num("Time");
      double v = toNum(e.attr("Value"));
      if (vol || send) v = faderPlace(v, vol ? 6 : 0);
      if (t < kBefore) { first = v; continue; }
      any = true;
      if (!e.attr("CurveControl1X").empty()) bends[pts.size()] = {e.num("CurveControl1X"), e.num("CurveControl1Y"), e.num("CurveControl2X"), e.num("CurveControl2Y")};
      pts.push_back({std::max(0.0, t), v, e.name != "FloatEvent"});
    }
    if (!any) return {};
    if (!bends.empty()) {
      std::vector<FPt> r;
      for (size_t i = 0; i < pts.size(); ++i) {
        r.push_back(pts[i]);
        const auto c = bends.find(i);
        if (c == bends.end() || i + 1 == pts.size() || pts[i].hold || pts[i + 1].b - pts[i].b < 1 / 32.0 || pts[i + 1].v == pts[i].v) continue;
        const int n = (int)std::clamp((pts[i + 1].b - pts[i].b) * 16, 12.0, 48.0);
        for (int k = 1; k < n; ++k) { const double x = (double)k / n; r.push_back({pts[i].b + x * (pts[i + 1].b - pts[i].b), pts[i].v + bent(c->second, x) * (pts[i + 1].v - pts[i].v), false}); }
      }
      pts = std::move(r);
    }
    if (pts.front().b > 1e-6) pts.insert(pts.begin(), FPt{0, first, pts.front().hold});
    return pts;
  }
  static std::function<double(double)> unitOf(const std::string& target) {
    if (target == "vol") return [](double n) { return faderGain(n, 6); };
    if (target.rfind("send:", 0) == 0) return [](double n) { return faderGain(n, 0); };
    return nullptr;
  }
  // Live 8 and 9 keep a knob's automation inside the knob
  void inlineAuto(const XmlNode* knob, const std::string& target, std::vector<FAuto>& out) {
    auto pts = events(at(knob, {"ArrangerAutomation", "Events"}), target);
    if (pts.size() > 1) out.push_back({target, std::move(pts), unitOf(target)});
  }
  std::string knobId(const XmlNode* knob) { const XmlNode* t = knob ? knob->child("AutomationTarget") : nullptr; return t ? t->attr("Id") : ""; }

  // ---- devices
  void flatten(const XmlNode& n, const std::string& path, FDevice& d, std::vector<FAuto>& autos, int depth) {
    static const std::set<std::string> skip = {"LomId", "LomIdView", "IsExpanded", "On", "LastSelectedTimeableIndex", "LastSelectedClipEnvelopeIndex",
                                               "LastPresetRef", "LockedScripts", "IsFolded", "ShouldShowPresetName", "UserName", "Annotation",
                                               "SourceContext", "Pointee", "ViewData", "BreakoutIsExpanded", "Branches", "ParametersListWrapper",
                                               "MidiControllerRange", "AutomationTarget", "ModulationTarget", "MidiCCOnOffThresholds", "Devices",
                                               "SampleRef", "MultiSampleMap", "PluginDesc", "ReturnBranches", "SideChain", "Buffer", "ProcessorState",
                                               "ControllerState", "FileRef", "ArrangerAutomation", "BranchesListWrapper", "ChainsListWrapper"};
    if (depth > 9) return;
    for (auto& c : n.kids) {
      if (skip.count(c.name)) continue;
      const std::string p = path.empty() ? c.name : path + "/" + c.name;
      if (const XmlNode* m = c.child("Manual"); hasVal(m)) {
        d.num[p] = toNum(m->attr("Value"));
        const std::string id = knobId(&c);
        if (!id.empty()) d.knob[id] = p;
        if (!id.empty()) inlineAuto(&c, id, autos);
        continue;
      }
      if (c.kids.empty()) {
        if (!hasVal(&c)) continue;
        const std::string v = c.attr("Value");
        if (isNumText(v)) d.num[p] = toNum(v);
        else if (v.size() < 400) d.text[p] = v;
        continue;
      }
      flatten(c, p, d, autos, depth + 1);
    }
  }
  void samples(const XmlNode& n, FDevice& d, int depth = 0) {
    if (depth > 12) return;
    for (auto& c : n.kids) {
      if (c.name == "Branches" || c.name == "Devices") continue;
      if (c.name == "MultiSamplePart") {
        FSample s;
        s.keyLo = (int)numOf(c.child("KeyRange"), "Min", 0);
        s.keyHi = (int)numOf(c.child("KeyRange"), "Max", 127);
        s.velLo = (int)numOf(c.child("VelocityRange"), "Min", 1);
        s.velHi = (int)numOf(c.child("VelocityRange"), "Max", 127);
        s.root = (int)numOf(&c, "RootKey", 60);
        s.tune = numOf(&c, "Detune", 0) / 100;
        s.gain = numOf(&c, "Volume", 1);
        s.start = numOf(&c, "SampleStart", 0);
        s.end = numOf(&c, "SampleEnd", 0);
        s.loop = numOf(c.child("SustainLoop"), "Mode", 0) > 0;
        const XmlNode* sr = c.child("SampleRef");
        s.frames = numOf(sr, "DefaultDuration", 0);
        s.rate = numOf(sr, "DefaultSampleRate", 0);
        s.file = sound(sr ? sr->child("FileRef") : nullptr, s.fileName);
        if (!s.fileName.empty()) d.samples.push_back(s);
        continue;
      }
      samples(c, d, depth + 1);
    }
  }
  static std::string hexBytes(const std::string& text) {  // "0A 1F..." in lines -> bytes
    std::string o;
    int hi = -1;
    for (char ch : text) {
      const int v = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
      if (v < 0) continue;
      if (hi < 0) hi = v; else { o.push_back((char)(hi * 16 + v)); hi = -1; }
    }
    return o;
  }
  void plugin(const XmlNode& n, FDevice& d) {
    const XmlNode* desc = n.child("PluginDesc");
    if (!desc) return;
    if (const XmlNode* v3 = desc->child("Vst3PluginInfo")) {
      d.plugFormat = "vst3";
      d.name = val(v3, "Name", d.name);
      const XmlNode* pre = at(v3, {"Preset", "Vst3Preset"});
      const XmlNode* uid = pre && pre->child("Uid") ? pre->child("Uid") : v3->child("Uid");
      if (uid) {
        char buf[16];
        for (int i = 0; i < 4; ++i) {
          const long long f = (long long)numOf(uid, ("Fields." + std::to_string(i)).c_str(), 0);
          std::snprintf(buf, sizeof buf, "%08X", (unsigned)(uint32_t)f);
          d.plugId += buf;
        }
      }
      if (deep && pre) {
        if (const XmlNode* st = pre->child("ProcessorState")) d.plugState = hexBytes(st->text);
        if (const XmlNode* st = pre->child("ControllerState")) d.plugControl = hexBytes(st->text);
      }
    } else if (const XmlNode* v2 = desc->child("VstPluginInfo")) {
      d.plugFormat = "vst2";
      d.name = val(v2, "PlugName", d.name);
      d.plugId = val(v2, "UniqueId");
    } else if (const XmlNode* au = desc->child("AuPluginInfo")) {
      d.plugFormat = "au";
      d.name = val(au, "Name", d.name);
      d.text["Manufacturer"] = val(au, "Manufacturer");
    }
  }
  void devices(const XmlNode* list, std::vector<FDevice>& out, std::vector<FAuto>& autos, int depth = 0) {
    if (!list || depth > 8) return;
    for (auto& n : list->kids) {
      if (n.kids.empty()) continue;
      FDevice d;
      d.kind = "ableton:" + n.name;
      const std::string user = val(&n, "UserName");
      const char* sn = shownName(n.name);
      d.name = !user.empty() ? user : sn ? sn : n.name;
      d.on = manual(n.child("On"), 1) != 0;
      d.instrument = isInstrumentTag(n.name);
      d.noteEffect = n.name.rfind("Midi", 0) == 0 || n.name == "MxDeviceMidiEffect";
      if (const std::string id = knobId(n.child("On")); !id.empty()) d.knob[id] = "On";
      if (n.name == "PluginDevice" || n.name == "AuPluginDevice") plugin(n, d);
      if (deep) { flatten(n, "", d, autos, 0); samples(n, d); }
      if (const XmlNode* br = n.child("Branches")) {
        for (auto& b : br->kids) {
          FChain c;
          c.name = val(b.child("Name"), "EffectiveName", val(b.child("Name"), "UserName"));
          const XmlNode* dc = b.child("DeviceChain");
          if (dc) for (auto& k : dc->kids) devices(k.child("Devices"), c.devices, autos, depth + 1);  // MidiToAudioDeviceChain, AudioToAudioDeviceChain...
          if (const XmlNode* mx = b.child("MixerDevice")) {
            c.vol = manual(mx->child("Volume"), 1);
            c.pan = manual(mx->child("Panorama"), 0);
            c.mute = manual(mx->child("Speaker"), 1) == 0;
          }
          if (const XmlNode* bi = b.child("BranchInfo")) c.note = std::clamp(128 - (int)numOf(bi, "ReceivingNote", 92), 0, 127);
          if (const XmlNode* kr = at(&b, {"ZoneSettings", "KeyRange"})) { c.keyLo = (int)numOf(kr, "Min", 0); c.keyHi = (int)numOf(kr, "Max", 127); }
          for (auto& x : c.devices) d.instrument = d.instrument || x.instrument;
          d.chains.push_back(std::move(c));
        }
      }
      out.push_back(std::move(d));
    }
  }

  // ---- clips
  static const char* warpId(int m) { return m == 0 ? "beats" : m == 1 ? "ton" : m == 2 ? "tex" : m == 3 ? "pitch" : "cx"; }
  void clip(const XmlNode& n, bool midi, int scene, std::vector<FClip>& out) {
    FClip c;
    c.midi = midi;
    c.scene = scene;
    c.name = val(&n, "Name");
    c.color = colorOf(&n);
    c.mute = yes(&n, "Disabled");
    const XmlNode* L = n.child("Loop");
    const double ls = numOf(L, "LoopStart", 0), le = numOf(L, "LoopEnd", 4), rel = numOf(L, "StartRelative", 0);
    c.loop = yes(L, "LoopOn");
    if (const XmlNode* env = at(&n, {"Envelopes", "Envelopes"})) clipEnvelopes += env->kids.size();
    if (midi) {
      if (deep)
        if (const XmlNode* kt = at(&n, {"Notes", "KeyTracks"}))
          for (auto& k : kt->kids) {
            const int key = std::clamp((int)numOf(&k, "MidiKey", 60), 0, 127);
            if (const XmlNode* ns = k.child("Notes"))
              for (auto& e : ns->kids) {
                if (e.name != "MidiNoteEvent") continue;
                FNote q;
                q.s = e.num("Time");
                q.l = std::max(1 / 256.0, e.num("Duration", 0.25));
                q.p = key;
                q.v = std::clamp(e.num("Velocity", 100) / 127, 0.0, 1.0);
                q.mute = e.attr("IsEnabled", "true") == "false";
                q.chance = std::clamp(e.num("Probability", 1), 0.0, 1.0);
                c.notes.push_back(q);
              }
          }
      if (deep) if (const XmlNode* pn = at(&n, {"Notes", "PerNoteEventStore", "EventLists"})) mpe += pn->kids.empty() ? 0 : 1;
      std::sort(c.notes.begin(), c.notes.end(), [](const FNote& a, const FNote& b) { return a.s < b.s || (a.s == b.s && a.p < b.p); });
    } else {
      const XmlNode* sr = n.child("SampleRef");
      c.file = sound(sr ? sr->child("FileRef") : nullptr, c.fileName);
      if (c.name.empty()) { c.name = c.fileName; if (const size_t dot = c.name.rfind('.'); dot != std::string::npos && dot > 0) c.name.resize(dot); }
      c.warped = yes(&n, "IsWarped", true);
      c.warpMode = warpId((int)numOf(&n, "WarpMode", 0));
      if (const XmlNode* wm = n.child("WarpMarkers"))
        for (auto& w : wm->kids) if (w.name == "WarpMarker") c.warp.push_back({w.num("SecTime"), w.num("BeatTime")});
      std::sort(c.warp.begin(), c.warp.end(), [](const FWarp& a, const FWarp& b) { return a.beat < b.beat; });
      c.gain = std::clamp(numOf(&n, "SampleVolume", 1), 0.0, 8.0);
      c.pitch = numOf(&n, "PitchCoarse", 0) + numOf(&n, "PitchFine", 0) / 100;
      c.pitchOnly = c.warped && c.warpMode != "pitch";
      if (const XmlNode* F = n.child("Fades")) {
        const double k = c.warped ? 1 : bps;
        c.fi = std::max(0.0, numOf(F, "FadeInLength", 0)) * k;
        c.fo = std::max(0.0, numOf(F, "FadeOutLength", 0)) * k;
        c.fiS = al::FadeS(numOf(F, "FadeInCurveSkew", 0), numOf(F, "FadeInCurveSlope", 0));
        c.foS = al::FadeS(-numOf(F, "FadeOutCurveSkew", 0), numOf(F, "FadeOutCurveSlope", 0));
      }
    }
    // a recording that is not warped keeps its loop and start in seconds
    const double unit = !midi && !c.warped ? bps : 1;
    c.loopA = ls * unit;
    c.loopB = std::max(c.loopA + 1 / 64.0, le * unit);
    if (scene >= 0) {
      c.start = 0;
      c.off = c.loop ? c.loopA + rel * unit : c.loopA;
      c.len = c.loop ? c.loopB - c.loopA : c.loopB - c.loopA;
      if (c.loop) c.off = c.loopA + rel * unit;
    } else {
      c.start = numOf(&n, "CurrentStart", n.num("Time"));
      c.len = numOf(&n, "CurrentEnd", c.start + 4) - c.start;
      c.off = c.loopA + (c.loop ? rel * unit : 0);
    }
    if (c.len < 1 / 64.0) return;
    c.fi = std::min(c.fi, c.len / 2);
    c.fo = std::min(c.fo, c.len / 2);
    out.push_back(std::move(c));
  }
  void clipsOf(const XmlNode* seq, bool midi, std::vector<FClip>& out) {
    if (!seq) return;
    if (const XmlNode* ev = at(seq, {midi ? "ClipTimeable" : "Sample", "ArrangerAutomation", "Events"}))
      for (auto& c : ev->kids) if (c.name == (midi ? "MidiClip" : "AudioClip")) clip(c, midi, -1, out);
    if (const XmlNode* sl = seq->child("ClipSlotList")) {
      int row = 0;
      for (auto& s : sl->kids) {
        if (const XmlNode* v = at(&s, {"ClipSlot", "Value"}))
          for (auto& c : v->kids) if (c.name == "MidiClip" || c.name == "AudioClip") clip(c, c.name == "MidiClip", row, out);
        ++row;
      }
    }
  }

  // Live lets every recording begin and end within 4 ms, so nothing clicks; where two touch it crosses over the 4 ms before the
  // border, and a cut that only parts a recording is not heard
  void edges(std::vector<FClip>& all) {
    const double E = 0.004 * bps;
    const al::FadeS S(0.0, 0.0);
    std::vector<FClip*> q;
    for (auto& c : all) if (!c.midi && c.scene < 0 && !c.file.empty()) q.push_back(&c);
    std::stable_sort(q.begin(), q.end(), [](const FClip* a, const FClip* b) { return a->start < b->start; });
    std::vector<bool> open(q.size() + 1, true);  // before clip i there is an edge
    std::vector<bool> cross(q.size() + 1, false);
    for (size_t i = 1; i < q.size(); ++i) {
      const FClip &a = *q[i - 1], &b = *q[i];
      if (std::fabs(a.start + a.len - b.start) > 1e-4) continue;
      const bool goesOn = a.file == b.file && a.warped == b.warped && a.pitch == b.pitch && a.gain == b.gain && !a.loop && !b.loop &&
                          std::fabs(a.off + a.len - b.off) < 1e-4 && a.warp.size() == b.warp.size() && a.fo <= 0 && b.fi <= 0;
      (goesOn ? open[i] = false : cross[i] = true);
    }
    for (size_t i = 0; i < q.size(); ++i) {
      FClip& c = *q[i];
      const bool in = open[i] && c.fi <= 0, out = (i + 1 == q.size() || open[i + 1]) && c.fo <= 0;
      if (c.len < 2.5 * E) continue;
      if (out) { c.fo = E; c.foS = S; }
      if (in) {
        c.fi = E;
        c.fiS = S;
        if (cross[i] && c.off - (c.loop ? c.loopA : 0) >= E) { c.start -= E; c.off -= E; c.len += E; }
      }
    }
  }

  // ---- a track
  void mixer(const XmlNode* mx, FTrack& t, std::unordered_map<std::string, std::string>& targets) {
    if (!mx) return;
    t.vol = std::clamp(manual(mx->child("Volume"), 1), 0.0, 2.0);
    t.pan = std::clamp(manual(mx->child("Pan"), 0), -1.0, 1.0);
    t.mute = manual(mx->child("Speaker"), 1) == 0;
    auto note = [&](const XmlNode* k, const std::string& target) {
      if (!k) return;
      if (const std::string id = knobId(k); !id.empty()) targets[id] = target;
      inlineAuto(k, target, t.autos);
    };
    note(mx->child("Volume"), "vol");
    note(mx->child("Pan"), "pan");
    note(mx->child("Speaker"), "mute");
    if (const XmlNode* S = mx->child("Sends")) {
      int i = 0;
      for (auto& h : S->kids) {
        const XmlNode* k = h.name == "TrackSendHolder" ? h.child("Send") : nullptr;
        if (!k) continue;
        const double g = manual(k, 0);
        t.sends.push_back(g <= 0.00035 ? 0 : std::min(g, 1.0));
        note(k, "send:" + std::to_string(i));
        ++i;
      }
    }
  }
  void envelopes(const XmlNode& n, const std::unordered_map<std::string, std::string>& targets, std::vector<FAuto>& out) {
    const XmlNode* E = at(&n, {"AutomationEnvelopes", "Envelopes"});
    if (!E) return;
    for (auto& e : E->kids) {
      const std::string id = val(e.child("EnvelopeTarget"), "PointeeId");
      const auto t = targets.find(id);
      const std::string target = t == targets.end() ? id : t->second;
      auto pts = events(at(&e, {"Automation", "Events"}), target);
      if (id.empty() || pts.size() < 2) continue;
      out.push_back({target, std::move(pts), unitOf(target)});
    }
  }
  void track(const XmlNode& n, std::unordered_map<std::string, int>& groupAt, std::vector<std::pair<int, std::string>>& wantsGroup) {
    FTrack t;
    t.kind = n.name == "MidiTrack" ? FTrack::Midi : n.name == "AudioTrack" ? FTrack::Audio : n.name == "GroupTrack" ? FTrack::Group : FTrack::Return;
    t.id = n.attr("Id");
    const XmlNode* nm = n.child("Name");
    t.name = val(nm, "EffectiveName", val(nm, "UserName"));
    t.info = val(nm, "Annotation");
    t.color = colorOf(&n);
    const XmlNode* dc = n.child("DeviceChain");
    std::unordered_map<std::string, std::string> targets;
    mixer(dc ? dc->child("Mixer") : nullptr, t, targets);
    t.solo = false;
    if (dc) devices(at(dc, {"DeviceChain", "Devices"}), t.devices, t.autos);
    if (dc && (t.kind == FTrack::Midi || t.kind == FTrack::Audio)) {
      clipsOf(dc->child("MainSequencer"), t.kind == FTrack::Midi, t.clips);
      edges(t.clips);
      if (const XmlNode* fz = dc->child("FreezeSequencer")) { std::vector<FClip> x; clipsOf(fz, false, x); (void)x; }
    }
    if (yes(&n, "Freeze")) ++frozen;
    if (const XmlNode* tl = at(&n, {"TakeLanes", "TakeLanes"})) takeLanes += tl->kids.size();
    envelopes(n, targets, t.autos);
    const std::string g = val(&n, "TrackGroupId", "-1");
    const int index = (int)P.tracks.size();
    if (g != "-1" && !g.empty()) wantsGroup.push_back({index, g});
    if (t.kind == FTrack::Group) groupAt[t.id] = index;
    P.tracks.push_back(std::move(t));
  }

  bool run(const XmlNode& root, std::string& err) {
    if (root.name != "Ableton") { err = "is not an Ableton Live Set"; return false; }
    P.app = root.attr("Creator", "Ableton Live");
    P.panLaw = 3;
    P.panK = 1.4142135623730951;  // 3 dB up at a side
    const XmlNode* LS = root.child("LiveSet");
    if (!LS) { err = "holds no Live Set (a preset or a clip?)"; return false; }
    const XmlNode* master = LS->child("MainTrack");
    if (!master) master = LS->child("MasterTrack");
    const XmlNode* mchain = master ? (master->child("DeviceChain") ? master->child("DeviceChain") : master->child("MasterChain")) : nullptr;
    const XmlNode* mmix = mchain ? mchain->child("Mixer") : nullptr;
    std::unordered_map<std::string, std::string> mtargets;
    if (mmix) {
      const XmlNode* tp = mmix->child("Tempo");
      P.bpm = std::clamp(manual(tp, 120), 20.0, 999.0);
      if (const std::string id = knobId(tp); !id.empty()) mtargets[id] = "tempo";
      inlineAuto(tp, "tempo", P.masterAutos);
      const XmlNode* ts = mmix->child("TimeSignature");
      const int code = (int)manual(ts, 201);
      P.sigN = std::clamp(code % 99 + 1, 1, 64);
      P.sigD = std::clamp(1 << std::clamp(code / 99, 0, 6), 1, 64);
      if (const std::string id = knobId(ts); !id.empty()) mtargets[id] = "sig";
      inlineAuto(ts, "sig", P.masterAutos);
      P.masterVol = std::clamp(manual(mmix->child("Volume"), 1), 0.0, 2.0);
      if (const std::string id = knobId(mmix->child("Volume")); !id.empty()) mtargets[id] = "vol";
    }
    bps = P.bpm / 60;
    if (mchain) devices(at(mchain, {"DeviceChain", "Devices"}), P.masterDevices, P.masterAutos);
    if (master) envelopes(*master, mtargets, P.masterAutos);
    // tempo and time signature changes
    for (auto it = P.masterAutos.begin(); it != P.masterAutos.end();) {
      if (it->target == "tempo") {
        for (size_t i = 0; i < it->pts.size(); ++i) {
          const FPt& q = it->pts[i];
          const double v = std::clamp(q.v, 20.0, 999.0);
          if (q.b <= 1e-6) { P.bpm = v; continue; }
          const bool jump = i > 0 && std::fabs(it->pts[i - 1].b - q.b) < 1e-9;
          (void)jump;
          P.tempo.push_back({q.b, v, true});
        }
        if (!P.tempo.empty() && std::all_of(P.tempo.begin(), P.tempo.end(), [&](const FTempo& q) { return std::fabs(q.bpm - P.bpm) < 1e-6; })) P.tempo.clear();
        it = P.masterAutos.erase(it);
      } else if (it->target == "sig") {
        for (auto& q : it->pts) {
          const int code = (int)q.v, n = std::clamp(code % 99 + 1, 1, 64), d = std::clamp(1 << std::clamp(code / 99, 0, 6), 1, 64);
          if (q.b <= 1e-6) { P.sigN = n; P.sigD = d; } else P.sigs.push_back({q.b, n, d});
        }
        it = P.masterAutos.erase(it);
      } else ++it;
    }
    bps = P.bpm / 60;

    std::unordered_map<std::string, int> groupAt;
    std::vector<std::pair<int, std::string>> wantsGroup;
    std::vector<const XmlNode*> returns;
    if (const XmlNode* T = LS->child("Tracks"))
      for (auto& n : T->kids) {
        if (n.name == "ReturnTrack") returns.push_back(&n);
        else if (n.name == "MidiTrack" || n.name == "AudioTrack" || n.name == "GroupTrack") track(n, groupAt, wantsGroup);
      }
    for (const char* k : {"SendTracks", "ReturnTracks"})
      if (const XmlNode* T = LS->child(k)) for (auto& n : T->kids) if (n.name == "ReturnTrack") returns.push_back(&n);
    for (const XmlNode* n : returns) track(*n, groupAt, wantsGroup);
    for (auto& [i, g] : wantsGroup) if (auto f = groupAt.find(g); f != groupAt.end() && f->second != i) P.tracks[i].parent = f->second;
    if (P.tracks.empty()) { err = "has no tracks"; return false; }

    if (const XmlNode* L = at(LS, {"Locators", "Locators"}))
      for (auto& l : L->kids) if (l.name == "Locator") P.markers.push_back({std::max(0.0, numOf(&l, "Time", 0)), val(&l, "Name")});
    std::sort(P.markers.begin(), P.markers.end(), [](const FMarker& a, const FMarker& b) { return a.b < b.b; });
    if (const XmlNode* S = LS->child("Scenes"))
      for (auto& s : S->kids) {
        if (s.name != "Scene") continue;
        FScene q;
        q.name = val(&s, "Name", s.attr("Value"));
        if (yes(&s, "IsTempoEnabled")) q.bpm = numOf(&s, "Tempo", 0);
        P.scenes.push_back(q);
      }
    else if (const XmlNode* S2 = LS->child("SceneNames"))
      for (auto& s : S2->kids) P.scenes.push_back({s.attr("Value"), 0});
    // the key: only one somebody chose. A set nobody touched says C Major with its scale mode off.
    if (const XmlNode* k = LS->child("ScaleInformation")) {
      const std::string name = val(k, "Name");
      const int root = (int)numOf(k, "RootNote", 0);
      if (root >= 0 && root < 12 && (yes(LS, "InKey") || root != 0 || name != "Major"))
        for (const ScaleName& n : kLiveScales)
          if (name == n.live) { P.keyRoot = root; P.keyScale = n.song; }
    }
    if (const XmlNode* tr = LS->child("Transport")) {
      P.loopOn = yes(tr, "LoopOn");
      P.loopA = std::max(0.0, numOf(tr, "LoopStart", 0));
      P.loopB = P.loopA + std::max(0.0, numOf(tr, "LoopLength", 0));
    }
    auto many = [](size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); };
    if (clipEnvelopes) P.notes.push_back(many(clipEnvelopes, "clip envelope", "clip envelopes"));
    if (takeLanes) P.notes.push_back(many(takeLanes, "take lane", "take lanes"));
    if (frozen) P.notes.push_back(many(frozen, "frozen track plays its devices again", "frozen tracks play their devices again"));
    if (mpe) P.notes.push_back("Note expression (MPE) of " + many(mpe, "clip", "clips"));
    // a set Fortuan wrote (its tracks still say so, whoever saved it since): level and panning stay Fortuan's own
    for (const FTrack& t : P.tracks)
      if (t.info.find("fortuan:") != std::string::npos) { P.sameLevel = false; P.panLaw = 0; break; }
    return true;
  }
};
}  // namespace

uint32_t abletonColor(int index) { return 0xff000000u | kColors[((index % 70) + 70) % 70]; }

bool isAbletonSet(const std::string& path) { return lower(U(fs::u8path(path).extension())) == ".als"; }

bool abletonXml(const std::string& path, std::string& xml, std::string& err) {
  std::string gz;
  if (!readProject(path, gz, err)) return false;
  if (gz.size() > 5 && gz.compare(0, 5, "<?xml") == 0) { xml = std::move(gz); return true; }  // saved without packing
  if (gz.size() < 18 || (uint8_t)gz[0] != 0x1f || (uint8_t)gz[1] != 0x8b || gz[2] != 8) { err = "is not an Ableton Live Set"; return false; }
  const uint8_t flg = (uint8_t)gz[3];
  size_t p = 10;
  if (flg & 4) { if (p + 2 > gz.size()) { err = "is damaged"; return false; } p += 2 + fm::zip::rd16(gz.data() + p); }
  if (flg & 8) { while (p < gz.size() && gz[p]) p++; p++; }
  if (flg & 16) { while (p < gz.size() && gz[p]) p++; p++; }
  if (flg & 2) p += 2;
  if (p >= gz.size()) { err = "is damaged"; return false; }
  if (!fm::zip::inflateRawAny(std::string_view(gz).substr(p), (size_t)768 << 20, xml)) { err = "is damaged"; return false; }
  return true;
}

bool readAbleton(const std::string& path, Project& out, std::string& err, bool deep) {
  std::string xml;
  if (!abletonXml(path, xml, err)) return false;
  XmlNode root;
  if (!rest::parseXml(xml, root, err)) { err = "is damaged (" + err + ")"; return false; }
  xml.clear();
  xml.shrink_to_fit();
  out = Project();
  out.file = path;
  const fs::path p = fs::u8path(path);
  out.name = U(p.stem());
  out.folder = U(p.parent_path());
  Reader r{out, deep};
  r.folder = p.parent_path();
  r.roots.push_back(r.folder);
  if (lower(U(r.folder.filename())) == "backup") r.roots.push_back(r.folder.parent_path());
  return r.run(root, err);
}

}  // namespace fn::imports
