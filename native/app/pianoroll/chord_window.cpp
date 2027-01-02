// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NTE): the song's chord lane as in the old app: the menus of a chord and of the lane, its editing by hand
// (ArrChordRow), the Chords window (strip, progressions, write into a clip or a new track) and the Follow window (a track that
// plays the lane by itself). The rules are in chord_lane.* and extras.*; nothing here runs while the song plays.
#include <algorithm>
#include <cmath>

#include "ai/gen_maker.h"
#include "arrange/arrange.h"
#include "arrange/draw_util.h"
#include "edits.h"
#include "files/files.h"
#include "pianoroll/chord_lane.h"
#include "core/ui/win_tab.h"
#include "pianoroll/piano_roll.h"
#include "pianoroll/tick_line.h"

namespace fn::ui {

namespace {
using fm::Value;
SkPoint under(View* b) { const SkRect r = b->winRect(); return {r.left(), r.bottom() + 2}; }
const char* kNames[] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
constexpr SkColor kJob[] = {0xff3ecf8e, 0xff4c8dff, 0xfff59f4c, 0xffb583ff};
std::string barNo(double b) { return std::to_string((int)std::floor(b / 4 + 1e-6) + 1); }
MenuItem item(std::string label, std::function<void()> run) { MenuItem m; m.label = std::move(label); m.run = std::move(run); return m; }
MenuItem head(std::string label) { MenuItem m; m.label = std::move(label); m.head = true; return m; }
MenuItem chips(std::string label, std::vector<MenuItem> kids) { MenuItem m; m.label = std::move(label); m.chips = true; m.kids = std::move(kids); return m; }
MenuItem lit(std::string label, bool on, std::function<void()> run) { MenuItem m = item(std::move(label), std::move(run)); m.check = true; m.checked = on; return m; }
}  // namespace

// ---- the lane's own edits (each one undo step)
pr::Key7 PianoRoll::laneKey7() const {
  if (scale <= 0 && fS->song())
    if (const files::KeyFit f = files::fittingKey(*fS->song()); f.root >= 0) return pr::key7(f.root, f.minor ? 2 : 1);  // 1 Major, 2 Minor
  return pr::key7(root, scale);
}
std::string PianoRoll::keyName() const { return std::string(kNames[root]) + (scale > 0 ? std::string(" ") + pr::scales()[(size_t)scale].name : ""); }
// the key the chords go by: the one picked here, else the song's (what Song info says, else what fits its notes: the same
// answer the song's picture on the start screen gives)
std::string PianoRoll::laneKeyName() const {
  if (scale > 0 || !fS->song()) return keyName();
  const files::KeyFit f = files::fittingKey(*fS->song());
  return f.root < 0 ? keyName() : std::string(kNames[f.root]) + (f.minor ? " Minor" : " Major") + (f.guessed ? " (guessed)" : "");
}

void PianoRoll::writeLane(pr::Lane l, const char* label, double selectAt) {
  song::Song* S = fS->song();
  if (!S) return;
  fCommitting = true;
  const bool changed = S->setChords(pr::laneNorm(std::move(l)), label);
  fCommitting = false;
  lane = S->chords();
  chordSel = selectAt >= 0 ? pr::laneFind(lane, selectAt) : std::min(chordSel, (int)lane.size() - 1);
  fS->edited(true);
  chordLaneChanged(changed);
}
void PianoRoll::setLaneChord(int i, const pr::LaneChord& c, const char* label) {
  const auto* S = fS->song();
  if (!S) return;
  pr::Lane l = S->chords();
  if (i < 0 || i >= (int)l.size()) return;
  l.erase(l.begin() + i);
  writeLane(pr::lanePlace(l, c), label, c.b);
}
void PianoRoll::deleteChord(int i) {
  const auto* S = fS->song();
  if (!S) return;
  pr::Lane l = S->chords();
  if (i < 0 || i >= (int)l.size()) return;
  l.erase(l.begin() + i);
  writeLane(l, "Remove chord");
}
void PianoRoll::splitChord(int i) {
  const auto* S = fS->song();
  if (!S) return;
  pr::Lane l = S->chords();
  if (i < 0 || i >= (int)l.size()) return;
  const double b = l[(size_t)i].b;
  if (pr::splitChord(l, i)) writeLane(l, "Split chord", b);
}
void PianoRoll::duplicateChord(int i) {
  const auto* S = fS->song();
  if (!S) return;
  pr::Lane l = S->chords();
  const int j = pr::repeatChord(l, i);
  if (j >= 0) writeLane(l, "Duplicate chord", l[(size_t)j].b);
}
int PianoRoll::addChord(double sb) {
  const auto* S = fS->song();
  if (!S) return -1;
  pr::Lane l = S->chords();
  const int i = pr::addChordAt(l, sb, laneKey7());
  if (i >= 0) writeLane(l, "Add chord", l[(size_t)i].b);
  return chordSel;
}
// over the loop when the click is inside it, else eight bars from the clicked bar
void PianoRoll::fillRange(double sb, double& a, double& e) const {
  song::Song* S = fS->song();
  if (S && S->loopB > S->loopA && sb >= S->loopA - 1e-6 && sb < S->loopB && S->loopOn) { a = S->loopA; e = S->loopB; return; }
  a = std::floor(std::max(0.0, sb) / 4 + 1e-6) * 4;
  e = a + 32;
}
void PianoRoll::fillProgression(double a, double e, const pr::Lane& pattern, const std::string& name) {
  const auto* S = fS->song();
  if (!S) return;
  const pr::Lane f = pr::fillBars(pattern, a, e);
  if (f.empty()) return;
  writeLane(pr::replaceRange(S->chords(), a, e, f), "Fill a progression");
  chordSel = -1;
  if (window()) window()->notify(name + ": " + std::to_string(f.size()) + " chords, one per bar from bar " + barNo(a) + ".", 1);
}

// The whole song's chords from its notes (the finder Follow uses). Chords outside what was heard stay.
int PianoRoll::findSongChords() {
  song::Song* S = fS->song();
  if (!S || !window()) return 0;
  const pr::Lane found = ai::gen::songChords(*S);
  if (found.empty()) { window()->notify("No notes to find chords in. Add notes on an instrument track first.", 0); return 0; }
  pr::Lane l = S->chords();
  for (const pr::LaneChord& c : found) l = pr::lanePlace(l, c);
  writeLane(l, "Find chords in song");
  chordSel = pr::laneFind(lane, found.front().b);
  refreshChords();
  const int unsure = (int)std::count_if(found.begin(), found.end(), [](const pr::LaneChord& c) { return c.u; });
  std::string say = std::to_string(found.size()) + (found.size() == 1 ? " chord found." : " chords found.");
  if (unsure) say += " " + std::to_string(unsure) + " marked ? " + (unsure == 1 ? "is a guess: click it to check." : "are guesses: click one to check.");
  window()->notify(say, 1);
  return (int)found.size();
}

// ---- menus
void PianoRoll::chordPick(SkPoint at, int i) {
  song::Song* S = fS->song();
  if (!S || !window()) return;
  lane = S->chords();
  if (i < 0 || i >= (int)lane.size()) return;
  chordSel = i;
  if (fS->chordRow) fS->chordRow->invalidate();
  const pr::LaneChord c = lane[(size_t)i];
  const pr::Key7 k = laneKey7();
  auto change = [this, i, c](auto f) { return [this, i, c, f] { pr::LaneChord n = c; f(n); n.u = false; setLaneChord(i, n, "Change chord"); }; };
  std::vector<MenuItem> it, row;
  it.push_back(head(pr::chordName(c.r, c.q) + " · bar " + barNo(c.b) + " · " + pr::roman(k, c)));
  if (c.u) { it.push_back(item("Keep " + pr::chordName(c.r, c.q) + ", it is right", change([](pr::LaneChord&) {}))); }
  it.push_back(head("Chords of key (" + laneKeyName() + ")"));
  for (int d = 1; d <= 7; ++d) {
    const pr::LaneChord x = pr::degree(k, d);
    row.push_back(lit(pr::chordName(x.r, x.q), x.r == c.r && x.q == c.q, change([x](pr::LaneChord& n) { n.r = x.r; n.q = x.q; })));
  }
  it.push_back(chips("Chords of key", std::move(row)));
  row.clear();
  it.push_back(head("Root"));
  for (int r = 0; r < 12; ++r) row.push_back(lit(kNames[r], r == c.r, change([r](pr::LaneChord& n) { n.r = r; })));
  it.push_back(chips("Root", std::move(row)));
  row.clear();
  it.push_back(head("Kind"));
  bool shown = false;
  for (const char* q : {"maj", "min", "dom7", "maj7", "min7", "sus2", "sus4", "dim", "aug", "m7b5", "6", "m6", "9", "add9", "7sus4", "dim7"}) {
    const std::string id = q;
    shown = shown || id == c.q;
    row.push_back(lit(pr::chordName(c.r, id), id == c.q, change([id](pr::LaneChord& n) { n.q = id; })));
  }
  if (!shown) row.push_back(lit(pr::chordName(c.r, c.q), true, [] {}));  // a rarer kind, from a chord set
  it.push_back(chips("Kind", std::move(row)));
  row.clear();
  if (chordSetNow) {
    std::string name;
    const pr::Lane set = chordSetNow(name);
    for (const auto& x : set) row.push_back(lit(pr::chordName(x.r, x.q), x.r == c.r && x.q == c.q, change([x](pr::LaneChord& n) { n.r = x.r; n.q = x.q; })));
    if (!row.empty()) { it.push_back(head("From chord set “" + name + "”")); it.push_back(chips("Chord set", std::move(row))); row.clear(); }
  }
  it.push_back(head("Length"));
  for (auto [l, n] : std::vector<std::pair<double, const char*>>{{1, "1 beat"}, {2, "2 beats"}, {4, "1 bar"}, {8, "2 bars"}, {16, "4 bars"}})
    row.push_back(lit(n, std::fabs(l - c.l) < 1e-6, change([l = l](pr::LaneChord& x) { x.l = l; })));
  it.push_back(chips("Length", std::move(row)));
  it.push_back({"-"});
  it.push_back(item("Duplicate after it", [this, i] { duplicateChord(i); }));
  it.push_back(item("Split in half", [this, i] { splitChord(i); }));
  it.back().disabled = c.l < 0.5;
  it.push_back(item("Chord window…", [this] { openChords(); }));
  it.back().sub = "Chord strip, progressions";
  MenuItem more = item("Chord lane", nullptr);
  more.kids = laneItems(at, c.b);
  it.push_back(more);
  it.push_back({"-"});
  MenuItem del = item("Delete chord", [this, i] { deleteChord(i); });
  del.shortcut = "⌫";
  del.danger = true;
  it.push_back(del);
  openMenu(*window(), it, at);
}

std::vector<MenuItem> PianoRoll::laneItems(SkPoint at, double sb) {
  song::Song* S = fS->song();
  if (!S) return {};
  std::vector<MenuItem> it;
  double a, e;
  fillRange(sb, a, e);
  const pr::Key7 k = laneKey7();
  it.push_back(item("Add a chord here", [this, at, sb] { const int i = addChord(sb); if (i >= 0) chordPick(at, i); }));
  MenuItem fill = item("Fill a progression", nullptr);
  fill.sub = (S->loopOn && a == S->loopA ? std::string("Over loop") : std::to_string((int)std::lround((e - a) / 4)) + " bars from bar " + barNo(a)) + ", in " + laneKeyName();
  for (bool sev : {false, true}) {
    if (sev) fill.kids.push_back({"-"});
    for (const auto& p : pr::progressions()) {
      const pr::Lane pat = pr::progressionChords(k, p, sev);
      std::string n = p.name;
      fill.kids.push_back(item(pr::progressionName(k, p, sev), [this, a, e, pat, n] { fillProgression(a, e, pat, n.substr(0, n.find(':'))); }));
    }
  }
  it.push_back(fill);
  if (chordSetNow) {
    std::string name, list;
    pr::Lane set = chordSetNow(name);
    if (set.size() > 4) set.resize(4);
    for (const auto& c : set) list += pr::chordName(c.r, c.q) + " ";
    if (!set.empty()) { it.push_back(item("Fill from chord set “" + name + "”", [this, a, e, set, name] { fillProgression(a, e, set, name); })); it.back().sub = list + "one per bar"; }
  }
  it.push_back(item("Find chords in song", [this] { findSongChords(); }));
  it.back().sub = "From every instrument's notes";
  it.push_back(item("Chords from this clip", [this] { chordsFromClip(); }));
  it.back().disabled = clipId.empty();
  it.push_back(item("Fit notes to chord lane", [this] { fitToLane(); }));
  it.back().disabled = lane.empty() || clipId.empty();
  it.push_back({"-"});
  MenuItem nf = item("New track that follows", nullptr);
  nf.sub = "Chord lane alone";
  nf.disabled = !newInstrument;
  struct F { const char *m, *inst, *name, *sub; };
  for (const F& f : {F{"chords", "keys", "Chords", "Plays chords with a rhythm"}, F{"bass", "sub", "Bass", "Plays roots with a bass pattern"},
                     F{"arp", "pluck", "Arpeggio", "Plays chord notes one by one"}}) {
    nf.kids.push_back(item(f.name, [this, f] { newFollower(f.m, f.inst, f.name); }));
    nf.kids.back().sub = f.sub;
  }
  it.push_back(nf);
  it.push_back(item("Chord window…", [this] { openChords(); }));
  it.push_back(item("Chord sets…", [this] { runCommand("browser.chords"); }));
  it.back().sub = "Your saved sets of chords";
  it.push_back({"-"});
  it.push_back(item("Clear all chords", [this] { writeLane({}, "Clear chord lane"); }));
  it.back().danger = true;
  it.back().disabled = S->chords().empty();
  it.push_back(item(fS->chordRow && !fS->chordRow->hidden() ? "Hide chord lane" : "Show chord lane", [this] { showChordRow(!fS->chordRow || fS->chordRow->hidden()); }));
  return it;
}

void PianoRoll::chordMenu(SkPoint at, double sb) {
  song::Song* S = fS->song();
  if (!S || !window()) return;
  lane = S->chords();
  if (const int i = pr::laneAt(lane, sb); i >= 0) { chordPick(at, i); return; }
  std::vector<MenuItem> it = laneItems(at, sb);
  it.insert(it.begin(), head("Chord lane"));
  openMenu(*window(), it, at);
}

void PianoRoll::showChordRow(bool on) {
  fS->chordRowOn = on;
  fS->chordRowOff = !on;
  fS->updateChordRow();
  settingsChanged();
  if (on && window() && fS->song() && fS->song()->chords().empty()) window()->notify("Chord lane: double-click to add a chord, right-click for progressions and tracks that follow.", 0);
  refreshChords();
}

void PianoRoll::newFollower(const std::string& m, const char* inst, const char* name) {
  if (!fS->song() || !newInstrument) return;
  pr::Follow f;
  f.m = m;
  f.rh = "qtr";
  f.o = m == "bass" ? 2 : 4;
  const Value v = pr::followValue(f);
  const int t = newInstrument(inst, name, "New track that follows", [v](Value& tr) { tr = fm::objWith(tr, fm::key("chf"), v); });
  if (t < 0) return;
  fS->selTrack = t;
  Window* w = window() ? window() : fS->window();
  if (w && fS->song()->chords().empty()) w->notify("The new track plays as soon as the chord lane has chords.", 0);
  showChordRow(true);
  chordLaneChanged(true);
  fS->edited(true);
  openFollow(t);
}

// =====================================================================================================================
// the chords as a strip: a cell per chord, as wide as it is long; click = pick it
class ChordStrip : public View {
 public:
  explicit ChordStrip(PianoRoll* r) : fR(r) { height(46); clips = true; }
  void paint(SkCanvas* c, const Ctx& x) override {
    cells();
    if (fCell.empty()) { textAt(c, x, "No chords yet. Pick a progression below or press Add chord.", 2, 27, 11, x.th.mut); return; }
    for (size_t i = 0; i < fCell.size(); ++i) {
      const auto& k = fLane[i];
      const bool on = (int)i == fR->chordSel;
      const SkRect& r = fCell[i];
      c->drawRoundRect(r, ctlCorner(6), ctlCorner(6), fillP(on ? withAlpha(x.th.accentFill, 0.32f) : 0x0affffff));
      c->drawRoundRect(r.makeInset(.5f, .5f), ctlCorner(6), ctlCorner(6), ui::curveP(on ? x.th.accentFill : withAlpha(x.th.line, .9f)));
      c->save();
      c->clipRect(r.makeInset(2, 0));
      textAt(c, x, pr::chordName(k.r, k.q) + (k.u ? "?" : ""), r.left() + 6, 22, 13, x.th.ink, false, true);
      textAt(c, x, barNo(k.b), r.left() + 6, 37, 10, x.th.mut);
      c->restore();
    }
  }
  bool pointer(const PointerEvent& e, SkPoint p) override {
    if (e.kind != PointerEvent::Down) return e.kind == PointerEvent::Up;
    cells();
    for (size_t i = 0; i < fCell.size(); ++i)
      if (fCell[i].contains(p.x(), p.y())) {
        fR->chordSel = (int)i;
        fR->refreshChords();
        if (e.button == 1) fR->chordPick({winRect().left() + p.x(), winRect().top() + p.y()}, (int)i);
        return true;
      }
    return true;
  }
  SkRect cell(int i) { cells(); return i >= 0 && i < (int)fCell.size() ? fCell[(size_t)i] : SkRect::MakeEmpty(); }

