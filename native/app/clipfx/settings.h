// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP clipfx): an audio clip's device settings as the render reads them (the page's c.cd, c.gain,
// fades, c.warp). Parsed on the UI thread from the clip's song value into plain numbers, so the worker never reads the song.
//   c.cd = {st, ct, fm, rev, pol, mono, swap,      Audio Clip device (semitones, cents, formant semitones, switches)
//           gl:[{x,v,c}],                          gain line: x beats of the clip's audio, v dB, c bend to the next dot
//           fx:[{id,type,on,p:{...}}], tail, ring,  Clip FX chain, tail beats, beats the clip was made longer by (Ring out)
//           sl:{on,by,gr,n,p:[{i,r,x,m,st,g}],seed,amt},  Slice & Rearrange
//           sp:{...},                              repair / spectral (another worker's stages read it through StageCtx::clip)
//          cf:{on,snap,glide,delta}}                Chord Fit (chord_fit.h)
//   c.gain dB, c.fi/c.fo beats, c.fic/c.foc curve (-1..1, exponent 4^-v), c.fis/c.fos S-shape: played live by the engine.
#pragma once
#include <string>
#include <vector>

#include "song/tempo.h"
#include "song/warp_how.h"
#include "value.h"
#include "../../dsp/al_fade.h"

namespace fn::clipfx {

struct GainPt { double x = 0, v = 0, c = 0; };  // beats of the clip's audio, dB, bend
struct FxSpec {
  std::string id, type;  // a device of the catalog (devices/catalog.json)
  bool on = true;
  fm::Value p;           // its settings, as on a track
};
struct SlicePad { int i = 0; bool r = false, m = false; int x = 1; double st = 0, g = 0; };  // source slice, reverse, mute, stutter, semitones, dB
struct SliceSet {
  bool on = false;
  std::string by = "hits";  // hits | grid | bars | equal (n equal parts)
  double gr = 1;            // grid size, beats
  int n = 1;                // bars per slice, or how many equal parts
  std::vector<SlicePad> p;  // play order
  int seed = 1;
  double amt = 0;
};
struct WarpSet { bool on = false; std::string mode = "beats", q;  // as the clip has them (engine/jobs/aj_stretch.h)
  std::vector<std::pair<double, double>> pts;          // (seconds, beats)
  std::vector<std::pair<double, std::string>> kinds;  // pieces with a kind of their own
  song::WarpHow how; };

// Chord Fit (chord_fit.h): c.cd.cf = {on, snap 0..1, glide ms, delta}
struct ChordFitSet { bool on = false, delta = false; double snap = 0.35, glide = 40; };
// a chord of the chord track over this clip: seconds after the clip's start, and its notes (bit 0 = C ... bit 11 = B)
struct ChordSpan { double a = 0, b = 0; unsigned pcs = 0; std::string name; };  // name: "Am7", for the card

struct ClipJob {
  std::string clipId, buf, name;
  double bpm = 120, off = 0, len = 4, dur = 0;  // beats, beats, beats, seconds of the recording
  double gain = 0, fi = 0, fo = 0, fic = 0, foc = 0;
  al::FadeS fis, fos;
  double st = 0, ct = 0, fm = 0;
  bool rev = false, pol = false, mono = false, swap = false;
  std::vector<GainPt> gl;
  song::PitchLine pl;  // the pitch line: beats of the clip's audio, semitones
  std::vector<FxSpec> fx;
  double tail = 0, ring = 0;
  SliceSet sl;
  ChordFitSet cf;
  std::vector<ChordSpan> chords;  // only filled for a clip with Chord Fit on (ClipModel::job)
  WarpSet warp;
  std::vector<std::pair<std::string, std::string>> layerFiles;  // the sounds of an unmixed clip's layers: buffer, WAV file
  fm::Value clip;  // the whole clip value (registered stages read their own keys from it)
  double spb() const { return 60.0 / bpm; }
  // Where the clip is in a song with tempo changes (task W2-F; without them `tempo` is off and all of this is beats x spb()).
  // len and everything measured from the clip's start are song beats; off counts song beats when warp is on, else beats of
  // the first tempo (a recording that is not warped plays at its own speed).
  double start = 0, bar = 4;  // song beat; the length of the bars there
  song::TempoMap tempo;
  double secAt(double beats) const { return tempo.on() ? tempo.span(start, start + beats) : beats * spb(); }  // seconds after the clip's start
  double beatsAt(double sec) const { return tempo.on() ? tempo.beatOf(tempo.secOf(start) + sec) - start : sec / spb(); }
  double offSec() const { return tempo.on() && warp.on ? tempo.span(start - off, start) : off * spb(); }
  double lenSec() const { return secAt(len); }
  double spbHere() const { return tempo.on() ? 60.0 / tempo.bpmAt(start) : spb(); }  // effects that repeat in time
  bool fxOn() const { for (auto& f : fx) if (f.on) return true; return false; }
};

ClipJob parseClip(const fm::Value& clip, double bpm, const song::TempoMap* tempo = nullptr, const song::SigMap* sigs = nullptr);
// the tempo over the clip, as text ("" without tempo changes): the same clip under the same tempo needs no new render
std::string tempoKey(const ClipJob& j);
// the stages of the Audio Clip device that need a render (registered stages add theirs: see pipeline.h)
bool builtinActive(const ClipJob& j);
// the render's identity: everything that changes the rendered audio (gain and fades are played live, not in it)
std::string renderKey(const ClipJob& j, const std::string& sourcePath = {});

// value helpers for the edits
fm::Value gainLineValue(const std::vector<GainPt>& pts);
fm::Value fxValue(const std::vector<FxSpec>& fx);
fm::Value sliceValue(const SliceSet& s);
// the effects at the top of the Add menu, with the short names they have there; the menu holds every other one by group
const std::vector<std::pair<std::string, std::string>>& fxTypes();
FxSpec makeFx(const std::string& type);  // a fresh device: the catalog's defaults
// Clip FX had small effects of its own until 1.815 (EQ lo/mid/mf/hi, Compressor thr/att/rel/mk, Reverb size, Delay and
// Timeless delay fb with the time in beats).
// Songs keep opening: such an entry becomes the engine's device of the same kind, set to sound alike. True = it was one.
bool upgradeOldFx(FxSpec& f, double bpm);

}  // namespace fn::clipfx
