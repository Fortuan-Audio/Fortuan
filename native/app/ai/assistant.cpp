// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NUI stage 15): the assistant's conversation, providers and skills registry (assistant.h).
#include "ai/assistant.h"

#include "ai/team.h"
#include "core/safe_text.h"

#include <utility>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <fstream>

namespace fn::ai {

// ---- providers (desktop/as-assistant.js PROVIDERS, 6 Dec 2026)
const std::vector<Provider>& providers() {
  static const std::vector<Provider> P = {
      // Fortuan's own model: on this computer, part of the app, only the commands it was trained on
      {"fortuan", "Fortuan's own (on this computer)", "own", "", "fortuan-4b", "", "", 0, true, {"fortuan-4b"}},
      {"claude", "Claude (Anthropic API)", "anthropic", "https://api.anthropic.com/v1", "claude-opus-5-6", "sk-ant-…", "platform.claude.com", 1, false,
       {"claude-opus-5-6", "claude-sonnet-5-6", "claude-haiku-5-5", "claude-fable-5-2"}},
      // the user's own Claude Code, signed in by them: no key, nothing sent from here. No model = its own default
      {"claude-plan", "Claude (your plan)", "plan", "", "", "", "", 0, true, {"opus", "sonnet", "haiku"}},
      {"gemini", "Google Gemini (free key)", "openai", "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-2.5-flash", "AIza…",
       "aistudio.google.com/apikey", 1, true, {"gemini-2.5-flash", "gemini-2.5-flash-lite", "gemini-2.5-pro"}},
      {"groq", "Groq (free key, Llama)", "openai", "https://api.groq.com/openai/v1", "llama-3.3-70b-versatile", "gsk_…", "console.groq.com/keys", 1, true,
       {"llama-3.3-70b-versatile", "llama-3.1-8b-instant", "openai/gpt-oss-120b"}},
      {"openrouter", "OpenRouter (free models)", "openai", "https://openrouter.ai/api/v1", "meta-llama/llama-3.3-70b-instruct:free", "sk-or-…",
       "openrouter.ai/keys", 1, true,
       {"meta-llama/llama-3.3-70b-instruct:free", "deepseek/deepseek-chat-v3-0324:free", "qwen/qwen3-235b-a22b:free"}},
      {"ollama", "Ollama (free, offline on this computer)", "openai", "http://127.0.0.1:11434/v1", "llama3.1:8b", "", "ollama.com", 0, true,
       {"llama3.1:8b", "qwen2.5:7b", "mistral-nemo"}},
      {"openai", "ChatGPT (OpenAI API, paid)", "openai", "https://api.openai.com/v1", "gpt-5-mini", "sk-…", "platform.openai.com/api-keys", 1, false,
       {"gpt-5-mini", "gpt-5", "gpt-4.1-mini"}},
      {"custom", "Other (OpenAI-compatible address)", "openai", "", "", "optional", "", 2, true, {}},
  };
  return P;
}
const Provider* provider(const std::string& id) {
  for (auto& p : providers()) if (p.id == id) return &p;
  return nullptr;
}

double costUsd(const std::string& m, double in, double out) {
  struct P { const char* m; double i, o; };
  static const P T[] = {{"claude-opus-5-6", 4, 20}, {"claude-sonnet-5-6", 2, 10}, {"claude-sonnet-5-5", 2, 10}, {"claude-opus-5-5", 4, 20}, {"claude-haiku-5-5", .1, .5}, {"claude-fable-5-2", 8, 40},
                        {"claude-opus-5", 5, 25},     {"claude-sonnet-5", 2, 10}, {"claude-haiku-4-5", 1, 5}};
  double pi = 10, po = 50;  // unknown models count as the dearest
  for (auto& p : T) if (m == p.m) { pi = p.i; po = p.o; }
  if (m == "claude-haiku-5-5" && in > 100000) { pi = .5; po = 2.5; }
  return (in * pi + out * po) / 1e6;
}

std::string redact(const std::string& s0, const std::string& key) {
  std::string s = s0;
  if (!key.empty())
    for (size_t p; (p = s.find(key)) != std::string::npos;) s.replace(p, key.size(), "[key]");
  for (const char* pre : {"sk-ant-", "sk-or-", "sk-", "gsk_", "AIza"}) {
    for (size_t p = 0; (p = s.find(pre, p)) != std::string::npos;) {
      size_t e = p + std::strlen(pre);
      while (e < s.size() && (std::isalnum((unsigned char)s[e]) || s[e] == '_' || s[e] == '-')) ++e;
      if (e - p >= std::strlen(pre) + 8) s.replace(p, e - p, "[key]");
      p += 5;
    }
  }
  return utf8::cut(s, 600);
}

// ---- skills registry
void Skills::add(Skill s, bool front) {
  for (auto it = fList.begin(); it != fList.end(); ++it)
    if (it->id == s.id) { fList.erase(it); break; }
  if (front) fList.insert(fList.begin(), std::move(s));
  else fList.push_back(std::move(s));
}
const ToolDef* Skills::tool(const std::string& name) const {
  for (auto& s : fList) for (auto& t : s.tools) if (t.name == name) return &t;
  return nullptr;
}
std::vector<std::string> Skills::chips(size_t max) const {
  std::vector<std::string> c;
  for (auto& s : fList) for (auto& x : s.chips) if (c.size() < max) c.push_back(x);
  return c;
}
std::string Skills::localAnswer(const std::string& text, std::string* id) const {
  for (auto& s : fList)
    if (s.local) {
      std::string a = s.local(text);
      if (!a.empty()) { if (id) *id = s.id; return a; }
    }
  return {};
}
std::string Skills::owner(const std::string& name) const {
  for (auto& s : fList) for (auto& t : s.tools) if (t.name == name) return s.id;
  return {};
}
std::string Skills::systemPrompt() const {
  std::string s =
      "You are the assistant inside Fortuan, a music production app (DAW): a team of helpers, each named with its job in the "
      "message it answers. The people you help are producers and "
      "engineers: answer in technical language with numbers (dB, Hz, ms, LUFS, BPM), short and concrete. Use the tools to "
      "look at and change the song; never guess values you can measure. Analyse the mix only when asked. Every change you "
      "make can be undone with one Undo, so act, then say what you did.\n";
  for (auto& k : fList)
    if (k.sys) { std::string x = k.sys(); if (!x.empty()) s += x + "\n"; }
  return s;
}

// ---- assistant
void Assistant::told() {
  if (changed) changed();
  if (fMoved == fBusy) return;
  fMoved = fBusy;
  if (moved) moved();
}

void Assistant::hold(int h) {
  if (h < 0 || h >= (int)team().size() || team()[(size_t)h].soon) return;
  fHeld = h == fHeld ? 0 : h;
  fHelper = fHeld;
  told();
}

std::string Assistant::brief() {
  std::string out;
  if (fBriefed != fHelper) {
    fBriefed = fHelper;
    out = std::string("Answer as ") + team()[(size_t)fHelper].brief + "\n";
  }
  if (const std::string now = selection ? selection() : std::string(); !now.empty() && now != fSelection) {
    fSelection = now;
    out += "Selected in song: " + now + ".\n";
  }
  return out;
}

bool Assistant::hasKey() const {
  const Provider* p = provider(settings.provider);
  if (p && p->key == 0) return true;
  if (p && p->key == 2) return true;
  return fKeys && !fKeys->get(settings.provider + "-api-key").empty();
}

bool Assistant::setKey(const std::string& k0) {
  std::string k = k0;
  while (!k.empty() && std::isspace((unsigned char)k.back())) k.pop_back();
  while (!k.empty() && std::isspace((unsigned char)k.front())) k.erase(k.begin());
  if (!fKeys) return false;
  if (k.empty()) return fKeys->remove(settings.provider + "-api-key");
  const bool claude = settings.provider == "claude";
  if (claude ? (k.rfind("sk-ant-", 0) != 0 || k.size() < 27) : k.size() < 12) return false;
  for (char c : k) if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == ':')) return false;
  return fKeys->set(settings.provider + "-api-key", k);
}