 private:
  void cells() {
    fLane = fR->screen()->song() ? fR->screen()->song()->chords() : pr::Lane{};
    fCell.clear();
    double tot = 0;
    for (const auto& k : fLane) tot += k.l;
    const float gap = fLane.size() > 24 ? 1.f : 3.f, W = bounds().width() - gap * float(fLane.size());
    float x = 0;
    for (const auto& k : fLane) { const float w = std::max(1.f, W * float(k.l / tot)); fCell.push_back(SkRect::MakeXYWH(x, 0, w, bounds().height())); x += w + gap; }
  }
  PianoRoll* fR;
  pr::Lane fLane;
  std::vector<SkRect> fCell;
};

// a small window with lines of drop-downs; `refresh` sets every text again
class LaneWindow : public Box {
 public:
  explicit LaneWindow(PianoRoll* r, float w) : Box(Box::Panel, 6, true), fR(r) { width(w).padding(10).gap(8); }
  ~LaneWindow() override { if (View::alive(fR)) fR->laneWindowGone(this); }
  bool key(const KeyEvent& e) override {
    if (e.down && e.key == Key::Escape) { shut(); return true; }
    return false;
  }
  virtual void refresh() { for (auto& f : fText) f(); }
  virtual void shut() = 0;

 protected:
  View* line(View* to, const char* name) {
    View* r = to->add<View>();
    r->row().alignItems(1).gap(6);
    r->add<Label>(name, 1, Label::Lab)->width(74);
    return r;
  }
  Button* drop(View* r, std::vector<std::string> names, std::function<int()> get, std::function<void(int)> set, const char* tip) {
    Button* b = r->add<Button>("");
    b->grow();
    b->tip = tip;
    fText.push_back([b, names, get] { const int i = get(); b->setText((i >= 0 && i < (int)names.size() ? names[(size_t)i] : std::string("–")) + " ▾"); });
    b->onClick = [this, b, names, get, set] {
      std::vector<MenuItem> it;
      for (int i = 0; i < (int)names.size(); ++i) it.push_back(lit(names[(size_t)i], i == get(), [this, set, i] { set(i); refresh(); }));
      openMenu(*window(), it, under(b));
    };
    return b;
  }
  PianoRoll* fR;
  std::vector<std::function<void()>> fText;
};

// =====================================================================================================================
// the Chords window (the old app's Chord track window)
class ChordsWindow : public LaneWindow {
 public:
  explicit ChordsWindow(PianoRoll* r) : LaneWindow(r, 440) {
    View* h = add<View>();
    h->row().alignItems(1).gap(8);
    fKey = h->add<Button>("", [this] { openMenu(*window(), fR->keyItems(), under(fKey)); });
    fKey->tip = "Key of the chords. Guessed from the notes until you pick one";
    fKey->quiet = true;
    addWinTab(this, h, "Chord track", [this] { shut(); }, [this] {
      return std::vector<MenuItem>{lit("Show the chords as a lane on the timeline", fShow->on(), [this] { fR->showChordRow(!fShow->on()); refresh(); })};
    });
    Button* find = add<Button>("Find chords in song", [this] { fR->findSongChords(); refresh(); });
    find->tip = "Reads every instrument's notes and writes the chord track. ? marks a guess. One undo step";
    strip = add<ChordStrip>(r);
    strip->tip = "Every chord of the song. Click one to change it, right-click for everything it can do.";
    View* sh = add<View>();
    sh->row().alignItems(1).gap(6);
    fShow = sh->add<Toggle>(false);
    fShow->onChange = [this](bool on) { fR->showChordRow(on); };
    sh->add<Label>("Show the chords as a lane on the timeline", 1, Label::Lab);

    View* c = line(this, "Chord");
    std::vector<std::string> notes(std::begin(kNames), std::end(kNames)), kinds;
    static const std::vector<std::pair<const char*, const char*>> kKind = {
        {"maj", "Major"}, {"min", "Minor"}, {"dim", "Diminished"}, {"aug", "Augmented"}, {"sus2", "Sus2"}, {"sus4", "Sus4"},
        {"maj7", "Major 7"}, {"min7", "Minor 7"}, {"dom7", "Dominant 7"}, {"m7b5", "Half-diminished"}, {"dim7", "Diminished 7"},
        {"6", "6th"}, {"m6", "Minor 6"}, {"9", "9th"}, {"add9", "Add 9"}, {"7sus4", "7 sus4"}};
    for (auto& k : kKind) kinds.push_back(k.second);
    static const std::vector<double> kLen = {1, 2, 4, 8, 16};
    fEdit.push_back(drop(c, notes, [this] { auto* k = cur(); return k ? k->r : -1; }, [this](int i) { edit([i](pr::LaneChord& x) { x.r = i; x.u = false; }); }, "Root note of selected chord"));
    fEdit.push_back(drop(c, kinds, [this] { auto* k = cur(); for (size_t i = 0; k && i < kKind.size(); ++i) if (k->q == kKind[i].first) return (int)i; return -1; },
                         [this](int i) { edit([i](pr::LaneChord& x) { x.q = kKind[(size_t)i].first; x.u = false; }); }, "Quality of selected chord"));
    fEdit.push_back(drop(c, {"1 beat", "2 beats", "4 beats", "8 beats", "16 beats"}, [this] { auto* k = cur(); for (size_t i = 0; k && i < kLen.size(); ++i) if (std::fabs(k->l - kLen[i]) < 1e-6) return (int)i; return -1; },
                         [this](int i) { edit([i](pr::LaneChord& x) { x.l = kLen[(size_t)i]; }); }, "Length of selected chord"));
    View* b = add<View>();
    b->row().gap(6);
    b->add<Button>("Add chord", [this] { addAfterLast(); })->tip = "Add a chord after last one";
    fEdit.push_back(b->add<Button>("Split", [this] { fR->splitChord(fR->chordSel); }));
    fEdit.back()->tip = "Cut selected chord in half";
    fEdit.push_back(b->add<Button>("Double", [this] { fR->duplicateChord(fR->chordSel); }));
    fEdit.back()->tip = "Selected chord again, right after it";
    fEdit.push_back(b->add<Button>("Remove", [this] { fR->deleteChord(fR->chordSel); }));
    fEdit.back()->tip = "Remove selected chord";
    fClear = b->add<Button>("Clear", [this] { fR->writeLane({}, "Clear chord lane"); });
    fClear->tip = "Remove every chord";

    add<Box>(Box::Line)->height(1);
    View* p = line(this, "Progression");
    fProg = p->add<Button>("", [this] {
      std::vector<MenuItem> it;
      const pr::Key7 k = fR->laneKey7();
      for (int i = 0; i < (int)pr::progressions().size(); ++i) {
        const pr::Progression& g = pr::progressions()[(size_t)i];
        it.push_back(lit(pr::progressionName(k, g, o().sevenths), i == o().prog, [this, i] { o().prog = i; refresh(); }));
        it.back().hover = [this, i](bool on) { if (on) hear(i); };  // pointed at: its chords sound one after another
      }
      openMenu(*window(), it, under(fProg));
    });
    fProg->grow();
    fProg->tip = "A ready-made chord progression in the song's key. Point at one to hear it";
    static const std::vector<int> kBars = {4, 8, 16, 32};
    drop(p, {"4 bars", "8 bars", "16 bars", "32 bars"}, [this] { return (int)(std::find(kBars.begin(), kBars.end(), o().bars) - kBars.begin()); }, [this](int i) { o().bars = kBars[(size_t)i]; }, "How many bars to fill");
    View* s = line(this, "From bar");
    fStart = s->add<TextField>("1", "1", 60);
    fStart->tip = "Bar where chords start";
    fSev = s->add<TickLine>("7ths", [this] { o().sevenths = !o().sevenths; refresh(); });
    fSev->tip = "Use seventh chords where key allows";
    s->add<View>()->grow();
    s->add<Button>("Fill", [this] { fill(); })->tip = "Put this progression over those bars. One undo step.";

    add<Box>(Box::Line)->height(1);
    View* v = line(this, "Voicing");
    drop(v, {"Block chords", "Strum", "Arpeggio", "Roots only (bass)"}, [this] { return o().voicing; }, [this](int i) { o().voicing = i; }, "How chords are played");
    drop(v, {"Octave 2", "Octave 3", "Octave 4", "Octave 5"}, [this] { return o().octave - 2; }, [this](int i) { o().octave = i + 2; }, "Octave of chords");
    View* w = add<View>();
    w->row().gap(6);
    w->add<Button>("Into open clip", [this] { toClip(); })->tip = "Write the chords as notes into the open clip. One undo step.";
    w->add<Button>("New chord track", [this] { toTrack(o().voicing == 3 ? 0 : o().voicing); })->tip = "Make a new instrument track with the chords";
    w->add<Button>("New bass track", [this] { toTrack(3); })->tip = "Make a new bass track that plays the chord roots";
    if (fR->chordSel < 0) fR->chordSel = 0;
    refresh();
  }
  std::string describe() const override { return "chords"; }
  ~ChordsWindow() override { if (View::alive(fR)) quiet(); }
  void wake(double now) override {
    if (fHearAt < 0) return;
    if (now < fHearNext) { wakeAt(fHearNext); return; }
    quiet();
    if (fHearAt >= (int)fHear.size()) { fHearAt = -1; return; }
    for (const pr::Note& n : pr::chordNotes(fHear[(size_t)fHearAt], 0, o().octave)) { fR->preview(n.p, 0.6f, true); fOn.push_back(n.p); }
    ++fHearAt;
    wakeAt(fHearNext = now + 0.5);
  }
  void shut() override {
    PianoRoll* r = fR;
    if (window()) window()->closeLayer(this);
    r->chordsClosed();
  }
  void refresh() override {
    fLane = song() ? song()->chords() : pr::Lane{};
    fR->chordSel = std::min(fR->chordSel, (int)fLane.size() - 1);
    if (fR->chordSel < 0 && !fLane.empty()) fR->chordSel = 0;
    LaneWindow::refresh();
    for (Button* b : fEdit) b->setEnabled(cur() != nullptr);
    fClear->setEnabled(!fLane.empty());
    fKey->setText("Key: " + fR->laneKeyName() + " ▾");
    fProg->setText(pr::progressionName(fR->laneKey7(), progression(), o().sevenths) + " ▾");
    fSev->setOn(o().sevenths);
    View* row = fR->screen()->chordRow;
    fShow->setOn(row && !row->hidden(), false);
    strip->invalidate();
  }
  ChordStrip* strip = nullptr;
  void setStart(int bar) { fStart->setValue(std::to_string(bar)); }

