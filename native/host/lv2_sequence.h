// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include "lv2_parts.h"
#include "lv2/event/event.h"

namespace al::lv2 {

// ---- a list of events for a port
struct Seq {
    const Port* p = nullptr; std::vector<uint64_t> mem; uint32_t cap = 0;
    uint32_t reserved = 0;
    LV2_Event_Buffer old{};   // the way before atoms
    LV2_Atom_Sequence* s() { return (LV2_Atom_Sequence*)mem.data(); }
    const LV2_Atom_Sequence* s() const { return (const LV2_Atom_Sequence*)mem.data(); }
    void size(uint32_t n) { cap = n; mem.assign(n / 8 + 1, 0); }
    uint32_t midiBytes(int count) const {
        const auto header = p->kind == Port::Event ? sizeof(LV2_Event) : sizeof(LV2_Atom_Event);
        return (uint32_t)(((header + 3 + 7) & ~size_t{7}) * (size_t)count);
    }
    void* where() { return p->kind == Port::Event ? (void*)&old : (void*)mem.data(); }
    void clear() {
        if (p->kind == Port::Event) { old = {}; old.data = (uint8_t*)mem.data(); old.header_size = sizeof old; old.capacity = cap; return; }
        s()->atom.type = Ids::get().Sequence; s()->atom.size = sizeof(LV2_Atom_Sequence_Body); s()->body.unit = 0; s()->body.pad = 0;
    }
    void offer() {   // to be written
        if (p->kind == Port::Event) { clear(); return; }
        s()->atom.type = Ids::get().Chunk; s()->atom.size = cap - (uint32_t)sizeof(LV2_Atom); s()->body.unit = 0; s()->body.pad = 0;
    }
    bool add(int64_t frame, uint32_t type, uint32_t n, const void* body) {
        if (p->kind == Port::Event) {
            const uint32_t all = (uint32_t)(sizeof(LV2_Event) + n + 7) & ~7u;
            if (type > 65535 || n > 65535 || old.size + all > cap - reserved) return false;
            LV2_Event e{}; e.frames = (uint32_t)frame; e.type = (uint16_t)type; e.size = (uint16_t)n;
            memcpy(old.data + old.size, &e, sizeof e); memcpy(old.data + old.size + sizeof e, body, n);
            old.size += all; old.event_count++;
            return true;
        }
        const uint32_t at = (uint32_t)sizeof(LV2_Atom) + s()->atom.size, all = ((uint32_t)sizeof(LV2_Atom_Event) + n + 7) & ~7u;
        if (at + (size_t)all > cap - reserved) return false;
        uint8_t* q = (uint8_t*)mem.data() + at; LV2_Atom_Event e{}; e.time.frames = frame; e.body.size = n; e.body.type = type;
        memcpy(q, &e, sizeof e); if (n) memcpy(q + sizeof e, body, n);
        s()->atom.size += all;
        return true;
    }
};

}  // namespace al::lv2
