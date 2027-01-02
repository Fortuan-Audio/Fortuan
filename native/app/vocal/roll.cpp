// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Vocal window's melody grid (parts.h). Notes stand with their words, the line through them is the pitch
// that was sung, the chords stand at the top. A note is moved and stretched by hand; the two dots of a picked one set how
// it slides in and how much vibrato it has.
#include <algorithm>
#include <cmath>

#include "arrange/polyline.h"
#include "core/ui/theme.h"
#include "core/ui/view.h"
#include "include/core/SkRRect.h"
#include "vocal/parts.h"

namespace fn::vocal {

namespace {
constexpr float kLeft = 30, kTop = 17, kHandle = 6, kEdge = 7, kDrop = 20, kStep = 7, kWordTall = 15;
constexpr double kEase = .12;  // beats: from the end of a drawn stroke back to what was sung
float barTall(float row) { return std::clamp(row - 1, 5.f, 16.f); }  // how thick a note is in a row
SkColor sungInk() { return 0xffffc98a; }  // colour: the sung pitch, orange over the blue notes
SkColor drawnInk() { return 0xffffef5c; }  // colour: a pitch changed by hand, bright yellow and thicker
SkColor dotInk() { return 0xffffb35c; }   // colour: the two dots of a picked note
SkColor ghostInk() { return 0x70ffb35c; }  // colour: an idea under the pointer, seen through
const char* const kPitch[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

// the name of a chord from its twelve bits
std::string chordName(uint16_t m) {
  struct Kind { const char* tail; uint16_t bits; };
  // bits from the root: major, minor, seventh chords, suspended, diminished
  static const Kind kKinds[] = {{"", 0x091}, {"m", 0x089}, {"7", 0x491}, {"m7", 0x489}, {"maj7", 0x891}, {"sus4", 0x0A1}, {"sus2", 0x085}, {"dim", 0x049}};
  for (const Kind& k : kKinds)
    for (int r = 0; r < 12; ++r) {
      const uint16_t at = (uint16_t)(((k.bits << r) | (k.bits >> (12 - r))) & 0xFFF);
      if (at == m) return std::string(kPitch[r]) + k.tail;
    }
  return {};
}

}  // namespace

bool WordField::key(const KeyEvent& e) {
  if (e.down && e.key == Key::Escape) {
    if (done) done(false);
    return true;
  }
  return TextField::key(e);
}
void WordField::focusChanged() {
  TextField::focusChanged();
  if (focused()) had = true;
  else if (had && done) done(true);
}
std::string wordOf(const Model& m, int i) {
  if (i < 0 || i >= (int)m.notes.size()) return {};
  const vox::Sung& n = m.notes[(size_t)i];
  std::string word;
  for (const vox::Sung& q : m.notes)
    if (q.sung && n.sung && q.line == n.line && q.wi == n.wi) word += q.text;
  return word;
}

SkRect Roll::grid() const { return SkRect::MakeLTRB(kLeft, kTop, bounds().width() - 2, bounds().height()); }
float Roll::row() const { return grid().height() / (float)(fHi - fLo + 1); }
double Roll::span() const { return std::max(1.0, std::min(M.len, M.bar * 8)); }  // eight bars in sight, the rest is scrolled to
float Roll::xOf(double b) const { return grid().left() + (float)((b - fView) / span()) * grid().width(); }
float Roll::yOf(double p) const { return grid().bottom() - ((float)(p - fLo) + .5f) * row(); }
double Roll::beatAt(float x) const { return fView + (x - grid().left()) / std::max(1.f, grid().width()) * span(); }
void Roll::viewTo(double beat) {
  const double to = std::clamp(beat, 0.0, std::max(0.0, M.len - span()));
  if (std::fabs(to - fView) > 1e-6) fView = to, endWord(true), invalidate();
}
SkRect Roll::thumb() const {
  if (M.len <= span() + 1e-6) return SkRect::MakeEmpty();
  const SkRect g = grid();
  return SkRect::MakeXYWH(g.left() + (float)(fView / M.len) * g.width(), g.bottom() - 6, (float)(span() / M.len) * g.width(), 4);
}
bool Roll::scroll(const ScrollEvent& e, SkPoint) {
  if (M.len <= span() + 1e-6) return false;
  const float d = std::fabs(e.dx) > std::fabs(e.dy) ? e.dx : e.dy;
  viewTo(fView - d / std::max(1.f, grid().width()) * span());
  return true;
}
int Roll::pitchAt(float y) const { return std::clamp(fLo + (int)std::floor((grid().bottom() - y) / std::max(1.f, row())), fLo, fHi); }
SkPoint Roll::pointAt(double beat, double pitch) const { return {xOf(beat), yOf(pitch)}; }

// the rows in sight: those the notes need, an octave at least, with room for a word above the highest and the dots under the
// lowest; the singer's whole range (where they talk, for a rap) while there are no notes
void Roll::range() {
  int lo = 127, hi = 0;
  for (const auto* list : {&M.notes, &M.ghost})
    for (const vox::Sung& n : *list) lo = std::min(lo, (int)std::floor(n.m)), hi = std::max(hi, (int)std::ceil(n.m));
  if (lo > hi) {
    lo = M.rap ? (int)M.who->talk - 7 : (int)M.who->lo - 1, hi = M.rap ? (int)M.who->talk + 10 : (int)M.who->hi + 1;
    fLo = std::max(0, lo), fHi = std::min(127, hi);
    return;
  }
  fLo = std::max(0, lo - 1), fHi = std::min(127, hi + 1);
  for (bool up = true; fHi - fLo < 12; up = !up) {
    if (up && fHi < 127) ++fHi;
    else if (!up && fLo > 0) --fLo;
  }
  if (grid().height() < 40) return;
  for (int i = 0; i < 12; ++i) {
    const float h = row(), over = (fHi - hi) * h + (h - barTall(h)) / 2, under = (lo - fLo) * h + (h - barTall(h)) / 2;
    if (over < kWordTall + 2 && fHi < 127) ++fHi;
    else if (under < kDrop + kHandle && fLo > 0) --fLo;
    else break;
  }
}

void Roll::changed() {
  if (fG == G::None) range();  // the rows hold still while a note is dragged
  fView = std::clamp(fView, 0.0, std::max(0.0, M.len - span()));
  if (fField && (fFieldNote >= (int)M.notes.size())) endWord(false);
  invalidate();
}

SkRect Roll::noteRect(int i) const {
  if (i < 0 || i >= (int)M.notes.size()) return SkRect::MakeEmpty();
  const vox::Sung& n = M.notes[(size_t)i];
  const float y = yOf(n.m), h = barTall(row());
  return SkRect::MakeLTRB(xOf(n.b), y - h / 2, std::max(xOf(n.b) + 5, xOf(n.b + n.l) - 1), y + h / 2);
}
SkPoint Roll::handleAt(int i, bool vibrato) const {
  const SkRect r = noteRect(i);
  if (r.isEmpty() || M.rap) return {-1, -1};
  const vox::Sung& n = M.notes[(size_t)i];
  if (vibrato && n.l < 1) return {-1, -1};  // a short note has no room for it
  const double v = std::clamp(vibrato ? n.vib : n.scoop, 0.0, 3.0);
  return {vibrato ? r.right() - 5 : r.left() + 5, r.bottom() + kDrop - (float)v * kStep};
}
int Roll::hit(SkPoint p) const {
  for (int i = (int)M.notes.size() - 1; i >= 0; --i)
    if (noteRect(i).makeOutset(0, 2).contains(p.x(), p.y())) return i;
  return -1;
}
// the nearest pitch of the key
int Roll::scalePitch(double beat, int pitch) const {
  const uint16_t s = M.fits.scaleAt(beat);
  for (int d = 0; d < 7; ++d)
    for (int q : {pitch + d, pitch - d})
      if (vox::Fits::in(s, q)) return q;
  return pitch;
}

// the pitch that was sung, frame by frame. A line that is not sung yet, and the Robot effect: how it is meant, a slide into the note and a
// swing on a long one; for a singer faintly, because they will do it their own way. A note changed by hand (what As sung brings back) has a
// brighter, thicker line. joins: what words keep off; line: the pieces of the sung line from left to right, for the same
void Roll::paintPitch(SkCanvas* c, std::vector<SkRect>& joins, std::vector<SkRect>& pieces) {
  const SkRect g = grid();
  const float h = row();
  if (!M.pitch.empty()) {
    std::vector<std::pair<bool, std::vector<SkPoint>>> runs;  // by hand or not, and its points
    size_t note = 0;
    bool on = false;  // the point before belongs to this line
    for (const Model::At& q : M.pitch) {
      const float px = xOf(q.b);
      if (!q.cents || px < g.left() - 20 || px > g.right() + 20) { on = false; continue; }
      while (note + 1 < M.notes.size() && M.notes[note + 1].b <= q.b) ++note;
      const bool hand = note < M.byHand.size() && M.byHand[note];
      const SkPoint p{px, yOf(q.cents / 100.)};
      if (!on) runs.push_back({hand, {p}});
      else {
        const SkPoint before = runs.back().second.back();
        pieces.push_back(SkRect::MakeLTRB(before.x(), std::min(before.y(), p.y()) - 1.5f, p.x(), std::max(before.y(), p.y()) + 1.5f));
        if (runs.back().first != hand) runs.push_back({hand, {before}});
        runs.back().second.push_back(p);
      }
      on = true;
    }
    for (bool hand : {false, true}) {  // what the hand drew lies on top
      ui::LineMesh mesh(c, hand ? 3 : 1.6f);
      for (const auto& [by, p] : runs)
        if (by == hand) mesh.pen(p.data(), p.size(), hand ? drawnInk() : sungInk());
    }
  }
  if (M.rap || M.notes.empty()) return;
  size_t at = 0;
  auto sung = [&](const vox::Sung& n) {
    while (at < M.pitch.size() && M.pitch[at].b < n.b) ++at;
    return at < M.pitch.size() && M.pitch[at].b < n.b + n.l;
  };
  std::vector<std::vector<SkPoint>> meant;  // one for each run of joined notes
  double end = -1;
  float py = 0;
  for (const vox::Sung& n : M.notes) {
    if (sung(n)) { end = -1; continue; }
    const bool joined = end >= 0 && n.b - end < .05;
    const float y = yOf(n.m), x0 = xOf(n.b), x1 = xOf(n.b + n.l) - 1;
    const float slide = std::min((x1 - x0) * .4f, (float)(n.scoop * .16 / span() * g.width()));
    const float from = joined ? py : y + (float)n.scoop * h * 1.2f;
    if (!joined) meant.emplace_back();
    std::vector<SkPoint>& m = meant.back();
    m.push_back({x0, from});
    joins.push_back(SkRect::MakeLTRB(x0 - 1, std::min(from, y) - 1, x0 + slide * .7f + 1, std::max(from, y) + 1));
    constexpr int kSteps = 12;  // the slide into the note, a curve that is level at both ends
    for (int i = 1; i <= kSteps; ++i) {
      const float t = (float)i / kSteps, u = 1 - t, mid = 3 * u * t * .5f + t * t * t;
      m.push_back({x0 + slide * mid, from + (y - from) * t * t * (3 - 2 * t)});
    }
    if (n.vib > 0 && n.l >= 1) {
      const float start = x0 + (x1 - x0) * .4f, amp = (float)n.vib * h * .18f, wave = (float)(.36 / span()) * g.width();
      m.push_back({start, y});
      for (float u = start + 2; u < x1; u += 2) m.push_back({u, y + amp * std::sin((u - start) / wave * 6.2831853f) * std::min(1.f, (u - start) / 24)});
    }
    m.push_back({x1, y});
    end = n.b + n.l;
    py = y;
  }
  const SkColor ink = M.robot ? sungInk() : ui::withAlpha(sungInk(), .35f);
  ui::LineMesh mesh(c, 1.6f);
  for (const auto& p : meant) {
    if (p.back().x() < g.left() - 20 || p.front().x() > g.right() + 20) continue;
    if (M.robot) mesh.pen(p.data(), p.size(), ink);
    else mesh.line(p.data(), p.size(), [ink](size_t) { return ink; });  // see-through: nothing may lie over itself
  }
}

void Roll::paint(SkCanvas* c, const ui::Ctx& x) {
  useOverlay();
  if (fG == G::None) range();  // the window's size and an idea under the pointer count too
  const SkRect b = bounds(), g = grid();
  c->drawRRect(SkRRect::MakeRectXY(b, x.th.radius, x.th.radius), fill(x.th.display));
  c->save();
  c->clipRect(b);
  const float h = row();
  for (int p = fLo; p <= fHi; ++p)
    if (((p % 12) + 12) % 12 == (M.fits.root >= 0 ? M.fits.root : 0)) say(c, x, std::string(kPitch[p % 12]) + std::to_string(p / 12 - 1), g.left() - 5, yOf(p) + 3.5f, x.th.fs1, x.th.mut, 400, 2);
  c->save();
  c->clipRect(SkRect::MakeLTRB(g.left(), 0, g.right(), b.height()));
  // the key's own rows stand out; with no key, the white keys of a piano
  const uint16_t light = (M.fits.scale & 0xFFF) == 0xFFF ? 0xAB5 : M.fits.scale;
  bool beyond = false;  // some note is out of the singer's range: only then the rows out of it are marked
  for (const vox::Sung& n : M.notes) beyond |= !M.rap && (n.m < M.who->lo || n.m > M.who->hi);
  for (int p = fLo; p <= fHi; ++p) {
    const SkRect r = SkRect::MakeLTRB(g.left(), yOf(p) - h / 2, g.right(), yOf(p) + h / 2);
    if (vox::Fits::in(light, p)) c->drawRect(r, fill(ui::withAlpha(x.th.ink, .07f)));
    if (beyond && (p < M.who->lo || p > M.who->hi)) c->drawRect(r, fill(ui::withAlpha(x.th.rec, .06f)));
  }
  for (int beat = 0; beat <= (int)std::ceil(M.len); ++beat) {
    const bool bar = std::fabs(std::fmod((double)beat, M.bar)) < 1e-6;
    const float px = std::round(xOf(beat));
    c->drawRect(SkRect::MakeXYWH(px, bar ? 0 : g.top(), 1, b.height()), fill(ui::withAlpha(x.th.ink, bar ? .22f : .07f)));
  }
  // the chords, where they change
  uint16_t last = 0;
  std::vector<SkRect> named;
  auto chordAt = [&](double beat) {
    const uint16_t m = M.fits.chordAt(std::max(0.0, beat));
    if (m && m != last) {
      const std::string name = chordName(m);
      if (!name.empty()) {
        const float at = xOf(std::max(0.0, beat)) + 5;
        say(c, x, name, at, 13, x.th.fs3, x.th.ink, 600);
        named.push_back(SkRect::MakeXYWH(at, 0, saidWidth(x, name, x.th.fs3), 16));
      }
      last = m;
    }
  };
  chordAt(0);
  for (const vox::Fits::At& a : M.fits.at)
    if (a.b > 0 && a.b < M.len) chordAt(a.b);

  for (const vox::Sung& n : M.ghost) {
    const float y = yOf(n.m), nh = barTall(h);
    c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(xOf(n.b), y - nh / 2, xOf(n.b + n.l) - 1, y + nh / 2), 2, 2), fill(ghostInk()));
  }
  // where the real singer is not there yet: a word over the line's first note, and notes never sung stand hollow
  auto state = [&](int i) -> uint8_t { return i >= 0 && i < (int)M.sung.size() ? M.sung[(size_t)i] : (uint8_t)kHeard; };
  for (int i = 0; i < (int)M.notes.size(); ++i) {
    const uint8_t k = state(i);
    if (k == kHeard || (state(i - 1) == k && M.notes[(size_t)i].line == M.notes[(size_t)i - 1].line)) continue;
    const char* t = k == kFirst ? "Being sung" : k == kRenewing ? "Renewing" : k == kNoVoice ? "No voice yet" : "Not sung";
    float left = xOf(M.notes[(size_t)i].b) + 5;
    for (const SkRect& r : named)
      if (left < r.right() + 8 && left + saidWidth(x, t, x.th.fs2) > r.left()) left = r.right() + 8;
    say(c, x, t, left, 13, x.th.fs2, k == kRenewing ? x.th.mut : k == kNotSung ? x.th.rec : x.th.ink);
  }
  const int at = noteAt(M, M.beat);
  const SkColor blue = ui::mix(x.th.accent, x.th.display, .75f), bright = ui::mix(SK_ColorWHITE, x.th.accent, .2f);
  for (int i = 0; i < (int)M.notes.size(); ++i) {
    const vox::Sung& n = M.notes[(size_t)i];
    const SkRect r = noteRect(i);
    const bool out = !M.rap && (n.m < M.who->lo || n.m > M.who->hi);
    const SkColor col = out ? ui::mix(x.th.rec, x.th.display, .75f) : i == at ? bright : blue;
    if (state(i) == kFirst || state(i) == kNoVoice) {  // silent: hollow
      c->drawRRect(SkRRect::MakeRectXY(r, 2, 2), fill(ui::withAlpha(col, .2f)));
      c->drawRRect(SkRRect::MakeRectXY(r.makeInset(.5f, .5f), 2, 2), stroke(col, 1));
    } else
      c->drawRRect(SkRRect::MakeRectXY(r, 2, 2), fill(col));
  }
  if (M.sel >= 0 && M.sel < (int)M.notes.size()) {  // the picked one: a bright bar in a light frame, over its neighbours
    const SkRect r = noteRect(M.sel);
    c->drawRRect(SkRRect::MakeRectXY(r.makeOutset(4, 4), 5, 5), fill(ui::withAlpha(x.th.accent, .4f)));
    c->drawRRect(SkRRect::MakeRectXY(r, 2, 2), fill(ui::mix(SK_ColorWHITE, x.th.accent, .3f)));
    c->drawRRect(SkRRect::MakeRectXY(r.makeOutset(1, 1), 3, 3), stroke(x.th.ink, 2));
  }
  std::vector<SkRect> joins, pieces;  // where the pitch goes from note to note, and the sung line: words keep off them
  paintPitch(c, joins, pieces);
  // the words, over all: each above its note, or a little beside, under or higher where that place is taken
  std::vector<SkRect> bars, said;
  for (int i = 0; i < (int)M.notes.size(); ++i)
    if (const SkRect r = noteRect(i); r.right() > g.left() - 60 && r.left() < g.right() + 60) bars.push_back(r);
  if (M.sel >= 0)
    for (bool vib : {false, true})
      if (const SkPoint q = handleAt(M.sel, vib); q.x() >= 0) bars.push_back(SkRect::MakeLTRB(q.x() - kHandle, q.y() - kHandle, q.x() + kHandle, q.y() + kHandle));
  auto shared = [](const std::vector<SkRect>& all, const SkRect& b) {  // how much of b they cover
    float sum = 0;
    for (const SkRect& r : all)
      if (SkRect cut = r; cut.intersect(b)) sum += cut.width() * cut.height();
    return sum;
  };
  auto crossed = [&](const SkRect& b) {  // the same for the sung line, only the pieces at b
    float sum = 0;
    for (auto p = std::partition_point(pieces.begin(), pieces.end(), [&](const SkRect& r) { return r.right() <= b.left(); }); p != pieces.end() && p->left() < b.right(); ++p)
      if (SkRect cut = *p; cut.intersect(b)) sum += cut.width() * cut.height();
    return sum;
  };
  for (int i = 0; i < (int)M.notes.size(); ++i) {
    const vox::Sung& n = M.notes[(size_t)i];
    const SkRect r = noteRect(i);
    if (n.text.empty() || r.right() <= g.left() || r.left() >= g.right()) continue;
    const float w = saidWidth(x, n.text, x.th.fs2) + 6;
    SkRect best = SkRect::MakeEmpty();
    float least = 1e9f, hidden = 0;
    const float tops[] = {r.top() - kWordTall - 1, r.bottom() + 1, r.top() - kWordTall * 2 - 1, r.bottom() + kWordTall + 1};
    for (int up = 0; up < 4; ++up)
      for (float dx : {0.f, 4.f, 8.f, 12.f, -6.f, -12.f}) {
        const float left = std::clamp(r.left() + dx, std::min(g.left(), r.left()), std::max(g.left(), g.right() - w));
        const SkRect b = SkRect::MakeXYWH(left, tops[up], w, kWordTall - 1);
        const float over = shared(bars, b) + shared(joins, b) * 2 + crossed(b) * 3 + shared(said, b) * 6;
        const float off = std::max(0.f, g.top() - b.top()) + std::max(0.f, b.bottom() - g.bottom());
        const float cost = over + off * 100 + (float)up * 24 + std::fabs(dx) * 1.5f;
        if (cost < least) least = cost, best = b, hidden = over;
      }
    said.push_back(best);
    if (i == at) c->drawRRect(SkRRect::MakeRectXY(best, 3, 3), fill(x.th.accent));
    else if (hidden > 0) c->drawRRect(SkRRect::MakeRectXY(best, 3, 3), fill(ui::withAlpha(x.th.display, .8f)));
    say(c, x, n.text, best.left() + 3, best.bottom() - 3, x.th.fs2, i == at ? x.th.onAccent : x.th.ink);
  }
  if (M.sel >= 0 && M.sel < (int)M.notes.size())
    for (bool vib : {false, true}) {
      const SkPoint q = handleAt(M.sel, vib);
      if (q.x() < 0) continue;
      const SkRect r = noteRect(M.sel);
      c->drawLine(q.x(), r.bottom(), q.x(), q.y(), stroke(ui::withAlpha(dotInk(), .5f), 1));
      c->drawCircle(q.x(), q.y(), kHandle, fill(dotInk()));
      // while a dot is in the hand, what it sets stands beside it
      if (fG == (vib ? G::Vib : G::Slide)) {
        const vox::Sung& n = M.notes[(size_t)M.sel];
        const std::string t = std::string(vib ? "Vibrato " : "Slide in ") + std::to_string((int)std::lround((vib ? n.vib : n.scoop) * 100)) + " %";
        say(c, x, t, vib ? q.x() - 10 : q.x() + 10, q.y() + 4, x.th.fs1, x.th.ink, 600, vib ? 2 : 0);
      }
    }
  c->restore();
  if (const SkRect t = thumb(); !t.isEmpty()) c->drawRRect(SkRRect::MakeRectXY(t, 2, 2), fill(ui::withAlpha(x.th.ink, .35f)));
  c->restore();
}

