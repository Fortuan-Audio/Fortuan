// Fortuan's terminal: its window (see terminal.h). A grid of whole rows in JetBrains Mono: scrolling moves by rows, so a
// line is never cut; new lines slide in. It draws only when something changed (docs/perf/cpu-rules.md): no blinking cursor,
// no timer, animate() only while lines slide.
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "core/ui/win_tab.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "terminal/internal.h"

namespace fn::term {

State& state() {
  static State s;
  return s;
}
void trimLines() {
  auto& L = state().lines;
  if (L.size() > 2000) L.erase(L.begin(), L.begin() + (long)(L.size() - 2000));
}

namespace {

constexpr float kW = 720, kRow = 20, kPad = 12, kSize = 13;
constexpr int kRows = 24;
constexpr double kSlide = 0.14;

// its own calm dark look, the same in every theme (a terminal is a screen)
constexpr SkColor kGround = 0xff0f1420;  // colour: the terminal is a screen, the same in every theme
SkColor inkOf(Ink i) {
  switch (i) {
    case Ink::Mut: return 0xff77839b;  // colour: the terminal is a screen, the same in every theme
    case Ink::Acc: return 0xff7fd1ff;  // colour: the terminal is a screen, the same in every theme
    case Ink::Ok: return 0xff8ee6a0;  // colour: the terminal is a screen, the same in every theme
    case Ink::Warn: return 0xffffd37a;  // colour: the terminal is a screen, the same in every theme
    case Ink::Bad: return 0xffff8b8b;  // colour: the terminal is a screen, the same in every theme
    case Ink::Path: return 0xffc9a2ff;  // colour: the terminal is a screen, the same in every theme
    default: return 0xffdbe2f0;  // colour: the terminal is a screen, the same in every theme
  }
}

size_t nextChar(const std::string& s, size_t i) {
  if (i >= s.size()) return s.size();
  for (++i; i < s.size() && (s[i] & 0xC0) == 0x80;) ++i;
  return i;
}
size_t prevChar(const std::string& s, size_t i) {
  if (i == 0) return 0;
  for (--i; i > 0 && (s[i] & 0xC0) == 0x80;) --i;
  return i;
}
// columns of one character: emoji and East Asian signs take two
int colsOf(const std::string& ch) {
  if (ch.empty()) return 0;
  const unsigned char a = (unsigned char)ch[0];
  unsigned cp = a;
  if (a >= 0xF0) cp = a & 7;
  else if (a >= 0xE0) cp = a & 15;
  else if (a >= 0xC0) cp = a & 31;
  for (size_t i = 1; i < ch.size(); ++i) cp = (cp << 6) | (ch[i] & 63);
  if (cp == 0xFE0F || cp == 0x200D) return 0;
  return cp == 0x26D4 || (cp >= 0x2E80 && cp < 0xA000) || cp >= 0x1F300 ? 2 : 1;
}

class TerminalView;
TerminalView* gView = nullptr;

class TerminalView : public ui::Box {
 public:
  TerminalView() : ui::Box(ui::Box::Panel2, 8, true) {
    width(kW).height(ui::WinTab::kBar + kRows * kRow + kPad * 2);
    outset = 14;
    stays = false;
    ui::addWinTab(this, nullptr, "Terminal", [this] { fClose = true; wake(); });
    if (state().lines.empty()) {
      state().lines.push_back({{"Fortuan terminal", Ink::Acc, true}});
      state().lines.push_back({{"Type ", Ink::Mut}, {"help", Ink::Acc, false, "help"}, {", or paste a fix.", Ink::Mut}});
      state().lines.push_back({});
    }
    gView = this;
  }
  ~TerminalView() override { if (gView == this) gView = nullptr; }

  bool canFocus() const override { return true; }
  bool typing() const override { return true; }  // letters are text here, never the app's shortcuts
  std::string describe() const override { return "terminal"; }
  void askClose() { fClose = true; wake(); }
  bool tick(double now) override {
    if (fClose) { if (window()) window()->closeLayer(this); return false; }
    if (fSlideFrom < 0) return false;
    invalidate();
    if (now - fSlideFrom >= kSlide) { fSlideFrom = -1; return false; }
    return true;
  }

