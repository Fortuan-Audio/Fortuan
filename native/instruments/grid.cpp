// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Grid (preset "grid"), native (task NI run 11): the app's modular patch (gridPlay / gridPlay2, the GM module set).
// Written fresh in C++ on native/dsp; not a translation of the Web Audio graph. A patch is the project's own
// inst.g = {mods:[{id,type,p}], cables:[{a,ao,b,bi}]}. Every note runs its own copy of the patch (a voice), as the app
// does; the effect modules at the end of the patch (Delay, Chorus, Reverb that feed only other such effects or an
// Output, and take no control input) run ONCE for the whole instrument instead, fed by every voice: the same sound
// (they are linear), a tail that rings on after the voice that fed it ends, and far less CPU.
//
// The modules: Note in, Velocity, Keytrack, Oscillator, Sub osc, Morph osc, Pulse, Supersaw, Noise, Filter,
// Ladder 24, Comb, Formant, Wavefolder, Drive, Bitcrush, Ring mod, Envelope (ADSR), AD env, LFO, Sample & hold, Amp,
// Mixer, Attenuvert, Slew, Delay, Chorus, Pan, Reverb, Output, Type filter
// (one dial from low-pass over band and high-pass to notch: engine/core/filter_models.h), and eleven of Rosetta's sound engines (26 Dec 2026). Cables that close a loop read the previous sample.
// Improvements over the web version (N6): the Comb plays in tune at any pitch (Web Audio's 128-frame minimum delay
// in a loop made high notes flat), a Morph osc's FM moves both of its shapes, the Supersaw's five saws start at
// spread phases, the Reverb is a feedback delay network (RT60 about half the Size) in place of a noise convolution.
//
// Whole devices as modules (type "fx:<device>"): any of the app's effects stands in the patch. It works on a run of samples at
// a time and runs once, never in every voice, so a patch with one is cut in two: the voices up to the device, and behind them
// a second Grid with one voice (Grid::once_) that holds the devices and everything after them, played by the newest note.
// In there (and in the Grid as an effect) the modules stand in levels, one more behind each device: a level runs the whole
// run, then its devices do, so nothing is late against anything else. Only a cable that goes back over a device is: kRun samples.
//
// Knobs: every number of every module is a knob "g<module index>_<key>" (the page sends them so: see niGridInst in
// native/bridge/page-nb.js; the patch itself, with its texts, comes once with the structure) and glides on sounding
// voices (5 ms, H20). A project object with the numbers still inside g.mods[i].p works too. Level ("gain") glides.
// Pitch bend and the mod wheel move every pitched module (oscillators, Ring mod, Comb). 16 voices, the 17th note
// takes the oldest after a 3 ms fade.
//
// The voices run at twice the song's rate (task SE6, 24 Dec 2026): oscillators, FM, Ring mod, Bitcrush, Drive, Wavefolder and
// the filters make overtones above what the song's rate can hold, and at that rate they folded back as tones of their own.
// What the voices send to an Output or to a shared module is summed at that rate and comes down through one halfband per
// destination (dsp/al_halfband.h). The shared modules, the knobs' glides, the pitch wheel, and the notes' starts, ends and
// fades stay at the song's rate. The song's quality ("quality" in the instrument, as the effects read theirs): nothing
// said 2x; "clean" 4x; "classic" or "eco" 1x, which is the sound from before, bit for bit. A song at 88.2 kHz or more
// already runs at the double rate (1x, and 2x with "clean").
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include "../dsp/al_dsp.h"
#include "../dsp/al_halfband.h"
#include "../dsp/al_sincread.h"
#include "../engine/core/device.h"
#include "../engine/core/fx_defaults.h"
#include "../engine/core/macro_osc.h"
#include "../engine/core/filter_models.h"
#include "../common/formula.h"
#include "grid_verb.h"
#include "grid_fx.h"
#include "instrument.h"

namespace al {
namespace inst {

namespace {
enum MT { NOTE, VEL, KEY, OSC, SUB, WT, PULSE, SUPER, NOISE, FILT, LADDER, COMB, FMT, FOLD, DRIVE, CRUSH, RING, ADSR, AD, LFO, SH,
          VCA, MIX, ATTEN, SLEW, DELAY, CHORUS, PAN, VERB, OUT,
          SOUND, SOUND_LAST = SOUND + 10, MORPH, IN, FOLLOW, FORM, SAMP, DICE, DEV, NTYPES };   // SOUND on: Rosetta's sound engines (engine/core/macro_osc.h), one module each
const int kSound[] = {MacroOsc::Swarm, MacroOsc::Bend, MacroOsc::Arcade, MacroOsc::Endless, MacroOsc::KickStorm, MacroOsc::DustLoop, MacroOsc::Modem, MacroOsc::Rain, MacroOsc::ChordKey, MacroOsc::Reed, MacroOsc::Papel};
const float kSoundGain[] = {2.0f, 1.6f, 1.9f, 1.9f, 1.9f, 1.3f, 1.9f, 4.0f, 2.0f, 2.7f, 2.2f};   // beside a saw of the Oscillator (tools/native-lab/grid_sounds_check.cpp)
inline bool isSound(int t) { return t >= SOUND && t <= SOUND_LAST; }
struct PDef { const char* k; double lo, hi, def; };
struct TDef { const char* name; const char* label; int nIn; bool cvIn[2]; PDef p[5]; };
// the app's GM table: inputs (true: a control input, read as a number; false: a signal input) and number knobs
const TDef kT[NTYPES] = {
    {"note", "Note in", 0, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"vel", "Velocity", 0, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"key", "Keytrack", 0, {0, 0}, {{"amt", 0, 1, .5}, {nullptr, 0, 0, 0}}},
    {"osc", "Oscillator", 1, {1, 0}, {{"semi", -24, 24, 0}, {"fm", 0, 100, 30}, {nullptr, 0, 0, 0}}},
    {"sub", "Sub osc", 0, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"wt", "Morph osc", 2, {1, 1}, {{"morph", 0, 1, .4}, {"semi", -24, 24, 0}, {"fm", 0, 100, 0}, {nullptr, 0, 0, 0}}},
    {"pulse", "Pulse", 1, {1, 0}, {{"width", 5, 95, 25}, {"semi", -24, 24, 0}, {"fm", 0, 100, 0}, {nullptr, 0, 0, 0}}},
    {"super", "Supersaw", 0, {0, 0}, {{"det", 0, 60, 18}, {"semi", -24, 24, 0}, {nullptr, 0, 0, 0}}},
    {"noise", "Noise", 0, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"filt", "Filter", 2, {0, 1}, {{"cut", 40, 16000, 1200}, {"res", .1, 20, 4}, {"mod", 0, 100, 50}, {nullptr, 0, 0, 0}}},
    {"ladder", "Ladder 24", 2, {0, 1}, {{"cut", 40, 16000, 900}, {"res", .1, 14, 3}, {"mod", 0, 100, 60}, {nullptr, 0, 0, 0}}},
    {"comb", "Comb", 1, {0, 0}, {{"ratio", .5, 4, 1}, {"fb", 0, 98, 80}, {"damp", 500, 16000, 6000}, {nullptr, 0, 0, 0}}},
    {"fmt", "Formant", 1, {0, 0}, {{"res", 2, 20, 8}, {nullptr, 0, 0, 0}}},
    {"fold", "Wavefolder", 1, {0, 0}, {{"amt", 0, 100, 45}, {nullptr, 0, 0, 0}}},
    {"drive", "Drive", 1, {0, 0}, {{"drive", 0, 100, 40}, {nullptr, 0, 0, 0}}},
    {"crush", "Bitcrush", 1, {0, 0}, {{"bits", 2, 12, 5}, {nullptr, 0, 0, 0}}},
    {"ring", "Ring mod", 1, {0, 0}, {{"ratio", .25, 8, 1.5}, {nullptr, 0, 0, 0}}},
    {"adsr", "Envelope", 0, {0, 0}, {{"a", .001, 3, .01}, {"d", .01, 3, .3}, {"s", 0, 1, .5}, {"r", .01, 4, .4}}},
    {"ad", "AD env", 0, {0, 0}, {{"a", .001, 2, .005}, {"d", .01, 4, .4}, {nullptr, 0, 0, 0}}},
    {"lfo", "LFO", 0, {0, 0}, {{"rate", .05, 20, 3}, {nullptr, 0, 0, 0}}},
    {"sh", "Sample & hold", 0, {0, 0}, {{"rate", .5, 40, 8}, {nullptr, 0, 0, 0}}},
    {"vca", "Amp", 2, {0, 1}, {{nullptr, 0, 0, 0}}},
    {"mix", "Mixer", 2, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"atten", "Attenuvert", 1, {0, 0}, {{"amt", -1, 1, .5}, {nullptr, 0, 0, 0}}},
    {"slew", "Slew", 1, {0, 0}, {{"time", .002, 1, .08}, {nullptr, 0, 0, 0}}},
    {"delay", "Delay", 1, {0, 0}, {{"time", .01, 1, .25}, {"fb", 0, 90, 40}, {nullptr, 0, 0, 0}}},
    {"chorus", "Chorus", 1, {0, 0}, {{"rate", .05, 5, .6}, {"depth", 0, 100, 40}, {"mix", 0, 100, 50}, {nullptr, 0, 0, 0}}},
    {"pan", "Pan", 2, {0, 1}, {{"pan", -1, 1, 0}, {"mod", 0, 100, 50}, {nullptr, 0, 0, 0}}},
    {"verb", "Reverb", 1, {0, 0}, {{"size", .3, 6, 1.8}, {"mix", 0, 100, 35}, {nullptr, 0, 0, 0}}},
    {"out", "Output", 1, {0, 0}, {{"lvl", 0, 1, .6}, {nullptr, 0, 0, 0}}},
#define AL_SOUND(name, label, x, y) {name, label, 2, {1, 1}, {{"x", 0, 100, x}, {"y", 0, 100, y}, {"semi", -24, 24, 0}, {nullptr, 0, 0, 0}}}
    AL_SOUND("swarm", "Swarm", 30, 20), AL_SOUND("bend", "Bend", 40, 40), AL_SOUND("arcade", "Arcade", 55, 45), AL_SOUND("endless", "Endless", 70, 40),
    AL_SOUND("kick", "Kick storm", 20, 50), AL_SOUND("dust", "Dust loop", 60, 40), AL_SOUND("modem", "Modem", 40, 30), AL_SOUND("rain", "Rain", 40, 50),
    AL_SOUND("chord", "Chord key", 60, 0), AL_SOUND("reed", "Reed", 45, 40), AL_SOUND("papel", "Papel picado", 45, 30),
    {"morph", "Type filter", 2, {0, 1}, {{"ty", 0, 100, 0}, {"cut", 40, 16000, 1200}, {"res", 0, 100, 30}, {"tmod", -100, 100, 50}, {"mod", 0, 100, 0}}},
    // the two for the Grid as an effect (grid_fx.h): the track's sound, and how loud what comes in is
    {"in", "Sound in", 0, {0, 0}, {{nullptr, 0, 0, 0}}},
    {"follow", "Follower", 1, {0, 0}, {{"a", .001, .5, .005}, {"r", .01, 2, .15}, {"gain", .5, 8, 2}, {nullptr, 0, 0, 0}}},
    // the producer's own maths (common/formula.h): x what comes in, m the second socket, a and b the dials, y what it gave last
    {"form", "Formula", 2, {0, 1}, {{"a", 0, 10, 2}, {"b", 0, 10, 1}, {nullptr, 0, 0, 0}}},
    // the producer's own sound: a file of the song, played from Start; what comes in at Trigger starts it again
    {"samp", "Sample", 1, {1, 0}, {{"start", 0, 100, 0}, {"semi", -24, 24, 0}, {"lvl", 0, 100, 80}, {nullptr, 0, 0, 0}}},
    {"ndice", "Dice", 0, {0, 0}, {{nullptr, 0, 0, 0}}},   // a number of its own for every note, -1..1, as in the note effects
    {"fx:", "Device", 1, {0, 0}, {{nullptr, 0, 0, 0}}}};   // its dials are the device's own, and "omx": how much of it is heard
#undef AL_SOUND
int typeOf(const std::string& s) { if (s.compare(0, 3, "fx:") == 0) return DEV; for (int t = 0; t < NTYPES; t++) if (s == kT[t].name) return t; return -1; }
int nParams(int t) { int n = 0; while (n < 5 && kT[t].p[n].k) n++; return n; }
const double kVowel[5][3] = {{800, 1150, 2900}, {400, 1600, 2700}, {350, 2300, 3000}, {450, 800, 2830}, {325, 700, 2530}};
enum Wave { W_SINE, W_TRI, W_SAW, W_SQUARE };
int waveOf(const std::string& s, int def) { return s == "sine" ? W_SINE : s == "triangle" ? W_TRI : s == "sawtooth" ? W_SAW : s == "square" ? W_SQUARE : def; }

// the app's default patch ('basic': a saw through a filter moved by its envelope, into an amp, an LFO left unpatched)
const char* kBasic = R"({"mods":[{"id":"o","type":"osc","p":{"wave":"sawtooth","semi":0,"fm":30}},{"id":"f","type":"filt","p":{"type":"lowpass","cut":900,"res":4,"mod":60}},{"id":"e","type":"adsr","p":{"a":0.01,"d":0.35,"s":0.5,"r":0.4}},{"id":"l","type":"lfo","p":{"rate":0.5,"wave":"sine"}},{"id":"v","type":"vca","p":{}},{"id":"out","type":"out","p":{"lvl":0.6}}],"cables":[{"a":"o","ao":0,"b":"f","bi":0},{"a":"e","ao":0,"b":"f","bi":1},{"a":"f","ao":0,"b":"v","bi":0},{"a":"e","ao":0,"b":"v","bi":1},{"a":"v","ao":0,"b":"out","bi":0}]})";

// a band-limited oscillator whose phase may run backwards (through-zero FM): the polyBLEP is a function of the phase
double oscWave(int w, double ph, double adt) {
    switch (w) {
        case W_SINE: return std::sin(dsp::kTau * ph);
        case W_TRI: return ph < .25 ? 4 * ph : ph < .75 ? 2 - 4 * ph : 4 * ph - 4;   // starts at 0 rising, as Web Audio
        case W_SAW: { double t = ph + .5; if (t >= 1) t -= 1; return 2 * t - 1 - dsp::polyBlep(t, adt); }   // 0 rising
        default: { double t2 = ph + .5; if (t2 >= 1) t2 -= 1; return (ph < .5 ? 1.0 : -1.0) + dsp::polyBlep(ph, adt) - dsp::polyBlep(t2, adt); }
    }
}
inline double wrap1(double ph) { return ph - std::floor(ph); }

// the Reverb: the ring of the Mixer's Stage (grid_verb.h): 32 lines behind a diffuser where the module runs once for the
// whole instrument, 16 where it runs in every voice. One sample in, one out, so it also sits inside a loop of cables.
using Fdn = GridVerb;

class Grid : public Instrument {
public:
    explicit Grid(bool single) : single_(single) {}   // one voice: what stands behind the voices, or an effect
    Grid() { al::JValue v; std::string e; al::parseJson(kBasic, v, e); build(v); }
    const std::vector<ParamInfo>& params() const override { return params_; }

