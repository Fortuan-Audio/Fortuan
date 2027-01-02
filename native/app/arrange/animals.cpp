// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "arrange/animals.h"

#include <cmath>
#include <vector>

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/utils/SkParsePath.h"

namespace fn::ui {
namespace {

// one 40 x 40 box each: strokes, the big drawing's extra strokes, eyes {x, y, r}, filled marks, which strokes move
// {stroke, pivot x, pivot y, degrees}, and the soft flat shapes under the strokes {path, strength 0..1} (the second set of
// drawings, 2 Jan 2027; a drawing without them has its closed strokes tinted instead)
struct Eye { float x, y, r; };
struct Move { int stroke; float x, y, deg; };
struct Soft { const char* d; float strength; };
struct Drawing {
  SkColor ink;
  std::vector<const char*> strokes, more;
  std::vector<Eye> eyes;
  std::vector<const char*> filled;
  std::vector<Move> moves;
  std::vector<Soft> soft;
};

const Drawing& drawing(Animal a) {
  static const Drawing kAll[] = {
#include "arrange/animals_data.inc"
  };
  return kAll[(int)a];
}

SkPath path(const char* d) {
  SkPath p;
  if (auto made = SkParsePath::FromSVGString(d)) p = *made;
  return p;
}

}  // namespace

SkColor animalInk(Animal a) { return drawing(a).ink; }

void drawAnimal(SkCanvas* c, Animal which, const SkRect& r, const AnimalLook& look, float t) {
  const Drawing& a = drawing(which);
  SkAutoCanvasRestore all(c, true);
  c->translate(r.left(), r.top());
  c->scale(r.width() / 40, r.height() / 40);
  const float u = t < 0 ? 0 : std::fmod(t, 3.f);
  const float sway = t < 0 ? 0 : std::sin(u / 3 * (float)M_PI) * std::sin(t * 7);
  const float open = t >= 0 && u > 2.55f && u < 2.75f ? 0.15f : 1.f;
  // small: bold, about 1.4 points wide; big: hairlines that grow a little with the size
  const float px = 40 / std::max(1.f, r.width());
  const float w = look.big ? std::max(0.6f, 1.8f * px) : std::max(2.2f, 1.4f * px);
  SkPaint line, fill;
  line.setAntiAlias(true);
  line.setStyle(SkPaint::kStroke_Style);
  line.setStrokeCap(SkPaint::kRound_Cap);
  line.setStrokeJoin(SkPaint::kRound_Join);
  line.setStrokeWidth(w);
  line.setColor(look.ink);
  fill.setAntiAlias(true);
  fill.setColor(look.ink);
  SkPaint body = fill;
  body.setAlphaf(body.getAlphaf() * 0.16f);
  if (look.tint)
    for (const Soft& b : a.soft) {
      SkPaint soft = fill;
      soft.setAlphaf(soft.getAlphaf() * b.strength);
      c->drawPath(path(b.d), soft);
    }
  for (size_t i = 0; i < a.strokes.size(); ++i) {
    const SkPath p = path(a.strokes[i]);
    SkAutoCanvasRestore one(c, true);
    for (const Move& m : a.moves)
      if (m.stroke == (int)i && sway != 0) c->rotate(m.deg * sway, m.x, m.y);
    if (look.tint && a.soft.empty() && p.isLastContourClosed()) c->drawPath(p, body);
    c->drawPath(p, line);
  }
  if (look.big) {
    SkPaint thin = line;
    thin.setStrokeWidth(w * 0.75f);
    thin.setAlphaf(thin.getAlphaf() * 0.6f);
    for (const char* d : a.more) c->drawPath(path(d), thin);
  }
  for (const Eye& e : a.eyes) {
    const float rr = look.big ? e.r : e.r * 1.15f;
    c->drawOval(SkRect::MakeLTRB(e.x - rr, e.y - rr * open, e.x + rr, e.y + rr * open), fill);
  }
  for (const char* d : a.filled) c->drawPath(path(d), fill);
}

}  // namespace fn::ui
