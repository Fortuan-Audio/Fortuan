// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "lessons/provider.h"

#include "lessons/runner.h"
#include "tips/stage.h"
#include "tips/tips_window.h"

namespace fn::lessons {
namespace {

ExplanationProvider::Request context(Runner& r, const std::string& question) {
  auto req = std::make_shared<ExplanationRequest>();
  const auto& action = r.step();
  const auto& part = r.les->parts[(size_t)r.les->partAt(r.i)];
  req->lesson = r.les->id;
  req->step = part.acts.front().check;
  req->action = action.check;
  req->title = std::string(r.les->title) + " / " + part.title + " / " + action.title;
  req->question = question;
  req->selected = r.explanation().id;
  // Only command IDs referenced by shipped copy or tips. Never search the
  // palette for project objects, user macros or recent items.
  const auto& registry = r.app.frame().cmds;
  auto command = [&](const std::string& id) {
    const auto* c = registry.find(id);
    if (!c || !c->run || c->title.empty()) return;
    const auto key = registry.keyText(id);
    req->sources["command/" + id] = c->title + (key.empty() ? "" : " · " + key);
  };
  auto copy = [&](const std::string& id, const std::string& text) {
    for (size_t a = 0; (a = text.find('{', a)) != std::string::npos;) {
      const auto b = text.find('}', ++a);
      if (b == std::string::npos) break;
      command(text.substr(a, b - a));
      a = b + 1;
    }
    req->sources[id] = withKeys(r.app, text);
  };
  for (const auto& v : explanations(action)) {
    req->written.push_back(v.id);
    copy(std::string("variant/") + v.id, v.body ? v.body : action.body);
  }
  if (action.why) copy("why", action.why);
  if (!question.empty()) {
    // A question can refer to an earlier step or another tutorial. Never
    // include recall prompts, live lines or answers from previous requests.
    for (const auto& lesson : all())
      for (const auto& s : lesson.steps)
        copy(std::string("action/") + lesson.id + "/" + s.check, s.body);
  }
  command("transport.play");  // also used by Hear it
  for (const auto& tip : tips::all()) {
    req->sources[std::string("tip/") + tip.id] = tips::displayText(tip);
    if (tip.command) command(tip.command);
  }
  return req;
}

// Constrained generation: Qwen orders complete facts, the app renders every
// line from its own snapshot. An unknown reference invalidates the whole reply.
std::string compose(const ExplanationRequest& req, const ExplanationReply& reply) {
  if (!reply.pick.empty() || reply.lines.empty() || reply.lines.size() > 3) return {};
  std::string text;
  bool current = false;
  for (const auto& id : reply.lines) {
    auto it = req.sources.find(id);
    if (it == req.sources.end() || it->second.empty()) return {};
    if (id.rfind("variant/", 0) == 0) current = true;
    if (!text.empty()) text += "\n";
    text += it->second;
  }
  if (req.question.empty() && (!current || reply.lines.size() < 2)) return {};
  if (text.size() > (req.question.empty() ? 160u : 420u)) return {};
  return text;
}
}  // namespace

void Runner::clearTutor() {
  ++requestId;
  awaitingAnswer = false;
  chatAnswer.clear();
  if (!variants.empty() && std::string(variants.back().id) == "qwen") {
    variants.pop_back();
    if (explanationIndex >= variants.size()) explanationIndex = 0;
  }
  composed.clear();
}

void Runner::requestExplanation() {
  if (!les || ended || awaitingAnswer || !localReady() || !composed.empty()) return;
  const auto req = context(*this, {});
  const auto id = ++requestId;
  localTutor->explain(req, [this, req, id](ExplanationReply reply) {
    if (id != requestId || !les || ended || ok || hand.on || !localReady()) return;
    ++requestId;
    if (!reply.pick.empty()) {
      if (!reply.lines.empty()) return;
      const auto it = std::find(req->written.begin(), req->written.end(), reply.pick);
      if (it == req->written.end()) return;
      explanationIndex = (size_t)(it - req->written.begin());
    } else {
      auto text = compose(*req, reply);
      if (text.empty()) return;
      composed = std::move(text);
      explanationIndex = variants.size();
      variants.push_back({"qwen", kTutorialModel, Explanation::Text, composed.c_str()});
    }
    show();
  });
}

bool Runner::ask(const std::string& question) {
  if (!les || ended || !localReady() || question.size() > 1024 ||
      question.find_first_not_of(" \t\r\n") == std::string::npos) return false;
  const auto req = context(*this, question);
  const auto id = ++requestId;
  awaitingAnswer = true;
  chatAnswer.clear();
  localTutor->answer(req, [this, req, id](ExplanationReply reply) {
    if (id != requestId || !les || ended) return;
    ++requestId;
    awaitingAnswer = false;
    if (!localReady()) { show(); return; }
    chatAnswer = compose(*req, reply);
    if (chatAnswer.empty()) app.ui().notify("No answer in tutorial sources", 0);
    show();
  });
  return true;
}
}  // namespace fn::lessons
