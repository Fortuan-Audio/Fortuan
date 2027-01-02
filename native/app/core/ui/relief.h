// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the 3D look (Ilja, 2 Jan 2027: everything in 3D, subtle, nothing of the design changes, almost free; Settings >
// General > 3D look). One thin canvas between the views and the window's kept picture. It sees every button, dial, sunk box and
// fader hand as it is drawn, and adds a soft shadow beside it and a light and a dark line at its edge, each on whole pixels of
// the screen. No control knows of it, so all of them look and work as before. It costs a few small quads for each of these
// shapes, when that part of the window is drawn anyway, and nothing while nothing changes. Off = the views draw straight into
// the picture, as if this file were not there.
// Whoever draws views into a picture of its own (what floats, what is behind glass, the sliding song) wraps its canvas in
// Depth, and asks surfaceOf() for the picture under a canvas, never SkCanvas::getSurface().
#pragma once
#include <optional>

#include "include/core/SkCanvas.h"
#include "include/core/SkPath.h"
#include "include/core/SkRRect.h"
#include "include/utils/SkPaintFilterCanvas.h"

namespace fn::ui {

class ReliefCanvas : public SkPaintFilterCanvas {
 public:
  static inline bool on = false;
  struct Count { int shapes = 0, blurs = 0; size_t bytes = 0; };  // shapes given depth so far, shadows made, what the kept shadows hold
  static Count count();
  ReliefCanvas(SkCanvas* c, float k);  // k = pixels a point
  ~ReliefCanvas() override;
  static SkSurface* under(const SkCanvas* c);

 protected:
  bool onFilter(SkPaint&) const override { return true; }
  void onDrawRect(const SkRect& r, const SkPaint& p) override;
  void onDrawRRect(const SkRRect& r, const SkPaint& p) override;
  void onDrawOval(const SkRect& r, const SkPaint& p) override;
  void onDrawPath(const SkPath& a, const SkPaint& p) override;

 private:
  template <class F> void shape(const SkRRect& rr, const SkPath* path, const SkPaint& p, F&& draw);
  SkCanvas* fC;
  float fK;
  ReliefCanvas* fOuter;  // the one in use when this one began
};

// the canvas to draw views on: with depth while the look is on, else the canvas itself
class Depth {
 public:
  Depth(SkCanvas* c, float k) : fC(c) { if (ReliefCanvas::on) fC = &fR.emplace(c, k); }
  operator SkCanvas*() const { return fC; }
  SkCanvas* operator->() const { return fC; }

 private:
  SkCanvas* fC;
  std::optional<ReliefCanvas> fR;
};

// the picture a canvas draws into, with or without depth; null while it only records
inline SkSurface* surfaceOf(const SkCanvas* c) { SkSurface* s = c->getSurface(); return s ? s : ReliefCanvas::under(c); }

}  // namespace fn::ui
