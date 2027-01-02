// Fortuan Native: see window.h.
#include "community/window.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <map>
#include <vector>

#include "account/client.h"
#include "arrange/arrange.h"
#include "community/client.h"
#include "core/app_core.h"
#include "core/safe_text.h"
#include "core/ui/menu_icons.h"
#include "core/ui/text_area.h"
#include "core/ui/theme.h"
#include "core/ui/win_tab.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

namespace fn::community {
namespace {
using namespace fn::ui;
using frame::Json;

constexpr float kW = 560, kIn = kW - 28;
constexpr double kAgain = 120, kRetry = 15;  // s: what is on screen is asked anew; after no connection

// the rooms and the kinds of shared things, with the website's colours (shell.js)
struct Place {
  const char *id, *name, *glyph;
  SkColor col;
};
const Place kPlaces[] = {
    {"how", "How Do I\xE2\x80\xA6?", "info", 0xff4c8dff},           // colour: the rooms' own, as on the website
    {"feedback", "Feedback", "eye", 0xffe8af56},                    // colour: the rooms' own, as on the website
    {"together", "Collaborate", "plus", 0xff79c65a},                // colour: the rooms' own, as on the website
    {"sounds", "Sounds and Presets", "wave", 0xff3fc5b4},           // colour: the rooms' own, as on the website
    {"music", "Music", "note", 0xffb18cff},                         // colour: the rooms' own, as on the website
};
const Place& placeOf(const std::string& id) {
  for (const Place& p : kPlaces) if (id == p.id) return p;
  return kPlaces[0];
}
struct Kind { const char* name; SkColor col; };
Kind kindOf(const std::string& file, bool preview) {
  const auto ends = [&](const char* e) { return file.size() > std::string(e).size() && file.compare(file.size() - std::string(e).size(), std::string::npos, e) == 0; };
  if (ends(".421") || (file.empty() && !preview)) return {"Song", 0xffe8af56};  // colour: a kind, as on the website
  if (preview || isAudio(file)) return {"Sound", 0xff3fc5b4};                   // colour: a kind, as on the website
  if (ends(".mid")) return {"MIDI", 0xff79c65a};                                // colour: a kind, as on the website
  return {"Preset", 0xffb18cff};                                                // colour: a kind, as on the website
}

std::string when(double ms) {
  const std::time_t t = (std::time_t)(ms / 1000), now = std::time(nullptr);
  std::tm a{}, b{};
#ifdef _WIN32
  localtime_s(&a, &t);
  localtime_s(&b, &now);
#else
  localtime_r(&t, &a);
  localtime_r(&now, &b);
#endif
  char s[32] = {0};
  if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) std::strftime(s, sizeof s, "%H:%M", &a);
  else std::strftime(s, sizeof s, a.tm_year == b.tm_year ? "%d %b" : "%d %b %Y", &a);
  return s;
}
std::string sizeText(double n) {
  char s[32];
  if (n < 1e6) std::snprintf(s, sizeof s, "%d KB", std::max(1, (int)std::lround(n / 1e3)));
  else std::snprintf(s, sizeof s, "%.1f MB", n / 1e6);
  return s;
}
const Json* listOf(const Json& body, const char* k) {
  const Json* a = body.find(k);
  return a && a->type == Json::Arr ? a : nullptr;
}
std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(" \n\t");
  return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \n\t") - a + 1);
}

// what others wrote: cleaned, and never run through the app's translations. Whole up to 20000 bytes: the server lets a text be
// 5000 characters, at most 3 bytes each
Label* theirs(View* into, const std::string& text, int size, Label::Role role, int weight = 400, int lines = 0) {
  Label* l = into->add<Label>(utf8::cut(clean(text, lines == 0), 20000), size, role, weight);
  l->typed();
  if (lines) l->lines(lines);
  return l;
}

// a card with its colour down the left side; with onClick it is pressed as a whole
class Card : public View {
 public:
  Card(SkColor col, std::function<void()> click = {}, std::string says = {}) : fCol(col), fClick(std::move(click)), fSays(std::move(says)) {
    padding(10, 8).gap(4);
    shrink(0);
    if (fClick) cursor = Cursor::Point;
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(fClick && hovered() ? quietFace(x.th, true) : x.th.panel);
    const SkRect r = bounds();
    c->drawRRect(SkRRect::MakeRectXY(r, x.th.radius, x.th.radius), p);
    p.setColor(fCol);
    c->drawRect(SkRect::MakeXYWH(r.left(), r.top(), 3, r.height()), p);
  }
  bool pointer(const PointerEvent& e, SkPoint) override {
    if (!fClick || e.button != 0) return false;
    if (e.kind == PointerEvent::Up && hovered()) fClick();
    return e.kind == PointerEvent::Down || e.kind == PointerEvent::Up;
  }
  void hoverChanged() override { invalidate(); }
  std::string describe() const override { return fSays; }

