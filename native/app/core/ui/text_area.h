// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a text field of several lines: wraps, scrolls, caret, selection (Shift + arrows, drag, double-click a word,
// triple-click a line), clipboard, its own undo, input-method composing text. Enter starts a new line, Cmd/Ctrl + Enter sends.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/ui/widgets.h"

namespace fn::ui {

class TextArea : public View {
 public:
  TextArea(std::string text, std::string placeholder, float w, float h, size_t most = 4000);  // most: UTF-16 units
  const std::string& value() const { return fText; }
  void setValue(const std::string& t);
  void setPlaceholder(const std::string& t) { if (t != fPlaceholder) { fPlaceholder = t; invalidate(); } }
  std::function<void(const std::string&)> onChange;
  std::function<void()> onSend;
  float fontSize = 0;  // 0: the usual size
  std::string selected() const;
  size_t caret() const { return fCaret; }
  float scrolled() const { return fScroll; }

  void paint(SkCanvas* c, const Ctx& x) override;
  bool pointer(const PointerEvent& e, SkPoint p) override;
  bool scroll(const ScrollEvent& e, SkPoint p) override;
  bool key(const KeyEvent& e) override;
  bool text(const TextEvent& e) override;
  bool canFocus() const override { return true; }
  bool typing() const override { return true; }
  void focusChanged() override;
  void wake(double now) override;
  void themeChanged() override { fLines.clear(); }
  std::string describe() const override { return fPlaceholder; }
  void speak(Spoken& s) const override { s.role = Role::Field; s.value = fText; }

 private:
  struct Line {  // what stands between two Enters; it may wrap
    size_t from, to;
    float top, h;
    std::unique_ptr<skia::textlayout::Paragraph> p;
  };
  struct Step { std::string text; size_t caret; };
  std::string shown() const;
  void build(const Ctx& x);
  SkRect caretBox(size_t i) const;    // in the text's own points, i in shown()
  size_t indexAt(SkPoint p) const;
  void replaceSel(std::string s, bool typed = false);
  void changed();
  void blinkRestart();
  void toCaret();
  void clampScroll();
  float inner() const { return bounds().height() - 2 * kPad; }
  static constexpr float kPad = 8;
  std::string fText, fPlaceholder, fComp;
  size_t fMost, fCaret = 0, fAnchor = 0;
  std::vector<Line> fLines;
  std::vector<Step> fUndo, fRedo;
  bool fTypedLast = false;            // the last edit was a typed letter: the next one joins its undo step
  float fTall = 0, fScroll = 0, fGoalX = -1;
  bool fCaretOn = true, fDrag = false, fFollow = false;
};

}  // namespace fn::ui