    void setJson(const JValue& o) override {
        if (o["g"].t == JValue::Object) {
            hq_ = quality(o["quality"].str());
            build(o["g"]);
            if (sr_ > 0) allocVoices();
        }
        for (auto& kv : o.o) {
            if (kv.first == "g") continue;
            if (kv.second.t == JValue::Number) set(kv.first, kv.second.n);
            else if (kv.second.t == JValue::Bool) set(kv.first, kv.second.b ? 1 : 0);
            else if (kv.second.t == JValue::String) setText(kv.first, kv.second.s);
        }
        settle();
    }
    void setText(const std::string& key, const std::string& v) override {
        if (key == "quality") { if (quality(v) != hq_) { hq_ = quality(v); allocVoices(); } return; }
        int i; char k[32];
        if (std::sscanf(key.c_str(), "g%d_%31s", &i, k) == 2 && i >= 0 && i < (int)M_.size()) { if (std::strcmp(k, "e")) modText(M_[i], k, v); M_[i].stale = true; }   // a new formula comes with the patch: reading one allocates
        if (once_) once_->setText(key, v);
    }
    // the sound of module i (a Sample), at the song's rate. Off the audio thread, before the first note
    void setZoneSample(size_t i, std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R) override {
        if (i >= M_.size() || M_[i].t != SAMP || !L || L->size() < 2) return;
        if (once_) once_->setZoneSample(i, L, R);
        M_[i].L = L; M_[i].R = R && R->size() == L->size() ? R : L; M_[i].stale = true;
        sinc_ = &dsp::sincBank();
    }

protected:
    bool leans() const override { return true; }
    bool restsExact() const override { return !once_; }   // a device's clocks run on
    void songPos(long frame, double beat0) override { songAt_ = frame; ownCtx_.beat0 = beat0; }
    void prepare(double sampleRate) override { sr_ = sampleRate; allocVoices(); reset(); }
    void reset() override {
        for (V& v : v_) v.on = false;
        gain_.setTime(5, sr_);
        for (Mod& m : M_) for (dsp::Smoother& s : m.sm) s.setTime(5, sr_);
        settle();
        for (MS& s : shared_) clearState(s);
        clearBuses();
        age_ = 0; quiet_ = 1 << 30;
        pitchModReset();
    }
    void settle() override {
        gain_.snap(p("gain"));
        for (size_t i = 0; i < M_.size(); i++) for (int k = 0; k < nParams(M_[i].t); k++) M_[i].sm[k].snap(p(pkey(i, k)));
    }
    void changed(const std::string& key) override {
        if (once_) once_->set(key, p(key));
        if (key == "gain") { gain_.set(p(key)); return; }
        int i; char k[32];
        if (std::sscanf(key.c_str(), "g%d_%31s", &i, k) != 2 || i < 0 || i >= (int)M_.size()) return;
        const int t = M_[i].t;
        for (int j = 0; j < nParams(t); j++) if (!std::strcmp(kT[t].p[j].k, k)) M_[i].sm[j].set(p(key));
    }
    void setExtra(const std::string& key, double v) override {
        if (once_) once_->set(key, v);
        if (key == "kp") { key_ = ((int)v & 0xFFF) ? (uint16_t)((int)v & 0xFFF) : 0xFFF; return; }   // the song's key, for the sounds that stand on its notes
        int i; char k[32];   // a choice sent as a number (Sub osc's octave)
        if (std::sscanf(key.c_str(), "g%d_%31s", &i, k) != 2 || i < 0 || i >= (int)M_.size()) return;
        if (!std::strcmp(k, "oct")) M_[i].oct = v <= -1.5 ? -2 : -1;
        if (M_[i].t == DEV) for (auto& d : devs_) if (d->j == i) d->turn(k, v);
    }

    void onNoteOnLen(int pitch, double vel, long len) override { onNoteOn(pitch, vel); (void)len; }
    void onNoteOn(int pitch, double vel) override { start(pitch, vel); if (once_) once_->key(pitch, vel, dsp::mtof(tuned(pitch))); }
    void onNoteOff(int pitch) override {
        if (once_) once_->keyUp(pitch);
        for (V& v : v_) if (v.on && !v.fade && v.pitch == pitch && v.off < 0) { v.off = v.age; v.end = std::max(v.off + relN_, adN_) + (long long)(.1 * sr_); }
    }
    void onAllOff() override { if (once_) once_->keyUp(-1); for (V& v : v_) if (v.on && !v.fade) v.fade = v.fadeN = std::max(1, (int)(.005 * sr_)); }

