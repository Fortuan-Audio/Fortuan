// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: several people on one song, in the app (together.h): when it looks, sends and takes in, and the guard.
#include "together/together.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>

#include "../../model/json.h"
#include "../../model/pf421.h"
#include "arrange/arrange.h"
#include "cloud/cloud.h"
#include "copies/copies.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "devices/dock.h"
#include "files/files.h"
#include "fn_version.h"
#include "frame/store.h"
#include "plugins/plugins.h"

namespace fn::together {
namespace fs = std::filesystem;
using fm::Value;
using frame::Json;
namespace {
constexpr double kGap = 30, kGapSaver = 120;
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string text(const Value& v) { return v.isStr() ? std::string(v.str()) : std::string(); }
double clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::string shaOf(const std::string& s) { return ai::sha256(s.data(), s.size()); }
template <class F> void each(const Value& o, F f) {
  if (const fm::ObjRep* r = o.obj()) for (uint32_t i = 0; i < r->size(); ++i) f(fm::keyText(r->keyAt(i)), r->valAt(i));
}
std::string trimmed(std::string s) {
  while (!s.empty() && (unsigned char)s.front() <= ' ') s.erase(0, 1);
  while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
  return s.substr(0, 60);
}
std::string userName() {
#ifdef _WIN32
  const char* n = std::getenv("USERNAME");
#else
  const char* n = std::getenv("USER");
#endif
  std::string s = n ? n : "";
  if (std::any_of(s.begin(), s.end(), [](char c) { return (unsigned char)c > 126; })) s.clear();  // in the system's old code page, not ours
  if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] -= 32;
  return s;
}
std::string listed(const std::vector<std::string>& v, size_t most = 3) {
  std::string s;
  for (size_t i = 0; i < v.size() && i < most; ++i) s += (i ? ", " : "") + v[i];
  return v.size() > most ? s + " and " + std::to_string(v.size() - most) + " more" : s;
}
Value soundValue(const song::Audio& a) {
  fm::ObjBuilder o;
  o.set(fm::key("enc"), Value::str(a.enc));
  o.set(fm::key("sr"), Value::num(a.sr));
  o.set(fm::key("ch"), Value::num(a.ch));
  o.set(fm::key("len"), Value::num((double)a.len));
  if (!a.cuts.empty()) {
    std::vector<Value> v;
    for (double c : a.cuts) v.push_back(Value::num(c));
    o.set(fm::key("cuts"), fm::makeArr(std::move(v)));
  }
  return o.build();
}
song::Audio soundFrom(const std::string& id, const Value& v) {
  song::Audio a;
  a.id = id;
  a.enc = text(v.get("enc")) == "f32z" ? "f32z" : "flac";
  a.part = "audio/" + id + (a.enc == "f32z" ? ".f32z" : ".flac");
  if (v.get("sr").num() > 0) a.sr = v.get("sr").num();
  a.ch = v.get("ch").num() == 1 ? 1 : 2;
  a.len = (int64_t)std::max(0.0, v.get("len").num());
  for (size_t i = 0; i < v.get("cuts").size(); ++i) a.cuts.push_back(v.get("cuts").at(i).num());
  return a;
}
std::string freeFile(const std::string& dir, const std::string& name) {
  std::error_code ec;
  fs::path p = u8(dir) / u8(name + ".421");
  for (int i = 2; fs::exists(p, ec); ++i) p = u8(dir) / u8(name + " " + std::to_string(i) + ".421");
  return str(p);
}
Answer readValue(Share& sh, const std::string& piece, Value& v) {
  std::string t, err;
  if (Answer a = sh.get(piece, t); !a) return a;
  if (!fm::json::read(t, v, err, fm::pf::fileJson()) || !v.isObj()) return {Answer::Failed, "A part can't be read"};
  return {};
}
std::string newSound() { return "a" + fm::pf::uuid().substr(0, 8) + fm::pf::uuid().substr(9, 4); }
Value togOf(const std::string& song, int64_t at) {
  fm::ObjBuilder o;
  o.set(fm::key("song"), Value::str(song));
  o.set(fm::key("at"), Value::num((double)at));
  return o.build();
}
bool samePath(const std::string& a, const std::string& b) {
  if (a == b) return true;
  std::error_code ec;
  return !a.empty() && !b.empty() && fs::equivalent(u8(a), u8(b), ec) && !ec;
}
}  // namespace

Together::Together(AppCore& app) : fA(app), fW(std::make_shared<Work>()) {
  auto& p = fA.frame().prefs;
  p.define("together.name", Json(std::string()));
  p.define("together.id", Json(std::string()));
  now = wall;
  fA.fFiles2->mayRecord = [this](const std::string& t) { return mayRecord(t); };
}
Together::~Together() {
  fJobs.reset();
  if (fA.fFiles2) fA.fFiles2->mayRecord = nullptr;
}

song::Song* Together::song() const { return fA.fNoSong || !fA.fArr ? nullptr : fA.fArr->song(); }
bool Together::quiet() const {
  ui::ArrangeScreen* a = fA.arrangement();
  return !a || a->livePlay().on() || (fA.fFiles2 && fA.fFiles2->recording());
}
std::string Together::myName() const {
  const std::string n = fT ? fT->s.myName : fA.frame().prefs.text("together.name");
  return n.empty() ? userName() : n;
}
void Together::setName(const std::string& n) { fA.frame().prefs.set("together.name", Json(trimmed(n))); }

// ---------------------------------------------------------------- this computer's notes
void Together::load() {
  if (fLoaded) return;
  fLoaded = true;
  std::string t, err;
  Value v;
  if (!frame::readFile(fA.host().settingsDir() + "/together.json", &t) || !fm::json::read(t, v, err, fm::pf::fileJson())) return;
  each(v.get("songs"), [&](const std::string& id, const Value& x) {
    Tied k;
    State saved;
    if (!readState(x.get("now"), k.s) || k.s.song != id) return;
    k.folder = text(x.get("folder")); k.path = text(x.get("path")); k.name = text(x.get("name"));
    if (readState(x.get("saved"), saved)) { k.saved = saved.recs; k.savedAt = saved.at; }
    k.pending = x.get("pending").boolean();
    k.pieces = x.get("pieces");
    k.shared = x.get("shared").boolean();
    k.haveSha = text(x.get("have"));
    each(x.get("play"), [&](const std::string& t, const Value& h) { k.play[t] = text(h); });
    for (size_t i = 0; i < x.get("kept").size(); ++i) k.kept.insert(text(x.get("kept").at(i)));
    const Value o = x.get("others");
    k.others = !o.get("off").boolean();
    for (auto& [key, m] : {std::pair{"files", &k.files}, {"bases", &k.bases}, {"made", &k.made}}) each(o.get(key), [&, m = m](const std::string& t, const Value& h) { (*m)[t] = text(h); });
    k.outKey = text(o.get("key"));
    for (size_t i = 0; i < o.get("wrote").size(); ++i) k.wrote.push_back(text(o.get("wrote").at(i)));
    for (size_t i = 0; i < o.get("froms").size(); ++i) k.froms.push_back(readFaces(o.get("froms").at(i)));
    each(o.get("sets"), [&](const std::string& f, const Value& s) {
      Outside& q = k.sets[f];
      q.file = f; q.tag = text(s.get("tag")); q.who = text(s.get("who")); q.ours = s.get("ours").boolean();
      q.now = readFaces(s.get("now")); q.seen = readFaces(s.get("seen"));
      for (size_t i = 0; i < s.get("uses").size(); ++i) q.uses.insert(text(s.get("uses").at(i)));
    });
    fSongs[id] = std::move(k);
  });
}
void Together::store() {
  fm::ObjBuilder L, o;
  for (auto& [id, k] : fSongs) {
    State saved;  // only the parts of the file as it was saved
    saved.song = k.s.song; saved.me = k.s.me; saved.myName = k.s.myName; saved.recs = k.saved; saved.at = k.savedAt;
    fm::ObjBuilder x;
    x.set(fm::key("folder"), Value::str(k.folder));
    x.set(fm::key("path"), Value::str(k.path));
    x.set(fm::key("name"), Value::str(k.name));
    x.set(fm::key("now"), stateValue(k.s));
    x.set(fm::key("saved"), stateValue(saved));
    x.set(fm::key("pending"), Value::boolean(k.pending));
    x.set(fm::key("pieces"), k.pieces.isObj() ? k.pieces : fm::emptyObj());
    if (k.shared) x.set(fm::key("shared"), Value::boolean(true));
    if (!k.haveSha.empty()) x.set(fm::key("have"), Value::str(k.haveSha));
    fm::ObjBuilder play;
    for (auto& [t, h] : k.play) play.set(fm::key(t), Value::str(h));
    if (!k.play.empty()) x.set(fm::key("play"), play.build());
    std::vector<Value> kept;
    for (auto& h : k.kept) kept.push_back(Value::str(h));
    if (!kept.empty()) x.set(fm::key("kept"), fm::makeArr(std::move(kept)));
    {
      fm::ObjBuilder o, sets;
      auto list = [](const auto& L) { std::vector<Value> v; for (auto& s : L) v.push_back(Value::str(s)); return fm::makeArr(std::move(v)); };
      if (!k.others) o.set(fm::key("off"), Value::boolean(true));
      for (auto& [key, m] : {std::pair{"files", &k.files}, {"bases", &k.bases}, {"made", &k.made}}) {
        fm::ObjBuilder b;
        for (auto& [t, h] : *m) b.set(fm::key(t), Value::str(h));
        if (!m->empty()) o.set(fm::key(key), b.build());
      }
      if (!k.outKey.empty()) o.set(fm::key("key"), Value::str(k.outKey));
      if (!k.wrote.empty()) o.set(fm::key("wrote"), list(k.wrote));
      std::vector<Value> froms;
      for (auto& f : k.froms) froms.push_back(facesValue(f));
      if (!froms.empty()) o.set(fm::key("froms"), fm::makeArr(std::move(froms)));
      for (auto& [f, q] : k.sets) {
        fm::ObjBuilder s;
        s.set(fm::key("tag"), Value::str(q.tag));
        if (!q.who.empty()) s.set(fm::key("who"), Value::str(q.who));
        if (q.ours) s.set(fm::key("ours"), Value::boolean(true));
        if (!q.now.empty()) s.set(fm::key("now"), facesValue(q.now));
        if (!q.seen.empty()) s.set(fm::key("seen"), facesValue(q.seen));
        if (!q.uses.empty()) s.set(fm::key("uses"), list(q.uses));
        sets.set(fm::key(f), s.build());
      }
      if (!k.sets.empty()) o.set(fm::key("sets"), sets.build());
      x.set(fm::key("others"), o.build());
    }
    L.set(fm::key(id), x.build());
  }
  o.set(fm::key("v"), Value::num(1));
  o.set(fm::key("songs"), L.build());
  frame::writeFileAtomic(fA.host().settingsDir() + "/together.json", fm::json::toText(o.build()));
}