void Roll::paintOverlay(SkCanvas* c, const ui::Ctx& x) {
  if (M.beat < fView || M.beat > fView + span()) return;
  const float px = ui::LinePos::snap(this, xOf(M.beat));
  c->drawRect(ui::LinePos::line(this, px, 1.5f, grid().top(), grid().bottom()), fill(x.th.ink));
}

void Roll::beatMoved(double was) {
  if (M.beat >= 0 && fG == G::None && (M.beat < fView || M.beat >= fView + span())) viewTo(std::floor(M.beat / M.bar) * M.bar);  // the page follows
  if (noteAt(M, was) != noteAt(M, M.beat)) invalidate();
  const double a = xOf(std::max(0.0, was)), b = xOf(std::max(0.0, M.beat));
  if ((was < 0) != (M.beat < 0) || std::lround(a * pixelScale()) != std::lround(b * pixelScale())) {
    overlayMoved();
  }
}

Cursor Roll::cursorAt(SkPoint p, uint32_t) const {
  if (draws) return grid().contains(p.x(), p.y()) ? Cursor::Pen : Cursor::None;
  if (M.sel >= 0)
    for (bool vib : {false, true}) {
      const SkPoint q = handleAt(M.sel, vib);
      if (q.x() >= 0 && std::hypot(p.x() - q.x(), p.y() - q.y()) <= kHandle + 2) return Cursor::SizeV;
    }
  const int i = hit(p);
  if (i < 0) return Cursor::None;
  return p.x() > noteRect(i).right() - kEdge ? Cursor::SizeH : Cursor::Move;
}