    void renderSpan(float* L, float* R, int n) override {
        if (levels_) { renderLevels(L, R, n, nullptr); return; }
        if (!once_) { renderVoices(L, R, n); return; }
        for (int at = 0; at < n; at += kRun) {   // the voices, then what stands behind them once for all
            const int k = std::min(kRun, n - at);
            for (Port& q : ports_) for (auto& x : q.x) std::fill(x, x + k, 0.f);
            renderVoices(L + at, R + at, k);
            once_->behind(ports_, bpm_, ownCtx_.beat0, songAt_, pmRun_, quiet_ == 0, L + at, R + at, k);
            songAt_ += k;
        }
    }
    void renderVoices(float* L, float* R, int n) {
        for (int at = 0, len; at < n; at += len) {
            // the knobs glide a sample at a time; while none moves the voices go kRun samples at a time, each voice on its
            // own (its state stays in the processor's cache). The length of a run changes no bit.
            bool moving = false;
            for (Mod& m : M_) {
                bool mv = m.stale;
                for (int k = 0; k < m.np; k++) { const double x = m.sm[k].tick(); if (x != m.pv[k]) { m.pv[k] = x; mv = true; } moving |= m.sm[k].moving(); }
                if (mv) derive(m);
            }
            len = moving ? 1 : std::min(kRun, n - at);
            inBase_ = at;
            double pm[kRun]; bool on[kRun] = {};
            for (int i = 0; i < len; i++) pm[i] = pitchMod(sr_);
            if (once_) std::copy(pm, pm + len, pmRun_ + at);
            for (Bus& b : bus_) for (auto& x : b.x) std::fill(x, x + len * os_, 0.0);
            for (V& v : v_) for (int i = 0; i < len && v.on; i++) {
                on[i] = true;
                if (!step(v)) break;
                for (int q = 0; q < os_; q++) runVoice(v, pm[i], i * os_ + q);
                v.age++;
            }
            for (int i = 0; i < len; i++) after(on[i], i, L[at + i], R[at + i]);
        }
    }

protected:
    const float* inL_ = nullptr; const float* inR_ = nullptr;   // what Sound in reads, this call
    int inBase_ = 0, at_ = 0;
    double outScale_ = .4;   // an Output's volume: a synth voice keeps headroom, an effect passes 1 as 1
    static constexpr int kPoly = 16, kSlots = kPoly + 4, kFlush = 1024, kRun = 32;
    struct Mod {
        int t = -1, np = 0;
        dsp::Smoother sm[5];
        int wave = W_SAW, ftype = 0, vowel = 0, oct = -1;
        Formula form;
        int port = -1;                    // Sound in, of the part behind the voices: which cable from them
        std::string buf; std::shared_ptr<const std::vector<float>> L, R; bool loop = false, fixed = false;   // Sample
        std::vector<int> src[2];          // the voice side's sources of each input
        std::vector<int> sharedSrc;       // shared modules feeding this one's signal input (shared modules and Outputs)
        bool wide = false, shared = false, live = false;
        bool srcWide = false;             // Pan: what comes in is stereo
        int sidx = -1;                    // its state in shared_ (shared modules)
        // the knobs where the glide has them, and what the module makes of them (derive): worked out when one moves, not in
        // every voice at every sample. stale: work it out again at the next sample
        double pv[5] = {0, 0, 0, 0, 0}, c[6] = {0, 0, 0, 0, 0, 0}; bool stale = true;
    };
    // sound between the song's rate and the voices' (a Noise's way up, a Reverb inside a voice): os samples at a time
    struct Cross {
        dsp::Os24 o[2]; double in[2][4] = {}, out[2][4] = {}; int n = 0, since = 0;
        void reset(int at) { for (dsp::Os24& x : o) x.reset(); for (int c = 0; c < 2; c++) for (int q = 0; q < 4; q++) in[c][q] = out[c][q] = 0; n = at; since = 0; }
        void tidy() { if (++since == kFlush) { since = 0; for (dsp::Os24& x : o) x.flushAll(); } }
    };
    // one of Rosetta's sound engines: it makes a piece of kPiece samples at a time, from the dials and the cables as they are where the
    // piece begins. The pieces count from the voice's start, so the block size changes no bit
    struct Sound {
        static constexpr int kPiece = 32;
        MacroOsc osc; float b[kPiece] = {}; int at = kPiece;
        void start(double rate, uint32_t seed) { osc.start(rate, seed); at = kPiece; }
    };
    // a whole device in the patch
    struct Dev {
        int j = -1; std::unique_ptr<Processor> p; float in[2][kRun] = {}, out[2][kRun] = {};
        double mix = 1, to = 1, step = .002;
        struct Dial { std::string k; int at; double v; }; std::vector<Dial> dials;   // its numbers: found once, so a turn searches and allocates nothing
        void turn(const char* k, double v) {
            if (!std::strcmp(k, "omx")) { to = dsp::clampd(v / 100, 0, 1); return; }
            for (Dial& d : dials) if (d.v != v && d.k == k) { d.v = v; if (p->numAt(d.at, d.k)) p->setNum(d.at, v); return; }
        }
    };
    // a cable from the voices to the modules that run once behind them
    struct Port { int b = 0, bi = 0; float x[2][kRun] = {}; };
    // the voice side of the patch in the order it runs: a module and how many cables each input has; src_ lists the
    // modules those cables come from, one module after the other
    struct Op { int j, n[2]; };
    // the modules between two devices: they run a whole run of samples, then the level's devices do. from: 0 this sample's
    // value, 1 what an earlier level left for this sample, 2 back over a device: what was there kRun samples ago
    struct Src { int s, from; };
    struct Level { std::vector<Op> ops; std::vector<Src> src; std::vector<int> knobs, devs; std::vector<std::vector<Src>> devSrc; };
    struct Ring { float x[2][2 * kRun] = {}; };
    // where the voices' sound comes down to the song's rate: one per Output or shared module they feed
    struct Bus {
        int to = 0, port = -1; bool wide = false;
        dsp::Os24 d[2]; double x[2][4 * kRun] = {};   // x: a run at the voices' rate
        void reset() { d[0].reset(); d[1].reset(); }
        void flushAll() { d[0].flushAll(); d[1].flushAll(); }
    };
    // a module's state in one voice (or the shared one)
    struct MS {
        double ph = 0, ph5[5] = {0}, e = 0, hold = 0, seed = 0, sph = 0, x1[2] = {0, 0}, F1[2] = {0, 0}, cy[2] = {0, 0}, lfc = -1, lq = -1, oL = 0, oR = 0;
        int stage = 0;
        dsp::Svf f[6];
        vfilt::Morph mo[2]; vfilt::Morph::Coef mc;
        dsp::DelayLine dl[2];
        std::unique_ptr<Fdn> verb;
        std::unique_ptr<Sound> sound;
        std::unique_ptr<Cross> cross;     // Noise and Reverb in a voice that runs above the song's rate
        dsp::Noise rng;
    };
    struct V {
        bool on = false; int pitch = 60, fade = 0, fadeN = 0; double vel = 1, f0 = 440;
        double k = 1;                     // velocity times the fade, this sample
        long long age = 0, off = -1, end = 0;   /* 14 Dec 2026: 64 bits everywhere ('long' is 32 bits on Windows: 'end = 1L << 60' ended every held voice at once there, the Grid was silent) */ unsigned long born = 0;
        std::vector<MS> st;
        std::vector<double> oL, oR;       // what its modules gave last
    };

    MS& sh(int j) { return shared_[M_[j].sidx]; }

    // behind the voices, sample i of the run: down to the song's rate, the shared modules, the Outputs
    void after(bool any, int i, float& outL, float& outR) {
        if (any || quiet_ < quietMax_) {
            for (Bus& b : bus_) {
                if (b.port >= 0) {
                    Port& q = ports_[(size_t)b.port]; const int o = inBase_ + i;
                    q.x[0][o] = (float)b.d[0].down(os_, b.x[0] + i * os_); q.x[1][o] = b.wide ? (float)b.d[1].down(os_, b.x[1] + i * os_) : q.x[0][o];
                    continue;
                }
                accL_[b.to] = b.d[0].down(os_, b.x[0] + i * os_);
                accR_[b.to] = b.wide ? b.d[1].down(os_, b.x[1] + i * os_) : accL_[b.to];
            }
            if (++since_ == kFlush) { since_ = 0; for (Bus& b : bus_) b.flushAll(); }   // counted in samples: the same bits at any block size
        }
        const double g = gain_.tick();
        double oL = 0, oR = 0;
        if (any) quiet_ = 0; else if (quiet_ < (1 << 30)) quiet_++;
        if (quiet_ < quietMax_) {
            for (int j : sharedOrder_) {
                const Mod& m = M_[j];
                double a[2][2] = {{0, 0}, {0, 0}};
                a[0][0] = accL_[j]; a[0][1] = accR_[j];
                for (int s : m.sharedSrc) { a[0][0] += sh(s).oL; a[0][1] += sh(s).oR; }
                MS& st = shared_[m.sidx];
                double yl, yr;
                runMod(m, st, nullptr, 1, a, yl, yr);
                st.oL = yl; st.oR = yr;
            }
            for (int j : outs_) {
                const Mod& m = M_[j];
                double xl = accL_[j], xr = accR_[j];
                for (int s : m.sharedSrc) { xl += sh(s).oL; xr += sh(s).oR; }
                const double lv = m.pv[0] * outScale_;
                oL += xl * lv; oR += xr * lv;
            }
            if (!any && std::fabs(oL) + std::fabs(oR) > 1e-7) quiet_ = 0;   // the tail still rings: keep going
        } else if (quiet_ == quietMax_) { for (MS& s : shared_) clearState(s); clearBuses(); quiet_++; }
        outL = (float)(oL * g); outR = (float)(oR * g);
    }

    void clearBuses() { for (Bus& b : bus_) b.reset(); since_ = 0; }

    // the song's quality: 0 nothing said, 1 high, -1 light (the meaning the effects' p._sq has)
    static int quality(const std::string& q) { return q == "clean" ? 1 : q == "classic" || q == "eco" ? -1 : 0; }
    // how many steps a voice takes per sample: at least twice the usual song rate, four times with high quality
    int osFor() const { return hq_ < 0 ? 1 : sr_ < 64000 ? (hq_ ? 4 : 2) : hq_ && sr_ < 128000 ? 2 : 1; }
    double rateOf(const Mod& m) const { return m.shared ? sr_ : vr_; }

    void modText(Mod& m, const std::string& k, const std::string& v) {
        if (k == "wave") m.wave = waveOf(v, m.t == SUB ? W_SINE : m.t == LFO ? W_SINE : W_SAW);
        else if (k == "type") m.ftype = v == "highpass" ? 1 : v == "bandpass" ? 2 : v == "notch" ? 3 : v == "peaking" ? 4 : 0;
        else if (k == "vowel") { static const char* vw = "aeiou"; for (int q = 0; q < 5; q++) if (!v.empty() && v[0] == vw[q]) m.vowel = q; }
        else if (k == "oct") m.oct = v == "-2" ? -2 : -1;
        else if (k == "e" && m.t == FORM) m.form.load(true, v);
        else if (k == "how") m.loop = v == "loop";
        else if (k == "pitch") m.fixed = v == "fixed";
    }