// ---------------------------------------------------------------- the song on screen
Together::Snap Together::snapOf(const song::Song& s) {
  Snap r;
  r.root = song::Song::songView(s.value());
  auto audio = std::make_shared<std::map<std::string, Value>>();
  for (auto& [id, a] : s.audio) (*audio)[id] = soundValue(a);
  r.beside.plugKeys = [](const Value& t) { return song::Song::plugKeysOf(t); };
  r.beside.plugState = [P = s.viewValue("plugs")](const std::string& key) { return text(P.get(key).get("st")); };
  r.beside.sound = [audio](const std::string& id) { auto i = audio->find(id); return i == audio->end() ? Value() : i->second; };
  return r;
}
const Cuts& Together::cuts() {
  const song::Song* s = fSong;
  if (s && (!fCutOf.root.sameNode(s->value()) || fCutPlugs != s->plugEdits)) {
    const Snap snap = snapOf(*s);
    std::lock_guard<std::mutex> l(fW->m);
    fCuts = fW->cutter.cut(snap.root, snap.beside);
    fCutOf.root = s->value();
    fCutPlugs = s->plugEdits;
  }
  return fCuts;
}

void Together::detach() {  // (the song itself may be gone already: its guard asks whether it is still the one)
  fT = nullptr;
  fSong = nullptr;
  fCopy = fHeal = fTakeWaits = fTakeAsked = fRefused = fFetchFailed = false;
  fW = std::make_shared<Work>();
  fCuts = {};
  fCutOf = {};
  fPlan = {};
  fGot = {};
  fOut = {};
  fLast = {};
  fWaiting = fHalves = 0;
  fLocked.clear();
  fUnsent.clear();
  fShas.clear();
  fNewsTold.clear();
  fSaid.clear();
  fOffers.clear();
  fPieces.clear();
  fNoPiece.clear();
  fListen.reset();  // (the song forgets it when it leaves the screen: ArrangeScreen::openSong)
  fListenPlays = fStandLate = false;
  fGetting.clear();
  fNoSound.clear();
  fBase.clear();
  fReturns.clear();
  fBadSets.clear();
  fOutLeft.clear();
  fFaces.clear();
  fFacesOf = {};
  fSetTaking = false;
  share();
  if (fSending) endSend(false);
}

void Together::songShown() {
  song::Song* s = song();
  if (s && s == fSong) return;
  detach();
  const std::string id = s ? text(s->value().get("tog").get("song")) : "";
  if (!id.empty()) {
    load();
    if (auto k = fSongs.find(id); k != fSongs.end()) {
      std::error_code ec;
      const bool same = samePath(k->second.path, s->path);
      if (!same && !s->path.empty() && !fs::exists(u8(k->second.path), ec)) k->second.path = s->path;  // it was moved
      if (samePath(k->second.path, s->path)) attach(k->second, *s, true);
      else fCopy = true;
    } else fCopy = true;
  }
  if (!fT) fA.fArr->setHolders({});
  changed();
}

void Together::attach(Tied& t, song::Song& s, bool fits) {
  fT = &t;
  fSong = &s;
  fCopy = false;
  fNext = 0;
  const double at = s.value().get("tog").get("at").num();
  if (fits && (int64_t)at != t.s.at) {  // an older state of the song than the notes: what others made is laid in again
    t.s.recs = t.saved;
    t.s.edited.clear();
    fHeal = true;
  }
  if (s.lostTracks()) {  // parts of its file are damaged: they come out of the folder again, and nobody hears that they were deleted
    std::set<std::string> there;
    for (auto& x : s.tracks) there.insert(x.id);
    for (auto it = t.s.recs.begin(); it != t.s.recs.end();) it = it->first == kSong || there.count(it->first) ? std::next(it) : t.s.recs.erase(it);
    fHeal = true;
  }
  for (auto& [id, r] : t.s.recs)
    if (r.piece.empty())  // it was made of the folder a moment ago
      if (auto c = cuts().parts.find(id); c != cuts().parts.end()) { r.piece = c->second.pieceHash; r.extra = c->second.extraHash; r.core = c->second.coreHash; r.tone = c->second.toneHash; }
  if (std::any_of(t.saved.begin(), t.saved.end(), [](auto& x) { return x.second.piece.empty(); })) { t.saved = t.s.recs; t.savedAt = t.s.at; }
  fW->share = std::make_shared<Share>(t.folder);
  fW->share->takeNotes(t.pieces);
  s.store().allow([this, me = &s](const Value& a, const Value& b) { return fSong != me || allow(a, b); });
  // who has what is known from the last look; what there is to send is counted by the first one now
  for (const std::string& id : t.s.known()) if (t.s.locked(id)) fLocked.insert(id);
  std::map<std::string, std::string> who;
  for (const std::string& id : fLocked) if (id != kSong) who[id] = t.s.nameOf(t.s.holder(id).by);
  fA.fArr->setHolders(std::move(who));
  share();
  stand();
  look(true);
}

void Together::useThisFile() {
  song::Song* s = song();
  if (!s || !fCopy || s->path.empty()) { if (s) fA.fUi.notify("Save song first", 0); return; }
  load();
  auto k = fSongs.find(text(s->value().get("tog").get("song")));
  if (k == fSongs.end()) return;
  k->second.path = s->path;
  attach(k->second, *s, true);
  store();
  changed();
}

void Together::tie(song::Song& s) { s.restate(fm::objWith(s.value(), fm::key("tog"), togOf(fT->s.song, fT->s.at))); }

