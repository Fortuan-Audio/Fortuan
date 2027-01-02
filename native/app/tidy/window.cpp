// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the Clean Up Project window (File > Clean Up Project…) and what its buttons do (docs/native-ui/tidy.md).
// The plan is shown before anything changes; after Clean Up the song is rendered as it was and as it is, and the step is taken
// back when the two differ. Listening runs only while the song is stopped. Drawn on change only.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "ai/ai.h"
#include "ai/audio.h"
#include "ai/measure.h"
#include "arrange/arrange.h"
#include "core/app_core.h"
#include "frame/frame.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "tidy/tidy.h"
#include "tidy/window.h"

namespace fn::tidy {
using namespace fn::ui;
using fm::Value;

namespace {
constexpr float kWide = 520;
constexpr double kSame = -80;  // dBFS: a difference under this is the same sound
const char* const kRoles[] = {"kick", "snare", "hats", "perc", "drums", "sub", "bass", "chords", "keys", "lead", "pluck", "pad", "vocal", "fx"};

double lastBeat(const Value& song) {
  double end = 0;
  const Value T = song.get("tracks");
  for (size_t i = 0; i < T.size(); ++i) {
    const Value C = T.at(i).get("clips");
    for (size_t k = 0; k < C.size(); ++k) end = std::max(end, C.at(k).get("start").num() + C.at(k).get("len").num());
  }
  return end;
}
// the loudest difference of two renders, dBFS
double difference(const ai::Audio& a, const ai::Audio& b) {
  double peak = 0;
  const size_t n = std::max(a.frames(), b.frames());
  for (size_t c = 0; c < 2; ++c) {
    const float* x = !a.frames() ? nullptr : c ? a.R() : a.L();
    const float* y = !b.frames() ? nullptr : c ? b.R() : b.L();
    for (size_t i = 0; i < n; ++i) peak = std::max(peak, std::abs((double)((i < a.frames() ? x[i] : 0.f) - (i < b.frames() ? y[i] : 0.f))));
  }
  return peak <= 1e-7 ? -140 : 20 * std::log10(peak);
}

class Tidy : public std::enable_shared_from_this<Tidy> {
 public:
  explicit Tidy(AppCore& a) : app(a) {}

  AppCore& app;
  Options opts;
  std::map<std::string, std::string> heard, chosen;
  std::string status, find;
  bool busy = false;
  const song::Song* of = nullptr;  // the song the guesses belong to
  std::function<void()> changed;   // the window draws itself again

  song::Song* song() const {
    song::Song* s = app.arrangement() ? app.arrangement()->song() : nullptr;
    return s && !s->empty() ? s : nullptr;
  }
  void shownSong() {
    if (song() != of) { of = song(); heard.clear(); chosen.clear(); status.clear(); find.clear(); busy = false; }
  }
  void tell(const std::string& s) {
    status = s;
    if (changed) changed();
  }
  bool stopped() {
    ai::AiServices* A = app.ai();
    if (A && A->bridge.playing && A->bridge.playing()) { tell("Stop playback first"); return false; }
    return true;
  }
  bool canListen() const { return app.ai() && app.ai()->bridge.listen; }

  // the song (or one track of it) as the engine plays it
  void render(const Value& v, std::vector<std::string> ids, double from, double to, std::function<void(ai::Audio, bool ok)> done) {
    if (!canListen()) return done({}, false);
    app.ai()->bridge.listen(v, ids, from, to, 4.0, [done](const std::string& wav) {
      ai::Audio a;
      std::string err;
      const bool ok = !wav.empty() && ai::readWav(wav, a, err) && a.frames();
      std::error_code ec;
      if (!wav.empty()) std::filesystem::remove(std::filesystem::u8path(wav), ec);
      done(std::move(a), ok);
    });
  }

  void apply(const Value& root, const char* label) {
    song::Song* s = song();
    s->restore(root, label);
    app.arrangement()->edited(true);
  }