    // the patch: modules, cables, which run per voice and which once, the knobs
    void build(const JValue& g) {
        std::vector<Mod> M; std::vector<std::string> ids;
        const JValue& mods = g["mods"];
        if (mods.t != JValue::Array) return;
        params_.clear(); params_.push_back({"gain", "Level", "x%", 0, 1, .6});
        std::map<std::string, double> keep;
        for (auto& kv : vals_) if (kv.first == "gain") keep[kv.first] = kv.second;
        for (size_t i = 0; i < mods.a.size(); i++) {
            const JValue& m = mods.a[i];
            Mod d; d.t = typeOf(m["type"].str());
            d.wave = d.t == SUB || d.t == LFO ? W_SINE : W_SAW;
            if (d.t == FORM) d.form.load(false, "");
            if (d.t == IN && m["p"]["port"].t == JValue::Number) d.port = (int)m["p"]["port"].n;
            if (d.t >= 0) {
                d.np = nParams(d.t);
                for (auto& kv : m["p"].o) {
                    if (kv.second.t == JValue::String) modText(d, kv.first, kv.second.s);
                    else if (kv.second.t == JValue::Number && kv.first == "oct") d.oct = kv.second.n <= -1.5 ? -2 : -1;
                }
                for (int k = 0; k < d.np; k++) {
                    const PDef& P = kT[d.t].p[k];
                    const JValue& x = m["p"][P.k];
                    keep[key(i, P.k)] = dsp::clampd(x.t == JValue::Number ? x.n : P.def, P.lo, P.hi);
                }
            }
            if (d.t == SAMP) {   // a new patch keeps the sounds that were there
                d.buf = m["p"]["buf"].str();
                if (i < M_.size() && M_[i].t == SAMP && M_[i].buf == d.buf) { d.L = M_[i].L; d.R = M_[i].R; }
            }
            M.push_back(std::move(d)); ids.push_back(m["id"].str());
        }
        // cables (an output port other than 0 or an input past the module's: ignored, as the app)
        struct C { int a, b, bi; };
        std::vector<C> cab;
        const JValue& cs = g["cables"];
        for (const JValue& c : cs.a) {
            int a = -1, b = -1;
            for (size_t i = 0; i < ids.size(); i++) { if (ids[i] == c["a"].str()) a = (int)i; if (ids[i] == c["b"].str()) b = (int)i; }
            const int ao = (int)c["ao"].num(0), bi = (int)c["bi"].num(0);
            if (a < 0 || b < 0 || ao != 0 || M[a].t < 0 || M[b].t < 0 || M[a].t == OUT || bi < 0 || bi >= kT[M[b].t].nIn) continue;
            cab.push_back({a, b, bi});
        }
        const int nm = (int)M.size();
        // live: has a path to an Output
        std::vector<char> live(nm, 0), whole;
        bool dev = false;
        {
            std::vector<char> l(nm, 0);
            for (int j = 0; j < nm; j++) l[j] = M[j].t == OUT;
            for (bool ch = true; ch;) { ch = false; for (const C& c : cab) if (l[c.b] && !l[c.a]) { l[c.a] = 1; ch = true; } }
            for (int j = 0; j < nm; j++) dev = dev || (l[j] && M[j].t == DEV);
            whole = l;
        }
        levels_ = dev && single_;
        once_.reset(); ports_.clear();
        std::vector<int> portOf(cab.size(), -1);
        if (dev && !single_) {   // the devices, what comes after them, and shared effects and modulators that only feed those: once, behind the voices
            std::vector<char> on(nm, 0), ctl(nm, 1), had(nm, 0);
            for (int j = 0; j < nm; j++) on[j] = whole[j] && M[j].t == DEV;
            for (bool ch = true; ch;) { ch = false; for (const C& c : cab) if (whole[c.b] && on[c.a] && !on[c.b] && M[c.b].t != OUT) { on[c.b] = 1; ch = true; } }
            for (bool ch = true; ch;) {
                ch = false;
                for (int j = 0; j < nm; j++) if (whole[j] && !on[j] && (M[j].t == DELAY || M[j].t == CHORUS || M[j].t == VERB)) {
                    bool all = true, any = false;
                    for (const C& c : cab) if (c.a == j) { any = any || on[c.b]; all = all && (on[c.b] || M[c.b].t == OUT); }
                    if (all && any) { on[j] = 1; ch = true; }
                }
            }
            // a module that only modulates (no sound comes in on any way to it): behind the voices it follows the newest note
            auto moves = [](int t) { return t == NOTE || t == VEL || t == KEY || t == ADSR || t == AD || t == LFO || t == SH || t == DICE; };
            for (const C& c : cab) had[c.b] = 1;
            for (int j = 0; j < nm; j++) ctl[j] = moves(M[j].t) || (had[j] && M[j].t != DEV && M[j].t != OSC && M[j].t != WT && M[j].t != PULSE && M[j].t != SAMP && !isSound(M[j].t));
            for (bool ch = true; ch;) { ch = false; for (const C& c : cab) if (ctl[c.b] && !ctl[c.a]) { ctl[c.b] = 0; ch = true; } }
            std::vector<char> twice(nm, 0);
            for (bool ch = true; ch;) { ch = false; for (const C& c : cab) if (ctl[c.a] && !on[c.a] && !twice[c.a] && (on[c.b] || twice[c.b])) { twice[c.a] = 1; ch = true; } }
            JValue g2 = g, list, cables; cables.t = JValue::Array;
            auto text = [](const std::string& x) { JValue v; v.t = JValue::String; v.s = x; return v; };
            auto number = [](double x) { JValue v; v.t = JValue::Number; v.n = x; return v; };
            auto cable = [&](const std::string& a, const std::string& b, int bi) { JValue v; v.t = JValue::Object; v.o = {{"a", text(a)}, {"ao", number(0)}, {"b", text(b)}, {"bi", number(bi)}}; cables.a.push_back(v); };
            auto name = [](size_t i) { return "@" + std::to_string(i); };   // by place: two modules of one name stay two
            for (auto& kv : g2.o) if (kv.first == "mods") {
                for (size_t i = 0; i < kv.second.a.size(); i++) for (auto& q : kv.second.a[i].o) if (q.first == "id") q.second = text(name(i));
                list = kv.second;
            }
            std::vector<C> stay; std::vector<int> pstay;
            for (const C& c : cab) {
                const bool in = on[c.b] || twice[c.b];
                if ((on[c.a] || twice[c.a]) && (in || (on[c.a] && M[c.b].t == OUT))) cable(name(c.a), name(c.b), c.bi);
                if (on[c.b] && !on[c.a] && !ctl[c.a]) {
                    size_t q = 0; while (q < ports_.size() && (ports_[q].b != c.b || ports_[q].bi != c.bi)) q++;
                    if (q == ports_.size()) { ports_.emplace_back(); ports_[q].b = c.b; ports_[q].bi = c.bi; }
                    stay.push_back(c); pstay.push_back((int)q);
                } else if (!on[c.b] && !on[c.a]) { stay.push_back(c); pstay.push_back(-1); }
            }
            for (size_t q = 0; q < ports_.size(); q++) {
                JValue m, o; m.t = o.t = JValue::Object; o.o = {{"port", number((double)q)}};
                m.o = {{"id", text("@p" + std::to_string(q))}, {"type", text("in")}, {"p", o}};
                list.a.push_back(m); cable("@p" + std::to_string(q), name(ports_[q].b), ports_[q].bi);
            }
            for (auto& kv : g2.o) { if (kv.first == "mods") kv.second = list; if (kv.first == "cables") kv.second = cables; }
            cab = std::move(stay); portOf = std::move(pstay);
            once_.reset(new Grid(true)); once_->outScale_ = outScale_; once_->hq_ = -1; once_->ctx_ = ctx_ ? ctx_ : &ownCtx_;
            once_->build(g2);
            for (size_t i = 0; i < M.size() && i < once_->M_.size(); i++) if (M[i].L) { once_->M_[i].L = M[i].L; once_->M_[i].R = M[i].R; once_->sinc_ = sinc_; }
        }
        for (int j = 0; j < nm; j++) if (M[j].t == OUT) live[j] = 1;
        for (size_t i = 0; i < cab.size(); i++) if (portOf[i] >= 0) live[cab[i].a] = 1;
        for (bool ch = true; ch;) { ch = false; for (const C& c : cab) if (live[c.b] && !live[c.a]) { live[c.a] = 1; ch = true; } }
        // shared: Delay, Chorus and Reverb whose every consumer is shared or an Output (and that feed something)
        std::vector<char> shd(nm, 0);
        for (int j = 0; j < nm; j++) shd[j] = !levels_ && (M[j].t == DELAY || M[j].t == CHORUS || M[j].t == VERB) && live[j];
        for (bool ch = true; ch;) {
            ch = false;
            for (const C& c : cab) if (shd[c.a] && !(shd[c.b] || M[c.b].t == OUT)) { shd[c.a] = 0; ch = true; }
        }
        for (size_t i = 0; i < cab.size(); i++) {
            const C& c = cab[i];
            if (portOf[i] >= 0) continue;
            if (shd[c.a]) M[c.b].sharedSrc.push_back(c.a); else M[c.b].src[c.bi].push_back(c.a);
        }
        // wide (stereo): Pan and Reverb make it, signal inputs pass it on
        for (int pass = 0; pass < nm + 1; pass++)
            for (int j = 0; j < nm; j++) {
                bool w = M[j].t == PAN || M[j].t == VERB || M[j].t == IN || M[j].t == SAMP || M[j].t == DEV;
                if (M[j].t >= 0) for (int b = 0; b < kT[M[j].t].nIn; b++) if (!kT[M[j].t].cvIn[b]) for (int s : M[j].src[b]) w = w || M[s].wide;
                for (int s : M[j].sharedSrc) w = w || M[s].wide;
                M[j].wide = w;
            }
        for (int j = 0; j < nm; j++) for (int s : M[j].src[0]) M[j].srcWide = M[j].srcWide || M[s].wide;
        // order: sources first (a loop's back cable reads the previous sample)
        std::vector<int> order; std::vector<char> mark(nm, 0);
        std::function<void(int)> visit = [&](int j) {
            if (mark[j]) return;
            mark[j] = 1;
            for (int b = 0; b < 2; b++) for (int s : M[j].src[b]) visit(s);
            for (int s : M[j].sharedSrc) visit(s);
            order.push_back(j);
        };
        for (int j = 0; j < nm; j++) visit(j);
        voiceOrder_.clear(); sharedOrder_.clear(); outs_.clear();
        int ns = 0;
        for (int j : order) {
            M[j].live = live[j]; M[j].shared = shd[j];
            if (M[j].t < 0 || !live[j]) continue;
            if (M[j].t == OUT) outs_.push_back(j);
            else if (shd[j]) { M[j].sidx = ns++; sharedOrder_.push_back(j); }
            else voiceOrder_.push_back(j);
        }
        // boundary cables: a voice module feeding a shared module or an Output adds into that one's bus (times velocity)
        ops_.clear(); src_.clear(); toBus_.clear(); bus_.clear();
        for (int j : voiceOrder_) {
            ops_.push_back({j, {(int)M[j].src[0].size(), (int)M[j].src[1].size()}});
            for (int b = 0; b < 2; b++) for (int s : M[j].src[b]) src_.push_back(s);
        }
        if (!levels_) for (size_t i = 0; i < cab.size(); i++) if (const C& c = cab[i]; !shd[c.a] && live[c.a] && (portOf[i] >= 0 || shd[c.b] || M[c.b].t == OUT)) {
            size_t b = 0; while (b < bus_.size() && (bus_[b].to != c.b || bus_[b].port != portOf[i])) b++;
            if (b == bus_.size()) { bus_.emplace_back(); bus_[b].to = c.b; bus_[b].port = portOf[i]; }
            bus_[b].wide = bus_[b].wide || (portOf[i] >= 0 ? M[c.a].wide : M[c.b].wide);
            toBus_.push_back({c.a, (int)b});
        }
        // how long a released voice may ring: the app's relMax (Envelope release x3, Reverb Size x0.8, Delay time x6,
        // a Comb 0.8 s) for what runs in the voice; an AD envelope's own time from the note's start
        double rel = .05, ad = 0;
        for (int j = 0; j < nm; j++) {
            if (M[j].t < 0 || !whole[j]) continue;   // also what stands behind the voices: they ring as long as it needs them
            auto pv = [&](const char* k) { return keep[key(j, k)]; };
            if (M[j].t == ADSR) rel = std::max(rel, pv("r") * 3 + pv("a"));
            if (M[j].t == AD) ad = std::max(ad, pv("a") + pv("d") * 2.5);
            if (!shd[j] && M[j].t == VERB) rel = std::max(rel, pv("size") * .8);
            if (!shd[j] && M[j].t == DELAY) rel = std::max(rel, pv("time") * 6);
            if (M[j].t == COMB) rel = std::max(rel, .8);
        }
        relS_ = rel; adS_ = ad;
        // the knobs: every number of every module; those of a module that reaches no Output, and the modulation
        // amounts of an input with nothing patched in, are fine knobs (they change nothing yet)
        for (int j = 0; j < nm; j++) {
            if (M[j].t < 0) continue;
            for (int k = 0; k < M[j].np; k++) {
                const PDef& P = kT[M[j].t].p[k];
                bool main = whole[j];
                const std::string pk = P.k;
                if ((pk == "fm" && M[j].src[0].empty()) || ((pk == "mod" || pk == "tmod") && M[j].src[1].empty())) main = false;
                if (M[j].t == OUT && pk == "lvl") main = whole[j];
                ParamInfo pi{key(j, P.k), std::string(kT[M[j].t].label) + " " + P.k, "", P.lo, P.hi, P.def};
                pi.main = main;
                params_.push_back(pi);
            }
        }
        level_.clear(); ring_.clear(); ringOf_.assign(nm, -1); outSrc_.clear();
        if (levels_) {
            std::vector<int> pos(nm, 0), lv(nm, 0); int top = 0;
            for (size_t i = 0; i < order.size(); i++) pos[order[i]] = (int)i;
            auto fwd = [&](int a, int b) { return pos[a] < pos[b]; };
            for (int j : order) if (M[j].t >= 0) {
                for (int b = 0; b < 2; b++) for (int a : M[j].src[b]) if (fwd(a, j)) lv[j] = std::max(lv[j], lv[a] + (M[a].t == DEV));
                if (live[j] && M[j].t != OUT) top = std::max(top, lv[j]);
            }
            level_.resize(top + 1);
            auto kept = [&](int a) { if (ringOf_[a] < 0) { ringOf_[a] = (int)ring_.size(); ring_.emplace_back(); } };
            for (int j : voiceOrder_) {
                Level& l = level_[lv[j]];
                auto src = [&](int a) {
                    if (M[a].t != DEV && lv[a] == lv[j] && M[j].t != DEV) return Src{a, 0};
                    kept(a);
                    return Src{a, fwd(a, j) ? 1 : 2};
                };
                l.knobs.push_back(j);
                if (M[j].t == DEV) { l.devs.push_back(j); l.devSrc.emplace_back(); for (int a : M[j].src[0]) l.devSrc.back().push_back(src(a)); continue; }
                l.ops.push_back({j, {(int)M[j].src[0].size(), (int)M[j].src[1].size()}});
                for (int b = 0; b < 2; b++) for (int a : M[j].src[b]) l.src.push_back(src(a));
            }
            for (int j : outs_) for (int a : M[j].src[0]) { kept(a); outSrc_.push_back({j, a}); }
        }
        devs_.clear();
        if (levels_) for (int j : voiceOrder_) if (M[j].t == DEV) {
            devs_.emplace_back(new Dev()); Dev& d = *devs_.back();
            d.j = j;
        }
        given_.assign(nm, {});
        if (levels_) for (auto& d : devs_) { given_[d->j].first = mods.a[d->j]["type"].str().substr(3); given_[d->j].second = mods.a[d->j]["p"]; }
        M_ = std::move(M);
        vals_ = keep;
        accL_.assign(nm, 0); accR_.assign(nm, 0);
        shared_.clear(); shared_.resize(ns);
        for (int j : sharedOrder_) allocState(M_[j], shared_[M_[j].sidx]);
        for (Mod& m : M_) for (dsp::Smoother& s : m.sm) s.setTime(5, sr_);
    }
    static std::string key(size_t i, const char* k) { return "g" + std::to_string(i) + "_" + k; }
    std::string pkey(size_t i, int k) const { return key(i, kT[M_[i].t].p[k].k); }