void Together::saved(const song::Song& s) {
  const Value tog = s.value().get("tog");
  if (!tog.isObj()) return;
  load();
  auto k = fSongs.find(text(tog.get("song")));
  if (k == fSongs.end() || (&s != fSong && !samePath(k->second.path, s.path))) return;
  k->second.path = s.path;  // Save as: the new file goes on
  k->second.name = s.name;
  k->second.saved = k->second.s.recs;
  k->second.savedAt = (int64_t)tog.get("at").num();
  store();
}

// ---------------------------------------------------------------- the guard
std::string Together::partName(const std::string& part) const {
  if (part == kSong) return "Song";
  if (fSong) for (auto& t : fSong->tracks) if (t.id == part) return t.name;
  if (fT) {
    const Holder h = fT->s.holder(part);
    for (const std::string& who : {h.by, h.from})
      if (auto p = fT->s.people.find(who); p != fT->s.people.end())
        if (auto x = p->second.parts.find(part); x != p->second.parts.end() && !x->second.name.empty()) return x->second.name;
    for (auto& [id, p] : fT->s.people) if (auto x = p.parts.find(part); x != p.parts.end() && !x->second.name.empty()) return x->second.name;
  }
  return "Track";
}
std::string Together::refusal(const std::string& part) const {
  if (!fT) return "";
  const Holder h = fT->s.holder(part);
  const std::string what = part == kSong ? "Song (tempo, sections, master)" : partName(part);
  const std::string who = fT->s.nameOf(h.by.empty() ? h.from : h.by);
  if (h.gone) return who + " deleted " + what;
  if (fT->s.isMe(h.by)) {
    for (auto& t : fPlan.takes) if (t.part == part) return "New from " + fT->s.nameOf(t.by) + " waits. Take it in first";
    return "";
  }
  return h.by.empty() ? what + " is free. Take it first" : who + " has " + what + ". Ask for it";
}

bool Together::allow(const Value& was, const Value& next) {
  if (!fT || fLocked.empty()) return true;
  const std::string part = touches(was, next, [this](const std::string& id) { return mine(id); });
  if (part.empty()) return true;
  // what was played or sung a moment ago is never lost, whoever has the track: it goes in and counts as changed here
  bool take = fA.fFiles2 && fA.fFiles2->recording();
  if (!take && part != kSong) {
    auto sounds = [&](const Value& root) {
      std::set<std::string> r;
      auto add = [&](const Value& c) { if (const std::string b = text(c.get("buf")); fSong->wasRecorded(b)) r.insert(b); };
      for (size_t i = 0; i < root.get("tracks").size(); ++i)
        if (const Value t = root.get("tracks").at(i); t.get("id").str() == part) for (size_t k = 0; k < t.get("clips").size(); ++k) add(t.get("clips").at(k));
      each(root.get("ses").get("sl").get(part), [&](const std::string&, const Value& c) { add(c); });
      return r;
    };
    const std::set<std::string> a = sounds(was), b = sounds(next);
    take = std::any_of(b.begin(), b.end(), [&](const std::string& x) { return !a.count(x); });
  }
  if (take) {
    fT->s.edited.insert(part);
    return true;
  }
  const std::string say = refusal(part);
  if (say != fSaidText || clock() - fSaidAt > 3) fA.fUi.notify(say, 2);  // (a drag tries again with every step)
  fSaidText = say;
  fSaidAt = clock();
  // what the hand moved goes back once it lets go: the engine heard the step already
  fRefused = true;
  fA.fHost.wakeFromThread();
  return false;
}
bool Together::mayRecord(const std::string& track) {
  if (!fT || mine(track)) return true;
  fA.fUi.notify(refusal(track), 2);
  return false;
}

// ---------------------------------------------------------------- when it looks
void Together::run(std::function<std::function<void()>()> f) {
  if (!fJobs) fJobs = std::make_unique<ai::Jobs>(1);
  fJobs->run([this, jobs = fJobs.get(), f = std::move(f)](ai::Jobs::Cancel) -> std::function<void()> {
    if (auto ui = f()) jobs->post(std::move(ui));
    fA.host().wakeFromThread();
    return {};
  });
}
void Together::pump() {
  if (fJobs) fJobs->pump();
  if (fRefused && !fA.fUi.captured()) { fRefused = false; if (song()) fA.fArr->edited(true); }
  if (fTakeWaits && !fA.fUi.captured()) { fTakeWaits = false; proceed(); }
}
void Together::touched() {
  if (!fT) return;
  if (fRefused && !fA.fUi.captured()) pump();
  if (fRuns) return;
  if (fPlan.any() && mayTakeNow(fTakeAsked) && fetched()) return proceed();
  if (clock() >= fNext) look(false);
}
void Together::shown(bool front) { if (front && fT) look(true); }

void Together::look(bool at) {
  if (!fT || (!at && clock() < fNext)) return;
  if (fRuns || fRendering) { fAgain |= at; return; }
  if (quiet()) { fNext = clock() + 5; return; }
  fRuns = true;
  fNext = clock() + (fA.energy().active() ? kGapSaver : kGap);
  std::map<std::string, int64_t> known;
  for (auto& [id, p] : fT->s.people) known[id] = p.seq;
  const bool fresh = !fCutOf.root.sameNode(fSong->value()) || fCutPlugs != fSong->plugEdits;
  Snap snap = fresh ? snapOf(*fSong) : Snap();
  run([this, w = fW, id = fT->s.song, me = fT->s.me, known, fresh, snap, root = fSong->value(), plugs = fSong->plugEdits, t = now(), sets = looksForSets()]() -> std::function<void()> {
    Look l = w->share->look(id, me, known, t);
    SetsCame s;
    if (sets && l.answer) s = sets();
    auto c = std::make_shared<Cuts>();
    if (fresh) { std::lock_guard<std::mutex> g(w->m); *c = w->cutter.cut(snap.root, snap.beside); }
    return [this, w, l = std::move(l), s = std::move(s), c, fresh, root, plugs]() mutable {
      fRuns = false;
      if (w != fW) return other();
      if (fresh) { fCuts = std::move(*c); fCutOf.root = root; fCutPlugs = plugs; }
      setsCame(std::move(s));
      arrived(fT->s.song, std::move(l), nullptr);
    };
  });
}

void Together::other() { if (std::exchange(fAgain, false)) look(true); }  // the answer belongs to a song that is not on screen any more

void Together::newPerson(Tied& t) {
  t.s.me = newPersonId();
  t.s.says.clear();
  t.s.used.clear();
  t.s.seq = 0;
  t.pending = true;
  fA.frame().prefs.set("together.id", Json(t.s.me));
}

void Together::arrived(const std::string&, Look r, std::shared_ptr<Cuts>) {
  const bool was = (bool)fLast;
  fLast = r.answer;
  Tied& t = *fT;
  if (!fLast) {
    if (fSending) { fA.fUi.notify(fLast.err + ". Nothing was sent", 3); endSend(false); }
    else if (was) fA.fUi.notify(fLast.err, 2);
    fHalves = fWaiting = 0;
    // it still counts what was changed here
    t.s.heard({}, cuts());
    return refresh();
  }
  t.newer = r.newer;
  fWaiting = r.waiting;
  fHalves = r.halves;
  fFetchFailed = false;
  if (r.mySeq > t.s.seq) {  // my name is in use somewhere else (a copied computer): from now on this is another one of mine
    newPerson(t);
    fAgain = true;
  } else if ((!r.mySeq && t.s.seq) || !r.missing.empty()) {
    t.pending = true;  // the folder lost something of mine
  }
  const std::set<std::string> had = t.s.mine;
  const bool news = !r.came.empty();
  t.s.heard(std::move(r.came), cuts());
  if (t.newer) fPlan = {};
  else fPlan = planOf(t.s, cuts(), fHeal);
  for (auto& [id, p] : fPlan.same) {
    const Cut& c = cuts().parts.at(id);
    Rec x{p, {}, c.pieceHash, c.extraHash, c.coreHash, c.toneHash};
    x.part.say = {};
    t.s.recs[id] = std::move(x);
  }
  if (!fPlan.any()) fHeal = false;
  if (news) {
    std::vector<std::string> got;
    for (const std::string& id : t.s.mine) if (!had.count(id) && !had.empty()) got.push_back(partName(id));
    if (!got.empty() && !t.s.free()) fA.fUi.notify(listed(got) + (got.size() == 1 ? " is" : " are") + " yours now", 1);
    t.pieces = fW->share->notes();
    store();
  }
  if (t.haveSha != shaOf(fm::json::toText(have()))) t.pending = true;  // plug-ins came or went here
  if (!t.s.free()) tellAsks();
  fNoPiece.clear();
  refresh();
  proceed();
}