std::string Assistant::currentModel() const {
  if (!settings.model.empty()) return settings.model;
  const Provider* p = provider(settings.provider);
  return p ? p->model : "claude-opus-5-6";
}

void Assistant::planSays(const std::string& text) {
  if (!fPlan || text.empty()) return;
  fMsgs.push_back({"assistant", text});
  told();
}

void Assistant::ownSays(const std::string& text) {
  if (!fPlan || text.empty()) return;
  fMsgs.push_back({"assistant", text});
  fMsgs.back().own = true;
  told();
}

void Assistant::planEnded(const std::string& err) {
  if (!fPlan) return;
  if (!err.empty()) fMsgs.push_back({"error", err});
  fPlan = false;
  // a tool may still be listening to the song: it ends the turn itself
  if (!fTools) { fBusy = false; endChange(); }
  told();
}

void Assistant::clear() {
  if (fBusy) stop();
  if (planForget) planForget();
  dropWait();
  fMsgs.clear();
  fConv.clear();
  fSystem.clear();
  fLocal.clear();
  fCard = nullptr;
  fBefore = {};
  fSelection.clear();
  fHelper = fHeld;
  fBriefed = -1;
  told();
}

void Assistant::stop() {
  fStopped = true;
  ++fAsk;
  if (fPlan) {
    fPlan = false;
    if (planStop) planStop();
  }
  dropWait();
  fBusy = false;
  told();
}