bool Roll::pointer(const PointerEvent& e, SkPoint p) {
  if (e.kind == PointerEvent::Down) {
    if (e.button != 0) return true;
    focus();
    endWord(true);
    fDownB = beatAt(p.x());
    fMoved = false;
    fG = G::None;
    if (const SkRect t = thumb(); !t.isEmpty() && p.y() >= t.top() - 3) {  // the bar at the foot: the view is dragged along it
      fG = G::Bar;
      viewTo((p.x() - grid().left()) / grid().width() * M.len - span() / 2);
      return true;
    }
    if (draws) {
      fG = G::Draw;
      fSung = M.pitch;
      fStroke.clear();
      drawTo(p);
      return true;
    }
    if (M.sel >= 0 && M.sel < (int)M.notes.size())
      for (bool vib : {false, true}) {
        const SkPoint q = handleAt(M.sel, vib);
        if (q.x() >= 0 && std::hypot(p.x() - q.x(), p.y() - q.y()) <= kHandle + 2) {
          fG = vib ? G::Vib : G::Slide;
          fAt = M.sel;
          invalidate();
          return true;
        }
      }
    const int i = hit(p);
    if (i >= 0) {
      if (e.clicks >= 2) {
        editWord(i);
        return true;
      }
      const vox::Sung n = M.notes[(size_t)i];
      fG = p.x() > noteRect(i).right() - kEdge ? G::Size : G::Move;
      fAt = i;
      fB0 = n.b, fL0 = n.l, fP0 = (int)std::lround(n.m);
      if (onSelect) onSelect(i);
      return true;
    }
    if (e.clicks >= 2 && grid().contains(p.x(), p.y()) && onAdd) {
      const double at = std::clamp(std::floor(beatAt(p.x()) * 2) / 2, 0.0, std::max(0.0, M.len - .5));
      double len = std::min(1.0, M.len - at);
      for (const vox::Sung& n : M.notes)
        if (n.b > at + 1e-6) len = std::min(len, n.b - at);
      onAdd(at, std::max(.25, len), scalePitch(at, pitchAt(p.y())));
      return true;
    }
    if (onSelect) onSelect(-1);
    return true;
  }
  if (e.kind == PointerEvent::Move && fG == G::Bar) {
    viewTo((p.x() - grid().left()) / grid().width() * M.len - span() / 2);
    return true;
  }
  if (e.kind == PointerEvent::Move && fG == G::Draw) {
    drawTo(p);
    return true;
  }
  if (e.kind == PointerEvent::Move && fG != G::None) {
    if (fAt < 0 || fAt >= (int)M.notes.size()) return true;
    if (fG == G::Slide || fG == G::Vib) {
      const SkRect r = noteRect(fAt);
      if (onShape) onShape(fAt, fG == G::Vib, std::clamp((r.bottom() + kDrop - p.y()) / kStep, 0.f, 3.f));
      fMoved = true;
      return true;
    }
    const double db = std::round((beatAt(p.x()) - fDownB) * 4) / 4;
    double at = fB0, len = fL0;
    int pitch = fP0;
    if (fG == G::Move) {
      at = std::clamp(fB0 + db, 0.0, std::max(0.0, M.len - fL0));
      const int want = pitchAt(p.y());
      pitch = want == fP0 ? fP0 : scalePitch(at, want);
    } else {
      len = std::clamp(fL0 + db, .25, std::max(.25, M.len - fB0));
    }
    const vox::Sung& n = M.notes[(size_t)fAt];
    if (std::fabs(at - n.b) < 1e-6 && std::fabs(len - n.l) < 1e-6 && pitch == (int)std::lround(n.m)) return true;
    fMoved = true;
    if (onMove) onMove(fAt, at, len, pitch);
    return true;
  }
  if (e.kind == PointerEvent::Up && fG != G::None) {
    fG = G::None;
    if (fMoved && onDone) onDone();
    changed();
    return true;
  }
  return fG != G::None;
}