void Together::tellAsks() {
  for (const std::string& id : fT->s.mine)
    for (const std::string& who : fT->s.asking(id)) {
      if (fT->s.isMe(who)) continue;
      const int64_t n = fT->s.people.at(who).parts.at(id).say.ask;
      if (fTold.insert(fT->s.song + id + who + std::to_string(n)).second) fA.fUi.notify(fT->s.nameOf(who) + " asks for " + partName(id), 0);
    }
}

// what comes next: one thing after the other, each on the worker or here
void Together::proceed() {
  if (fRuns || fRendering || !fT) return;
  if (fPlan.any() && !fT->newer && !fFetchFailed) {
    if (!fetched()) return fetch();
    if (mayTakeNow(fTakeAsked || fSending)) {
      if (!takeInNow() && fPlan.any() && !fetched()) return fetch();
    } else if (fNewsTold.empty()) {
      fNewsTold = "told";
      refresh();
    }
  }
  if (fSending) return sendNow();
  if (fT->pending && fLast && !fT->newer) return publish();
  if (std::exchange(fAgain, false)) look(true);
}

// ---------------------------------------------------------------- taking in
bool Together::mayTakeNow(bool asked) const {
  return fSong && !quiet() && !fSong->liveOn && !fA.fUi.captured() && (asked || !fA.fArr->playing());
}
void Together::takeIn() {
  if (!fT || !fPlan.any()) return;
  if (quiet()) { fA.fUi.notify("Stop recording or Live first", 2); return; }
  if (fSong->liveOn) { fA.fUi.notify("Leave Live page first", 2); return; }
  fTakeAsked = true;
  fFetchFailed = false;
  if (fA.fUi.captured()) { fTakeWaits = true; fA.fHost.wakeFromThread(); }  // the button that asks is still held
  else proceed();
}
std::string Together::soundHash(const std::string& id) {
  if (auto i = fShas.find(id); i != fShas.end()) return i->second;
  for (auto& [part, r] : fT->s.recs) if (auto i = r.part.sounds.find(id); i != r.part.sounds.end() && !i->second.empty()) return fShas[id] = i->second;
  return fShas[id] = shaOf(fSong->soundBytes(id));
}
bool Together::fetched() const {
  auto* me = const_cast<Together*>(this);
  for (auto& t : fPlan.takes) {
    if (!fGot.pieces.count(t.what.piece) || !fGot.pieces.count(t.what.extra)) return false;
    for (auto& [id, h] : t.what.sounds) if (!h.empty() && !fGot.sounds.count(h) && !(fSong->audio.count(id) && me->soundHash(id) == h)) return false;
  }
  return true;
}
void Together::fetch() {
  struct Need { std::string piece, extra; std::map<std::string, std::string> sounds; };
  std::vector<Need> need;
  for (auto& t : fPlan.takes) {
    Need n{t.what.piece, t.what.extra, {}};
    for (auto& [id, h] : t.what.sounds) if (!h.empty() && !fGot.sounds.count(h) && !(fSong->audio.count(id) && soundHash(id) == h)) n.sounds[id] = h;
    need.push_back(std::move(n));
  }
  fRuns = true;
  run([this, w = fW, need]() -> std::function<void()> {
    Got g;
    Answer a;
    for (auto& n : need) {
      for (const std::string& h : {n.piece, n.extra}) if (a && !g.pieces.count(h)) { Value v; if (a = readValue(*w->share, h, v); a) g.pieces[h] = v; }
      if (!a) break;
      const Value snd = g.pieces[n.extra].get("snd");
      for (auto& [id, h] : n.sounds) {
        if (g.sounds.count(h)) continue;
        auto s = std::make_shared<Sound>();
        if (a = w->share->get(h, s->bytes); !a) break;
        const song::Audio au = soundFrom(id, snd.get(id));
        std::string err;
        s->cuts = au.cuts;
        if (!song::decodeSound(s->bytes, au, s->L, s->R, s->sr, err)) s = nullptr;  // it plays nowhere, so it holds nothing up
        g.sounds[h] = std::move(s);
      }
      if (!a) break;
    }
    return [this, w, g = std::move(g), a]() mutable {
      fRuns = false;
      if (w != fW) return other();
      for (auto& [h, v] : g.pieces) fGot.pieces[h] = v;
      for (auto& [h, s] : g.sounds) fGot.sounds[h] = s;
      if (!a) { fFetchFailed = true; fWaiting = std::max(fWaiting, 1); }
      proceed();
      if (!a) refresh();
    };
  });
}

bool Together::takeInNow() {
  song::Song& S = *fSong;
  State& s = fT->s;
  if (fA.fDevices) fA.fDevices->flush();  // a dial moved a moment ago is part of what is here now
  if (!fA.fArr->playing()) fA.settlePlugs();
  s.heard({}, cuts());
  fPlan = planOf(s, cuts(), fHeal);
  if (!fPlan.any() || !fetched()) return false;
  const Plan plan = fPlan;
  std::vector<std::string> names, parts, lost, gone;
  const bool picked = !s.chosen.empty();
  auto note = [](std::vector<std::string>& L, const std::string& x) { if (!x.empty() && std::find(L.begin(), L.end(), x) == L.end()) L.push_back(x); };
  for (auto& t : plan.takes) { note(names, s.nameOf(t.by)); note(parts, partName(t.part)); if (t.keep) note(lost, partName(t.part)); }
  for (auto& id : plan.gone) {
    auto c = s.chosen.find(id);
    note(names, s.nameOf(c != s.chosen.end() ? c->second : s.holder(id).from));
    note(gone, partName(id));
  }
  // of a track I had and chose somebody's version of
  for (auto& t : plan.takes) if (t.part != kSong && s.chosen.count(t.part) && cuts().parts.count(t.part)) note(lost, partName(t.part));
  for (auto& id : plan.goneKept) note(lost, partName(id));
  const std::string who = names.empty() ? s.nameOf(s.holder(kSong).by).empty() ? "others" : s.nameOf(s.holder(kSong).by) : listed(names, 2);
  // 1. the way back: without it nothing is touched
  if (!S.empty() && !fA.keepVersion("before", "Before changes from " + who)) {
    fA.fUi.notify("Time Machine can't be written, so nothing was taken in", 3);
    fTakeAsked = false;
    fFetchFailed = true;  // tried again with the next look
    return false;
  }
  // 2. sounds. The same id with another sound in it gets a new one, in what comes
  std::map<std::string, std::map<std::string, std::string>> renames;  // by part
  std::map<std::string, std::string> made;                            // sound -> its new id
  int bad = 0;
  for (auto& t : plan.takes)
    for (auto& [id, h] : t.what.sounds) {
      if (h.empty()) continue;
      if (S.audio.count(id) && soundHash(id) == h) continue;
      auto f = fGot.sounds.find(h);
      if (f == fGot.sounds.end() || !f->second) { ++bad; continue; }
      std::string as = id;
      if (S.audio.count(id)) {
        if (auto m = made.find(h); m != made.end()) { renames[t.part][id] = m->second; continue; }
        as = made[h] = renames[t.part][id] = newSound();
      }
      std::string err;
      if (S.addAudioAs(as, f->second->L, f->second->R, f->second->sr, err, f->second->bytes).empty()) {
        fA.fUi.notify("Sounds from " + who + " can't be written: " + err, 3);
        fTakeAsked = false;
        fFetchFailed = true;
        return false;
      }
      if (!f->second->cuts.empty()) S.setAudioCuts(as, f->second->cuts);
      fShas[as] = h;
    }
  // 3. what is mine and goes: named in my file, so nobody loses it
  for (const std::string& id : keepMine(s, plan, cuts())) {
    const Cut& c = cuts().parts.at(id);
    fOut.pieces[c.pieceHash] = fm::json::toText(c.piece);
    fOut.pieces[c.extraHash] = fm::json::toText(c.extra);
    for (auto& [b, h] : s.offers[id].sounds) if (h.empty()) fOut.sounds[b] = S.soundBytes(b);
  }
  // 4. into the song and all its undo steps
  Coming in;
  std::map<std::string, std::string> after, plugs;
  in.order = orderFor(s, &after);
  in.gone.insert(plan.gone.begin(), plan.gone.end());
  in.dead = s.dead(cuts(), plan);
  for (auto& t : plan.takes) {
    Coming::One o{fGot.pieces.at(t.what.piece), fGot.pieces.at(t.what.extra), after[t.part]};
    each(o.extra.get("plugs"), [&](const std::string& k, const Value& v) { plugs[k] = text(v); });
    if (auto n = renames.find(t.part); n != renames.end()) { o.piece = renamed(o.piece, n->second); o.extra = renamed(o.extra, n->second); }
    in.parts[t.part] = std::move(o);
  }
  Broken broken = brokenBy(song::Song::songView(S.value()), in.gone);
  const bool sends = !broken.empty();
  for (auto& [id, o] : in.parts) if (auto n = namesOf(o.piece, in.dead); !n.empty()) broken[id] = std::move(n);
  const std::string sel = S.tracks.empty() ? "" : S.tracks[(size_t)std::clamp(fA.fArr->selTrack, 0, (int)S.tracks.size() - 1)].id;
  ++s.at;
  const Value tog = togOf(s.song, s.at);
  S.layIn([&](const Value& root) { return fm::objWith(layInto(root, in), fm::key("tog"), tog); });
  S.takePlugStates(plugs);
  if (const int at = S.trackIndex(sel); at >= 0) fA.fArr->selTrack = at;
  else fA.fArr->selTrack = std::clamp(fA.fArr->selTrack, 0, std::max(0, (int)S.tracks.size() - 1));
  // 5. the notes
  tookIn(s, plan, cuts(), broken);
  fPlan = {};
  fGot = {};
  fHeal = fTakeAsked = false;
  fNewsTold.clear();
  fT->pending = true;  // the others see that I have it
  store();
  fA.fArr->edited(true);
  if (!fA.fArr->playing()) fA.keepSong(S);
  if (!parts.empty() && !who.empty()) fA.fUi.notify("New from " + who + ": " + listed(parts), 1);
  else if (gone.empty()) fA.fUi.notify("New from " + who + ": order of tracks", 1);
  if (!gone.empty()) fA.fUi.notify(picked ? "Deleted " + listed(gone) + ", as " + who + " did. It is in Time Machine" : who + " deleted " + listed(gone), 1);
  if (!lost.empty() && picked) fA.fUi.notify("Your version of " + listed(lost) + " is in Time Machine", 1);
  else if (!lost.empty()) fA.fUi.notify(who + (names.size() > 1 ? " have " : " has ") + listed(lost) + " now. Yours is in Time Machine", 2);
  if (sends && !gone.empty()) fA.fUi.notify(listed(gone) + (gone.size() == 1 ? " is" : " are") + " gone. Sends to it are off", 2);
  if (bad) fA.fUi.notify(std::to_string(bad) + (bad == 1 ? " sound" : " sounds") + " can't be read and will be silent", 2);
  refresh();
  return true;
}

