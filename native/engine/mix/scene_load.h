// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// The scene loader (task NB): a mixer scene (JSON, the format albus.cpp describes) into a BusGraph. Shared by albus
// (offline renders, every check) and alengine (the bridge: the engine plays the project the page sends).
// Lenient mode (the bridge): a device or instrument the engine has no native version of yet is left out and named in
// `skipped`, so a real song plays with what there is; the checks use strict mode, where it is an error.
// Audio clips (the bridge): "aclips":[{"file":"k.wav","at":beat,"off":seconds,"dur":seconds,"gain":1,"fi":s,"fo":s,"ki":1,"ko":1,"si":0,"so":0}] on a node (with an instrument too: they join behind it, before the devices; "ain":true hands them to an instrument that listens instead); the
// file is a 32-bit float WAV (mono or stereo), read once per load (and kept in `cache` across loads), resampled
// (dsp/al_resample.h, its fine grade) when its rate is not the graph's.
#pragma once
#include "../../common/json.h"
#include "../../common/wav.h"
#include "../core/json_value.h"
#include "bus_graph.h"
#include "../../dsp/al_resample.h"
#include "scene_doc.h"
#include "../plug/plug_hooks.h"   // task NB, N4: VST3 plug-ins (filled in by alengine when built with the SDK)
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

