// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "rest/filter_test.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

#include "../dsp/al_loudness.h"
#include "ai/audio.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/sound_page.h"
#include "core/ui/face_button.h"
#include "core/ui/widgets.h"
#include "frame/frame.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"

namespace fn::rest {
using al::dsp::HqPreset;
namespace {
constexpr double kMost = 12, kLeast = 2;  // seconds of the song
constexpr float kW = 520;
std::string nameFor(const std::string& id) {
  HqPreset p;
  return al::dsp::hqPresetById(id, p) ? al::dsp::hqPresetInfo(p).name : id;
}
bool coin() { static std::random_device r; return r() & 1; }
std::string khz(double hz) { char t[24]; std::snprintf(t, sizeof t, "%g kHz", std::round(hz / 100) / 10); return t; }
}  // namespace

double byChance(int right, int rounds) {
  double p = 0, c = 1;  // c: rounds over k
  for (int k = 0; k <= rounds; ++k) {
    if (k >= right) p += c;
    c = c * (rounds - k) / (k + 1);
  }
  return p / std::pow(2.0, rounds);
}
Heard heardIt(int right, int rounds) { const double p = byChance(right, rounds); return p < 0.05 ? Heard::Yes : p < 0.2 ? Heard::Maybe : Heard::No; }
std::string verdict(int right, int rounds) {
  const std::string n = std::to_string(right) + " of " + std::to_string(rounds) + " right. ";
  const int in = (int)std::lround(1 / std::max(1e-9, byChance(right, rounds)));
  switch (heardIt(right, rounds)) {
    case Heard::Yes: return n + "You heard a difference: guessing does that once in " + std::to_string(in) + " tests";
    case Heard::Maybe: return n + "Not sure: guessing does that once in " + std::to_string(in) + " tests. Try again, or a passage with cymbals or claps";
    default: return n + "No difference heard: guessing does as well";
  }
}

void Pair2::play(float* L, float* R, int n, int want) {
  const size_t len = l[0].size();
  const float step = (float)(1 / (0.005 * rate)), to = want ? 1.f : 0.f;
  for (int i = 0; i < n; ++i) {
    if (!len) { L[i] = R[i] = 0; continue; }
    mix = mix < to ? std::min(to, mix + step) : std::max(to, mix - step);
    L[i] = l[0][at] + (l[1][at] - l[0][at]) * mix;
    R[i] = r[0][at] + (r[1][at] - r[0][at]) * mix;
    if (++at == len) at = 0;
  }
}

std::shared_ptr<Pair2> makePair(const std::vector<float>& L, const std::vector<float>& R, double from, double to, HqPreset a, HqPreset b) {
  auto p = std::make_shared<Pair2>();
  p->rate = to;
  const std::vector<float>& right = R.size() == L.size() ? R : L;
  const HqPreset which[2] = {a, b};
  float top = 0;
  for (int k = 0; k < 2; ++k) {
    al::dsp::HqConverter c((int)std::lround(from), (int)std::lround(to), which[k]);
    p->l[k].resize(c.frames(L.size()));
    p->r[k].resize(p->l[k].size());
    c.convert(L.data(), L.size(), 1, p->l[k].data());
    c.convert(right.data(), right.size(), 1, p->r[k].data());
    p->lufs[k] = al::dsp::integratedLufs(p->l[k].data(), p->r[k].data(), p->l[k].size(), to);
  }
  if (!(p->lufs[0] > -60) || !(p->lufs[1] > -60)) { p->trouble = "Too quiet here. Move playhead to a louder part"; return p; }
  // the louder one comes down to the other; then both by as much as keeps every peak under full scale
  const double low = std::min(p->lufs[0], p->lufs[1]);
  float g[2];
  for (int k = 0; k < 2; ++k) {
    g[k] = (float)std::pow(10.0, (low - p->lufs[k]) / 20);
    float m = 0;
    for (size_t i = 0; i < p->l[k].size(); ++i) m = std::max({m, std::fabs(p->l[k][i]), std::fabs(p->r[k][i])});
    top = std::max(top, m * g[k]);
  }
  const float all = std::min(0.84f, 0.97f / std::max(top, 1e-9f));  // at least 1.5 dB down, as while the song is upsampled
  const size_t n = p->l[0].size(), edge = std::min(n / 4, (size_t)(0.02 * to));
  for (int k = 0; k < 2; ++k)
    for (auto* v : {&p->l[k], &p->r[k]})
      for (size_t i = 0; i < n; ++i) {
        const size_t e = std::min(i, n - 1 - i);  // it goes round: the ends are faded
        (*v)[i] *= g[k] * all * (e < edge ? (float)e / (float)edge : 1.f);
      }
  for (double& v : p->lufs) v = low + 20 * std::log10(all);
  return p;
}

FilterTest::FilterTest(AppCore& app) : fA(app) {
  const std::string now = app.frame().prefs.text("audio.upsampleFilter");
  if (now != chosen[0]) chosen[1] = now;  // the one in use against the safe one
}
FilterTest::~FilterTest() {
  onChanged = nullptr;
  stop();
}

std::string FilterTest::nameOf(int which) const { return nameFor(idOf(which)); }

void FilterTest::begin(bool rounds) {
  stop();
  song::Song* S = fA.arrangement()->song();
  SoundPage* sound = fA.sound();
  const auto no = [this](const std::string& why) { fTrouble = why; changed(); };
  if (chosen[0] == chosen[1]) return no("Choose two different filters");
  if (!S || S->tracks.empty()) return no("Open a song first");
  if (fA.arrangement()->playing()) return no("Stop song first");  // never into a show by itself
  double from = sound ? sound->engineRate() : 0;
  const double to = sound ? sound->highestRate() : 0;
  if (from <= 0) return no("No sound card is open");
  while (from > 96000.5) from /= 2;
  if (to < from * 1.5) return no("This sound card takes no higher rate, so there is nothing to compare");
  HqPreset p[2];
  fSwap = coin();
  for (int k = 0; k < 2; ++k) if (!al::dsp::hqPresetById(idOf(k), p[k])) return no("Choose two filters");
  const double end = S->tempo.secOf(songEndBeat(*S));
  double a = S->tempo.secOf(S->loopOn ? S->loopA : fA.arrangement()->beatNow()), b = S->loopOn ? S->tempo.secOf(S->loopB) : a + kMost;
  if (!S->loopOn && a > end - kLeast) a = 0, b = kMost;  // the playhead stands behind the song
  b = std::min(b, a + kMost);
  if (!S->loopOn) b = std::min(b, std::max(end, a + kLeast));
  if (b - a < kLeast) return no("Loop is shorter than 2 seconds. Make it longer");
  fOnlyLike = !rounds;
  fTested = false;
  fStep = Making;
  changed();
  RenderReq r{S->sceneJson(from, S->audioDir()), renderDir() + "/filters.wav", S->tempo.beatOf(a), S->tempo.beatOf(b), 0, from};
  std::weak_ptr<int> alive = fAlive;
  renderAll(fA, {r}, [this, alive, mine = fRun, to, pa = p[0], pb = p[1]](std::vector<std::string> got) {
    if (alive.expired() || mine != fRun) return;
    background(fA, [this, alive, mine, to, pa, pb, got]() -> std::function<void()> {
      ai::Audio m;
      std::shared_ptr<Pair2> q;
      if (!got.empty() && loadWav(got[0], m) && m.frames()) q = makePair(m.ch[0], m.ch.size() > 1 ? m.ch[1] : m.ch[0], m.sr, to, pa, pb);
      return [this, alive, mine, q] { if (!alive.expired() && mine == fRun) made(q); };
    });
  });
}

void FilterTest::made(std::shared_ptr<Pair2> p) {
  if (!p || !p->trouble.empty()) { stop(p ? p->trouble : "Song could not be made"); return; }
  if (fA.arrangement()->playing()) { stop("Song started, test ended"); return; }
  fPair = p;
  fWant = std::make_shared<std::atomic<int>>(0);
  fHolds = true;
  std::weak_ptr<int> alive = fAlive;
  fA.sound()->takeOutput(p->rate, [p, w = fWant](float* l, float* r, int n) { p->play(l, r, n, w->load(std::memory_order_relaxed)); },
                         [this, alive, mine = fRun, want = p->rate](double rate, const SoundPage::Direct&) {
                           if (alive.expired() || mine != fRun) return;
                           if (std::fabs(rate - want) > 1) { stop(rate > 0 ? "Sound card stayed at " + khz(rate) + ", so this can't be compared" : "No sound card is open"); return; }
                           fRound = fRight = 0;
                           fLiked = -1;
                           fStep = fOnlyLike ? Liking : Rounds;
                           nextX();
                           listen(fOnlyLike ? 0 : 2);
                         },
                         [this, alive] { if (!alive.expired()) { fHolds = false; stop("Song started or sound card left, test ended"); } });
}

void FilterTest::nextX() { fX = coin() ? 1 : 0; }

void FilterTest::listen(int what) {
  if (fStep != Rounds && fStep != Liking) return;
  fWhat = what;
  if (fWant) *fWant = what == 2 ? fX : what;
  changed();
}

void FilterTest::answer(bool isA) {
  if (fStep != Rounds) return;
  fRight += isA == (fX == 0);
  if (++fRound < kRounds) { nextX(); listen(2); return; }
  fTested = true;
  fStep = Liking;
  listen(0);
}

void FilterTest::like(int which) {
  if (fStep != Liking) return;
  fLiked = which;
  stop();
  fStep = Done;
  changed();
}

void FilterTest::use() {
  if (fStep != Done || fLiked < 0) return;
  auto& p = fA.frame().prefs;
  p.set("audio.upsampleFilter", frame::Json(idOf(fLiked)));
  if (p.text("audio.upsample") == "off") p.set("audio.upsample", frame::Json("max"));
  changed();
}

void FilterTest::stop(const std::string& why) {
  ++fRun;
  if (std::exchange(fHolds, false) && fA.sound()) fA.sound()->giveOutput();
  fPair = nullptr;
  fWant = nullptr;
  fTrouble = why;
  fStep = Choose;
  changed();
}

// ---- the window
namespace {
class FilterSheet* gOpen = nullptr;
class FilterSheet : public Sheet {
 public:
  explicit FilterSheet(AppCore& a) : Sheet("Compare two filters", kW), fA(a), fT(a) {
    gOpen = this;
    body->gap(10);
    const auto row = [](ui::View* in) { ui::View* v = in->add<ui::View>(); v->row().wrap().alignItems(1).gap(8); return v; };
    fSay = body->add<ui::Label>("", 2, ui::Label::Ink);
    fSay->lines(3);
    fChoose = row(body);
    for (int k = 0; k < 2; ++k) {
      if (k) fChoose->add<ui::Label>("against", 2, ui::Label::Lab);
      fPick[k] = fChoose->add<ui::FaceButton>(ui::FaceButton::Drop, "", "-", [this, k] { pick(k); });
    }
    fGo = row(body);
    fGo->add<ui::FaceButton>(ui::FaceButton::Main, "play", "Start blind test", [this] { fT.begin(true); });
    fGo->add<ui::FaceButton>(ui::FaceButton::Key, "play", "Only pick nicer one", [this] { fT.begin(false); });
    fHear = row(body);
    for (int k = 0; k < 3; ++k) fPlay[k] = fHear->add<ui::Button>(k == 0 ? "Hear A" : k == 1 ? "Hear B" : "Hear X", [this, k] { fT.listen(k); });
    fHear->add<ui::View>()->grow();
    fHear->add<ui::FaceButton>(ui::FaceButton::Key, "stop", "Stop", [this] { fT.stop(); });
    fAnswer = row(body);
    fAnswer->add<ui::FaceButton>(ui::FaceButton::Main, "", "X is A", [this] { fT.answer(true); });
    fAnswer->add<ui::FaceButton>(ui::FaceButton::Main, "", "X is B", [this] { fT.answer(false); });
    fLike = row(body);
    fLike->add<ui::FaceButton>(ui::FaceButton::Main, "", "A is nicer", [this] { fT.like(0); });
    fLike->add<ui::FaceButton>(ui::FaceButton::Main, "", "B is nicer", [this] { fT.like(1); });
    fLike->add<ui::FaceButton>(ui::FaceButton::Key, "", "No difference", [this] { fT.like(-1); });
    fEnd = row(body);
    fUse = fEnd->add<ui::FaceButton>(ui::FaceButton::Main, "", "-", [this] { fT.use(); });
    fEnd->add<ui::FaceButton>(ui::FaceButton::Key, "", "Test again", [this] { fT.stop(); });
    note->setHidden(true);
    fT.onChanged = [this] { sync(); };
    sync();
  }
  ~FilterSheet() override { fT.onChanged = nullptr; if (gOpen == this) gOpen = nullptr; }
  FilterTest& test() { return fT; }
  bool key(const KeyEvent& e) override {
    if (e.down && !e.repeat && (fT.step() == FilterTest::Rounds || fT.step() == FilterTest::Liking)) {
      if (e.key == Key::Left) { fT.listen(0); return true; }
      if (e.key == Key::Right) { fT.listen(1); return true; }
      if (e.key == Key::Up && fT.step() == FilterTest::Rounds) { fT.listen(2); return true; }
    }
    return Sheet::key(e);
  }
  void sync() {
    const auto s = fT.step();
    std::string t;
    switch (s) {
      case FilterTest::Choose:
        t = !fT.trouble().empty() ? fT.trouble() : "Plays up to 12 seconds of your song from playhead, or your loop, at your sound card's highest rate. Both equally loud, names hidden";
        break;
      case FilterTest::Making: t = "Making both versions…"; break;
      case FilterTest::Rounds:
        t = "Round " + std::to_string(fT.round() + 1) + " of " + std::to_string(FilterTest::kRounds) + ", at " + khz(fT.rate()) + ". X is either A or B. Which one? Arrow keys: left A, right B, up X";
        break;
      case FilterTest::Liking:
        t = (fT.tested() ? verdict(fT.right(), FilterTest::kRounds) + ". " : "") + std::string("Which one is nicer?");
        break;
      case FilterTest::Done:
        t = (fT.tested() ? verdict(fT.right(), FilterTest::kRounds) + ". " : "") + "A was " + fT.nameOf(0) + ", B was " + fT.nameOf(1) +
            (fT.liked() < 0 ? ". Reference is a safe choice" : ". You liked " + fT.nameOf(fT.liked()));
        break;
    }
    fSay->setText(t);
    for (int k = 0; k < 2; ++k) fPick[k]->setText(nameFor(fT.chosen[k]));
    fChoose->setHidden(s != FilterTest::Choose);
    fGo->setHidden(s != FilterTest::Choose);
    const bool plays = s == FilterTest::Rounds || s == FilterTest::Liking;
    fHear->setHidden(!plays);
    fPlay[2]->setHidden(s != FilterTest::Rounds);
    for (int k = 0; k < 3; ++k) fPlay[k]->setOn(plays && fT.listening() == k);
    fAnswer->setHidden(s != FilterTest::Rounds);
    fLike->setHidden(s != FilterTest::Liking);
    fEnd->setHidden(s != FilterTest::Done);
    if (s == FilterTest::Done) {
      auto& p = fA.frame().prefs;
      const bool in = fT.liked() >= 0 && p.text("audio.upsample") != "off" && p.text("audio.upsampleFilter") == fT.idOf(fT.liked());
      fUse->setHidden(fT.liked() < 0);
      if (fT.liked() >= 0) fUse->setText(in ? fT.nameOf(fT.liked()) + " in use" : "Use " + fT.nameOf(fT.liked()));
      fUse->setEnabled(!in);
      fUse->tip = p.text("audio.upsample") == "off" ? "Also turns upsampling on" : "For everything you play";
    }
    body->relayout();
  }