  // ---- Clean Up
  void clean() {
    shownSong();
    song::Song* s = song();
    if (!s || busy || !stopped()) return;
    const Value before = s->value();
    const Plan p = plan(before, opts, heard, chosen);
    const Value rec = before.get("tidy");
    const Value mine = rec.get("on").str() == "clean" && rec.get("mine").isObj() ? rec.get("mine") : layoutOf(before);
    Value root = tidy::apply(before, p, opts);
    Value r = fm::emptyObj();
    r = fm::objWith(r, fm::key("on"), Value::str("clean"));
    r = fm::objWith(r, fm::key("mine"), mine);
    if (rec.find("arch")) r = fm::objWith(r, fm::key("arch"), rec.get("arch"));
    root = fm::objWith(root, fm::key("tidy"), r);
    apply(root, "Clean up project");
    // leftovers go to the archive, a part of the same undo step
    std::vector<Value> arch;
    for (const Value& a : items(r.get("arch"))) arch.push_back(a);
    for (const Item& it : p.items) {
      if (!it.archive) continue;
      const int t = s->trackIndex(it.id);
      if (t < 0) continue;
      s->amendNext();
      if (!s->archiveTrack(t)) { s->amendNext(false); continue; }
      const Value A = s->value().get("arch");
      if (A.size()) arch.push_back(A.at(A.size() - 1).get("id"));
    }
    if (!arch.empty()) {
      r = fm::objWith(r, fm::key("arch"), fm::makeArr(std::move(arch)));
      s->amendNext();
      s->restore(fm::objWith(s->value(), fm::key("tidy"), r), "Clean up project");
    }
    app.arrangement()->edited(true);
    prove(before, s->value());
  }

  void prove(const Value& before, const Value& after) {
    const double end = lastBeat(before);
    if (!canListen() || end <= 0) { tell("Cleaned up. Sound not compared here"); return; }
    busy = true;
    tell("Comparing sound…");
    auto me = shared_from_this();
    render(before, {}, 0, end, [me, before, after, end](ai::Audio a, bool okA) {
      me->render(after, {}, 0, end, [me, before, after, end, a, okA](ai::Audio b, bool okB) {
        if (!okA || !okB) return me->proved("Cleaned up. Sound could not be compared");
        const double d = difference(a, b);
        if (d < kSame) {
          char t[64];
          std::snprintf(t, sizeof t, "Same sound (difference %.0f dB)", d);
          return me->proved(d <= -139 ? std::string("Same sound, bit for bit") : std::string(t));
        }
        // some songs never play twice alike (noise, drift): how far is the old song from itself?
        me->render(before, {}, 0, end, [me, after, a, d](ai::Audio again, bool ok) {
          if (ok && d <= difference(a, again) + 3) return me->proved("Same sound. This song varies a little on its own");
          song::Song* s = me->song();
          if (s && s->value().sameNode(after)) {
            s->undo();
            me->app.arrangement()->edited(true);
            return me->proved("Sound differed, so clean-up was taken back");
          }
          me->proved("Sound differs. Undo takes clean-up back");
        });
      });
    });
  }
  void proved(const std::string& s) {
    busy = false;
    app.ui().notify(s, 0);
    tell(s);
  }
  static std::vector<Value> items(const Value& a) {
    std::vector<Value> o;
    for (size_t i = 0; i < a.size(); ++i) o.push_back(a.at(i));
    return o;
  }

  // ---- my layout <-> clean layout
  void layout(const std::string& to) {
    shownSong();
    song::Song* s = song();
    if (!s || busy || !stopped()) return;
    const Value now = s->value(), rec = now.get("tidy"), target = rec.get(to);
    if (!target.isObj() || rec.get("on").str() == to) return;
    const std::string from = to == "mine" ? "clean" : "mine";
    std::vector<std::string> added;
    Value r = fm::objWith(rec, fm::key(from), layoutOf(now));
    r = fm::objWith(r, fm::key("on"), Value::str(to));
    apply(fm::objWith(now, fm::key("tidy"), r), to == "mine" ? "My layout" : "Clean layout");
    const char* label = to == "mine" ? "My layout" : "Clean layout";
    // my layout has the archived leftovers in their places again; the clean one puts them away
    std::vector<Value> arch = items(r.get("arch"));
    std::vector<std::string> back;
    if (to == "mine") {
      for (const Value& a : arch) {
        s->amendNext();
        if (!s->restoreArchive(std::string(a.str()))) s->amendNext(false);
      }
      arch.clear();
    }
    s->amendNext();
    s->restore(withLayout(s->value(), target, &added), label);
    if (to == "clean") {
      const Plan p = plan(s->value(), opts, heard, chosen);
      for (const Item& it : p.items) {
        const Value was = target.get("tracks").get(it.id);
        const int t = s->trackIndex(it.id);
        if (was.isObj() || !it.archive || t < 0) continue;  // only what the clean layout never had
        s->amendNext();
        if (!s->archiveTrack(t)) { s->amendNext(false); continue; }
        const Value A = s->value().get("arch");
        if (A.size()) arch.push_back(A.at(A.size() - 1).get("id"));
      }
    }
    s->amendNext();
    s->restore(fm::objWith(s->value(), fm::key("tidy"), fm::objWith(r, fm::key("arch"), fm::makeArr(std::move(arch)))), label);
    app.arrangement()->edited(true);
    std::string names;
    for (const std::string& id : added)
      if (const int t = s->trackIndex(id); t >= 0) names += (names.empty() ? "" : ", ") + s->tracks[(size_t)t].name;
    tell(names.empty() ? std::string() : "New: " + names);
  }

