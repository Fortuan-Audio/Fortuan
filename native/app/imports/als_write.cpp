// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: Ableton Live Set writer (see als_write.h). The names in quotes are the file's own element names; what stands
// in a comment behind a number is what Live shows for it.
#include "imports/als_write.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>

#include "core/safe_text.h"
#include "files/audio.h"
#include "imports/als_read.h"
#include "rest/dawproject.h"  // xmlEsc
#include "sha256.h"
#include "song/tempo.h"
#include "zip.h"

namespace fs = std::filesystem;

namespace fn::imports {
namespace {
const std::string kMark = "Written by Fortuan (", kNoSum(16, '0');
constexpr int kScenes = 8;            // an empty launcher as a new set has it: every track has a slot for each
constexpr double kStart = -63072000;  // where an envelope's first value stands: before any song
constexpr double kSilent = 0.0003162277571;  // the bottom of a fader (-70 dB, Live shows -inf)

std::string U(const fs::path& p) { const auto u = p.u8string(); return std::string(u.begin(), u.end()); }
std::string num(double v) {
  if (!std::isfinite(v)) v = 0;
  char b[400];
  std::snprintf(b, sizeof b, "%.12f", v);
  std::string s = b;
  if (const size_t c = s.find(','); c != std::string::npos) s[c] = '.';  // a computer set to a language with decimal commas
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s == "-0" ? "0" : s;
}
std::string clean(const std::string& s) {  // XML 1.0 has no control characters, not even escaped ones
  std::string o;
  for (char c : utf8::fix(s)) {
    if (c == '\n') o += "&#10;";
    else if ((unsigned char)c >= 32) o += rest::xmlEsc(std::string(1, c));
  }
  return o;
}

struct Sound { double secs = 0, rate = 48000; int64_t bytes = 0, when = 0; std::string rel, abs; };

struct Writer {
  const Project& P;
  std::string x;
  int depth = 0;
  int64_t next = 8;  // numbers of tracks and of everything automation can point at: each one once in the whole set
  double bps = 2;
  song::TempoMap tempo;
  int sig = 201;
  int64_t tempoTarget = 0, sigTarget = 0;

  explicit Writer(const Project& p) : P(p), bps(p.bpm / 60) {
    if (const int c = abletonSig(p.sigN, p.sigD); c >= 0) sig = c;
    std::vector<song::TempoPt> pts;
    for (auto& q : p.tempo) pts.push_back({q.b, q.bpm, q.ramp});
    tempo.set(p.bpm, p.tempoRamp0 && !pts.empty(), pts);
  }

  // ---------------------------------------------------------------- text
  void line(const std::string& s) { x.append((size_t)depth, '\t'); x += s; x += '\n'; }
  template <class F> void in(const char* tag, F f, const std::string& attrs = "") {
    line("<" + std::string(tag) + attrs + ">");
    ++depth;
    f();
    --depth;
    line("</" + std::string(tag) + ">");
  }
  void empty(const char* tag, const std::string& attrs = "") { line("<" + std::string(tag) + attrs + " />"); }
  static std::string at(const char* k, const std::string& v) { return " " + std::string(k) + "=\"" + v + "\""; }
  static std::string id(int64_t n) { return at("Id", std::to_string(n)); }
  void v(const char* tag, const std::string& s) { empty(tag, at("Value", s)); }
  void v(const char* tag, const char* s) { v(tag, std::string(s)); }
  void v(const char* tag, bool b) { v(tag, std::string(b ? "true" : "false")); }
  void v(const char* tag, int n) { v(tag, std::to_string(n)); }
  void v(const char* tag, double n) { v(tag, num(n)); }
  void lom() { v("LomId", 0); }  // Max for Live's number of it
  void loms() { lom(); v("LomIdView", 0); }

  // ---------------------------------------------------------------- knobs
  int64_t target(const char* tag) {
    const int64_t n = next++;
    in(tag, [&] { v("LockEnvelope", 0); }, id(n));
    return n;
  }
  int64_t knob(const char* tag, double value, double lo, double hi) {
    int64_t n = 0;
    in(tag, [&] {
      lom();
      v("Manual", value);
      in("MidiControllerRange", [&] { v("Min", lo); v("Max", hi); });
      n = target("AutomationTarget");
      target("ModulationTarget");
    });
    return n;
  }
  void button(const char* tag, bool on) {
    in(tag, [&] {
      lom();
      v("Manual", on);
      target("AutomationTarget");
      in("MidiCCOnOffThresholds", [&] { v("Min", 64); v("Max", 127); });
    });
  }
  int64_t choice(const char* tag, int value) {
    int64_t n = 0;
    in(tag, [&] { lom(); v("Manual", value); n = target("AutomationTarget"); });
    return n;
  }