// ---------------------------------------------------------------- sending
void Together::endSend(bool ok) {
  fSending = false;
  auto then = std::exchange(fThen, {});
  if (ok) for (auto& f : then) f();
}
void Together::send(std::function<void()> then) {
  if (!fT) return open();
  if (then) fThen.push_back(std::move(then));
  if (fSending) return;
  auto no = [&](const char* why) { fA.fUi.notify(why, 2); fThen.clear(); };
  if (quiet()) return no("Stop recording or Live first");
  if (fSong->liveOn) return no("Leave Live page first");
  if (fT->newer) return no("Update Fortuan first: somebody uses a newer one here");
  copies::leave(fA, [this, w = fW](bool go) {  // copies of plug-ins go along only when the user says so
    if (w != fW || !fT || fSending) return;
    if (!go) { fThen.clear(); return; }
    if (fA.fArr->playing()) fA.fArr->stop();
    fSending = true;
    look(true);  // what the others sent comes first
    changed();
  });
}

void Together::sendNow() {
  if (fA.fDevices) fA.fDevices->flush();
  fA.settlePlugs();
  if ((fSong->dirty() || fT->path != fSong->path) && !fA.fArr->save()) return endSend(false);
  fT->s.heard({}, cuts());
  std::vector<std::string> ids;
  const std::vector<std::string> unsent = fT->s.unsent(cuts());
  const std::string tempo = tempoKey(fSong->value());
  for (size_t i = 0; i < fSong->tracks.size(); ++i) {
    const song::Track& t = fSong->tracks[i];
    auto r = fT->s.recs.find(t.id);
    auto c = cuts().parts.find(t.id);
    if (t.group || t.bus || t.clips.empty() || c == cuts().parts.end()) continue;
    const bool changed = std::count(unsent.begin(), unsent.end(), t.id) && fT->s.changed(t.id, cuts());
    // only its name or its fader: the sound it has is right. An untouched one is made again when the tempo is another one and somebody needs it
    const bool right = r != fT->s.recs.end() && !r->second.part.sound.empty() && r->second.tone == c->second.toneHash && r->second.part.soundOf == r->second.part.piece && r->second.part.tempo == tempo;
    const bool needed = r != fT->s.recs.end() && !r->second.part.sound.empty() && (free() || fT->s.holds(t.id)) && r->second.part.tempo != tempo && (fT->others || !lacking(t.id).empty());
    if (right || !(changed || needed) || fSong->devicesMissing((int)i)) continue;  // (without its devices the old sound is the better one)
    ids.push_back(t.id);
  }
  const std::vector<std::string> returns = returnsToRender();
  if (ids.empty() && returns.empty()) return soundsCame(true, {});
  fRendering = true;
  std::map<std::string, std::string> of;
  for (auto& id : ids) of[id] = cuts().parts.at(id).pieceHash;
  auto got = [this, w = fW, of, returns](bool go, Sounds s) {
    fRendering = false;
    if (w != fW) return;
    if (!go) return endSend(false);
    for (auto& x : s) if (std::count(returns.begin(), returns.end(), x.first)) fReturns[x.first] = std::move(x.second);
    // (a track that was changed since has no sound yet)
    s.erase(std::remove_if(s.begin(), s.end(), [&](auto& x) { auto c = cuts().parts.find(x.first); return !of.count(x.first) || c == cuts().parts.end() || c->second.pieceHash != of.at(x.first); }), s.end());
    soundsCame(true, std::move(s));
  };
  if (render) {
    std::vector<std::string> all = ids;
    all.insert(all.end(), returns.begin(), returns.end());
    return render(all, got);
  }
  files::FileServices* f = fA.fFiles2.get();
  files::FileServices::TrackRender how;
  how.only = ids;
  how.preFader = how.flac = true;
  how.returns = returns;
  f->renderTracks(how, [f, got](const std::vector<files::Exporter::Stem>& files) {
    Sounds s;
    for (auto& x : files) if (std::string b; frame::readFile(x.file, &b)) s.push_back({x.track, std::move(b)});
    got(!f->renderCancelled(), std::move(s));
  });
}

void Together::soundsCame(bool, Sounds sounds) {
  if (fSong->dirty() && !fA.fArr->save()) return endSend(false);
  State& s = fT->s;
  s.heard({}, cuts());
  const std::vector<std::string> all = s.unsent(cuts());
  if (!all.empty() || !sounds.empty()) {
    State next;
    personOf(s, cuts(), true, next);
    s = std::move(next);
    for (const std::string& id : all) {
      auto c = cuts().parts.find(id);
      auto r = s.recs.find(id);
      if (c == cuts().parts.end() || r == s.recs.end()) { fT->saved.erase(id); continue; }
      fOut.pieces[c->second.pieceHash] = fm::json::toText(c->second.piece);
      fOut.pieces[c->second.extraHash] = fm::json::toText(c->second.extra);
    }
    for (auto& [id, bytes] : sounds) {
      auto r = s.recs.find(id);
      if (bytes.empty() || r == s.recs.end()) continue;
      r->second.part.sound = shaOf(bytes);
      r->second.part.soundOf = r->second.part.piece;
      r->second.part.tempo = tempoKey(fSong->value());
      double end = 0;
      if (const int i = fSong->trackIndex(id); i >= 0) for (auto& c : fSong->tracks[(size_t)i].clips) end = std::max(end, c.start + c.len);
      r->second.part.secs = fSong->tempo.secOf(end);
      fOut.pieces[r->second.part.sound] = std::move(bytes);
    }
    for (const std::string& id : all) if (auto r = s.recs.find(id); r != s.recs.end()) fT->saved[id] = r->second;
    fT->pending = true;
    store();
  }
  writeOthers([this] { publish(); });
}

