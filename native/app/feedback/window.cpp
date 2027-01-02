// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Feedback window (see feedback.h).
#include <algorithm>
#include <memory>
#include <random>

#include "ai/ai.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "core/ui/text_area.h"
#include "core/ui/theme.h"
#include "core/ui/win_tab.h"
#include "feedback/feedback.h"
#include "feedback/screenshot.h"
#include "fn_version.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkRRect.h"
#include "mixer/mixer.h"
#include "pianoroll/piano_roll.h"

namespace fn::feedback {
namespace {
using namespace fn::ui;

#ifdef __APPLE__
const char* const kSendKeys = "Command + Enter";
#else
const char* const kSendKeys = "Ctrl + Enter";
#endif

double dice() {
  static std::mt19937 g{std::random_device{}()};
  return std::uniform_real_distribution<double>(0, 1)(g);
}

std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(" \n\t");
  return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \n\t") - a + 1);
}

std::string systemLine(Host& h) {
#if defined(__EMSCRIPTEN__)
  const char* chip = "web";
#elif defined(__aarch64__) || defined(_M_ARM64)
  const char* chip = "arm64";
#else
  const char* chip = "x64";
#endif
  const std::string s = h.systemName();
  return s.empty() ? std::string(FN_APP_PLATFORM) : s + ", " + chip;
}

class FeedbackWindow;
struct Desk;
void open(const std::shared_ptr<Desk>& d, const std::string& src);

// What stays while the window is closed: the words, and an answer that is on its way
struct Desk : std::enable_shared_from_this<Desk> {
  explicit Desk(AppCore& a) : app(a), page(builtInPage()) {
    readPage(prefs().text("feedback.page"), page);
    text = prefs().text("feedback.draft");
  }
  AppCore& app;
  Page page;
  std::string text, area, src = "app", last;  // last: the id of what was sent, to take it back
  bool guessed = false;                       // the area was picked by what is open, not by hand
  bool busy = false;
  std::string error;
  SkBitmap shot;                              // the screenshot that goes with the words; only in memory
  std::string pic;                            // the same as it is sent
  View* win = nullptr;

  frame::Prefs& prefs() { return app.frame().prefs; }
  FeedbackWindow* window() const;
  std::vector<std::string> ownTopics() {
    std::vector<std::string> v;
    const std::string s = prefs().text("feedback.topics") + "\n";
    for (size_t i = 0, e; (e = s.find('\n', i)) != std::string::npos; i = e + 1) if (e > i) v.push_back(s.substr(i, e - i));
    return v;
  }
  std::vector<std::string> answered() {
    std::vector<std::string> v;
    const std::string s = prefs().text("feedback.answered") + " ";
    for (size_t i = 0, e; (e = s.find(' ', i)) != std::string::npos; i = e + 1) if (e > i) v.push_back(s.substr(i, e - i));
    return v;
  }
  bool online() const { return app.ai() && app.ai()->http; }