Assistant::Answer Assistant::later() {
  fWait = std::make_shared<int>(-1);
  std::weak_ptr<int> w = fWait;
  return [this, w](const std::function<std::string()>& f) {
    const std::shared_ptr<int> mine = w.lock();
    if (!mine || mine != fWait) return;
    const int at = *mine;
    fWait = nullptr;
    beginChange();
    const std::string text = f();
    if (at >= 0 && at < (int)fMsgs.size()) fMsgs[(size_t)at].text = text, giveCard((size_t)at);
    if (fTools) {
      toolDone(text);
      if (stepTools() && closeTools()) request();
    } else {
      localDone(text);
      fBusy = false;
    }
    told();
  };
}

void Assistant::progress(const std::string& text) {
  if (!fWait || *fWait < 0 || *fWait >= (int)fMsgs.size() || fMsgs[(size_t)*fWait].text == text) return;
  fMsgs[(size_t)*fWait].text = text;
  told();
}

void Assistant::dropWait() {
  if (!fWait) return;
  const int at = *fWait;
  fWait = nullptr;
  const std::string text = "Stopped. Nothing was changed.";
  if (at >= 0 && at < (int)fMsgs.size()) fMsgs[(size_t)at].text = text;
  if (fTools) {  // every call needs an answer, or the conversation cannot go on
    while (fAt < fCalls.a.size()) toolDone("stopped by the user");
    closeTools();
  }
  fBusy = false;
  if (stopped) stopped();
}

void Assistant::localDone(const std::string& text) {
  endChange();
  fLocal += "User asked: " + fAsked + "\nThe app answered by itself: " + text + "\n";
  if (answered) answered(fSkill);
}

bool Assistant::canUndo() const {
  for (auto it = fMsgs.rbegin(); it != fMsgs.rend(); ++it) if (it->undoable) return true;
  return false;
}

bool Assistant::undoLast() {
  for (auto it = fMsgs.rbegin(); it != fMsgs.rend(); ++it)
    if (it->undoable) {
      // the newest step has to be the answer's own: a later change by hand is not taken back from here
      if (undoSteps && undoSteps() != fAfter) {
        fMsgs.push_back({"tool", "The song was changed by hand after that answer. Undo in the song goes back one step at a time.", "undo"});
        told();
        return false;
      }
      it->undoable = false;
      const bool ok = undo && undo();
      fMsgs.push_back({"tool", ok ? "Undone." : "Nothing to undo.", "undo"});
      if (ok) fLocal += "The user took your last change back with Undo.\n";
      if (undoSteps) fAfter = undoSteps();
      told();
      return ok;
    }
  return false;
}

