// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Push live performer: a loop between the pads and the sound card (see deck.h).
#include "perform/deck.h"

#include <algorithm>
#include <cmath>

namespace fn::perform {

static constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------- the rate
void Rate::make(double from) {
  fFrom = from;
  auto bessel = [](double x) { double s = 1, t = 1; for (int k = 1; k < 40; ++k) { t *= x / (2 * k) * (x / (2 * k)); s += t; } return s; };
  for (int k = 0; k < 2; ++k) {
    const double cut = k ? .875 : .955;  // of half the loop's rate: up to 21 kHz of 44.1; to 44.1 from 48 the same place
    auto& t = fTable[(size_t)k];
    t.resize((size_t)(PHASES + 1) * TAPS);
    for (int p = 0; p <= PHASES; ++p) {
      double sum = 0;
      float* row = &t[(size_t)p * TAPS];
      std::array<double, TAPS> h{};
      for (int i = 0; i < TAPS; ++i) {
        const double x = i - (TAPS / 2 - 1) - (double)p / PHASES, a = kPi * cut * x, u = x / (TAPS / 2);
        h[(size_t)i] = std::fabs(u) >= 1 ? 0 : (std::fabs(x) < 1e-9 ? cut : std::sin(a) / (kPi * x)) * bessel(8 * std::sqrt(1 - u * u));
        sum += h[(size_t)i];
      }
      for (int i = 0; i < TAPS; ++i) row[i] = (float)(h[(size_t)i] / sum);
    }
  }
  clear();
}
void Rate::clear() { fL.fill(0); fR.fill(0); fPos = 0; fAt = 0; fHave = TAPS / 2 - 1; }  // silence before the first frame

template <class F> void Rate::run(float* l, float* r, int n, double to, F&& more) {
  const double step = fFrom / to;
  const auto& table = fTable[to < fFrom ? 1 : 0];
  for (int i = 0; i < n; ++i) {
    while (fHave < TAPS + 1) {
      float a[CHUNK] = {}, b[CHUNK] = {};
      more(a, b, CHUNK);
      for (int k = 0; k < CHUNK; ++k) {
        const size_t w = (size_t)((fAt + fHave + k) % SIZE);
        fL[w] = fL[w + SIZE] = a[k]; fR[w] = fR[w + SIZE] = b[k];
      }
      fHave += CHUNK;
    }
    const double ph = fPos * PHASES;
    const int p = std::min(PHASES - 1, (int)ph);
    const float t = (float)(ph - p), *x = &table[(size_t)p * TAPS], *y = x + TAPS, *a = &fL[(size_t)fAt], *b = &fR[(size_t)fAt];
    float sl = 0, sr = 0;
    for (int k = 0; k < TAPS; ++k) { const float h = x[k] + (y[k] - x[k]) * t; sl += a[k] * h; sr += b[k] * h; }
    l[i] += sl; r[i] += sr;
    fPos += step;
    const int go = (int)fPos;
    fPos -= go; fAt = (fAt + go) % SIZE; fHave -= go;
  }
}

// ---------------------------------------------------------------- the app's thread
Deck::~Deck() { delete fNext.load(); delete fBack.load(); delete fTurn; }

void Deck::load(std::shared_ptr<const Loop> l) {
  fWant = false;
  fLoop = std::move(l);
  fMacros.clear();
  fTarget = -1;
  fLearned = {}; fUndo = {};
  if (fLoop) fMacros.make(), fAdapt.load(&fLoop->song, fLoop->varied); else fAdapt.load(nullptr, {});
  forget();
}

void Deck::give(bool fresh) {
  if (!fLoop) return;
  auto t = std::make_unique<Turn>();
  t->loop = fLoop;
  t->set = Set::make(fLoop->stems, fLoop->song, fLearning ? Learned{} : fLearned, fLoop->varied, 8, 8);
  if (!t->set) return;
  t->rate = std::make_unique<Rate>();
  t->rate->make(fLoop->stems->rate);
  t->bias = fAdapt.bias();
  delete fBack.exchange(nullptr);
  std::unique_ptr<Turn> before(fNext.exchange(nullptr));
  t->fresh = fresh || (before && before->fresh);  // one that was never picked up
  fNext.store(t.release(), std::memory_order_release);
}

void Deck::play(bool on) {
  if (on == playing() || (on && !fLoop)) return;
  if (on) {
    tick();
    if (fLearning) again();
    fLearnBeat = 0;
    fAdapt.start();
    ++fStarts;
    fSaid.store(fStarts, std::memory_order_relaxed);
    give(true);
  }
  fWant.store(on, std::memory_order_release);
}

void Deck::learn(bool on) {
  if (on == fLearning) return;
  tick();
  fLearning = on;
  if (on) {
    if (!fLearned.links.empty()) fUndo = fLearned;
    again();
  } else if (fLoop) {
    if (!fHits.empty()) relearn();
    fAdapt.mapped();
  }
  give(false);
}

void Deck::again() { fBase = fLearned; fHits.clear(); fLearnedAt = 0; }

void Deck::relearn() {
  auto before = fLearned.shapes;
  fLearned = learnMore(fLoop->song, fBase, fHits, 8, 8);
  keepIds(before, fLearned.shapes, fNextShape);
  fLearnedAt = fHits.size();
}

void Deck::restore(Learned l) {
  if (!fLoop) return;
  std::erase_if(l.links, [](const Link& k) { return k.pad < 0 || k.pad > 63; });
  l.shapes = shapesOf(fLoop->song, l.links, 8, 8);
  keepIds(fLearned.shapes, l.shapes, fNextShape);
  fLearned = std::move(l);
  fLearning = fLearned.links.empty();
  fAdapt.mapped();
  again();
  give(false);
}

void Deck::undo() {
  if (!canUndo()) return;
  Learned now = fLearned, to = std::exchange(fUndo, {});
  restore(std::move(to));
  fUndo = std::move(now);
}

bool Deck::hold(int pad) {
  if (fLearning || !fLoop || fLearned.of(pad) || pad == homePad(fLearned, 8, 8)) return false;
  tick();
  fAdapt.hold(pad, !fAdapt.held(pad));
  return fAdapt.held(pad);
}

void Deck::map() {
  if (fLearning || !fAdapt.offer().any()) return;
  std::vector<Hit> hits;
  Offer o = fAdapt.take(hits);
  for (auto& k : o.links) fLearned.links.push_back(std::move(k));
  o.shape.id = fNextShape++;
  fLearned.shapes.push_back(std::move(o.shape));
  give(false);
}

void Deck::forget() {
  if (!fLearned.links.empty()) fUndo = fLearned;
  fLearned = {}; fLearning = true;
  again();
  fAdapt.mapped();
  if (playing()) give(false);
}

std::vector<Deck::Heard> Deck::heard() { return std::exchange(fHeard, {}); }

bool Deck::tick() {
  delete fBack.exchange(nullptr);
  Told t;
  while (fOut.take(t)) {
    if (t.start != fStarts) continue;  // from before the last start
    fHeard.push_back(t.h);
    if (fHeard.size() > 512) fHeard.erase(fHeard.begin());
    if (fLearning) fHits.push_back({t.h.pad, std::max(0., t.h.beat), t.h.vel});
    else fAdapt.hit(fLearned, t.h.pad, t.h.beat, bpm(), t.h.kind, t.h.slice, t.h.vary, t.h.vel, t.h.base);
  }
  if (!fLearning && fLoop && playing())
    if (const double b = beat(); b < fLookBeat || b >= fLookBeat + 2) { fLookBeat = b; if (fAdapt.look(fLearned, b)) return true; }
  if (!fLearning || !fLoop || fHits.size() == fLearnedAt || fHits.size() < 4) return false;
  if (const double b = beat(); playing() && b >= fLearnBeat && b < fLearnBeat + 2) return false;  // every two beats, so the shapes are seen growing
  fLearnBeat = beat();
  relearn();
  return true;
}

void Deck::hit(int pad, float vel, int64_t ns) {
  if (const int p = fPick.load(std::memory_order_relaxed); p == kAll || pad % 8 == p) return;
  std::lock_guard<std::mutex> g(fHitM);
  if (!fIn.put({pad, vel, ns})) fLost.fetch_add(1, std::memory_order_relaxed);
}

// ---------------------------------------------------------------- the sound thread
// the stage's sound with the effects on it, at the loop's rate
void Deck::make(float* l, float* r, int n) {
  constexpr int N = 256;
  for (int at = 0; at < n; at += N) {
    const int m = std::min(N, n - at);
    const double beat = fStage.beat(), bpm = fStage.bpm(), rate = fTurn->set->stems->rate;
    const int want = fTarget.load(std::memory_order_relaxed);
    if (want != fApart && fMacros.hushed()) fApart = want;  // the effects go out before they move to another part
    if (fApart < 0) {
      fStage.render(l + at, r + at, m);
      fMacros.run(l + at, r + at, m, beat, bpm, rate, want != fApart);
    } else {
      float a[N] = {}, b[N] = {};
      fStage.render(l + at, r + at, m, fApart, a, b);
      fMacros.run(a, b, m, beat, bpm, rate, want != fApart);
      for (int i = 0; i < m; ++i) l[at + i] += a[i], r[at + i] += b[i];
    }
    if (!fMacros.resting()) for (int i = at; i < at + m; ++i) l[i] = std::clamp(l[i], -1.f, 1.f), r[i] = std::clamp(r[i], -1.f, 1.f);
  }
}

bool Deck::prepareBlock() {
  const bool want = fWant.load(std::memory_order_acquire);
  fStage.band(fBand.load(std::memory_order_relaxed));
  fStage.rescue(fRescue.load(std::memory_order_relaxed));
  fStage.atBar(fAtBar.load(std::memory_order_relaxed));
  if (!fBack.load(std::memory_order_acquire))  // the slot back is free: the next one may come in
    if (Turn* t = fNext.exchange(nullptr, std::memory_order_acq_rel)) {
      const bool same = fTurn && fTurn->loop == t->loop;
      if (t->fresh || !same) { fStage.start(t->set.get()); fMacros.silence(); fGain = 1; fPart = -1; fOpen.store(1, std::memory_order_relaxed); fStart = fSaid.load(std::memory_order_relaxed); }
      else { fStage.swap(t->set.get()); std::swap(t->rate, fTurn->rate); }  // its frames go on
      fBack.store(fTurn, std::memory_order_release);
      fTurn = t;
    }
  return want;
}

al::PerformedClock Deck::beginBlock(double rate, int64_t ns) {
  fBlockWant = prepareBlock();
  fPrepared = true;
  if (!fBlockWant || !fTurn || !(rate > 0)) { fTempo.off(); return {}; }
  const double sourceRate = fTurn->set->stems->rate, bpm = fStage.bpm();
  const double ahead = std::fabs(rate - sourceRate) < .5 ? 0 : fTurn->rate->ahead() / sourceRate;
  return {fStage.beat() - ahead * bpm / 60, fTempo.at(bpm, ns), ns, true};
}

void Deck::mix(float* l, float* r, int frames, double rate, int64_t ns) {
  const bool prepared = std::exchange(fPrepared, false);
  if (!(rate > 0) || frames <= 0) return;
  const bool want = prepared ? fBlockWant : prepareBlock();
  if (!fTurn) { Finger f; while (fIn.take(f)) {} return; }
  if (!want && fGain <= 0) {
    Finger f;
    while (fIn.take(f)) {}
    fRuns.store(false, std::memory_order_relaxed);
    return;
  }
  fRuns.store(true, std::memory_order_relaxed);
  fStage.fader(fFollow.load(std::memory_order_relaxed));
  fStage.reach(fMacros.on(Macro::Vary) ? fMacros.amount(Macro::Vary) : fReach.load(std::memory_order_relaxed));
  fStage.bias(fTurn->bias.get(), !fMacros.on(Macro::Vary));  // with that effect on, its dial alone says which
  Finger f;
  while (fIn.take(f)) {  // as soon as it can sound; the place it is judged by is where the finger came down
    const double ago = ns && f.ns ? std::clamp((double)(ns - f.ns) * 1e-9, 0., .05) : 0;
    fStage.open(fOpen.load(std::memory_order_relaxed));
    const auto s = fStage.hit(f.pad, 0, ago, fFixed.load(std::memory_order_relaxed) ? .6f : f.vel);
    if (const auto part = (long long)std::floor(fStage.beat() / OPENS); s.kind != Plays::Nothing && s.kind != Plays::Home && part != fPart) {
      if (fPart >= 0) fOpen.fetch_add(1, std::memory_order_relaxed);
      fPart = part;
    }
    fPlayedVel.store(f.vel, std::memory_order_relaxed);
    fPlayedHigh.store(std::clamp(f.pad / 8, 0, 7) / 7.f, std::memory_order_relaxed);
    fPlayed.fetch_add(1, std::memory_order_release);
    Told t;
    t.h = {f.pad, f.vel, fStage.beat() - ago * fStage.bpm() / 60, s.kind, s.slice, s.vary, s.base};
    t.start = fStart;
    if (!fOut.put(t)) fLost.fetch_add(1, std::memory_order_relaxed);
  }
  constexpr int N = 256;
  const float down = want ? 0.f : (float)(1 / (.004 * rate));
  for (int at = 0; at < frames; at += N) {
    const int n = std::min(N, frames - at);
    float a[N] = {}, b[N] = {};
    if (std::fabs(rate - fTurn->set->stems->rate) < .5) make(a, b, n);
    else fTurn->rate->run(a, b, n, rate, [&](float* x, float* y, int m) { make(x, y, m); });
    for (int i = 0; i < n; ++i) {
      l[at + i] += a[i] * fGain; r[at + i] += b[i] * fGain;
      if (down > 0) fGain = std::max(0.f, fGain - down);
    }
  }
  if (const int h = fStage.homed(); h != fHomed) { fHomed = h; for (int k = 0; k < kMacros; ++k) fMacros.on((Macro)k, false); }  // the effects go too
  fHoming.store(fStage.homing(), std::memory_order_relaxed);
  fBeat.store(fStage.beat(), std::memory_order_relaxed);
  fBpm.store(fStage.bpm(), std::memory_order_relaxed);
}

}  // namespace fn::perform
