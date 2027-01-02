// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What the design picker (the Desktop SDK) reads from the app itself:
//   --tokens FILE   the colours, corners and type sizes of the theme the app starts in, as JSON
//   --states DIR    every control of the toolkit in every state (normal, pointer on it, held, on, switched off, a long name),
//                   each drawn by the app and cut out as its own PNG: DIR/<control>-<state>.png
#pragma once
#include <cstdio>
#include <functional>
#include <memory>
#include <string>

#include "core/ui/face_button.h"
#include "core/ui/theme.h"
#include "core/ui/view.h"
#include "core/ui/widgets.h"

namespace fn::sdkshots {

inline bool writeTokens(const std::string& path) {
  const ui::Theme t = ui::Theme::load(ui::Theme::kDefault);
  std::FILE* f = std::fopen(path.c_str(), "w");
  if (!f) return false;
  std::fprintf(f, "{\n \"theme\": \"%s\"", t.id.c_str());
  auto col = [&](const char* n, SkColor c) { std::fprintf(f, ",\n \"%s\": \"#%06x\"", n, (unsigned)(c & 0xffffff)); };
  auto num = [&](const char* n, float v) { std::fprintf(f, ",\n \"%s\": %g", n, v); };
  col("bg", t.bg), col("chrome", t.chrome), col("panel", t.panel), col("panel2", t.panel2), col("strip", t.strip);
  col("display", t.display), col("line", t.line), col("well", t.well), col("ink", t.ink), col("lab", t.lab), col("mut", t.mut);
  col("dis", t.dis), col("accent", t.accent), col("onAccent", t.onAccent), col("accentFill", t.accentFill), col("sel", t.sel);
  col("rec", t.rec), col("over", t.over), col("warn", t.warn), col("ok", t.ok), col("tip", t.tip), col("tipInk", t.tipInk);
  num("radius", t.radius), num("radiusL", t.radiusL), num("radiusW", t.radiusW);
  num("fs1", t.fs1), num("fs2", t.fs2), num("fs3", t.fs3), num("fs4", t.fs4);
  std::fprintf(f, "\n}\n");
  return std::fclose(f) == 0;
}

struct Control {
  const char* id;
  std::function<std::unique_ptr<ui::View>(const std::string&)> make;  // with this name
  std::function<void(ui::View*)> on;                                 // switch it on; empty = it has no "on"
  bool named = true;
};

inline std::vector<Control> controls() {
  using ui::FaceButton;
  auto face = [](FaceButton::Face f) {
    return [f](const std::string& s) -> std::unique_ptr<ui::View> { return std::make_unique<FaceButton>(f, "", s, [] {}); };
  };
  auto lit = [](ui::View* v) { static_cast<ui::Button*>(v)->setOn(true); };
  return {
      {"button", [](const std::string& s) -> std::unique_ptr<ui::View> { return std::make_unique<ui::Button>(s); }, lit},
      {"tab", face(FaceButton::Tab), lit},
      {"choice", face(FaceButton::Choice), lit},
      {"tick", face(FaceButton::Tick), lit},
      {"switch", face(FaceButton::Switch), lit},
      {"menu", face(FaceButton::Drop), {}},
      {"main", face(FaceButton::Main), {}},
      {"dial", [](const std::string& s) -> std::unique_ptr<ui::View> { return std::make_unique<ui::Dial>(s, 34.f); }, {}},
  };
}

}  // namespace fn::sdkshots