  // ---------------------------------------------------------------- blocks that come more than once
  void moves() { in("AutomationTransformViewState", [&] { v("IsTransformPending", false); empty("TimeAndValueTransforms"); }); }
  void grid(const char* tag, int pixels, bool snap) {
    in(tag, [&] {
      v("FixedNumerator", 1);
      v("FixedDenominator", 16);
      v("GridIntervalPixel", pixels);
      v("Ntoles", 2);
      v("SnapToGrid", snap);
      v("Fixed", false);
    });
  }
  static std::string liveScale(const std::string& s) {  // Live's name of the song's scale
    if (s == "blues") return "Minor Blues";
    if (s == "minor chord") return "Minor";
    static const char* const N[] = {"Major", "Minor", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Locrian",
                                    "Harmonic Minor", "Melodic Minor", "Major Pentatonic", "Minor Pentatonic", "Whole Tone"};
    for (const char* n : N) {
      std::string low = n;
      for (char& c : low) c = (char)std::tolower((unsigned char)c);
      if (low == s) return n;
    }
    return "Major";
  }
  void scale() { in("ScaleInformation", [&] { v("RootNote", std::max(0, P.keyRoot)); v("Name", P.keyRoot >= 0 ? liveScale(P.keyScale) : "Major"); }); }
  void follow(int jump) {  // what a scene or a clip does when it is over: nothing
    in("FollowAction", [&] {
      v("FollowTime", 4);
      v("IsLinked", true);
      v("LoopIterations", 1);
      v("FollowActionA", 4);
      v("FollowActionB", 0);
      v("FollowChanceA", 100);
      v("FollowChanceB", 0);
      v("JumpIndexA", jump);
      v("JumpIndexB", jump);
      v("FollowActionEnabled", false);
    });
  }
  // the head of everything that stands in a device chain: the mixer, a sequencer
  void deviceHead(bool envelopes = false) {
    loms();
    v("IsExpanded", true);
    button("On", true);
    v("ModulationSourceCount", 0);
    empty("ParametersListWrapper", at("LomId", "0"));
    empty("Pointee", id(next++));
    v("LastSelectedTimeableIndex", envelopes ? 2 : 0);
    v("LastSelectedClipEnvelopeIndex", 0);
    in("LastPresetRef", [&] { empty("Value"); });
    empty("LockedScripts");
    v("IsFolded", false);
    v("ShouldShowPresetName", false);
    v("UserName", "");
    v("Annotation", "");
    in("SourceContext", [&] { empty("Value"); });
  }
  void trackHead(const std::string& name, const std::string& info, int color, int64_t group, bool unfolded, const std::function<void()>& envelopes = nullptr) {
    loms();
    v("IsContentSelectedInDocument", false);
    v("PreferredContentViewMode", 0);
    in("TrackDelay", [&] { v("Value", 0); v("IsValueSampleBased", false); });
    const bool own = color >= 0 && !name.empty() && group >= -1;
    in("Name", [&] {
      v("EffectiveName", clean(name));
      v("UserName", own ? clean(name) : std::string());
      v("Annotation", clean(info));
      v("MemorizedFirstClipName", "");
    });
    v("Color", color);
    in("AutomationEnvelopes", [&] { if (envelopes) in("Envelopes", envelopes); else empty("Envelopes"); });
    v("TrackGroupId", std::to_string(std::max<int64_t>(-1, group)));
    v("TrackUnfolded", unfolded);
    empty("DevicesListWrapper", at("LomId", "0"));
    empty("ClipSlotsListWrapper", at("LomId", "0"));
    v("ViewData", "{}");
    in("TakeLanes", [&] { empty("TakeLanes"); v("AreTakeLanesFolded", true); });
    v("LinkedTrackGroupId", -1);
  }
  void route(const char* tag, const char* target, const char* upper, const char* lower) {
    in(tag, [&] { v("Target", target); v("UpperDisplayString", upper); v("LowerDisplayString", lower); });
  }
  enum Out { ToMaster, ToGroup, ToSpeakers };
  void chainHead(bool audio, Out out) {
    in("AutomationLanes", [&] {
      in("AutomationLanes", [&] {
        in("AutomationLane", [&] {
          v("SelectedDevice", 0);
          v("SelectedEnvelope", 0);
          v("IsContentSelectedInDocument", false);
          v("LaneHeight", 68);
        }, id(0));
      });
      v("AreAdditionalAutomationLanesFolded", false);
    });
    in("ClipEnvelopeChooserViewState", [&] { v("SelectedDevice", 0); v("SelectedEnvelope", 0); v("PreferModulationVisible", false); });
    if (audio) route("AudioInputRouting", "AudioIn/External/M0", "Ext. In", "1"); else route("AudioInputRouting", "AudioIn/External/S0", "Ext. In", "1/2");
    route("MidiInputRouting", "MidiIn/External.All/-1", "Ext: All Ins", "");
    if (out == ToSpeakers) route("AudioOutputRouting", "AudioOut/External/S0", "Ext. Out", "1/2");
    else if (out == ToGroup) route("AudioOutputRouting", "AudioOut/GroupTrack", "Group", "");
    else route("AudioOutputRouting", "AudioOut/Master", "Master", "");
    route("MidiOutputRouting", "MidiOut/None", "None", "");
  }
  void mixer(double vol, double pan, bool mute, bool master = false) {
    in("Mixer", [&] {
      deviceHead();
      empty("Sends");  // (one for each return of the set: there are none)
      button("Speaker", !mute);
      v("SoloSink", false);
      v("PanMode", 0);
      knob("Pan", std::clamp(pan, -1.0, 1.0), -1, 1);
      knob("SplitStereoPanL", -1, -1, 1);
      knob("SplitStereoPanR", 1, -1, 1);
      knob("Volume", std::clamp(vol, kSilent, 1.99526238), kSilent, 1.99526238);
      v("ViewStateSesstionTrackWidth", 93);  // (Live spells it so)
      choice("CrossFadeState", 1);
      empty("SendsListWrapper", at("LomId", "0"));
      if (!master) return;
      tempoTarget = knob("Tempo", std::clamp(P.bpm, 20.0, 999.0), 60, 200);
      sigTarget = choice("TimeSignature", sig);
      knob("GlobalGrooveAmount", 100, 0, 131.25);
      knob("CrossFade", 0, -1, 1);
      v("TempoAutomationViewBottom", 60);
      v("TempoAutomationViewTop", 200);
    });
  }
  void innerChain() { in("DeviceChain", [&] { empty("Devices"); empty("SignalModulations"); }); }
  void slots(bool some) {
    if (!some) return empty("ClipSlotList");
    in("ClipSlotList", [&] {
      for (int i = 0; i < kScenes; ++i)
        in("ClipSlot", [&] { lom(); in("ClipSlot", [&] { empty("Value"); }); v("HasStop", true); v("NeedRefreeze", true); }, id(i));
    });
  }
  void events(const std::function<void()>& clips) {
    in("ArrangerAutomation", [&] { if (clips) in("Events", clips); else empty("Events"); moves(); });
  }
  void recorder() { in("Recorder", [&] { v("IsArmed", false); v("TakeCounter", 1); }); }
  void audioSequencer(const char* tag, int monitor, bool some, const std::function<void()>& clips, const std::string& attrs = "") {
    in(tag, [&] {
      deviceHead();
      slots(some);
      v("MonitoringEnum", monitor);
      in("Sample", [&] { events(clips); });
      for (const char* t : {"VolumeModulationTarget", "TranspositionModulationTarget", "GrainSizeModulationTarget", "FluxModulationTarget", "SampleOffsetModulationTarget"}) target(t);
      v("PitchViewScrollPosition", -1073741824);
      v("SampleOffsetModulationScrollPosition", -1073741824);
      recorder();
    }, attrs);
  }
  void midiSequencer(const std::function<void()>& clips) {
    in("MainSequencer", [&] {
      deviceHead();
      slots(true);
      v("MonitoringEnum", 1);
      in("ClipTimeable", [&] { events(clips); });
      recorder();
      in("MidiControllers", [&] { for (int i = 0; i < 131; ++i) target(("ControllerTargets." + std::to_string(i)).c_str()); });
    });
  }

