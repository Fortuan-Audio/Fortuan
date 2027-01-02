// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: song structure (song/structure.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "json.h"
#include "song/song.h"
#include "song/structure.h"

using namespace fn::song;

namespace {
int gFails = 0;
void check(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++gFails;
}
std::vector<Section> row(std::initializer_list<const char*> names) {
  std::vector<Section> r;
  double a = 0;
  for (const char* n : names) {
    Section s;
    s.name = n;
    s.start = a;
    s.len = 16;
    a += 16;
    r.push_back(s);
  }
  return r;
}
}  // namespace

int main() {
  std::set<std::string> codes, names;
  for (const PartType& t : partTypes()) {
    codes.insert(t.code);
    names.insert(t.name);
    if (partNamed(t.name) != &t) check(false, "every part is found by its name");
  }
  check(codes.size() == partTypes().size() && names.size() == partTypes().size(), "no two parts share a code or a name");
  check(partNamed("Full drop 2") == partCoded("DR2") && partNamed("verse") == partCoded("VS1") && partNamed("CHORUS 3") == partCoded("DR3"), "numbered and everyday names are understood");
  check(!partNamed("Section 3") && !partNamed("") && !partNamed("12"), "a name that says nothing stays unknown");

  const PartType &riser = *partCoded("BU1"), &full = *partCoded("DR2"), &intro = *partCoded("IN2"), &out = *partCoded("OU3");
  check(partFit(riser, full) == 3, "a riser build leads into a full drop");
  check(partFit(full, intro) == 0 && partFit(out, full) == 0, "no intro after a drop, nothing but an ending after an ending");
  const auto next = partsAfter(&riser);
  check(!next.empty() && partFit(riser, *next.front()) == 3 && std::find(next.begin(), next.end(), &intro) == next.end(), "the next parts: the best first, no clash offered");
  const auto first = partsAfter(nullptr);
  check(first.size() == 7, "with nothing before: the seven openings");

  for (const SongShape& s : songShapes()) {
    std::vector<Section> have;
    for (const ShapePart& p : s.parts) {
      const PartType* t = partCoded(p.code);
      if (!t) { check(false, "a shape names only parts there are"); continue; }
      Section q;
      q.name = partName(*t, have);
      q.start = have.empty() ? 0 : have.back().start + have.back().len;
      q.len = p.bars * 4;
      have.push_back(q);
    }
    const Structure j = judge(have);
    const auto seams = seamsOf(have);
    const bool clean = std::none_of(seams.begin(), seams.end(), [](const Seam& m) { return m.fit == 0; });
    std::printf("     %s %d%s%s\n", s.name, j.score, j.hints.empty() ? "" : ": ", j.hints.empty() ? "" : j.hints[0].c_str());
    check(clean && j.score >= 70, "a shape we offer has no clash and judges well");
  }

  check(judge(row({"Verse", "Section 2", "Section 3"})).score < 0, "too few known parts: no verdict");
  const Structure bad = judge(row({"Full drop", "Filtered intro", "Verse"}));
  check(bad.score >= 0 && bad.score < 80 && !bad.hints.empty() && bad.hints.size() <= 3 && bad.hints[0] == "Full drop into Filtered intro clashes", "a clash is said first");
  std::vector<Section> gap = row({"Verse", "Filtered intro"});
  gap[1].start = 40;
  check(seamsOf(gap).empty(), "parts that do not touch have no border to judge");

  // the song: a shape goes behind what is there, one undo step, the music untouched
  const std::string json = "{\"bpm\":128,\"sections\":[{\"name\":\"Verse\",\"start\":0,\"len\":30}],\"tracks\":[{\"id\":\"a\",\"name\":\"A\",\"kind\":\"inst\",\"clips\":[{\"id\":\"c\",\"name\":\"c\",\"start\":0,\"len\":16,\"notes\":[{\"p\":60,\"s\":0,\"l\":1,\"v\":1}]}]}]}";
  fm::Value V;
  std::string err;
  if (!fm::json::read(json.c_str(), V, err)) { std::printf("FAIL the test song does not read: %s\n", err.c_str()); return 1; }
  Song s;
  check(s.openValue(V, "shape"), "the song opens");
  const SongShape& arch = songShapes()[0];
  const double from = s.addShape(arch);
  check(std::fabs(from - 32) < 1e-9, "it starts on the next bar");
  check(s.sections.size() == 1 + arch.parts.size() && s.sections[1].name == "Filtered intro" && std::fabs(s.sections[1].len - 32) < 1e-9 && s.sections[3].name == "Lifted verse", "named parts, in order, their bars");
  check(s.sections.back().color == partColour(PartKind::Ending), "coloured by kind");
  check(s.tracks[0].clips.size() == 1 && std::fabs(s.tracks[0].clips[0].start) < 1e-9, "the music stays");
  s.addShape(arch);
  check(s.sections.back().name == "Fade out 2", "a name there already gets a number");
  s.undo();
  s.undo();
  check(s.sections.size() == 1, "one undo step each");

  std::printf(gFails ? "%d FAILED\n" : "all passed\n", gFails);
  return gFails ? 1 : 0;
}
