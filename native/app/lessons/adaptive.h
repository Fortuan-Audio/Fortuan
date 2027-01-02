// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include "frame/json.h"
#include "lessons/lessons.h"

namespace fn::lessons {

inline constexpr const char* kRounds = "developer.learningRounds";

std::vector<Explanation> explanations(const StepDef& step);
int tutorialDay();  // local calendar day, YYYYMMDD

class LearningData {
 public:
  enum Signal { Checked, Lost, Preferred, DidNotGetIt };
  enum class TrainingConsent { Declined, ExportOnce };
  enum class ExportResult { Denied, NoChecks, WriteFailed, Saved };
  explicit LearningData(std::string dir);
  bool enabled() const;
  bool setEnabled(bool on);
  bool erase();
  ExportResult exportTraining(TrainingConsent consent) const;
  bool record(const LessonDef& lesson, int part, const char* variant, Signal signal, int day);
  size_t choose(const LessonDef& lesson, int part, const std::vector<Explanation>& variants) const;
  bool needsRewrite(const LessonDef& lesson, int part) const;
  const LessonDef* recap(int day) const;
  bool recapIncludes(const LessonDef& lesson, int part) const;
  bool dismissRecap();

 private:
  bool save(frame::Json next);
  std::string fPath, fTrainingPath;
  frame::Json fData;
  bool fSuspended = false;  // stop this session even if writing the opt-out fails
};

void openLearningData(AppCore& app);
void openTrainingExport(AppCore& app, LearningData& data);
void openRecap(AppCore& app);

}  // namespace fn::lessons