  // ---------------------------------------------------------------- clips
  void clipHead(const FClip& c, int color, double a, double b, double unit) {  // a..b: the part of its content that plays, in the clip's own unit
    loms();
    v("CurrentStart", c.start);
    v("CurrentEnd", c.start + c.len);
    in("Loop", [&] {
      v("LoopStart", a);
      v("LoopEnd", b);
      v("StartRelative", 0);
      v("LoopOn", false);
      v("OutMarker", b);
      v("HiddenLoopStart", std::min(0.0, a));
      v("HiddenLoopEnd", std::max(b, unit));
    });
    v("Name", clean(c.name));
    v("Annotation", "");
    v("Color", c.color ? abletonColorIndex(c.color) : color);
    v("LaunchMode", 0);
    v("LaunchQuantisation", 0);
    in("TimeSignature", [&] {
      in("TimeSignatures", [&] {
        in("RemoteableTimeSignature", [&] { v("Numerator", sig % 99 + 1); v("Denominator", 1 << (sig / 99)); v("Time", 0); }, id(0));
      });
    });
    in("Envelopes", [&] { empty("Envelopes"); });
    in("ScrollerTimePreserver", [&] { v("LeftTime", a); v("RightTime", b); });
    in("TimeSelection", [&] { v("AnchorTime", a); v("OtherTime", a); });
    v("Legato", false);
    v("Ram", false);
    in("GrooveSettings", [&] { v("GrooveId", -1); });
    v("Disabled", c.mute);
    v("VelocityAmount", 0);
    follow(0);
    grid("Grid", 20, true);
    v("FreezeStart", 0);
    v("FreezeEnd", 0);
    v("IsWarped", c.midi || c.warped);
    v("TakeId", 1);
  }
  void midiClip(const FClip& c, int n, int color) {
    // one row for each key, and in it no note over another one: Live has one note of a key at a time
    std::map<int, std::vector<FNote>> keys;
    for (const FNote& q : c.notes) if (q.p >= 0 && q.p <= 127 && q.l > 0) keys[q.p].push_back(q);
    for (auto& [key, L] : keys) {
      std::stable_sort(L.begin(), L.end(), [](const FNote& a, const FNote& b) { return a.s < b.s || (a.s == b.s && a.l > b.l); });
      std::vector<FNote> out;
      for (const FNote& q : L) {
        if (!out.empty()) {
          if (q.s - out.back().s < 1e-4) continue;
          out.back().l = std::min(out.back().l, q.s - out.back().s);
        }
        out.push_back(q);
      }
      L = std::move(out);
    }
    in("MidiClip", [&] {
      clipHead(c, color, c.off, c.off + c.len, 0);
      in("Notes", [&] {
        int note = 1;
        if (keys.empty()) empty("KeyTracks");
        else in("KeyTracks", [&] {
          int k = 0;
          for (auto& [key, L] : keys)
            in("KeyTrack", [&] {
              in("Notes", [&] {
                for (const FNote& q : L)
                  empty("MidiNoteEvent", at("Time", num(q.s)) + at("Duration", num(q.l)) + at("Velocity", num(std::clamp(std::round(q.v * 127 * 1e4) / 1e4, 1.0, 127.0))) + at("VelocityDeviation", "0") +
                                             at("OffVelocity", "64") + at("Probability", num(std::clamp(q.chance, 0.0, 1.0))) + at("IsEnabled", q.mute ? "false" : "true") + at("NoteId", std::to_string(note++)));
              });
              v("MidiKey", key);
            }, id(k++));
        });
        in("PerNoteEventStore", [&] { empty("EventLists"); });
        in("NoteIdGenerator", [&] { v("NextId", note); });
      });
      v("BankSelectCoarse", -1);
      v("BankSelectFine", -1);
      v("ProgramChange", -1);
      v("NoteEditorFoldInZoom", -1);
      v("NoteEditorFoldInScroll", 0);
      v("NoteEditorFoldOutZoom", 847);
      v("NoteEditorFoldOutScroll", -364);
      v("NoteEditorFoldScaleZoom", -1);
      v("NoteEditorFoldScaleScroll", 0);
      scale();
      v("IsInKey", false);
      v("NoteSpellingPreference", 3);
      v("PreferFlatRootNote", false);
      grid("ExpressionGrid", 20, false);
    }, id(n) + at("Time", num(c.start)));
  }
  static int warpMode(const std::string& m) { return m == "beats" ? 0 : m == "ton" ? 1 : m == "tex" ? 2 : m == "pitch" ? 3 : 4; }  // Beats Tones Texture Re-Pitch Complex
  void audioClip(FClip c, const Sound& f, int n, int color) {
    // a clip that is not warped counts its content and its fades in seconds, another one in beats
    std::vector<FWarp> w;
    if (c.warped) w = c.warp;
    std::sort(w.begin(), w.end(), [](const FWarp& a, const FWarp& b) { return a.beat < b.beat; });
    w.erase(std::unique(w.begin(), w.end(), [](const FWarp& a, const FWarp& b) { return b.beat - a.beat < 1e-6 || b.sec - a.sec < 1e-6; }), w.end());
    if (w.size() < 2) w = {{0, 0}};
    const double slope = w.size() > 1 ? (w.back().sec - w[w.size() - 2].sec) / (w.back().beat - w[w.size() - 2].beat) : 1 / bps;
    w.push_back({w.back().sec + slope / 32, w.back().beat + 1 / 32.0});  // the last pair only says how fast it goes on
    const double k = c.warped ? 1 : 1 / bps, whole = c.warped ? w.back().beat + (f.secs - w.back().sec) / slope : f.secs;
    const double a = std::max(0.0, c.off * k);
    double len = c.len;
    if (!c.warped) {  // the seconds it plays, through every tempo change, and not past the end of its recording
      len = tempo.span(c.start, c.start + c.len);
      if (a + len > f.secs + 1e-6) {
        len = std::max(1e-3, f.secs - a);
        c.len = tempo.beatOf(tempo.secOf(c.start) + len) - c.start;
      }
    }
    in("AudioClip", [&] {
      clipHead(c, color, a, a + len, whole);
      in("SampleRef", [&] {
        in("FileRef", [&] {
          v("RelativePathType", 1);  // from the set's own folder
          v("RelativePath", clean(f.rel));
          v("Path", clean(f.abs));
          v("Type", 1);
          v("LivePackName", "");
          v("LivePackId", "");
          v("OriginalFileSize", std::to_string(f.bytes));
          v("OriginalCrc", 0);
        });
        v("LastModDate", std::to_string(f.when));
        empty("SourceContext");
        v("SampleUsageHint", 0);
        v("DefaultDuration", std::to_string((int64_t)std::llround(f.secs * f.rate)));
        v("DefaultSampleRate", std::to_string((int64_t)std::llround(f.rate)));
      });
      in("Onsets", [&] { empty("UserOnsets"); v("HasUserOnsets", false); });
      v("WarpMode", c.warped ? warpMode(c.warpMode) : 0);
      v("GranularityTones", 30);
      v("GranularityTexture", 65);
      v("FluctuationTexture", 25);
      v("TransientResolution", 6);
      v("TransientLoopMode", 2);
      v("TransientEnvelope", 100);
      v("ComplexProFormants", 100);
      v("ComplexProEnvelope", 128);
      v("Sync", true);
      v("HiQ", true);
      v("Fade", true);
      in("Fades", [&] {
        v("FadeInLength", std::max(0.0, c.fi) * k);
        v("FadeOutLength", std::max(0.0, c.fo) * k);
        v("ClipFadesAreInitialized", true);
        v("CrossfadeInState", 0);
        v("FadeInCurveSkew", 0);
        v("FadeInCurveSlope", 0);
        v("FadeOutCurveSkew", 0);
        v("FadeOutCurveSlope", 0);
        v("IsDefaultFadeIn", c.fi <= 0);
        v("IsDefaultFadeOut", c.fo <= 0);
      });
      const double p = std::clamp(c.pitch, -48.0, 48.0), semi = std::round(p);
      v("PitchCoarse", semi);
      v("PitchFine", std::round((p - semi) * 100));
      v("SampleVolume", std::clamp(c.gain, kSilent, 15.8489319));
      v("MarkerDensity", 2);
      v("AutoWarpTolerance", 4);
      in("WarpMarkers", [&] { for (size_t i = 0; i < w.size(); ++i) empty("WarpMarker", id((int64_t)i) + at("SecTime", num(w[i].sec)) + at("BeatTime", num(w[i].beat))); });
      empty("SavedWarpMarkersForStretched");
      v("MarkersGenerated", true);
      v("IsSongTempoMaster", false);
    }, id(n) + at("Time", num(c.start)));
  }

