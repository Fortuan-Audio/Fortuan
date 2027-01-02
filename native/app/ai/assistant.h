// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): the axolotl assistant without the page. One shared skills registry (the page's AIS):
// every skill brings chips, a local answer (works with no AI at all) and tools the AI may call; the app's command
// registry is a skill too, so the assistant can run anything a menu can. Providers as in desktop/as-assistant.js: the
// Claude API, or any OpenAI-compatible service (Gemini, Groq, OpenRouter, Ollama on this computer, ChatGPT, your own);
// keys live in the platform key store, never in a file. Spend: tokens per answer, a month total and a monthly stop.
// The network runs on a job thread; tools always run on the UI thread (they change the song).
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ai/cards.h"
#include "ai/net.h"
#include "frame/json.h"

namespace fn::ai {

using frame::Json;

struct Provider {
  std::string id, name, kind, base, model, hint, site;  // kind "anthropic" | "openai" | "plan" | "own"
  int key = 1;                                          // 0 none, 1 needed, 2 optional
  bool free = false;
  std::vector<std::string> models;
};
const std::vector<Provider>& providers();
const Provider* provider(const std::string& id);
double costUsd(const std::string& model, double inTok, double outTok);
std::string redact(const std::string& s, const std::string& key = "");

struct ToolDef {
  std::string name, description;
  Json schema;                                      // JSON Schema of the input
  std::function<std::string(const Json&)> run;      // UI thread; returns text for the AI (and the card)
};

struct MenuLine { std::string tab, section, phrase; };  // a sentence offered in the assistant's Mix / Dynamics / ... lists

struct Skill {
  std::string id, title;
  std::vector<std::string> chips;                   // suggestions under the chat
  std::function<std::string(const std::string&)> local;  // answer without the AI ("" = not mine)
  std::vector<ToolDef> tools;
  std::function<std::string()> sys;                 // extra system prompt lines (may be null)
  std::vector<MenuLine> menu;                       // every phrase here is answered by `local`
};

class Skills {
 public:
  void add(Skill s, bool front = false);            // same id replaces
  const std::vector<Skill>& list() const { return fList; }
  const ToolDef* tool(const std::string& name) const;
  std::vector<std::string> chips(size_t max = 8) const;
  std::string localAnswer(const std::string& text, std::string* id = nullptr) const;  // the first skill that answers
  std::string owner(const std::string& tool) const;  // the skill a tool belongs to
  std::string systemPrompt() const;

 private:
  std::vector<Skill> fList;
};

struct ChatMsg {
  std::string role;                 // "user" | "assistant" | "tool" (a card: what a tool did) | "error"
  std::string text;
  std::string tool;                 // for cards: the tool's name
  bool undoable = false;            // the answer changed the song (one undo per answer)
  double usd = 0;
  std::shared_ptr<Card> card;       // what stands under it (ai/cards.h)
  bool own = false;                 // Fortuan's own model said it: the chat offers "That Was Wrong"
};

struct AssistantSettings {
  std::string provider = "claude", model;   // model "" = the provider's default
  std::string customBase;
  int maxTokens = 2048;
  double stopUsd = 200;                      // monthly stop
  bool simple = false;                       // Mode: Advanced (default) / Simple
};

class Assistant {
 public:
  Assistant(Http* http, KeyStore* keys, Jobs& jobs, Skills& skills) : fHttp(http), fKeys(keys), fJobs(jobs), fSkills(skills) {}
  AssistantSettings settings;
  std::string usagePath;                     // month totals (no key in it); "" = not kept

  bool hasKey() const;
  bool setKey(const std::string& key);       // checks the shape first
  std::string keyWhere() const { return fKeys ? fKeys->where() : "nowhere"; }