  // ---- what a track is, by ear
  void soloRender(const std::string& id, std::function<void(ai::Audio, bool)> done) {
    song::Song* s = song();
    const int t = s ? s->trackIndex(id) : -1;
    if (t < 0 || s->tracks[(size_t)t].clips.empty()) return done({}, false);
    double a = 1e18, b = 0;
    for (const song::Clip& c : s->tracks[(size_t)t].clips) a = std::min(a, c.start), b = std::max(b, c.start + c.len);
    render(s->value(), {id}, a, std::min(b, a + 16), std::move(done));
  }
  void hear(const std::string& id) {
    if (busy || !stopped()) return;
    auto me = shared_from_this();
    soloRender(id, [me](ai::Audio a, bool ok) {
      if (!ok || !me->app.ai() || !me->app.ai()->bridge.hear) return;
      ai::StemPart part;
      part.L = std::make_shared<const std::vector<float>>(a.ch[0]);
      part.R = std::make_shared<const std::vector<float>>(a.ch.size() > 1 ? a.ch[1] : a.ch[0]);
      part.rate = a.sr;
      me->app.ai()->bridge.hear(part, 0);
    });
  }
  // the tracks nothing but their sound can name, one after the other
  void listen(std::shared_ptr<std::vector<std::string>> ids, size_t i) {
    if (i >= ids->size() || !song() || song() != of) { busy = false; tell(""); return; }
    auto me = shared_from_this();
    soloRender((*ids)[i], [me, ids, i](ai::Audio a, bool ok) {
      if (ok) {
        const ai::Heard h = ai::hear(a);
        if (!h.silent())
          me->heard[(*ids)[i]] = h.cent < 200 ? "bass" : h.cent > 5500 ? "hats" : h.crest > 15 && h.cent < 1500 ? "drums" : "synth";
      }
      me->listen(ids, i + 1);
    });
  }
  void listenToUnsure() {
    song::Song* s = song();
    if (!s || busy || !canListen()) return;
    ai::AiServices* A = app.ai();
    if (A->bridge.playing && A->bridge.playing()) return;
    auto ids = std::make_shared<std::vector<std::string>>();
    for (const Item& it : plan(s->value(), opts, heard, chosen).items)
      if (it.unsure && !it.archive && !heard.count(it.id) && ids->size() < 24)
        if (const int t = s->trackIndex(it.id); t >= 0 && !s->tracks[(size_t)t].clips.empty()) ids->push_back(it.id);
    if (ids->empty()) return;
    busy = true;
    tell("Listening to unnamed tracks…");
    listen(ids, 0);
  }
};

class TidyWindow : public rest::Sheet {
 public:
  explicit TidyWindow(std::shared_ptr<Tidy> t) : Sheet("Clean Up Project", kWide), fT(std::move(t)) {
    note->setText("");
  }
  ~TidyWindow() override { fT->changed = nullptr; }
  bool canFocus() const override { return true; }
  std::string describe() const override { return "Clean Up Project"; }
  void refresh() {  // never inside a click of a button that goes: the new page comes with the next frame
    fLater = true;
    if (window()) wakeAt(window()->now());
  }
  void wake(double) override {
    if (!fLater) return;
    fLater = false;
    const View* f = window()->focused();
    bool mine = false;
    for (const View* v = f; v; v = v->parent()) mine |= v == body;
    if (mine) window()->focus(this);
    body->clearChildren();
    build();
    relayout();
  }