  // in time order, and none over another one: the later clip cuts the one before, as it does in Live
  static std::vector<FClip> inOrder(const std::vector<FClip>& L, bool midi) {
    std::vector<FClip> v;
    for (const FClip& c : L) if (c.scene < 0 && c.midi == midi && c.len > 1e-4 && c.start >= 0) v.push_back(c);
    std::stable_sort(v.begin(), v.end(), [](const FClip& a, const FClip& b) { return a.start < b.start; });
    std::vector<FClip> out;
    for (const FClip& c : v) {
      while (!out.empty() && c.start - out.back().start < 1e-4) out.pop_back();
      if (!out.empty() && out.back().start + out.back().len > c.start) {
        out.back().len = c.start - out.back().start;
        out.back().fo = 0;
        out.back().fi = std::min(out.back().fi, out.back().len);
      }
      out.push_back(c);
    }
    return out;
  }

  // ---------------------------------------------------------------- tracks
  void track(const FTrack& t, int64_t number, int64_t group, const std::map<std::string, Sound>& sounds) {
    const bool midi = t.kind == FTrack::Midi;
    const int color = abletonColorIndex(t.color ? t.color : 0xff5480E4);  // colour: Live's own, for a track without one
    if (t.kind == FTrack::Group) {
      in("GroupTrack", [&] {
        trackHead(t.name, t.info, color, group, true);
        in("Slots", [&] { for (int i = 0; i < kScenes; ++i) in("GroupTrackSlot", [&] { lom(); }, id(i)); });
        in("DeviceChain", [&] {
          chainHead(false, group >= 0 ? ToGroup : ToMaster);
          mixer(t.vol, t.pan, t.mute);
          innerChain();
          audioSequencer("FreezeSequencer", 1, false, nullptr);
        });
      }, id(number));
      return;
    }
    const std::vector<FClip> clips = inOrder(t.clips, midi);
    std::function<void()> all;
    if (!clips.empty()) all = [&] {
      int n = 0;
      for (const FClip& c : clips) if (midi) midiClip(c, n++, color); else audioClip(c, sounds.at(c.file), n++, color);
    };
    in(midi ? "MidiTrack" : "AudioTrack", [&] {
      trackHead(t.name, t.info, color, group, true);
      v("SavedPlayingSlot", -1);
      v("SavedPlayingOffset", 0);
      v("Freeze", false);
      v("VelocityDetail", 0);
      v("NeedArrangerRefreeze", true);
      v("PostProcessFreezeClips", 0);
      in("DeviceChain", [&] {
        chainHead(!midi, group >= 0 ? ToGroup : ToMaster);
        mixer(t.vol, t.pan, t.mute);
        if (midi) midiSequencer(all); else audioSequencer("MainSequencer", 2, true, all);
        audioSequencer("FreezeSequencer", 1, true, nullptr);
        innerChain();
      });
      if (midi) { v("ReWireSlaveMidiTargetId", 0); v("PitchbendRange", 96); }
    }, id(number));
  }
  void envelope(int n, int64_t target, const std::function<void()>& ev) {
    in("AutomationEnvelope", [&] {
      in("EnvelopeTarget", [&] { v("PointeeId", std::to_string(target)); });
      in("Automation", [&] { in("Events", ev); moves(); });
    }, id(n));
  }
  void master() {
    // its knobs come after the envelopes that point at them: written first, into a text of their own
    std::string keep;
    std::swap(keep, x);
    ++depth;
    ++depth;
    mixer(std::clamp(P.masterVol, 0.0, 1.99526238), 0, false, true);
    --depth;
    --depth;
    std::string mix;
    std::swap(mix, x);
    std::swap(keep, x);
    in("MasterTrack", [&] {
      trackHead("Master", "", 8, -2, false, [&] {
        envelope(0, sigTarget, [&] {
          int n = 0;
          empty("EnumEvent", id(n++) + at("Time", num(kStart)) + at("Value", std::to_string(sig)));
          for (auto& q : P.sigs) if (const int c = abletonSig(q.n, q.d); c >= 0 && q.b > 0) empty("EnumEvent", id(n++) + at("Time", num(q.b)) + at("Value", std::to_string(c)));
        });
        envelope(1, tempoTarget, [&] {
          int n = 0;
          auto dot = [&](double b, double bpm) { empty("FloatEvent", id(n++) + at("Time", num(b)) + at("Value", num(std::clamp(bpm, 20.0, 999.0)))); };
          dot(kStart, P.bpm);
          double was = P.bpm;
          bool ramp = P.tempoRamp0 && !P.tempo.empty();
          if (ramp) dot(0, P.bpm);
          for (auto& q : P.tempo) {
            if (!ramp) dot(q.b, was);  // it stays until here, and jumps
            if (ramp || std::fabs(q.bpm - was) > 1e-9) dot(q.b, q.bpm);
            was = q.bpm;
            ramp = q.ramp;
          }
        });
      });
      in("DeviceChain", [&] {
        chainHead(false, ToSpeakers);
        x += mix;
        in("FreezeSequencer", [&] { audioSequencer("AudioSequencer", 1, false, nullptr, id(0)); });
        innerChain();
      });
    });
    in("PreHearTrack", [&] {
      trackHead("Master", "", -1, -2, false);
      in("DeviceChain", [&] {
        chainHead(false, ToSpeakers);
        mixer(0.501187, 0, false);  // -6 dB: how loud the browser plays a sound
        innerChain();
      });
    });
  }