void Assistant::beginChange() {
  // a change by hand while the AI was thinking stays its own undo step
  const size_t n = undoSteps ? undoSteps() : 0;
  if (!fOpen || n != fAfter) {
    fSteps = n;
    if (songNow) fBefore = songNow();
  }
  fOpen = true;
}

void Assistant::giveCard(size_t at) {
  if (fCard && at < fMsgs.size()) fMsgs[at].card = std::exchange(fCard, nullptr);
}

bool Assistant::canRevise(const Card& c) const {
  if (fBusy || c.kind != Card::Applied || !undoSteps || undoSteps() != fAfter) return false;
  for (auto it = fMsgs.rbegin(); it != fMsgs.rend(); ++it)
    if (it->undoable) return it->card.get() == &c;  // only the newest change, and only while Undo can take it back
  return false;
}

bool Assistant::revise(const Card& c, const std::function<void()>& change) {
  if (!canRevise(c)) return false;
  change();
  if (undoSteps() > c.since + 1 && joinSteps) joinSteps(c.since);
  fAfter = undoSteps();
  told();
  return true;
}

void Assistant::endChange() {
  if (!undoSteps || fMsgs.empty()) return;
  size_t n = undoSteps();
  if (n > fSteps) {
    if (n > fSteps + 1 && joinSteps) joinSteps(fSteps);
    for (auto it = fMsgs.rbegin(); it != fMsgs.rend() && it->role != "user"; ++it) {
      it->undoable = false;
      if (it->card && it->card->kind == Card::Applied) it->card = nullptr;  // an earlier step of this answer
    }
    fMsgs.back().undoable = true;
    n = undoSteps();
    if (songNow && !fMsgs.back().card) {
      auto card = std::make_shared<Card>();
      if (makeApplied(*card, fBefore, songNow(), fSteps)) fMsgs.back().card = std::move(card);
    }
  }
  fAfter = n;
}

void Assistant::send(const std::string& text) {
  if (text.empty() || fBusy) return;
  fMsgs.push_back({"user", text});
  fStopped = false;
  fOpen = false;
  beginChange();
  fHelper = fHeld ? fHeld : helperFor(text, fHelper);
  // a skill that answers on its own (and every answer when no AI is set up)
  std::string skill;
  const std::string local = fSkills.localAnswer(text, &skill);
  // the user's own Claude brings its own way to the network
  if (!local.empty() || (settings.provider != "claude-plan" && (!hasKey() || !fHttp))) {
    std::string a = local;
    if (a.empty())
      a = !fHttp ? "This build has no network, so only the built-in checks answer here. Try one of the suggestions below."
                 : "Add an API key in the assistant's settings (or pick Ollama, free on this computer) and I can do more. Until then I answer with built-in checks: try a suggestion below.";
    fMsgs.push_back({"assistant", a});
    if (!fWait) giveCard(fMsgs.size() - 1);
    fSkill = skill;
    fAsked = text;
    if (fWait) {
      *fWait = (int)fMsgs.size() - 1;
      fTools = false;
      fBusy = true;
    } else if (!skill.empty()) localDone(a);
    else endChange();
    told();
    return;
  }
  if (settings.provider == "fortuan") {
    if (!ownAsk) {
      fMsgs.push_back({"error", "Model is not on this computer yet."});
    } else {
      fPlan = fBusy = true;
      ownAsk(text);
    }
    told();
    return;
  }
  if (settings.provider == "claude-plan") {
    if (!planAsk) {
      fMsgs.push_back({"error", "This build cannot run Claude Code."});
    } else {
      std::string news = std::exchange(fLocal, "");
      news = brief() + news;
      fPlan = fBusy = true;
      planAsk(news.empty() ? text : "[From the app, since your last answer]\n" + news + "\n" + text, fSkills.systemPrompt());
    }
    told();
    return;
  }
  loadUsage();
  if (fMonthUsd >= settings.stopUsd) {
    fMsgs.push_back({"error", "Monthly stop (" + std::to_string((int)settings.stopUsd) + " $) is reached; raise it in the settings."});
    told();
    return;
  }
  // Earlier turns and the system text never change once sent (the Claude API refuses its own thinking after an edited
  // history): what is new since the last answer goes in front of the new message.
  std::string news = brief() + fLocal;
  fLocal.clear();
  const std::string sys = fSkills.systemPrompt();
  if (fSystem.empty()) fSystem = sys;
  else if (sys != fSysNow) news += "Your instructions are now:\n" + sys;
  fSysNow = sys;
  Json m = Json::object();
  m.set("role", "user");
  Json c = Json::array();
  auto say = [&c](const std::string& x) {
    Json t = Json::object();
    t.set("type", "text").set("text", x);
    c.push(t);
  };
  if (!news.empty()) say("[From the app, since your last answer]\n" + news);
  say(text);
  m.set("content", c);
  fConv.push_back(m);
  fRounds = 0;
  fBusy = true;
  told();
  request();
}

