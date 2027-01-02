// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "mixer/fader_looks.h"

#include <algorithm>
#include <cmath>

#include "core/ui/theme.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::ui {
namespace {
SkPaint ink(SkColor c) {
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(c);
  return p;
}
// a triangle that points at the bars: from its base at x0 to its tip at x1
void arrow(SkCanvas* c, float x0, float x1, float y, float half, SkColor col) {
  SkPathBuilder p;
  p.moveTo(x0, y - half).lineTo(x1, y).lineTo(x0, y + half).close();
  c->drawPath(p.detach(), ink(col));
}
void slab(SkCanvas* c, float l, float t, float r, float b, SkColor col) { c->drawRect(SkRect::MakeLTRB(l, t, r, b), ink(col)); }
float markAt(double db, float top, float bottom) { return bottom - (float)std::sqrt(std::pow(10, db / 20) / 2) * (bottom - top); }
// the marks of the scale beside the bars: every step short, 0 and the numbered ones longer
void marks(SkCanvas* c, float x, float top, float bottom, float small, float big, const ColumnInks& k, bool toLeft = false) {
  for (int db : {6, 3, 0, -3, -6, -9, -12, -18, -24, -30, -40}) {
    const bool main = db == 6 || db == 0 || db == -12 || db == -24 || db == -40;
    const float w = main ? big : small, y = std::round(markAt(db, top, bottom));
    slab(c, toLeft ? x - w : x, y - .5f, toLeft ? x : x + w, y + .5f, db == 0 ? k.bright : k.mark);
  }
}
// a groove the cap runs in, beside the bars
void groove(SkCanvas* c, float x, float w, float top, float bottom, SkColor col) { slab(c, x - w / 2, top, x + w / 2, bottom, col); }
// a flat light cap with a dark edge and a coloured line where the value stands
void capBox(SkCanvas* c, float x, float y, float w, float h, SkColor face, SkColor line, const ColumnInks& k, float r) {
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x - w / 2 - 1, y - h / 2 - 1, w + 2, h + 2), r, r), ink(withAlpha(k.edge, .7f)));
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x - w / 2, y - h / 2, w, h), r, r), ink(face));
  slab(c, x - w / 2, y - 1, x + w / 2, y + 1, line);
}
}  // namespace

const char* faderName(int n) {
  switch (n) {
    case kCap: return "Cap";
    case kLamps: return "Lamps";
    case kArrowRight: return "Arrow Right";
    case kSlim: return "Slim";
    case kFlatCap: return "Flat Cap";
    case kBlock: return "Block";
    case kZones: return "Zones";
    case kNumberCap: return "Number Cap";
    case kDots: return "Dots";
    case kFaderLive: return "Live Style";
    case kFaderReaper: return "Reaper Style";
    case kFaderLogic: return "Logic Style";
    case kFaderCubase: return "Cubase Style";
    case kFaderFl: return "FL Style";
    case kFaderBitwig: return "Bitwig Style";
    case kFaderProTools: return "Pro Tools Style";
    case kFaderStudioOne: return "Studio One Style";
    default: return "Column";
  }
}

void paintColumnGround(SkCanvas* c, int n, bool master, float mid, float top, float bottom, float y, const ColumnInks& k) {
  const ColumnSize s = columnSize(n, master);
  const float half = s.bar + s.gap / 2;
  switch (n) {
    case kLamps:  // the dark lamps
      for (float at = bottom; at - s.on >= top - .5f; at -= s.on + s.off)
        for (int i = 0; i < 2; ++i) {
          const float l = i ? mid + s.gap / 2 : mid - half;
          slab(c, l, at - s.on, l + s.bar, at, mix(k.mark, k.well, .55f));
        }
      marks(c, mid - half - 2, top, bottom, 0, 4, k, true);
      return;
    case kDots:  // the dark lamps as small round-cornered dots
      for (float at = bottom; at - s.on >= top - .5f; at -= s.on + s.off)
        for (int i = 0; i < 2; ++i) {
          const float l = i ? mid + s.gap / 2 : mid - half, t = at - s.on;
          const SkColor dim = mix(k.mark, k.well, .55f);
          slab(c, l + 1, t, l + s.bar - 1, at, dim);
          slab(c, l, t + 1, l + 1, at - 1, dim);
          slab(c, l + s.bar - 1, t + 1, l + s.bar, at - 1, dim);
        }
      return;
    case kBlock:
      slab(c, mid - half, top, mid + half, bottom, k.well);
      slab(c, mid - half, y, mid + half, bottom, withAlpha(k.track, .2f));
      return;
    case kZones: {
      const float a = markAt(0, top, bottom), b = markAt(-12, top, bottom);
      slab(c, mid - 15, top, mid + 15, a, mix(pageTheme().rec, k.well, .3f));
      slab(c, mid - 15, a, mid + 15, b, mix(k.mark, k.well, .55f));
      slab(c, mid - 15, b, mid + 15, bottom, mix(k.mark, k.well, .3f));
      return;
    }
    case kSlim:
      slab(c, mid - half - 5, top, mid - half - 4, bottom, k.mark);
      marks(c, mid + half + 2, top, bottom, 3, 5, k);
      break;
    case kCap:
      groove(c, mid - 27, 3, top, bottom, k.well);
      marks(c, mid - 9, top, bottom, 4, 7, k, true);
      break;
    case kFaderReaper: groove(c, mid + 18, 3, top, bottom, k.edge); break;
    case kFaderLogic: groove(c, mid - 19, 3, top, bottom, k.well); break;
    case kFaderCubase: groove(c, mid - 19, 3, top, bottom, k.well); break;
    case kFaderFl:
      groove(c, mid - 15, 5, top, bottom, k.well);
      slab(c, mid - 16, y, mid - 14, bottom, 0xffef9a3c);  // colour: FL's orange fill
      break;
    case kFaderBitwig:
      slab(c, mid - 13, top, mid + 13, bottom, k.well);
      slab(c, mid - 13, y, mid + 13, bottom, withAlpha(0xffef8a3c, .28f));  // colour: Bitwig's orange
      return;
    case kFaderProTools: groove(c, mid - 16, 2, top, bottom, k.edge); break;
    case kFaderStudioOne: groove(c, mid - 20, 2, top, bottom, k.well); break;
    default: break;
  }
  for (int i = 0; i < 2; ++i) slab(c, i ? mid + s.gap / 2 : mid - half, top, i ? mid + half : mid - s.gap / 2, bottom, k.well);
}