 private:
  SkColor fCol;
  std::function<void()> fClick;
  std::string fSays;
};

// one place of the five: its picture and name, a short line in its colour under it while it is the one
class PlaceTab : public Button {
 public:
  PlaceTab(const Place& p, std::function<void()> f) : Button(p.name, std::move(f)), fP(p) {
    quiet = true;
    glows = false;
    padding(0, 0);
    label()->setHidden(true);
    height(40).grow(std::string(p.name).size() > 12 ? 1.6f : 1.f).shrink(1);  // the long name gets the room it needs
  }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect r = bounds();
    SkPaint p;
    p.setAntiAlias(true);
    if (on() || hovered()) {
      p.setColor(quietFace(x.th, !on()));
      c->drawRRect(SkRRect::MakeRectXY(r, x.th.radius, x.th.radius), p);
    }
    if (const Glyph g = glyphNamed(fP.glyph)) drawGlyph(c, g, {r.centerX(), r.top() + 13}, on() ? fP.col : mix(fP.col, x.th.lab, 0.55f), 15);
    TextStyle st;
    st.size = x.th.fs1;
    st.color = on() ? x.th.ink : x.th.lab;
    st.maxLines = 1;
    st.align = 1;
    auto t = x.text.layout(fP.name, st, r.width() - 4);
    t->paint(c, r.left() + 2, r.top() + 22);
    p.setColor(fP.col);
    const float w = on() ? r.width() - 16 : 10;
    c->drawRect(SkRect::MakeXYWH(r.centerX() - w / 2, r.bottom() - 2, w, 2), p);
  }
  std::string describe() const override { return fP.name; }

 private:
  const Place& fP;
};

// the shape of a shared sound, filled, as the sharer's computer drew it
class Wave : public View {
 public:
  Wave(std::vector<std::pair<float, float>> w, SkColor col) : fW(std::move(w)), fCol(col) { height(36).shrink(0); }
  void paint(SkCanvas* c, const Ctx& x) override {
    const SkRect r = bounds();
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(x.th.well);
    c->drawRect(r, p);
    if (fW.size() < 2) return;
    const float mid = r.centerY(), half = r.height() / 2 - 1, step = r.width() / (float)(fW.size() - 1);
    SkPathBuilder path;
    for (size_t i = 0; i < fW.size(); ++i) {
      const SkPoint at{r.left() + i * step, mid - std::max(0.03f, fW[i].first) * half};
      if (i) path.lineTo(at);
      else path.moveTo(at);
    }
    for (size_t i = fW.size(); i-- > 0;) path.lineTo(r.left() + i * step, mid - std::min(-0.03f, fW[i].second) * half);
    path.close();
    p.setColor(fCol);
    c->drawPath(path.detach(), p);
  }
  std::string describe() const override { return "wave"; }

 private:
  std::vector<std::pair<float, float>> fW;
  SkColor fCol;
};

class CommunityWindow;
// what stays while the window is closed: where one was, and what was being written
struct Desk : std::enable_shared_from_this<Desk> {
  Desk(AppCore& a, std::shared_ptr<account::Client> acc) : app(a), account(std::move(acc)) {
    Setup s;
    s.http = [] { return ai::makePlatformHttp(); };
    s.keys = [acc = account] { return acc ? acc->keys() : std::shared_ptr<ai::KeyStore>(); };  // the account's key
    s.server = fn::account::serverAddress();
    s.wake = [&a] { a.host().wakeFromThread(); };
    s.signedOut = [acc = account] { if (acc) acc->look(); };
    client = std::make_unique<Client>(std::move(s));
  }
  AppCore& app;
  std::shared_ptr<account::Client> account;
  std::string place = "how", thread;               // thread: the post that is open
  std::string title, text;                         // a new post
  std::string replyTo, reply;
  std::string shareTitle, shareAbout, shareLink, sharePath;
  std::string say;                                 // one line about the last thing done
  std::string who;                                 // whose things are kept
  bool busy = false;
  std::map<std::string, std::string> got;          // item id -> the file on this computer
  View* win = nullptr;
  std::unique_ptr<Client> client;                  // last: its workers end first
  CommunityWindow* window() const;
};