    void allocState(const Mod& m, MS& s) {
        const double line = m.t == DELAY ? 1.05 : m.t == CHORUS ? .025 : m.t == COMB ? .26 : 0;   // seconds of delay line, at the module's rate
        if (line > 0) for (int c = 0; c < (m.wide ? 2 : 1); c++) s.dl[c].allocate((size_t)(line * rateOf(m)) + 8);
        if ((m.t == NOISE || m.t == VERB) && !m.shared && os_ > 1) s.cross.reset(new Cross()); else s.cross.reset();
        if (isSound(m.t)) s.sound.reset(new Sound()); else s.sound.reset();
        if (m.t == VERB) { s.verb.reset(new Fdn()); s.verb->prepare(sr_, !m.shared && !levels_); }
    }
    void clearState(MS& s) {
        s.ph = s.e = s.hold = s.seed = s.sph = s.oL = s.oR = 0; s.x1[0] = s.x1[1] = s.F1[0] = s.F1[1] = s.cy[0] = s.cy[1] = 0; s.lfc = s.lq = -1; s.stage = 0;
        for (double& p : s.ph5) p = 0;
        for (dsp::Svf& f : s.f) f.reset();
        for (vfilt::Morph& f : s.mo) f.reset();
        for (dsp::DelayLine& d : s.dl) if (!d.buf.empty()) d.reset();
        if (s.verb) s.verb->reset();
        if (s.cross) s.cross->reset(s.verb ? 0 : os_);   // a Noise begins with a fresh sample
    }
    void allocVoices() {
        const int nm = (int)M_.size();
        os_ = osFor(); vr_ = sr_ * os_; ownCtx_.sampleRate = sr_;
        for (Mod& m : M_) m.stale = true;
        clearBuses();
        for (V& v : v_) {
            v.on = false; v.st.clear(); v.st.resize(nm); v.oL.assign(nm, 0); v.oR.assign(nm, 0);
            if (!single_ || &v == v_) for (int j : voiceOrder_) allocState(M_[j], v.st[j]);
        }
        for (int j : sharedOrder_) allocState(M_[j], shared_[M_[j].sidx]);
        makeDevices();
        if (once_) { once_->hq_ = -1; once_->prepare(sr_); once_->start(60, 0); once_->keyUp(-1); }
        relN_ = (long long)(relS_ * sr_); adN_ = (long long)(adS_ * sr_);
        quietMax_ = (long long)(2.2 * sr_);   // longer than the longest Delay time: echoes 1 s apart keep it going
    }