Json Assistant::requestBody() const {
  const Provider* p = provider(settings.provider);
  const bool anth = !p || p->kind == "anthropic";
  Json tools = Json::array();
  for (auto& s : fSkills.list())
    for (auto& t : s.tools) {
      Json d = Json::object();
      if (anth) {
        d.set("name", t.name).set("description", t.description).set("input_schema", t.schema);
      } else {
        Json f = Json::object();
        f.set("name", t.name).set("description", t.description).set("parameters", t.schema);
        d.set("type", "function").set("function", f);
      }
      tools.push(d);
    }
  Json b = Json::object();
  // Claude thinks inside max_tokens, so it needs room; the free services count the number against their limits
  b.set("model", currentModel()).set("max_tokens", anth ? std::max(settings.maxTokens, 16000) : settings.maxTokens);
  const std::string system = fSystem.empty() ? fSkills.systemPrompt() : fSystem;
  if (anth) {
    Json cache = Json::object();
    cache.set("type", "ephemeral");
    b.set("cache_control", cache);  // the tools and the earlier turns are read from the cache, a fraction of the price
    b.set("system", system);
    Json msgs = Json::array();
    for (auto& m : fConv) msgs.push(m);
    b.set("messages", msgs);
  } else {
    Json msgs = Json::array();
    Json sys = Json::object();
    sys.set("role", "system").set("content", system);
    msgs.push(sys);
    // Claude blocks -> chat messages
    for (auto& m : fConv) {
      const std::string role = m.get("role");
      const Json* c = m.find("content");
      std::string text;
      Json calls = Json::array();
      if (c)
        for (auto& blk : c->a) {
          const std::string ty = blk.get("type");
          if (ty == "text") text += (text.empty() ? "" : "\n") + blk.get("text");
          else if (ty == "tool_use") {
            Json f = Json::object();
            const Json* in = blk.find("input");
            f.set("name", blk.get("name")).set("arguments", in ? in->dump() : "{}");
            Json call = Json::object();
            call.set("id", blk.get("id")).set("type", "function").set("function", f);
            calls.push(call);
          } else if (ty == "tool_result") {
            Json r = Json::object();
            r.set("role", "tool").set("tool_call_id", blk.get("tool_use_id")).set("content", blk.get("content"));
            msgs.push(r);
          }
        }
      if (role == "assistant") {
        Json a = Json::object();
        a.set("role", "assistant").set("content", text);
        if (!calls.a.empty()) a.set("tool_calls", calls);
        msgs.push(a);
      } else if (!text.empty()) {
        Json u = Json::object();
        u.set("role", "user").set("content", text);
        msgs.push(u);
      }
    }
    b.set("messages", msgs);
  }
  if (!tools.a.empty()) b.set("tools", tools);
  return b;
}