namespace al {

// task W2-C: a graph made to take the place of a playing one: what it need not make again. The command thread; the old graph's
// build data only, never the state the audio threads work on.
struct SceneKeep {
    const BusGraph* old = nullptr;
    bool live = false;                   // the song plays: another number is sent to the playing device; else such a device is made again
    std::vector<uint8_t> dirty;          // by old node (the master last): it got values the old scene does not have
    std::vector<uint8_t> same, clips;    // by new node: the scene's node, or its clips, are the old ones
};
inline FadeS fadeS(const JValue& v) { if (v.t != JValue::Array) return FadeS(v.num(0) != 0); double d[3] = {}; const size_t n = std::min<size_t>(3, v.a.size()); for (size_t i = 0; i < n; i++) d[i] = v.a[i].num(0); return FadeS::of(d, n); }   // "si" / "so"
struct SceneOpts {
    bool lenient = false;
    double sr = 0;                               // > 0: the graph runs at this rate whatever the scene says (the device's)
    int quantum = 0;                             // > 0: this render quantum
    std::vector<std::string>* skipped = nullptr; // lenient: what was left out, as text
    struct Buf { std::shared_ptr<const std::vector<float>> L, R; };
    std::map<std::string, Buf>* cache = nullptr; // decoded audio files by path and rate, kept between loads
    std::string seed;                            // not empty: every device's random parts come from it, so the same scene sounds the same each time
    bool taps = false;                           // task NB FX run 47: the analysis devices report to the meter thread (the playing project only)
    const SceneKeep* keep = nullptr;             // task W2-C
};

inline bool loadAudioFile(const std::string& path, double sr, SceneOpts& o, SceneOpts::Buf& out, std::string& err) {
    const std::string key = path + "@" + std::to_string((long)sr);
    if (o.cache) { auto it = o.cache->find(key); if (it != o.cache->end()) { out = it->second; return true; } }
    Wav w; if (!wavRead(path, w, err)) return false;
    if (w.ch < 1) { err = "no channels in " + path; return false; }
    const size_t m = w.frames();
    auto L = std::make_shared<std::vector<float>>(), R = std::make_shared<std::vector<float>>();
    if ((double)w.sr == sr) {
        L->resize(m); R->resize(m);
        for (size_t i = 0; i < m; i++) { (*L)[i] = w.data[i * w.ch]; (*R)[i] = w.ch > 1 ? w.data[i * w.ch + 1] : (*L)[i]; }
    } else {                                     // another rate (44.1 kHz audio in a 48 kHz song): the shared band-limited converter, its fine grade
        const size_t n = m ? (size_t)std::floor((m - 1) * sr / (double)w.sr) + 1 : 0;
#ifdef __EMSCRIPTEN__
        const int threads = 1;
#else
        const int threads = std::clamp((int)std::thread::hardware_concurrency() / 2, 1, 4);
#endif
        L->resize(n);
        const dsp::Resampler rs((double)w.sr, sr, dsp::Resampler::fine);
        rs.runSplit(w.data.data(), m, (size_t)w.ch, L->data(), n, threads);
        if (w.ch > 1) { R->resize(n); rs.runSplit(w.data.data() + 1, m, (size_t)w.ch, R->data(), n, threads); } else *R = *L;
    }
    out.L = L; out.R = R;
    if (o.cache) (*o.cache)[key] = out;
    return true;
}

// task NB, 30 Nov: one rule for file names in a song: an absolute path (/..., C:/..., C:\..., \\server) is used as it is;
// anything else is relative to the song file's own folder (the shell writes clips next to the scene it sends).
inline std::string sceneRel(const std::string& dir, const std::string& f) {
    bool abs = !f.empty() && (f[0] == '/' || f[0] == '\\' || (f.size() > 2 && f[1] == ':' && (f[2] == '/' || f[2] == '\\')));
    return abs ? f : dir + "/" + f;
}
// ---- task NB launch (alengine 0.56, FT-F8b's 'NB needs'): one node's clips as the engine reads them, shared by loadScene and the
// 'clips' command (a track's clips swapped while the song plays, no reload). Notes with a slide or pressure (task NP 3) go to npX when given.
struct SceneNpX { NoteEv note; long on, off; const JValue* ps; const JValue* pp; const JValue* pt; };   // pt: the pad slide, 0..1
// task NB 1.25: cenv (when given) gets each clip's envelopes and fades (mix/clip_env.h); left empty when no clip has any
inline void sceneClipNotes(const JValue& clips, double fpb, bool npOk, std::vector<NoteEv>& notes, std::vector<SceneNpX>* npX, std::vector<ClipEnv>* cenv = nullptr, double sr = 48000, bool slides = false) {
    if (clips.t != JValue::Array) return;
    if (cenv) {
        bool any = false;
        for (auto& c : clips.a) {
            ClipEnv e; e.read(c, fpb, sr, true);
            e.at = std::lround(c["s"].num(0) * fpb); e.len = std::max(1L, std::lround(std::min(2e4, c["l"].num(1e9)) * fpb)); e.tail = std::lround(4 * sr);
            if (e.active()) any = true;
            cenv->push_back(std::move(e));
        }
        if (any) clipEnvSort(*cenv); else cenv->clear();
    }
    size_t pair = 0;
    for (auto& c : clips.a) {
        const double cs = c["s"].num(0), cl = c["l"].num(1e9), off = c["off"].num(0);
        // the page's rule: a clip with its own pitch bend or mod wheel lane (pb, 1, 77, 73, 72) keeps it and ignores the slide
        bool npOwn = false;
        if (c["cc"].t == JValue::Object) for (const char* k : {"pb", "1", "77", "73", "72"}) { const JValue& L = c["cc"][k]; if (L.t == JValue::Array && !L.a.empty()) npOwn = true; }
        // the clip's own sustain pedal: a note that ends while it is down goes on until it comes up, or its key is struck again
        std::vector<std::pair<double, bool>> ped; std::map<int, std::vector<double>> hits;
        if (c["cc"].t == JValue::Object) if (const JValue& L = c["cc"]["64"]; L.t == JValue::Array && !L.a.empty()) {
            for (auto& q : L.a) ped.push_back({q["b"].num(0), q["v"].num(0) >= .5});
            std::stable_sort(ped.begin(), ped.end(), [](auto& x, auto& y) { return x.first < y.first; });
            for (auto& nt : c["notes"].a) if (!(nt["m"].t == JValue::Bool && nt["m"].b)) hits[(int)nt["p"].num(60)].push_back(nt["s"].num(0));
        }
        auto held = [&](int p, double s, double l) {
            bool down = false; double up = 1e9;
            for (auto& [b, on] : ped) if (b <= s + l) down = on; else if (!on) { up = b; break; }
            if (!down) return l;
            for (double h : hits[p]) if (h >= s + l) up = std::min(up, h);
            return std::max(l, up - s);
        };
        for (auto& nt : c["notes"].a) {
            if (nt["m"].t == JValue::Bool && nt["m"].b) continue;
            const double ns = nt["s"].num(0), keyLen = std::max(1e-3, nt["l"].num(0.25));
            const double nl = held((int)nt["p"].num(60), ns, keyLen);
            if (ns < off || ns >= off + cl) continue;
            const double endBeat = std::min(cs + ns - off + nl, cs + cl);   // cut at the clip's end
            NoteEv on; on.frame = std::lround((cs + ns - off) * fpb); on.on = 1; on.pitch = (int)nt["p"].num(60); on.vel = nt["v"].num(0.8);
            const auto& take = nt["kmPlayed"].a;
            if (take.size() >= 2 && take[0].num(-1) == on.pitch) {   // [pressed, sounded, how]: app/song/magnet_take.h
                const double heard = take[1].num(-1);
                const int how = take.size() > 2 ? (int)take[2].num(0) : 0;
                if (how == 1) { on.takePitch = on.pitch; on.asPressed = true; }
                else if (how != 2 && heard >= 0 && heard <= 127 && heard == (int)heard) on.takePitch = (int)heard;
            }
            on.pair = ++pair;
            noteChance(nt, on.luck);
            NoteEv offE = on; offE.on = 0; offE.frame = std::max(on.frame + 1, std::lround(endBeat * fpb));
            on.len = offE.frame - on.frame;
            on.keyEnd = std::clamp(std::lround((cs + ns - off + keyLen) * fpb), on.frame + 1, offE.frame);
            if (npX && npOk && nt["nex"].t == JValue::Object) {   // task NP 3
                const JValue& ps = nt["nex"]["ps"]; const JValue& pp = nt["nex"]["pp"]; const JValue& pt = nt["nex"]["pt"];
                const bool hs = !npOwn && ps.t == JValue::Array && !ps.a.empty(), hp = pp.t == JValue::Array && !pp.a.empty(), ht = slides && pt.t == JValue::Array && !pt.a.empty();
                if (hs || hp || ht) { npX->push_back({on, on.frame, offE.frame, hs ? &ps : nullptr, hp ? &pp : nullptr, ht ? &pt : nullptr}); continue; }
            }
            notes.push_back(on); notes.push_back(offE);
        }
        // alengine 0.19: the clip's lanes ("pb" 0..1 with 0.5 the middle, "<cc number>" 0..1), each point at its
        // frame; at the clip's end the bend goes back to the middle and the mod wheel to 0
        // "pbr": the clip's bend range in semitones when it is not the usual 2 (sent as control 4, which counts in semitones)
        const double pbr = c["pbr"].num(2); const int pbCtl = pbr != 2 ? 4 : 2; const double pbK = pbr != 2 ? pbr : 1;
        if (c["cc"].t == JValue::Object) for (auto& kv : c["cc"].o) {
            const bool pb = kv.first == "pb"; int num = 0;
            if (!pb) { if (kv.first.empty() || kv.first.find_first_not_of("0123456789") != std::string::npos) continue; num = std::atoi(kv.first.c_str()); if (num < 0 || num > 127) continue; }
            bool any = false;
            for (auto& q : kv.second.a) {
                const double qb = q["b"].num(-1), qv = q["v"].num(pb ? .5 : 0);
                if (qb < off || qb > off + cl) continue;
                NoteEv e; e.on = 2; e.frame = std::lround((cs + qb - off) * fpb); e.ctl = pb ? pbCtl : 1; e.pitch = num;
                e.vel = pb ? pbK * std::max(-1.0, std::min(1.0, qv * 2 - 1)) : std::max(0.0, std::min(1.0, qv));
                notes.push_back(e); any = true;
            }
            if (any && (pb || num == 1 || num == 64)) { NoteEv e; e.on = 2; e.frame = std::lround((cs + cl) * fpb); e.ctl = pb ? pbCtl : 1; e.pitch = num; e.vel = 0; notes.push_back(e); }
        }
    }
}
// a note's path [[t, v], ...] (t 0..1 along the note), read with straight lines between its points
inline double sceneNexAt(const JValue& P, double t, double def) {
    if (P.t != JValue::Array || P.a.empty()) return def;
    auto T = [&](size_t i) { return P.a[i].a.size() > 0 ? P.a[i].a[0].num(0) : 0.0; };
    auto V = [&](size_t i) { return P.a[i].a.size() > 1 ? P.a[i].a[1].num(def) : def; };
    if (t <= T(0)) return V(0);
    for (size_t i = 1; i < P.a.size(); i++) if (t < T(i)) {
        const double a0 = T(i - 1); double f = (t - a0) / std::max(1e-6, T(i) - a0);
        if (P.a[i].a.size() > 2 && P.a[i].a[2].num(0) != 0) f = f * f * (3 - 2 * f);   // [t, v, 1]: eased into this point (the native note editor's glides)
        return V(i - 1) + (V(i) - V(i - 1)) * f;
    }
    return V(P.a.size() - 1);
}
// A plug-in plays the notes with a slide or pressure itself (engine/plug/fingers.h): each gets a finger, the one that has been up the
// longest, and the finger's moves go into the track's own list, 128 frames apart and only what changes
inline void scenePlugFingers(std::vector<SceneNpX>& npX, std::vector<NoteEv>& notes) {
    std::stable_sort(npX.begin(), npX.end(), [](const SceneNpX& a, const SceneNpX& z) { return a.on < z.on; });
    long ends[FingerCtl::COUNT - FingerCtl::LIVE]; std::fill(std::begin(ends), std::end(ends), LONG_MIN);
    for (const SceneNpX& x : npX) {
        int k = 0; for (int i = 1; i < (int)(sizeof ends / sizeof *ends); i++) if (ends[i] < ends[k]) k = i;
        NoteEv a = x.note, z = a; z.on = 0; z.frame = x.off; z.len = -1;
        if (ends[k] <= x.on) {   // (more notes at once than fingers: a plain one)
            ends[k] = x.off; const int f = FingerCtl::LIVE + k; a.finger = z.finger = (int8_t)(1 + f);
            const long span = std::max(1L, x.off - x.on);
            NoteEv e; e.on = 2; e.pitch = 0; e.luck = a.luck;
            auto lane = [&](FingerCtl::What w, const JValue* P, double none, double lo, double hi) {
                e.ctl = FingerCtl::of(f, w); double was = NAN;
                for (long t = x.on;; t += 128) {
                    e.frame = std::min(t, x.off - 1); e.vel = P ? std::max(lo, std::min(hi, sceneNexAt(*P, (double)(e.frame - x.on) / span, none))) : none;
                    if (e.vel != was) { notes.push_back(e); was = e.vel; }
                    if (!P || t >= x.off - 1) break;
                }
            };
            lane(FingerCtl::Bend, x.ps, 0, -48, 48); lane(FingerCtl::Press, x.pp, 0, 0, 1); lane(FingerCtl::Slide, x.pt, .5, 0, 1);
        }
        notes.push_back(a); notes.push_back(z);
    }
    npX.clear();
}
// the audio clips of one node; a clip may name its sound by the page's "key" (the 'clips' command: the shell's safeKey rule,
// <key>.wav next to the scene, as task NP 2's zones) instead of "file". lenient: a missing file is left out and named
inline bool sceneAudioClips(const JValue& ac, double sr, double fpb, const std::string& dir, SceneOpts& opt, std::vector<AClip>& out, std::string& err) {
    if (ac.t != JValue::Array) return true;
    for (auto& c : ac.a) {
        std::string fe = c["file"].str();
        if (fe.empty() && c["key"].t == JValue::String) { fe = c["key"].s; for (char& ch : fe) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '-')) ch = '_'; if (fe.size() > 80) fe.resize(80); fe += ".wav"; }
        SceneOpts::Buf bf; const std::string p = sceneRel(dir, fe);
        if (!loadAudioFile(p, sr, opt, bf, err)) { if (!opt.lenient) return false; if (opt.skipped) opt.skipped->push_back("audio " + fe + ": " + err); err.clear(); continue; }
        AClip a; a.at = std::lround(c["at"].num(0) * fpb); a.off = std::lround(c["off"].num(0) * sr);
        a.len = c["dur"].t == JValue::Number ? std::lround(c["dur"].n * sr) : (long)bf.L->size() - a.off;
        a.gain = (float)c["gain"].num(1); a.L = bf.L; a.R = bf.R; a.src = c["src"].str().empty() ? fe : c["src"].str(); a.id = c["id"].str();
        a.join = (int)std::max(0.0, std::min(2.0, c["join"].num(0)));   // it holds the track's effects (1) or its fader and pan too (2)
        // task NB, clip fades: "fi"/"fo" in seconds, "ki"/"ko" the curve exponents (1 = straight)
        a.fi = std::max(0L, std::min(a.len, std::lround(c["fi"].num(0) * sr))); a.fo = std::max(0L, std::min(a.len, std::lround(c["fo"].num(0) * sr)));
        a.ki = (float)std::max(0.05, std::min(20.0, c["ki"].num(1))); a.ko = (float)std::max(0.05, std::min(20.0, c["ko"].num(1)));
        a.si = fadeS(c["si"]); a.so = fadeS(c["so"]);   // task CDS: S-shaped fades
        if (c["env"].t == JValue::Object) {   // task NB 1.25: the clip's envelopes
            auto e = std::make_shared<ClipEnv>(); e->read(c, fpb, sr, false); e->at = a.at; e->len = a.len;
            if (e->active()) a.env = e;
        }
        if (a.len > 0) out.push_back(a);
    }
    return true;
}
// ---- end task NB launch (helpers) ----
// ---- task SM (seamless reload, 8 Dec 2026): the signatures BusNode::instSig/chainSig and BusGraph::masterSig are made from.
// skip: this object's own number and on/off children are left out (they reach a playing device or instrument as live values).
inline void stSig(const JValue& v, std::string& o, bool skip = false) {
    switch (v.t) {
        case JValue::Undefined: o += 'u'; break;
        case JValue::Null: o += 'n'; break;
        case JValue::Bool: o += v.b ? 'T' : 'F'; break;
        case JValue::Number: { char b[40]; snprintf(b, sizeof b, "%.17g", v.n); o += b; break; }
        case JValue::String: o += std::to_string(v.s.size()); o += ':'; o += v.s; break;
        case JValue::Array: o += '['; for (auto& x : v.a) { stSig(x, o); o += ','; } o += ']'; break;
        case JValue::Object: o += '{';
            for (auto& kv : v.o) { if (skip && (kv.second.t == JValue::Number || kv.second.t == JValue::Bool)) continue;
                o += std::to_string(kv.first.size()); o += ':'; o += kv.first; o += '='; stSig(kv.second, o); o += ';'; }
            o += '}'; break;
    }
}
// a text of an instrument that a playing one takes as a live value too (Instrument::liveText); "ppk" only names the pattern
inline bool instTextLive(const std::string& preset, const std::string& key) {
    return key == "tun" || (preset == "psyb" && (key == "pat" || key == "poc" || key == "ppk")) ||
           (preset == "etrum" && key == "way") || (preset == "thrt" && key == "vn") ||
           (preset == "canvs" && (key == "pic" || key == "len" || key == "way" || key == "rep" || key == "play" || key == "keys"));
}
// an instrument's entry without what reaches the playing one as live values
inline void instCfgSig(const JValue& v, std::string& o) {
    const std::string preset = v["preset"].str(); JValue c = v;
    c.o.erase(std::remove_if(c.o.begin(), c.o.end(), [&](const std::pair<std::string, JValue>& kv) { return kv.second.t == JValue::String && instTextLive(preset, kv.first); }), c.o.end());
    stSig(c, o, true);
}
// one device: its entry whole except its knobs' numbers (p). A plug-in: "" (its own instance goes on by itself, plug/vst3_nodes.cpp)
// a Rack or Serpent's loop (p.ch): which devices stand in it and what cannot change while they sound. Levels, places, M, S, knobs
// and the notes the scene works out for them (tl, tb) go in live (dev_rack.h)
inline void rackSig(const JValue& ch, std::string& o) {
    for (auto& c : ch.a) {
        o += '[';
        if (c["fx"].t == JValue::Array) for (auto& d : c["fx"].a) {
            const std::string ty = d["type"].str(); o += d["id"].str(); o += ':'; o += ty; o += d["on"].t == JValue::Bool && !d["on"].b ? "-{" : "{";
            for (auto& q : d["p"].o) {
                if (q.second.t == JValue::Number || q.second.t == JValue::Bool || q.first == "tl" || q.first == "tb" || (ty == "eq" && q.first == "bands")) continue;
                o += q.first; o += '='; stSig(q.second, o); o += ';';
            }
            o += '}';
        }
        o += ']';
    }
}
inline std::string sceneDevSig(const JValue& d) {
    if (d["type"].str() == "vst3") return "";
    std::string o;
    if (d.t != JValue::Object) { stSig(d, o); return o; }
    const std::string ty = d["type"].str(); const bool note = midi::isNoteDevice(ty) || ty == "chord";   // a note device takes every setting while it plays
    for (auto& kv : d.o) {
        if ((note && kv.first == "p") || kv.first == "gate") continue;   // gate: a switch turned while it plays (ChainSlot::Gate)
        o += kv.first; o += '=';
        if (ty == "eq" && kv.first == "p") {   // so does the EQ its bands
            for (auto& q : kv.second.o) if (q.first != "bands" && q.second.t != JValue::Number && q.second.t != JValue::Bool) { o += q.first; o += '='; stSig(q.second, o); o += ';'; }
        } else if ((ty == "ftrack" || ty == "serp") && kv.first == "p") {
            for (auto& q : kv.second.o) {   // mm: what the macros turn
                if (q.first == "ch") rackSig(q.second, o);
                else if (q.first != "mm" && q.second.t != JValue::Number && q.second.t != JValue::Bool) { o += q.first; o += '='; stSig(q.second, o); o += ';'; }
            }
        } else stSig(kv.second, o, kv.first == "p");
        o += ';';
    }
    return o.empty() ? "-" : o;
}
// Stand-ins for what the playing graph hands over in the swap (stCarry): they say what the graph's plan asks of a device or an
// instrument, and never play.
struct KeptDevice : Processor {
    std::pair<int, int> lat;
    explicit KeptDevice(std::pair<int, int> l) : lat(l) {}
    void set(const JValue&) override {}
    void process(const float* L, const float* R, float* oL, float* oR, int n) override { std::copy(L, L + n, oL); std::copy(R, R + n, oR); }
    void flushTiny() override {}
    int maxAddedLatency() const override { return lat.first; }
    int lookAhead() const override { return lat.second; }
};
struct KeptInstrument : inst::Instrument {
    int lat; bool wants;
    KeptInstrument(int l, bool w) : lat(l), wants(w) {}
    const std::vector<inst::ParamInfo>& params() const override { static const std::vector<inst::ParamInfo> none; return none; }
    void setJson(const JValue&) override {}
    int latency() const override { return lat; }
    bool wantsInput() const override { return wants; }
protected:
    void onNoteOn(int, double) override {}
    void onNoteOff(int) override {}
    void onAllOff() override {}
    void renderSpan(float* L, float* R, int n) override { std::fill(L, L + n, 0.f); std::fill(R, R + n, 0.f); }
};
// ---- end task SM (signatures) ----
inline bool readScene(const std::string& path, SceneDoc& d, std::string& err) {
    std::ifstream f(path, std::ios::binary); if (!f) { err = "cannot read " + path; return false; }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto s = std::make_shared<JValue>(); if (!parseJson(text, *s, err)) return false;
    d = SceneDoc(); d.dir = pathDir(path);   // both separators: a Windows scene path has backslashes (the audio files are next to it)
    for (auto& kv : s->o) if (kv.first == "nodes") { for (auto& n : kv.second.a) d.nodes.push_back(std::make_shared<JValue>(std::move(n))); kv.second.a.clear(); }
    d.head = std::move(s); return true;
}
inline bool loadScene(const SceneDoc& doc, BusGraph& g, size_t& frames, std::vector<std::pair<std::string, std::vector<int>>> extraOrder, std::string& err, SceneOpts opt = SceneOpts()) {
    const JValue& s = *doc.head; const std::string& dir = doc.dir;
    g.sr = opt.sr > 0 ? opt.sr : s["sr"].num(48000); g.quantum = opt.quantum > 0 ? opt.quantum : (int)s["quantum"].num(512); g.master = (float)s["master"].num(1); frames = (size_t)s["frames"].num(0);
    g.law = PanLaw();
    if (const JValue& w = s["panLaw"]; w.a.size() >= 2) { g.law.kind = (PanLaw::Kind)std::max(0, std::min(5, (int)w.a[0].num(0))); g.law.k = std::max(1.0, std::min(4.0, w.a[1].num(1))); g.law.mid = w.a.size() > 2 ? std::max(0.5, std::min(2.0, w.a[2].num(1))) : 1; }
    g.ctx.sampleRate = g.sr; g.ctx.quantum = g.quantum; g.ctx.taps = opt.taps;   // task NB FX run 47
    g.ctx.bpm = s["bpm"].num(120); g.ctx.beat0 = s["beat0"].num(0);   // the song's tempo (task NB-N3g)
    g.readHarmony(s["harmony"]);
    // task NB tempo: [[line beat, song beat, bpm], ...]. Line beats rise; song beats may repeat at a jump.
    // An unusable map leaves the song at the line's tempo.
    g.tmW.clear(); g.tmB.clear(); g.tmT.clear();
    if (s["tmap"].t == JValue::Array && s["tmap"].a.size() <= 200000) {
        bool good = true; double lw = -1e300, lastBeat = -std::numeric_limits<double>::infinity();
        for (const JValue& r : s["tmap"].a) {
            if (r.t != JValue::Array || r.a.size() < 3) { good = false; break; }
            const double w = r.a[0].num(NAN), b = r.a[1].num(NAN), t = r.a[2].num(NAN);
            if (!std::isfinite(w) || !std::isfinite(b) || !(t >= 1 && t <= 2000) || !(w > lw) || b < lastBeat) { good = false; break; }
            g.tmW.push_back(w); g.tmB.push_back(b); g.tmT.push_back(t); lw = w;
            lastBeat = b;
        }
        if (!good) { g.tmW.clear(); g.tmB.clear(); g.tmT.clear(); if (opt.skipped) opt.skipped->push_back("tmap (not usable: the song plays at its first tempo)"); }
    }
    g.bars.sigs.assign(1, Bars::Sig()); for (const JValue& q : s["sigs"].a) if (q.t == JValue::Array && q.a.size() >= 3) g.bars.add(q.a[0].num(-1), (int)q.a[1].num(0), (int)q.a[2].num(0));
    if (plugHooks().araContext) {   // task ARA: ARA plug-ins (Melodyne...) get the song's tempo map and its first time signature
        // seconds of playback against the song's quarter notes: a frame is line beat beat0 + seconds * line bpm / 60
        const double lb = g.ctx.lineBpm(), b0 = g.ctx.beat0.base;
        auto secAt = [&](double w) { return (w - b0) * 60.0 / lb; };
        std::vector<AraTempo> tp;
        if (g.tmW.empty()) { tp.push_back({0.0, b0}); tp.push_back({60.0 / lb, b0 + 1.0}); }
        else {
            const size_t N = g.tmW.size();
            if (secAt(g.tmW[0]) > 1e-9) tp.push_back({0.0, g.tmB[0] - (g.tmW[0] - b0) * g.tmT[0] / lb});   // before the first row: its tempo
            for (size_t i = 0; i < N; i++) tp.push_back({secAt(g.tmW[i]), g.tmB[i]});
            tp.push_back({secAt(g.tmW[N - 1] + 4.0), g.tmB[N - 1] + 4.0 * g.tmT[N - 1] / lb});         // after the last row: its tempo
        }
        plugHooks().araContext(tp, g.bars.sigs[0].n, g.bars.sigs[0].d);
    }
    // task W2-C: the devices of the playing chain a new one may take over: from (its slots by what they were made from), used
    struct KeepFrom { Chain* ch = nullptr; const ChainMade* made = nullptr; bool dirty = false; std::vector<uint8_t> used; } kf;
    auto keptSlot = [&](const JValue& d, const std::string& sig) -> int {
        const std::string type = d["type"].str();
        if (!kf.ch || sig.empty() || midi::isNoteDevice(type) || type == "chord" || type == "sing") return -1;   // the note devices are made: the graph asks them before the swap
        for (size_t j = 0; j < kf.ch->size() && j < kf.made->sig.size(); j++) {
            if (kf.used[j] || kf.made->sig[j] != sig || kf.ch->slot(j).type != type) continue;
            if (!opt.keep->live && (kf.dirty || !sameValue(kf.ch->slot(j).params, Chain::withDefaults(type, d["p"])))) continue;
            if (innerListens(kf.ch->slot(j).dev->proc())) continue;   // a stand-in cannot say who inside listens to whom: made new
            kf.used[j] = 1; return (int)j;
        }
        return -1;
    };
    auto gateOf = [](Chain& ch, const JValue& d) { if (d["gate"].t == JValue::Number) ch.slot(ch.size() - 1).gate.make(d["gate"].n > 0 ? 1.f : 0.f); };
    // a device into the chain: a stand-in for a playing one, or made
    auto put = [&](Chain& ch, const JValue& d, const std::string& sig, ChainMade& made) -> bool {
        const std::string type = d["type"].str(); const int j = keptSlot(d, sig);
        if (j >= 0) ch.addMade(type, Chain::withDefaults(type, d["p"]), std::unique_ptr<Processor>(new KeptDevice((size_t)j < kf.made->lat.size() ? kf.made->lat[(size_t)j] : std::pair<int, int>(0, 0))));
        else if (!ch.add(type, d["p"], err)) return false;
        else if (d["p"]["sfiles"].t == JValue::Array) {   // the user's own sounds for the device, one after the other (Processor::giveSound)
            std::vector<float> L, R; const size_t most = (size_t)(180 * g.sr), f = (size_t)(.004 * g.sr);
            for (const JValue& w : d["p"]["sfiles"].a) {
                SceneOpts::Buf s; std::string e2; if (w.t != JValue::String || L.size() >= most || !loadAudioFile(sceneRel(dir, w.s), g.sr, opt, s, e2) || !s.L) continue;
                const size_t m = std::min(s.L->size(), most - L.size()), at = L.size();
                L.insert(L.end(), s.L->begin(), s.L->begin() + (long)m); const auto& q = s.R && s.R->size() >= m ? *s.R : *s.L; R.insert(R.end(), q.begin(), q.begin() + (long)m);
                for (size_t i = 0; i < std::min(f, m / 2); i++) { const float k = (float)i / f; L[at + i] *= k; R[at + i] *= k; L[at + m - 1 - i] *= k; R[at + m - 1 - i] *= k; }
            }
            if (!L.empty()) ch.slot(ch.size() - 1).dev->proc().giveSound(L, R);
        }
        else if (d["p"]["fc"]["runs"].t == JValue::Array) {   // a copy of an effect: responses as they lie in their files, takes at the song's rate
            std::vector<Processor::Run> runs; const bool takes = d["p"]["fc"]["mode"].str() == "takes";
            for (const JValue& r : d["p"]["fc"]["runs"].a) {
                Processor::Run q; std::string e2; const std::string f = r["file"].t == JValue::String ? sceneRel(dir, r["file"].s) : "";
                if (f.empty()) e2 = "no file";
                else if (takes) { SceneOpts::Buf b; if (loadAudioFile(f, g.sr, opt, b, e2) && b.L) { q.l = b.L; q.r = b.R; q.sr = g.sr; } }
                else if (Wav w; wavRead(f, w, e2) && w.ch > 0) {
                    auto l = std::make_shared<std::vector<float>>(w.frames()), rr = std::make_shared<std::vector<float>>(w.frames());
                    for (size_t i = 0; i < l->size(); i++) { (*l)[i] = w.data[i * (size_t)w.ch]; (*rr)[i] = w.data[i * (size_t)w.ch + (w.ch > 1 ? 1 : 0)]; }
                    q.l = l; q.r = rr; q.sr = w.sr;
                }
                if (!q.l && opt.skipped) opt.skipped->push_back("copy " + f + ": " + e2);
                runs.push_back(std::move(q));
            }
            ch.slot(ch.size() - 1).dev->proc().giveRuns(runs);
        }
        else if (type == "grfx") {   // the Grid as an effect: the sounds its Sample modules play, one place for each module
            std::vector<Processor::Run> runs; bool any = false;
            for (const JValue& m : d["p"]["g"]["mods"].a) {
                Processor::Run q; std::string e2;
                if (m["p"]["file"].t == JValue::String) {
                    SceneOpts::Buf b;
                    if (loadAudioFile(sceneRel(dir, m["p"]["file"].s), g.sr, opt, b, e2) && b.L) { q.l = b.L; q.r = b.R; q.sr = g.sr; any = true; }
                    else if (opt.skipped) opt.skipped->push_back("sample " + m["p"]["file"].s + ": " + e2);
                }
                runs.push_back(std::move(q));
            }
            if (any) ch.slot(ch.size() - 1).dev->proc().giveRuns(runs);
        }
        gateOf(ch, d);
        made.sig.push_back(sig); made.from.push_back(j);
        return true;
    };
    std::function<bool(const JValue&, std::unique_ptr<Chain>&, ChainMade&)> chainOne = [&](const JValue& d, std::unique_ptr<Chain>& ch, ChainMade& made) -> bool {
        static std::vector<std::unique_ptr<AppRandom>> rnds;   // the app's RND() as the reference seeded it per device (task NB-N3i)
        static std::mutex rndM;   // the next song of a set is read on a thread of its own
            g.ctx.appRandom = nullptr;
            if (d["seed"].t == JValue::String) { std::lock_guard<std::mutex> rl(rndM); rnds.emplace_back(new AppRandom(d["seed"].str())); g.ctx.appRandom = rnds.back().get(); }
            else if (!opt.seed.empty()) {   // by the device's id: a stem gets the numbers the full mix got
                const JValue& id = d["id"];
                const std::string who = id.t == JValue::String ? id.s : id.t == JValue::Number ? std::to_string(id.num(0)) : "#" + std::to_string(g.seeded.size());
                g.seeded.emplace_back(new AppRandom(opt.seed + "|" + who)); g.ctx.appRandom = g.seeded.back().get();
            }
            registerCoreDevices();
            if (timingDevice(d["type"].str())) return true;   // its time is in the node's nudgeUs
            if (d["type"].str() == "vst3") {          // task NB, N4: a plug-in effect
                if (d["on"].t == JValue::Bool && !d["on"].b) return true;
                std::string pe; std::unique_ptr<Processor> pr;
                if (plugHooks().makeFx) pr = plugHooks().makeFx(d["p"], g.ctx, pe); else pe = "this engine was built without VST3";
                if (!pr) { if (!opt.lenient) { err = plugLabel(d["p"]) + ": " + pe; return false; } if (opt.skipped) opt.skipped->push_back("plug-in " + plugLabel(d["p"]) + ": " + pe); return true; }
                ch->addMade("vst3", Chain::withDefaults("vst3", d["p"]), std::move(pr)); gateOf(*ch, d); made.sig.push_back(""); made.from.push_back(-1);
                return true;
            }
            if (opt.lenient && !deviceRegistry().count(d["type"].str())) { if (opt.skipped) opt.skipped->push_back("device " + d["type"].str()); return true; }
            if (opt.lenient && d["on"].t == JValue::Bool && !d["on"].b) return true;
            // Cortex as an effect: its models that are files ("mafile" to "mdfile", next to the scene) as absolute paths, as for the
            // instrument (dev_cortex.h)
            if (d["type"].str() == "cortex" && d["p"].t == JValue::Object) {
                JValue cd = d;
                for (auto& kv : cd.o) if (kv.first == "p") {
                    for (const char* k : {"ma", "mb", "mc", "md"}) {
                        const JValue& f = d["p"][std::string(k) + "file"];
                        if (f.t != JValue::String || f.s.empty()) continue;
                        JValue s; s.t = JValue::String; s.s = sceneRel(dir, f.s);
                        kv.second.o.emplace_back(std::string(k) + "path", s);
                    }
                }
                const bool ok = put(*ch, cd, sceneDevSig(d), made);
                g.ctx.appRandom = nullptr;
                return ok;
            }
            const bool ok = put(*ch, d, sceneDevSig(d), made);
            g.ctx.appRandom = nullptr;
            if (!ok) return false;
        return true;
    };
    // map (task NB, live knobs): for each entry of the scene's fx list, the chain slot it became, or -1 when left out
    // the utility the scene itself asks for (a track's trim, width and phase, the master's Bass mono): a device by its numbers alone
    auto putUtil = [&](Chain& ch, const char* js, const char* sig, ChainMade& made) -> bool {
        JValue d; std::string e2; return parseJson(std::string("{\"type\":\"util\",\"p\":") + js + "}", d, e2) && put(ch, d, sig, made);
    };
    auto chainOf = [&](const JValue& fx, std::unique_ptr<Chain>& ch, std::vector<int>* map, double bassMono, ChainMade& made) -> bool {
        ch.reset(new Chain(g.ctx)); made = ChainMade();
        if (map) map->clear();
        if (bassMono > 0) {   // the master's Bass mono: a utility in front of its effects (the map skips it)
            char js[64]; snprintf(js, sizeof js, "{\"gain\":0,\"width\":100,\"bmf\":%.9g}", bassMono);
            if (!putUtil(*ch, js, "@bmono", made)) return false;
        }
        if (fx.t != JValue::Array) return true;
        // an entry with "front" goes before the others, wherever it stands in the list (a track's own Gain); the map says where
        std::vector<int> at(fx.a.size(), -1);
        for (const bool front : {true, false})
            for (size_t k = 0; k < fx.a.size(); k++) {
                if (fx.a[k]["front"].b != front) continue;
                const size_t before = ch->size();
                if (!chainOne(fx.a[k], ch, made)) return false;
                if (ch->size() > before) at[k] = (int)ch->size() - 1;
            }
        if (map) *map = std::move(at);
        return true;
    };
    const BusGraph* const kg = opt.keep ? opt.keep->old : nullptr;   // task W2-C
    auto keepFrom = [&](Chain* ch, const ChainMade* made, int oi) { kf = KeepFrom(); if (!ch) return; kf.ch = ch; kf.made = made; kf.dirty = (size_t)oi < opt.keep->dirty.size() && opt.keep->dirty[(size_t)oi]; kf.used.assign(ch->size(), 0); };
    if (kg) keepFrom(kg->masterChain.get(), &kg->masterMade, (int)kg->nodes.size());
    if (!chainOf(s["masterFx"], g.masterChain, &g.masterFxMap, s["masterBmono"].num(0), g.masterMade)) return false;
    if (g.masterChain) g.masterEars.read(*g.masterChain);
    g.masterIds.assign(g.masterChain ? g.masterChain->size() : 0, std::string());
    if (s["masterFx"].t == JValue::Array)
        for (size_t k = 0; k < g.masterFxMap.size() && k < s["masterFx"].a.size(); k++) { const int sl = g.masterFxMap[k]; const JValue& v = s["masterFx"].a[k]["id"];
            if (sl >= 0 && (size_t)sl < g.masterIds.size() && v.t == JValue::String) g.masterIds[sl] = v.s; }
    g.masterNow = g.master;
    g.nudgeLead = s["nudgeLeadUs"].t == JValue::Number ? std::max(0, (int)std::lround(s["nudgeLeadUs"].num(0) * g.sr / 1e6)) : 0;   // task NB H29
    for (size_t nodeAt = 0; nodeAt < doc.nodes.size(); nodeAt++) {
        const JValue& n = *doc.nodes[nodeAt];
        const int koi = kg ? kg->find(n["id"].str()) : -1; const BusNode* ko = koi >= 0 && kg->nodes[(size_t)koi].kind == n["kind"].str("audio") ? &kg->nodes[(size_t)koi] : nullptr;   // task W2-C: this track as it plays
        const bool koDirty = ko && (size_t)koi < opt.keep->dirty.size() && opt.keep->dirty[(size_t)koi];
        BusNode b; b.src = doc.nodes[nodeAt]; b.id = n["id"].str(); b.kind = n["kind"].str("audio");
        b.kmag.read(n["kmag"]);
        b.magnetPitched = n["magnetPitched"].t == JValue::Bool ? n["magnetPitched"].b : n["kmag"].t == JValue::Object;
        b.vol = (float)n["vol"].num(1); b.pan = (float)n["pan"].num(0); b.panL = b.panLNow = BusGraph::splitAt(n["panl"].num(-1)); b.panR = b.panRNow = BusGraph::splitAt(n["panr"].num(1)); b.delay = (int)n["delay"].num(0); b.volNow = b.vol; b.panNow = b.pan; b.hush = n["hush"].t == JValue::Bool && n["hush"].b;
        // task NB H29: the timing nudge comes in microseconds (the page's plan at 1 MHz), turned into samples at this rate
        if (n["nudgeUs"].t == JValue::Number) b.nudge = std::max(0, std::min((int)(g.sr * 0.99), (int)std::lround(n["nudgeUs"].num(0) * g.sr / 1e6)));
        if (n["in"].t == JValue::String) {
            Wav w; if (!wavRead(sceneRel(dir, n["in"].s), w, err)) return false;
            size_t m = w.frames(); b.srcL.resize(m); b.srcR.resize(m);
            for (size_t i = 0; i < m; i++) { b.srcL[i] = w.data[i * w.ch]; b.srcR[i] = w.ch > 1 ? w.data[i * w.ch + 1] : b.srcL[i]; }
            b.hasSrc = true; b.srcMono = w.ch == 1;
        }
        if (n["inst"].t == JValue::Object) {     // made and set here, off the audio thread (setJson renders the Kick's hits)
            const std::string preset = n["inst"]["preset"].str();
            // task SM: what a playing graph needs to hand this track's instrument over (see BusNode::instSig)
            if (ko && opt.keep->same[nodeAt] && ko->inst) b.instSig = ko->instSig;
            else if (preset == "vst3") b.instSig = "V" + n["inst"]["vst3"]["mpe"].str();   // the plug-in itself says whether it is the same one (Instrument::shared)
            else { b.instSig = "I"; instCfgSig(n["inst"], b.instSig); b.instSig += "|m"; stSig(n["npmpe"], b.instSig); }
            if (ko && ko->inst && preset != "vst3" && ko->instSig == b.instSig && (opt.keep->live || (!koDirty && sameValue(ko->instCfg(), n["inst"])))) { b.instKept = true; b.lanesKept = opt.keep->clips[nodeAt] != 0; }
            auto makeInst = [&](bool kept) -> std::unique_ptr<inst::Instrument> { if (kept) return std::unique_ptr<inst::Instrument>(new KeptInstrument(ko->instLat, ko->inst->wantsInput())); auto made = inst::makeInstrument(preset); if (made) made->setLive(opt.taps); return made; };
            std::string pe;
            if (preset == "vst3") {                   // task NB, N4: a plug-in instrument
                if (plugHooks().makeInst) b.inst = plugHooks().makeInst(n["inst"]["vst3"], g.sr, pe); else pe = "this engine was built without VST3";
                if (!b.inst && !opt.lenient) { err = plugLabel(n["inst"]["vst3"]) + ": " + pe + " (track " + b.id + ")"; return false; }
                if (!b.inst && opt.skipped) opt.skipped->push_back("plug-in " + plugLabel(n["inst"]["vst3"]) + " (track " + b.id + "): " + pe);
            } else
            b.inst = makeInst(b.instKept);
            if (!b.inst && preset == "vst3") {}
            else if (!b.inst && opt.lenient) { if (opt.skipped) opt.skipped->push_back("instrument " + preset + " (track " + b.id + ")"); }
            else if (!b.inst) { err = "no native instrument for the preset '" + preset + "' (track " + b.id + ")"; return false; }
            b.instByp = n["inst"]["byp"].t == JValue::Bool && n["inst"]["byp"].b;   // task NB, item 5
            if (b.inst) { b.inst->prepare(g.sr); b.inst->setTempo(g.ctx.lineBpm()); if (b.inst->hardware()) b.inst->setText("_nbid", b.id); b.inst->setJson(n["inst"]); b.inst->keyNotes(n["inst"]); b.inst->places();
            // the files an instrument plays; what was read stays in B, for the expression lanes. An instrument that holds others: each place its own
            struct InstBufs { SceneOpts::Buf S; std::vector<std::pair<size_t, SceneOpts::Buf>> Z, P; };
            InstBufs bufs[5];
            auto giveFiles = [&](inst::Instrument& I, const JValue& J, InstBufs& B) {
            // ---- task NI: the sample an instrument plays (the Sampler's own file, "sfile": written by the shell next to the
            // scene like an audio clip's, read at the engine's rate and kept in `cache`); a missing file: the track is silent
            if (J["sfile"].t == JValue::String) {
                SceneOpts::Buf sb; std::string se; const std::string sf = J["sfile"].s;
                if (loadAudioFile(sceneRel(dir, sf), g.sr, opt, sb, se)) { I.setSample(sb.L, sb.R); B.S = sb; }
                else if (opt.skipped) opt.skipped->push_back("sample " + sf + " (track " + b.id + "): " + se);
            }
            // ---- end task NI ----
            // ---- task CX-E1: Cortex's own models of a project ("mafile"/"mbfile": a .cortex the shell writes next to the scene,
            // named relative to it like an audio clip): handed over as absolute paths; the instrument loads and keeps them
            if (J["preset"].str() == "cortex") for (const char* k : {"ma", "mb", "mc", "md"}) {   // mc, md: task CX-E3 (the map)
                const JValue& f = J[std::string(k) + "file"];
                if (f.t == JValue::String && !f.s.empty()) I.setText(std::string(k) + "path", sceneRel(dir, f.s));
            }
            // ---- end task CX-E1 ----
            // the Grid: the sound of each Sample module
            if (J["preset"].str() == "grid") {
                const auto& U = J["g"]["mods"].a;
                for (size_t i = 0; i < U.size(); i++) {
                    if (U[i]["p"]["file"].t != JValue::String) continue;
                    SceneOpts::Buf ub; std::string ue;
                    if (loadAudioFile(sceneRel(dir, U[i]["p"]["file"].s), g.sr, opt, ub, ue)) { I.setZoneSample(i, ub.L, ub.R); B.Z.push_back({i, ub}); }
                    else if (opt.skipped) opt.skipped->push_back("sample " + U[i]["p"]["file"].s + " (track " + b.id + "): " + ue);
                }
            }
            // a changeable copy (instruments/pcopy.cpp): the recorded runs, and its map, whose numbers are read as they lie in the file
            if (preset.compare(0, 5, "pcopy") == 0 && J["cp"].t == JValue::Object) {
                const JValue& cp = J["cp"]; std::string ce;
                if (cp["map"]["file"].t == JValue::String) {
                    Wav w; const std::string f = sceneRel(dir, cp["map"]["file"].s);
                    if (wavRead(f, w, ce) && w.ch > 0) {
                        auto m = std::make_shared<std::vector<float>>(w.frames());
                        for (size_t i = 0; i < m->size(); i++) (*m)[i] = w.data[i * w.ch];
                        I.setSample(m, m); B.S.L = m; B.S.R = m;
                    } else if (opt.skipped) opt.skipped->push_back("copy " + f + " (track " + b.id + "): " + ce);
                }
                const auto& U = cp["runs"].a;
                for (size_t i = 0; i < U.size(); i++) {
                    if (U[i]["file"].t != JValue::String) continue;
                    SceneOpts::Buf ub;
                    if (loadAudioFile(sceneRel(dir, U[i]["file"].s), g.sr, opt, ub, ce)) { I.setZoneSample(i, ub.L, ub.R); B.Z.push_back({i, ub}); }
                    else if (opt.skipped) opt.skipped->push_back("copy " + U[i]["file"].s + " (track " + b.id + "): " + ce);
                }
            }
            // ---- task NP 2: the Sampler's zones ("npz": [{f|b, lo, hi, root, vlo, vhi}]); a zone's own file "f" is the
            // page's buffer key, written by the shell next to the scene as <safe key>.wav (the shell's safeKey, the same
            // rule as here), so the shell needs no change. A missing file: that zone is silent.
            if (J["npz"].t == JValue::Array) {
                const auto& Z = J["npz"].a;
                for (size_t zi = 0; zi < Z.size(); zi++) {
                    const bool whole = Z[zi]["file"].t == JValue::String;   // the native app names the file itself, as for a pad
                    if (!whole && Z[zi]["f"].t != JValue::String) continue;
                    std::string k = whole ? "" : Z[zi]["f"].s;
                    for (char& ch : k) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '-')) ch = '_';
                    if (k.size() > 80) k.resize(80);
                    SceneOpts::Buf zb; std::string ze;
                    if (loadAudioFile(sceneRel(dir, whole ? Z[zi]["file"].s : k + ".wav"), g.sr, opt, zb, ze)) { I.setZoneSample(zi, zb.L, zb.R); B.Z.push_back({zi, zb}); }
                    else if (opt.skipped) opt.skipped->push_back("zone sample " + k + " (track " + b.id + "): " + ze);
                }
            }
            // ---- end task NP 2 ----
            // ---- task NB slice pads: the Drum kit's 'smp' pads (pads[i].f, the page's buffer key, written as <safe key>.wav like a zone's)
            if (J["pads"].t == JValue::Array) {
                const auto& P = J["pads"].a;
                for (size_t pi = 0; pi < P.size() && pi < 16; pi++) {
                    const bool whole = P[pi]["file"].t == JValue::String;   // the native app names the file itself, as for an audio clip
                    if (!whole && P[pi]["f"].t != JValue::String) continue;
                    std::string k = whole ? "" : P[pi]["f"].s;
                    for (char& ch : k) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '-')) ch = '_';
                    if (k.size() > 80) k.resize(80);
                    SceneOpts::Buf pb; std::string pe;
                    const std::string kf = P[pi]["file"].t == JValue::String ? P[pi]["file"].s : k + ".wav";   // "file": where the app keeps it
                    if (loadAudioFile(sceneRel(dir, kf), g.sr, opt, pb, pe)) { I.setPadSample(pi, pb.L, pb.R); B.P.push_back({pi, pb}); }
                    else if (opt.skipped) opt.skipped->push_back("pad sample " + k + " (track " + b.id + "): " + pe);
                }
            }
            // ---- end task NB slice pads ----
            };
            giveFiles(*b.inst, n["inst"], bufs[0]);
            if (preset == "etrum") for (int pl = 0; pl < 4; pl++) {   // a stand-in has no places: its files are read for the lanes all the same
                KeptInstrument none(0, false); inst::Instrument* in = b.inst->place(pl);
                giveFiles(in ? *in : none, n["inst"][std::string(1, "abcd"[pl]).c_str()], bufs[1 + pl]);
            }
            auto sameFiles = [&](inst::Instrument& lane) {
                for (int q = 0; q < 5; q++) if (inst::Instrument* in = q ? lane.place(q - 1) : &lane) {
                    if (bufs[q].S.L) in->setSample(bufs[q].S.L, bufs[q].S.R);
                    for (auto& z : bufs[q].Z) in->setZoneSample(z.first, z.second.L, z.second.R);
                    for (auto& z : bufs[q].P) in->setPadSample(z.first, z.second.L, z.second.R);
                }
            };
            const double fpb = g.sr * 60.0 / g.ctx.lineBpm();   // frames per beat
            // task NP 3: the notes with a slide or pressure (nex), for the expression lanes below (not on a plug-in)
            // (task NB launch: the notes are read by sceneClipNotes, above loadScene)
            std::vector<SceneNpX> npX; bool noteFx = false;   // a note device changes the notes: they play without their own slide and pressure lanes
            if (n["fx"].t == JValue::Array) for (auto& d : n["fx"].a) if ((midi::isNoteDevice(d["type"].str()) || d["type"].str() == "chord") && !(d["on"].t == JValue::Bool && !d["on"].b)) noteFx = true;
            const bool npOk = b.inst && preset != "vst3" && !noteFx, plugs = b.inst && b.inst->fingers() && !noteFx;
            if (npOk && n["slide"].t == JValue::Object) {   // the pad slide (BusNode::Slide): a dial this instrument has
                const JValue& s = n["slide"]; const std::string k = s["k"].str();
                for (const inst::ParamInfo& pi : b.inst->params()) if (pi.key == k) { b.slide.k = k; b.slide.a = std::max(-1.0, std::min(1.0, s["a"].num(0))); b.slide.lo = s["lo"].num(pi.min); b.slide.hi = s["hi"].num(pi.max); b.slide.log = s["log"].t == JValue::Bool && s["log"].b; }
                if (!(b.slide.hi > b.slide.lo)) b.slide = BusNode::Slide();
            }
            sceneClipNotes(n["clips"], fpb, npOk || plugs, b.notes, &npX, &b.cenv, g.sr, plugs || !b.slide.k.empty());   // task NB 1.25: &b.cenv
            if (plugs) scenePlugFingers(npX, b.notes);
            // ---- task NP 3: the expression lanes (see BusNode::NxLane). A path [[t, v], ...] (t 0..1 along the note) is read with
            // straight lines between its points, or eased into one that has a third value; the bend is sent every 64 frames (the instrument glides 5 ms)
            if (!npX.empty()) {
                std::stable_sort(npX.begin(), npX.end(), [](const SceneNpX& a, const SceneNpX& z) { return a.on < z.on; });
                const auto at = sceneNexAt;
                std::vector<long> ends; bool pads = false; for (const SceneNpX& x : npX) pads = pads || x.pt;   // played on pads: every finger has its slide
                for (const SceneNpX& x : npX) {
                    int li = -1;
                    for (size_t k = 0; k < ends.size(); k++) if (ends[k] <= x.on && (li < 0 || ends[k] < ends[(size_t)li])) li = (int)k;   // the one that has been quiet the longest: a note that still rings keeps its bend
                    if (li < 0 && ends.size() < (size_t)BusNode::LANES) {
                        BusNode::NxLane L; L.inst = makeInst(b.lanesKept);
                        if (L.inst) { L.inst->prepare(g.sr); L.inst->setTempo(g.ctx.lineBpm()); L.inst->setJson(n["inst"]); L.inst->keyNotes(n["inst"]); L.inst->places();
                            sameFiles(*L.inst);
                            b.nx.push_back(std::move(L)); ends.push_back(0); li = (int)ends.size() - 1; }
                    }
                    if (li < 0) { size_t m = 0; for (size_t k = 1; k < ends.size(); k++) if (ends[k] < ends[m]) m = k; if (ends.empty()) { const NoteEv a = x.note; NoteEv z = a; z.on = 0; z.frame = x.off; b.notes.push_back(a); b.notes.push_back(z); continue; } li = (int)m; }
                    BusNode::NxLane& L = b.nx[li]; ends[li] = std::max(ends[li], x.off);
                    const long span = std::max(1L, x.off - x.on);
                    NoteEv e; e.on = 2; e.ctl = 4; e.pitch = 0;
                    if (x.ps) for (long f = x.on; ; f += 64) { const long ff = std::min(f, x.off); e.frame = ff; e.vel = std::max(-48.0, std::min(48.0, at(*x.ps, (double)(ff - x.on) / span, 0))); L.notes.push_back(e); if (ff >= x.off) break; }
                    else { e.frame = x.on; e.vel = 0; L.notes.push_back(e); }
                    const NoteEv a = x.note; NoteEv z = a; z.on = 0; z.frame = x.off; z.len = -1;
                    L.notes.push_back(a); L.notes.push_back(z);
                    if (pads) {   // the last note's slide stands to this one's start; an eased part in 16 straight ones
                        const float was = L.sp.empty() ? .5f : L.sp.back().second;
                        auto put = [&](double t) { t = std::max(0.0, std::min(1.0, t)); L.sp.push_back({x.on + std::lround(t * span), x.pt ? (float)std::max(0.0, std::min(1.0, at(*x.pt, t, .5))) : .5f}); };
                        L.sp.push_back({x.on, was}); put(0);
                        double t0 = 0;
                        if (x.pt) for (auto& q : x.pt->a) { const double t = q.a.size() ? q.a[0].num(0) : 0;
                            if (q.a.size() > 2 && q.a[2].num(0) != 0) for (int i = 1; i < 16; i++) put(t0 + (t - t0) * i / 16);
                            if (t >= t0) { put(t); t0 = t; } }
                    }
                    // the loudness: from the last value to the note's first over 64 frames (no click), then along its pressure
                    const long last = L.gp.empty() ? -1 : L.gp.back().first; const float prev = L.gp.empty() ? 1.f : L.gp.back().second;
                    auto add = [&](long f, float v) { if (!L.gp.empty() && f < L.gp.back().first) f = L.gp.back().first; L.gp.push_back({f, v}); };
                    const float g0 = x.pp ? (float)std::pow(std::max(0.0, std::min(1.0, at(*x.pp, 0, 1))), 2) : 1.f;
                    if (last >= 0) add(std::max(last, x.on - 64), prev);
                    add(x.on, g0);
                    if (x.pp) for (auto& q : x.pp->a) { const double t = std::max(0.0, std::min(1.0, q.a.size() ? q.a[0].num(0) : 0)), v = std::max(0.0, std::min(1.0, q.a.size() > 1 ? q.a[1].num(1) : 1));
                        add(x.on + std::lround(t * span), (float)(v * v)); }
                }
                // the clips' own lanes (bend in a clip that keeps its lane, the mod wheel, ...) reach the lanes too
                for (auto& L : b.nx) for (const NoteEv& e : b.notes) if (e.on == 2) L.notes.push_back(e);
            }
            // ---- end task NP 3 ----
            // ---- task NP 23: live MPE lanes ("npmpe": N, 1..15; the page sends it while MPE input is on; see BusNode::NpLv).
            // Not on a plug-in or an instrument that listens to the input.
            if (npOk && n["npmpe"].t == JValue::Number && !b.inst->wantsInput()) {
                const int nl = std::max(0, std::min(BusNode::LANES, (int)n["npmpe"].num(0)));
                for (int li = 0; li < nl; li++) {
                    BusNode::NpLv L; L.inst = makeInst(b.instKept);
                    if (!L.inst) break;
                    L.inst->prepare(g.sr); L.inst->setTempo(g.ctx.lineBpm()); L.inst->setJson(n["inst"]); L.inst->keyNotes(n["inst"]); L.inst->places();
                    sameFiles(*L.inst);
                    b.npLv.push_back(std::move(L));
                }
            }
            // ---- end task NP 23 ----
        }
        }
        if (n["aclips"].t == JValue::Array) {   // audio clips (task NB, the bridge)
            const double fpb = g.sr * 60.0 / g.ctx.lineBpm();
            if (!sceneAudioClips(n["aclips"], g.sr, fpb, dir, opt, b.aclips, err)) return false;
        }
        b.clipsIn = n["ain"].t == JValue::Bool && n["ain"].b;   // the instrument hears the track's audio clips instead of playing beside them
        keepFrom(ko && ko->wasSource == b.isSource() ? ko->chain.get() : nullptr, ko ? &ko->made : nullptr, koi);   // task W2-C
        if (!chainOf(n["fx"], b.chain, &b.fxMap, 0, b.made)) return false;
        if (n["inst"].t == JValue::Object && n["inst"]["preset"].str() == "vst3") b.plug = true;   // task OVS
        if (b.chain) for (size_t k = 0; k < b.chain->size(); k++) if (b.chain->slot(k).type == "vst3") b.plug = true;
        if (plugHooks().araClips && !b.inst && !b.hasSrc && b.chain)   // task ARA stage 2: an ARA plug-in on an audio track gets its clips
            for (size_t k = 0; k < b.chain->size(); k++) {
                if (b.chain->slot(k).type != "vst3") continue;
                std::vector<AraClip> ac; ac.reserve(b.aclips.size());
                for (const AClip& c : b.aclips) { if (c.join) continue; AraClip x; x.at = c.at; x.off = c.off; x.len = c.len; x.L = c.L; x.R = c.R; x.src = c.src; x.id = c.id;
                    x.gain = c.gain; x.fi = c.fi; x.fo = c.fo; x.ki = c.ki; x.ko = c.ko; x.si = c.si; x.so = c.so; ac.push_back(x); }
                std::string line;
                if (plugHooks().araClips(&b.chain->slot(k).dev->proc(), ac, g.sr, g.ctx.lineBpm(), line)) { b.ara = true; break; }
            }
        if (n["fx"].t == JValue::Array) {   // task NB costs: each slot's page id (fx[k].id; the status command's costs name it)
            b.slotIds.assign(b.chain->size(), std::string());
            for (size_t k = 0; k < b.fxMap.size() && k < n["fx"].a.size(); k++) { const int sl = b.fxMap[k]; const JValue& v = n["fx"].a[k]["id"];
                if (sl >= 0 && (size_t)sl < b.slotIds.size()) b.slotIds[sl] = v.t == JValue::String ? v.s : v.t == JValue::Number ? (std::floor(v.num(0)) == v.num(0) && std::fabs(v.num(0)) < 9e15 ? std::to_string((long long)v.num(0)) : std::to_string(v.num(0))) : std::string(); }
            for (size_t k = 0; k < b.slotIds.size(); k++) if (!b.slotIds[k].empty()) b.chain->slot(k).dev->proc().named(b.id + ":" + b.slotIds[k]);
        }
        if (b.chain) b.read(*b.chain);   // who its devices listen to (ears.h)
        if (n["inst"].t == JValue::Object && n["inst"]["ksrc"].str() == "MIDI track" && n["inst"]["ksrcT"].t == JValue::String) b.instNoteSrc = n["inst"]["ksrcT"].s;
        // the track's own trim, width and phase (mxUtilOff in the app), after its devices
        if (n["trim"].t == JValue::Number || n["width"].t == JValue::Number || (n["phase"].t == JValue::Bool && n["phase"].b) || n["bmono"].t == JValue::Number) {
            const bool ph = n["phase"].t == JValue::Bool && n["phase"].b;
            char js[240]; snprintf(js, sizeof js, "{\"gain\":%.9g,\"width\":%.9g,\"phl\":%s,\"phr\":%s,\"bmf\":%.9g}", n["trim"].num(0), n["width"].num(100), ph ? "true" : "false", ph ? "true" : "false", n["bmono"].num(0));
            if (!putUtil(*b.chain, js, "@trim", b.made)) return false;
        }
        // the recording that stands by for this track's plug-ins ("rec": {f, g, n}: the sound file, its gain, the number of effects it
        // holds; only effects the app sends, so "n" counts the list "fx")
        if (const JValue& rc = n["rec"]; rc.t == JValue::Object && rc["f"].t == JValue::String && b.chain) {
            auto st = std::make_unique<StandIn>(); SceneOpts::Buf rb; std::string re; const size_t in = (size_t)std::max(0.0, rc["n"].num(0));
            st->missing = n["inst"].t == JValue::Object && n["inst"]["preset"].str() == "vst3" && !b.inst;
            st->at = b.chain->size();
            for (size_t k = 0; k < b.fxMap.size() && k < n["fx"].a.size(); k++) {
                const JValue& d = n["fx"].a[k]; const int sl = b.fxMap[k];
                if (k < in) { if (d["type"].str() == "vst3") { if (sl < 0) st->missing = true; else st->plugs.push_back((size_t)sl); } }
                else if (sl >= 0 && !d["front"].b) st->at = std::min(st->at, (size_t)sl);
            }
            if (loadAudioFile(sceneRel(dir, rc["f"].s), g.sr, opt, rb, re)) { st->L = rb.L; st->R = rb.R; st->gain = (float)rc["g"].num(1); b.stand = std::move(st); b.plug = true; }
            else if (opt.skipped) opt.skipped->push_back("recording " + rc["f"].s + " (track " + b.id + "): " + re);
        }
        for (size_t k = 0; k < b.chain->size(); k++) if (b.chain->slot(k).type == "stage") b.staged = true;   // the Stage's room: placed, so its pan rests
        for (size_t k = 0; k < b.chain->size(); k++) if (b.chain->slot(k).type == "stage" || (k < b.slotIds.size() && b.slotIds[k] == "@own")) { b.joinAt = k; break; }
        b.joinsSeen();
        g.nodes.push_back(std::move(b));
    }
    const JValue& ins = s["inputs"];
    for (auto& kv : ins.o) {
        std::vector<BusConn> v;
        for (auto& c : kv.second.a) {
            BusConn bc; bc.from = g.find(c["from"].str());
            if (bc.from < 0 && opt.lenient) continue;
            if (bc.from < 0) { err = "input from an unknown node " + c["from"].str(); return false; }
            if (c["send"].t == JValue::Number) { bc.send = true; bc.level = (float)c["send"].n; }
            if (c["sp"].t == JValue::Bool && c["sp"].b) { bc.send = true; bc.stage = true; bc.level = 0; }   // the Stage's room: the source's 'stage' device gives the level
            if (bc.send && c["pre"].t == JValue::Bool && c["pre"].b) bc.pre = true;   // task NB 1.24: a pre-fader send
            if (c["dev"].t == JValue::String && !c["dev"].s.empty()) bc.auxDev = c["dev"].s;   // task NB 0.84: that device's second output
            else if (c["dev"].t == JValue::Number) { const double d = c["dev"].num(0); bc.auxDev = std::floor(d) == d && std::fabs(d) < 9e15 ? std::to_string((long long)d) : std::to_string(d); }
            v.push_back(bc);
        }
        auto reorder = [&](const std::vector<int>& ord) -> bool {
            if (ord.size() != v.size()) { err = "order for " + kv.first + " names " + std::to_string(ord.size()) + " inputs, it has " + std::to_string(v.size()); return false; }
            std::vector<BusConn> r; for (int k : ord) { if (k < 0 || k >= (int)v.size()) { err = "bad order"; return false; } r.push_back(v[k]); }
            v = r; return true;
        };
        const JValue& o = s["order"][kv.first];
        if (o.t == JValue::Array) { std::vector<int> ord; for (auto& x : o.a) ord.push_back((int)x.n); if (!reorder(ord)) return false; }
        for (auto& eo : extraOrder) if (eo.first == kv.first && !reorder(eo.second)) return false;
        if (kv.first == "@master") g.masterIn = v;
        else { int t = g.find(kv.first); if (t < 0 && opt.lenient) continue; if (t < 0) { err = "inputs for an unknown node " + kv.first; return false; } g.nodes[t].in = v; }
    }
    if (opt.lenient) {                       // task NB 0.84: a second output of a device the source track does not have (left out, removed): not taken
        auto has = [&](const BusConn& c) { if (c.auxDev.empty()) return true; const BusNode& sn = g.nodes[c.from]; for (auto& id : sn.slotIds) if (id == c.auxDev) return true; if (opt.skipped) opt.skipped->push_back("second output of device " + c.auxDev + " on " + sn.id); return false; };
        auto keep = [&](std::vector<BusConn>& v) { std::vector<BusConn> r; for (auto& c : v) if (has(c)) r.push_back(c); v.swap(r); };
        for (auto& nd : g.nodes) keep(nd.in);
        keep(g.masterIn);
    }
    if (opt.lenient)                         // a Ducker keyed by a track the scene does not have listens to nothing
        for (auto& nd : g.nodes) { std::vector<std::pair<DevAt, std::string>> k2; for (auto& kn : nd.keyNames) if (g.find(kn.second) >= 0) k2.push_back(kn); nd.keyNames = k2; }
    return g.prepare(err);
}
inline bool loadScene(const std::string& path, BusGraph& g, size_t& frames, std::vector<std::pair<std::string, std::vector<int>>> extraOrder, std::string& err, SceneOpts opt = SceneOpts()) {
    SceneDoc d; return readScene(path, d, err) && loadScene(d, g, frames, std::move(extraOrder), err, opt);
}


}  // namespace al