  // ---------------------------------------------------------------- the set
  std::string run(const std::map<std::string, Sound>& sounds, AlsNotes* notes) {
    // a group, then what is in it: Live reads the tracks from top to bottom
    std::vector<int> order;
    std::vector<char> done(P.tracks.size(), 0);
    std::function<void(int)> put = [&](int i) {
      if (done[(size_t)i]) return;
      done[(size_t)i] = 1;
      order.push_back(i);
      if (P.tracks[(size_t)i].kind == FTrack::Group) for (size_t k = 0; k < P.tracks.size(); ++k) if (P.tracks[k].parent == i) put((int)k);
    };
    auto parent = [&](int i) { const int g = P.tracks[(size_t)i].parent; return g >= 0 && g < (int)P.tracks.size() && g != i && P.tracks[(size_t)g].kind == FTrack::Group ? g : -1; };
    for (int i = 0; i < (int)P.tracks.size(); ++i) if (parent(i) < 0) put(i);
    std::vector<int64_t> ids(P.tracks.size(), -1);
    for (int i : order) ids[(size_t)i] = next++;
    if (notes) notes->trackIds = ids;

    depth = 2;
    in("Tracks", [&] { for (int i : order) { const int g = parent(i); track(P.tracks[(size_t)i], ids[(size_t)i], g < 0 ? -1 : ids[(size_t)g], sounds); } });
    master();
    empty("SendsPre");
    in("Scenes", [&] {
      for (int i = 0; i < kScenes; ++i)
        in("Scene", [&] {
          follow(1);
          v("Name", "");
          v("Annotation", "");
          v("Color", -1);
          v("Tempo", 120);
          v("IsTempoEnabled", false);
          v("TimeSignatureId", 201);
          v("IsTimeSignatureEnabled", false);
          lom();
          empty("ClipSlotsListWrapper", at("LomId", "0"));
        }, id(i));
    });
    in("Transport", [&] {
      v("PhaseNudgeTempo", 10);
      v("LoopOn", P.loopOn && P.loopB > P.loopA);
      v("LoopStart", std::max(0.0, P.loopA));
      v("LoopLength", P.loopB > P.loopA ? P.loopB - P.loopA : 16);
      v("LoopIsSongStart", false);
      v("CurrentTime", 0);
      v("PunchIn", false);
      v("PunchOut", false);
      v("MetronomeTickDuration", 0);
      v("DrawMode", false);
    });
    in("SongMasterValues", [&] { empty("SessionScrollerPos", at("X", "0") + at("Y", "0")); });
    empty("SignalModulations");
    v("GlobalQuantisation", 4);  // 1 bar
    v("AutoQuantisation", 0);
    grid("Grid", 20, true);
    scale();
    v("InKey", false);
    v("SmpteFormat", 0);
    in("TimeSelection", [&] { v("AnchorTime", 0); v("OtherTime", 0); });
    in("SequencerNavigator", [&] {
      in("BeatTimeHelper", [&] { v("CurrentZoom", 0.25); });
      empty("ScrollerPos", at("X", "0") + at("Y", "0"));
      empty("ClientSize", at("X", "1142") + at("Y", "662"));
    });
    v("ViewStateExtendedClipProperties", false);
    v("IsContentSplitterOpen", true);
    v("IsExpressionSplitterOpen", true);
    auto lane = [&](int n, int type, int size, bool folded) { in("ExpressionLane", [&] { v("Type", type); v("Size", size); v("IsMinimized", folded); }, id(n)); };
    in("ExpressionLanes", [&] { for (int i = 0; i < 4; ++i) lane(i, i, 41, i > 1); });
    in("ContentLanes", [&] { lane(0, 4, 41, false); lane(1, 5, 25, true); });
    v("ViewStateFxSlotCount", 4);
    v("ViewStateSessionMixerHeight", 120);
    in("Locators", [&] {
      if (P.markers.empty()) return empty("Locators");
      in("Locators", [&] {
        int n = 0;
        for (auto& m : P.markers) in("Locator", [&] { lom(); v("Time", std::max(0.0, m.b)); v("Name", clean(m.name)); v("Annotation", ""); v("IsSongStart", false); }, id(n++));
      });
    });
    empty("DetailClipKeyMidis");
    for (const char* t : {"TracksListWrapper", "VisibleTracksListWrapper", "ReturnTracksListWrapper", "ScenesListWrapper", "CuePointsListWrapper"}) empty(t, at("LomId", "0"));
    v("ChooserBar", 0);
    v("Annotation", kMark + kNoSum + ")");
    v("SoloOrPflSavedValue", true);
    v("SoloInPlace", true);
    v("CrossfadeCurve", 2);
    v("LatencyCompensation", 2);
    v("HighlightedTrackIndex", 0);
    in("GroovePool", [&] { lom(); empty("Grooves"); });
    v("AutomationMode", false);
    v("SnapAutomationToGrid", true);
    v("ArrangementOverdub", false);
    v("ColorSequenceIndex", 0);
    in("AutoColorPickerForPlayerAndGroupTracks", [&] { v("NextColorIndex", 1); });
    in("AutoColorPickerForReturnAndMasterTracks", [&] { v("NextColorIndex", 10); });
    v("ViewData", "{}");
    v("MidiFoldIn", false);
    v("MidiFoldMode", 0);
    v("MultiClipFocusMode", false);
    v("MultiClipLoopBarHeight", 0);
    v("MidiPrelisten", false);
    empty("LinkedTrackGroups");
    v("AccidentalSpellingPreference", 3);
    v("PreferFlatRootNote", false);
    v("UseWarperLegacyHiQMode", false);
    const std::string none = "-2147483648";
    empty("VideoWindowRect", at("Top", none) + at("Left", none) + at("Bottom", none) + at("Right", none));
    v("ShowVideoWindow", true);
    v("TrackHeaderWidth", 93);
    v("ViewStateArrangerHasDetail", false);
    v("ViewStateSessionHasDetail", false);
    v("ViewStateDetailIsSample", false);
    in("ViewStates", [&] {
      for (auto& [k, on] : std::initializer_list<std::pair<const char*, int>>{{"SessionIO", 1}, {"SessionSends", 1}, {"SessionReturns", 1}, {"SessionMixer", 1}, {"SessionTrackDelay", 0}, {"SessionCrossFade", 0},
                           {"SessionShowOverView", 0}, {"ArrangerIO", 1}, {"ArrangerReturns", 1}, {"ArrangerMixer", 1}, {"ArrangerTrackDelay", 0}, {"ArrangerShowOverView", 1}}) v(k, on);
    });
    std::string body;
    std::swap(body, x);
    depth = 2;
    v("NextPointeeId", std::to_string(next + 1000));
    v("OverwriteProtectionNumber", 2816);
    lom();
    v("LomIdView", 0);
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           "<Ableton MajorVersion=\"5\" MinorVersion=\"11.0_433\" Creator=\"Ableton Live 11.0\" Revision=\"9dc150af94686f816d2cf27815fcf2907d4b86f8\">\n"
           "\t<LiveSet>\n" + x + body + "\t</LiveSet>\n</Ableton>\n";
  }
};
}  // namespace

int abletonSig(int n, int d) {
  int e = 0;
  while (e < 5 && (1 << e) < d) ++e;
  return n < 1 || n > 99 || (1 << e) != d || e > 4 ? -1 : n - 1 + 99 * e;
}

int abletonColorIndex(uint32_t argb) {
  int best = 0;
  double least = 1e18;
  for (int i = 0; i < 70; ++i) {
    const uint32_t c = abletonColor(i);
    const double r = (double)((argb >> 16) & 255) - (double)((c >> 16) & 255), g = (double)((argb >> 8) & 255) - (double)((c >> 8) & 255), b = (double)(argb & 255) - (double)(c & 255);
    const double d = 2 * r * r + 4 * g * g + 3 * b * b;  // as the eye weighs them
    if (d < least) { least = d; best = i; }
  }
  return best;
}

std::string abletonText(const Project& p, const std::string& folder, AlsNotes* notes) {
  Project q = p;
  if (q.masterVol <= 0) q.masterVol = kSilent;
  std::map<std::string, Sound> sounds;
  const fs::path home = fs::absolute(fs::u8path(folder.empty() ? "." : folder)).lexically_normal();
  for (FTrack& t : q.tracks)
    for (auto c = t.clips.begin(); c != t.clips.end();) {
      if (c->midi || c->scene >= 0) { ++c; continue; }
      auto s = sounds.find(c->file);
      if (s == sounds.end()) {
        Sound f;
        files::WavInfo w;
        std::error_code ec;
        const fs::path file = fs::absolute(fs::u8path(c->file), ec).lexically_normal();
        if (!c->file.empty() && files::wavInfo(c->file, w)) {
          f.secs = w.secs;
          f.rate = w.rate;
          f.bytes = (int64_t)fs::file_size(file, ec);
          const auto when = fs::last_write_time(file, ec);
          if (!ec) f.when = std::chrono::duration_cast<std::chrono::seconds>(when - fs::file_time_type::clock::now() + std::chrono::system_clock::now().time_since_epoch()).count();
          const auto rel = file.lexically_relative(home).generic_u8string(), abs = file.generic_u8string();
          f.rel.assign(rel.begin(), rel.end());
          f.abs.assign(abs.begin(), abs.end());
          if (f.rel.empty()) f.rel = f.abs;  // (on another drive)
        }
        s = sounds.emplace(c->file, f).first;
      }
      if (s->second.secs <= 0) {
        if (notes) notes->left.push_back(!c->fileName.empty() ? c->fileName : c->name);
        c = t.clips.erase(c);
      } else ++c;
    }
  return Writer(q).run(sounds, notes);
}

std::string abletonFile(const Project& p, const std::string& folder, AlsNotes* notes) {
  std::string text = abletonText(p, folder, notes), body, z("\x1f\x8b\x08\0\0\0\0\0\0\xff", 10);  // gzip
  if (const size_t at = text.find(kMark); at != std::string::npos) text.replace(at + kMark.size(), kNoSum.size(), fm::Sha256::hex(text).substr(0, kNoSum.size()));
  if (!fm::zip::deflateRaw(text, body)) return "";
  z += body;
  auto put = [&](uint32_t n) { for (int i = 0; i < 4; ++i) z.push_back((char)(n >> (8 * i))); };
  put(fm::zip::crc32(text.data(), text.size()));
  put((uint32_t)text.size());
  return z;
}
bool asWeWroteIt(std::string xml) {
  const size_t at = xml.find(kMark);
  if (at == std::string::npos || at + kMark.size() + kNoSum.size() > xml.size()) return false;
  const std::string sum = xml.substr(at + kMark.size(), kNoSum.size());
  xml.replace(at + kMark.size(), kNoSum.size(), kNoSum);
  return fm::Sha256::hex(xml).substr(0, kNoSum.size()) == sum;
}

bool writeAbleton(const Project& p, const std::string& path, std::string& err, AlsNotes* notes) {
  std::error_code ec;
  const fs::path to = fs::u8path(path), part = fs::u8path(path + ".part");
  if (fs::exists(to, ec)) { err = "is there already"; return false; }
  const std::string z = abletonFile(p, U(to.parent_path()), notes);
  if (z.empty()) { err = "cannot be packed"; return false; }
  {
    std::ofstream o(part, std::ios::binary);
    o.write(z.data(), (std::streamsize)z.size());
    o.close();
    if (!o) { fs::remove(part, ec); err = "cannot be written"; return false; }
  }
  // a hard link fails where a file is; a disk that has none gets a rename after one more look
  fs::create_hard_link(part, to, ec);
  if (!ec) { fs::remove(part, ec); return true; }
  if (fs::exists(to, ec)) { fs::remove(part, ec); err = "is there already"; return false; }
  fs::rename(part, to, ec);
  if (ec) { fs::remove(part, ec); err = "cannot be written"; return false; }
  return true;
}

}  // namespace fn::imports