  // done(ok, body): on the UI thread; body = the answer, or what went wrong in plain words
  void call(const std::string& method, const std::string& path, const std::string& body, std::function<void(bool, std::string)> done,
            const char* type = "application/json") {
    if (!online()) { done(false, "This copy of Fortuan cannot go online."); return; }
    ai::HttpRequest r;
    r.method = method;
    r.url = server + path;
    r.body = body;
    r.timeoutS = 15;
    r.headers = {{"Cache-Control", "no-cache"}};
    if (!body.empty()) r.headers.push_back({"Content-Type", type});
    app.ai()->work([http = app.ai()->http.get(), r, done](ai::Jobs::Cancel) -> std::function<void()> {
      const ai::HttpResponse a = http->send(r);
      std::string say = a.body;
      const bool ok = a.status / 100 == 2;
      if (!ok) {
        say = frame::Json::parse(a.body).get("error");
        if (say.empty()) say = a.status ? "It did not arrive. Try again in a moment." : "No connection. Your words are kept.";
      }
      return [ok, say, done] { done(ok, say); };
    });
  }
  void send();
  void arrived();
  void takeBack();
  void vote(const Statement& s, const char* says);
};

// the screenshot, small
class Thumb : public View {
 public:
  explicit Thumb(const SkBitmap& b) : fImage(SkImages::RasterFromBitmap(b)) {
    const float k = std::min(120.f / b.width(), 64.f / b.height());
    width(std::max(12.f, b.width() * k)).height(std::max(12.f, b.height() * k));
    shrink(0);
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRRect r = SkRRect::MakeRectXY(bounds(), 4, 4);
    c->save();
    c->clipRRect(r, true);
    c->drawImageRect(fImage, bounds(), SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
    c->restore();
    SkPaint edge;
    edge.setAntiAlias(true);
    edge.setStyle(SkPaint::kStroke_Style);
    edge.setColor(x.th.line);
    c->drawRRect(r, edge);
  }
  std::string describe() const override { return "Screenshot picture"; }

 private:
  sk_sp<SkImage> fImage;
};

// a tick with its words: a click on the words counts too
class TickLine : public View {
 public:
  TickLine(bool on, const std::string& words, std::function<void(bool)> f) {
    row().alignItems(1).gap(7);
    cursor = Cursor::Point;
    fBox = add<Toggle>(on, std::move(f));
    fBox->shrink(0);
    Label* l = add<Label>(words, 1, Label::Lab);
    l->oneLine();
    l->shrink(1);
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (e.kind != PointerEvent::Down || e.button != 0) return e.kind == PointerEvent::Up;
    fBox->setOn(!fBox->on());
    if (fBox->onChange) fBox->onChange(fBox->on());
    return true;
  }

 private:
  Toggle* fBox;
};

class FeedbackWindow : public Box {
 public:
  static constexpr float kW = 372, kIn = kW - 28;
  explicit FeedbackWindow(std::shared_ptr<Desk> d) : Box(Box::Panel2, kWindowCorner, true), fD(std::move(d)) {
    winId = "help.feedback";
    setGlass("feedback");
    outset = 14;
    width(kW).padding(14).gap(10);
    addFloatPill(this, "Feedback");
    writePage();
  }
  ~FeedbackWindow() override { if (fD->win == this) fD->win = nullptr; }