class CommunityWindow : public Box {
 public:
  enum Mode { Browse, Compose, Sharing };
  CommunityWindow(std::shared_ptr<Desk> d, float h) : Box(Box::Panel2, kWindowCorner, true), fD(std::move(d)) {
    winId = "community.open";
    setGlass("community");
    outset = 14;
    width(kW).height(h).padding(14).gap(8);
    addFloatPill(this, "Community");
    fTabs = add<View>();
    fTabs->row().gap(4).alignItems(1);
    fTabs->shrink(0);
    for (const Place& p : kPlaces) fTabButtons.push_back({p.id, fTabs->add<PlaceTab>(p, [this, id = std::string(p.id)] { later([this, id] { go(id, ""); }); })});
    fScroll = add<ScrollView>();
    fScroll->grow(1).shrink(1);
    fScroll->content()->gap(6);
    fSay = add<Label>("", 1, Label::Custom);
    fSay->colorFn = [](const Theme& t) { return t.warn; };
    fSay->lines(2);
    fSay->shrink(0);
    fFoot = add<View>();
    fFoot->gap(6);
    fFoot->shrink(0);
    fD->say.clear();  // drawn at the first frame, once it stands in the app's window (open)
  }
  ~CommunityWindow() override {
    hush();
    if (fD->win == this) fD->win = nullptr;
  }

  // something changed somewhere: drawn again at the next frame, never inside a click
  void soon() { fDirty = true; if (window()) wakeAt(window()->now()); }

  void wake(double now) override {
    if (auto f = std::move(fThen)) {
      fThen = nullptr;
      f();
      fDirty = true;
    }
    if (!fPlaying.empty() && fD->app.arrangement()->engine().soundingPreview() != fSound) {
      fPlaying.clear();
      fDirty = true;
    }
    if (fNext > 0 && now >= fNext - 1e-3) fDirty = true;
    if (fDirty) render();
    schedule(now);
  }
  bool canFocus() const override { return true; }
  bool key(const KeyEvent& e) override {
    if (!e.down || e.key != Key::Escape) return false;
    if (fMode != Browse || !fD->thread.empty()) later([this] { back(); });  // one step back first
    else window()->closeLayer(this);
    return true;
  }
  std::string describe() const override { return "Community"; }

 private:
  void later(std::function<void()> f) { fThen = std::move(f); wakeAt(window()->now()); }
  double now() const { return window() ? window()->now() : 0; }
  void schedule(double t) {
    if (!window()) return;
    if (!fPlaying.empty()) wakeAt(t + 0.25);
    else if (fNext > 0) wakeAt(std::max(fNext, t + 1));
  }
  void say(const std::string& s) {
    fD->say = s;
    soon();
  }
  void hush() {
    if (fPlaying.empty()) return;
    fPlaying.clear();
    if (auto* A = fD->app.arrangement(); A && A->engine().soundingPreview() == fSound) A->engine().previewStop();
  }
  void go(const std::string& place, const std::string& thread) {
    hush();
    fD->place = place;
    fD->thread = thread;
    fD->say.clear();
    fMode = Browse;
    fShown.clear();
  }
  void back() {
    if (fMode != Browse) fMode = Browse;
    else fD->thread.clear();
    fD->say.clear();
    fShown.clear();
  }

  std::string pageKey() const {
    if (!fD->thread.empty()) return "post?id=" + fD->thread;
    if (fD->place == "music") return "music";
    return "posts?room=" + fD->place;
  }

