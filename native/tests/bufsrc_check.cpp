// SPDX-License-Identifier: GPL-3.0-or-later
#include "../engine/core/bufsrc.h"
#include <cstdio>

int main() {
    int fails = 0;
    auto check = [&](bool ok, const char* name) { printf("%s  %s\n", ok ? "ok" : "FAIL", name); fflush(stdout); if (!ok) fails++; };
    const double sr = 48000;
    auto buffer = std::make_shared<al::cr::AudioBufferData>();
    buffer->ch = {{1.f, 2.f, 3.f, 4.f, 5.f, 6.f}};
    for (double start : {0.0, 1.5}) {
        al::cr::BufferSource src(sr, 2);
        src.setBuffer(buffer); src.playbackRate().setValue(-2, 0);
        src.setLoop(true, start / sr); src.start(0.25 / sr, start / sr);
        float samples[2] = {-1.f, -1.f}; float* out[] = {samples};
        check(src.process(0, out, 2) && samples[0] == 0.f && samples[1] == 1.f + start,
              start == 0 ? "reverse loop starts at frame zero" : "reverse loop starts at a fractional loop point");
    }
    {
        al::cr::BufferSource src(sr, 2);
        src.setBuffer(buffer);
        src.playbackRate().setValue(-6, 0);
        src.setLoop(true);
        src.start(0);
        float samples[2]; float* out[] = {samples};
        for (size_t frame : {0u, 2u}) {
            check(src.process(frame, out, 2) && samples[0] == 1.f && samples[1] == 1.f,
                  "an exact reverse wrap stays inside the loop across quanta");
        }
    }
    {
        auto empty = std::make_shared<al::cr::AudioBufferData>(); empty->ch.resize(2);
        al::cr::BufferSource src(sr, 2);
        src.setBuffer(empty); src.playbackRate().setValue(0, 0); src.setLoop(true); src.start(0);
        float l[2] = {1.f, 1.f}, r[2] = {1.f, 1.f}; float* out[] = {l, r};
        check(!src.process(0, out, 2) && l[0] == 0.f && l[1] == 0.f && r[0] == 0.f && r[1] == 0.f,
              "zero-length loop renders silence");
    }
    return fails ? 1 : 0;
}
