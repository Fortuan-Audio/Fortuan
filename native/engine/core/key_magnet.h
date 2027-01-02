// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Key Magnet (K1). One source value per attack, one history per melodic voice, one
// set of counts per destination. No clock reads, queues or look-ahead on the note path.
#pragma once
#include "song_notes.h"
#include <array>
#include <string>
#include <string_view>

namespace al::magnet {

enum class Mode { Off, Guide, Root, Chord, Colour, Scale, Melody };
enum class Strength { Auto, Gentle, Firm, Strict };
enum class Held { Hold, Glide, Restrike, Stop };
inline constexpr Held defaultHeld = Held::Hold;
inline constexpr const char* heldName(Held held) {
    return held == Held::Restrike ? "move" : held == Held::Stop ? "stop" : "ring";
}
inline constexpr Held trackHeld(std::string_view value) {
    return value == "move" ? Held::Restrike : value == "stop" ? Held::Stop : defaultHeld;
}
enum class Kind { Pitched, Drum, Keyswitch, Cast, Slice };
enum class Follow { Auto, Song, Track, Chord };
inline constexpr char pushSource[] = "@push-chords";
inline bool isPushSource(std::string_view id) { return id == pushSource || id.rfind("@push-chords:", 0) == 0; }
inline std::string pushSourceFor(std::string_view box) {
    if (box.empty()) return pushSource;
    uint64_t id = 14695981039346656037ull;
    for (unsigned char c : box) id = (id ^ c) * 1099511628211ull;
    return std::string(pushSource) + ":" + std::to_string(id);
}
inline Mode trackMode(std::string_view mode, std::string_view role) {
    if (mode == "off") return Mode::Off;
    if (mode == "guide") return Mode::Guide;
    if (mode == "root") return Mode::Root;
    if (mode == "chord") return Mode::Chord;
    if (mode == "colour") return Mode::Colour;
    if (mode == "scale") return Mode::Scale;
    if (mode == "melody") return Mode::Melody;
    return role == "bass" ? Mode::Root : role == "chords" ? Mode::Colour : Mode::Melody;
}
inline Follow followMode(std::string_view mode) {
    return mode == "song" ? Follow::Song : mode == "track" ? Follow::Track : mode == "chord" ? Follow::Chord : Follow::Auto;
}
inline bool leaderOnly(Follow follow) { return follow == Follow::Track || follow == Follow::Chord; }

inline int pitchClasses(uint16_t notes) {
    int count = 0;
    for (; notes; notes &= notes - 1) ++count;
    return count;
}

template<class Pitches>
inline int packVoicing(const Pitches& pitches) {
    int notes = 0, bass = 128;
    for (int p : pitches) if (p >= 0 && p < 128) {
        notes |= 1u << (p % 12);
        bass = std::min(bass, p);
    }
    return notes ? (bass << 12) | notes : 0;
}

// Chord Match's pitch-class score. Extra played tones cost more than omissions.
inline int chordMatchScore(uint16_t played, uint16_t candidate) {
    return 3 * pitchClasses(played & candidate) - 4 * pitchClasses(played & ~candidate)
           - 2 * pitchClasses(candidate & ~played);
}

struct Settings {
    Mode mode = Mode::Melody;
    Strength strength = Strength::Auto;
    Strength automatic = Strength::Gentle; // supplied between phrases, no learning here
    Held held = defaultHeld;
    bool bypass = false, preferUp = false, filter = false;
    int low = 0, high = 127;
    Strength pull() const { return strength == Strength::Auto ? automatic : strength; }
};

struct Key {
    uint16_t notes = 0;
    int root = -1;
    bool operator==(const Key& b) const { return notes == b.notes && root == b.root; }
};

struct Chord {
    uint16_t notes = 0, colours = 0; // absolute pitch classes, zero means unknown
    int root = -1, bass = -1;        // bass overrides root only in Root mode
    bool operator==(const Chord& b) const {
        return notes == b.notes && colours == b.colours && root == b.root && bass == b.bass;
    }
};

struct Source {
    Chord now;
    Key key;
    uint16_t next = 0;
    double untilMs = -1; // time to a known change, never a request to wait
    int leader = -1;     // -1 song, nonnegative track slot, -2 missing
    Chord played;        // leader's original held pitches, separate from the written chord and key
    Chord inferred;