  void writePage() {
    clearPage();
    View* head = fPage->add<View>();
    head->row().alignItems(1).justify(3).gap(8);
    head->add<Label>("What would you change?", 4, Label::Ink, 600);
    wishButton(head);
    fText = fPage->add<TextArea>(fD->text, "", kIn, 104);
    fText->onChange = [this](const std::string& t) {
      fD->text = t;
      fKeepAt = window()->now() + 0.5;
      wakeAt(fKeepAt);
      sync();
    };
    fText->onSend = [this] { fD->send(); };
    View* chips = fPage->add<View>();
    chips->row().wrap().gap(5);
    for (const Area& a : fD->page.areas) {
      Button* b = chips->add<Button>(a.name, [this, id = a.id] {
        fD->area = fD->area == id ? "" : id;
        fD->guessed = false;
        sync();
        focusText();
      });
      b->quiet = true;
      b->glows = false;
      fChips.push_back({a.id, b});
    }
    // topics of one's own: the last three stay, the plus makes a new one
    for (const std::string& name : fD->ownTopics()) {
      Button* b = chips->add<Button>(name, [this, id = "own:" + name] {
        fD->area = fD->area == id ? "" : id;
        fD->guessed = false;
        sync();
        focusText();
      });
      b->typed();
      b->quiet = true;
      b->glows = false;
      fChips.push_back({"own:" + name, b});
    }
    if (fNaming) {
      fTopic = chips->add<TextField>("", "Your topic", 130);
      fTopic->onEnter = [this](const std::string& t) { later([this, t] { addTopic(t); }); };
    } else {
      Button* plus = chips->add<Button>("+", [this] { later([this] { fNaming = true; writePage(); window()->focus(fTopic); }); });
      plus->quiet = true;
      plus->glows = false;
      plus->tip = "Add your own topic";
    }
    View* pic = fPage->add<View>();
    pic->row().alignItems(1).gap(8);
    if (!fD->shot.empty()) pic->add<Thumb>(fD->shot);
    fShoot = pic->add<Button>(fD->shot.empty() ? "Screenshot" : "New screenshot", [this] { later([this] { shoot(); }); });
    fShoot->tip = "Draw a box around what you mean. Windows of plug-ins are not in it";
    fShoot->quiet = true;
    if (!fD->shot.empty()) {
      fDrop = pic->add<Button>("Remove", [this] { later([this] { fD->shot.reset(); fD->pic.clear(); writePage(); focusText(); }); });
      fDrop->quiet = true;
    }
    auto* who = fPage->add<TextField>(fD->prefs().text("feedback.contact"), "Email or Discord name, if you want an answer", kIn);
    who->onChange = [this](const std::string& t) { fD->prefs().set("feedback.contact", frame::Json(t)); };
    who->onEnter = [this](const std::string&) { fD->send(); };
    View* foot = fPage->add<View>();
    foot->row().alignItems(1).justify(3).gap(10);
    auto* tick = foot->add<TickLine>(!fD->prefs().flag("feedback.noSystem"), "Fortuan " FN_DAW_VERSION ", " + systemLine(fD->app.ui().host()),
                                     [this](bool on) { fD->prefs().set("feedback.noSystem", frame::Json(!on)); focusText(); });
    tick->tip = "Sent along, helps to find a fault. Your song is never sent";
    tick->shrink(1);
    fSend = foot->add<Button>("Send", [this] { fD->send(); });
    fSend->tip = std::string("Send to Fortuan's makers. ") + kSendKeys;
    fSend->shrink(0);
    fSay = fPage->add<Label>("", 1, Label::Custom);
    fSay->colorFn = [](const Theme& t) { return t.warn; };
    sync();
    relayout();
  }

  void thanksPage() {
    clearPage();
    fPage->add<Label>("Thank you. It arrived.", 4, Label::Ink, 600);
    fPage->add<Label>("What most people ask for goes to the top of our list.", 2, Label::Lab)->lines(2);
    fAsk = fPage->add<View>();
    fAsk->gap(8);
    fAsked = 0;
    askNext();
    View* foot = fPage->add<View>();
    foot->row().gap(6);
    auto quiet = [&](const char* name, std::function<void()> f) { Button* b = foot->add<Button>(name, std::move(f)); b->quiet = true; return b; };
    quiet("Write another", [this] { later([this] { writePage(); focusText(); }); });
    fBack = quiet("Take it back", [this] { fD->takeBack(); });
    wishButton(foot);
    fSay = fPage->add<Label>("", 1, Label::Lab);
    fSay->setHidden(true);
    window()->focus(this);
    relayout();
  }

