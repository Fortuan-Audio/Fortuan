// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "frame/screens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/ui/dot_filter.h"
#include "core/ui/screen_profile.h"
#include "core/ui/view.h"
#include "frame/notices.h"
#include "platform/platform.h"

namespace fn::frame {
using ui::ScreenDots;
namespace {
constexpr const char* kOwn = "screen.own";  // {"<screen>": {"zoom": 1.875, "kind": "qdoled", "mm": 0.343, "lap": false, "told": "..."}, "last": "<screen>"}
constexpr double kLaptop = 0.92;            // a laptop is looked at from a little nearer: Ilja's own two sizes, 185 % and 135 %, differ by this
constexpr double kPoint = 0.24;             // millimetres a point for somebody who picked no size yet, at arm's length
// Never tiny (Ilja, 31 Dec 2026, a 4K screen at 100 %): however a size is come by, the screen's height is never more than
// kMostHigh points, and the usual size leaves it kUsualHigh of them (4K shown pixel by pixel: 200 %, Ilja's own pick with a ruler, 1 Jan 2027).
constexpr double kMostHigh = 1800, kUsualHigh = 1080;

const char* wordOf(ScreenDots d) {
  switch (d) {
    case ScreenDots::Stripe: return "LCD";
    case ScreenDots::Triangle: return "QD-OLED";
    case ScreenDots::White: return "LG OLED";
    case ScreenDots::Diamond: return "OLED laptop";
    default: return "";
  }
}
ScreenDots dotsOf(const std::string& kind) { return kind == "lcd" ? ScreenDots::Stripe : kind == "qdoled" ? ScreenDots::Triangle : kind == "lgoled" ? ScreenDots::White : ScreenDots::Unknown; }
}  // namespace

void Screens::define(Prefs& p) { p.define(kOwn, Json::object()); }

Json Screens::own(const std::string& id) const {
  const Json all = fPrefs.get(kOwn);
  const Json* o = id.empty() ? nullptr : all.find(id);
  return o && o->type == Json::Obj ? *o : Json::object();
}
void Screens::keep(const char* what, Json v) {
  if (fInfo.id.empty()) return;
  Json all = fPrefs.get(kOwn);
  if (all.type != Json::Obj) all = Json::object();
  Json o = own(fInfo.id);
  o.set(what, std::move(v));
  all.set(fInfo.id, std::move(o));
  fPrefs.set(kOwn, std::move(all));
}

double Screens::step(double z) const {
  if (fInfo.id.empty() || fInfo.scale <= 0) return z;
  const double k = fInfo.scale * 8;
  const double top = std::floor(ui::Window::kZoomMax * k);
  return std::clamp(std::round(z * k), std::min(top, std::ceil(smallest() * k)), top) / k;
}

double Screens::smallest() const {
  const double z = fInfo.scale > 0 ? fInfo.high / (kMostHigh * fInfo.scale) : 0;
  return std::clamp(z, (double)ui::Window::kZoomMin, (double)ui::Window::kZoomMax);
}

// The same real size as on the screen whose size was picked last; without one a size that can be read at arm's length.
double Screens::natural() const {
  if (fInfo.id.empty() || fInfo.pxPerMm <= 0 || fInfo.scale <= 0) return 1;
  double mm = kPoint;
  const Json all = fPrefs.get(kOwn);
  const Json* last = all.find("last");
  if (last && last->str() != fInfo.id)
    if (const Json o = own(last->str()); o.find("mm") && o.find("mm")->num() > 0) mm = o.find("mm")->num() / (o.find("lap") && o.find("lap")->boolean() ? kLaptop : 1);
  return step(mm * (fInfo.laptop ? kLaptop : 1) * fInfo.pxPerMm / fInfo.scale);
}

// The usual size here: the size picked on another screen, made the same real size; without one, a size that fits this screen.
double Screens::normal() const {
  const Json all = fPrefs.get(kOwn);
  const Json* last = all.find("last");
  if (last && last->str() != fInfo.id) return natural();
  double z = natural();
  if (z <= step(1) * 1.2) z = step(1);
  return fInfo.high > 0 && fInfo.scale > 0 ? std::max(z, step(fInfo.high / (kUsualHigh * fInfo.scale))) : z;
}

void Screens::begin() {
  fPrefs.observe([this](const std::string& id) { changed(id); });
  // every way of putting the size back (Default, the arrow beside it, reset all) gives this screen's usual size, not 100 %
  fPrefs.resetsTo("look.zoom", [this] { return fInfo.id.empty() ? Json(1.0) : Json(normal()); });
  look();
}

void Screens::changed(const std::string& id) {
  if (fSwitching || fInfo.id.empty()) return;
  if (id == "look.zoom") {
    if (fPrefs.number("look.zoom") < smallest()) {  // too small to use on this screen: the smallest that is not
      fPrefs.set("look.zoom", Json(step(smallest())));
      return;
    }
    const double z = step(fPrefs.number("look.zoom"));
    keep("zoom", Json(z));
    if (fInfo.pxPerMm > 0) {
      keep("mm", Json(z * fInfo.scale / fInfo.pxPerMm));
      keep("lap", Json(fInfo.laptop));
      Json all = fPrefs.get(kOwn);
      all.set("last", Json(fInfo.id));
      fPrefs.set(kOwn, std::move(all));
    }
  } else if (id == "screen.kind") {
    keep("kind", Json(fPrefs.text("screen.kind")));
    apply();
  } else if (id == "screen.fringe") {
    apply();
  }
}

void Screens::look() {
  ScreenInfo s = fHost.screenInfo();
  if (s.id.empty()) return;
  s.pxPerMm = density(s);
  if (s.id == fInfo.id && s.scale == fInfo.scale && s.high == fInfo.high && s.resampled == fInfo.resampled && s.pxPerMm == fInfo.pxPerMm) return;
  const bool first = fInfo.id.empty();
  fInfo = std::move(s);
  fFound = screenKind(fInfo);
  const Json o = own(fInfo.id), all = fPrefs.get(kOwn);
  if (const Json* z = o.find("zoom"); z && z->num() < smallest()) {
    fPrefs.set("look.zoom", Json(normal()));  // a tiny size from before (Default gave 100 % here): the usual one instead
  } else if (z) {
    fSwitching = true;
    fPrefs.set("look.zoom", Json(z->num()));
    fSwitching = false;
  } else if (first && all.o.empty() && !fPrefs.isDefault("look.zoom")) {
    changed("look.zoom");  // a size from before every screen had its own: it was picked here
  } else {
    fSwitching = true;
    fPrefs.set("look.zoom", Json(normal()));
    fSwitching = false;
  }
  if (!o.find("seen")) keep("seen", Json(true));
  fSwitching = true;
  fPrefs.set("screen.kind", o.find("kind") ? *o.find("kind") : Json("auto"));
  fSwitching = false;
  apply();
}

void Screens::apply() {
  const std::string kind = fPrefs.text("screen.kind");
  ui::ScreenProfile p;
  p.name = fFound.name;
  p.pxPerMm = (float)fInfo.pxPerMm;
  p.resampled = fInfo.resampled;
  p.dots = kind != "auto" ? dotsOf(kind) : fFound.sure == Sure::Yes ? fFound.dots : ScreenDots::Unknown;
  p.verified = p.dots != ScreenDots::Unknown && !p.resampled;
  const float cut = ui::fringeCutOf(fPrefs.text("screen.fringe"));  // the user's own switch; finding a QD-OLED turns nothing on
  if (!(p == ui::screenProfile) || cut != ui::fringeCut) {
    ui::screenProfile = p;
    ui::fringeCut = cut;
    fWin.invalidateAll();
  }
  const std::string now = kind + (p.resampled ? "/rescaled" : p.verified ? "/verified" : "/unknown");
  const Json o = own(fInfo.id);
  fTell = !o.find("told") || o.find("told")->str() != now;
}

void Screens::told() {
  const ui::ScreenProfile& p = ui::screenProfile;
  keep("told", Json(fPrefs.text("screen.kind") + (p.resampled ? "/rescaled" : p.verified ? "/verified" : "/unknown")));
}

void Screens::tell() {
  fTell = false;
  const ui::ScreenProfile& p = ui::screenProfile;
  const std::string name = p.name.empty() ? "This screen" : p.name;
  if (p.resampled) fNotes.post(name + ": the computer rescales the picture, so pixels cannot be exact. " + (fInfo.sharp.empty() ? "Its own resolution" : fInfo.sharp) + " is sharpest.", 0, Notices::Loud);
  else if (p.verified) fNotes.post(name + " verified: " + wordOf(p.dots) + ". Lines sit on whole pixels.", 1, Notices::Loud);
  else if (fPrefs.text("screen.kind") == "auto") {
    auto pick = [this](const char* k) { return [this, k] { fPrefs.set("screen.kind", Json(k)); }; };
    fWin.notify("screen.kind", "Which kind of screen is this?", 0, {{"LCD", pick("lcd")}, {"QD-OLED", pick("qdoled")}, {"LG OLED", pick("lgoled")}});
  }
  told();
}

std::string Screens::line() const {
  if (fInfo.id.empty()) return "Not known";
  const ui::ScreenProfile& p = ui::screenProfile;
  std::string s = p.name.empty() ? "Screen" : p.name;
  s += p.dots == ScreenDots::Unknown ? (fFound.sure == Sure::Likely ? ", looks like QD-OLED" : ", kind not known") : std::string(", ") + wordOf(p.dots);
  char b[60];
  if (p.pxPerMm > 0) { std::snprintf(b, sizeof b, ", %.0f pixels an inch", p.pxPerMm * 25.4f); s += b; }
  return s + (p.resampled ? ", rescaled by the computer" + (fInfo.sharp.empty() ? "" : ", sharpest at " + fInfo.sharp) : p.verified ? ", verified" : "");
}

}  // namespace fn::frame