    Chord active() const {
        if (leader == -2) return {};
        return leader < 0 ? now : inferred.notes ? inferred : played;
    }
};

struct Link {
    Follow follow = Follow::Auto;
    int leader = -1;
};

// Prefer a compatible written voicing for an incomplete chord. With no
// written evidence, a third and fifth/seventh can identify a voiced root.
// In either case keep the real bass and all the actual pitch classes.
inline Chord infer(Chord held, const Chord& written) {
    const int size = pitchClasses(held.notes);
    if (size < 2) return held;
    const uint16_t thirds = written.root < 0 ? 0 : (1u << ((written.root + 3) % 12)) | (1u << ((written.root + 4) % 12));
    const bool evidence = size >= 3 || (held.notes & written.notes & thirds);
    if (evidence && written.notes && !(held.notes & ~written.notes)) {
        Chord match = written;
        match.bass = held.bass;
        return match;
    }
    if (size < 3) return held;
    constexpr uint16_t shapes[] = {0x091, 0x089, 0x049, 0x111, 0x491, 0x891, 0x489, 0x449};
    int best = 0;
    for (int root = 0; root < 12; ++root) {
        if (!SongNotes::in(held.notes, root)) continue;
        for (const uint16_t shape : shapes) {
            const uint16_t candidate = uint16_t(((shape << root) | (shape >> (12 - root))) & 0xFFF);
            if (pitchClasses(candidate & held.notes) < 3) continue;
            const int score = chordMatchScore(held.notes, candidate) + (root == held.bass);
            if (score > best) { best = score; held.root = root; }
        }
    }
    return held;
}

inline uint16_t compatibleColours(uint16_t notes, uint16_t key) {
    const uint16_t rubs = ((notes << 1) | (notes >> 11)) & 0xFFF;
    if (!key || key == 0xFFF) key = ((notes << 2) | (notes >> 10)) & 0xFFF;
    return key & ~rubs & ~notes;
}

// Slots refer to one prepared graph. Reject a bad edit before replacing the old link.
// The same check works with a partly restored or malformed chain.
inline bool connect(Link* links, int count, int follower, Link link) {
    if (follower < 0 || follower >= count) return false;
    if (link.follow == Follow::Song) link.leader = -1;
    if (link.leader < -1 || (leaderOnly(link.follow) && link.leader < 0)) return false;
    int at = link.leader;
    for (int n = 0; at >= 0; ++n) {
        if (at >= count || at == follower || n >= count) return false;
        at = links[at].follow == Follow::Song ? -1 : links[at].leader;
    }
    links[follower] = link;
    return true;
}

// A leader supplies its played pitches. Scale mode still sees the song's key.
// The written chord remains available even when it is not the active source.
template<class ReadHeld, class NextLink>
inline Source resolve(Link link, const Source& song, int count, ReadHeld held, NextLink next) {
    if (link.follow == Follow::Song) return song;
    Source source = song;
    int i = link.leader;
    for (int depth = 0; depth < count && i >= 0 && i < count; ++depth) {
        if (const Chord chord = held(i, link.follow); chord.notes) {
            source.leader = i;
            source.played = chord;
            source.inferred = link.follow == Follow::Track ? chord : infer(chord, song.now);
            // Use the same tension rule as the chord lane, with the current song key.
            if (pitchClasses(source.inferred.notes) >= 3)
                source.inferred.colours |= compatibleColours(source.inferred.notes, song.key.notes);
            return source;
        }
        const Link upstream = next(i);
        i = upstream.follow == Follow::Song ? -1 : upstream.leader;
    }
    if (leaderOnly(link.follow)) source.leader = -2;
    return source;
}

inline Source resolve(Link link, const Source& song, const Chord* played, int count) {
    return resolve(link, song, count, [&](int i, Follow) { return played[i]; }, [](int) { return Link{}; });
}

inline double beatMs(double bpm) { return bpm > 0 && std::isfinite(bpm) ? 60000.0 / bpm : 500.0; }

struct Time {
    double ms = 0;             // monotonic input time at attack, independent of transport seeks
    double bpm = 120;
    double fromBeatMs = -1;    // absolute distance to nearest beat, negative without a clock
};

struct Id {
    size_t slot = 0;
    uint64_t serial = 0;
};

struct History {
    int played = -1, target = -1; // chosen pitch before optional filtering
    double ms = 0;
    Chord chord;
    Key key;
    int leader = -1;
    Settings settings;
    Id id;