// my file, after everything it names
void Together::publish() {
  State next;
  Person p = personOf(fT->s, cuts(), false, next);
  fT->s = std::move(next);
  fT->pending = true;
  store();  // the number is used from now on, whatever happens
  p.on = fA.fCloud ? fA.fCloud->keeper().computer() : "";
  p.app = FN_APP_VERSION;
  p.time = wall();
  p.have = have();
  p.wrote = fT->wrote;
  std::map<std::string, Value> here;
  for (auto& [id, c] : cuts().parts) { here[c.pieceHash] = c.piece; here[c.extraHash] = c.extra; }
  std::map<std::string, std::string> files;  // sound -> where it lies in the song's file
  for (auto& [id, a] : fSong->audio) files[id] = a.part;
  fRuns = true;
  run([this, w = fW, p, out = fOut, here, files, path = fSong->path]() mutable -> std::function<void()> {
    Answer a;
    std::string file;
    fm::zip::Reader zip;
    bool opened = false;
    auto soundOf = [&](const std::string& id) {
      if (auto i = out.sounds.find(id); i != out.sounds.end()) return i->second;
      std::string err, b;
      if (!std::exchange(opened, true) && frame::readFile(path, &file)) zip.open(file, err);
      if (auto i = files.find(id); i != files.end() && !file.empty() && zip.find(i->second)) zip.get(i->second, (size_t)4 << 30, b, err);
      return b;
    };
    auto there = [&](const std::string& h) {  // a piece that only has a name yet
      if (h.empty() || w->share->has(h)) return true;
      std::string name;
      if (auto i = out.pieces.find(h); i != out.pieces.end()) a = w->share->put(i->second, name);
      else if (auto k = here.find(h); k != here.end()) a = w->share->put(fm::json::toText(k->second), name);
      else return false;
      return (bool)a;
    };
    for (auto* L : {&p.parts, &p.offers})
      for (auto& [id, x] : *L) {
        if (!a) break;
        bool whole = there(x.piece) && there(x.extra);
        for (auto s = x.sounds.begin(); a && whole && s != x.sounds.end();) {
          if (!s->second.empty() && w->share->has(s->second)) { ++s; continue; }
          const std::string b = soundOf(s->first);
          if (b.empty()) { s = x.sounds.erase(s); continue; }  // a sample that is missing here too
          a = w->share->put(b, s->second);
          ++s;
        }
        if (a && !there(x.sound)) { x.sound.clear(); x.soundOf.clear(); x.secs = 0; }
        if (a && !whole) x.piece = x.extra = x.sound = x.soundOf = "", x.rev.clear(), x.sounds.clear();  // it is nowhere any more: better none than one that never comes
      }
    if (a) a = w->share->write(p);
    return [this, w, p, a, notes = w->share->notes()] {
      fRuns = false;
      if (w != fW) return other();
      fLast = a;
      const bool sent = fSending;
      if (a) {
        fT->pending = false;
        fT->pieces = notes;
        fT->haveSha = shaOf(fm::json::toText(p.have));
        fOut = {};
        auto fill = [&](std::map<std::string, Rec>& L) {
          for (auto& [id, r] : L) if (auto x = p.parts.find(id); x != p.parts.end() && x->second.piece == r.part.piece) r.part.sounds = x->second.sounds;
        };
        fill(fT->s.recs);
        fill(fT->saved);
        for (auto& [id, o] : fT->s.offers) if (auto x = p.offers.find(id); x != p.offers.end()) o.sounds = x->second.sounds;
        store();
        if (sent) fA.fUi.notify("Sent to " + str(u8(fT->folder).filename()), 1);
      } else {
        fA.fUi.notify((a.err.empty() ? "Folder can't be written" : a.err) + ". It goes with the next look", 2);
      }
      if (fLeaving) return left();
      refresh();
      if (sent) { endSend((bool)a); changed(); }
      if (a) proceed();
    };
  });
}

// ---------------------------------------------------------------- who has what
void Together::said(const std::string& part, const char* kind, const std::string& to) {
  if (!fT || fT->newer || free()) return;
  State& s = fT->s;
  s.heard({}, cuts());
  Say& x = s.says[part];
  const int64_t n = s.next();
  if (std::string(kind) == "ask") x.ask = n;
  else { x.n = n; x.kind = kind; x.to = to; x.ask = 0; }
  s.heard({}, cuts());
  fT->pending = true;
  if (!fPlan.any()) fPlan = planOf(s, cuts());
  store();
  refresh();
  proceed();
}
void Together::take(const std::string& part) {
  if (!fT) return;
  const Holder h = fT->s.holder(part);
  if (h.by.empty() && !h.gone) said(part, "have");
}
void Together::give(const std::string& part, const std::string& to) {
  if (!fT || !fT->s.holds(part)) return;
  if (fA.fDevices) fA.fDevices->flush();
  fA.settlePlugs();
  if (!fT->s.changed(part, cuts())) return said(part, "give", to);
  fAsk = ui::openDialog(fA.fUi, "Send your changes first?", "“" + partName(part) + "” has changes that are not sent", {"Cancel", "Send and give"}, [this, part, to](int i) {
    fAsk = nullptr;
    if (i == 1) send([this, part, to] { said(part, "give", to); });
  });
}
void Together::ask(const std::string& part) {
  if (!fT) return;
  const Holder h = fT->s.holder(part);
  if (!h.gone && !h.by.empty() && !fT->s.isMe(h.by)) said(part, "ask");
}
void Together::seize(const std::string& part) {
  if (!fT) return;
  const std::vector<std::string> a = fT->s.asking(part);
  if (std::find(a.begin(), a.end(), fT->s.me) != a.end()) said(part, "seize");
}
void Together::notNow(const std::string& part) { if (fT && fT->s.holds(part)) said(part, "have"); }

std::vector<std::string> Together::people() const {
  std::vector<std::string> v;
  if (!fT) return v;
  v.push_back(fT->s.myName);
  for (auto& [id, p] : fT->s.people) if (!fT->s.isMe(id) && std::find(v.begin(), v.end(), p.name) == v.end()) v.push_back(p.name);
  return v;
}

void Together::refresh() {
  if (!fT) return;
  State& s = fT->s;
  fLocked.clear();
  std::map<std::string, std::string> who;
  for (const std::string& id : s.known()) {
    if (!s.locked(id)) continue;
    const Holder h = s.holder(id);
    fLocked.insert(id);
    if (id != kSong && !h.by.empty()) who[id] = s.nameOf(h.by);
  }
  if (!s.free()) for (auto& t : fPlan.takes) fLocked.insert(t.part);
  fA.fArr->setHolders(std::move(who));
  const auto u = s.unsent(cuts());
  fUnsent = {u.begin(), u.end()};
  readOffers();
  share();
  stand();
  changed();
}

// ---------------------------------------------------------------- offers
std::string Together::who(const Offer& o) const {
  if (!o.set.empty()) {
    auto s = fT->sets.find(o.set);
    return s == fT->sets.end() ? "" : s->second.who.empty() ? setName(s->second) : s->second.who;
  }
  std::vector<std::string> n;
  for (const std::string& id : o.by) if (const std::string x = fT->s.isMe(id) ? "You" : fT->s.nameOf(id); std::find(n.begin(), n.end(), x) == n.end()) n.push_back(x);
  return n.size() == 2 ? n[0] + " and " + n[1] : listed(n, 2);
}
std::string Together::words(const Offer& o) const {
  if (!o.set.empty()) return o.say;
  if (o.gone) return "deleted";
  if (o.fresh) return "new";
  const auto p = fPieces.find(o.what.piece), x = fPieces.find(o.what.extra);
  const auto c = fCuts.parts.find(o.part);
  return p == fPieces.end() || x == fPieces.end() || c == fCuts.parts.end() ? "" : changedWords(&c->second, p->second, x->second);
}

