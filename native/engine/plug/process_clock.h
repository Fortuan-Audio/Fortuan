// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include "../core/device.h"
#include "../../host/plugin_api.h"

namespace al {

inline void plugBars(ProcessContext& c) {
    const Bars* b = RenderContext::bars();
    if (!b) return;
    const auto at = b->at(c.playing ? c.beat : 0);
    c.sigN = at.n; c.sigD = at.d;
    if (!c.playing) return;
    c.barBeat = at.start; c.barNo = at.bar;
    c.loopA = b->loopA.load(std::memory_order_relaxed);
    c.loopB = b->loopB.load(std::memory_order_relaxed);
}

inline void plugEffectClock(ProcessContext& c, const RenderContext& ctx, bool ara) {
    const bool transport = RenderContext::rolling();
    const auto* pads = !transport && !ara ? RenderContext::padClock() : nullptr;
    const auto project = ctx.projectTempo();
    c.playing = transport || pads;
    if (const double bpm = pads ? pads->bpm : project.bpm; bpm > 1) c.tempo = bpm;
    const double frame = ctx.currentFrame;
    if (transport || ara) c.samplePos = (int64_t)std::llround(frame);
    if (transport) c.beat = project.beat0 + frame * c.tempo / 60 / c.sampleRate;
    if (pads) c.beat = ctx.beatAtCurrentFrame();   // the chain can split a quantum for parameter ramps
    else plugBars(c);
}

}  // namespace al