HttpRequest Assistant::post(const std::string& body, std::string& key) const {
  const Provider* p = provider(settings.provider);
  HttpRequest r;
  r.method = "POST";
  r.body = body;
  r.timeoutS = 600;  // a long answer comes in one piece
  key = fKeys ? fKeys->get(settings.provider + "-api-key") : "";
  r.headers.push_back({"content-type", "application/json"});
  if (!p || p->kind == "anthropic") {
    r.url = "https://api.anthropic.com/v1/messages";
    r.headers.push_back({"x-api-key", key});
    r.headers.push_back({"anthropic-version", "2023-06-01"});
  } else {
    std::string base = settings.provider == "custom" ? settings.customBase : p->base;
    while (!base.empty() && base.back() == '/') base.pop_back();
    r.url = base + "/chat/completions";
    if (!key.empty()) r.headers.push_back({"Authorization", "Bearer " + key});
  }
  return r;
}

bool Assistant::ask(const std::string& text, std::function<void(std::string, std::string)> done) {
  loadUsage();
  if (settings.provider == "fortuan") { done("", "Fortuan's own model only does commands. Pick another AI in assistant"); return false; }
  if (settings.provider == "claude-plan") { done("", "This needs an AI with a key. Pick one in assistant"); return false; }
  const char* no = !fHttp ? "This copy of Fortuan cannot go online" : !hasKey() ? "Set up an AI in assistant first"
                 : fMonthUsd >= settings.stopUsd ? "Monthly stop is reached. Raise it in assistant" : nullptr;
  if (no) { done("", no); return false; }
  const Provider* p = provider(settings.provider);
  const bool anth = !p || p->kind == "anthropic", free = p && p->free;
  const std::string model = currentModel();
  Json t = Json::object(), m = Json::object(), c = Json::array(), msgs = Json::array(), b = Json::object();
  if (anth) {
    t.set("type", "text").set("text", text);
    c.push(t);
    m.set("role", "user").set("content", c);
  } else m.set("role", "user").set("content", text);
  msgs.push(m);
  b.set("model", model).set("max_tokens", anth ? 16000 : std::max(settings.maxTokens, 4000)).set("messages", msgs);
  std::string key;
  const HttpRequest r = post(b.dump(), key);
  fJobs.run([this, http = fHttp, r, key, anth, free, model, done](Jobs::Cancel) -> std::function<void()> {
    const HttpResponse res = http->send(r);
    return [this, res, key, anth, free, model, done] {
      if (res.status == 0) { done("", "No connection"); return; }
      bool ok = false;
      const Json j = Json::parse(res.body, &ok);
      if (res.status / 100 != 2) {
        std::string msg;
        if (const Json* e = j.find("error")) msg = e->type == Json::Obj ? e->get("message") : e->str();
        done("", res.status == 401 ? "Key was not accepted. Check it in assistant" : res.status == 429 ? "Too many requests. Try again in a minute"
                 : redact("AI answered " + std::to_string(res.status) + (msg.empty() ? "" : ": " + msg), key));
        return;
      }
      std::string say;
      double in = 0, out = 0;
      if (const Json* u = j.find("usage")) {
        in = anth ? u->getNum("input_tokens") : u->getNum("prompt_tokens");
        out = anth ? u->getNum("output_tokens") : u->getNum("completion_tokens");
      }
      addUsage(free ? 0 : costUsd(model, in, out));
      if (anth) {
        if (const Json* bl = j.find("content")) for (auto& x : bl->a) if (x.get("type") == "text") say += x.get("text");
      } else if (const Json* ch = j.find("choices"); ch && !ch->a.empty())
        if (const Json* msg = ch->a[0].find("message")) say = msg->get("content");
      if (say.empty()) done("", j.get("stop_reason") == "refusal" ? "AI declined to answer" : "AI gave an empty answer");
      else done(say, "");
    };
  });
  return true;
}