  // A tool asked for from outside (Connect Claude): run as one of the assistant's own, shown in the chat, one undo step.
  // done may come later (listening to the song). false = busy with an answer of its own, or no such tool.
  bool external(const std::string& tool, const Json& input, std::function<void(std::string)> done);
  // Sends a message. Without a key (or with a skill that answers locally) the answer comes at once.
  void send(const std::string& text);
  // The AI "Claude (your plan)" is not called from here: the app hands the question to the user's own Claude Code
  // (ai/plan_chat.h), whose tools come back through external(). text + what it says, then the end ("" = fine).
  std::function<void(const std::string& text, const std::string& system)> planAsk;
  std::function<void()> planStop;    // the user pressed Stop
  std::function<void()> planForget;  // the conversation was cleared
  void planSays(const std::string& text);
  // "Fortuan's own" (ai/own_model.h) is not called from here either: the app asks it, and answers with planSays or ownSays, then planEnded
  std::function<void(const std::string& text)> ownAsk;
  void ownSays(const std::string& text);
  void planEnded(const std::string& err);
  bool busy() const { return fBusy; }
  // The team (ai/team.h): who answers, and the one a press holds (0 = none: the question picks)
  int helper() const { return fHelper; }
  int held() const { return fHeld; }
  void hold(int helper);                     // 0 or the one already held lets go; a planned one is not taken
  std::function<void()> moved;               // UI thread: it began or ended thinking (the Ask button)
  void stop();                               // also ends an answer that is still listening
  void clear();
  const std::vector<ChatMsg>& messages() const { return fMsgs; }
  std::function<void()> changed;             // UI thread: the conversation changed
  std::function<bool()> undo;                // the song's undo (per answer)
  // the song's undo steps now, and joining all steps since a count into one: an answer is one undo step
  std::function<size_t()> undoSteps;
  std::function<void(size_t since)> joinSteps;
  std::function<void(const std::string& skill)> answered;  // which skill did something just now
  // One question outside the conversation, without tools (Artist Name Lab): done(answer, "") or done("", what went wrong) on the
  // UI thread. The same AI, key, monthly stop and month total. false = it could not be sent, done was called at once.
  bool ask(const std::string& text, std::function<void(std::string answer, std::string err)> done);
  // The song as it is, for the card of an answer that changed it (unset = no such cards)
  std::function<fm::Value()> songNow;
  // what the user has selected in the song, in words ("" = nothing): the AI is told when it changed
  std::function<std::string()> selection;
  void attach(std::shared_ptr<Card> c) { fCard = std::move(c); }  // the card of the answer that is being worked out
  // The newest answer's card moves its own change (the Amount slider, A/B): allowed while nothing was changed by hand since,
  // and it stays the one undo step the answer was. false = not allowed, nothing was done
  bool canRevise(const Card& c) const;
  bool revise(const Card& c, const std::function<void()>& change);
  bool undoLast();
  bool canUndo() const;                      // an answer changed the song and that is not undone yet
  double monthUsd() const { return fMonthUsd; }

  // An answer that takes time (listening to the song). A rule or tool calls later() while it runs and returns what to show
  // meanwhile; the Answer is called once on the UI thread with what to do then (change the song) and say. It does nothing
  // when the conversation was stopped or cleared in the meantime.
  using Answer = std::function<void(const std::function<std::string()>&)>;
  Answer later();
  bool waiting() const { return fWait != nullptr; }
  void progress(const std::string& text);    // what the waiting answer shows now
  std::function<void()> stopped;             // the user pressed Stop or Clear while an answer was waiting

  // For tests: the request body the provider would get, and feeding a response by hand.
  Json requestBody() const;
  bool handleResponse(int status, const std::string& body, std::string& err);  // true = done (no more tool calls)

 private:
  void request();
  void told();                               // changed() and moved()
  std::string brief();                       // what is new about who answers, for the next message
  void giveCard(size_t at);                  // the card that was attached goes under that message
  HttpRequest post(const std::string& body, std::string& key) const;  // to the AI in use
  void beginChange();
  void endChange();                          // joins the answer's steps into one and marks it undoable
  void refuseTools(const Json& calls, const std::string& why);  // answers the calls without running them
  bool stepTools();                          // runs the open calls; false = one of them answers later
  void toolDone(const std::string& out);
  bool closeTools();                         // the calls' answers go into the conversation; false = they go outside, done
  std::function<void(std::string)> fOutside;  // a call from outside is running
  bool fPlan = false;                        // the user's own Claude is answering
  void localDone(const std::string& text);
  void dropWait();
  void loadUsage();
  void addUsage(double usd);
  std::string currentModel() const;
  Http* fHttp;
  KeyStore* fKeys;
  Jobs& fJobs;
  Skills& fSkills;
  std::vector<ChatMsg> fMsgs;
  std::vector<Json> fConv;                   // the conversation in the Claude format (content blocks)
  std::string fSystem, fSysNow;              // the system text this conversation started with, and the newest one
  std::string fLocal;                        // what happened without the AI since its last answer
  int fAsk = 0;                              // the newest request; an answer to an older one is not read
  size_t fSteps = 0, fAfter = 0;             // undo steps when the answer began, and after its newest change
  bool fOpen = false;
  fm::Value fBefore;                         // the song when the answer began (fSteps)
  std::shared_ptr<Card> fCard;               // attached, not yet under a message
  std::string fSelection;                    // what the AI was last told is selected
  std::shared_ptr<int> fWait;                // an answer that comes later: where its message stands
  Json fCalls, fRes;                         // the tool calls being answered, and the answers so far
  size_t fAt = 0;
  bool fTools = false;                       // fCalls are open
  int fHelper = 0, fHeld = 0, fBriefed = -1; // fBriefed: the helper the conversation was last told about
  bool fMoved = false;                       // busy, as moved() last saw it
  std::string fSkill, fAsked;                // a waiting answer of a skill: which one, and the question
  bool fBusy = false, fStopped = false, fUsageRead = false;
  int fRounds = 0;
  double fMonthUsd = 0;
  std::string fMonth;
};

}  // namespace fn::ai