// the stroke goes on to p: it takes the place of what it drew before at the same beats, and every note under it gets its part
void Roll::drawTo(SkPoint p) {
  const double b = std::clamp(beatAt(p.x()), 0.0, M.len), m = std::clamp(fLo - .5 + (grid().bottom() - p.y()) / std::max(1.f, row()), (double)fLo, (double)fHi);
  if (!fStroke.empty()) std::erase_if(fStroke, [&, last = fLast](const auto& q) { return q.first != last && q.first >= std::min(last, b) && q.first <= std::max(last, b); });
  std::erase_if(fStroke, [&](const auto& q) { return q.first == b; });
  fStroke.insert(std::upper_bound(fStroke.begin(), fStroke.end(), std::make_pair(b, 1e9)), {b, m});
  fLast = b;
  auto at = [&](double x) {
    for (size_t i = 1; i < fStroke.size(); ++i)
      if (x <= fStroke[i].first) return fStroke[i - 1].second + (fStroke[i].second - fStroke[i - 1].second) * (x - fStroke[i - 1].first) / std::max(1e-9, fStroke[i].first - fStroke[i - 1].first);
    return fStroke.back().second;
  };
  const double from = fStroke.front().first, to = fStroke.back().first;
  if (to - from < 1e-6 || !onDraw) return;
  const std::vector<vox::Sung> notes = M.notes;  // each call reads the song again
  for (int i = 0; i < (int)notes.size(); ++i) {
    const vox::Sung& n = notes[(size_t)i];
    const double end = i + 1 < (int)notes.size() ? std::min(n.b + n.l, notes[(size_t)i + 1].b) : n.b + n.l, l = end - n.b;
    const double lo = std::max(from, n.b), hi = std::min(to, end);
    if (hi - lo < 1e-6 || l <= 0) continue;
    song::vocals::Path sung, stroke{{(lo - n.b) / l, at(lo) - n.m}};
    for (const Model::At& q : fSung)
      if (q.cents && q.b >= n.b && q.b < end) sung.push_back({(q.b - n.b) / l, q.cents / 100. - n.m});
    if (sung.empty()) continue;  // not sung yet
    std::erase_if(sung, [&](const auto& q) { return std::max(lo - n.b - q.first * l, q.first * l - (hi - n.b)) < kEase; });  // no jump where the stroke ends
    for (const auto& [x, y] : fStroke)
      if (x > lo && x < hi) stroke.push_back({(x - n.b) / l, y - n.m});
    stroke.push_back({(hi - n.b) / l, at(hi) - n.m});
    fMoved = true;
    onDraw(i, sung, stroke);
  }
}