    bool same(const Source& src, const Settings& s) const {
        return leader == src.leader && chord == src.active() && key == src.key && settings.mode == s.mode &&
               settings.strength == s.strength && settings.pull() == s.pull() && settings.bypass == s.bypass &&
               settings.low == s.low && settings.high == s.high && settings.preferUp == s.preferUp && settings.filter == s.filter;
    }
};

// The structural mask is also the guidance for Guide. An empty mask leaves the
// input alone. Scale deliberately uses only the key. A gap uses that same key.
inline uint16_t allowed(const Source& src, Mode mode) {
    if (src.leader == -2) return 0;
    const Chord c = src.active();
    const uint16_t scale = src.key.notes;
    switch (mode) {
        case Mode::Off: return 0xFFF;
        case Mode::Root: {
            const int r = c.bass >= 0 ? c.bass : c.notes ? c.root : src.key.root;
            return r >= 0 && r < 12 ? (uint16_t)(1u << r) : 0;
        }
        case Mode::Guide:
        case Mode::Chord: return c.notes ? c.notes : scale;
        case Mode::Colour: return c.notes ? c.notes | c.colours : scale;
        case Mode::Scale: return scale;
        case Mode::Melody: return c.notes | c.colours | scale;
    }
    return 0;
}

inline bool anticipates(int p, const Source& src, double bpm) {
    return src.leader == -1 && src.untilMs >= 0 && src.untilMs <= std::clamp(.25 * beatMs(bpm), 80., 180.) &&
           SongNotes::in(src.next, p);
}

using Counts = std::array<size_t, 128>;

// SongNotes supplies both neighbours. Hard locks break a tie by direction,
// chord membership (outside Scale), a free voice and finally bias. Soft pulls need one clear target.
inline int nearest(int p, uint16_t mask, uint16_t chord, const Settings& s, int direction, bool soft,
                   const Counts* counts = nullptr) {
    const int lo = std::clamp(s.low, 0, 127), hi = std::clamp(s.high, 0, 127);
    if (!mask || lo > hi) return p;
    const int down = SongNotes::snap(std::min(p, hi), mask, -1);
    const int up = SongNotes::snap(std::max(p, lo), mask, 1);
    const int d = down >= lo ? p - down : 1000, u = up <= hi ? up - p : 1000;
    if (soft && (std::min(d, u) > 1 || d == u)) return p;
    if (d != u) return d < u ? down : up;
    if (d == 1000) return p;
    if (direction) return direction > 0 ? up : down;
    if (s.mode != Mode::Scale && SongNotes::in(chord, up) != SongNotes::in(chord, down)) return SongNotes::in(chord, up) ? up : down;
    if (counts && bool((*counts)[up]) != bool((*counts)[down])) return (*counts)[up] ? down : up;
    return s.preferUp ? up : down;
}

inline bool adaptsHeld(const Settings& s) {
    return !s.bypass && s.mode != Mode::Off && s.mode != Mode::Guide;
}

// Called at a chord edge. -1 ends the input's sounding owner.
inline int heldPitch(int pitch, const Source& src, const Settings& s, const Counts* counts = nullptr) {
    if (pitch < 0 || !adaptsHeld(s) || s.held == Held::Hold || src.leader == -2) return pitch;
    if (s.held == Held::Stop) return -1;
    const uint16_t mask = allowed(src, s.mode);
    if (!mask || SongNotes::in(mask, pitch)) return pitch;
    return nearest(pitch, mask, src.active().notes, s, 0, false, counts);
}

struct HeldHarmony {
    Chord chord;
    Key key;
    int leader = -2;