void Together::readOffers() {
  fOffers = fT->newer ? std::vector<Offer>() : offersOf(fT->s, cuts());
  readSets();
  if (fListen && std::none_of(fOffers.begin(), fOffers.end(), [&](const Offer& o) { return listens(o); })) stopListening();
  std::set<std::string> need, here;
  for (const Offer& o : fOffers)
    if (!o.gone && o.set.empty()) for (const std::string& h : {o.what.piece, o.what.extra}) { here.insert(h); if (!fPieces.count(h) && !fNoPiece.count(h)) need.insert(h); }
  for (auto it = fPieces.begin(); it != fPieces.end();) it = here.count(it->first) ? std::next(it) : fPieces.erase(it);
  // said once for each version
  std::map<std::string, std::vector<std::string>> news;
  for (const Offer& o : fOffers) {
    if (!o.set.empty()) {
      if (fTold.insert("s" + fT->s.song + o.set + o.part + o.mark).second) news[who(o)].push_back(o.name.empty() ? partName(o.part) : o.name);
      continue;
    }
    if (std::all_of(o.by.begin(), o.by.end(), [&](const std::string& id) { return fT->s.isMe(id); })) continue;
    std::string key = "o" + fT->s.song + o.part + (o.gone ? "-" : "");
    for (auto& [p, n] : o.what.rev) key += p + std::to_string(n);
    if (fTold.insert(key).second) news[who(o)].push_back(partName(o.part));
  }
  for (auto& [w, parts] : news) fA.fUi.notify(w + (w.find(" and ") == std::string::npos ? " offers " : " offer ") + listed(parts), 1);
  if (need.empty()) return;
  for (auto& h : need) fNoPiece.insert(h);  // asked for: not twice before the next look
  ++fExtra;
  run([this, w = fW, need]() -> std::function<void()> {
    std::map<std::string, Value> got;
    for (auto& h : need) if (Value v; readValue(*w->share, h, v)) got[h] = v;
    return [this, w, got] {
      --fExtra;
      if (w != fW) return;
      for (auto& [h, v] : got) { fPieces[h] = v; fNoPiece.erase(h); }
      changed();
    };
  });
}

void Together::takeOffer(const Offer& offer) {
  if (fT && fSong && !fT->newer && !offer.set.empty()) return takeSet(Offer(offer));
  if (!fT || !fSong || fT->newer || offer.by.empty()) return;
  const Offer o = offer;  // (the list it is in is made again)
  if (quiet()) return fA.fUi.notify("Stop recording or Live first", 2);
  if (fSong->liveOn) return fA.fUi.notify("Leave Live page first", 2);
  stopListening();
  if (fA.fDevices) fA.fDevices->flush();
  State& s = fT->s;
  s.heard({}, cuts());
  s.chosen[o.part] = o.by[0];
  fPlan = planOf(s, cuts());
  if (!fPlan.any()) { s.chosen.erase(o.part); return refresh(); }
  takeIn();
}
void Together::leaveOffer(const Offer& offer) {
  if (!fT || fT->newer) return;
  const Offer o = offer;
  if (listens(o)) stopListening();
  if (!o.set.empty()) return leaveSet(o);
  together::leaveOffer(fT->s, o);
  fT->s.heard({}, cuts());
  fPlan = planOf(fT->s, cuts());
  fT->pending = true;  // the other one sees it
  store();
  refresh();
  proceed();
}
std::string Together::otherwise(const std::string& part) const {
  if (!free()) return "";
  std::vector<std::string> other, kept;
  const auto r = fT->s.recs.find(part);
  for (auto& [id, p] : fT->s.people) {
    if (fT->s.isMe(id)) continue;
    auto& L = together::kept(fT->s, part, id) ? kept : other;
    const auto x = p.parts.find(part);
    if (x == p.parts.end() || x->second.piece.empty()) {
      if (x == p.parts.end() || x->second.rev.empty()) continue;  // not there yet
    } else if (r != fT->s.recs.end() && x->second.piece == r->second.part.piece && x->second.extra == r->second.part.extra) {
      continue;
    }
    if (std::find(L.begin(), L.end(), p.name) == L.end()) L.push_back(p.name);
  }
  if (!kept.empty()) return listed(kept, 2) + " kept " + (kept.size() > 1 ? "theirs" : "own version");
  return other.empty() ? "" : "Differs from " + listed(other, 2);
}
void Together::setMode(bool on) {
  if (!fT || fT->newer || fT->s.free() == on || busy()) return;
  State& s = fT->s;
  s.setMode(on ? "offers" : "turns");
  s.chosen.clear();
  s.heard({}, cuts());
  fPlan = planOf(s, cuts());
  fT->pending = true;
  store();
  refresh();
  proceed();
}

Sign Together::sign() const {
  if (!fT) return Sign::None;
  if (fPlan.any() || !fOffers.empty()) return Sign::New;
  return !fUnsent.empty() || (fT->pending && !fLast) ? Sign::NotSent : Sign::InPlace;
}
std::string Together::signText() const {
  switch (sign()) {
    case Sign::New: {
      std::vector<std::string> n;
      if (!fPlan.any()) {
        for (auto& o : fOffers) if (const std::string x = who(o); std::find(n.begin(), n.end(), x) == n.end()) n.push_back(x);
        return std::to_string(fOffers.size()) + (fOffers.size() == 1 ? " offer" : " offers") + " from " + listed(n, 2) + (fUnsent.empty() ? "" : ", " + std::to_string(fUnsent.size()) + " not sent");
      }
      for (auto& t : fPlan.takes) if (const std::string x = fT->s.nameOf(t.by); std::find(n.begin(), n.end(), x) == n.end()) n.push_back(x);
      return "New from " + (n.empty() ? "others" : listed(n, 2)) + ". Click to take it in";
    }
    case Sign::NotSent: return fUnsent.empty() ? "Not sent" : std::to_string(fUnsent.size()) + " not sent";
    case Sign::InPlace: return "Work together: all sent";
    default: return "";
  }
}
std::string Together::line() const {
  if (!fSaid.empty()) return fSaid;
  if (!fT) return "";
  if (fRendering) return "Rendering finished sound…";
  if (fSending) return "Sending…";
  if (!fLast) return fLast.err;
  if (fT->newer) return "Somebody uses a newer Fortuan. Update to go on";
  if (fWaiting) return "Still arriving: " + std::to_string(fWaiting) + (fWaiting == 1 ? " file" : " files");
  if (fHalves) return "Still arriving";
  return "";
}
void Together::openOrTake() { if (fPlan.any()) takeIn(); else open(); }

// ---------------------------------------------------------------- start, join, leave
void Together::start(const std::string& shared) {
  song::Song* s = song();
  if (shared.empty() || fBusy || fT || !s) return;
  if (Share::find(shared) == shared) return join(shared);  // the folder of a song: that one
  if (trimmed(myName()).empty()) { fSaid = "Type your name first"; return changed(); }
  if (s->path.empty()) return fA.fFiles2->saveAs([this, shared](bool ok) { fA.showTabs(); if (ok) start(shared); });
  setName(myName());
  std::string me = fA.frame().prefs.text("together.id");
  if (!personId(me)) fA.frame().prefs.set("together.id", Json(me = newPersonId()));
  SongInfo info;
  info.song = newPersonId();
  info.name = s->name;
  info.by = me;
  fBusy = true;
  fSaid = "Making folder…";
  run([this, shared, info, s]() -> std::function<void()> {
    const std::string folder = Share::freshName(shared, info.name);
    Share sh(folder);
    const Answer a = sh.start(info);
    return [this, a, folder, info, s] {
      fBusy = false;
      fSaid = a.err;
      if (a && song() == s) {
        load();
        Tied t;
        t.folder = folder;
        t.path = s->path;
        t.name = s->name;
        t.s.song = info.song;
        t.s.me = info.by;
        t.s.myName = fA.frame().prefs.text("together.name");
        Tied& k = fSongs[info.song] = std::move(t);
        detach();
        fT = &k;
        tie(*s);
        attach(k, *s, true);
        fT->path.clear();  // its file does not say so yet: Send saves it
        send();
      }
      changed();
    };
  });
  changed();
}