  void sync() {
    if (!fSend) return;
    const bool can = (!trimmed(fD->text).empty() || !fD->pic.empty()) && !fD->busy;
    fShoot->setEnabled(!fD->busy);
    if (fDrop) fDrop->setEnabled(!fD->busy);
    fText->setEnabled(!fD->busy);
    fSend->setEnabled(can);
    fSend->tip = can || fD->busy ? std::string("Send to Fortuan's makers. ") + kSendKeys : std::string("Write something or add picture first");
    fSend->setOn(can);
    fSend->setText(fD->busy ? "Sending" : "Send");
    std::string ask;
    for (auto& [id, b] : fChips) b->setOn(id == fD->area);
    for (const Area& a : fD->page.areas) if (a.id == fD->area && !fD->guessed) ask = a.ask;
    fText->setPlaceholder(fD->src == "app-assistant" ? "Which answer was wrong, and why?" : ask.empty() ? "What is wrong, or missing? Blunt is fine." : ask);
    say(fD->error);
  }
  void say(const std::string& s) {
    if (!fSay || (fSay->text() == s && fSay->hidden() == s.empty())) return;
    fSay->setText(s);
    fSay->setHidden(s.empty());
    relayout();
  }
  void voted() { ++fAsked; askNext(); }
  void takenBack() { fD->last.clear(); fBack->setHidden(true); say("Taken back. Nothing of it is kept."); }
  void focusText() { if (fText && window()) window()->focus(fText); }
  bool writing() const { return fText != nullptr; }

  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (!e.down || e.key != Key::Escape) return false;
    window()->closeLayer(this);
    return true;
  }
  void wake(double t) override {
    if (fKeepAt > 0) {
      if (t >= fKeepAt - 1e-3) { fKeepAt = 0; fD->prefs().set("feedback.draft", frame::Json(fD->text)); }
      else wakeAt(fKeepAt);
    }
    if (!fThen) return;
    auto f = std::move(fThen);
    fThen = nullptr;
    f();
  }
  std::string describe() const override { return "Feedback"; }