  // ---------------------------------------------------------------- drawing it
  void render() {
    fDirty = false;
    fNext = 0;
    account::Client* a = fD->account.get();
    const bool in = a && a->state() == account::Client::In;
    const std::string who = in ? a->email() : "";
    if (who != fD->who) {  // another account, or none: nothing of the one before is shown
      fD->who = who;
      fD->client->forget();
      fD->got.clear();
    }
    const Client::Page* page = nullptr;
    if (in && fMode == Browse) {
      fD->client->want("rooms", now(), 3600);  // who one is there, for the "…" menus
      page = &fD->client->want(pageKey(), now(), kAgain - 1);
    }
    for (auto& [id, b] : fTabButtons) b->setOn(id == fD->place);
    // what stands in the window now; where only the data changed, the writing fields are left alone
    std::string shape = !in ? "out" : fMode == Compose ? "compose" : fMode == Sharing ? "share " + fD->sharePath : "browse " + pageKey();
    if (page && page->trouble == Trouble::Closed) shape = "closed";
    else if (page && page->trouble == Trouble::NotThere) shape = "none";
    else if (page && page->trouble == Trouble::SignedOut) shape = "out";
    const bool form = fMode != Browse;
    const bool fresh = shape != fShown;
    fTabs->setHidden(shape == "out" || shape == "closed" || shape == "none" || form);
    if (fresh) {
      fShown = shape;
      fBody = "";
      fReply = nullptr;
      fGo = nullptr;
      fTitle = nullptr;
      fText = nullptr;
      fFoot->clearChildren();
      fScroll->content()->clearChildren();
      fScroll->scrollTo(0);
    }
    if (shape == "out") {
      if (fresh) gate("Sign in to open Community", "Same account as on the website. No password.", "Account\xE2\x80\xA6", [this] { fD->app.frame().cmds.run("settings.account"); });
    } else if (shape == "closed") {
      if (fresh) gate("Community opens later", "It is for invited people now.", "", {});
      fNext = now() + kAgain;
    } else if (shape == "none") {
      if (fresh) gate("Community is not online yet", "Window tries again by itself.", "", {});
      fNext = now() + kRetry;
    } else if (fMode == Compose) {
      if (fresh) compose();
    } else if (fMode == Sharing) {
      if (fresh) sharing();
    } else {
      browse(*page, fresh);
      fNext = now() + (page->trouble == Trouble::Away ? kRetry : kAgain);
    }
    if (fGo) {
      fGo->setEnabled(!fD->busy);
      fGo->setText(fD->busy ? "Sending" : fGoText);
    }
    fSay->setText(fD->say);
    fSay->setHidden(fD->say.empty());
    relayout();
    schedule(now());
  }

  void gate(const std::string& head, const std::string& line, const std::string& button, std::function<void()> f) {
    View* c = fScroll->content();
    c->add<Label>(head, 4, Label::Ink, 600);
    c->add<Label>(line, 2, Label::Lab)->lines(3);
    if (!button.empty()) {
      View* r = c->add<View>();
      r->row();
      r->add<Button>(button, std::move(f))->setOn(true);
    }
  }

  View* footRow() {
    View* r = fFoot->add<View>();
    r->row().gap(6).alignItems(1);
    return r;
  }

  void browse(const Client::Page& p, bool fresh) {
    if (fresh) {
      View* r = footRow();
      if (!fD->thread.empty()) {
        r->alignItems(2);
        r->add<Button>("Back", [this] { later([this] { back(); }); });
        if (fD->replyTo != fD->thread) { fD->replyTo = fD->thread; fD->reply.clear(); }
        fReply = r->add<TextArea>(fD->reply, "Your reply", kIn - 150, 54);
        fReply->onChange = [this](const std::string& t) { fD->reply = t; };
        fReply->onSend = [this] { later([this] { sendReply(); }); };
        fGoText = "Reply";
        fGo = r->add<Button>(fGoText, [this] { later([this] { sendReply(); }); });
      } else {
        r->justify(3);
        r->add<Button>("Refresh", [this] { later([this] { fD->client->want(pageKey(), now(), 0); fD->say.clear(); }); });
        if (fD->place == "music") r->add<Button>("Share a File\xE2\x80\xA6", [this] { later([this] { fMode = Sharing; fD->say.clear(); }); })->setOn(true);
        else r->add<Button>("New Post", [this] { later([this] { fMode = Compose; fD->say.clear(); }); })->setOn(true);
      }
    }
    // the list, only when it is another one: a button under the pointer stays where it is
    std::string body = p.have ? p.body.dump() : p.loading ? "loading" : "none";
    body += p.trouble == Trouble::Away ? "|away|" : "|";
    body += fPlaying + "|";
    for (auto& [id, path] : fD->got) body += id + ",";
    if (body == fBody) return;
    fBody = body;
    View* c = fScroll->content();
    c->clearChildren();
    if (p.trouble == Trouble::Away) c->add<Label>(p.have ? "No connection. Showing what came before." : "No connection. Trying again by itself.", 2, Label::Lab)->lines(2);
    if (!p.have) {
      if (p.loading) c->add<Label>("Loading", 2, Label::Mut);
      return;
    }
    if (!fD->thread.empty()) thread(c, p.body);
    else if (fD->place == "music") music(c, p.body);
    else posts(c, p.body);
  }