 private:
  void hear(int i) {
    fHear = pr::progressionChords(fR->laneKey7(), pr::progressions()[(size_t)i], o().sevenths);
    for (pr::LaneChord& c : fHear) c.l = 1;
    fHearAt = 0;
    fHearNext = 0;
    if (window()) wakeAt(window()->now());
  }
  void quiet() {
    for (int p : fOn) fR->preview(p, 0, false);
    fOn.clear();
  }
  pr::Lane fHear;
  std::vector<int> fOn;
  int fHearAt = -1;
  double fHearNext = 0;
  Button* fProg = nullptr;
  PianoRoll::ChordOpts& o() { return fR->chordOpts; }
  song::Song* song() const { return fR->screen()->song(); }
  const pr::LaneChord* cur() const { const int i = fR->chordSel; return i >= 0 && i < (int)fLane.size() ? &fLane[(size_t)i] : nullptr; }
  template <class F> void edit(F f) { if (const auto* k = cur()) { pr::LaneChord n = *k; f(n); fR->setLaneChord(fR->chordSel, n, "Change chord"); } }
  int start() const { return std::clamp(std::atoi(fStart->value().c_str()), 1, 9999); }
  void addAfterLast() {
    pr::Lane l = fLane;
    pr::LaneChord n = pr::degree(fR->laneKey7(), 1);
    n.b = (start() - 1) * 4;
    if (!l.empty()) { n = l.back(); n.b += n.l; }
    n.l = std::max(1.0, (std::floor(n.b / 4 + 1e-6) + 1) * 4 - n.b);
    l.push_back(n);
    fR->writeLane(l, "Add chord", n.b);
  }
  const pr::Progression& progression() {
    const auto& choices = pr::progressions();
    return choices[(size_t)std::clamp(o().prog, 0, (int)choices.size() - 1)];
  }
  void fill() {
    if (!song()) return;
    const auto& p = progression();
    const pr::Lane pat = pr::progressionChords(fR->laneKey7(), p, o().sevenths);
    const double a = (start() - 1) * 4;
    const std::string n = p.name;
    fR->fillProgression(a, a + o().bars * 4, pat, n.substr(0, n.find(':')));
    fR->chordSel = std::max(0, pr::laneFind(song()->chords(), a));
    refresh();
  }
  void toClip() {
    if (fLane.empty()) { window()->notify("Add some chords first.", 0); return; }
    if (fR->clipId.empty()) { window()->notify("Open a MIDI clip in the note editor first, or use New chord track.", 0); return; }
    const int part = fR->into;
    const auto& target = fR->partAt(part);
    std::vector<pr::Note> ns = pr::laneNotes(fLane, o().voicing, o().octave, target.start, target.start + target.len);
    if (ns.empty()) { window()->notify("No chord falls inside this clip.", 0); return; }
    const size_t k = ns.size();
    auto& notes = fR->notes;
    notes.erase(std::remove_if(notes.begin(), notes.end(), [part](const pr::Note& n) { return n.part == part; }), notes.end());
    for (auto& n : ns) {
      n.s += target.from();
      n.part = part;
      notes.push_back(std::move(n));
    }
    fR->sel.assign(notes.size(), 0);
    fR->commit("Chords into clip");
    window()->notify("Wrote " + std::to_string(k) + " notes of the chords into the clip.", 1);
  }
  void toTrack(int voicing) {
    if (fLane.empty()) { window()->notify("Add some chords first.", 0); return; }
    if (!fR->newInstrument) return;
    const bool bass = voicing == 3;
    const double a = fLane.front().b, e = std::ceil((fLane.back().b + fLane.back().l) / 4 - 1e-6) * 4;
    const std::vector<pr::Note> ns = pr::laneNotes(fLane, voicing, o().octave, a, e);
    const char* name = bass ? "Chord roots" : "Chords";
    Value clip = fm::emptyObj();
    auto put = [&clip](const char* k, Value v) { clip = fm::objWith(clip, fm::key(k), v); };
    put("id", Value::str(fm::edits::newId()));
    put("name", Value::str(name));
    put("start", Value::num(a));
    put("len", Value::num(std::max(1.0, e - a)));
    put("off", Value::num(0));
    put("notes", song::Song::notesValue(ns));
    const int t = fR->newInstrument(bass ? "sub" : "keys", name, bass ? "New bass track" : "New chord track", [clip](Value& tr) { tr = fm::objWith(tr, fm::key("clips"), fm::makeArr({clip})); });
    if (t < 0) return;
    fR->screen()->selTrack = t;
    fR->screen()->edited(true);
    window()->notify("Made track " + std::string(name) + " with " + std::to_string(ns.size()) + " notes.", 1);
  }