void Assistant::request() {
  std::string key;
  const HttpRequest r = post(requestBody().dump(), key);
  Http* http = fHttp;
  const int mine = ++fAsk;
  fJobs.run([this, http, r, key, mine](Jobs::Cancel) -> std::function<void()> {
    HttpResponse res = http->send(r);
    return [this, res, key, mine] {
      if (fStopped || mine != fAsk) return;  // stopped or cleared meanwhile, and maybe another question is out
      std::string err;
      if (res.status == 0) err = res.err.empty() ? "no answer from the AI (offline?)" : redact(res.err, key);
      bool done = err.empty() ? handleResponse(res.status, res.body, err) : true;
      if (!err.empty()) { fMsgs.push_back({"error", err}); done = true; }
      if (done) fBusy = false;
      told();
    };
  });
}

bool Assistant::handleResponse(int status, const std::string& body, std::string& err) {
  bool ok = false;
  Json j = Json::parse(body, &ok);
  if (status / 100 != 2) {
    std::string msg;
    if (const Json* e = j.find("error")) msg = e->type == Json::Obj ? e->get("message") : e->str();
    if (status == 401) msg = "the key was not accepted (" + msg + ")";
    if (status == 429) msg = "too many requests right now; try again in a minute";
    err = redact("AI answered " + std::to_string(status) + (msg.empty() ? "" : ": " + msg));
    return true;
  }
  if (!ok) { err = "AI's answer could not be read."; return true; }
  const Provider* p = provider(settings.provider);
  const bool anth = !p || p->kind == "anthropic";
  std::string text;
  Json blocks = Json::array();
  double inTok = 0, outTok = 0;
  if (anth) {
    if (const Json* c = j.find("content")) blocks = *c;
    for (auto& b : blocks.a) if (b.get("type") == "text") text += b.get("text");
    if (const Json* u = j.find("usage")) { 
      inTok = u->getNum("input_tokens") + 1.25 * u->getNum("cache_creation_input_tokens") + .1 * u->getNum("cache_read_input_tokens");
      outTok = u->getNum("output_tokens");
    }
  } else {
    const Json* ch = j.find("choices");
    const Json* msg = ch && !ch->a.empty() ? ch->a[0].find("message") : nullptr;
    if (msg) {
      text = msg->get("content");
      if (!text.empty()) { Json t = Json::object(); t.set("type", "text").set("text", text); blocks.push(t); }
      if (const Json* tc = msg->find("tool_calls"))
        for (auto& c : tc->a) {
          const Json* f = c.find("function");
          Json u = Json::object();
          u.set("type", "tool_use").set("id", c.get("id")).set("name", f ? f->get("name") : "");
          u.set("input", Json::parse(f ? f->get("arguments", "{}") : "{}"));
          blocks.push(u);
        }
    }
    if (const Json* u = j.find("usage")) { inTok = u->getNum("prompt_tokens"); outTok = u->getNum("completion_tokens"); }
  }
  const double usd = p && p->free ? 0 : costUsd(currentModel(), inTok, outTok);
  addUsage(usd);
  const std::string stop = j.get("stop_reason");
  if (stop == "refusal") {
    // declined: the question and any half answer leave the conversation, so the next one starts clean
    while (!fConv.empty()) {
      const Json* c = fConv.back().find("content");
      const bool asked = fConv.back().get("role") == "user" && c && !c->a.empty() && c->a[0].get("type") == "text";
      fConv.pop_back();
      if (asked) break;
    }
    err = "The AI declined to answer that. Ask it another way.";
    return true;
  }
  if (blocks.a.empty()) { err = "AI gave an empty answer."; return true; }
  Json m = Json::object();
  m.set("role", "assistant").set("content", blocks);
  fConv.push_back(m);
  if (!text.empty()) fMsgs.push_back({"assistant", text, "", false, usd});
  Json calls = Json::array();
  for (auto& b : blocks.a) if (b.get("type") == "tool_use") calls.push(b);
  if (calls.a.empty()) return true;
  if (stop == "max_tokens") { refuseTools(calls, "not run: the answer was cut off"); err = "The answer was too long and was cut off."; return true; }
  if (++fRounds > 12) { refuseTools(calls, "not run: too many steps in one answer"); err = "Stopped after 12 rounds of tool calls."; return true; }
  fCalls = calls;
  fRes = Json::array();
  fAt = 0;
  fTools = true;
  beginChange();
  if (stepTools() && closeTools()) request();
  return false;
}