 private:
  void build() {
    fT->shownSong();
    note->setText(fT->status);
    song::Song* s = fT->song();
    if (!s) { body->add<Label>("Open a song first", 2, Label::Mut); return; }
    const Value song = s->value(), rec = song.get("tidy");
    View* how = body->add<View>();
    how->row().alignItems(1).wrap().gap(6);
    auto mode = [&](const char* name, bool keep, const char* tip) {
      Button* b = how->add<Button>(name, [this, keep] { fT->opts.keepMine = keep; refresh(); });
      b->setOn(fT->opts.keepMine == keep);
      b->tip = tip;
    };
    mode("Keep My System", true, "Your order and colour habits stay. Only gaps are filled");
    mode("Full Clean", false, "Standard families, order and colours");
    View* what = body->add<View>();
    what->row().alignItems(1).wrap().gap(10);
    auto box = [&](const char* name, bool Options::*m) {
      View* v = what->add<View>();
      v->row().alignItems(1).gap(4);
      v->add<Toggle>(fT->opts.*m, [this, m](bool on) { fT->opts.*m = on; refresh(); });
      v->add<Label>(name, 1, Label::Lab);
    };
    box("Names", &Options::names);
    box("Colours", &Options::colours);
    box("Order", &Options::order);
    box("Groups", &Options::groups);
    box("Leftovers", &Options::leftovers);

    const Plan p = plan(song, fT->opts, fT->heard, fT->chosen);
    auto* find = body->add<TextField>(fT->find, "Find track, old or new name", (int)kWide - 40);
    find->onEnter = [this](const std::string& t) { fT->find = t; refresh(); };
    auto* sv = body->add<ScrollView>();
    sv->height(320);
    View* list = sv->content()->add<View>();
    list->gap(2);
    const Value mine = rec.get("mine").get("tracks"), clean = rec.get("clean").get("tracks");
    for (const Item& it : p.items) row(list, it, rec.get("on").str() == "clean" ? mine.get(it.id) : clean.get(it.id), rec.get("on").str() == "clean");
    for (Family f : p.folders) {
      View* r = list->add<View>();
      r->row().alignItems(1).gap(8).height(24);
      dot(r, info(f).color);
      r->add<Label>(std::string("New group: ") + info(f).name, 2, Label::Ink, 500)->oneLine();
    }

    auto n = [](int k, const char* one) { return std::to_string(k) + " " + one + (k == 1 ? "" : "s"); };
    const std::string sum = n(p.renamed, "name") + "  ·  " + n(p.recoloured, "colour") + "  ·  " + n((int)p.folders.size(), "group") + "  ·  " +
                            std::to_string(p.archived) + " to archive";
    body->add<Label>(sum, 1, Label::Mut);
    View* foot = body->add<View>();
    foot->row().alignItems(1).wrap().gap(6);
    Button* go = foot->add<Button>("Clean Up", [this] { fT->clean(); refresh(); });
    go->setOn(true);
    go->setEnabled(!fT->busy);
    go->tip = "One undo step. Sound is compared before and after";
    if (rec.get("mine").isObj()) {
      const bool isMine = rec.get("on").str() == "mine";
      Button* b = foot->add<Button>(isMine ? "Clean Layout" : "Back to My Layout", [this, isMine] { fT->layout(isMine ? "clean" : "mine"); refresh(); });
      b->setEnabled(!fT->busy);
      b->tip = isMine ? "Family names, colours, order and groups again" : "Your names, colours, order and folds. Sound stays as it is now";
    }
  }
  void dot(View* r, const std::string& colour) {
    unsigned rgb = 0x9aa0ad;
    if (colour.size() == 7 && colour[0] == '#') std::sscanf(colour.c_str() + 1, "%x", &rgb);
    const SkColor col = 0xff000000 | rgb;
    auto* d = r->add<rest::Paint>([col](SkCanvas* c, const SkRect& b, const Ctx& x) {
      SkPaint p;
      p.setAntiAlias(true);
      p.setColor(x.th.clipCol(col));
      c->drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(b.left(), b.centerY() - 6, 12, 12), 3, 3), p);
    }, 12.f);
    d->width(12);
    d->shrink(0);
  }
  static bool has(const std::string& a, std::string q) {
    std::string s = a;
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    for (char& c : q) c = (char)std::tolower((unsigned char)c);
    return s.find(q) != std::string::npos;
  }
  // other: the track in the layout that does not show (null = none); wasThere: it is the old one
  void row(View* list, const Item& it, const Value& other, bool wasThere) {
    const std::string alias(other.get("name").str());
    if (!fT->find.empty() && !has(it.was, fT->find) && !has(it.name, fT->find) && !has(alias, fT->find)) return;
    View* r = list->add<View>();
    r->row().alignItems(1).gap(8).height(26);
    dot(r, it.color);
    View* t = r->add<View>();
    t->row().alignItems(1).grow().shrink(1).gap(8);
    const std::string shown = it.was.empty() ? "(no name)" : it.was;
    t->add<Label>(shown == it.name || it.archive ? shown : shown + "  →  " + it.name, 2, Label::Ink, 500)->typed().oneLine();
    if (!alias.empty() && alias != it.was) t->add<Label>((wasThere ? "was: " : "clean: ") + alias, 1, Label::Mut)->oneLine();
    if (it.archive) { r->add<Label>("To archive", 1, Label::Mut)->oneLine(); return; }
    if (it.group || (!it.unsure && it.why != "you")) return;
    Button* what = r->add<Button>(it.role.empty() ? "What is it?" : labelOf(it.role), nullptr);
    what->shrink(0);
    what->tip = it.why == "sound" ? "Guessed from its sound" : it.why == "notes" ? "Guessed from its notes" : it.why == "you" ? "Your choice" : "Not known";
    what->onClick = [this, what, id = it.id] {
      std::vector<ui::MenuItem> m;
      for (const char* role : kRoles) m.push_back({labelOf(role), [this, id, role] { fT->chosen[id] = role; refresh(); }});
      const SkRect w = what->winRect();
      openMenu(*window(), std::move(m), {w.left(), w.bottom() + 2}, this);
    };
    Button* b = r->add<Button>("Hear", [this, id = it.id] { fT->hear(id); });
    b->shrink(0);
    b->tip = "This track alone";
  }

