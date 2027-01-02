// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What the devices of a chain listen to beside the sound that runs through them: another track's sound (a sidechain key) and
// another track's newest note. The tracks and the Master have the same ears, and so has a device that stands inside a Rack or in
// Serpent's loop (Processor::inner): it hears its key as if it stood on the track itself.
#pragma once
#include <algorithm>
#include <string>
#include <utility>
#include <vector>
#include "../core/graph.h"
#include "../core/delay_ring.h"

namespace al {

struct DevAt {   // a device of a chain: its slot, and which one inside it (-1: the slot's own)
    size_t slot = 0; int in = -1;
    DevAt() = default;
    DevAt(size_t s, int i = -1) : slot(s), in(i) {}
    bool operator==(const DevAt& o) const { return slot == o.slot && in == o.in; }
    Processor* dev(Chain* c) const {
        if (!c || slot >= c->size()) return nullptr;
        Processor& pr = c->slot(slot).dev->proc();
        if (in < 0) return &pr;
        ChainSlot* s = pr.inner((size_t)in).slot; return s ? &s->dev->proc() : nullptr;
    }
    bool on(Chain* c) const { return c && slot < c->size() && c->slot(slot).on; }
    int before(Chain* c) const { return in < 0 || !on(c) ? 0 : c->slot(slot).dev->proc().inner((size_t)in).before; }   // how late the sound reaches it inside its Rack
};
// every device of a chain, those inside a Rack or Serpent too: f(place, slot)
template <class F> void eachDevice(Chain& c, F&& f) {
    for (size_t k = 0; k < c.size(); k++) {
        f(DevAt(k), c.slot(k));
        for (int i = 0;; i++) { ChainSlot* s = c.slot(k).dev->proc().inner((size_t)i).slot; if (!s) break; f(DevAt(k, i), *s); }
    }
}

// whether a device inside this one (a Rack's, a Serpent's) listens to another track: a key or notes
inline bool innerListens(Processor& p);
// every sidechain pointer of a device and of those inside it: the old graph's sound goes away with that graph
inline void dropKeys(Processor& p) {
    p.keyL = nullptr; p.keyR = nullptr; p.keysHeld = {};
    for (int i = 0;; i++) { ChainSlot* s = p.inner((size_t)i).slot; if (!s) break; dropKeys(s->dev->proc()); }
}

struct Ears {
    std::vector<std::pair<DevAt, std::string>> keyNames; std::vector<std::pair<DevAt, int>> keys;   // sidechain keys: the device, the track whose sound is its key (its name, its node)
    std::vector<DevAt> keyPreSlots;          // the devices whose key is taken before the source's fader ("sc":{"src","tap":"fx"}), so a track turned down or muted still drives them
    std::vector<std::pair<DevAt, std::string>> noteNames; std::vector<std::pair<DevAt, int>> kinSlots;   // the device, the track whose newest note it reads
    std::vector<std::string> playNames;      // the tracks a device here plays (Catch's "playT")
    struct KeyLine { int late = 0, room = 0; DelayRing dl; std::vector<float> L, R; };
    std::vector<KeyLine> keyLines;           // delay compensation: a key that arrives early waits (one for each of `keys`)
    bool keyPre(const DevAt& a) const { return std::find(keyPreSlots.begin(), keyPreSlots.end(), a) != keyPreSlots.end(); }

    // the track a device takes its key from: the sidechain row (p.sc.src), or p.src where the device has only that
    static std::string keyOf(const std::string& type, const JValue& p) {
        auto text = [](const JValue& v) { return v.t == JValue::String ? v.s : std::string(); };
        auto is = [&](std::initializer_list<const char*> l) { for (const char* t : l) if (type == t) return true; return false; };
        const std::string row = p["sc"].t == JValue::Object ? text(p["sc"]["src"]) : std::string();
        if (is({"ott", "mband", "eq", "comp", "gate", "trans", "reson", "chim", "thrt"}) || (type == "tala" && p["tiles"].str() == "track")) return row;
        if (type == "bhole") return row.empty() ? text(p["src"]) : row;
        if (type == "duck" || (type == "ftvs" && p["trig"].str() == "audio")) return text(p["src"]);
        return {};
    }
    // the track whose notes a device follows
    static std::string notesOf(const std::string& type, const JValue& p) {
        // Voice Effects: the voices sing the notes that are held, or the voice is tuned to them
        if (type == "voice") return p["harm"].str() == "played" || p["scaleN"].str() == "played" ? p["ksrcT"].str() : std::string();
        if (type == "comb") return p["psrc"].str() == "notes" ? p["ptrk"].str() : std::string();
        // Filament and Resonant Matter as effects: those the app marked with "kv": 1 (an older song's stayed at its Note)
        if (type == "latt" || ((type == "fila" || type == "rmat") && p["kv"].num(0) == 1)) return p["ksrc"].str() == "MIDI track" ? p["ksrcT"].str() : std::string();
        return {};
    }
    void read(Chain& c) {   // the loader: who listens to whom
        keyNames.clear(); keyPreSlots.clear(); noteNames.clear(); playNames.clear();
        eachDevice(c, [&](DevAt at, ChainSlot& s) {
            if (std::string k = keyOf(s.type, s.params); !k.empty()) keyNames.push_back({at, std::move(k)});
            if (std::string k = notesOf(s.type, s.params); !k.empty()) noteNames.push_back({at, std::move(k)});
            if (s.type == "catch" && s.params["playT"].t == JValue::String && !s.params["playT"].s.empty()) playNames.push_back(s.params["playT"].s);
            if (s.params["sc"].t == JValue::Object && s.params["sc"]["tap"].str() == "fx") keyPreSlots.push_back(at);
        });
    }
};

inline bool innerListens(Processor& p) {
    for (int i = 0;; i++) {
        ChainSlot* s = p.inner((size_t)i).slot; if (!s) return false;
        if (!Ears::keyOf(s->type, s->params).empty() || !Ears::notesOf(s->type, s->params).empty() || innerListens(s->dev->proc())) return true;
    }
}

}  // namespace al
