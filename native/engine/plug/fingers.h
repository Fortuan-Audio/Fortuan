// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// MPE for plug-ins: every finger bends, presses and slides its own note. The engine names the fingers (Instrument::fingers); a finger's
// note goes to the plug-in on a MIDI channel of its own (2 to 16; channel 1 is for everything else), as an MPE keyboard would send it, and
// each format carries that in its own way (VST3: note expression, CLAP: note expression, Audio Units: MIDI). A plug-in that does not
// know MPE gets one voice for all: the bend of the first finger down (up to 2 semitones), the firmest pressure, the last slide.
// Audio thread; no allocation.
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>

namespace al {

// The engine's controllers for fingers: Instrument::ctl(kind, 0, v) with kind = of(finger, what). 0 to 15 are played live, 16 to 31 come
// from clips. Bend in semitones; Press as the engine's loudness (.45 the lightest touch, 1 the firmest); Slide 0..1, .5 the middle;
// On and Off: v is the pitch of the note that comes or ends next, and it is this finger's.
struct FingerCtl {
    static constexpr int BASE = 16, COUNT = 32, LIVE = 16;
    enum What { Bend, Press, Slide, On, Off };
    static int of(int finger, What w) { return BASE + finger * 8 + w; }
    static bool is(int kind) { return kind >= BASE && kind < BASE + COUNT * 8; }
    static int finger(int kind) { return (kind - BASE) / 8; }
    static What what(int kind) { return (What)((kind - BASE) % 8); }
};

// Plug-ins that play MPE as soon as it arrives, or have a switch for it in their window, and tell no host about it
inline bool mpeByName(const std::string& name) {
    std::string n; for (unsigned char c : name) if (std::isalnum(c)) n += (char)std::tolower(c);
    for (const char* k : {"equator", "surgext", "vital", "vitalium", "serum2", "pigments", "phaseplant", "cypher2", "strobe2", "animoog", "osmose", "haken", "continuum", "hive2", "diva", "zebra", "repro", "bazille", "ace", "seaboard"})
        if (n == k || (std::string(k).size() > 4 && n.rfind(k, 0) == 0)) return true;
    return false;
}

// E: the format's NoteEvent, Q: the list the events of this block go into (push_back, size, operator[]), never past `most`
template <class E, class Q> class Fingers {
public:
    // The shared queue must be able to end every plain note and finger, and lift sustain.
    static constexpr size_t releaseRoom = 128 + FingerCtl::COUNT + 1;
    explicit Fingers(Q& q, size_t most) : q_(q), most_(most) { clear(); }
    bool roomForMore(size_t count = 1) const { return q_.size() + count + releaseRoom <= most_; }
    void mpe(bool on) { if (on != mpe_) { mpe_ = on; clear(); } }
    bool mpe() const { return mpe_; }
    void takeFrom(const Fingers& o) {   // the fingers that are down go along to another wrapper of the same plug-in
        if (mpe_ != o.mpe_) return;
        std::copy(o.f_, o.f_ + FingerCtl::COUNT, f_); std::copy(o.ch_, o.ch_ + 16, ch_); std::copy(o.on_, o.on_ + 128, on_); std::copy(o.off_, o.off_ + 128, off_); clock_ = o.clock_; press_ = o.press_;
    }

    void control(int kind, double v) {
        const int f = FingerCtl::finger(kind); F& x = f_[f];
        switch (FingerCtl::what(kind)) {
            case FingerCtl::On: on_[pitchOf(v)] = (int8_t)f; return;
            case FingerCtl::Off: off_[pitchOf(v)] = (int8_t)f; x.ends = x.pitch == pitchOf(v); return;
            case FingerCtl::Bend: x.v[0] = (float)std::max(-48.0, std::min(48.0, v)); break;
            case FingerCtl::Press: x.v[1] = (float)std::max(0.0, std::min(1.0, (v - .45) / .55)); break;
            case FingerCtl::Slide: { const double s = std::max(0.0, std::min(1.0, v)); x.v[2] = (float)((s <= .5 ? 128 * s : 64 + 126 * (s - .5)) / 127); break; }
        }
        if (x.pitch < 0 || x.ends) return;   // for its next note
        if (const int w = FingerCtl::what(kind); mpe_) say(x.ch, w, w ? x.v[w] : x.v[0] + x.tune); else together(FingerCtl::what(kind), f);
    }
    // the song's own tuning (engine/core/key_tuning.h): a note no finger plays gets a free one, so that it can stand where its key sounds.
    // Only a plug-in that knows MPE; for every other one the note stays where it is
    void lend(int pitch) {
        if (!mpe_ || on_[pitch] >= 0) return;
        for (int f = FingerCtl::COUNT - 1; f >= FingerCtl::LIVE; f--) if (f_[f].pitch < 0) { f_[f].v[0] = f_[f].v[1] = 0; f_[f].v[2] = 64.f / 127; on_[pitch] = (int8_t)f; return; }
    }
    // tune: how far from its key the note sounds, in half steps
    // true: the note is a finger's and has been taken care of (noteOff: `plain`, the track's own note of that pitch is held too)
    bool noteOn(int pitch, double vel, double tune = 0) {
        const int f = on_[pitch]; if (f < 0) return false;
        on_[pitch] = -1; F& x = f_[f]; end(f);
        // A strike can steal a channel, then add three expressions and the actual note.
        if (!roomForMore(5)) return true;
        x.pitch = pitch; x.age = ++clock_; x.tune = mpe_ ? (float)tune : 0;
        if (mpe_) {
            x.ch = freeChannel(f); ch_[x.ch] = {f, clock_};
            for (int w = 0; w < 3; w++) say(x.ch, w, w ? x.v[w] : x.v[0] + x.tune);   // where the finger is, before its note
            note(true, x.ch, pitch, vel);
        } else { x.ch = 0; together(0, f); together(1, f); if (std::fabs(x.v[2] - 64.f / 127) > .001f) together(2, f); note(true, 0, pitch, vel); }
        return true;
    }
    bool noteOff(int pitch, bool plain) {
        int f = off_[pitch]; off_[pitch] = -1;
        if (f >= 0 && f_[f].pitch != pitch) f = -1;
        if (f < 0 && !plain) for (int i = 0; i < FingerCtl::COUNT; i++) if (f_[i].pitch == pitch && (f < 0 || f_[i].age < f_[f].age)) f = i;   // the one that began first
        if (f < 0) return false;
        end(f); return true;
    }
    void allOff() { for (int i = 0; i < FingerCtl::COUNT; i++) end(i); }
    int held() const { int n = 0; for (const F& x : f_) n += x.pitch >= 0; return n; }

private:
    struct F { int pitch = -1, ch = 0; bool ends = false; uint64_t age = 0; float v[3] = {0, 0, 64.f / 127}, tune = 0; };   // bend in semitones; pressure and slide 0..1
    struct Ch { int f = -1; uint64_t at = 0; };
    static int pitchOf(double v) { return std::max(0, std::min(127, (int)std::lround(v))); }
    void clear() { for (F& x : f_) x = F(); for (Ch& c : ch_) c = Ch(); for (int i = 0; i < 128; i++) on_[i] = off_[i] = -1; clock_ = 0; }
    // the channel that has been silent the longest, so a note that still rings keeps its bend; all in use: the oldest note ends
    int freeChannel(int f) {
        int best = -1; for (int c = 1; c < 16; c++) if (ch_[c].f < 0 && (best < 0 || ch_[c].at < ch_[best].at)) best = c;
        if (best < 0) { for (int c = 1; c < 16; c++) if (best < 0 || ch_[c].at < ch_[best].at) best = c; if (ch_[best].f != f) end(ch_[best].f); }
        return best;
    }
    void end(int f) {
        F& x = f_[f]; if (x.pitch < 0) return;
        note(false, x.ch, x.pitch, 0); x.pitch = -1; x.ends = false;
        if (mpe_) ch_[x.ch] = {-1, ++clock_}; else { const int n = first(); if (n >= 0) together(0, n); together(1, n); }
    }
    int first() const { int n = -1; for (int i = 0; i < FingerCtl::COUNT; i++) if (f_[i].pitch >= 0 && (n < 0 || f_[i].age < f_[n].age)) n = i; return n; }
    // a plug-in without MPE: one bend, one pressure, one slide for all fingers
    void together(int w, int f) {
        if (w == 0) { if (f == first()) put(0, 2, 0, std::max(-1.f, std::min(1.f, f_[f].v[0] / 2))); return; }
        if (w == 1) { float p = 0; for (const F& x : f_) if (x.pitch >= 0) p = std::max(p, x.v[1]); if (p != press_) { press_ = p; put(0, 3, 0, p); } return; }
        put(0, 1, 74, f_[f].v[2]);
    }
    void say(int ch, int w, float v) { if (w == 0) put(ch, 2, 0, v / 48); else if (w == 1) put(ch, 3, 0, v); else put(ch, 1, 74, v); }
    void note(bool on, int ch, int pitch, double vel) {
        if (q_.size() >= most_) return;
        E e; e.offset = 0; e.on = on; e.channel = ch; e.pitch = pitch; e.velocity = (float)vel; q_.push_back(e);
    }
    // a value for a channel; one already on its way in this block takes the new number (nothing lies between them in time)
    void put(int ch, int kind, int num, float v) {
        for (size_t i = q_.size(); i-- > 0;) {
            E& e = q_[i]; if (e.channel != ch) continue;
            if (e.kind == kind && (kind != 1 || e.pitch == num)) { e.velocity = v; return; }
            if (e.kind == 0 && !e.on) break;
        }
        if (!roomForMore()) return;
        E e; e.offset = 0; e.kind = kind; e.channel = ch; e.pitch = num; e.velocity = v; q_.push_back(e);
    }
    Q& q_; size_t most_; bool mpe_ = false; uint64_t clock_ = 0; float press_ = 0;
    F f_[FingerCtl::COUNT]; Ch ch_[16]; int8_t on_[128], off_[128];
};

}  // namespace al