    // the patch's devices, made off the audio thread and kept until the patch changes
    void makeDevices() {
        if (!levels_ || !ctx_ || sr_ <= 0) return;
        for (auto& d : devs_) {
            if (d->p) continue;
            const auto& what = given_[d->j]; auto it = deviceRegistry().find(what.first);
            d->step = 1 / (.01 * sr_);
            d->turn("omx", what.second["omx"].num(100)); d->mix = d->to;
            if (it == deviceRegistry().end()) continue;   // not in this program: the sound goes past it
            d->p = it->second(*ctx_);
            JValue v = what.second; if (v.t != JValue::Object) { v = JValue(); v.t = JValue::Object; }
            for (const FxDefault* q = kFxDefaults; q->type; q++) if (what.first == q->type && v[q->key].t == JValue::Undefined) { JValue x; x.t = JValue::Number; x.n = q->v; v.o.emplace_back(q->key, x); }   // as Chain::withDefaults
            d->p->init(v); d->p->ready();
            for (auto& kv : v.o) if (kv.second.t == JValue::Number) if (const int i = d->p->numIdx(kv.first); i >= 0) d->dials.push_back({kv.first, i, kv.second.n});
        }
    }
    // the newest key, for what stands behind the voices: it starts its envelopes again
    void key(int pitch, double vel, double f0) {
        V& v = v_[0]; down_[pitch & 127] = 1;
        v.pitch = pitch; v.vel = vel; v.f0 = f0; v.age = 0; v.off = -1;
        for (int j : voiceOrder_) if (M_[j].t == ADSR || M_[j].t == AD) v.st[j].stage = 0;
    }
    void keyUp(int pitch) {   // -1: all of them
        if (pitch < 0) std::fill(down_, down_ + 128, 0); else down_[pitch & 127] = 0;
        for (char c : down_) if (c) return;
        if (v_[0].off < 0) v_[0].off = v_[0].age;
    }
    // behind the voices: what it makes is added. It rests 10 s after the last sound
    void behind(const std::vector<Port>& in, double bpm, double beat0, long songAt, const double* pm, bool any, float* L, float* R, int n) {
        if (any) still_ = 0; else if (still_ > 10 * sr_) return;
        in_ = &in; ownCtx_.bpm = bpm; ownCtx_.beat0 = beat0; songAt_ = songAt;
        if (ctx_ != &ownCtx_) { ctx_->bpm = bpm; ctx_->beat0 = beat0; }
        float l[kRun], r[kRun], pk = 0;
        renderLevels(l, r, n, pm);
        for (int i = 0; i < n; i++) { L[i] += l[i]; R[i] += r[i]; pk = std::max(pk, std::max(std::fabs(l[i]), std::fabs(r[i]))); }
        still_ = pk > 1e-6f ? 0 : still_ + n;
        in_ = nullptr;
    }
    void renderLevels(float* L, float* R, int n, const double* pm) {
        double& clock = RenderContext::ThreadFrame::v(); const double was = clock, from = pm ? (double)songAt_ : was;
        V& v = v_[0]; v.k = 1;
        for (int at = 0; at < n; at += kRun) {
            const int len = std::min(kRun, n - at); const long long age = v.age;
            inBase_ = at; clock = from + at;
            for (Level& l : level_) {
                for (int i = 0; i < len; i++) {
                    for (int j : l.knobs) { Mod& m = M_[j]; bool mv = m.stale; for (int k = 0; k < m.np; k++) { const double x = m.sm[k].tick(); if (x != m.pv[k]) { m.pv[k] = x; mv = true; } } if (mv) derive(m); }
                    v.age = age + i; at_ = i;
                    const Src* s = l.src.data();
                    for (const Op& op : l.ops) {
                        double a[2][2] = {{0, 0}, {0, 0}}, yl, yr;
                        for (int b = 0; b < 2; b++) for (const Src* e = s + op.n[b]; s != e; s++) take(v, *s, i, a[b][0], a[b][1]);
                        runMod(M_[op.j], v.st[op.j], &v, pm ? pm[at + i] : 1, a, yl, yr);
                        v.oL[op.j] = yl; v.oR[op.j] = yr;
                        if (const int q = ringOf_[op.j]; q >= 0) { const int w = (ringAt_ + i) & (2 * kRun - 1); ring_[q].x[0][w] = (float)yl; ring_[q].x[1][w] = (float)yr; }
                    }
                }
                for (size_t q = 0; q < l.devs.size(); q++) {
                    Dev* d = nullptr; for (auto& x : devs_) if (x->j == l.devs[q]) d = x.get();
                    for (int i = 0; i < len; i++) { double a = 0, b = 0; for (const Src& s : l.devSrc[q]) take(v, s, i, a, b); d->in[0][i] = (float)a; d->in[1][i] = (float)b; }
                    if (d->p) d->p->process(d->in[0], d->in[1], d->out[0], d->out[1], len);
                    Ring* g = ringOf_[d->j] >= 0 ? &ring_[ringOf_[d->j]] : nullptr;
                    for (int i = 0; i < len; i++) {
                        if (d->mix != d->to) d->mix = d->mix < d->to ? std::min(d->to, d->mix + d->step) : std::max(d->to, d->mix - d->step);
                        if (g) for (int c = 0; c < 2; c++) {
                            const float x = d->in[c][i], y = d->p ? d->out[c][i] : x;
                            g->x[c][(ringAt_ + i) & (2 * kRun - 1)] = std::isfinite(y) ? (float)(x + (y - x) * d->mix) : 0.f;
                        }
                    }
                }
            }
            for (int i = 0; i < len; i++) {
                double l = 0, r = 0; const double g = gain_.tick();
                for (int j : outs_) M_[j].pv[0] = M_[j].sm[0].tick();
                for (const auto& o : outSrc_) { const Ring& q = ring_[ringOf_[o.second]]; const int w = (ringAt_ + i) & (2 * kRun - 1); const double lv = M_[o.first].pv[0] * outScale_; l += q.x[0][w] * lv; r += q.x[1][w] * lv; }
                L[at + i] = (float)(l * g); R[at + i] = (float)(r * g);
            }
            v.age = age + len; ringAt_ = (ringAt_ + len) & (2 * kRun - 1);
        }
        clock = was;
        if ((since_ += n) >= kFlush) { since_ = 0; for (auto& d : devs_) if (d->p) d->p->flushTiny(); }
    }
    void take(const V& v, const Src& s, int i, double& l, double& r) const {
        if (!s.from) { l += v.oL[s.s]; r += v.oR[s.s]; return; }
        const Ring& q = ring_[ringOf_[s.s]]; const int w = (ringAt_ + i + (s.from == 2 ? kRun : 0)) & (2 * kRun - 1);
        l += q.x[0][w]; r += q.x[1][w];
    }

    void start(int pitch, double vel) {
        V* slot = nullptr; int live = 0;
        for (V& v : v_) if (v.on && !v.fade) live++;
        for (V& v : v_) if (!v.on) { slot = &v; break; }
        if (live >= kPoly || !slot) {
            V* old = nullptr;
            for (V& v : v_) if (v.on && !v.fade && (!old || v.born < old->born)) old = &v;
            if (old) old->fade = old->fadeN = std::max(1, (int)(.003 * sr_));
            if (!slot) { slot = old; slot->on = false; }
        }
        V& v = *slot;
        v.on = true; v.fade = 0; v.pitch = pitch; v.vel = vel; v.f0 = dsp::mtof(tuned(pitch)); v.age = 0; v.off = -1; v.born = ++age_;
        v.end = 1LL << 60;
        for (int j : voiceOrder_) {
            MS& s = v.st[j]; clearState(s);
            s.rng.seed(0x51A7u + 2654435761u * (uint32_t)age_ + 40503u * (uint32_t)j);
            if (M_[j].t == DICE) s.hold = s.rng.next();
            if (M_[j].t == SUPER) for (int k = 0; k < 5; k++) s.ph5[k] = wrap1(.137 + .618034 * k + .31 * (s.rng.next() + 1));
            if (s.sound) s.sound->start(vr_, s.rng.s);
            if (M_[j].t == SH) { s.seed = pitch * 7.13; s.sph = 1; }   // the app's own random sequence, a new value at once
        }
        for (size_t j = 0; j < v.oL.size(); j++) v.oL[j] = v.oR[j] = 0;
    }

    // a voice's next sample: its level (velocity and fade). False when it has ended
    bool step(V& v) {
        double fadeG = 1;
        if (v.fade) { fadeG = (double)v.fade / v.fadeN; if (--v.fade == 0) v.on = false; }
        else if (v.age >= v.end) { v.fade = v.fadeN = std::max(1, (int)(.005 * sr_)); }
        v.k = v.vel * fadeG;
        return v.on;
    }
    // one step of a voice at the voices' own rate; at: where it lands in the run
    void runVoice(V& v, double pm, int at) {
        double *oL = v.oL.data(), *oR = v.oR.data();
        const int* s = src_.data();
        at_ = at;
        for (const Op& op : ops_) {
            double a[2][2] = {{0, 0}, {0, 0}}, yl, yr;
            for (int b = 0; b < 2; b++) for (const int* e = s + op.n[b]; s != e; s++) { a[b][0] += oL[*s]; a[b][1] += oR[*s]; }
            runMod(M_[op.j], v.st[op.j], &v, pm, a, yl, yr);
            oL[op.j] = yl; oR[op.j] = yr;
        }
        for (const auto& c : toBus_) { Bus& b = bus_[c.second]; b.x[0][at] += oL[c.first] * v.k; b.x[1][at] += oR[c.first] * v.k; }
    }

    // what a module makes of its knobs (Mod::c), at the rate it runs at
    void derive(Mod& m) {
        m.stale = false;
        const double* P = m.pv; const double sr = rateOf(m); double* c = m.c;
        switch (m.t) {
            case NOTE: c[0] = 1 - std::exp(-1 / (.002 * sr)); break;
            case OSC: c[0] = std::exp2(P[0] / 12); break;
            case PULSE: case WT: case SUPER: c[0] = std::exp2(P[1] / 12); if (m.t == SUPER) for (int k = 0; k < 5; k++) c[k + 1] = std::exp2((k - 2) / 2.0 * P[0] / 1200); break;
            // Web Audio's low and high pass take their Q in dB (the resonance peak); band pass, notch and peak a plain Q
            case FILT: case LADDER: c[0] = 1 / dsp::clampd(m.t == LADDER || m.ftype <= 1 ? std::pow(10.0, P[1] / 20) : P[1], .025, 100); c[1] = 1 / std::pow(10.0, .6 / 20); break;
            case SOUND: case SOUND + 1: case SOUND + 2: case SOUND + 3: case SOUND + 4: case SOUND + 5: case SOUND + 6: case SOUND + 7: case SOUND + 8: case SOUND + 9: case SOUND + 10: c[0] = std::exp2(P[2] / 12); break;
            case SAMP: {   // where it starts, where a loop's join begins and how long that join is (10 ms at most), the speed, the level
                const double N = m.L ? (double)m.L->size() : 0;
                c[0] = P[0] / 100 * std::max(0.0, N - .01 * sr_); c[1] = std::min(.01 * sr_, (N - c[0]) / 4); c[2] = N - c[1];
                c[3] = std::exp2(P[1] / 12) * sr_ / sr; c[4] = P[2] / 100; c[5] = 1 / (.002 * sr); break;
            }
            case MORPH: c[0] = vfilt::qOf(P[2] / 100); break;
            case FOLD: c[0] = 1 + P[0] / 100 * 6; c[1] = c[0] * dsp::kPi / 2; break;
            case DRIVE: c[0] = 1 + P[0] / 100 * 20; c[1] = std::tanh(c[0]); break;
            case CRUSH: c[0] = std::exp2(P[0]); break;
            case FOLLOW: c[0] = 1 - std::exp(-1 / (std::max(.0005, P[0]) * sr)); c[1] = 1 - std::exp(-1 / (std::max(.0005, P[1]) * sr)); break;
            case ADSR: c[0] = 1 / std::max(1.0, P[0] * sr); c[1] = std::exp(-1 / ((P[1] / 3 + .001) * sr)); c[2] = std::exp(-1 / ((P[3] / 3 + .001) * sr)); break;
            case AD: c[0] = 1 / std::max(1.0, P[0] * sr); c[1] = std::exp(-1 / ((P[1] / 3 + .001) * sr)); break;
            default: break;
        }
    }
    // a Sample's sound at x, read band-limited at any speed; a loop's join fades its beginning in over its end
    void sampleAt(const Mod& m, double x, double d, double& l, double& r) const {
        const std::vector<float>&A = *m.L, &B = *m.R; const long N = (long)A.size();
        auto get = [&](double at, double& gl, double& gr) {
            if (at >= N + 32) { gl = gr = 0; return; }
            auto rd = [&](const std::vector<float>& b) { return dsp::sincRead(*sinc_, [&](long k) -> double { return k < 0 || k >= N ? 0 : b[(size_t)k]; }, at, d, b.data(), N); };
            gl = rd(A); gr = &A == &B ? gl : rd(B);
        };
        get(x, l, r);
        if (m.loop && x > m.c[2]) {
            const double w = std::min(1.0, (x - m.c[2]) / m.c[1]); double hl, hr;
            get(m.c[0] + x - m.c[2], hl, hr); l += (hl - l) * w; r += (hr - r) * w;
        }
    }
    static double onward(const Mod& m, double x, double d) {
        x += d;
        if (!m.loop) return x;
        const double N = m.c[2] + m.c[1], len = m.c[2] - m.c[0];   // the end plays the beginning by then: on from behind the join
        return x >= N ? (len > 1 ? m.c[0] + m.c[1] + std::fmod(x - N, len) : m.c[0]) : x;
    }
    // a filter's cutoff (g = tan(pi fc / rate)) and resonance (k = 1 / Q): dsp::Svf::set without a tangent for each filter
    static void coef(dsp::Svf& f, double g, double k) { f.A = 1; f.g = g; f.k = k; f.a1 = 1.0 / (1.0 + g * (g + k)); f.a2 = g * f.a1; f.a3 = g * f.a2; }

