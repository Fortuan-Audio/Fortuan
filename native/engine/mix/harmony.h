// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// One immutable progression per prepared BusGraph. Only the scene loader
// sizes the table. The audio thread sees it with the rest of the graph.
#pragma once
#include "../core/key_magnet.h"
#include <string>
#include <vector>

namespace al::magnet {

enum class Layout { Pitches, KeySteps, ChordSteps };

struct TrackSettings {
    bool on = false;
    Settings pull;
    Layout layout = Layout::Pitches;
    Follow follow = Follow::Auto;
    std::string leader;
    int lowKey = 0, highKey = 127;   // the Key Range on its cable: keys outside it play as pressed
    bool follows(int p) const { return p >= lowKey && p <= highKey; }

    void read(const JValue& v) {
        lowKey = 0; highKey = 127;
        if (const auto& keys = v["keys"].a; keys.size() == 2) {
            lowKey = (int)std::clamp(keys[0].num(0), 0., 127.);
            highKey = (int)std::clamp(keys[1].num(127), (double)lowKey, 127.);
        }
        on = v["on"].t == JValue::Bool && v["on"].b;
        follow = followMode(v["source"].s);
        leader = v["leader"].s;
        pull.mode = trackMode(v["mode"].s, v["role"].s);
        pull.held = trackHeld(v["held"].s);
        const auto& strength = v["strength"].s;
        pull.strength = strength == "gentle" ? Strength::Gentle : strength == "firm" ? Strength::Firm :
                        strength == "strict" ? Strength::Strict : Strength::Auto;
        const auto& keys = v["layout"].s;
        layout = keys == "key" ? Layout::KeySteps : keys == "chord" ? Layout::ChordSteps : Layout::Pitches;
    }

    int key(int p, const Source& source) const {
        if (layout == Layout::Pitches || p < 0 || p > 127) return p;
        constexpr int degree[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};
        const Chord chord = source.active();
        const uint16_t tones = layout == Layout::ChordSteps && chord.notes ? chord.notes : source.key.notes;
        const int root = layout == Layout::ChordSteps && chord.notes ? chord.root : source.key.root;
        if (!tones || root < 0 || degree[p % 12] < 0) return p;
        const int q = SongNotes::walk(p / 12 * 12 + root, degree[p % 12], tones);
        if (q < 0) return q + 12;
        return q > 127 ? q - 12 * ((q - 127 + 11) / 12) : q;
    }
};

// Pitch-class counts plus the real lowest MIDI note. A Push pad can add or
// remove its entire voicing in one event, including notes shared with other pads.
struct HeldInput {
    struct State {
        uint16_t notes = 0;
        int low = 128;
        Chord settled;
        double changedMs = -1;
        Chord chord() const { return low < 128 ? Chord{notes, 0, low % 12, low % 12} : Chord{}; }
        Chord interpreted(double ms) const {
            if (settled.notes && ms - changedMs < recognitionMs) return settled;
            if (pitchClasses(notes) >= 3) return chord();
            return notes ? settled : Chord{};
        }
    };
    static constexpr double recognitionMs = 40;
    std::array<unsigned, 12> classes{};
    std::array<unsigned, 128> basses{};
    uint16_t notes = 0;
    int low = 128;
    Chord settled;
    double changedMs = -1;

    void change(uint16_t mask, int bass, bool down) {
        if (!mask || bass < 0 || bass > 127) return;
        if (down) {
            ++basses[bass];
            low = std::min(low, bass);
        } else {
            if (!basses[bass]) return;
            --basses[bass];
            if (bass == low) while (low < 128 && !basses[low]) ++low;
        }
        for (int p = 0; p < 12; ++p) if (SongNotes::in(mask, p)) {
            if (down) { ++classes[p]; notes |= 1u << p; }
            else if (classes[p] && !--classes[p]) notes &= ~(1u << p);
        }
    }

    void key(int p, bool down) { if (p >= 0 && p < 128) change(1u << (p % 12), p, down); }
    State state() const { return {notes, low, settled, changedMs}; }
    void recognise(State before, double ms) {
        if (before.notes == notes && before.low == low) return;
        if (pitchClasses(before.notes) >= 3 && (!settled.notes || ms - before.changedMs >= recognitionMs))
            settled = before.chord();
        else if (!before.notes && ms - before.changedMs >= recognitionMs) settled = {};
        changedMs = ms;
    }
};

class Harmony {
    std::vector<SongNotes> pages;
public:
    void read(const JValue& h) {
        pages.clear();
        if (h.t != JValue::Object) return;
        const auto& line = h["tl"].a;
        const double key = h["kp"].num(), root = h["kr"].num(NAN);
        if (!(key >= 1 && key <= 4095 && root >= -1 && root < 12) || h["src"].s != "bass" ||
            h["tl"].t != JValue::Array || (line.size() & 1)) return;
        for (size_t i = 0; i < line.size(); i += 2) {
            const double b = line[i].num(NAN), m = line[i + 1].num(-1);
            if (!std::isfinite(b) || (i && b < line[i - 2].n) || !(m >= 0 && m < (13 << 24))) return;
        }
        pages.resize(std::max<size_t>(1, (line.size() / 2 + SongNotes::kMax - 1) / SongNotes::kMax));
        for (size_t i = 0; i < pages.size(); ++i) pages[i].readPage(h, i * SongNotes::kMax);
    }

    Source at(double beat, double bpm) const {
        return atWithTiming(beat, [=](double next) { return (next - beat) * beatMs(bpm); });
    }

    // Chord positions are in song beats. A prepared graph can supply elapsed milliseconds on its own clock.
    template<class UntilMs>
    Source atWithTiming(double beat, const UntilMs& untilMs, double* nextBeat = nullptr, double tolerance = 1e-6) const {
        if (pages.empty()) return {};
        auto it = std::upper_bound(pages.begin() + 1, pages.end(), beat + tolerance,
            [](double b, const SongNotes& page) { return b < page.b[0]; }) - 1;
        const int i = it->stepAt(beat, tolerance);
        Source s;
        s.key = {it->base == 0xFFF ? (uint16_t)0 : it->base, it->root};
        if (i >= 0 && it->ch[i]) {
            s.now.notes = it->ch[i];
            s.now.root = it->low[i] - 1;
            s.now.colours = it->m[i] & ~it->ch[i];
        }
        int next = i + 1;
        if (next == it->n) { ++it; next = 0; }
        if (nextBeat && it != pages.end()) *nextBeat = it->b[next];
        if (it != pages.end() && it->ch[next]) {
            s.next = it->ch[next];
            s.untilMs = untilMs(it->b[next]);
        }
        return s;
    }
};

} // namespace al::magnet