  bool text(const TextEvent& e) override {
    if (e.composing) return true;
    std::string s = e.utf8;
    s.erase(std::remove_if(s.begin(), s.end(), [](char c) { return (unsigned char)c < 32 || c == 127; }), s.end());
    if (s.empty()) return true;
    fTyped.insert(fCaret, s);
    fCaret += s.size();
    changed();
    return true;
  }
  bool key(const KeyEvent& e) override {
    if (!e.down) return false;
    if (e.mods & kPrimary) {
      if (e.key == Key::V && window()) { put(window()->host().clipboardText()); return true; }
      if (e.key == Key::C && window()) {  // the typed line; with none, everything that was said
        std::string all = fTyped;
        if (all.empty())
          for (const term::Line& l : transcript()) {
            for (const Span& s : l) all += s.text;
            all += "\n";
          }
        window()->host().setClipboardText(all);
        return true;
      }
      return false;  // the app's own shortcuts (save, quit ...) stay
    }
    switch (e.key) {
      case Key::Escape: askClose(); return true;
      case Key::Enter: {
        const std::string line = fTyped;
        fTyped.clear();
        fCaret = 0;
        said([&] { submit(line); });
        fAt = history().size();
        return true;
      }
      case Key::Backspace: if (fCaret) { const size_t p = prevChar(fTyped, fCaret); fTyped.erase(p, fCaret - p); fCaret = p; changed(); } return true;
      case Key::Delete: if (fCaret < fTyped.size()) { fTyped.erase(fCaret, nextChar(fTyped, fCaret) - fCaret); changed(); } return true;
      case Key::Left: fCaret = prevChar(fTyped, fCaret); changed(); return true;
      case Key::Right: if (fCaret == fTyped.size()) complete(); else { fCaret = nextChar(fTyped, fCaret); changed(); } return true;
      case Key::Tab: complete(); return true;
      case Key::Home: fCaret = 0; changed(); return true;
      case Key::End: fCaret = fTyped.size(); changed(); return true;
      case Key::Up: case Key::Down: {
        const auto& h = history();
        fAt = e.key == Key::Up ? (fAt ? fAt - 1 : 0) : std::min(fAt + 1, h.size());
        fTyped = fAt < h.size() ? h[fAt] : "";
        fCaret = fTyped.size();
        changed();
        return true;
      }
      case Key::PageUp: fUp += fShown - 1; invalidate(); return true;
      case Key::PageDown: fUp -= fShown - 1; invalidate(); return true;
      default: return e.key == Key::Space;  // the space itself comes as text
    }
  }
  bool scroll(const ScrollEvent& e, SkPoint) override {
    fWheel += e.precise ? e.dy : e.dy * kRow * 3;
    const int n = (int)(fWheel / kRow);
    if (n) { fWheel -= n * kRow; fUp += n; invalidate(); }
    return true;
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down || p.y() < ui::WinTab::kBar) return false;  // the top moves the window
    if (window()) window()->focus(this);
    for (const auto& [r, line] : fLinks)
      if (r.contains(p.x(), p.y())) {
        const std::string run = line;
        said([&] { submit(run); });
        break;
      }
    return true;
  }