  void posts(View* c, const Json& body) {
    const Json* list = listOf(body, "posts");
    const Place& room = placeOf(fD->place);
    if (!list || list->a.empty()) { c->add<Label>("Nothing here yet. Write the first post.", 2, Label::Mut)->lines(2); return; }
    for (const Json& x : list->a) {
      const std::string id = x.get("id"), head = clean(x.get("title"));
      if (!goodId(id)) continue;
      Card* card = c->add<Card>(room.col, [this, id] { later([this, id] { go(fD->place, id); }); }, head);
      theirs(card, head, 3, Label::Ink, 600, 2);
      const int n = (int)x.getNum("replies");
      theirs(card, x.get("name") + "  \xC2\xB7  " + std::to_string(n) + (n == 1 ? " reply" : " replies") + "  \xC2\xB7  " + when(x.getNum("last")), 1, Label::Mut, 400, 1);
    }
  }

  // who wrote it and when; "…" holds what one can do about it
  void byLine(View* card, const Json& x, const char* kind) {
    View* r = card->add<View>();
    r->row().gap(8).alignItems(1).justify(3);
    Label* l = theirs(r, x.get("name") + "  \xC2\xB7  " + when(x.getNum("at")), 1, Label::Mut, 400, 1);
    l->shrink(1);
    dots(r, x, kind);
  }
  void dots(View* row, const Json& x, const char* kind) {
    Button* b = row->add<Button>("\xE2\x80\xA6");
    b->quiet = true;
    b->glows = false;
    b->menuMark = false;
    b->tip = "Delete, report or block";
    b->onClick = [this, b, id = x.get("id"), author = x.get("author"), k = std::string(kind)] {
      const SkRect r = b->winRect();
      openMenu(*window(), menuFor(k, id, author), {r.left(), r.bottom() + 2}, this);
    };
  }
  std::vector<ui::MenuItem> menuFor(const std::string& kind, const std::string& id, const std::string& author) {
    const Client::Page& rooms = fD->client->want("rooms", now(), 3600);
    const std::string me = rooms.have ? rooms.body.get("me") : "";
    const Json* owner = rooms.have ? rooms.body.find("owner") : nullptr;
    const bool mine = !me.empty() && me == author, boss = owner && owner->boolean();
    std::vector<ui::MenuItem> m;
    if (mine || boss || me.empty()) {  // an older server does not say who one is: it refuses what is not one's own
      ui::MenuItem del;
      del.label = "Delete";
      del.danger = true;
      ui::MenuItem yes;
      yes.label = "Delete for Good";
      yes.danger = true;
      yes.run = [this, kind, id] { write("remove", {{"kind", kind}, {"id", id}}, "Deleted", kind == "post"); };
      del.kids.push_back(std::move(yes));
      m.push_back(std::move(del));
    }
    if (!mine) {
      ui::MenuItem rep;
      rep.label = "Report";
      rep.run = [this, kind, id] { write("report", {{"kind", kind}, {"id", id}}, "Reported. Thank you", false); };
      m.push_back(std::move(rep));
      ui::MenuItem block;
      block.label = "Block This Person";
      block.run = [this, author] { write("block", {{"who", author}}, "Blocked. Undo on their page on website", true); };
      m.push_back(std::move(block));
    }
    return m;
  }
  void write(const std::string& what, std::vector<std::pair<std::string, std::string>> fields, const std::string& done, bool leave) {
    Json b = Json::object();
    for (auto& [k, v] : fields) b.set(k, Json(v));
    std::weak_ptr<Desk> d = fD;
    fD->client->send(what, b, [d, done, leave](const std::string& said, const Json&) {
      auto desk = d.lock();
      if (!desk) return;
      desk->say = said.empty() ? done : said;
      if (said.empty() && leave) desk->thread.clear();
      refresh(*desk);
    });
  }
  static void refresh(Desk& d);

  void thread(View* c, const Json& body) {
    const Json* post = body.find("post");
    if (!post) { c->add<Label>("This post is gone", 2, Label::Mut); return; }
    const SkColor col = placeOf(post->get("room")).col;
    Card* first = c->add<Card>(col);
    theirs(first, post->get("title"), 4, Label::Ink, 600, 3);
    byLine(first, *post, "post");
    theirs(first, post->get("body"), 2, Label::Ink);
    if (const Json* list = listOf(body, "replies"))
      for (const Json& x : list->a) {
        Card* r = c->add<Card>(mix(col, pageTheme().line, 0.35f));
        byLine(r, x, "reply");
        theirs(r, x.get("body"), 2, Label::Ink);
      }
  }

