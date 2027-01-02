// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "lessons/adaptive.h"

#include <cmath>
#include <ctime>
#include <filesystem>

#include "frame/store.h"
#include "lessons/provider.h"
#include "lessons/runner.h"

namespace fn::lessons {
namespace {
using frame::Json;

std::string key(const LessonDef& lesson, int part) {
  return std::string(lesson.id) + "/" + lesson.steps[(size_t)lesson.parts[(size_t)part].from].check;
}
const Json empty;
const Json& field(const Json& j, const std::string& id) {
  if (const Json* v = j.find(id)) return *v;
  return empty;
}
Json object(const Json& j) { return j.type == Json::Obj ? j : Json::object(); }
double count(const Json& j, const char* id) { return field(j, id).num(); }

void dataError(AppCore& app) { app.ui().notify("Can't update tutorial-learning.json in Settings folder", 0); }
int safeCount(const Json& stats, const char* id) {
  const double n = count(stats, id);
  return n > 0 && n <= 2147483647 && n == std::floor(n) ? (int)n : 0;
}
}  // namespace

std::vector<Explanation> explanations(const StepDef& step) {
  if (!step.variants.empty()) return step.variants;
  return {{"text", "Plain text"},
          {"pointer", "Pointer", Explanation::Pointer, step.fix ? "Follow highlight or press Show me." : "Use highlighted control."},
          {"try", "Try it", Explanation::Try, step.title}};
}

int tutorialDay() {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
#ifdef _WIN32
  if (localtime_s(&local, &now) != 0) return 0;
#else
  if (!localtime_r(&now, &local)) return 0;
#endif
  return (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
}

LearningData::LearningData(std::string dir)
    : fPath(dir + "/tutorial-learning.json"), fTrainingPath(dir + "/tutorial-training.json") {
  std::string raw;
  if (frame::readFile(fPath, &raw)) fData = Json::parse(raw);
}
bool LearningData::enabled() const { return !fSuspended && field(fData, "enabled").boolean(); }

bool LearningData::save(Json next) {
  if (!frame::writeFileAtomic(fPath, next.dump(true))) return false;
  fData = std::move(next);
  return true;
}
bool LearningData::setEnabled(bool on) {
  if (!on) fSuspended = true;
  if (on && enabled()) return true;
  if (!on && !field(fData, "enabled").boolean()) return true;
  Json next = object(fData);
  next.set("enabled", Json(on));
  if (!save(std::move(next))) return false;
  fSuspended = false;
  return true;
}
bool LearningData::erase() {
  fSuspended = true;
  std::error_code ec;
  bool removed = true;
  for (const auto& path : {fPath, fTrainingPath}) {
    std::filesystem::remove(std::filesystem::u8path(path + ".tmp"), ec);
    if (ec) removed = false;
    std::filesystem::remove(std::filesystem::u8path(path), ec);
    if (ec) removed = false;
  }
  if (!removed) return false;
  fData = {};
  fSuspended = false;
  return true;
}

LearningData::ExportResult LearningData::exportTraining(TrainingConsent consent) const {
  if (!enabled() || consent != TrainingConsent::ExportOnce) return ExportResult::Denied;
  // Build a fresh training set from the shipped catalogue. Never copy stored keys,
  // arbitrary fields, chat, generated variants or recap answers into this file.
  Json rows = Json::array();
  for (const auto& lesson : all()) {
    for (int p = 0; p < (int)lesson.parts.size(); ++p) {
      const auto& first = lesson.parts[(size_t)p].acts.front();
      const Json& stats = field(field(field(fData, "steps"), key(lesson, p)), "variants");
      for (const auto& variant : explanations(first)) {
        const Json& values = field(stats, variant.id);
        const int checked = safeCount(values, "checked");
        if (!checked) continue;
        Json row = Json::object();
        row.set("lesson", lesson.id);
        row.set("step", first.check);
        row.set("variant", variant.id);
        row.set("checked", checked);
        for (auto id : {"lost", "preferred", "didNotGetIt"}) row.set(id, safeCount(values, id));
        rows.push(std::move(row));
      }
    }
  }
  if (rows.a.empty()) return ExportResult::NoChecks;
  Json file = Json::object();
  file.set("schema", "tutorial.variant.v1");
  file.set("model", kTutorialModel);
  file.set("split", "train");
  file.set("examEligible", false);
  file.set("lessons", std::move(rows));
  if (frame::writeFileAtomic(fTrainingPath, file.dump(true))) return ExportResult::Saved;
  std::error_code ec;
  std::filesystem::remove(std::filesystem::u8path(fTrainingPath + ".tmp"), ec);
  return ExportResult::WriteFailed;
}

bool LearningData::record(const LessonDef& lesson, int part, const char* variant, Signal signal, int day) {
  if (!enabled()) return false;
  const char* ids[] = {"checked", "lost", "preferred", "didNotGetIt"};
  const char* id = ids[signal];
  Json next = fData;
  Json steps = object(field(next, "steps"));
  const std::string k = key(lesson, part);
  Json step = object(field(steps, k));
  Json variants = object(field(step, "variants"));
  Json data = object(field(variants, variant));
  data.set(id, Json(count(data, id) + 1));
  variants.set(variant, std::move(data));
  step.set("variants", std::move(variants));
  if (signal == Lost || signal == DidNotGetIt) step.set("needsRewrite", Json(true));
  steps.set(k, std::move(step));
  next.set("steps", std::move(steps));
  if (signal == Checked && day > 0 && (count(next, "recapDay") == 0 || count(next, "recapDay") == day)) {
    Json parts = field(next, "recapLesson").str() == lesson.id ? object(field(next, "recapParts")) : Json::object();
    parts.set(k, Json(true));
    next.set("recapLesson", Json(lesson.id));
    next.set("recapDay", Json(day));
    next.set("recapParts", std::move(parts));
  }
  return save(std::move(next));
}

size_t LearningData::choose(const LessonDef& lesson, int part, const std::vector<Explanation>& variants) const {
  if (!enabled()) return 0;
  const Json& stats = field(field(field(fData, "steps"), key(lesson, part)), "variants");
  size_t best = 0;
  double score = 0.5;
  for (size_t i = 0; i < variants.size(); ++i) {
    const Json& s = field(stats, variants[i].id);
    const double good = count(s, "checked"), lost = count(s, "lost");
    const double rate = (good + 1) / (good + lost + 2);
    if (good >= 2 && rate > score) { best = i; score = rate; }
  }
  return best;
}

bool LearningData::needsRewrite(const LessonDef& lesson, int part) const {
  return field(field(field(fData, "steps"), key(lesson, part)), "needsRewrite").boolean();
}

const LessonDef* LearningData::recap(int day) const {
  const double dueAfter = count(fData, "recapDay");
  if (!enabled() || dueAfter <= 0 || day <= dueAfter) return nullptr;
  return find(field(fData, "recapLesson").str());
}
bool LearningData::recapIncludes(const LessonDef& lesson, int part) const {
  return field(field(fData, "recapParts"), key(lesson, part)).boolean();
}
bool LearningData::dismissRecap() {
  if (!enabled()) return false;
  Json next = fData;
  next.set("recapDay", Json(0));
  next.set("recapLesson", Json());
  next.set("recapParts", Json::object());
  return save(std::move(next));
}

void openTrainingExport(AppCore& app, LearningData& data) {
  if (!data.enabled()) {
    app.ui().notify("Allow recording in Tutorial Learning Data before exporting", 2);
    return;
  }
  ui::openDialog(app.ui(), "Export Training Lessons?",
                 "Allow one export for Qwen3.5-4B training only? "
                 "Save tutorial, step and explanation IDs with counts for passed checks and feedback. "
                 "No names, messages or answers. Nothing is sent. "
                 "This replaces tutorial-training.json in Settings folder.",
                 {"Allow export", "Cancel"}, [&app, &data](int pick) {
    if (pick != 0) return;
    using Result = LearningData::ExportResult;
    switch (data.exportTraining(LearningData::TrainingConsent::ExportOnce)) {
      case Result::Saved: app.ui().notify("Saved tutorial-training.json in Settings folder", 1); break;
      case Result::NoChecks: app.ui().notify("Pass a tutorial check yourself before exporting", 2); break;
      case Result::Denied: app.ui().notify("Tutorial recording is off", 2); break;
      case Result::WriteFailed: app.ui().notify("Can't write tutorial-training.json in Settings folder", 3); break;
    }
  })->winId = "tutorial.learning";
}

void openLearningData(AppCore& app) {
  Runner* r = runner();
  if (!r) return;
  const bool on = r->learning.enabled();
  const std::string body =
      std::string(on ? "Tutorial recording is on. " : "Tutorial recording is off. ") +
      "Save step and explanation IDs, passed checks, lost requests, ratings and recap date. "
      "These choose explanations and flag steps for rewriting. "
      "Data stays in tutorial-learning.json in Settings folder. Nothing is sent. "
      "Training needs separate permission for each export.";
  std::vector<std::string> buttons = {on ? "Turn off" : "Allow recording", "Delete data"};
  if (on) buttons.push_back("Export training…");
  buttons.push_back("Close");
  ui::openDialog(app.ui(), "Tutorial Learning Data", body,
                 std::move(buttons), [r, on](int i) {
    if (i == 0) {
      if (!on && r->les) r->pass();  // settle an already-satisfied check before recording starts
      if (!r->learning.setEnabled(!on)) dataError(r->app);
      r->resetLearningVisit();
      r->show();
    } else if (i == 1) {
      ui::openDialog(r->app.ui(), "Delete Tutorial Data?", "Delete feedback and local training export. Turn recording off.",
                     {"Delete data", "Cancel"}, [r](int pick) {
        if (pick != 0) return;
        if (!r->learning.erase()) r->app.ui().notify("Can't delete all tutorial files in Settings folder", 3);
        r->resetLearningVisit();
        r->show();
      })->winId = "tutorial.learning";
    } else if (on && i == 2) openTrainingExport(r->app, r->learning);
  })->winId = "tutorial.learning";
}

void openRecap(AppCore& app) {
  Runner* r = runner();
  if (!r) return;
  const LessonDef* l = r->learning.recap(tutorialDay());
  if (!l) return;
  std::string prompts, answers;
  int shown = 0;
  for (int i = 0; i < (int)l->parts.size() && shown < 3; ++i) {
    if (!r->learning.recapIncludes(*l, i)) continue;
    const PartDef& p = l->parts[(size_t)i];
    const StepDef& s = p.acts.front();
    if (shown++) { prompts += "\n"; answers += "\n"; }
    prompts += s.recall ? s.recall : std::string("How would you do “") + s.title + "”?";
    answers += withKeys(app, s.body);
  }
  if (!shown) return;
  ui::openDialog(app.ui(), std::string("Recap · ") + l->title, prompts, {"Show answers", "Later"}, [r, answers](int i) {
    if (i != 0) return;
    ui::openDialog(r->app.ui(), "Recap Answers", answers, {"Done"}, [r](int done) {
      if (done == 0 && !r->learning.dismissRecap()) dataError(r->app);
    })->winId = "tutorial.learning";
  })->winId = "tutorial.learning";
}
}  // namespace fn::lessons