  pr::Lane fLane;
  Button* fKey = nullptr;
  Toggle* fShow = nullptr;
  std::vector<Button*> fEdit;
  Button* fClear = nullptr;
  TickLine* fSev = nullptr;
  TextField* fStart = nullptr;
};

void PianoRoll::openChords() {
  if (chordsWindow()) { static_cast<ChordsWindow*>(fChordsWin)->shut(); return; }
  Window* w = window() ? window() : fS->window();
  if (!w || !fS->song()) return;
  const SkRect r = fS->winRect();
  fChordsWin = w->openLayer(std::make_unique<ChordsWindow>(this), {r.centerX() - 220, r.top() + 90}, false, false);
}
void PianoRoll::refreshChords() { if (chordsWindow()) static_cast<ChordsWindow*>(fChordsWin)->refresh(); if (followWindow()) static_cast<LaneWindow*>(fFollowWin)->refresh(); }

// =====================================================================================================================
// how one track follows the lane (the page's clnPanel)
class FollowWindow : public LaneWindow {
 public:
  FollowWindow(PianoRoll* r, std::string track) : LaneWindow(r, 390), fTrack(std::move(track)) {
    View* h = add<View>();
    h->row().alignItems(1).gap(8);
    fTrackName = h->add<Label>("", 2, Label::Ink, 600);
    fTrackName->oneLine();
    fTrackName->shrink(1);
    addWinTab(this, h, "Follow chord lane", [this] { shut(); });
    View* m = add<View>();
    m->row().gap(4);
    static const std::pair<const char*, const char*> kMode[] = {{"", "Off"}, {"chords", "Chords"}, {"bass", "Bass"}, {"arp", "Arpeggio"}, {"fit", "Fit notes"}};
    for (int i = 0; i < 5; ++i) {
      fMode[i] = m->add<Button>(kMode[i].second, [this, i] { fR->followMode(this->track(), kMode[i].first); refresh(); });
      fMode[i]->grow().padding(0, 4);
    }
    auto names = [](const std::vector<pr::Choice>& c) { std::vector<std::string> n; for (auto& x : c) n.push_back(x.name); return n; };
    auto idx = [](const std::vector<pr::Choice>& c, const std::string& id) { for (size_t i = 0; i < c.size(); ++i) if (id == c[i].id) return (int)i; return 0; };
    static const std::vector<pr::Choice> kDir = {{"up", "Up"}, {"down", "Down"}, {"ud", "Up and down"}, {"rnd", "Random"}};
    static const std::vector<pr::Choice> kFit = {{"tones", "Onto chord notes"}, {"key", "Key, chord notes on beats"}, {"shift", "Move with root"}};
    static const double kRate[] = {.25, .5, 1 / 3., 1};
    row("chords", "Rhythm", names(pr::followRhythms()), [this, idx] { return idx(pr::followRhythms(), f().rh); }, [](pr::Follow& f, int i) { f.rh = pr::followRhythms()[(size_t)i].id; }, "Rhythm chords are played in");
    row("bass", "Pattern", names(pr::followPatterns()), [this, idx] { return idx(pr::followPatterns(), f().b); }, [](pr::Follow& f, int i) { f.b = pr::followPatterns()[(size_t)i].id; }, "What bass plays on each chord");
    row("arp", "Direction", names(kDir), [this, idx] { return idx(kDir, f().ad); }, [](pr::Follow& f, int i) { f.ad = kDir[(size_t)i].id; }, "Order of notes");
    row("arp", "Rate", {"1/16", "1/8", "1/8 triplets", "1/4"}, [this] { for (int i = 0; i < 4; ++i) if (std::fabs(f().ar - kRate[i]) < 1e-3) return i; return 0; }, [](pr::Follow& f, int i) { f.ar = kRate[i]; }, "How fast notes come");
    row("arp", "Range", {"One octave", "Two octaves"}, [this] { return f().ao > 1 ? 1 : 0; }, [](pr::Follow& f, int i) { f.ao = i + 1; }, "How far notes reach");
    row("chords arp", "Octave", {"Low (" + noteName(48) + ")", "Middle (" + noteName(60) + ")", "High (" + noteName(72) + ")"}, [this] { return f().o - 3; }, [](pr::Follow& f, int i) { f.o = i + 3; }, "Where chords sit");
    row("bass", "Octave", {"Deep (" + noteName(24) + ")", "Bass (" + noteName(36) + ")", "High (" + noteName(48) + ")"}, [this] { return f().o - 1; }, [](pr::Follow& f, int i) { f.o = i + 1; }, "Where bass sits");
    row("chords", "Strum", {"None", "Light", "Slow"}, [this] { return f().st; }, [](pr::Follow& f, int i) { f.st = i; }, "The notes of a chord one after the other");
    row("chords arp", "Voice leading", {"Off", "Notes move as little as possible"}, [this] { return f().vl ? 1 : 0; }, [](pr::Follow& f, int i) { f.vl = i == 1; }, "Picks the inversion closest to the chord before");
    row("fit", "Fit", names(kFit), [this, idx] { return idx(kFit, f().fs); }, [](pr::Follow& f, int i) { f.fs = kFit[(size_t)i].id; }, "How your notes move onto chords");
    fNote = add<Label>("", 1, Label::Mut);
    fNote->lines(3);
    fRebuild = add<Button>("Rebuild", [this] { change([](pr::Follow& f) { f.p = false; f.cid.clear(); }); });
    fRebuild->tip = "Write its clip again from the chord lane; your edited clip stays";
    refresh();
  }
  std::string describe() const override { return "follow"; }
  void shut() override {
    PianoRoll* r = fR;
    if (window()) window()->closeLayer(this);
    r->followClosed();
  }
  void refresh() override {
    const int t = track();
    song::Song* S = fR->screen()->song();
    const bool on = t >= 0 && S->trackValue(t).get("chf").isObj();
    fF = on ? pr::followFrom(S->trackValue(t).get("chf")) : pr::Follow{};
    if (!on) fF.m.clear();
    LaneWindow::refresh();
    if (t >= 0) fTrackName->typed();
    fTrackName->setText((t >= 0 ? S->tracks[(size_t)t].name : std::string("no track")));
    static const char* kId[] = {"", "chords", "bass", "arp", "fit"};
    for (int i = 0; i < 5; ++i) { fMode[i]->setOn(fF.m == kId[i]); fMode[i]->setEnabled(t >= 0); }
    for (auto& r : fRows) r.first->setHidden(fF.m.empty() || (" " + r.second + " ").find(" " + fF.m + " ") == std::string::npos);
    const bool paused = fF.p && !fF.m.empty() && fF.m != "fit";
    fRebuild->setHidden(!paused);
    std::string n = fF.m.empty() ? "How this track plays the chord lane. Its clip is rewritten whenever the chords change; nothing extra runs while playing."
                  : fF.m == "fit" ? "Your MIDI clips on this track move onto the playing chord. Your own notes are kept, so Off brings them back."
                  : paused ? "Paused: its clip was edited by hand." : "";
    if (!fF.m.empty() && S && S->chords().empty()) n += (n.empty() ? "" : " ") + std::string("The chord lane is empty: double-click it to add chords.");
    fNote->setText(n);
    fNote->setHidden(n.empty());
  }

