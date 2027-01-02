// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: two upsampling filters blind (Ilja's pick of 2 Jan 2027; docs/native-ui/filter-test.md). A stretch of the user's own
// song is made once with each, at the highest rate the sound card takes and equally loud, and played past the live upsampling.
// Eight rounds of "is X the same as A or B", then an honest answer, then which one is nicer. The names come last.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../dsp/al_hqsrc.h"

namespace fn {
class AppCore;
}

namespace fn::rest {

// how many right answers say what: 7 of 8 by guessing alone is 1 in 28
enum class Heard { Yes, Maybe, No };
Heard heardIt(int right, int rounds);
double byChance(int right, int rounds);          // how often guessing alone gets that many right, or more
std::string verdict(int right, int rounds);

// two versions of the same sound, and the change from one to the other without a click: the sound card's thread reads it
struct Pair2 {
  std::vector<float> l[2], r[2];
  double rate = 0, lufs[2] = {-99, -99};
  std::string trouble;                           // not usable: why
  void play(float* L, float* R, int n, int want);  // want: 0 or 1
  size_t at = 0;
  float mix = 0;
};
std::shared_ptr<Pair2> makePair(const std::vector<float>& L, const std::vector<float>& R, double from, double to, al::dsp::HqPreset a, al::dsp::HqPreset b);

class FilterTest {
 public:
  enum Step { Choose, Making, Rounds, Liking, Done };
  static constexpr int kRounds = 8;
  explicit FilterTest(AppCore& app);
  ~FilterTest();
  std::function<void()> onChanged;
  Step step() const { return fStep; }
  std::string chosen[2] = {"reference", "minimum"};  // filter ids, as picked
  void begin(bool rounds);                       // makes both, then the rounds, or only which is nicer
  void listen(int what);                         // 0 A, 1 B, 2 X
  int listening() const { return fWhat; }
  void answer(bool isA);
  void like(int which);                          // 0 A, 1 B, -1 no difference
  void use();                                    // the one that was liked, for everything that plays
  void stop(const std::string& why = {});
  int round() const { return fRound; }
  int right() const { return fRight; }
  int liked() const { return fLiked; }
  bool tested() const { return fTested; }
  std::string nameOf(int which) const;           // of A or B; only to be shown at the end
  std::string idOf(int which) const { return chosen[fSwap ? 1 - which : which]; }
  const std::string& trouble() const { return fTrouble; }
  double rate() const { return fPair ? fPair->rate : 0; }
  int xIs() const { return fX; }                 // for the checks

 private:
  void made(std::shared_ptr<Pair2> p);
  void nextX();
  void changed() { if (onChanged) onChanged(); }
  AppCore& fA;
  Step fStep = Choose;
  std::shared_ptr<Pair2> fPair;
  std::shared_ptr<std::atomic<int>> fWant;
  std::shared_ptr<int> fAlive = std::make_shared<int>(0);
  std::string fTrouble;
  bool fSwap = false, fOnlyLike = false, fTested = false, fHolds = false;
  int fWhat = 0, fX = 0, fRound = 0, fRight = 0, fLiked = -1, fRun = 0;
};

void installFilterTest(AppCore& app);
FilterTest* filterTest();                        // of the open window, else null
}  // namespace fn::rest