 private:
  // the public wish list, in the browser: what others ask for, and a vote for it
  void wishButton(View* into) {
    Button* b = into->add<Button>("Wish list", [this] {
      const std::string url = server + "/wishes";
      if (!fD->app.ui().host().openUrl(url)) say(url);
      focusText();  // the words being written keep the keys
    });
    b->quiet = true;
    b->shrink(0);
    b->tip = "Vote for what comes next. Opens in your browser";
  }
  // one short statement at a time; a click answers and sends it
  void askNext() {
    fAsk->clearChildren();
    const Statement* s = fAsked < 3 ? choose(fD->page, fD->answered(), dice) : nullptr;
    fAsk->setHidden(!s);
    if (s) {
      fAsk->add<Label>("Do you agree? One click sends it.", 1, Label::Mut);
      fAsk->add<Label>(s->text, 3, Label::Ink)->lines(3);
      View* r = fAsk->add<View>();
      r->row().gap(6);
      for (auto& [n, v] : {std::pair{"Agree", "y"}, std::pair{"Disagree", "n"}, std::pair{"Don't mind", "m"}})
        r->add<Button>(n, [this, st = *s, v = v] { fD->vote(st, v); });
    }
    relayout();
  }
  void later(std::function<void()> f) { fThen = std::move(f); wakeAt(window()->now()); }  // never inside a button's own click
  void shoot();
  // a topic the person named: picked at once, and kept for next time
  void addTopic(const std::string& typed) {
    std::string name = trimmed(typed);
    size_t cut = 0, n = 0;  // 20 signs at most, never half of one
    while (cut < name.size() && n < 20) { ++cut; while (cut < name.size() && ((unsigned char)name[cut] & 0xC0) == 0x80) ++cut; ++n; }
    name = trimmed(name.substr(0, cut));
    fNaming = false;
    if (!name.empty()) {
      std::string list = name;
      int kept = 1;
      for (const std::string& t : fD->ownTopics()) if (t != name && kept < 3) { list += "\n" + t; ++kept; }
      fD->prefs().set("feedback.topics", frame::Json(list));
      fD->area = "own:" + name;
      fD->guessed = false;
    }
    writePage();
    focusText();
  }
  void clearPage() {
    fShoot = nullptr; fDrop = nullptr; fTopic = nullptr;
    fText = nullptr; fSend = nullptr; fSay = nullptr; fAsk = nullptr; fBack = nullptr;
    fChips.clear();
    if (fPage) removeChild(fPage);
    fPage = add<View>();
    fPage->gap(10);
  }
  std::shared_ptr<Desk> fD;
  View *fPage = nullptr, *fAsk = nullptr;
  TextArea* fText = nullptr;
  TextField* fTopic = nullptr;
  bool fNaming = false;
  Button *fSend = nullptr, *fBack = nullptr, *fShoot = nullptr, *fDrop = nullptr;
  Label* fSay = nullptr;
  std::vector<std::pair<std::string, Button*>> fChips;
  int fAsked = 0;
  double fKeepAt = 0;  // when the words are written into the settings, so that a restart keeps them
  std::function<void()> fThen;
};

FeedbackWindow* Desk::window() const { return static_cast<FeedbackWindow*>(win); }

void Desk::send() {
  if (busy || (trimmed(text).empty() && pic.empty())) return;
  Answer a;
  a.text = trimmed(text);
  if (a.text.empty()) a.text = "Screenshot";  // the picture says it
  a.area = area;
  a.contact = trimmed(prefs().text("feedback.contact"));
  a.src = src;
  if (!prefs().flag("feedback.noSystem")) { a.ver = FN_DAW_VERSION; a.os = systemLine(app.ui().host()); }
  busy = true;
  error.clear();
  if (win) window()->sync();
  prefs().set("feedback.draft", frame::Json(text));
  call("POST", "/api/answers", bodyOf(a).dump(), [me = shared_from_this()](bool ok, const std::string& got) {
    Desk& d = *me;
    d.busy = false;
    const std::string id = ok ? frame::Json::parse(got).get("id") : "";
    if (id.empty()) {
      d.error = ok ? "It did not arrive. Try again in a moment." : got;
      if (d.win) d.window()->sync();
      else d.app.frame().notices.post("Feedback was not sent. Your words are kept.", 2, frame::Notices::Loud);
      return;
    }
    d.last = id;
    if (d.pic.empty()) { d.arrived(); return; }
    d.busy = true;  // the words are there, now the picture
    d.call("PUT", "/api/answers/" + id + "/picture", d.pic, [me](bool there, const std::string&) {
      me->busy = false;
      if (!there) me->app.frame().notices.post("Your words arrived, screenshot did not", 2, frame::Notices::Loud);
      me->arrived();
    }, "image/jpeg");
  });
}

void Desk::arrived() {
  text.clear();
  shot.reset();
  pic.clear();
  auto self = shared_from_this();
  area.clear();
  guessed = false;
  src = "app";
  prefs().reset("feedback.draft");
  if (!win) { app.frame().notices.post("Feedback arrived. Thank you", 1, frame::Notices::Loud); return; }
  window()->thanksPage();
  // the newest questions, for the next time
  call("GET", "/api/page", "", [self](bool there, const std::string& page) {
    if (there && readPage(page, self->page)) self->prefs().set("feedback.page", frame::Json(page));
  });
}

void Desk::vote(const Statement& s, const char* says) {
  if (busy) return;
  Answer a;
  a.vote = s.id;
  a.says = says;
  busy = true;
  call("POST", "/api/answers", bodyOf(a).dump(), [me = shared_from_this(), id = s.id](bool ok, const std::string& got) {
    me->busy = false;
    if (ok) {
      const std::string was = me->prefs().text("feedback.answered");
      me->prefs().set("feedback.answered", frame::Json(was.empty() ? id : was + " " + id));
    }
    if (!me->win) return;
    if (me->window()->writing()) { me->window()->sync(); return; }
    me->window()->say(ok ? "" : got);
    if (ok) me->window()->voted();
  });
}

void Desk::takeBack() {
  if (busy || last.empty()) return;
  busy = true;
  call("DELETE", "/api/answers/" + last, "", [me = shared_from_this()](bool ok, const std::string& got) {
    me->busy = false;
    if (!me->win) return;
    if (me->window()->writing()) me->window()->sync();
    else if (ok) me->window()->takenBack();
    else me->window()->say(got);
  });
}

void open(const std::shared_ptr<Desk>& d, const std::string& src) {
  Window& W = d->app.ui();
  ArrangeScreen* A = d->app.arrangement();
  d->src = src;
  if (d->win && W.hasLayer(d->win)) {
    if (d->window()->writing()) { d->window()->sync(); d->window()->focusText(); }
    W.raise(d->win);
    return;
  }
  if (d->area.empty() || d->guessed) {  // most likely it is about what is in front of them; one click changes it
    const PianoRoll* r = A ? A->pianoRoll() : nullptr;
    d->area = src != "app" || !A ? "" : r && r->isOpen() ? "notes" : A->mixer() && !A->mixer()->hidden() ? "mixer" : A->mode() == ArrangeScreen::Mode::Live ? "live" : "";
    d->guessed = !d->area.empty();
  }
  auto v = std::make_unique<FeedbackWindow>(d);
  FeedbackWindow* w = v.get();
  d->win = w;
  SkRect r = SkRect::MakeXYWH(W.size().width() - 100, 6, 30, 24);
  if (const BarControl* b = A ? A->findControl("top.feedback") : nullptr; b && !b->view->hidden() && !b->view->winRect().isEmpty()) r = b->view->winRect();
  const bool low = r.centerY() > W.size().height() / 2;  // the bars can stand at the foot
  W.openLayer(std::move(v), {std::clamp(r.right() - FeedbackWindow::kW, 6.f, std::max(6.f, W.size().width() - FeedbackWindow::kW - 6)), low ? r.top() - 330 : r.bottom() + 16}, false, false);
  w->focusText();
}

void FeedbackWindow::shoot() {
  const std::shared_ptr<Desk> d = fD;  // the window goes, or it would be in the picture
  Window* W = window();
  W->closeLayer(this);
  pickScreenshot(*W, [d](SkBitmap b) {
    if (std::string pic = jpegOf(b); !pic.empty()) { d->shot = std::move(b); d->pic = std::move(pic); }
    open(d, d->src);
  });
}
}  // namespace

