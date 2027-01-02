// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fn::lessons {

inline constexpr const char* kTutorialModel = "Qwen3.5-4B";

// Immutable, local-only request. No AppCore, song, actions or file handles.
// question is untrusted input, never a source or a training label.
struct ExplanationRequest {
  std::string lesson, step, action, title;
  std::vector<std::string> written;
  std::string selected;
  std::map<std::string, std::string> sources;  // variant/<id>, why, action/<lesson>/<check>, command/<id>, tip/<id>
  std::string question;                       // empty for an explanation
};

// Pick one written ID, or compose new copy from ordered source IDs.
// No executable commands, raw model prose or model-supplied citations to display.
// Empty = abstain. A question accepts only a composition.
struct ExplanationReply {
  std::string pick;
  std::vector<std::string> lines;
};

class ExplanationProvider {
 public:
  using Request = std::shared_ptr<const ExplanationRequest>;
  using Done = std::function<void(ExplanationReply)>;
  virtual ~ExplanationProvider() = default;
  virtual bool ready() const = 0;  // cheap, no loading or polling for inference
  // Local Qwen adapter only. Return immediately, complete once on the UI thread.
  virtual void explain(Request request, Done done) = 0;
  virtual void answer(Request request, Done done) = 0;
};

// Separate future connection. No instance, transport or automatic escalation.
// Deliberately cannot be installed in the local provider slot.
class OutsideTutor {
 public:
  enum class Service { Claude, ChatGPT };
  virtual ~OutsideTutor() = default;
  virtual void hardQuestion(Service service, ExplanationProvider::Request request,
                            ExplanationProvider::Done done) = 0;
};

}  // namespace fn::lessons