  std::shared_ptr<Tidy> fT;
  bool fLater = false;
};

std::weak_ptr<Tidy> gTidy;

void show(std::shared_ptr<Tidy> t) {
  if (rest::Sheet* s = rest::findSheet("tidy")) { s->close(); return; }
  t->shownSong();
  if (!t->busy) t->status.clear();
  auto w = std::make_unique<TidyWindow>(t);
  TidyWindow* W = w.get();
  rest::openSheet(t->app, "tidy", std::move(w));
  t->changed = [W] { W->refresh(); };
  W->refresh();
  t->listenToUnsure();
}
}  // namespace

void open(AppCore& app) {
  if (auto t = gTidy.lock()) show(t);
}

bool cleanShowing(AppCore& app) {
  const song::Song* s = app.arrangement() ? app.arrangement()->song() : nullptr;
  return !s || s->empty() || s->value().get("tidy").get("on").str() != "mine";
}

void showClean(AppCore& app) {
  if (auto t = gTidy.lock()) t->layout("clean");
}

void cleanUp(AppCore&) {
  if (auto t = gTidy.lock()) t->clean();
}

void showMine(AppCore&) {
  if (auto t = gTidy.lock()) t->layout("mine");
}

bool busy(AppCore&) {
  auto t = gTidy.lock();
  return t && t->busy;
}

std::string status(AppCore&) {
  auto t = gTidy.lock();
  return t ? t->status : std::string();
}

void install(AppCore& app) {
  auto t = std::make_shared<Tidy>(app);
  gTidy = t;
  frame::CommandDef d;
  d.id = "project.tidy";
  d.title = "Clean Up Project…";
  d.group = "File";
  d.keywords = "tidy organise organize rename colour color sort group leftovers messy share collaborate layout";
  d.run = [t] { show(t); };
  app.frame().cmds.add(std::move(d));
}

}  // namespace fn::tidy