  void paint(SkCanvas* c, const ui::Ctx& x) override {
    ui::Box::paint(c, x);
    const SkRect b = bounds();
    const SkRect screen = SkRect::MakeLTRB(1, ui::WinTab::kBar, b.width() - 1, b.height() - 1);
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(kGround);
    c->drawRRect(SkRRect::MakeRectXY(screen, 7, 7), p);
    TextStyle st;
    st.size = kSize;
    st.typewriter = true;
    st.maxLines = 1;
    if (fCol <= 0) fCol = x.text.layout("0000000000", st, 1000)->getMaxIntrinsicWidth() / 10;
    const int cols = std::max(20, (int)((screen.width() - kPad * 2) / fCol));
    fShown = std::max(3, (int)((screen.height() - kPad * 2) / kRow));

    // everything as rows of at most `cols` columns; a long line goes on in the next whole row
    std::vector<term::Line> rows;
    int caretRow = -1, caretCol = 0;
    const auto wrap = [&](const term::Line& l, int caretAt) {  // caretAt: that many characters into the line stands the caret
      term::Line row;
      int n = 0, seen = 0;
      for (const Span& s : l) {
        Span part{"", s.ink, s.bold, s.click};
        for (size_t i = 0; i < s.text.size();) {
          const size_t j = nextChar(s.text, i);
          const std::string ch = s.text.substr(i, j - i);
          const int w = colsOf(ch);
          if (n + w > cols) {
            if (!part.text.empty()) row.push_back(part);
            rows.push_back(std::move(row));
            row = {{"    "}};
            n = 4;
            part.text.clear();
          }
          if (seen == caretAt) { caretRow = (int)rows.size(); caretCol = n; }
          part.text += ch;
          n += w;
          ++seen;
          i = j;
        }
        if (!part.text.empty()) row.push_back(part);
      }
      if (seen == caretAt) { caretRow = (int)rows.size(); caretCol = n; }
      rows.push_back(std::move(row));
    };
    for (const term::Line& l : transcript()) wrap(l, -1);
    term::Line in = prompt();
    int before = 0;
    for (const Span& s : in)
      for (size_t i = 0; i < s.text.size(); i = nextChar(s.text, i)) ++before;
    for (size_t i = 0; i < fCaret; i = nextChar(fTyped, i)) ++before;
    in.push_back({fTyped});
    const std::string more = suggest(fTyped);
    if (fCaret == fTyped.size() && !more.empty()) in.push_back({more, Ink::Mut});
    else if (fTyped.empty()) in.push_back({" type help", Ink::Mut});
    wrap(in, before);

    const int max = std::max(0, (int)rows.size() - fShown);
    fUp = std::clamp(fUp, 0, max);
    const int first = max - fUp;
    float slide = 0;
    if (fSlideFrom >= 0 && max > 0) {
      const float t = (float)std::clamp((x.now - fSlideFrom) / kSlide, 0.0, 1.0);
      slide = (1 - t) * (1 - t) * fSlideRows * kRow;
    }
    fLinks.clear();
    c->save();
    c->clipRect(SkRect::MakeLTRB(screen.left(), screen.top() + kPad, screen.right(), screen.top() + kPad + fShown * kRow));
    for (int i = std::max(0, first - (int)std::ceil(slide / kRow)); i < (int)rows.size() && i < first + fShown; ++i) {
      const float y = screen.top() + kPad + (i - first) * kRow + slide;
      int col = 0;
      for (const Span& s : rows[(size_t)i]) {
        int w = 0;
        for (size_t k = 0; k < s.text.size();) { const size_t j = nextChar(s.text, k); w += colsOf(s.text.substr(k, j - k)); k = j; }
        const float left = screen.left() + kPad + col * fCol;
        st.color = inkOf(s.ink);
        st.weight = s.bold ? 700 : 400;
        x.text.layout(s.text, st, w * fCol + 40)->paint(c, left, y + 2);
        if (!s.click.empty()) {
          const SkRect r = SkRect::MakeXYWH(left, y, w * fCol, kRow);
          fLinks.push_back({r, s.click});
          p.setColor(SkColorSetA(st.color, 0x99));
          c->drawRect(SkRect::MakeXYWH(left, y + kRow - 3, w * fCol, 1), p);
        }
        col += w;
      }
      if (i == caretRow) {
        p.setColor(inkOf(Ink::Text));
        c->drawRect(SkRect::MakeXYWH(screen.left() + kPad + caretCol * fCol, y + 3, 2, kRow - 6), p);
      }
    }
    c->restore();
    if (max > 0) {  // where in the whole the shown rows are
      const float h = fShown * kRow, th = std::max(20.f, h * fShown / (float)rows.size());
      p.setColor(0x66dbe2f0);  // colour: the terminal is a screen, the same in every theme
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(screen.right() - 7, screen.top() + kPad + (h - th) * first / max, 3, th), 1.5f, 1.5f), p);
    }
  }

 private:
  void wake() { animate(); }
  void changed() { fUp = 0; invalidate(); }
  void complete() {
    if (fCaret != fTyped.size()) return;
    fTyped += suggest(fTyped);
    fCaret = fTyped.size();
    changed();
  }
  // something that says new lines: they slide in. A command may have closed this window or freed it, so look after.
  template <class F>
  void said(F f) {
    const size_t n = transcript().size();
    TerminalView* me = this;
    f();
    if (gView != me || !ui::View::alive(me)) return;
    fSlideRows = (float)std::min<size_t>(transcript().size() > n ? transcript().size() - n : 0, 6);
    fUp = 0;
    if (fSlideRows > 0) { fSlideFrom = now(); animate(); }
    invalidate();
  }
  void put(const std::string& s) {
    std::string one = s;
    while (!one.empty() && (one.back() == '\n' || one.back() == '\r')) one.pop_back();
    if (one.find_first_of("\r\n") != std::string::npos) said([&] { paste(s); });
    else text({one, false});
  }

  std::string fTyped;
  size_t fCaret = 0, fAt = history().size();
  int fUp = 0, fShown = kRows;
  float fCol = 0, fWheel = 0, fSlideRows = 0;
  double fSlideFrom = -1;
  bool fClose = false;
  std::vector<std::pair<SkRect, std::string>> fLinks;
};

void open() {
  if (!state().app) return;
  ui::Window& w = state().app->ui();
  if (gView && ui::View::alive(gView)) { w.focus(gView); return; }
  auto v = std::make_unique<TerminalView>();
  TerminalView* p = v.get();
  w.openLayer(std::move(v), {48, 96}, false, false);
  w.focus(p);
}

}  // namespace

void closeWindow() {
  if (gView) gView->askClose();
}

void install(AppCore& app) {
  state().app = &app;
  state().lines.clear();
  state().pending.clear();
  state().history.clear();
  state().at.clear();
  frame::CommandDef c;
  c.id = "app.terminal";
  c.title = "Terminal";
  c.group = "Help";
  c.keywords = "console shell command line prompt paste fix advanced";
  c.run = [] { open(); };
  app.frame().cmds.add(std::move(c));
}

}  // namespace fn::term
