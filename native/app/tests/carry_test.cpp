// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: "Keep going into the drop" (song/carry.h).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "json.h"
#include "song/carry.h"
#include "song/shape.h"
#include "song/song.h"

using namespace fn::song;

namespace {
int gFails = 0;
void check(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++gFails;
}
}  // namespace

int main() {
  // A synth: an 8 bar build (a 1 bar riff, its last beat silent, the filter climbing and then reset by the drop), and a
  // drop with other notes
  std::string notes;
  for (int beat = 0; beat < 31; ++beat) notes += std::string(notes.empty() ? "" : ",") + "{\"p\":" + std::to_string(60 + beat % 4) + ",\"s\":" + std::to_string(beat) + ",\"l\":1,\"v\":0.8}";
  const std::string json =
      "{\"bpm\":128,\"sections\":[{\"name\":\"Build\",\"start\":0,\"len\":32},{\"name\":\"Drop\",\"start\":32,\"len\":32}],"
      "\"tracks\":[{\"id\":\"syn\",\"name\":\"Synth\",\"kind\":\"inst\",\"clips\":["
      "{\"id\":\"c1\",\"name\":\"Build\",\"start\":0,\"len\":32,\"notes\":[" + notes + "]},"
      "{\"id\":\"c2\",\"name\":\"Drop\",\"start\":32,\"len\":32,\"notes\":[{\"p\":40,\"s\":0,\"l\":1,\"v\":1}]}]}],"
      "\"pauto\":{\"t:syn:pan\":[{\"b\":0,\"v\":0.2},{\"b\":32,\"v\":0.9},{\"b\":32.001,\"v\":0.1},{\"b\":64,\"v\":0.1}]}}";
  fm::Value V;
  std::string err;
  if (!fm::json::read(json.c_str(), V, err)) { std::printf("FAIL the test song does not read: %s\n", err.c_str()); return 1; }
  auto load = [&] { auto s = std::make_unique<Song>(); check(s->openValue(V, "carry"), "the song opens"); return s; };

  {
    auto s = load();
    check(std::fabs(carryUntil(*s, 32) - 64) < 1e-9, "it carries to the end of the drop");
    RangeSel r{0, 32, {0}, {"t:syn:pan"}};
    std::string said;
    check(s->carryRange(r, 64, false, said), "carried");
    std::printf("     %s\n", said.c_str());
    const Track& t = s->tracks[0];
    double covered = 28, end = 0;  // from the gap's bar on
    int low = 0;
    for (const Clip& c : t.clips) {
      if (c.start < 64 - 1e-6 && c.start >= 28 - 1e-6) { covered += c.len; for (const Note& n : c.notes) low += n.p == 40; }
      end = std::max(end, c.start + c.len);
    }
    check(std::fabs(covered - 64) < 1e-6 && std::fabs(end - 64) < 1e-6, "no hole from the old gap to the end of the drop");
    check(low == 0, "the drop's own notes on this track gave way");
    const std::vector<Pt>& pan = s->pauto.at("t:syn:pan");
    check(std::fabs(ptsAt(pan, 33, 0) - ptsAt(pan, 31.99, 0)) < 0.02 && std::fabs(ptsAt(pan, 63, 0) - ptsAt(pan, 31.99, 0)) < 0.02, "the knob stays where the build ended");
    check(std::fabs(ptsAt(pan, 16, 0) - 0.55) < 0.02, "the build itself is as it was");
    s->undo();
    check(std::fabs(ptsAt(s->pauto.at("t:syn:pan"), 40, 0) - 0.1) < 0.01 && s->tracks[0].clips.size() == 2, "one undo takes it all back");
  }
  {
    auto s = load();
    std::string said;
    check(s->carryRange({0, 32, {0}, {"t:syn:pan"}}, 64, true, said), "carried, rising");
    const std::vector<Pt>& pan = s->pauto.at("t:syn:pan");
    check(ptsAt(pan, 48, 0) > ptsAt(pan, 33, 0) + 0.02, "rising: the knob goes on climbing");
  }
  {
    auto s = load();
    std::string said;
    check(!s->carryRange({0, 2, {0}, {}}, 64, false, said) && !said.empty(), "less than a bar is refused, in words");
  }
  {
    // a held sound (a riser: one note over the whole build) has nothing to repeat: it is held to the end of the drop
    const std::string held =
        "{\"bpm\":128,\"tracks\":[{\"id\":\"ris\",\"name\":\"Riser\",\"kind\":\"inst\",\"clips\":["
        "{\"id\":\"r1\",\"name\":\"Rise\",\"start\":0,\"len\":32,\"notes\":[{\"p\":57,\"s\":0,\"l\":32,\"v\":0.8}]},"
        "{\"id\":\"r2\",\"name\":\"Next\",\"start\":64,\"len\":8,\"notes\":[{\"p\":57,\"s\":0,\"l\":8,\"v\":0.8}]}]}]}";
    fm::Value H;
    check(fm::json::read(held.c_str(), H, err), "the held song reads");
    auto s = std::make_unique<Song>();
    check(s->openValue(H, "held"), "the held song opens");
    std::string said;
    check(s->carryRange({0, 32, {0}, {}}, 64, false, said), "carried, a held sound");
    int starts = 0;
    double sounds = 0;
    bool next = false;
    for (const Clip& c : s->tracks[0].clips) {
      if (c.start >= 64 - 1e-6) { next = true; continue; }
      // a note is heard only when it starts inside its clip
      for (const Note& n : c.notes) {
        const double at = n.s - c.off;
        if (at > -1e-6 && at < c.len - 1e-6) ++starts, sounds = std::max(sounds, c.start + std::min<double>(at + n.l, c.len));
      }
    }
    check(std::fabs(sounds - 64) < 1e-6, "the held note sounds to the end of the drop");
    check(starts == 1, "it does not start again on the way");
    check(next, "what comes after the drop stays");
  }
  {
    // the FX synth draws its riser over the note's length: a longer note would change the build, so it is left alone
    const std::string fx =
        "{\"bpm\":128,\"tracks\":[{\"id\":\"ris\",\"name\":\"Riser\",\"kind\":\"inst\",\"inst\":{\"preset\":\"sfx\",\"kind\":\"riser\"},\"clips\":["
        "{\"id\":\"r1\",\"name\":\"Rise\",\"start\":0,\"len\":32,\"notes\":[{\"p\":57,\"s\":0,\"l\":32,\"v\":0.8}]},"
        "{\"id\":\"r2\",\"name\":\"Next\",\"start\":48,\"len\":8,\"notes\":[{\"p\":57,\"s\":0,\"l\":8,\"v\":0.8}]}]}]}";
    fm::Value F;
    check(fm::json::read(fx.c_str(), F, err), "the effect song reads");
    auto s = std::make_unique<Song>();
    check(s->openValue(F, "fx"), "the effect song opens");
    std::string said;
    check(!s->carryRange({0, 32, {0}, {}}, 64, false, said) && !said.empty(), "an effect alone is left, in words");
    check(s->tracks[0].clips.size() == 2 && s->tracks[0].clips[0].len == 32 && s->tracks[0].clips[0].notes[0].l == 32, "and nothing of it changed");
  }
  {
    // any automated control is carried, and marked automation alone is enough: volume, an instrument's knob, an effect's
    const std::string three =
        "{\"bpm\":128,\"tracks\":[{\"id\":\"syn\",\"name\":\"Synth\",\"kind\":\"inst\",\"clips\":[]}],\"pauto\":{"
        "\"t:syn:vol\":[{\"b\":0,\"v\":0.3},{\"b\":32,\"v\":0.9},{\"b\":32.001,\"v\":0.3},{\"b\":64,\"v\":0.3}],"
        "\"i:syn:cut\":[{\"b\":0,\"v\":0.1},{\"b\":32,\"v\":0.7},{\"b\":32.001,\"v\":0.1},{\"b\":64,\"v\":0.1}],"
        "\"f:syn:rev:mix\":[{\"b\":0,\"v\":0},{\"b\":32,\"v\":0.6},{\"b\":32.001,\"v\":0},{\"b\":64,\"v\":0}]}}";
    fm::Value T;
    check(fm::json::read(three.c_str(), T, err), "the three control song reads");
    auto s = std::make_unique<Song>();
    check(s->openValue(T, "three"), "the three control song opens");
    std::string said;
    check(s->carryRange({0, 32, {}, {"t:syn:vol", "i:syn:cut", "f:syn:rev:mix"}}, 64, false, said), "carried, automation alone");
    std::printf("     %s\n", said.c_str());
    for (const char* pid : {"t:syn:vol", "i:syn:cut", "f:syn:rev:mix"}) {
      const std::vector<Pt>& l = s->pauto.at(pid);
      const double at = ptsAt(l, 31.99, 0);
      bool flat = true;
      for (double b = 32; b < 63.9; b += 0.25) flat = flat && std::fabs(ptsAt(l, b, 0) - at) < 0.01;
      check(flat, (std::string("no reset on ") + pid).c_str());
    }
  }
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