 private:
  const pr::Follow& f() const { return fF; }
  int track() const { song::Song* S = fR->screen()->song(); return S ? S->trackIndex(fTrack) : -1; }
  void row(const char* modes, const char* name, std::vector<std::string> names, std::function<int()> get, std::function<void(pr::Follow&, int)> set, const char* tip) {
    View* r = line(this, name);
    fRows.push_back({r, modes});
    drop(r, std::move(names), get, [this, set](int i) { change([set, i](pr::Follow& f) { set(f, i); }); }, tip);
  }
  template <class F> void change(F g) {
    pr::Follow n = fF;
    if (n.rh.empty()) { n.rh = "hold"; n.o = n.m == "bass" ? n.o - 1 : n.o + 1; }  // from the quick menu's plain rhythm
    g(n);
    fR->setFollow(track(), n, "Follow chord lane");
    refresh();
  }
  std::string fTrack;
  pr::Follow fF;
  Label *fTrackName = nullptr, *fNote = nullptr;
  Button *fMode[5] = {}, *fRebuild = nullptr;
  std::vector<std::pair<View*, std::string>> fRows;
};

void PianoRoll::openFollow(int ti) {
  song::Song* S = fS->song();
  Window* w = window() ? window() : fS->window();
  if (!S || !w || ti < 0 || ti >= (int)S->tracks.size()) return;
  if (followWindow()) static_cast<FollowWindow*>(fFollowWin)->shut();
  const SkRect r = fS->winRect();
  fFollowWin = w->openLayer(std::make_unique<FollowWindow>(this, S->tracks[(size_t)ti].id), {r.centerX() - 195, r.top() + 120}, false, false);
}

void PianoRoll::setFollow(int ti, const pr::Follow& f, const char* label) {
  if (ti < 0 || !fS->song()) return;
  const Value v = pr::followValue(f);
  const bool changed = fS->song()->editTrack(ti, label, [&](Value& t) { t = fm::objWith(t, fm::key("chf"), v); return true; });
  followAll(false, changed);
  fS->edited(true);
}

void PianoRoll::followMode(int ti, const std::string& m) {
  song::Song* S = fS->song();
  if (!S || ti < 0) return;
  const Value was = S->trackValue(ti).get("chf");
  pr::Follow f = pr::followFrom(was);
  if (was.isObj() && f.m == m) return;
  leaveFollow(ti, m.empty() ? "Stop following" : "Follow chord lane");
  if (m.empty()) { fS->timeline()->dropPictures(); fS->edited(true); return; }
  if (f.rh.empty()) f.rh = "qtr";
  if (!was.isObj() || (f.m == "bass") != (m == "bass")) f.o = m == "bass" ? 2 : 4;
  f.m = m;
  f.p = false;
  f.cid.clear();
  showChordRow(true);
  setFollow(ti, f, "Follow chord lane");
}

}  // namespace fn::ui