void Assistant::refuseTools(const Json& calls, const std::string& why) {
  fCalls = calls;
  fRes = Json::array();
  fAt = 0;
  while (fAt < fCalls.a.size()) toolDone(why);
  Json m = Json::object();
  m.set("role", "user").set("content", fRes);
  fConv.push_back(m);
}

bool Assistant::stepTools() {
  while (fAt < fCalls.a.size()) {
    const Json& c = fCalls.a[fAt];
    const std::string name = c.get("name");
    const ToolDef* t = fSkills.tool(name);
    const Json* in = c.find("input");
    const std::string out = t ? t->run(in ? *in : Json::object()) : "unknown tool " + name;
    fMsgs.push_back({"tool", out, name});
    const bool reads = name.rfind("get_", 0) == 0 || name.rfind("list_", 0) == 0 || name.rfind("analyse", 0) == 0;
    if (t && !reads && answered) answered(fSkills.owner(name));
    if (fWait) {
      endChange();  // what was done so far; a change by hand from here on is a step of its own
      *fWait = (int)fMsgs.size() - 1;
      return false;
    }
    toolDone(out);
  }
  return true;
}

void Assistant::toolDone(const std::string& out) {
  Json r = Json::object();
  r.set("type", "tool_result").set("tool_use_id", fCalls.a[fAt].get("id")).set("content", out);
  fRes.push(r);
  ++fAt;
}

bool Assistant::external(const std::string& tool, const Json& input, std::function<void(std::string)> done) {
  if (fTools || (fBusy && !fPlan) || !fSkills.tool(tool)) return false;
  Json c = Json::object(), calls = Json::array();
  c.set("type", "tool_use").set("id", "outside").set("name", tool).set("input", input);
  calls.push(c);
  fCalls = calls;
  fRes = Json::array();
  fAt = 0;
  fTools = fBusy = true;
  fStopped = false;
  if (!fPlan) fOpen = false;  // one answer of the chat is one undo step, however many tools it takes
  fOutside = std::move(done);
  beginChange();
  if (stepTools()) closeTools();
  told();
  return true;
}

bool Assistant::closeTools() {
  endChange();
  if (fOutside) {
    const std::function<void(std::string)> done = std::move(fOutside);
    fOutside = nullptr;
    fTools = false;
    fBusy = fPlan;
    if (!fPlan) fLocal += "Claude, outside app, used " + fCalls.a[0].get("name") + ".\n";
    done(fRes.a.empty() ? "" : fRes.a[0].get("content"));
    return false;
  }
  Json m = Json::object();
  m.set("role", "user").set("content", fRes);
  fConv.push_back(m);
  fTools = false;
  return true;
}

void Assistant::loadUsage() {
  char buf[16];
  std::time_t t = std::time(nullptr);
  std::strftime(buf, sizeof buf, "%Y-%m", std::gmtime(&t));
  if (fUsageRead && fMonth == buf) return;
  fUsageRead = true;
  fMonth = buf;
  fMonthUsd = 0;
  if (usagePath.empty()) return;
  std::ifstream f(usagePath);
  Json j = Json::parse(std::string((std::istreambuf_iterator<char>(f)), {}));
  if (j.get("month") == fMonth) fMonthUsd = j.getNum("usd");
}

void Assistant::addUsage(double usd) {
  loadUsage();
  fMonthUsd += usd;
  if (usagePath.empty()) return;
  Json j = Json::object();
  j.set("month", fMonth).set("usd", fMonthUsd);
  std::ofstream(usagePath) << j.dump();
}

}  // namespace fn::ai