  void music(View* c, const Json& body) {
    const Json* list = listOf(body, "items");
    if (!list || list->a.empty()) { c->add<Label>("Nothing shared yet. Share the first sound.", 2, Label::Mut)->lines(2); return; }
    for (const Json& x : list->a) item(c, x);
    if (list->a.size() >= 24) c->add<Label>("Older ones are on website", 1, Label::Mut);
  }
  void item(View* c, const Json& x) {
    const std::string id = x.get("id"), file = safeFile(x.get("file")), link = safeLink(x.get("link"));
    if (!goodId(id)) return;
    const bool preview = x.getNum("preview") > 0;
    const Kind k = kindOf(file, preview);
    Card* card = c->add<Card>(k.col);
    theirs(card, x.get("title"), 3, Label::Ink, 600, 2);
    View* meta = card->add<View>();
    meta->row().gap(8).alignItems(1);
    Label* kind = meta->add<Label>(k.name, 1, Label::Custom, 600);
    kind->colorFn = [col = k.col](const Theme&) { return col; };
    kind->refresh();
    Label* by = theirs(meta, x.get("name") + "  \xC2\xB7  " + when(x.getNum("at")), 1, Label::Mut, 400, 1);
    by->shrink(1);
    by->grow(1);
    dots(meta, x, "file");
    if (!x.get("about").empty()) theirs(card, x.get("about"), 2, Label::Lab);
    if (auto w = waveOf(x.get("peaks")); !w.empty()) card->add<Wave>(std::move(w), k.col);
    View* r = card->add<View>();
    r->row().wrap().gap(6).alignItems(1);
    if (preview) {
      Button* b = r->add<Button>(fPlaying == id ? "Stop" : "Play 15 s", [this, id] { later([this, id] { play(id); }); });
      b->setOn(fPlaying == id);
    }
    if (!file.empty()) {
      const auto got = fD->got.find(id);
      if (got == fD->got.end()) {
        r->add<Button>("Download", [this, id, file] { later([this, id, file] { fetch(id, file, false); }); })->tip = "Into your Fortuan folder, under Community";
      } else {
        r->add<Button>("Open Folder", [this] { later([this] { openFolder(); }); });
      }
      if (isAudio(file)) r->add<Button>("Add to Track", [this, id, file] { later([this, id, file] { fetch(id, file, true); }); })->tip = "On selected track, at playhead";
      r->add<Label>(file + "  \xC2\xB7  " + sizeText(x.getNum("size")), 1, Label::Mut)->typed().oneLine().shrink(1);
    }
    if (!link.empty()) {
      Button* b = r->add<Button>("Their Cloud", [this, link] {
        if (!fD->app.host().openUrl(link)) say(link);
      });
      b->tip = "Opens " + linkHost(link) + " in your browser";
    }
  }

  // ---------------------------------------------------------------- hearing and fetching
  void play(const std::string& id) {
    const bool was = fPlaying == id;
    hush();
    if (was) return;
    std::weak_ptr<Desk> d = fD;
    fD->client->preview(id, [d, id](std::shared_ptr<const Sound> s, const std::string& said) {
      auto desk = d.lock();
      if (!desk || !desk->win) return;  // closed meanwhile: nothing starts to sound
      desk->window()->heard(id, s, said);
    });
  }
 public:
  void heard(const std::string& id, const std::shared_ptr<const Sound>& s, const std::string& said) {
    if (!s) { say(said); return; }
    song::Engine& e = fD->app.arrangement()->engine();
    e.previewStop();
    e.preview(s->L, s->R, s->rate);
    fPlaying = id;
    fSound = e.soundingPreview();
    soon();
  }
  void fetched(const std::string& id, const std::string& path, const std::string& said, bool add) {
    if (path.empty()) { say(said); return; }
    fD->got[id] = path;
    if (add) {
      ArrangeScreen* A = fD->app.arrangement();
      if (!A->song()) say("Open a song first. File is in your Community folder");
      else if (fD->app.placeSound(path, A->selTrack, A->cursor())) say("On your track");
      else say("That sound could not be read");
    } else {
      say("Saved in your Community folder");
    }
  }

 private:
  std::string folder() const { return fD->app.host().libraryDir() + "/Community"; }
  void openFolder() {
    if (!fD->app.host().openFile(folder())) say(folder());
  }
  void fetch(const std::string& id, const std::string& file, bool add) {
    say("Fetching");
    std::weak_ptr<Desk> d = fD;
    fD->client->fetch(id, file, folder(), [d, id, add](const std::string& path, const std::string& said) {
      auto desk = d.lock();
      if (!desk) return;
      if (!path.empty()) desk->got[id] = path;
      if (desk->win) desk->window()->fetched(id, path, said, add);
    });
  }