void Together::join(const std::string& picked, bool sameName) {
  if (picked.empty() || fBusy) return;
  if (trimmed(myName()).empty()) { fSaid = "Type your name first"; return changed(); }
  setName(trimmed(fT ? fA.frame().prefs.text("together.name") : myName()));
  fBusy = true;
  fSaid = "Reading folder…";
  run([this, picked, sameName, t = now()]() -> std::function<void()> {
    auto sh = std::make_shared<Share>(Share::find(picked));
    SongInfo info;
    Look l;
    Answer a = sh->folder().empty() ? Answer{Answer::Missing, "No shared song in this folder"} : sh->info(info);
    if (a) { l = sh->look(info.song, "", {}, t); a = l.answer; }
    if (a && (l.newer || info.newer)) a = {Answer::Refused, "This song needs a newer Fortuan"};
    if (a && l.came.empty()) a = {Answer::Missing, "Still arriving: try again when your folder is in sync"};
    return [this, sh, info, l = std::move(l), a, sameName, picked]() mutable {
      fBusy = false;
      fSaid = a.err;
      if (!a) return changed();
      load();
      std::error_code ec;
      song::Song* here = song();
      if (auto k = fSongs.find(info.song); k != fSongs.end()) {
        k->second.folder = sh->folder();  // it may have been moved
        if (fs::exists(u8(k->second.path), ec)) {
          const std::string path = k->second.path;
          store();
          if (here && samePath(here->path, path)) { detach(); songShown(); return; }
          fA.openSong(path);
          return changed();
        }
        if (fT == &k->second) detach();
        fSongs.erase(k);
      }
      State s;
      s.song = info.song;
      s.myName = fA.frame().prefs.text("together.name");
      s.me = fA.frame().prefs.text("together.id");
      for (auto& p : l.came) {
        s.people[p.id] = p;
        s.me = p.id == s.me ? "" : s.me;
      }
      if (!personId(s.me)) fA.frame().prefs.set("together.id", Json(s.me = newPersonId()));
      if (!sameName)
        for (auto& [id, p] : s.people)
          if (s.isMe(id)) {
            fSaid.clear();
            fSameFolder = picked;
            if (onSameName) onSameName(p.name);
            return changed();
          }
      Tied t;
      t.folder = sh->folder();
      t.s = s;
      if (here && !here->path.empty() && text(here->value().get("tog").get("song")) == info.song) {  // the song is here already, without its notes
        t.path = here->path;
        t.name = here->name;
        t.s.at = (int64_t)here->value().get("tog").get("at").num();
        Tied& k = fSongs[info.song] = std::move(t);
        detach();
        attach(k, *here, true);
        store();
        return changed();
      }
      const Plan plan = planOf(s, {});
      std::map<std::string, std::string> after;
      const std::vector<std::string> order = orderFor(s, &after);
      const std::string name = cloud::safeFileName(info.name.empty() ? "Song" : info.name);
      const std::string dir = fA.fCloud ? fA.fCloud->songFolder() : fA.frame().prefs.text("project.folder");
      fBusy = true;
      fSaid = "Reading song…";
      run([this, sh, plan, after, order, name, dir, t]() mutable -> std::function<void()> {
        Answer a;
        Coming in;
        in.order = order;
        in.dead = t.s.dead({}, plan);
        fm::pf::SaveInfo info;
        std::map<std::string, std::string> have, view;  // sound id -> what is in it; plug-in -> its settings
        std::map<std::string, Rec> recs;
        for (auto& x : plan.takes) {
          Coming::One o;
          if (a = readValue(*sh, x.what.piece, o.piece); !a) break;
          if (a = readValue(*sh, x.what.extra, o.extra); !a) break;
          if (auto f = after.find(x.part); f != after.end()) o.after = f->second;
          std::map<std::string, std::string> names;
          for (auto& [id, h] : x.what.sounds) {
            std::string as = id;
            if (auto i = have.find(id); i != have.end()) { if (i->second == h) continue; names[id] = as = newSound(); }
            song::Audio au = soundFrom(as, o.extra.get("snd").get(id));
            fm::pf::SaveInfo::Part P;
            std::string got;
            if (a = sh->get(h, got); !a) break;
            P.bytes = std::move(got);
            P.name = au.part;
            P.audio = fm::objWith(fm::objWith(soundValue(au), fm::key("id"), Value::str(as)), fm::key("part"), Value::str(au.part));
            info.parts.push_back(std::move(P));
            have[as] = h;
          }
          if (!a) break;
          each(o.extra.get("plugs"), [&](const std::string& k, const Value& v) { view[k] = text(v); });
          if (!names.empty()) { o.piece = renamed(o.piece, names); o.extra = renamed(o.extra, names); }
          Rec r;
          r.part = x.what;
          r.part.say = {};
          recs[x.part] = std::move(r);
          in.parts[x.part] = std::move(o);
        }
        std::string path;
        if (a) {
          Value root = fm::objWith(layInto(fm::emptyObj(), in), fm::key("tog"), togOf(t.s.song, 1));
          fm::ObjBuilder P;
          for (auto& [k, st] : view) P.set(fm::key(k), fm::objWith(fm::emptyObj(), fm::key("st"), Value::str(st)));
          std::error_code ec;
          fs::create_directories(u8(dir), ec);
          path = freeFile(dir, name);
          info.name = name;
          info.version = "native";
          info.noHistory = true;
          fm::pf::PieceCache cache;
          std::string err;
          if (!fm::pf::save(path, root, fm::objWith(fm::emptyObj(), fm::key("plugs"), P.build()), nullptr, info, cache, err, 0)) a = {Answer::Failed, "Song can't be written: " + err};
        }
        return [this, a, path, name, recs, t]() mutable {
          fBusy = false;
          fSaid = a.err;
          if (!a) return changed();
          t.path = path;
          t.name = name;
          t.s.recs = recs;
          t.s.at = 1;
          t.savedAt = 1;
          t.pending = true;
          t.s.order = {};
          fSongs[t.s.song] = std::move(t);
          store();
          if (fA.openSong(path)) { fA.frame().session.project = path; fA.frame().session.addRecent(path); }
          changed();
        };
      });
      changed();
    };
  });
  changed();
}

void Together::leave() {
  if (!fT || fRuns || fSending) return;
  // what I have is free then
  State& s = fT->s;
  std::vector<std::string> mine;
  for (const std::string& id : s.known()) if (s.holds(id)) mine.push_back(id);
  for (const std::string& id : mine) { Say& x = s.says[id]; x.n = s.next(); x.kind = "give"; x.to.clear(); x.ask = 0; }
  fLeaving = true;
  if (fLast && !fT->newer) publish();
  else left();
}
void Together::left() {
  fLeaving = false;
  if (!fT) return;
  const std::string id = fT->s.song;
  song::Song* s = fSong;
  detach();
  fSongs.erase(id);
  store();
  sweep();
  s->finished.clear();
  s->listenTo.reset();
  s->layIn([](const Value& root) { return root.find(fm::key("tog")) ? fm::objWithout(root, fm::key("tog")) : root; });
  fA.fArr->setHolders({});
  fA.fArr->edited(false);
  changed();
}

// ---------------------------------------------------------------- closing
bool Together::holds(std::function<void()> then) {
  if (fGo || !fT || !fSong || !fLast || fT->newer || quiet()) return false;
  if (fAsk && fA.fUi.hasLayer(fAsk)) return true;
  if (fA.fDevices) fA.fDevices->flush();
  if (!fA.fArr->playing()) fA.settlePlugs();
  const std::vector<std::string> u = fT->s.unsent(cuts());
  if (u.empty()) return false;
  std::vector<std::string> names;
  for (auto& id : u) names.push_back(partName(id));
  auto go = [this, then] { fGo = true; then(); fGo = false; };
  fA.fHost.toFront();
  fAsk = ui::openDialog(fA.fUi, "Send changes first?", "The others don't have them yet:\n" + listed(names, 6), {"Cancel", "Don't send", "Send"}, [this, go](int i) {
    fAsk = nullptr;
    if (i == 1) go();
    if (i == 2) send(go);
  });
  return true;
}

void Together::finish() {
  for (int i = 0; i < 400; ++i) {
    if (fJobs) fJobs->wait();
    pump();
    if (!fRuns && !fBusy && !fRendering && !fExtra) return;
  }
}

}  // namespace fn::together