    // one module, one sample. a[input][channel]: what the cables bring. A control input reads the left channel.
    void runMod(const Mod& m, MS& s, const V* v, double pm, double a[2][2], double& yl, double& yr) {
        const double* P = m.pv; const double* c = m.c;
        const double f = v ? v->f0 * pm : 440, sr = v ? vr_ : sr_;
        yl = yr = 0;
        switch (m.t) {
            case NOTE: {   // the gate: 1 while the key is down (a 2 ms edge)
                const double tgt = v->off < 0 ? 1 : 0;
                s.e += (tgt - s.e) * c[0];
                yl = yr = s.e; return;
            }
            case VEL: yl = yr = v->vel; return;
            case DICE: yl = yr = s.hold; return;
            case KEY: yl = yr = (v->pitch - 60) / 48.0 * P[0] * 2; return;
            case OSC: case PULSE: case WT: {
                const int fmK = m.t == OSC ? 1 : 2;
                const double base = f * c[0], fr = base + a[0][0] * f * P[fmK] / 100 * 3;
                const double dt = fr / sr, adt = std::min(.5, std::fabs(dt));
                double y;
                if (m.t == OSC) y = oscWave(m.wave, s.ph, adt);
                else if (m.t == WT) { const double mo = P[0] + a[1][0]; y = std::sin(dsp::kTau * s.ph) * (1 - mo) + oscWave(W_SAW, s.ph, adt) * mo; }
                else {   // the app's band-limited pulse: no DC, its peak at 1
                    const double d = dsp::clampd(P[0] / 100, .05, .95);
                    double t2 = s.ph + 1 - d; if (t2 >= 1) t2 -= 1;
                    const double sq = (s.ph < d ? 1.0 : -1.0) + dsp::polyBlep(s.ph, adt) - dsp::polyBlep(t2, adt);
                    y = (sq - (2 * d - 1)) / std::max(2 - 2 * d, 2 * d);
                }
                s.ph = wrap1(s.ph + std::max(-.5, std::min(.5, dt)));
                yl = yr = y; return;
            }
            case SUB: {
                const double dt = std::min(.48, f * (m.oct == -2 ? .25 : .5) / sr);
                yl = yr = oscWave(m.wave == W_SQUARE ? W_SQUARE : m.wave == W_TRI ? W_TRI : W_SINE, s.ph, dt);
                s.ph = wrap1(s.ph + dt); return;
            }
            case SUPER: {
                const double base = f * c[0];
                double y = 0;
                for (int k = 0; k < 5; k++) {
                    const double dt = std::min(.48, base * c[k + 1] / sr);
                    y += oscWave(W_SAW, s.ph5[k], dt);
                    s.ph5[k] = wrap1(s.ph5[k] + dt);
                }
                yl = yr = y * .35; return;
            }
            case NOISE: {   // white at the song's rate and brought up: as loud, and as white, as at that rate, and nothing above it for a Drive to fold
                if (!s.cross) { yl = yr = s.rng.next(); return; }
                Cross& x = *s.cross;
                if (x.n >= os_) { x.o[0].up(os_, s.rng.next(), x.out[0]); x.n = 0; }
                yl = yr = x.out[0][x.n++]; return;
            }
            case FILT: case LADDER: {
                const double fc = dsp::clampd(P[0] + a[1][0] * P[0] * P[2] / 100 * 6, 10, sr * .45);
                const bool lad = m.t == LADDER;
                const int ft = lad ? 0 : m.ftype;
                if (fc != s.lfc || c[0] != s.lq) {
                    s.lfc = fc; s.lq = c[0];
                    const double g = std::tan(dsp::kPi * fc / sr);
                    coef(s.f[0], g, lad ? c[1] : c[0]); coef(s.f[1], g, c[0]);
                    if (lad && m.wide) { coef(s.f[2], g, c[1]); coef(s.f[3], g, c[0]); }
                }
                if (ft == 4) { yl = a[0][0]; yr = a[0][1]; return; }   // a peaking filter at 0 dB gain passes the sound (the app's too)
                const dsp::Svf::Mode md = ft == 1 ? dsp::Svf::HP : ft == 2 ? dsp::Svf::BP : ft == 3 ? dsp::Svf::Notch : dsp::Svf::LP;
                if (lad) {
                    yl = s.f[1].tickMode(s.f[0].tickMode(a[0][0], md), md);
                    yr = m.wide ? s.f[3].tickMode(s.f[2].tickMode(a[0][1], md), md) : yl;
                } else {
                    yl = s.f[0].tickMode(a[0][0], md);
                    yr = m.wide ? s.f[1].tickMode(a[0][1], md) : yl;
                }
                return;
            }
            case MORPH: {   // the Type and the cutoff both follow the one control input, each by its own amount
                const double fc = dsp::clampd(P[1] + a[1][0] * P[1] * P[4] / 100 * 6, 10, sr * .45), ty = dsp::clampd((P[0] + a[1][0] * P[3]) / 100, 0, 1);
                if (fc != s.lfc || c[0] != s.lq) { s.mc.tune(fc, c[0], sr); s.mc.type(ty, c[0]); s.lfc = fc; s.lq = c[0]; s.e = ty; }
                else if (ty != s.e) { s.mc.type(ty, c[0]); s.e = ty; }
                yl = s.mo[0].tick(s.mc, a[0][0]); yr = m.wide ? s.mo[1].tick(s.mc, a[0][1]) : yl;
                return;
            }
            case SAMP: {   // e: where it plays; sph: where it played before a Trigger, lq: how much of that is left
                if (!m.L) return;
                const double N = (double)m.L->size(), d = std::min(64.0, c[3] * (m.fixed ? pm : f / 261.6255653005986));
                if (s.lfc < 0) { s.lfc = 1; s.e = c[0]; s.lq = 0; s.hold = 1; }
                if (a[0][0] < .4) s.hold = 0;
                else if (a[0][0] >= .5 && s.hold == 0) { s.hold = 1; s.sph = s.e; s.lq = 1; s.e = c[0]; }
                sampleAt(m, s.e, d, yl, yr); s.e = onward(m, s.e, d);
                if (s.lq > 0) {
                    double ol, orr; sampleAt(m, s.sph, d, ol, orr); s.sph = onward(m, s.sph, d);
                    yl += (ol - yl) * s.lq; yr += (orr - yr) * s.lq; s.lq = std::max(0.0, s.lq - c[5]);
                }
                if (!m.loop && s.e > N) s.e = N + 64;
                yl *= c[4]; yr *= c[4]; return;
            }
            case COMB: {   // Karplus: the loop holds one period (less the damping filter's own delay)
                const double fr = std::max(4.0, f * P[0]), fb = std::min(.985, P[1] / 100), damp = P[2];
                if (damp != s.lfc) { s.lfc = damp; s.f[0].set(damp, .5, sr); s.f[1].set(damp, .5, sr); }
                const double d = std::max(2.0, sr / fr - sr / (dsp::kPi * damp));
                for (int c = 0; c < (m.wide ? 2 : 1); c++) {
                    const double out = s.dl[c].read(d);
                    s.dl[c].push(a[0][c] + fb * s.f[c].tickMode(out, dsp::Svf::LP));
                    (c ? yr : yl) = .5 * (a[0][c] + out);
                }
                if (!m.wide) yr = yl;
                return;
            }
            case FMT: {
                if (P[0] != s.lq) { s.lq = P[0]; for (int k = 0; k < 3; k++) { s.f[k].set(kVowel[m.vowel][k], P[0], sr, dsp::Svf::BP); s.f[k + 3].set(kVowel[m.vowel][k], P[0], sr, dsp::Svf::BP); } }
                for (int c = 0; c < (m.wide ? 2 : 1); c++) {
                    double y = 0;
                    for (int k = 0; k < 3; k++) y += s.f[k + 3 * c].tickMode(a[0][c], dsp::Svf::BP);
                    (c ? yr : yl) = 2.2 * y;
                }
                if (!m.wide) yr = yl;
                return;
            }
            case FOLD: case DRIVE: {   // the app's curves (input range +-4), first-order antiderivative anti-aliasing
                // That anti-aliasing is a two-point average, which lowers the top. Above the song's rate dsp::AdaaFlat's
                // one-pole takes all of it back (flat to 20 kHz; what it lifts near half the running rate, the voices' way
                // down removes). At the song's rate (1x) that would lift what folds back, so there it is task SE4's milder
                // y = 1.5 x - 0.5 y: 1 dB down at 15 kHz, 4 dB at 20 kHz. Neither ever passes more than 1 together with the
                // average, at any frequency, so a patch that feeds back gains nothing; and neither adds a delay, so
                // cables that run beside the module still line up.
                const bool fold = m.t == FOLD;
                const double b = os_ > 1 ? .9 : .5;
                if (c[0] != s.lq) { s.lq = c[0]; for (int ch = 0; ch < 2; ch++) s.F1[ch] = fold ? std::cos(s.x1[ch] * c[1]) : dsp::sat::tanhAD(s.x1[ch] * c[0]); }   // the knob moved: the last sample's value on the new curve
                for (int ch = 0; ch < (m.wide ? 2 : 1); ch++) {
                    const double x = dsp::clampd(a[0][ch], -4, 4), x1 = s.x1[ch], F1 = s.F1[ch];
                    double F = F1, y;
                    if (x != x1) { F = fold ? std::cos(x * c[1]) : dsp::sat::tanhAD(x * c[0]); s.x1[ch] = x; s.F1[ch] = F; }
                    if (std::fabs(x - x1) < 1e-6) y = fold ? std::sin(.5 * (x + x1) * c[1]) : std::tanh(.5 * (x + x1) * c[0]);
                    else y = fold ? (F1 - F) / (c[1] * (x - x1)) : (F - F1) / (c[0] * (x - x1));
                    if (!fold) y /= c[1];
                    y = (1 + b) * y - b * s.cy[ch]; s.cy[ch] = os_ > 1 ? dsp::flush(y) : y;   // (the 1x form dies away by itself in a few samples)
                    (ch ? yr : yl) = y;
                }
                if (!m.wide) yr = yl;
                return;
            }
            case CRUSH: {
                const double st = c[0];
                yl = std::floor(dsp::clampd(a[0][0], -1, 1) * st + .5) / st;
                yr = m.wide ? std::floor(dsp::clampd(a[0][1], -1, 1) * st + .5) / st : yl;
                return;
            }
            case RING: {
                const double c = std::sin(dsp::kTau * s.ph);
                s.ph = wrap1(s.ph + std::min(.48, f * P[0] / sr));
                yl = a[0][0] * c; yr = a[0][1] * c; return;
            }
            case ADSR: {   // linear attack, then the app's setTarget curves (time constants d/3 and r/3)
                const double su = P[2];   // (the note's times, off and age, count the song's samples)
                if (s.stage == 0) { s.e += c[0]; if (s.e >= 1) { s.e = 1; s.stage = 1; } }
                if (s.stage == 1) s.e = su + (s.e - su) * c[1];
                if (v->off >= 0 && v->age >= std::max(v->off, (long long)((P[0] + .005) * sr_))) s.stage = 2;
                if (s.stage == 2) s.e = dsp::flush(s.e * c[2]);
                yl = yr = s.e; return;
            }
            case AD: {
                if (s.stage == 0) { s.e += c[0]; if (s.e >= 1) { s.e = 1; s.stage = 1; } }
                else s.e = dsp::flush(s.e * c[1]);
                yl = yr = s.e; return;
            }
            case LFO: {
                yl = yr = oscWave(m.wave, s.ph, 0);
                s.ph = wrap1(s.ph + P[0] / sr); return;
            }
            case SH: {   // the app's sequence: seed = (seed x 9301 + 49297) mod 233280, a value every 1/rate
                if (s.sph >= 1) { s.sph -= std::floor(s.sph); s.seed = std::fmod(s.seed * 9301 + 49297, 233280.0); s.hold = s.seed / 233280 * 2 - 1; }
                s.sph += P[0] / sr;
                yl = yr = s.hold; return;
            }
            case IN: {   // the track's sound (the Grid as an effect; as an instrument: silence). The effect runs at the song's rate
                if (m.port >= 0) { if (in_) { const Port& q = (*in_)[(size_t)m.port]; yl = q.x[0][at_]; yr = q.x[1][at_]; } return; }
                if (inL_) { yl = inL_[inBase_ + at_]; yr = inR_[inBase_ + at_]; }
                return;
            }
            case FOLLOW: {
                const double x = .5 * (std::fabs(a[0][0]) + std::fabs(a[0][1]));
                s.e += (x - s.e) * (x > s.e ? c[0] : c[1]); s.e = dsp::flush(s.e);
                yl = yr = std::min(1.0, s.e * P[2]); return;
            }
            case VCA: {
                const double gn = m.src[1].empty() ? 1 : a[1][0];
                yl = a[0][0] * gn; yr = a[0][1] * gn; return;
            }
            case MIX: yl = (a[0][0] + a[1][0]) * .7; yr = (a[0][1] + a[1][1]) * .7; return;
            case FORM:   // y: kept in x1, each side its own
                yl = s.x1[0] = dsp::flush(m.form.run(a[0][0], a[1][0], P[0], P[1], s.x1[0]));
                yr = m.wide ? s.x1[1] = dsp::flush(m.form.run(a[0][1], a[1][0], P[0], P[1], s.x1[1])) : yl;
                return;
            case ATTEN: yl = a[0][0] * P[0]; yr = a[0][1] * P[0]; return;
            case SLEW: {
                const double fc = 1 / (dsp::kTau * P[0]);
                if (fc != s.lfc) { s.lfc = fc; s.f[0].set(fc, .707, sr); s.f[1].set(fc, .707, sr); }
                yl = s.f[0].tickMode(a[0][0], dsp::Svf::LP);
                yr = m.wide ? s.f[1].tickMode(a[0][1], dsp::Svf::LP) : yl;
                return;
            }
            case DELAY: {   // out = in + the echoes. A new time crossfades (8 ms) from the old tap to the new one: no
                            // pitch sweep, no click (the time knob's own target, not its glide)
                const double fb = P[1] / 100, want = std::max(2.0, m.sm[0].target * sr);
                if (s.lfc < 0) { s.lfc = want; s.lq = want; s.e = 1; }
                if (s.e >= 1 && want != s.lq) { s.lfc = s.lq; s.lq = want; s.e = 0; }
                const double xf = s.e;
                for (int c = 0; c < (m.wide ? 2 : 1); c++) {
                    const double e = xf >= 1 ? s.dl[c].read(s.lq) : (1 - xf) * s.dl[c].read(s.lfc) + xf * s.dl[c].read(s.lq);
                    s.dl[c].push(a[0][c] + fb * e);
                    (c ? yr : yl) = a[0][c] + e;
                }
                if (xf < 1) s.e = std::min(1.0, xf + 1 / (.008 * sr));
                if (!m.wide) yr = yl;
                return;
            }
            case CHORUS: {
                const double l = std::sin(dsp::kTau * s.ph);
                s.ph = wrap1(s.ph + P[0] / sr);
                const double d = (.014 + l * .006 * P[1] / 100) * sr, w = P[2] / 100;
                for (int c = 0; c < (m.wide ? 2 : 1); c++) {
                    s.dl[c].push(a[0][c]);
                    (c ? yr : yl) = a[0][c] + w * s.dl[c].read(d);
                }
                if (!m.wide) yr = yl;
                return;
            }
            case PAN: {
                const double pn = dsp::clampd(P[0] + (m.src[1].empty() ? 0 : a[1][0] * P[1] / 100), -1, 1);
                // the source is wide when what comes in is: Web Audio's stereo panner rules for both cases
                if (!m.srcWide) { const double x = (pn + 1) * .5 * dsp::kPi / 2; yl = a[0][0] * std::cos(x); yr = a[0][0] * std::sin(x); }
                else if (pn <= 0) { const double x = (pn + 1) * dsp::kPi / 2; yl = a[0][0] + a[0][1] * std::cos(x); yr = a[0][1] * std::sin(x); }
                else { const double x = pn * dsp::kPi / 2; yl = a[0][0] * std::cos(x); yr = a[0][1] + a[0][0] * std::sin(x); }
                return;
            }
            case VERB: {
                double wl, wr;
                if (!s.cross) s.verb->tick(a[0][0], a[0][1], P[0], wl, wr);
                else {   // in a voice: the room itself runs at the song's rate, the dry sound stays as it is
                    Cross& x = *s.cross; const int i = x.n;
                    x.in[0][i] = a[0][0]; x.in[1][i] = a[0][1]; wl = x.out[0][i]; wr = x.out[1][i];
                    if (++x.n == os_) {
                        double l, r; x.n = 0;
                        s.verb->tick(x.o[0].down(os_, x.in[0]), x.o[1].down(os_, x.in[1]), P[0], l, r);
                        x.o[0].up(os_, l, x.out[0]); x.o[1].up(os_, r, x.out[1]); x.tidy();
                    }
                }
                const double w = P[1] / 100;
                yl = a[0][0] + w * wl; yr = a[0][1] + w * wr; return;
            }
            default: {
                if (!s.sound) return;
                Sound& q = *s.sound;
                if (q.at >= Sound::kPiece) {
                    MacroOsc::In in; in.engine = kSound[m.t - SOUND]; in.x = (float)(P[0] / 100 + a[0][0]); in.y = (float)(P[1] / 100 + a[1][0]);
                    in.hz = std::min(.42 * sr_, f * c[0]); in.note = tuned(v->pitch) + P[2]; in.mask = key_;
                    q.osc.render(in, q.b, Sound::kPiece); q.at = 0;
                }
                yl = yr = q.b[q.at++] * kSoundGain[m.t - SOUND]; return;
            }
        }
    }

