// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the 3D look (core/ui/relief.h): what it adds lies on whole pixels at every interface size, it knows the
// controls of every theme, its saved shadows come back the same, and off it changes nothing. The sliding song with it:
// slide_test --depth 1.
#include <cmath>
#include <cstdio>
#include <string>

#include "core/ui/relief.h"
#include "core/ui/theme.h"
#include "core/ui/theme_maker.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkSurface.h"

using namespace fn::ui;
namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
constexpr int W = 400, H = 300;
SkBitmap picture(const Theme& t, float k, bool depth, float x, float y) {  // a button, a dial and a field, as the controls draw them
  ReliefCanvas::on = depth;
  auto s = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H));
  const Depth c(s->getCanvas(), k);
  c->clear(t.panel);
  c->scale(k, k);
  SkPaint p;
  p.setAntiAlias(true);
  p.setColor(t.btnTop);
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x, y, 40, 20), 2, 2), p);
  c->drawCircle(x + 70, y + 10, 10, p);
  p.setColor(t.well);
  c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(x, y + 40, 40, 20), 2, 2), p);
  ReliefCanvas::on = false;
  SkBitmap b;
  b.allocPixels(s->imageInfo());
  s->readPixels(b, 0, 0);
  return b;
}
bool same(const SkBitmap& a, const SkBitmap& b) {
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) if (a.getColor(x, y) != b.getColor(x, y)) return false;
  return true;
}
}  // namespace

int main() {
  for (const SavedTheme& saved : builtInThemes()) {
    ThemeCode code;
    if (!parseThemeCode(saved.code, code)) { check(false, std::string(saved.name) + ": its code"); continue; }
    const Theme t = makeTheme(code, {});
    setPageTheme(t);
    const int was = ReliefCanvas::count().shapes;
    picture(t, 2, true, 20, 20);
    check(ReliefCanvas::count().shapes == was + 3, std::string(saved.name) + ": a button, a dial and a field get depth");
  }
  ThemeCode code;
  parseThemeCode(builtInThemes()[0].code, code);
  const Theme t = makeTheme(code, {});
  setPageTheme(t);
  for (float k : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.0736f, 2.27f, 3.f}) {
    const std::string at = "at " + std::to_string(k).substr(0, 6) + ": ";
    // the control's own edges on whole pixels, as the app lays its parts out
    const float x = std::round(20 * k) / k, y = std::round(20 * k) / k;
    const SkBitmap flat = picture(t, k, false, x, y), deep = picture(t, k, true, x, y);
    auto by = [&](int px, int py) { return std::abs((int)SkColorGetR(flat.getColor(px, py)) - (int)SkColorGetR(deep.getColor(px, py))); };
    const int mid = (int)std::lround((x + 20) * k), top = (int)std::lround(y * k), low = (int)std::lround((y + 20) * k) - 1;
    check(by(mid, top) >= 8 && by(mid, top + 1) == 0, at + "a button's light line is one whole pixel");
    check(by(mid, low) >= 4 && by(mid, low - 1) == 0, at + "its dark line too");
    bool even = true;  // one strength from end to end
    for (int q = (int)std::ceil((x + 3) * k); q < (int)std::floor((x + 37) * k); ++q) even &= deep.getColor(q, top) == deep.getColor(mid, top) && deep.getColor(q, low) == deep.getColor(mid, low);
    check(even, at + "both are the same from end to end");
    check(by(mid, low + 1) > 0, at + "a shadow falls under it");
    const int wtop = (int)std::lround((y + 40) * k), wlow = (int)std::lround((y + 60) * k) - 1;
    check(by(mid, wtop) > by(mid, wtop + (int)std::lround(2.4f * k)) && by(mid, wtop - 1) == 0, at + "a field's wall throws its shadow inwards");
    check(by(mid, wlow) > 0 && by(mid, wlow - 1) == 0, at + "its lower lip is one whole pixel");
    const int made = ReliefCanvas::count().blurs;
    check(same(deep, picture(t, k, true, x, y)) && ReliefCanvas::count().blurs == made, at + "drawn again it is the same, with the kept shadows");
  }
  {
    auto s = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H));
    ReliefCanvas::on = true;
    const Depth outer(s->getCanvas(), 2);
    auto other = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H));
    {
      const Depth inner(other->getCanvas(), 2);
      check(surfaceOf(inner) == other.get() && surfaceOf(outer) == s.get(), "both know the picture under them: icons stay sharp, the song slides");
    }
    check(surfaceOf(outer) == s.get(), "and the outer one still does when the inner one is gone");
    ReliefCanvas::on = false;
    const Depth none(s->getCanvas(), 2);
    check((SkCanvas*)none == s->getCanvas(), "off: the picture's own canvas, nothing between");
  }
  check(ReliefCanvas::count().bytes < (1u << 20), "all kept shadows together stay under 1 MB (" + std::to_string(ReliefCanvas::count().bytes / 1024) + " KB)");
  std::printf("%s: %d failed\n", gFails ? "FAIL" : "PASS", gFails);
  return gFails ? 1 : 0;
}
