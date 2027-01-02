// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: songs in the user's own cloud, the part without windows (keeper.h, docs/native-ui/cloud.md).
#include "cloud/keeper.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>

#include "ai/net.h"
#include "core/safe_text.h"
#include "frame/store.h"
#include "zip.h"

namespace fn::cloud {
namespace fs = std::filesystem;
using frame::Json;
namespace {
constexpr size_t kPiece = 8 << 20, kOwn = 32 << 10;  // the biggest piece; a part of the song this big is a piece of its own
constexpr double kKeepOld = 2 * 86400;               // another computer may still be reading the state before
const char* const kNote =
    "Fortuan keeps songs here so that your computers share them.\n"
    "Each song lies in pieces, so please don't move or rename anything.\n"
    "The songs themselves are ordinary .421 files on your computers.\n";

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
double wall() { return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count(); }
std::string shaOf(std::string_view s) { return ai::sha256(s.data(), s.size()); }

std::string newId() {
  static const char* H = "0123456789abcdef";
  std::random_device d;
  std::string s;
  for (int i = 0; i < 20; ++i) s += H[d() & 15];
  return s;
}
std::string stampOf(const std::string& path) {
  std::error_code ec;
  const auto size = fs::file_size(u8(path), ec);
  if (ec) return "";
  const auto t = fs::last_write_time(u8(path), ec);
  return ec ? "" : std::to_string(size) + "." + std::to_string((long long)t.time_since_epoch().count());
}
std::string nameOf(const std::string& path) { return str(u8(path).stem()); }
bool hexId(const std::string& s, size_t lo, size_t hi) { return s.size() >= lo && s.size() <= hi && s.find_first_not_of("0123456789abcdef") == std::string::npos; }

Json seenJson(const Seen& s) {
  Json j = Json::object();
  for (auto& [k, n] : s) j.set(k, Json((double)n));
  return j;
}
bool readSeen(const Json* j, Seen& s) {
  if (!j || j->type != Json::Obj || j->o.size() > 500) return false;
  for (auto& [k, v] : j->o) {
    const double n = v.num(-1);
    if (!hexId(k, 8, 40) || !(n >= 1 && n < 1e15) || n != std::floor(n)) return false;
    s[k] = (int64_t)n;
  }
  return true;
}
void merge(Seen& into, const Seen& s) { for (auto& [k, n] : s) into[k] = std::max(into[k], n); }

// the song that a state becomes when both are kept: every computer that finds the two makes the same one
std::string copyOf(const std::string& song, const Seen& seen) { return shaOf(song + seenJson(seen).dump()).substr(0, 20); }
std::string copyNameOf(const std::string& name, const std::string& on) {
  const std::string end = " (" + (on.empty() ? std::string("other computer") : on) + ")";
  return name.size() > end.size() && name.compare(name.size() - end.size(), end.size(), end) == 0 ? name : name + end;
}
std::string freePath(const fs::path& dir, const std::string& name) {
  std::error_code ec;
  fs::path p = dir / u8(name + ".421");
  for (int n = 2; fs::exists(p, ec); ++n) p = dir / u8(name + " " + std::to_string(n) + ".421");
  return str(p);
}
bool writeWhole(const std::string& path, const std::string& data) {
  std::ofstream f(u8(path), std::ios::binary | std::ios::trunc);
  f.write(data.data(), (std::streamsize)data.size());
  f.close();
  return !f.fail();
}
}  // namespace

// ---------------------------------------------------------------- the parts
Order orderOf(const Seen& a, const Seen& b) {
  bool more = false, less = false;
  auto at = [](const Seen& s, const std::string& k) { auto i = s.find(k); return i == s.end() ? (int64_t)0 : i->second; };
  for (auto& [k, n] : a) { more |= n > at(b, k); less |= n < at(b, k); }
  for (auto& [k, n] : b) less |= n > at(a, k);
  return more && less ? Order::Apart : more ? Order::After : less ? Order::Before : Order::Same;
}

std::string headText(const Head& h) {
  Json j = Json::object(), p = Json::array();
  for (auto& x : h.pieces) { Json q = Json::array(); q.push(Json(x.hash)); q.push(Json((double)x.size)); p.push(std::move(q)); }
  j.set("fortuan", Json(1)).set("song", Json(h.song)).set("name", Json(h.name)).set("by", Json(h.by)).set("on", Json(h.on)).set("time", Json(h.time));
  if (h.gone) j.set("gone", Json(true));
  j.set("size", Json((double)h.size)).set("sha", Json(h.sha)).set("seen", seenJson(h.seen)).set("pieces", std::move(p));
  return j.dump();
}

bool readHead(const std::string& text, Head& h) {
  bool ok = false;
  const Json j = Json::parse(text, &ok);
  if (!ok || j.getNum("fortuan") != 1) return false;
  h.song = j.get("song"); h.by = j.get("by"); h.sha = j.get("sha");
  h.name = safeFileName(j.get("name")); h.on = j.get("on").substr(0, 80);
  h.time = j.getNum("time");
  h.gone = j.find("gone") && j.find("gone")->boolean();
  const double size = j.getNum("size");
  if (!hexId(h.song, 8, 40) || !hexId(h.by, 8, 40) || !readSeen(j.find("seen"), h.seen) || h.seen.empty()) return false;
  if (h.gone) return true;
  if (!hexId(h.sha, 64, 64) || !(size > 0 && size < 1e11)) return false;
  h.size = (int64_t)size;
  const Json* p = j.find("pieces");
  int64_t sum = 0;
  if (p) for (const Json& x : p->a) {
    if (x.a.size() != 2) return false;
    const Piece q{x.a[0].str(), (int64_t)x.a[1].num()};
    if (!hexId(q.hash, 64, 64) || q.size <= 0 || q.size > (int64_t)kPiece) return false;
    sum += q.size;
    h.pieces.push_back(q);
  }
  return sum == h.size;
}

std::vector<std::string_view> cutSong(std::string_view file) {
  std::vector<std::string_view> out;
  auto add = [&](size_t a, size_t b) { for (; a < b; a += kPiece) out.push_back(file.substr(a, std::min(kPiece, b - a))); };
  fm::zip::Reader z;
  std::string err;
  size_t at = 0;
  if (z.open(file, err)) {
    std::vector<std::pair<size_t, size_t>> big;
    for (auto& e : z.entries()) if (e.csize >= kOwn) big.push_back({(size_t)e.data, (size_t)(e.data + e.csize)});
    std::sort(big.begin(), big.end());
    for (auto& [a, b] : big) { add(at, a); add(a, b); at = b; }
  }
  add(at, file.size());
  return out;
}

std::string safeFileName(const std::string& name) {
  std::string s;
  for (char c : name) s += std::string("/\\:*?\"<>|").find(c) != std::string::npos || (unsigned char)c < 32 || c == 127 ? '-' : c;
  if (s.size() > 120) { s.resize(120); while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back(); if (!s.empty() && (unsigned char)s.back() >= 0xC0) s.pop_back(); }
  while (!s.empty() && (s.back() == '.' || s.back() == ' ')) s.pop_back();
  while (!s.empty() && (s.front() == '.' || s.front() == ' ')) s.erase(0, 1);
  std::string up;
  for (char c : s.substr(0, s.find('.'))) up += (char)std::toupper((unsigned char)c);
  static const std::set<std::string> no = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
  if (no.count(up)) s = "_" + s;
  return s.empty() ? "Song" : s;
}

// ---------------------------------------------------------------- what is remembered
Keeper::Keeper(std::string file) : fFile(std::move(file)) { load(); }

void Keeper::load() {
  std::string t;
  fAll = frame::readFile(fFile, &t) ? Json::parse(t) : Json::object();
  if (fAll.type != Json::Obj) fAll = Json::object();
  fMe = fAll.get("computer");
  if (!hexId(fMe, 8, 40)) fMe = newId();
  if (const Json* o = fAll.find("out")) for (auto& x : o->a) fOut.insert(x.str());
}

// under fM
void Keeper::store() {
  fAll.set("computer", Json(fMe));
  Json out = Json::array();
  for (auto& p : fOut) out.push(Json(p));
  fAll.set("out", std::move(out));
  if (!fPlaceId.empty()) {
    Json songs = Json::object();
    for (auto& [path, e] : fSongs) {
      Json j = Json::object(), old = Json::object();
      for (auto& [h, t] : e.old) old.set(h, Json(t));
      j.set("song", Json(e.song)).set("sha", Json(e.sha)).set("stamp", Json(e.stamp)).set("seen", seenJson(e.seen)).set("old", std::move(old));
      songs.set(path, std::move(j));
    }
    Json places = fAll.find("places") ? *fAll.find("places") : Json::object();
    places.set(fPlaceId, std::move(songs));
    fAll.set("places", std::move(places));
  }
  frame::writeFileAtomic(fFile, fAll.dump());
}

void Keeper::setComputer(const std::string& name) { std::lock_guard<std::mutex> l(fM); fName = utf8::cut(name, 60); }
std::string Keeper::computer() const { std::lock_guard<std::mutex> l(fM); return fName; }
bool Keeper::on() const { std::lock_guard<std::mutex> l(fM); return fP != nullptr; }

void Keeper::use(std::shared_ptr<Place> p, const std::string& key) {
  std::shared_ptr<Place> was;
  { std::lock_guard<std::mutex> l(fM); was = fP; }
  if (was) was->stop();
  std::lock_guard<std::mutex> run(fRun);  // what runs ends first
  std::lock_guard<std::mutex> l(fM);
  fP = std::move(p);
  fKey = key;
  fPlaceId.clear();
  fKnown = false;
  fSongs.clear();
  fHeads.clear();
  fTags.clear();
  fSigns.clear();
  if (!fP) return;
  if (const Json* k = fAll.find("keys")) fPlaceId = k->get(key);  // the place as it was last time: known before it answers
  readSongs();
}

// under fM: the songs of fPlaceId as they were left
void Keeper::readSongs() {
  const Json* ps = fPlaceId.empty() ? nullptr : fAll.find("places");
  const Json* mine = ps ? ps->find(fPlaceId) : nullptr;
  if (!mine) return;
  for (auto& [path, e] : mine->o) {
    if (fOut.count(path)) continue;
    Entry& x = fSongs[path];
    x.song = e.get("song"); x.sha = e.get("sha"); x.stamp = e.get("stamp");
    x.seen.clear();
    readSeen(e.find("seen"), x.seen);
    if (const Json* o = e.find("old")) for (auto& [h, when] : o->o) x.old[h] = when.num();
    const std::string now = stampOf(path);
    if (!now.empty()) fSigns[path] = now == x.stamp ? Sign::InPlace : Sign::Waiting;
  }
}

void Keeper::stop() {
  fStop = true;
  std::shared_ptr<Place> p;
  { std::lock_guard<std::mutex> l(fM); p = fP; }
  if (p) p->stop();
}

void Keeper::say(const std::string& path, Sign s) {
  {
    std::lock_guard<std::mutex> l(fM);
    Sign& was = fSigns[path];
    if (was == s) return;
    was = s;
  }
  if (moved) moved();
}

// ---------------------------------------------------------------- what the user does
bool Keeper::saved(const std::string& path) {
  std::lock_guard<std::mutex> l(fM);
  if (!fP || path.empty() || fOut.count(path)) return false;
  fSongs[path];
  fSigns[path] = Sign::Waiting;
  store();
  return true;
}
void Keeper::keepOut(const std::string& path, bool out) {
  std::lock_guard<std::mutex> l(fM);
  if (out) { fOut.insert(path); fSongs.erase(path); fSigns.erase(path); }
  else { fOut.erase(path); if (fP) { fSongs[path]; fSigns[path] = Sign::Waiting; } }
  store();
}
bool Keeper::isOut(const std::string& path) const { std::lock_guard<std::mutex> l(fM); return fOut.count(path) != 0; }
Sign Keeper::sign(const std::string& path) const {
  std::lock_guard<std::mutex> l(fM);
  if (!fP) return Sign::None;
  auto i = fSigns.find(path);
  return i == fSigns.end() ? Sign::None : i->second;
}
double Keeper::progress() const { return fPart; }
std::string Keeper::sending() const { std::lock_guard<std::mutex> l(fM); return fSending; }
bool Keeper::unsent() const {
  std::lock_guard<std::mutex> l(fM);
  if (!fP) return false;
  for (auto& [p, s] : fSigns) if (s == Sign::Waiting || s == Sign::Sending) return true;
  return false;
}

std::vector<SongLine> Keeper::songs() const {
  std::lock_guard<std::mutex> l(fM);
  std::vector<SongLine> v;
  std::map<std::string, std::string> here;
  std::error_code ec;
  for (auto& [p, e] : fSongs) if (!e.song.empty() && fs::exists(u8(p), ec)) here[e.song] = p;
  for (auto& [song, hs] : fHeads) {
    const std::vector<Head> tops = topsOf(song);
    if (tops.empty() || tops[0].gone) continue;
    SongLine s{song, tops[0].name, "", tops[0].on, tops[0].time, tops[0].size, Sign::None};
    if (auto i = here.find(song); i != here.end()) {
      s.path = i->second;
      s.name = nameOf(s.path);
      if (auto g = fSigns.find(s.path); g != fSigns.end()) s.sign = g->second;
    }
    v.push_back(std::move(s));
  }
  for (auto& [p, e] : fSongs)
    if (!fHeads.count(e.song) && fs::exists(u8(p), ec)) {
      auto g = fSigns.find(p);
      v.push_back({"", nameOf(p), p, "", wall(), (int64_t)fs::file_size(u8(p), ec), g == fSigns.end() ? Sign::Waiting : g->second});
    }
  std::sort(v.begin(), v.end(), [](const SongLine& a, const SongLine& b) { return a.time != b.time ? a.time > b.time : a.name < b.name; });
  return v;
}

// ---------------------------------------------------------------- the states of a song (under fM, or on the worker)
std::vector<Head> Keeper::topsOf(const std::string& song) const {
  std::vector<Head> v;
  auto it = fHeads.find(song);
  if (it == fHeads.end()) return v;
  for (auto& [by, h] : it->second) {
    bool top = true;
    for (auto& [b2, o] : it->second) {
      const Order r = orderOf(h.seen, o.seen);
      if (r == Order::Before || (r == Order::Same && h.sha == o.sha && h.gone == o.gone && b2 < by)) top = false;
    }
    if (top) v.push_back(h);
  }
  // taken out on one computer and changed on another: the song stays
  if (std::any_of(v.begin(), v.end(), [](const Head& h) { return !h.gone; })) v.erase(std::remove_if(v.begin(), v.end(), [](const Head& h) { return h.gone; }), v.end());
  else if (v.size() > 1) v.resize(1);
  std::sort(v.begin(), v.end(), [](const Head& a, const Head& b) { return a.time != b.time ? a.time < b.time : a.sha < b.sha; });
  return v;
}

int64_t Keeper::nextOf(const std::string& song) const {
  int64_t n = 0;
  if (auto it = fHeads.find(song); it != fHeads.end())
    for (auto& [by, h] : it->second) if (auto s = h.seen.find(fMe); s != h.seen.end()) n = std::max(n, s->second);
  for (auto& [p, e] : fSongs) if (e.song == song) if (auto s = e.seen.find(fMe); s != e.seen.end()) n = std::max(n, s->second);
  return n + 1;
}

// the place says who it is, so that what was sent is remembered for each one
Answer Keeper::findPlace() {
  if (fKnown) return {};
  std::string t;
  Answer a = fP->get("fortuan.json", t);
  if (a.kind == Answer::Missing) {
    const std::string id = newId();
    if (a = fP->put("fortuan.json", Json::object().set("fortuan", Json(1)).set("id", Json(id)).dump()); !a) return a;
    fP->put("Read me.txt", kNote);
    if (a = fP->get("fortuan.json", t); !a) return a;  // another computer may have been quicker
  }
  if (!a) return a;
  const Json j = Json::parse(t);
  if (j.getNum("fortuan") > 1) return {Answer::Failed, "Made by a newer Fortuan. Update this one"};
  if (!hexId(j.get("id"), 8, 40)) return {Answer::Failed, "This place can't be read"};
  std::lock_guard<std::mutex> l(fM);
  fKnown = true;
  if (fPlaceId != j.get("id")) {
    const bool fresh = fPlaceId.empty();
    fPlaceId = j.get("id");
    // the same address with another name: two computers began at once, or it was emptied. What is known here stays
    const Json* ps = fAll.find("places");
    if (fresh || (ps && ps->find(fPlaceId))) readSongs();
    Json keys = fAll.find("keys") ? *fAll.find("keys") : Json::object();
    keys.set(fKey, Json(fPlaceId));
    fAll.set("keys", std::move(keys));
  }
  store();
  return {};
}

Answer Keeper::heads() {
  std::vector<Item> items;
  if (Answer a = fP->list("songs", items); !a) return a;
  std::map<std::string, Tag> tags;
  const double now = wall();
  std::map<std::string, Heads> all;
  for (auto& it : items) {
    const std::string& n = it.name;
    const size_t dot = n.find('.');
    if (dot == std::string::npos || n.size() < 6 || n.compare(n.size() - 5, 5, ".json") != 0 || n.size() < dot + 6) continue;
    const std::string song = n.substr(0, dot), by = n.substr(dot + 1, n.size() - dot - 6);
    if (!hexId(song, 8, 40) || !hexId(by, 8, 40)) continue;  // "… (conflicted copy)" and the like
    const auto t = fTags.find(n);
    const bool same = t != fTags.end() && t->second.tag == it.tag;
    if (same && t->second.sure && fHeads.count(song) && fHeads[song].count(by)) {
      all[song][by] = fHeads[song][by];
      tags[n] = t->second;
      continue;
    }
    std::string text;
    if (Answer a = fP->get("songs/" + n, text); !a) { if (a.kind == Answer::Missing) continue; return a; }
    Head h;
    if (!readHead(text, h) || h.song != song) continue;  // half arrived: the next look reads it again
    h.by = by;
    all[song][by] = std::move(h);
    const double first = same ? t->second.first : now;
    tags[n] = {it.tag, first, std::abs(now - first) >= 3};  // abs: the clock was set back
    if (fStop) return {Answer::Offline, ""};
  }
  std::lock_guard<std::mutex> l(fM);
  fHeads.swap(all);
  fTags.swap(tags);
  return {};
}

Answer Keeper::writeHead(const Head& h) {
  const std::string n = h.song + "." + fMe + ".json";
  if (Answer a = fP->put("songs/" + n, headText(h)); !a) return a;
  std::lock_guard<std::mutex> l(fM);
  fHeads[h.song][fMe] = h;
  fTags.erase(n);  // read again at the next look: it says whether the place really has it
  return {};
}

Answer Keeper::push(const std::string& path, const std::string& bytes, const std::string& song, const std::string& name, const Seen& seen, Head& done) {
  Head h;
  h.song = song; h.by = fMe; h.name = name; h.on = computer(); h.time = wall(); h.size = (int64_t)bytes.size(); h.seen = seen;
  h.sha = shaOf(bytes);
  std::set<std::string> there;
  { std::lock_guard<std::mutex> l(fM); if (auto it = fHeads.find(song); it != fHeads.end()) for (auto& [by, o] : it->second) for (auto& p : o.pieces) there.insert(p.hash); }
  std::vector<std::pair<std::string, std::string_view>> need;
  size_t all = 0, sent = 0;
  for (std::string_view v : cutSong(bytes)) {
    h.pieces.push_back({shaOf(v), (int64_t)v.size()});
    if (there.insert(h.pieces.back().hash).second) { need.push_back({h.pieces.back().hash, v}); all += v.size(); }
    if (fStop) return {Answer::Offline, ""};
  }
  { std::lock_guard<std::mutex> l(fM); fSending = path; }
  fPart = 0;
  say(path, Sign::Sending);
  Answer a;
  for (auto& [hash, v] : need) {
    if (a = fP->put("pieces/" + song + "/" + hash, std::string(v)); !a) break;
    sent += v.size();
    fPart = (double)sent / (double)std::max<size_t>(1, all);
    if (moved) moved();
    if (fStop) { a = {Answer::Offline, ""}; break; }
  }
  if (a) a = writeHead(h);  // last: a state is only there when all of it is
  { std::lock_guard<std::mutex> l(fM); fSending.clear(); }
  if (a) done = std::move(h);
  return a;
}

// a state as a file `part` beside `to`; pieces the file `like` has are not fetched
Answer Keeper::bring(const Head& h, const std::string& like, const std::string& to, std::string& part) {
  std::string have, whole;
  std::map<std::string, std::string_view> mine;
  if (!like.empty() && frame::readFile(like, &have)) for (auto v : cutSong(have)) mine[shaOf(v)] = v;
  whole.reserve((size_t)h.size);
  std::map<std::string, std::pair<size_t, size_t>> got;
  for (auto& p : h.pieces) {
    if (fStop) return {Answer::Offline, ""};
    if (auto m = mine.find(p.hash); m != mine.end()) { whole.append(m->second); continue; }
    if (auto g = got.find(p.hash); g != got.end()) { const std::string again = whole.substr(g->second.first, g->second.second); whole += again; continue; }
    std::string d;
    if (Answer a = fP->get("pieces/" + h.song + "/" + p.hash, d); !a) return a.kind == Answer::Missing ? Answer{Answer::Missing, "Still arriving"} : a;
    if ((int64_t)d.size() != p.size || shaOf(d) != p.hash) return {Answer::Missing, "Still arriving"};
    got[p.hash] = {whole.size(), d.size()};
    whole += d;
  }
  if (shaOf(whole) != h.sha) return {Answer::Failed, "Song in your cloud is damaged"};
  std::error_code ec;
  fs::create_directories(u8(to).parent_path(), ec);
  part = str(u8(to).parent_path() / (".~" + newId() + ".tmp"));
  if (writeWhole(part, whole)) return {};
  fs::remove(u8(part), ec);
  part.clear();
  return {Answer::Full, "Song can't be written here"};
}

// two computers sent states that did not see each other: the earlier save keeps the song, the later one becomes a song beside it
Answer Keeper::keepBoth(const std::string& song, std::vector<Head> tops) {
  Head keep = tops[0];
  for (size_t i = 1; i < tops.size(); ++i) {
    merge(keep.seen, tops[i].seen);
    if (tops[i].sha == keep.sha) continue;
    Head c = tops[i];
    c.song = copyOf(song, tops[i].seen);
    c.name = copyNameOf(tops[i].name, tops[i].on);
    { std::lock_guard<std::mutex> l(fM); if (fHeads.count(c.song)) continue; }
    std::set<std::string> done;
    for (auto& p : c.pieces) {
      if (!done.insert(p.hash).second) continue;
      std::string d;
      Answer a = fP->get("pieces/" + song + "/" + p.hash, d);
      if (a && shaOf(d) != p.hash) a = {Answer::Missing, "Still arriving"};
      if (a) a = fP->put("pieces/" + c.song + "/" + p.hash, d);
      if (!a) return a;
      if (fStop) return {Answer::Offline, ""};
    }
    if (Answer a = writeHead(c); !a) return a;
  }
  return writeHead(keep);
}

// pieces of states that nobody has any more, two days later
void Keeper::sweep(const std::string& path) {
  std::string song;
  std::set<std::string> used;
  std::vector<std::string> away;
  {
    std::lock_guard<std::mutex> l(fM);
    auto e = fSongs.find(path);
    if (e == fSongs.end() || e->second.old.empty()) return;
    song = e->second.song;
    if (auto it = fHeads.find(song); it != fHeads.end()) for (auto& [by, h] : it->second) for (auto& p : h.pieces) used.insert(p.hash);
    for (auto i = e->second.old.begin(); i != e->second.old.end();) {
      if (used.count(i->first)) { i = e->second.old.erase(i); continue; }
      if (wall() - i->second > kKeepOld) away.push_back(i->first);
      ++i;
    }
  }
  for (auto& h : away) {
    if (!hexId(h, 64, 64) || fStop || !fP->remove("pieces/" + song + "/" + h)) return;
    std::lock_guard<std::mutex> l(fM);
    if (auto e = fSongs.find(path); e != fSongs.end()) e->second.old.erase(h);
  }
}

// ---------------------------------------------------------------- one look
Report Keeper::sync(const Rules& rules) {
  Report out;
  std::lock_guard<std::mutex> run(fRun);
  {
    std::lock_guard<std::mutex> l(fM);
    if (!fP || fStop) return out;
  }
  out.answer = findPlace();
  if (out.answer) out.answer = heads();
  std::vector<std::string> paths, both;
  {
    std::lock_guard<std::mutex> l(fM);
    for (auto& [p, e] : fSongs) paths.push_back(p);
    for (auto& [s, h] : fHeads) if (out.answer && topsOf(s).size() > 1) both.push_back(s);
  }
  if (!out.answer) {  // no way there: only what changed here shows
    for (auto& p : paths) {
      std::string was;
      { std::lock_guard<std::mutex> l(fM); was = fSongs[p].stamp; }
      const std::string now = stampOf(p);
      if (!now.empty() && now != was) say(p, Sign::Waiting);
    }
    return out;
  }
  for (auto& s : both) {
    std::vector<Head> tops;
    { std::lock_guard<std::mutex> l(fM); tops = topsOf(s); }
    if (Answer a = keepBoth(s, tops); !a) out.answer = a;
  }

  for (const std::string& path : paths) {
    if (fStop) return out;
    Entry e;
    std::vector<Head> tops;
    bool asked;
    {
      std::lock_guard<std::mutex> l(fM);
      auto it = fSongs.find(path);
      if (it == fSongs.end()) continue;
      e = it->second;
      asked = fAsked.count(path) != 0;
    }
    const std::string stamp = stampOf(path);
    if (stamp.empty()) continue;  // not here now: a drive that is out, or thrown away. The cloud keeps the song
    std::string bytes, sha = e.sha;
    if (stamp != e.stamp) {
      if (!frame::readFile(path, &bytes) || bytes.empty() || stampOf(path) != stamp) { say(path, Sign::Waiting); continue; }
      sha = shaOf(bytes);
      if (sha == e.sha) {
        std::lock_guard<std::mutex> l(fM);
        if (auto it = fSongs.find(path); it != fSongs.end()) it->second.stamp = stamp;
        store();
      }
    }
    if (e.song.empty()) {  // new to the cloud, unless exactly this file is there: carried over by hand, or known under another name here
      std::lock_guard<std::mutex> l(fM);
      std::error_code ec;
      for (auto& [s, hs] : fHeads) {
        const std::vector<Head> t = topsOf(s);
        if (t.size() != 1 || t[0].gone || t[0].sha != sha) continue;
        bool taken = false;
        for (auto i = fSongs.begin(); i != fSongs.end();) {
          if (i->first != path && i->second.song == s) {
            if (fs::exists(u8(i->first), ec)) taken = true;
            else { i = fSongs.erase(i); continue; }  // it was renamed or moved
          }
          ++i;
        }
        if (taken) continue;
        e.song = s; e.sha = sha; e.seen = t[0].seen; e.stamp = stamp;
        break;
      }
      if (e.song.empty()) e.song = newId();
      if (auto it = fSongs.find(path); it != fSongs.end()) it->second = e;
      store();
    }
    { std::lock_guard<std::mutex> l(fM); tops = topsOf(e.song); }
    const bool changed = sha != e.sha, any = !tops.empty();
    const Head top = any ? tops[0] : Head();
    const Order o = any ? orderOf(top.seen, e.seen) : Order::Before;
    const bool newer = any && !top.gone && (o == Order::After || o == Order::Apart) && top.sha != sha;
    const bool same = any && !top.gone && top.sha == sha;

    if (same) {  // the cloud has exactly this
      std::lock_guard<std::mutex> l(fM);
      if (auto it = fSongs.find(path); it != fSongs.end()) { it->second.sha = sha; it->second.stamp = stamp; merge(it->second.seen, top.seen); }
      fAsked.erase(path);
      store();
    }
    if (same) { say(path, Sign::InPlace); sweep(path); continue; }

    if (newer && rules.busy.count(path)) { say(path, Sign::Newer); continue; }
    if (newer) {
      Arrival a;
      a.song = e.song; a.name = top.name; a.on = top.on; a.path = path; a.stamp = stamp; a.sha = top.sha; a.seen = top.seen;
      const std::string was = copyOf(e.song, e.seen);
      bool known;
      { std::lock_guard<std::mutex> l(fM); known = fHeads.count(was) != 0; }
      if (!changed && known && o == Order::After) {  // both are kept already, by another computer: this file is the one beside
        std::lock_guard<std::mutex> l(fM);
        const std::vector<Head> t = topsOf(was);
        if (!t.empty() && !t[0].gone) { a.kind = Arrival::Both; a.copySong = was; a.copyName = t[0].name; a.copySeen = e.seen; a.copySha = sha; }
      } else if (changed) {
        if (!rules.send && !asked) { say(path, Sign::Waiting); continue; }
        Seen mine = e.seen;
        { std::lock_guard<std::mutex> l(fM); mine[fMe] = nextOf(e.song); }
        a.kind = Arrival::Both;
        a.copySong = copyOf(e.song, mine);
        a.copyName = copyNameOf(nameOf(path), computer());
        a.copySeen = mine;
        a.copySha = sha;
        Head h;
        if (Answer x = push(path, bytes, a.copySong, a.copyName, mine, h); !x) { say(path, Sign::Waiting); out.answer = x; if (x.kind == Answer::Offline) return out; continue; }
        ++out.sent;
      }
      if (Answer x = bring(top, path, path, a.part); !x) { say(path, a.kind == Arrival::Both ? Sign::Waiting : Sign::Newer); out.answer = x; if (x.kind == Answer::Offline) return out; continue; }
      say(path, Sign::Newer);
      out.arrivals.push_back(std::move(a));
      continue;
    }

    if (any && top.gone && !changed) {  // taken out of the cloud: the file stays, it does not go back by itself
      std::lock_guard<std::mutex> l(fM);
      fSongs.erase(path);
      fSigns.erase(path);
      fOut.insert(path);
      store();
      continue;
    }
    if (!rules.send && !asked) { say(path, Sign::Waiting); continue; }
    if (bytes.empty() && (!frame::readFile(path, &bytes) || bytes.empty())) { say(path, Sign::Waiting); continue; }
    Seen seen = e.seen;
    Head before;
    {
      std::lock_guard<std::mutex> l(fM);
      if (any) merge(seen, top.seen);
      seen[fMe] = nextOf(e.song);
      if (auto it = fHeads.find(e.song); it != fHeads.end()) if (auto m = it->second.find(fMe); m != it->second.end()) before = m->second;
    }
    Head h;
    if (Answer x = push(path, bytes, e.song, nameOf(path), seen, h); !x) { say(path, Sign::Waiting); out.answer = x; if (x.kind == Answer::Offline || x.kind == Answer::Refused) return out; continue; }
    ++out.sent;
    {
      std::lock_guard<std::mutex> l(fM);
      if (auto it = fSongs.find(path); it != fSongs.end()) {
        it->second.sha = h.sha; it->second.stamp = stamp; it->second.seen = h.seen;
        for (auto& p : before.pieces) it->second.old.try_emplace(p.hash, wall());
        for (auto& p : h.pieces) it->second.old.erase(p.hash);
      }
      fAsked.erase(path);
      store();
    }
    say(path, stampOf(path) == stamp ? Sign::InPlace : Sign::Waiting);  // saved again meanwhile
  }
  return out;
}

void Keeper::drop(const Arrival& a) {
  std::error_code ec;
  if (!a.part.empty()) fs::remove(u8(a.part), ec);
}

bool Keeper::settle(const Arrival& a, const std::function<void(const std::string&)>& backup, Settled& out) {
  if (stampOf(a.path) != a.stamp || a.part.empty()) { drop(a); return false; }  // saved meanwhile: the next look sees it
  std::error_code ec;
  std::string copy;
  if (a.kind == Arrival::Both) {
    copy = freePath(u8(a.path).parent_path(), safeFileName(a.copyName));
    fs::rename(u8(a.path), u8(copy), ec);
    if (ec) { drop(a); return false; }
  } else if (backup) backup(a.path);
  fs::rename(u8(a.part), u8(a.path), ec);
  if (ec) {
    std::error_code e2;
    if (!copy.empty()) fs::rename(u8(copy), u8(a.path), e2);
    drop(a);
    return false;
  }
  {
    std::lock_guard<std::mutex> l(fM);
    Entry& e = fSongs[a.path];
    e.song = a.song; e.sha = a.sha; e.seen = a.seen; e.stamp = stampOf(a.path);
    fSigns[a.path] = Sign::InPlace;
    if (!copy.empty()) {
      Entry& c = fSongs[copy];
      c.song = a.copySong; c.sha = a.copySha; c.seen = a.copySeen; c.stamp = stampOf(copy);
      fSigns[copy] = Sign::InPlace;
    }
    store();
  }
  out = {true, a.path, copy};
  return true;
}

Answer Keeper::fetch(const std::string& song, const std::string& folder, std::string& path) {
  std::lock_guard<std::mutex> run(fRun);
  if (!on()) return {Answer::Offline, "No cloud"};
  std::vector<Head> tops;
  { std::lock_guard<std::mutex> l(fM); tops = topsOf(song); }
  if (tops.empty() || tops[0].gone) return {Answer::Missing, "Not in your cloud any more"};
  const Head& h = tops[0];
  path = freePath(u8(folder), safeFileName(h.name));
  std::string part;
  if (Answer a = bring(h, "", path, part); !a) return a;
  std::error_code ec;
  path = freePath(u8(folder), safeFileName(h.name));
  fs::rename(u8(part), u8(path), ec);
  if (ec) { fs::remove(u8(part), ec); return {Answer::Failed, "Song can't be written here"}; }
  std::lock_guard<std::mutex> l(fM);
  for (auto i = fSongs.begin(); i != fSongs.end();) i = i->second.song == song ? fSongs.erase(i) : std::next(i);  // where it was before
  Entry& e = fSongs[path];
  e.song = song; e.sha = h.sha; e.seen = h.seen; e.stamp = stampOf(path);
  fOut.erase(path);
  fSigns[path] = Sign::InPlace;
  store();
  return {};
}

Answer Keeper::takeOut(const std::string& song) {
  std::lock_guard<std::mutex> run(fRun);
  if (!on()) return {Answer::Offline, "No cloud"};
  Head h;
  h.song = song; h.by = fMe; h.on = computer(); h.time = wall(); h.gone = true;
  {
    std::lock_guard<std::mutex> l(fM);
    if (auto it = fHeads.find(song); it != fHeads.end()) for (auto& [by, o] : it->second) { merge(h.seen, o.seen); h.name = o.name; }
    h.seen[fMe] = nextOf(song);
  }
  if (Answer a = writeHead(h); !a) return a;
  {
    std::lock_guard<std::mutex> l(fM);
    for (auto i = fSongs.begin(); i != fSongs.end();)
      if (i->second.song == song) { fOut.insert(i->first); fSigns.erase(i->first); i = fSongs.erase(i); } else ++i;
    store();
  }
  return fP->remove("pieces/" + song);
}

}  // namespace fn::cloud