  // ---------------------------------------------------------------- writing
  void compose() {
    View* c = fScroll->content();
    const Place& room = placeOf(fD->place);
    Label* h = c->add<Label>(std::string("New post in ") + room.name, 4, Label::Ink, 600);
    h->lines(2);
    TextField* title = fTitle = c->add<TextField>(fD->title, "Title", kIn - 12);
    title->onChange = [this](const std::string& t) { fD->title = t; };
    TextArea* text = fText = c->add<TextArea>(fD->text, "Text", kIn - 12, 200, 5000);
    text->onChange = [this](const std::string& t) { fD->text = t; };
    text->onSend = [this] { later([this] { sendPost(); }); };
    View* r = footRow();
    r->justify(3);
    r->add<Button>("Cancel", [this] { later([this] { back(); }); });
    fGoText = "Post";
    fGo = r->add<Button>(fGoText, [this] { later([this] { sendPost(); }); });
    fGo->setOn(true);
    window()->focus(title);
  }
  void sendPost() {
    if (fD->busy) return;
    if (trimmed(fD->title).empty()) { say("Write a title first"); window()->focus(fTitle); return; }
    if (trimmed(fD->text).empty()) { say("Write the text first"); window()->focus(fText); return; }
    Json b = Json::object();
    b.set("room", Json(fD->place));
    b.set("title", Json(trimmed(fD->title)));
    b.set("body", Json(trimmed(fD->text)));
    fD->busy = true;
    std::weak_ptr<Desk> d = fD;
    fD->client->send("post", b, [d](const std::string& said, const Json& got) {
      auto desk = d.lock();
      if (!desk) return;
      desk->busy = false;
      desk->say = said;
      if (said.empty()) {
        desk->title.clear();
        desk->text.clear();
        if (goodId(got.get("id"))) desk->thread = got.get("id");
        if (desk->win) desk->window()->fMode = Browse;
      }
      refresh(*desk);
    });
  }
  void sendReply() {
    if (fD->busy) return;
    if (trimmed(fD->reply).empty()) { say("Write your reply first"); window()->focus(fReply); return; }
    Json b = Json::object();
    b.set("post", Json(fD->thread));
    b.set("body", Json(trimmed(fD->reply)));
    fD->busy = true;
    std::weak_ptr<Desk> d = fD;
    fD->client->send("reply", b, [d](const std::string& said, const Json&) {
      auto desk = d.lock();
      if (!desk) return;
      desk->busy = false;
      desk->say = said;
      if (said.empty()) {
        desk->reply.clear();
        if (desk->win) desk->window()->fShown.clear();
      }
      refresh(*desk);
    });
  }

  void sharing() {
    View* c = fScroll->content();
    c->add<Label>("Share a file", 4, Label::Ink, 600);
    View* f = c->add<View>();
    f->row().wrap().gap(6).alignItems(1);
    f->add<Button>("Choose File\xE2\x80\xA6", [this] { chooseFile(); });
    if (fD->app.arrangement()->song() && !fD->app.frame().session.project.empty())
      f->add<Button>("This Song", [this] { later([this] { take(fD->app.frame().session.project); }); })->tip = "As it was last saved";
    const std::string name = fD->sharePath.empty() ? "" : std::filesystem::path(std::u8string(fD->sharePath.begin(), fD->sharePath.end())).filename().string();
    if (name.empty()) f->add<Label>("Song, sound, MIDI or preset. Or only a link", 1, Label::Mut)->oneLine().shrink(1);
    else theirs(f, name, 2, Label::Ink, 600, 1)->shrink(1);
    TextField* title = fTitle = c->add<TextField>(fD->shareTitle, "Title", kIn - 12);
    title->onChange = [this](const std::string& t) { fD->shareTitle = t; };
    TextArea* about = c->add<TextArea>(fD->shareAbout, "About it", kIn - 12, 80, 1000);
    about->onChange = [this](const std::string& t) { fD->shareAbout = t; };
    TextField* link = c->add<TextField>(fD->shareLink, "Link in your own cloud: https://", kIn - 12);
    link->onChange = [this](const std::string& t) { fD->shareLink = t; };
    c->add<Label>("Shows on your artist page, which everyone sees unless you change that on website.", 1, Label::Ink)->lines(2);
    c->add<Label>("Kept online up to 2 MB. Bigger sounds get a 15 second preview, made on your computer; full file stays with you. Share only what is yours to share.", 1, Label::Mut)->lines(3);
    View* r = footRow();
    r->justify(3);
    r->add<Button>("Cancel", [this] { later([this] { back(); }); });
    fGoText = "Share";
    fGo = r->add<Button>(fGoText, [this] { later([this] { sendShare(); }); });
    fGo->setOn(true);
  }
  void chooseFile() {
    std::weak_ptr<Desk> d = fD;
    fD->app.host().openFileDialog([d](std::vector<std::string> paths) {
      auto desk = d.lock();
      if (!desk || !desk->win || paths.empty()) return;
      desk->window()->take(paths.front());
      desk->window()->soon();
    });
  }
 public:
  void take(const std::string& path) {
    fD->sharePath = path;
    fD->say.clear();
    if (trimmed(fD->shareTitle).empty()) {
      const auto stem = std::filesystem::path(std::u8string(path.begin(), path.end())).stem().u8string();
      fD->shareTitle = utf8::cut(std::string(stem.begin(), stem.end()), 120);
    }
    fShown.clear();
  }

