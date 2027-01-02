// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: songs of other apps (Ilja, 26 Dec 2026). Every app's file is read into ONE neutral project (this file),
// and one builder turns that into a Fortuan song. A new app needs only a reader; a device of another app needs only a rule
// in translate.cpp. Nothing here knows Fortuan's song or one app's file.
//
//   file of another app --reader (als_read.cpp, ...)--> Project --build.cpp--> song value + sounds + Report
//
// Units: times in beats (quarter notes), levels as gains (1 = 0 dB), pan -1 .. 1, sounds as paths on this computer.
// A device keeps every number and text its file holds, under the names the file uses, so a rule reads what it needs and
// the rest is still there for a later, better rule.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "../../dsp/al_fade.h"

namespace fn::imports {

struct FPt { double b = 0, v = 0; bool hold = false; };  // v in the unit the file keeps for that knob

struct FNote {
  double s = 0, l = 0.25;  // beats inside the clip's content
  int p = 60;
  double v = 0.8;          // 0 .. 1
  bool mute = false;
  double chance = 1;       // 0 .. 1
  std::vector<FPt> slide, press, timbre;  // while it sounds, b from its start: semitones, 0 .. 1, 0 .. 1
};

struct FWarp { double sec = 0, beat = 0; };  // this second of the recording lies on this beat of the clip's content

struct FClip {
  std::string name;
  uint32_t color = 0;        // 0xAARRGGBB, 0 = the track's
  bool mute = false;
  double start = 0, len = 0; // in the song (a launcher clip: start 0)
  double off = 0;            // the content beat that plays at its start
  bool loop = false;         // the content from loopA to loopB goes round until the clip ends
  double loopA = 0, loopB = 0;
  int scene = -1;            // a clip of the launcher: its row; -1 = it lies in the arrangement
  bool midi = true;
  std::vector<FNote> notes;
  std::map<std::string, std::vector<FPt>> ccs;  // controllers beside the notes: "pb" (0 .. 1, 0.5 = the middle) or the number of one (0 .. 1)
  // a recording
  std::string file;          // where it is on this computer, "" = not found
  std::string fileName;      // its name, also when it was not found
  bool warped = false;       // false: it plays at its own speed, off and the loop count seconds of the first tempo
  std::string warpMode;      // Fortuan's ids: "" Smooth, beats, ton, tex, pitch, cx
  std::vector<FWarp> warp;
  double gain = 1;
  double pitch = 0;          // semitones
  bool pitchOnly = false;    // the pitch moves and the speed stays; false = as the program does it when the clip is not warped
  double fi = 0, fo = 0;     // fades, beats
  al::FadeS fiS, foS;        // their shapes
};

struct FAuto {
  std::string target;        // "vol", "pan", "send:<n>", "mute", or a device knob's id in the file
  std::vector<FPt> pts;
  std::function<double(double)> conv;  // the file's unit -> a gain, or a pan of -1 .. 1; none = it counts so already
};

struct FDevice;
struct FChain {              // one chain of a rack: a drum pad, a layer
  std::string name;
  std::vector<FDevice> devices;
  double vol = 1, pan = 0;
  bool mute = false;
  int note = -1;             // a drum pad: the key that plays it
  int keyLo = 0, keyHi = 127;
};

struct FSample {             // a sound an instrument plays
  std::string file, fileName;
  int root = 60, keyLo = 0, keyHi = 127, velLo = 1, velHi = 127;
  double start = 0, end = 0; // frames; end 0 = the whole sound
  double frames = 0, rate = 0;
  double gain = 1, tune = 0; // tune in semitones
  bool loop = false;
};

struct FDevice {
  std::string kind;          // "ableton:Eq8": the app and the device's name in its file
  std::string name;          // as its owner sees it: "EQ Eight", or the name they gave it
  bool on = true;
  bool instrument = false, noteEffect = false;
  std::map<std::string, double> num;        // "Threshold", "Bands.0/ParameterA/Freq"
  std::map<std::string, std::string> text;  // values that are no numbers
  std::map<std::string, std::string> knob;  // a knob's id in the file -> its name in num (for automation)
  std::vector<FChain> chains;               // a rack
  std::vector<FSample> samples;
  // a plug-in
  std::string plugFormat;    // "vst3", "clap", "vst2", "au"
  std::string plugId;        // VST3: its class id as 32 hex digits; CLAP: its id
  std::string plugState;     // its settings as the file keeps them (raw bytes): the part that makes the sound
  std::string plugControl;   // and the part of its own window
  double value(const std::string& k, double def = 0) const { auto i = num.find(k); return i == num.end() ? def : i->second; }
  bool has(const std::string& k) const { return num.count(k) > 0; }
  std::string str(const std::string& k, const std::string& def = "") const { auto i = text.find(k); return i == text.end() ? def : i->second; }
};

struct FTrack {
  enum Kind { Midi, Audio, Group, Return } kind = Midi;
  std::string id;            // the file's own id
  std::string name;
  std::string info;          // its info text (Live): a set of ours says there which track of the song it is
  uint32_t color = 0;
  int parent = -1;           // the group it sits in: an index into Project::tracks
  double vol = 1, pan = 0;
  bool mute = false, solo = false;
  int out = -2;              // where it plays: an index into Project::tracks, -1 = the Master, -2 = its group, else the Master
  std::vector<double> sends; // a gain for each return, in the returns' order
  std::vector<bool> sendPre; // before the fader, in the same order
  std::vector<FDevice> devices;
  std::vector<FClip> clips;
  std::vector<FAuto> autos;
};

struct FTempo { double b = 0, bpm = 120; bool ramp = true; };  // ramp: a straight line to the next one
struct FSig { double b = 0; int n = 4, d = 4; };
struct FMarker { double b = 0; std::string name; uint32_t color = 0; };
struct FScene { std::string name; double bpm = 0; uint32_t color = 0; };

// A song's scale and Live's name for it (Save for Live writes it, a Live set is read back with it).
struct ScaleName { const char *song, *live; };
inline constexpr ScaleName kLiveScales[] = {
    {"major", "Major"}, {"minor", "Minor"}, {"dorian", "Dorian"}, {"phrygian", "Phrygian"}, {"lydian", "Lydian"},
    {"mixolydian", "Mixolydian"}, {"locrian", "Locrian"}, {"harmonic minor", "Harmonic Minor"}, {"melodic minor", "Melodic Minor"},
    {"major pentatonic", "Major Pentatonic"}, {"minor pentatonic", "Minor Pentatonic"}, {"blues", "Minor Blues"}};

struct Project {
  std::string app;           // "Ableton Live 12.2.7"
  std::string name, file, folder;
  double bpm = 120;
  int sigN = 4, sigD = 4;
  int keyRoot = -1;          // the song's chosen key, 0 = C; -1 = none (Live sets carry it both ways)
  std::string keyScale;      // its scale as a song writes it: "minor", "dorian"
  bool tempoRamp0 = true;    // a straight line from the start to the first change
  std::vector<FTempo> tempo; // changes after the start
  std::vector<FSig> sigs;
  std::vector<FMarker> markers;
  bool sections = false;     // each marker names the part up to the next one
  bool launcher = false;     // its scenes go into the clip launcher, also when nothing is arranged
  std::vector<FScene> scenes;
  std::vector<FTrack> tracks;   // as the app shows them, the returns last
  double masterVol = 1;
  bool sameLevel = true;     // its loudness stays; false = with the room above that a song of Fortuan has
  int panLaw = 0;            // how it pans (al::PanLaw in dsp/al_mix.h) with its constant: 0 = as Fortuan
  double panK = 1, panMid = 1;
  std::vector<FDevice> masterDevices;
  std::vector<FAuto> masterAutos;
  bool loopOn = false;
  double loopA = 0, loopB = 0;
  std::vector<std::string> notes;  // what the reader could not read, in plain sentences
  std::string temp;          // a folder with sounds unpacked from the file: whoever read it takes it away afterwards
};

}  // namespace fn::imports