void sendSearch(AppCore& app, const std::string& words, bool found, std::function<void(bool)> done) {
  if (words.empty() || !app.ai() || !app.ai()->http) { if (done) done(false); return; }
  Answer a;
  a.text = (found ? "No tutorial for: " : "Nothing found for: ") + words;
  a.area = "own:Search";
  a.src = "search";
  a.ver = FN_DAW_VERSION;
  ai::HttpRequest r;
  r.method = "POST";
  r.url = server + "/api/answers";
  r.body = bodyOf(a).dump();
  r.timeoutS = 15;
  r.headers = {{"Content-Type", "application/json"}};
  app.ai()->work([http = app.ai()->http.get(), r, done](ai::Jobs::Cancel) -> std::function<void()> {
    const bool ok = http->send(r).status / 100 == 2;
    return [ok, done] { if (done) done(ok); };
  });
}

void install(AppCore& app) {
  installCrash(app);
  installTrouble(app);
  installUse(app);
  auto desk = std::make_shared<Desk>(app);
  frame::Registry& R = app.frame().cmds;
  auto C = [&](const char* id, const char* title, const char* src, const char* words) {
    frame::CommandDef c;
    c.id = id;
    c.title = title;
    c.group = "Help";
    c.keywords = words;
    c.run = [desk, src = std::string(src)] {
      if (!desk->online() && desk->app.ui().host().openUrl(server)) return;  // a build without a network of its own: the page
      open(desk, src);
    };
    R.add(std::move(c));
  };
  C("help.feedback", "Send feedback…", "app", "tell makers idea wish suggestion criticism opinion contact support missing");
  C("help.report", "Report a problem…", "app", "bug issue fault error crash support help wrong");
  frame::CommandDef f;
  f.id = "help.faults"; f.title = "Last faults…"; f.group = "Help"; f.keywords = "black box crash freeze froze gap dropout plug-in stopped what happened before log";
  f.run = [a = &app] { openFaults(*a); };
  R.add(std::move(f));
  C("assistant.report", "Report an assistant answer…", "app-assistant", "ai inappropriate wrong answer axolotl");
}

}  // namespace fn::feedback