    std::vector<ParamInfo> params_;
    std::vector<Mod> M_;
    std::vector<int> voiceOrder_, sharedOrder_, outs_;
    std::vector<Op> ops_;
    std::vector<int> src_;
    std::vector<std::pair<int, int>> toBus_;   // voice module, bus
    std::vector<Bus> bus_;
    std::vector<MS> shared_;
    std::vector<double> accL_, accR_;
    V v_[kSlots];
    dsp::Smoother gain_;
    double relS_ = .5, adS_ = 0;
    // whole devices (see the top): one voice in levels, or the part behind the voices
    bool single_ = false, levels_ = false;
    std::unique_ptr<Grid> once_; std::vector<Port> ports_; const std::vector<Port>* in_ = nullptr; double pmRun_[kRun] = {};
    std::vector<Level> level_; std::vector<Ring> ring_; std::vector<int> ringOf_; std::vector<std::pair<int, int>> outSrc_; int ringAt_ = 0;
    std::vector<std::unique_ptr<Dev>> devs_; std::vector<std::pair<std::string, JValue>> given_;
    RenderContext ownCtx_; RenderContext* ctx_ = &ownCtx_; long songAt_ = 0; double still_ = 1e18; char down_[128] = {};
    const dsp::SincBank* sinc_ = nullptr;   // built off the audio thread, with the first sound given
    uint16_t key_ = 0xFFF;
    int hq_ = 0, os_ = 2, since_ = 0;   // the song's quality; steps a voice takes per sample; samples since the last flush
    double vr_ = 96000;                 // the voices' own rate
    long long relN_ = 0, adN_ = 0, quiet_ = 0, quietMax_ = 0;
    unsigned long age_ = 0;
};

class GridAsEffect : public Grid, public GridEffect {
public:
    GridAsEffect() : Grid(true) {}
    void load(const JValue& p, double sampleRate, RenderContext* c) override {
        if (c) ctx_ = c;
        ownCtx_.sampleRate = sampleRate;
        outScale_ = 1;
        setJson(p);
        hq_ = -1;          // the song's rate: sample exact, nothing late
        set("gain", 1);
        prepare(sampleRate);
        start(60, 1.0);    // the one voice, held for as long as the effect is there
    }
    void knob(const std::string& key, double v) override { set(key, v); }
    void sound(size_t i, std::shared_ptr<const std::vector<float>> L, std::shared_ptr<const std::vector<float>> R) override { setZoneSample(i, L, R); }
    void render(const float* L, const float* R, float* oL, float* oR, int n) override {
        inL_ = L; inR_ = R;
        renderSpan(oL, oR, n);
        inL_ = inR_ = nullptr;
    }
    int latency() const override { int n = 0; for (auto& d : devs_) if (d->p) n += d->p->addedLatency(); return n; }
};

}  // namespace

std::unique_ptr<GridEffect> makeGridEffect() { return std::make_unique<GridAsEffect>(); }

REGISTER_AL_INSTRUMENT("grid", Grid);

}  // namespace inst
}  // namespace al