 private:
  void sendShare() {
    if (fD->busy) return;
    if (trimmed(fD->shareTitle).empty()) { say("Write a title first"); window()->focus(fTitle); return; }
    if (fD->sharePath.empty() && trimmed(fD->shareLink).empty()) { say("Choose a file or add a link first"); return; }
    fD->busy = true;
    say("Sharing");
    std::weak_ptr<Desk> d = fD;
    fD->client->share({trimmed(fD->shareTitle), trimmed(fD->shareAbout), trimmed(fD->shareLink), fD->sharePath}, [d](const std::string& said, const Json&) {
      auto desk = d.lock();
      if (!desk) return;
      desk->busy = false;
      desk->say = said.empty() ? "Shared" : said;
      if (said.empty()) {
        desk->shareTitle.clear();
        desk->shareAbout.clear();
        desk->shareLink.clear();
        desk->sharePath.clear();
        if (desk->win) desk->window()->fMode = Browse;
      }
      refresh(*desk);
    });
  }

  std::shared_ptr<Desk> fD;
  Mode fMode = Browse;
  std::string fShown, fBody, fPlaying, fGoText;
  int fSound = -1;
  bool fDirty = false;
  double fNext = 0;
  View *fTabs = nullptr, *fFoot = nullptr;
  ScrollView* fScroll = nullptr;
  Label* fSay = nullptr;
  Button* fGo = nullptr;
  TextArea *fReply = nullptr, *fText = nullptr;
  TextField* fTitle = nullptr;
  std::vector<std::pair<std::string, PlaceTab*>> fTabButtons;
  std::function<void()> fThen;
};

CommunityWindow* Desk::window() const { return static_cast<CommunityWindow*>(win); }
void CommunityWindow::refresh(Desk& d) {
  if (d.win) d.window()->soon();
}

void open(const std::shared_ptr<Desk>& d) {
  Window& W = d->app.ui();
  if (d->win && W.hasLayer(d->win)) {
    d->window()->soon();
    W.raise(d->win);
    return;
  }
  const SkSize s = W.size();
  const float h = std::clamp(s.height() - 110, 320.f, 680.f);
  auto v = std::make_unique<CommunityWindow>(d, h);
  CommunityWindow* w = v.get();
  d->win = w;
  W.openLayer(std::move(v), {std::max(6.f, (s.width() - kW) / 2), std::max(6.f, (s.height() - h) / 2)}, false, false);
  W.focus(w);
  w->soon();
}
}  // namespace

std::function<void()> install(AppCore& app, std::shared_ptr<account::Client> account) {
  auto desk = std::make_shared<Desk>(app, account);
  std::weak_ptr<Desk> weak = desk;
  desk->client->changed = [weak] { if (auto d = weak.lock(); d && d->win) d->window()->soon(); };
  if (account) account->watch[account->watchId()] = [weak] { if (auto d = weak.lock(); d && d->win) d->window()->soon(); };
  frame::CommandDef c;
  c.id = "community.open";
  c.title = "Community\xE2\x80\xA6";
  c.group = "File";
  c.keywords = "forum share music sounds presets posts social feedback collaborate";
  c.run = [desk] { open(desk); };
  app.frame().cmds.add(std::move(c));
  return [weak] { if (auto d = weak.lock()) d->client->pump(); };
}

}  // namespace fn::community