bool Roll::key(const KeyEvent& e) {
  if (!e.down || M.sel < 0 || M.sel >= (int)M.notes.size() || (e.mods & (kPrimary | kAlt))) return false;
  const vox::Sung n = M.notes[(size_t)M.sel];
  if (e.key == Key::Delete || e.key == Key::Backspace) {
    if (onDelete) onDelete();
    return true;
  }
  if (e.key == Key::Escape) {
    if (onSelect) onSelect(-1);
    return true;
  }
  if (e.key == Key::Enter) {
    editWord(M.sel);
    return true;
  }
  double at = n.b;
  int pitch = (int)std::lround(n.m);
  if (e.key == Key::Left) at = std::max(0.0, at - .25);
  else if (e.key == Key::Right) at = std::min(std::max(0.0, M.len - n.l), at + .25);
  else if (e.key == Key::Up) ++pitch;
  else if (e.key == Key::Down) --pitch;
  else return false;
  if (onMove) onMove(M.sel, at, n.l, std::clamp(pitch, 0, 127));
  if (onDone) onDone();
  if (at < fView) viewTo(at);
  else if (at + n.l > fView + span()) viewTo(at + n.l - span());
  return true;
}

void Roll::editWord(int i) {
  if (i < 0 || i >= (int)M.notes.size() || !onWord) return;
  endWord(true);
  for (size_t k = children().size(); k-- > 0;)  // the field of the time before
    removeChild(children()[k].get());
  if (onSelect) onSelect(i);
  auto* f = add<WordField>(wordOf(M, i));
  const SkRect r = noteRect(i);
  f->placeNow(SkRect::MakeXYWH(std::clamp(r.left(), 0.f, std::max(0.f, bounds().width() - 126)), std::max(0.f, r.top() - 28), 126, 26));
  fField = f;
  fFieldNote = i;
  f->onEnter = [this](const std::string&) { endWord(true); };
  f->done = [this](bool keep) { endWord(keep); };
  f->selectAll();
  f->focus();
}
void Roll::endWord(bool keep) {
  if (!fField) return;
  ui::TextField* f = fField;
  const int note = fFieldNote;
  const std::string to = f->value();
  fField = nullptr;
  fFieldNote = -1;
  // the field may be in the middle of its own key or focus call: it goes after it
  f->setHidden(true);
  if (keep && !to.empty() && onWord) onWord(note, to);
}

}  // namespace fn::vocal
