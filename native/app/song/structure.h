// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: song structure (docs/native-ui/arrangement.md, "Song structure"). A section's name says what part of a song it
// is ("Riser build", "Full drop 2", also plain "Verse" or "Chorus"), so nothing new is kept in the song. This file knows which
// part leads well into which, which whole shapes there are, and what to say about the order of a song's sections.
#pragma once
#include <string>
#include <vector>

#include "include/core/SkColor.h"

namespace fn::song {

struct Section;

enum class PartKind { Opening, Voice, Rise, Peak, Calm, Turn, Ending };
struct PartType {
  const char* code;
  const char* name;  // as a section is named
  PartKind kind;
  int energy;        // 0..5
  int bars;          // the usual length
};
const std::vector<PartType>& partTypes();
const char* partKindName(PartKind k);
SkColor partColour(PartKind k);  // one meaning: the kind of part

// the part a section's name says, nullptr = it says none ("Section 3"). A number at the end does not count
const PartType* partNamed(const std::string& name);

// how well `b` follows `a`: 3 fits, 2 fine, 1 weak, 0 clashes. `before` stands before `a` (may be null)
int partFit(const PartType& a, const PartType& b, const PartType* before = nullptr);
const char* partFitWord(int fit);
// every part that does not clash after `a`, best first; with no `a` the openings
std::vector<const PartType*> partsAfter(const PartType* a, const PartType* before = nullptr);

struct ShapePart { const char* code; int bars; };
struct SongShape { const char* name; const char* line; std::vector<ShapePart> parts; };
const std::vector<SongShape>& songShapes();
const PartType* partCoded(const char* code);

// "Full drop", then "Full drop 2" and so on among the names there are
std::string partName(const PartType& t, const std::vector<Section>& have);

// the border between two sections that touch
struct Seam { double beat = 0; int a = -1, b = -1, fit = 2; };
std::vector<Seam> seamsOf(const std::vector<Section>& sections);

// the song's order, judged. score < 0: too few sections say what part they are
struct Structure {
  int score = -1;               // 0..100
  std::vector<std::string> hints;  // the most useful first, at most three
};
Structure judge(const std::vector<Section>& sections);

}  // namespace fn::song