void paintColumnSign(SkCanvas* c, int n, float mid, float y, const ColumnInks& k) {
  auto hair = [&](float l, float r) {  // the hairline over the bars, with a soft edge so that it can be seen on a bright level
    slab(c, l, y - 1.5f, r, y + 1.5f, withAlpha(SK_ColorBLACK, .4f));
    slab(c, l, y - .5f, r, y + .5f, k.sign);
  };
  auto bar = [&](float w, float h) {
    slab(c, mid - w / 2 - 1, y - h / 2 - 1, mid + w / 2 + 1, y + h / 2 + 1, withAlpha(SK_ColorBLACK, .6f));
    slab(c, mid - w / 2, y - h / 2, mid + w / 2, y + h / 2, k.sign);
  };
  auto cap = [&](float w, float h) {  // a flat cap with its line, over the bars
    slab(c, mid - w / 2 - 1, y - h / 2 - 1, mid + w / 2 + 1, y + h / 2 + 1, k.edge);
    slab(c, mid - w / 2, y - h / 2, mid + w / 2, y + h / 2, k.cap);
    slab(c, mid - w / 2, y - 1, mid + w / 2, y + 1, k.sign);
  };
  // colour: the caps below are light on every theme, as on the desks they follow
  switch (n) {
    case kArrowRight:
      hair(mid - 13, mid + 13);
      arrow(c, mid + 23, mid + 13, y, 6, k.sign);
      return;
    case kSlim: arrow(c, mid - 17, mid - 7, y, 6, k.sign); return;
    case kFlatCap: cap(38, 14); return;
    case kBlock: slab(c, mid - 19, y - 1.5f, mid + 19, y + 1.5f, k.sign); return;
    case kZones: bar(42, 4); return;
    case kNumberCap:  // the channel writes the number on it
      slab(c, mid - 22, y - 9, mid + 22, y + 9, k.edge);
      slab(c, mid - 21, y - 8, mid + 21, y + 8, k.sign);
      return;
    case kDots: cap(34, 12); return;
    case kCap:
      slab(c, mid - 39, y - 16, mid - 15, y + 16, k.edge);
      slab(c, mid - 38, y - 15, mid - 16, y + 15, k.cap);
      slab(c, mid - 38, y - 1, mid - 16, y + 1, k.sign);
      return;
    case kLamps:
      arrow(c, mid - 26, mid - 15, y, 6, k.sign);
      slab(c, mid - 15, y - .5f, mid + 15, y + .5f, k.sign);
      return;
    case kFaderLive:
      hair(mid - 9, mid + 9);
      arrow(c, mid + 20, mid + 8, y, 6, k.sign);
      return;
    case kFaderReaper: {
      const float x = mid + 18;
      capBox(c, x, y, 22, 38, 0xffe4e2e8, k.track, k, 5);
      slab(c, x - 11, y - 9, x + 11, y - 2, 0xff8f8d96);
      slab(c, x - 11, y + 2, x + 11, y + 9, 0xffb9b6c0);
      slab(c, x - 12, y - 1, x + 12, y + 1, k.track);
      return;
    }
    case kFaderLogic:
      capBox(c, mid - 19, y, 18, 34, 0xff8d919b, SK_ColorWHITE, k, 4);
      for (float d : {-8.f, 8.f}) slab(c, mid - 26, y + d, mid - 12, y + d + 1, withAlpha(SK_ColorBLACK, .4f));
      return;
    case kFaderCubase: capBox(c, mid - 19, y, 18, 32, 0xffc9cdd4, k.track, k, 2); return;
    case kFaderFl: capBox(c, mid - 15, y, 20, 16, 0xff7d848c, 0xffef9a3c, k, 3); return;
    case kFaderBitwig:
      slab(c, mid - 13, y - 1, mid + 13, y + 1, 0xffef8a3c);
      arrow(c, mid - 23, mid - 13, y, 6, 0xffef8a3c);
      return;
    case kFaderProTools:
      capBox(c, mid - 16, y, 14, 38, 0xffcfd1d6, 0xffe8575c, k, 2);
      for (float d : {-12.f, -7.f, 7.f, 12.f}) slab(c, mid - 21, y + d, mid - 11, y + d + 1, withAlpha(SK_ColorBLACK, .35f));
      return;
    case kFaderStudioOne: capBox(c, mid - 20, y, 24, 16, 0xffeef0f4, 0xff3f97e8, k, 2); return;
    default:
      hair(mid - 13, mid + 13);
      arrow(c, mid - 24, mid - 14, y, 6, k.sign);
      return;
  }
}

}  // namespace fn::ui