    bool changed(const Source& source) {
        const auto next = source.active();
        const bool sameSource = leader != -2 && leader == source.leader;
        const bool edge = !(chord == next) || (!chord.notes && !next.notes && !(key == source.key));
        *this = {next, source.key, source.leader};
        return sameSource && edge;
    }
};

inline constexpr double phraseMemoryMs = 1000;

// A null history is appropriate for a chord or unidentified voice. Simultaneous
// attacks are never treated as a run. Repetition and steps use original keys.
inline int decide(int p, const Source& src, const Settings& s, Time t, const History* last = nullptr,
                  const Counts* counts = nullptr) {
    const Chord c = src.active();
    const uint16_t mask = allowed(src, s.mode);
    if (s.bypass || s.mode == Mode::Off || s.mode == Mode::Guide || !mask || p < 0 || p > 127) return p;
    if (p < s.low || p > s.high) return nearest(p, mask, c.notes, s, 0, false);
    if (SongNotes::in(mask, p)) return p;
    const bool expressive = s.mode == Mode::Melody || s.mode == Mode::Colour || s.mode == Mode::Chord;
    if (expressive && anticipates(p, src, t.bpm)) return p;

    const bool recent = last && last->played >= 0 && last->played < 128 && t.ms > last->ms;
    const double gap = recent ? t.ms - last->ms : 1e18;
    const int delta = recent ? p - last->played : 0;
    if (gap <= 350 && !delta && last->target >= 0 && last->target < 128 && last->same(src, s)) return last->target;

    const Strength strength = s.pull();
    const bool soft = expressive && strength != Strength::Strict;
    if (soft || s.mode == Mode::Melody) {
        if (gap <= 140 || (delta && std::abs(delta) <= 2 &&
                           gap <= std::clamp(1.2 * beatMs(t.bpm), 600., phraseMemoryMs))) return p;
        if (t.fromBeatMs > 60 || (t.fromBeatMs < 0 && gap <= 300)) return p;
        if (strength == Strength::Gentle && gap <= 600) return p;
    }
    if (soft) {
        // The natural fourth over a major third can rub. Leave it to Strict
        // in Colour. Explicit extensions and selected colours won above.
        if (s.mode == Mode::Colour && c.root >= 0 && c.root < 12 &&
            SongNotes::in(c.notes, c.root + 4) && p % 12 == (c.root + 5) % 12) return p;
        if (strength == Strength::Gentle && SongNotes::in(src.key.notes, p)) return p;
    }
    return nearest(p, soft && c.notes ? c.notes : mask, c.notes, s, gap <= phraseMemoryMs ? delta : 0, soft, counts);
}

// A later chord tone can confirm a short chromatic approach without delaying
// the attack or changing a pitch that already sounded.
inline bool resolvesApproach(const History& last, int p, const Source& src, Time t) {
    const Chord chord = src.active();
    const double gap = t.ms - last.ms;
    return last.played >= 0 && last.target == last.played && last.chord == chord && last.key == src.key &&
           gap > 0 && gap <= 350 && std::abs(p - last.played) == 1 &&
           !SongNotes::in(chord.notes | src.key.notes | chord.colours, last.played) &&
           SongNotes::in(chord.notes, p);
}
struct Attack {
    Id id;
    int played = -1, pitch = -1; // valid id with pitch -1: Filter suppressed this attack
    uint16_t guide = 0;
};
struct Release {
    int pitch = -1;      // filtered, unknown id or already released
    bool last = false;   // only the last owner sends a pitch-wide off
};
struct Change {
    Held action = Held::Hold;
    Release from;
    int to = -1;
};

// One owner (the note thread). Size to the destination's voice budget. Keep
// each Id with the original input event through overlap, pedal and note-off.
// Glide/Restrike are requests to the destination, never audio work here.
template<size_t Capacity>
class Voices {
    struct Voice {
        Id id;
        int pitch = -1, leader = -1;
        bool movable = false;
    };
    std::array<Voice, Capacity> voices{};
    std::array<size_t, Capacity> freeSlots{};
    size_t available = Capacity;
    uint64_t serial = 0;
    Counts counts{};