 private:
  void pick(int k) {
    std::vector<ui::MenuItem> v;
    for (int i = 0; i < al::dsp::kHqPresets; ++i) {
      const auto& q = al::dsp::hqPresetInfo((HqPreset)i);
      if (!q.live) continue;
      ui::MenuItem m{q.name, [this, k, id = std::string(q.id)] { fT.chosen[k] = id; fT.stop(); }};
      m.check = true;
      m.checked = fT.chosen[k] == q.id;
      v.push_back(std::move(m));
    }
    const SkRect r = fPick[k]->winRect();
    ui::openMenu(fA.ui(), std::move(v), {r.left(), r.bottom() + 2}, this);
  }
  AppCore& fA;
  FilterTest fT;
  ui::Label* fSay = nullptr;
  ui::View *fChoose = nullptr, *fGo = nullptr, *fHear = nullptr, *fAnswer = nullptr, *fLike = nullptr, *fEnd = nullptr;
  ui::FaceButton *fPick[2] = {}, *fUse = nullptr;
  ui::Button* fPlay[3] = {};
};
}  // namespace

FilterTest* filterTest() { return gOpen ? &gOpen->test() : nullptr; }

void installFilterTest(AppCore& app) {
  frame::CommandDef d;
  d.id = "audio.filterTest";
  d.title = "Compare two filters blind";
  d.group = "Sound";
  d.keywords = "abx upsampling filter listening test difference hifi dac";
  d.run = [&app] {
    if (Sheet* s = findSheet("filter test")) { s->close(); return; }
    Sheet* s = openSheet(app, "filter test", std::make_unique<FilterSheet>(app));
    app.ui().placeLayer(s, {std::max(8.f, (app.ui().size().width() - kW) / 2), 120});
  };
  app.frame().cmds.add(std::move(d));
}
}  // namespace fn::rest
