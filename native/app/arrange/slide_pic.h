// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the kept picture of a part that scrolls (docs/native-ui/arrangement.md, "The song slides"). It is as big as the
// view and used round: the content's pixel (x, y) lies at (x mod width, y mod height), so a scroll copies nothing. The song
// (timeline_slide.cpp) and the track headers (there too) each have one, and only while they scroll.
#pragma once
#include <functional>
#include <vector>

#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkSurface.h"

class SkCanvas;

namespace fn::ui {

struct SlidePic {
  struct Stats { int kept = 0, whole = 0; double share = 0; size_t bytes = 0; };  // frames from the kept picture, those that drew all of it, the part drawn last, what it holds
  sk_sp<SkSurface> s;
  SkISize size{0, 0};
  SkIPoint at{0, 0};           // the content's pixel in the view's top left corner, as last drawn
  float k = 0;
  std::vector<SkIRect> stale;  // pixels of the content
  bool all = true, shown = false, guard = false, moved = false;  // shown: the last frame came from it. guard: only the place changes. moved: since the frame before
  Stats n;

  static bool whole(double x, double y, SkIPoint& at);  // false: that place is not on whole pixels
  static void put(std::vector<SkIRect>& list, SkIRect r);  // two areas become one when that draws little more than they do
  void mark(const SkRect& area, float k, SkIPoint at);     // this part of the view (its points from the upper left corner) has to be drawn anew
  void drop();
  // false: it cannot be kept, draw as always. clear = the view leaves parts of itself empty. more = areas of the view (pixels) to
  // draw anew besides what comes into view; paint draws the view in its own points
  bool draw(SkCanvas* c, const SkRect& area, float k, SkIPoint at, bool clear, const std::function<void(int dx, std::vector<SkIRect>&)>& more, const std::function<void(SkCanvas*)>& paint);
};

}  // namespace fn::ui