    Voice* find(Id id) {
        return id.serial && id.slot < Capacity && voices[id.slot].id.serial == id.serial ? &voices[id.slot] : nullptr;
    }
    Release drop(int p) { return {p, --counts[p] == 0}; }

public:
    Voices() { for (size_t i = 0; i < Capacity; ++i) freeSlots[i] = i; }
    size_t owners(int p) const { return p >= 0 && p < 128 ? counts[p] : 0; }

    // Reject before sounding anything on overflow. Never evict another key.
    [[nodiscard]] Attack on(int p, const Source& src, const Settings& s, Time t,
                            History* phrase = nullptr, Kind kind = Kind::Pitched) {
        if (!available || p < 0 || p > 127) return {};
        const bool pitched = kind == Kind::Pitched;
        const int target = pitched ? decide(p, src, s, t, phrase, &counts) : p;
        const Chord chord = src.active();
        if (pitched && phrase && phrase->leader == src.leader && resolvesApproach(*phrase, p, src, t))
            if (Voice* approach = find(phrase->id)) approach->movable = false;
        const int q = s.filter && target != p ? -1 : target;
        if (++serial == 0) ++serial;
        const Id id{freeSlots[--available], serial};
        if (pitched && phrase) *phrase = {p, target, t.ms, chord, src.key, src.leader, s, id};
        const uint16_t guide = pitched && !s.bypass && s.mode != Mode::Off ? allowed(src, s.mode) : 0;
        voices[id.slot] = {id, q, src.leader, q >= 0 && guide != 0 && s.mode != Mode::Guide};
        if (q >= 0) ++counts[q];
        return {id, p, q, guide};
    }

    // Once the key is up the pedal owns it until off(). Never bend its tail.
    void sustain(Id id) { if (Voice* v = find(id)) v->movable = false; }
    [[nodiscard]] Release off(Id id) {
        Voice* v = find(id);
        if (!v) return {};
        v->id = {};
        freeSlots[available++] = id.slot;
        return v->pitch < 0 ? Release{} : drop(v->pitch);
    }

    // Only on a harmony change within the same source. Switching leaders,
    // including the automatic return to the song, never ends a held voice.
    [[nodiscard]] Change change(Id id, const Source& src, const Settings& s, bool canGlide = false) {
        Voice* v = find(id);
        if (!v || !v->movable || v->leader != src.leader || s.held == Held::Hold ||
            s.bypass || s.mode == Mode::Off || s.mode == Mode::Guide ||
            (s.held == Held::Glide && !canGlide)) return {};
        const int p = v->pitch;
        const int q = heldPitch(p, src, s, &counts);
        if (q == p) return {};
        const Release old = drop(p);
        if (q >= 0) ++counts[q];
        v->pitch = q;
        return {s.held, old, q};
    }

    // Panic/unplug: deliver every id, including pedal-held ones, to its owner.
    template<class Send> void allOff(Send send) {
        for (auto& v : voices) if (v.id.serial) {
            const Id id = v.id;
            send(id, off(id));
        }
    }
};

} // namespace al::magnet
