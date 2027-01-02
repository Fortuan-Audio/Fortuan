// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "ai/studio.h"
#include "cmds/track_menu.h"
#include "core/safe_text.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

#include "arrange/arrange.h"
#include "arrange/notes_mark.h"
#include "arrange/rename_many.h"
#include "clips/clips.h"
#include "cmds/more_commands.h"
#include "copies/copies.h"
#include "core/app_core.h"
#include "devices/catalog.h"
#include "devices/dock.h"
#include "devices/song_link.h"
#include "edits.h"
#include "files/audio.h"
#include "files/files.h"
#include "frame/frame.h"
#include "json.h"
#include "pianoroll/midi_file.h"
#include "pianoroll/piano_roll.h"
#include "rest/analysis.h"
#include "rest/rest_util.h"
#include "rest/spectrum_overlay.h"
#include "scene.h"
#include "together/together.h"

namespace fn::cmds {
using fm::Value;
using song::Song;
using ui::MenuItem;
namespace fs = std::filesystem;

namespace {
using rest::songOf;

MenuItem item(const std::string& label, std::function<void()> run, const std::string& sub = "", const std::string& key = "") {
  MenuItem m;
  m.label = label;
  m.run = std::move(run);
  m.sub = sub;
  m.shortcut = key;
  return m;
}
MenuItem head(const std::string& label) { MenuItem m; m.label = label; m.head = true; return m; }
std::string hex(SkColor c) { char b[8]; std::snprintf(b, sizeof b, "#%02x%02x%02x", SkColorGetR(c), SkColorGetG(c), SkColorGetB(c)); return b; }
const std::vector<SkColor>& palette() {  // the web app's PAL
  static const std::vector<SkColor> p = {0xff4c8dff, 0xff3ecf8e, 0xfff5c84c, 0xffff6b6b, 0xffff9a3c, 0xffb583ff, 0xff4cc9f0, 0xffff7ac8};
  return p;
}
// letters of a UTF-8 text, at most n (track names are cut there, as in the web app)
std::string cut(const std::string& s, size_t n) {
  size_t i = 0;
  for (; i < s.size(); ++i) if ((s[i] & 0xc0) != 0x80 && n-- == 0) break;
  return s.substr(0, i);
}

// ---------------------------------------------------------------- the recording of a track (freeze, bounce)
int gBusy = 0;

struct Take { std::shared_ptr<files::Pcm> pcm; std::string flac; double gainDb = 0; };

// done(take) on the UI thread; take.pcm null = it did not work (why says what)
void record(AppCore& app, int ti, Song::Render mode, bool mixer, std::function<void(Take, std::string why)> done, int upto = -1) {
  ui::ArrangeScreen* A = app.arrangement();
  Song* S = songOf(app);
  song::Engine::BounceJob j;
  j.rate = 48000;
  j.scene = S->trackRenderScene(ti, mode, mixer, j.rate, upto);
  if (j.scene.empty()) { done({}, "its sound could not be set up"); return; }
  j.autoList = recordingAuto(*S, ti, mode == Song::Render::Post);
  j.from = 0;
  j.to = S->trackEnd(ti);
  j.tail = S->trackTail(ti, mode);
  static int n = 0;
  j.out = rest::renderDir() + "/track-" + std::to_string(++n) + ".wav";
  if (A->playing()) A->stop();  // the engine stops the song for a recording anyway
  AppCore* ap = &app;
  rest::bouncePending(app, 1);
  A->engine().bounce(j, rest::renderDir(), [ap, out = j.out, done](bool ok, std::string res) {
    rest::bouncePending(*ap, -1);
    if (!ok) { done({}, utf8::cut(res, 160)); return; }
    // reading, the level and the FLAC of a whole song: not on the UI thread
    rest::background(*ap, [out, done]() -> std::function<void()> {
      auto t = std::make_shared<Take>();
      auto err = std::make_shared<std::string>();
      auto p = std::make_shared<files::Pcm>();
      if (files::readAudio(out, *p, *err) && p->frames()) {
        float peak = 0;
        for (auto* c : {&p->L, &p->R}) for (float v : *c) peak = std::max(peak, std::fabs(v));
        if (peak > 1) {  // the song file keeps 24 bits up to full scale: louder goes in lower, with the clip's gain up
          for (auto* c : {&p->L, &p->R}) for (float& v : *c) v /= peak;
          t->gainDb = 20 * std::log10((double)peak);
        }
        t->flac = files::encodeFlac(*p, 24);
        t->pcm = p;
      }
      std::error_code ec;
      fs::remove(out, ec);
      return [t, err, done] { done(std::move(*t), *err); };
    });
  });
}

// what a track is made of: a change while it was recorded makes the recording out of date
struct Parts {
  Value clips, fx, inst;
  explicit Parts(const Value& t) : clips(t.get("clips")), fx(t.get("fx")), inst(t.get("inst")) {}
  bool same(const Parts& o) const { return clips.sameNode(o.clips) && fx.sameNode(o.fx) && inst.sameNode(o.inst); }
};

std::vector<int> leaves(const Song& S, const std::vector<int>& in) {  // groups stand for the tracks in them
  std::set<int> s;
  for (int t : in) for (int b : S.trackBlock(t)) if (!S.tracks[b].bus && !S.tracks[b].group) s.insert(b);
  return {s.begin(), s.end()};
}

void freezeNext(AppCore* ap, std::vector<std::string> ids, size_t i, Song::Render mode, int done0, int upto = -1) {
  Song* S = songOf(*ap);
  if (!S || i >= ids.size()) {
    --gBusy;
    ap->arrangement()->making("");
    if (S && ids.size() > 1) ap->ui().notify(std::to_string(done0) + " tracks are frozen. Right-click them to unfreeze.", 1);
    return;
  }
  const int ti = S->trackIndex(ids[i]);
  if (ti < 0) { freezeNext(ap, ids, i + 1, mode, done0); return; }
  const std::string name = S->tracks[ti].name;
  ap->ui().notify("Freezing " + name + "…", 0);
  ap->arrangement()->making(ids[i], ui::Sign::Crystal);
  record(*ap, ti, mode, false, [=, was = Parts(S->trackValue(ti))](Take t, std::string why) {
    Song* S = songOf(*ap);
    const int ti = S ? S->trackIndex(ids[i]) : -1;
    int n = done0;
    if (!S) { --gBusy; ap->arrangement()->making(""); return; }
    std::string err = why, buf;
    if (ti < 0) { /* the track is gone */ }
    else if (!was.same(Parts(S->trackValue(ti)))) ap->ui().notify(name + " changed while it was being frozen, so it stays as it is.", 2);
    else if (!t.pcm || (buf = S->addAudio(t.pcm->L, t.pcm->R, t.pcm->sr, err, std::move(t.flac))).empty() || !S->freezeTrack(ti, mode, buf, t.gainDb, upto))
      ap->ui().notify("Freezing " + name + " did not work (" + err + "). Nothing was changed.", 3);
    else {
      ++n;
      ap->arrangement()->edited(true);
      if (ids.size() == 1)
        ap->ui().notify(name + " is frozen" + (mode == Song::Render::Pre ? ", its effects stay live" : upto >= 0 ? (S->tracks[ti].fx.empty() ? "" : ", the effects after it stay live") : S->tracks[ti].fx.empty() ? "" : ", the effects that listen to other tracks stay live") +
                            ". Right-click the track › Unfreeze to edit it again.", 1);
    }
    freezeNext(ap, ids, i + 1, mode, n);
  }, upto);
}

int liveAudioFx(const Song& S, int ti) {  // effects that are on and no note effects
  int n = 0;
  for (const song::Fx& f : S.tracks[ti].fx) {
    const dev::DeviceDef* d = dev::Catalog::get().fx(f.type);
    n += f.on && !(d && d->midi);
  }
  return n;
}
std::vector<int> toFreeze(const Song& S, const std::vector<int>& in) {
  std::vector<int> v;
  for (int t : leaves(S, in)) if (!S.tracks[t].frozen && S.trackEnd(t) > 0) v.push_back(t);
  return v;
}
}  // namespace

std::string recordingAuto(const Song& S, int ti, bool fxToo, bool levelToo) {
  Song::AutoArgs a;
  for (int b : S.trackBlock(ti)) a.only.push_back(S.tracks[b].id);
  Value L;
  std::string err;
  if (!fm::json::read(S.autoListJson(a), L, err)) return "[]";
  std::vector<Value> out;
  for (size_t i = 0; i < L.size(); ++i) {
    const Value v = L.at(i);
    const std::string n(v.get("n").str()), k(v.get("k").str());
    if (!std::count(a.only.begin(), a.only.end(), n) || k == "send") continue;
    if (!levelToo && n == S.tracks[ti].id && v.get("d").str() == fm::scene::kOwnFx) continue;  // stays live behind the recording
    if (n == S.tracks[ti].id && ((!levelToo && (k == "vol" || k == "pan" || k == "panl" || k == "panr")) || (k == "fx" && !fxToo))) continue;
    out.push_back(v);
  }
  return fm::json::toText(fm::makeArr(std::move(out)));
}


bool freezing() { return gBusy > 0; }

// a track that plays its finished sound because a plug-in is missing (together/): a recording made here would be without it, and
// would go into the song in place of the real track
bool lacksDevices(AppCore& app, const Song& S, const std::vector<int>& ts) {
  for (int t : ts)
    if (S.finished.count(S.tracks[(size_t)t].id) && S.devicesMissing(t)) {
      app.ui().notify("“" + S.tracks[(size_t)t].name + "” needs a plug-in that is not here, so it can't be recorded", 2);
      return true;
    }
  return false;
}

bool freezeTracks(AppCore& app, const std::vector<int>& in, Song::Render mode) {
  Song* S = songOf(app);
  if (!S) return false;
  if (gBusy) { app.ui().notify("Another track is still being recorded.", 0); return false; }
  std::vector<std::string> ids;
  for (int t : toFreeze(*S, in)) ids.push_back(S->tracks[t].id);
  if (ids.empty()) { app.ui().notify("There is nothing to freeze here.", 0); return false; }
  if (lacksDevices(app, *S, toFreeze(*S, in))) return false;
  ++gBusy;
  freezeNext(&app, ids, 0, mode, 0);
  return true;
}

bool freezeUpTo(AppCore& app, int ti, const std::string& fx) {
  Song* S = songOf(app);
  if (!S || ti < 0 || ti >= (int)S->tracks.size() || S->tracks[ti].frozen) return false;
  if (gBusy) { app.ui().notify("Another track is still being recorded.", 0); return false; }
  if (S->tracks[ti].group || S->tracks[ti].bus || S->trackEnd(ti) <= 0) { app.ui().notify("There is nothing to freeze here.", 0); return false; }
  if (lacksDevices(app, *S, {ti})) return false;
  int at = -1;
  const Value F = S->trackValue(ti).get("fx");
  for (size_t i = 0; i < F.size(); ++i) if (F.at(i).get("id").str() == fx) at = (int)i;
  if (at < 0) return false;
  if (S->liveFxFrom(ti, Song::Render::Post, at) <= at) app.ui().notify("An effect before this point listens to another track: it and what follows stay live.", 0);
  ++gBusy;
  freezeNext(&app, {S->tracks[ti].id}, 0, Song::Render::Post, 0, at);
  return true;
}

bool freezeAsk(AppCore& app, const std::vector<int>& in) {
  Song* S = songOf(app);
  if (!S) return false;
  const std::vector<int> ts = toFreeze(*S, in);
  if (ts.empty()) { app.ui().notify("There is nothing to freeze here.", 0); return false; }
  if (lacksDevices(app, *S, ts)) return false;
  int n = 0;
  for (int t : ts) n += liveAudioFx(*S, t);
  const bool one = ts.size() == 1, keep = one && copies::canCopy(*S, ts[0]);  // an instrument: some of its dials can go on turning
  if (!n && !keep) return freezeTracks(app, ts, Song::Render::Post);
  std::vector<std::string> ids;
  for (int t : ts) ids.push_back(S->tracks[t].id);
  AppCore* ap = &app;
  ui::openDialog(app.ui(), one ? "Freeze " + S->tracks[ts[0]].name : "Freeze " + std::to_string(ts.size()) + " tracks",
                 std::string(one ? "Track is" : "Each track is") + " recorded once and plays the recording, so it needs almost no computer power. Clips are locked until you unfreeze." +
                     (n ? "\n\nWith effects: lowest load, effects are recorded and locked too.\n\nWithout effects: they stay live, so you can keep turning their knobs." : "") +
                     (keep ? "\n\nKeep dials: up to four of the instrument's dials still turn, and clips stay open." : ""),
                 keep ? n ? std::vector<std::string>{"Cancel", "Keep dials…", "Without effects", "With effects"} : std::vector<std::string>{"Cancel", "Keep dials…", "Freeze"}
                      : std::vector<std::string>{"Cancel", "Without effects", "With effects"}, [ap, ids, keep, n](int b) {
                   Song* S = songOf(*ap);
                   if (!S || b < 1) return;
                   if (keep && b == 1) { copies::open(*ap, S->trackIndex(ids[0])); return; }
                   if (keep) --b;
                   if (!n) b = 2;
                   std::vector<int> ts;
                   for (auto& id : ids) if (S->trackIndex(id) >= 0) ts.push_back(S->trackIndex(id));
                   freezeTracks(*ap, ts, b == 1 ? Song::Render::Pre : Song::Render::Post);
                 });
  return true;
}

bool unfreezeTracks(AppCore& app, const std::vector<int>& in) {
  Song* S = songOf(app);
  if (!S) return false;
  const size_t steps = S->history().undoSteps().size();
  int n = 0;
  std::string name;
  for (int t : leaves(*S, in)) {
    if (S->tracks[t].frozen) {
      name = S->tracks[t].name;
      const auto moved = S->takesMoved(t);  // versions of the track: a plug-in gets its dials back as they were turned
      n += S->unfreezeTrack(t);
      for (const auto& m : moved) copies::turnBack(app, m.plug, m.to);
    }
    else if (S->tracks[t].copied) { name = S->tracks[t].name; n += copies::unfreeze(app, t); }
  }
  if (!n) return false;
  if (n > 1) S->squashSince(steps, "Unfreeze tracks");
  app.arrangement()->edited(true);
  app.ui().notify(n == 1 ? name + " is unfrozen: it plays live and can be edited again." : std::to_string(n) + " tracks are unfrozen.", 1);
  return true;
}

bool bounceTrack(AppCore& app, int ti) {
  Song* S = songOf(app);
  if (!S || ti < 0 || ti >= (int)S->tracks.size()) return false;
  if (gBusy) { app.ui().notify("Another track is still being recorded.", 0); return false; }
  if (S->trackEnd(ti) <= 0) { app.ui().notify("There is nothing to bounce on this track.", 0); return false; }
  if (lacksDevices(app, *S, {ti})) return false;
  const std::string id = S->tracks[ti].id, name = S->tracks[ti].name;
  AppCore* ap = &app;
  ++gBusy;
  app.ui().notify("Bouncing " + name + "…", 0);
  app.arrangement()->making(id, ui::Sign::Press);
  // Bounce takes the whole chain: an effect that listens to another track hears nothing here, as in the web app's freeze it
  // is left out from there on
  record(app, ti, Song::Render::Post, true, [ap, id, name](Take t, std::string why) {
    --gBusy;
    ap->arrangement()->making("");
    Song* S = songOf(*ap);
    const int ti = S ? S->trackIndex(id) : -1;
    if (ti < 0) return;
    std::string err = why, made;
    const std::string buf = t.pcm ? S->addAudio(t.pcm->L, t.pcm->R, t.pcm->sr, err, std::move(t.flac)) : "";
    if (buf.empty() || !S->placeBounce(ti, buf, t.gainDb, &made)) { ap->ui().notify("Bounce did not work (" + err + "). Nothing was changed.", 3); return; }
    ap->arrangement()->edited(true);
    ap->arrangement()->selectTrack(S->trackIndex(made));
    ap->ui().notify("Bounced " + name + " to a new audio track. The original is muted, not deleted.", 1);
  });
  return true;
}

bool exportTrackMidi(AppCore& app, int ti, const std::string& path) {
  Song* S = songOf(app);
  if (!S || ti < 0 || ti >= (int)S->tracks.size()) return false;
  std::vector<std::string> ids;
  // a frozen track: the clips it was made from are not in the typed copy, so it has to be unfrozen for this
  for (const song::Clip& c : S->tracks[ti].clips) if (c.midi) ids.push_back(c.id);
  const std::string bytes = ids.empty() ? "" : pr::midiFile(*S, ids);
  if (bytes.empty()) { app.ui().notify("There are no notes on this track.", 0); return false; }
  AppCore* ap = &app;
  auto write = [ap, bytes](std::string p) {
    if (p.empty()) return false;
    if (fs::path(p).extension() != ".mid" && fs::path(p).extension() != ".midi") p += ".mid";
    std::ofstream o(p, std::ios::binary);
    o << bytes;
    o.close();
    ap->ui().notify(o ? "Saved " + p : "Could not write " + p, o ? 1 : 3);
    return (bool)o;
  };
  if (!path.empty()) return write(path);
  std::string base = S->tracks[ti].name.empty() ? "Track" : S->tracks[ti].name;
  for (char& ch : base) if (std::string("/\\:*?\"<>|").find(ch) != std::string::npos) ch = '-';
  app.host().saveFileDialog(base + ".mid", write);
  return true;
}

// ---------------------------------------------------------------------------------------------------- the menus
namespace {
struct Menu {
  AppCore* ap;
  ui::ArrangeScreen* A() const { return ap->arrangement(); }
  Song* S() const { return songOf(*ap); }
  int at(const std::string& id) const { return S() ? S()->trackIndex(id) : -1; }

  // runs f(track index) on the track with this id, if it is still there
  std::function<void()> on(const std::string& id, std::function<void(int)> f) const {
    return [m = *this, id, f] { const int t = m.at(id); if (t >= 0) f(t); };
  }
  void select(int t) const { A()->setTrackSel({}); A()->selectTrack(t); A()->headers(); }
  void flag(const std::vector<int>& ts, const char* k, bool v) const {
    const bool mute = std::string(k) == "mute";
    if (S()->editTracks(ts, mute ? "Mute" : "Solo", [&](Value& t) { t = fm::objWith(t, fm::key(k), Value::boolean(v)); })) A()->edited(true);
  }
  void colour(const std::vector<int>& ts, SkColor c) const {
    if (S()->editTracks(ts, "Track colour", [&](Value& t) { t = fm::objWith(t, fm::key("color"), Value::str(hex(c))); })) A()->edited(false);
  }
  void rename(int ti) const {
    const std::string id = S()->tracks[ti].id;
    ui::askText(ap->ui(), "Rename track", S()->tracks[ti].name, [m = *this, id](const std::string& v) {
      const int t = m.at(id);
      if (t < 0 || v.empty() || v == m.S()->tracks[t].name) return;
      if (m.S()->editTracks({t}, "Rename track", [&](Value& x) { x = fm::objWith(x, fm::key("name"), Value::str(cut(v, 40))); })) m.A()->edited(false);
    });
  }
  void duplicate(const std::vector<int>& ts) const {
    const std::vector<std::string> made = S()->duplicateTracks(ts);
    if (made.empty()) return;
    A()->edited(true);
    if (made.size() == 1) { select(at(made[0])); return; }
    A()->setTrackSel({made.begin(), made.end()});
    ap->ui().notify("Duplicated " + std::to_string(made.size()) + " tracks. The copies are selected.", 1);
  }
  // several edits of the same kind, from the last track to the first, as one undo step
  int each(std::vector<std::string> ids, const std::string& label, const std::function<bool(int)>& f) const {
    const size_t steps = S()->history().undoSteps().size();
    int n = 0;
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) { const int t = at(*it); if (t >= 0 && f(t)) ++n; }
    if (!n) return 0;
    S()->squashSince(steps, label);
    A()->setTrackSel({});
    A()->edited(true);
    return n;
  }
  void addReturn(const char* fx, int from) const {
    const dev::DeviceDef* d = fx ? dev::Catalog::get().fx(fx) : nullptr;
    const std::string id = S()->addReturn(d ? dev::newFx(*d, "fx" + fm::edits::newId()) : Value(), from);
    if (id.empty()) return;
    A()->edited(true);
    ap->ui().notify(S()->tracks[at(id)].name + " added" + (d ? " with " + d->name : "") + ". Turn up a track's Send knob in the Mixer to feed it.", 1);
  }
  void importAt(const std::string& id, double beat) const {
    ap->host().openFileDialog([m = *this, id, beat](std::vector<std::string> paths) {
      std::string err;
      int n = 0;
      double at = beat;
      for (const std::string& p : paths) {
        if (!m.S()) return;
        if (!m.ap->fileServices().placeAudioAt(p, m.at(id), at, err)) continue;
        ++n;
      }
      if (n) m.ap->ui().notify("Placed " + std::to_string(n) + " audio file" + (n == 1 ? "" : "s"), 1);
      else if (!paths.empty()) m.ap->ui().notify("Could not place audio: " + err, 3);
    });
  }
  // the devices of this track with the instrument browser open
  void changeInstrument(int t) const {
    select(t);
    ap->showDevices(true);
    if (!ap->devicesDock()) return;
    ap->devicesDock()->setTrack(t);
    ap->devicesDock()->openBrowser(true);
  }

  // one entry per return track; `ticks` = names with a tick (the header's Sends button)
  std::vector<MenuItem> sends(int ti, bool ticks) const {
    const song::Track& t = S()->tracks[ti];
    const std::string id = t.id;
    std::vector<MenuItem> v;
    for (const song::Track& r : S()->tracks) {
      if (r.kind != "return") continue;
      bool on1 = false;
      for (auto& [k, lv] : t.sends) on1 |= k == r.id && lv > 0;
      MenuItem e = item(ticks ? r.name : (on1 ? "Stop sending to " : "Send to ") + r.name, on(id, [m = *this, rid = r.id, on1](int t) {
        const bool ok = m.S()->editTracks({t}, "Send", [&](Value& x) {
          Value s = x.get("sends");
          if (!s.isObj()) s = fm::emptyObj();
          x = fm::objWith(x, fm::key("sends"), on1 ? fm::objWithout(s, fm::key(rid)) : fm::objWith(s, fm::key(rid), Value::num(0.5)));
        });
        if (ok) m.A()->edited(true);
      }));
      if (ticks) { e.check = true; e.checked = on1; e.sub = on1 ? "sending now, click to stop" : "click to send"; }
      v.push_back(std::move(e));
    }
    v.push_back(item("New reverb return, send this track", on(id, [m = *this](int t) { m.addReturn("reverb", t); })));
    v.push_back(item("New delay return, send this track", on(id, [m = *this](int t) { m.addReturn("delay", t); })));
    return v;
  }

  // the header buttons only a grid layout has (Track controls)
  void headerPart(int ti, int part, SkPoint at) const {
    const song::Track& t = S()->tracks[ti];
    const std::string id = t.id, name = t.name;
    const bool now = A()->hdrState(ti, part).on;
    auto flip = [&](const char* label, const char* key, Value v) {
      if (S()->editTracks({ti}, label, [&](Value& x) { x = fm::objWith(x, fm::key(key), v); })) A()->edited(true);
    };
    std::vector<MenuItem> v;
    Value v0;
    switch (part) {
      case ui::HpFreeze: if (!unfreezeTracks(*ap, {ti})) freezeAsk(*ap, {ti}); return;
      case ui::HpByp:
        flip("Track effects on / off", "fxByp", Value::boolean(!now));
        ap->ui().notify(now ? "Effects back on." : "Effects on " + name + " are off for now: listen, then click again.", 0);
        return;
      case ui::HpPhase: flip("Track phase", "phase", Value::boolean(!now)); return;
      case ui::HpMagnet:  // the same switch as in the devices dock
        if (!ap->devicesDock() || !ap->devicesDock()->write) return;
        v0 = S()->trackValue(ti).get("kmag");
        ap->devicesDock()->write(ti, "kmag", fm::objWith(v0.isObj() ? v0 : fm::scene::magnetDefaults(), fm::key("on"), Value::boolean(!now)), true);
        ap->ui().notify(now ? "Key Magnet off on " + name + ": notes play as you press them." : "Key Magnet on: " + name + " follows the chords.", 0);
        return;
      case ui::HpMono: flip("Track width", "width", Value::num(now ? 100 : 0)); return;
      case ui::HpColor: {
        v.push_back(head("Colour of " + name));
        MenuItem sw;
        sw.label = "Colour";
        sw.swatches = palette();
        sw.swatch = t.color;
        sw.pick = [m = *this, id](SkColor c) { if (m.at(id) >= 0) m.colour({m.at(id)}, c); };
        v.push_back(std::move(sw));
        break;
      }
      case ui::HpSends:
        v = sends(ti, true);
        v.insert(v.begin(), head("Sends from " + name));
        break;
      case ui::HpOut: {
        v.push_back(head("Output of " + name));
        MenuItem ma = item("Master", on(id, [m = *this](int t) {
          int g = t;  // the outermost group it sits in
          while (!m.S()->tracks[g].grp.empty() && m.at(m.S()->tracks[g].grp) >= 0) g = m.at(m.S()->tracks[g].grp);
          if (g != t && m.S()->moveTrack(t, m.S()->trackBlock(g).back() + 1, "")) m.A()->edited(true);
        }), "plays straight into the master");
        ma.check = true;
        ma.checked = t.grp.empty();
        v.push_back(std::move(ma));
        const std::vector<int> mine = S()->trackBlock(ti);
        for (const song::Track& g : S()->tracks) {
          if (!g.group || std::count(mine.begin(), mine.end(), S()->trackIndex(g.id))) continue;
          MenuItem e = item(g.name, on(id, [m = *this, gid = g.id](int t) {
            const int g = m.at(gid);
            if (g >= 0 && m.S()->tracks[t].grp != gid && m.S()->moveTrack(t, m.S()->trackBlock(g).back() + 1, gid)) m.A()->edited(true);
          }), "group");
          e.check = true;
          e.checked = g.id == t.grp;
          v.push_back(std::move(e));
        }
        v.push_back({"-"});
        v.push_back(item("Put in a new group", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("track.group"); }), "", "=track.group"));
        break;
      }
      default: return;
    }
    ui::openMenu(ap->ui(), std::move(v), at);
  }

  std::vector<MenuItem> routing(int ti) const {
    const song::Track& t = S()->tracks[ti];
    std::vector<MenuItem> v;
    const std::string id = t.id;
    if (t.kind == "return") return {item("Add another return", [m = *this] { if (m.S()) m.addReturn(nullptr, -1); })};
    v.push_back(item("Put in a new group", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("track.group"); }), "", "=track.group"));
    const std::vector<int> mine = S()->trackBlock(ti);
    for (const song::Track& g : S()->tracks) {
      if (!g.group || g.id == t.grp || std::count(mine.begin(), mine.end(), S()->trackIndex(g.id))) continue;
      v.push_back(item("Move into " + g.name, on(id, [m = *this, gid = g.id](int t) {
        const int g = m.at(gid);
        if (g >= 0 && m.S()->moveTrack(t, m.S()->trackBlock(g).back() + 1, gid)) m.A()->edited(true);
      })));
    }
    if (!t.grp.empty() && S()->trackIndex(t.grp) >= 0)
      v.push_back(item("Take out of " + S()->tracks[S()->trackIndex(t.grp)].name, on(id, [m = *this](int t) { if (m.S()->leaveGroup(t)) m.A()->edited(true); })));
    for (MenuItem& m : sends(ti, false)) v.push_back(std::move(m));
    return v;
  }

  // the way to the Track controls window (Ilja, 24 Dec 2026: no button over the tracks), low in the menu, over Archive and Delete
  void customise(std::vector<MenuItem>& v) const {
    v.push_back(item("Track controls…", [m = *this] {
      m.A()->hdrPerTrack = false;
      if (!m.A()->hdrWindow()) m.A()->toggleHdrWindow();
    }, "All tracks at once; the switch above is for one track"));
    v.push_back({"-"});
  }

  ui::ArrangeScreen::TrackMenu several(const std::vector<int>& ts, int ti, double beat, SkPoint where) const {
    ui::ArrangeScreen::TrackMenu r;
    r.several = true;
    const song::Track& t = S()->tracks[ti];
    std::vector<std::string> ids;
    for (int i : ts) ids.push_back(S()->tracks[i].id);
    const std::string n = std::to_string(ts.size()) + " tracks";
    auto all = [m = *this, ids](std::function<void(const std::vector<int>&)> f) {
      return [m, ids, f] {
        std::vector<int> v;
        for (auto& id : ids) if (m.at(id) >= 0) v.push_back(m.at(id));
        if (!v.empty()) f(v);
      };
    };
    r.top.push_back(head(n + " selected"));
    MenuItem sw;
    sw.label = "Colour";
    sw.swatches = palette();
    sw.swatch = t.color;
    sw.pick = [m = *this, ids](SkColor c) { std::vector<int> v; for (auto& id : ids) v.push_back(m.at(id)); m.colour(v, c); };
    r.top.insert(r.top.begin() + 1, item("Rename " + n + "…", [m = *this, ids] { ui::renameMany(m.A(), false, ids); }, "One name with numbers, or one word replaced in all"));
    r.top.push_back(sw);
    r.top.push_back(item((t.mute ? "Unmute " : "Mute ") + n, all([m = *this, on = !t.mute](const std::vector<int>& v) { m.flag(v, "mute", on); })));
    r.top.push_back(item((t.solo ? "Unsolo " : "Solo ") + n, all([m = *this, on = !t.solo](const std::vector<int>& v) { if (on) m.A()->pressFlag(ui::ArrangeScreen::Flag::Solo, v); else m.flag(v, "solo", false); })));
    r.top.push_back(item("Duplicate " + n, all([m = *this](const std::vector<int>& v) { m.duplicate(v); })));
    r.top.push_back(t.frozen || t.copied ? item("Unfreeze " + n, all([m = *this](const std::vector<int>& v) { unfreezeTracks(*m.ap, v); }), "Play live and edit again")
                             : item("Freeze " + n + "…", all([m = *this](const std::vector<int>& v) { freezeAsk(*m.ap, v); }), "Record them once and play the recordings: saves computer power"));
    r.top.push_back({"-"});
    r.top.push_back(item("Group the " + std::to_string(ts.size()) + " selected tracks", [m = *this] { m.ap->frame().cmds.run("track.group"); }, "", "=track.group"));
    r.top.push_back(item("Only " + t.name + "…", on(t.id, [m = *this, where, beat](int t) { m.A()->trackMenu(t, where, beat, true); }), "Menu for this track alone"));
    r.top.push_back(item("Clear selection", [m = *this] { m.A()->setTrackSel({}); }));
    customise(r.end);
    r.end.push_back(item("Archive " + n, [m = *this, ids] {
      const int k = m.each(ids, "Archive tracks", [&](int t) { return m.S()->archiveTrack(t); });
      if (k) m.ap->ui().notify("The tracks are archived. Bring them back with the Archive button at the top.", 1);
    }, "Silent, back from Archive at top"));
    MenuItem del = item("Delete " + n, [m = *this, ids] { m.A()->deleteTracksAsk(ids); });
    del.danger = true;
    r.end.push_back(del);
    return r;
  }

  void addNotes(int t, double beat) const {
    const std::string c = S()->addMidiClip(t, S()->sigs.pos(std::max(0.0, beat)).start, 16);
    if (c.empty()) return;
    A()->edited(true);
    A()->openPianoRoll(c);
  }

  ui::ArrangeScreen::TrackMenu track(int ti, double beat, bool single, SkPoint where) const {
    if (!single) { const std::vector<int> ts = A()->severalTracks(ti); if (!ts.empty()) return several(ts, ti, beat, where); }
    ui::ArrangeScreen::TrackMenu r;
    const song::Track& t = S()->tracks[ti];
    const std::string id = t.id;
    const bool ret = t.kind == "return", inst = !t.group && !ret && t.kind != "audio";
    std::vector<MenuItem>& v = r.top;
    v.push_back(head(t.name + (t.group ? " · group" : ret ? " · return track" : inst ? " · instrument track" : " · audio track")));
    if (const std::string who = A()->holderOf(id); !who.empty())  // somebody else has it (together/)
      v.push_back(item("Ask " + who + " for it", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("together.ask"); }), "Only " + who + " can change it now"));
    v.push_back(item("Rename…", on(id, [m = *this](int t) { m.rename(t); })));
    v.push_back(item(t.note.empty() ? "Add a note…" : "Edit note…", [m = *this, id, where] { m.A()->noteMarks->edit(true, id, where); }, "", "=track.note"));
    MenuItem sw;
    sw.label = "Colour";
    sw.swatches = palette();
    sw.swatch = t.color;
    sw.pick = [m = *this, id](SkColor c) { if (m.at(id) >= 0) m.colour({m.at(id)}, c); };
    v.push_back(sw);
    if (t.group) v.push_back(item("Colour with all its tracks…", on(id, [m = *this, where = where](int t) { m.A()->trackColor(t, where, true); })));
    if (inst) {
      v.push_back(item("Change instrument…", on(id, [m = *this](int t) { m.changeInstrument(t); })));
      MenuItem mc = item("Add MIDI clip", on(id, [m = *this, beat](int t) { m.addNotes(t, beat); }));
      std::vector<MenuItem> more;
      if (A()->pianoRoll()) A()->pianoRoll()->trackMenuMore(ti, more, beat);
      std::vector<MenuItem> own = {mc};
      for (MenuItem& m : more) if (m.label.rfind("Add step", 0) == 0 || m.label.rfind("Follow chord", 0) == 0) own.push_back(std::move(m));
      for (MenuItem& m : own) {
        if (t.frozen) { m.disabled = true; m.sub = "Unfreeze first"; m.kids.clear(); }
        v.push_back(std::move(m));
      }
      if (!t.frozen) v.push_back(item("Import audio…", [m = *this, id, beat] { m.importAt(id, std::max(0.0, beat)); }));
    } else {
      v.push_back(item("Import audio…", [m = *this, id, beat] { m.importAt(id, std::max(0.0, beat)); }));
      if (!t.group && !ret && !t.frozen) {  // notes and audio go on every track; the notes need an instrument to be heard
        v.push_back(item("Add MIDI clip", on(id, [m = *this, beat](int t) { m.addNotes(t, beat); })));
        v.push_back(item("Add instrument…", on(id, [m = *this](int t) { m.changeInstrument(t); })));
      }
      if (!t.group && !ret) v.push_back(item("Record computer audio", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("rec.computer"); })));
    }
    MenuItem mu = item("Mute", on(id, [m = *this, on = !t.mute](int t) { m.flag({t}, "mute", on); })), so = item("Solo", on(id, [m = *this, on = !t.solo](int t) { if (on) m.A()->pressFlag(ui::ArrangeScreen::Flag::Solo, {t}); else m.flag({t}, "solo", false); }));
    mu.check = so.check = true;
    mu.checked = t.mute;
    so.checked = t.solo;
    v.push_back(mu);
    v.push_back(so);
    MenuItem an = item("Analyser of this track", on(id, [m = *this](int t) { m.A()->levelSpectrum(t); }), "Its spectrum beside Master's");
    an.check = true;
    an.checked = std::any_of(A()->analysers.list().begin(), A()->analysers.list().end(), [&](auto& s) { return std::find(s->src.begin(), s->src.end(), id) != s->src.end(); });
    v.push_back(std::move(an));
    v.push_back(item("Duplicate track", on(id, [m = *this](int t) { m.duplicate({t}); })));
    v.push_back({"-"});
    bool anyFrozen = false;
    for (int b : leaves(*S(), {ti})) anyFrozen |= S()->tracks[b].frozen || S()->tracks[b].copied;
    v.push_back(anyFrozen ? item(t.group ? "Unfreeze its tracks" : "Unfreeze track", on(id, [m = *this](int t) { unfreezeTracks(*m.ap, {t}); }), "Play live and edit again")
                          : item("Freeze track…", on(id, [m = *this](int t) { freezeAsk(*m.ap, {t}); }), "Plays a recording, saves CPU"));
    MenuItem bo = item("Bounce to new track", on(id, [m = *this](int t) { bounceTrack(*m.ap, t); }), "With effects, mutes original");
    bo.disabled = t.frozen;
    v.push_back(bo);
    if (auto* T = ap->togetherIf(); T && T->canPlayFinished(id)) {  // a song several people work on
      MenuItem fi = item("Play finished sound", on(id, [m = *this, id](int) { if (auto* T = m.ap->togetherIf()) T->playFinished(id, !T->playsFinished(id)); }), "Saves CPU. An edit plays it live again");
      fi.check = true;
      fi.checked = T->playsFinished(id);
      v.push_back(std::move(fi));
    }
    v.push_back({"-"});
    v.push_back(item("Add audio track below", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("track.newAudio"); })));
    v.push_back(item("Add instrument track below…", on(id, [m = *this](int t) { m.select(t); m.ap->frame().cmds.run("track.newInstrument"); })));
    if (inst) {
      MenuItem ex = item("Export track as MIDI file…", on(id, [m = *this](int t) { exportTrackMidi(*m.ap, t); }));
      ex.disabled = t.frozen;
      v.push_back(ex);
    }
    // a song with its own tuning: a melodic instrument may stay on 12-TET
    if (inst && !S()->value().get("tun").isNull() && !ai::isKit(S()->value().get("tracks").at((size_t)ti))) {
      const bool tet = S()->value().get("tracks").at((size_t)ti).get("tet").boolean();
      MenuItem st = item("Stay on 12-TET", on(id, [m = *this, tet](int t) { if (m.S()->setTrackFlags({{t, !tet}}, "tet", "Stay on 12-TET", true)) m.A()->edited(true); }), "Ignores song's tuning");
      st.check = true;
      st.checked = tet;
      v.push_back(std::move(st));
    }
    std::vector<MenuItem> ro = routing(ti);
    if (ro.size() > 3) {
      MenuItem sub;
      sub.label = "Groups, returns and sends";
      sub.kids = std::move(ro);
      v.push_back(sub);
    } else {
      v.push_back({"-"});
      v.push_back(head("Routing"));
      for (MenuItem& m : ro) v.push_back(std::move(m));
    }
    if (t.group) {
      v.push_back(item(t.fold ? "Unfold group" : "Fold group", on(id, [m = *this, f = !t.fold](int t) { m.A()->headers()->fold(t, f); })));
      MenuItem eg = item("Edit tracks together", on(id, [m = *this](int t) { m.A()->toggleEditGroup(t); }), "Move, cut, slip and warp them as one", "=track.editTogether");
      eg.check = true;
      eg.checked = t.editAll;
      v.push_back(eg);
      MenuItem un = item("Ungroup", on(id, [m = *this](int t) {
        if (!m.S()->ungroup(t)) return;
        m.A()->edited(true);
        m.ap->ui().notify("Group removed. Its tracks stay.", 1);
      }), "", "=track.ungroup");
      un.danger = true;
      v.push_back(un);
    }
    customise(r.end);
    r.end.push_back(item(t.group ? "Archive group (with its tracks)" : "Archive track", on(id, [m = *this](int t) {
      if (!m.S()->archiveTrack(t)) return;
      m.A()->edited(true);
      m.ap->ui().notify("Archived. Bring it back with the Archive button at the top.", 1);
    }), "Silent, back from Archive at top"));
    MenuItem del = item(t.group ? "Delete group and its tracks" : "Delete track", on(id, [m = *this](int t) { m.A()->deleteTracksAsk({m.S()->tracks[t].id}); }));
    del.danger = true;
    r.end.push_back(del);
    return r;
  }

  std::vector<MenuItem> empty() const {
    return {item("Add audio track", [m = *this] { m.A()->setTrackSel({}); addAudioTrackAtEnd(*m.ap); }),
            item("Add instrument track…", [m = *this] {
              m.A()->setTrackSel({});
              const int t = addInstrumentTrackAtEnd(*m.ap, "keys");
              if (t >= 0) m.changeInstrument(t);
            }),
            {"-"},
            item("Song overview", [m = *this] { m.ap->frame().cmds.run("view.overview"); }, "Whole song at a glance", "=view.overview")};
  }
};
}  // namespace

void installTrackMenu(AppCore& app) {
  ui::ArrangeScreen* A = app.arrangement();
  const Menu m{&app};
  A->trackMenuFill = [m](int t, double beat, bool single, SkPoint at) { return m.S() ? m.track(t, beat, single, at) : ui::ArrangeScreen::TrackMenu{}; };
  A->emptyMenuFill = [m] { return m.empty(); };
  A->onHdrPart = [m](int t, int part, SkPoint at) { if (m.S() && t >= 0 && t < (int)m.S()->tracks.size()) m.headerPart(t, part, at); };
  auto C = [&](const char* id, const char* title, const char* group, const char* words, std::function<void(int)> f) {
    frame::CommandDef c;
    c.id = id;
    c.title = title;
    c.group = group;
    c.keywords = words;
    AppCore* ap = &app;
    c.run = [ap, f] {
      Song* S = songOf(*ap);
      if (!S) { rest::needSong(*ap); return; }
      const int t = ap->arrangement()->selTrack;
      if (t < 0 || t >= (int)S->tracks.size()) { ap->ui().notify("Select a track first", 0); return; }
      f(t);
    };
    app.frame().cmds.add(std::move(c));
  };
  // on the selected tracks (several headers) or the selected one
  auto sel = [m](int t) { std::vector<int> v = m.A()->severalTracks(t); return v.empty() ? std::vector<int>{t} : v; };
  C("track.duplicate", "Duplicate selected track", "Edit", "copy track", [m, sel](int t) { m.duplicate(sel(t)); });
  C("track.freeze", "Freeze or unfreeze selected track", "Edit", "freeze unfreeze cpu record", [m, sel](int t) {
    if (!unfreezeTracks(*m.ap, sel(t))) freezeAsk(*m.ap, sel(t));
  });
  C("track.keepDials", "Freeze selected track and keep dials…", "Edit", "freeze copy dials cpu plug-in vst record versions collaborate", [m](int t) { copies::open(*m.ap, t); });
  C("track.bounce", "Bounce the selected track to a new audio track", "Edit", "bounce render track audio", [m](int t) { bounceTrack(*m.ap, t); });
  C("track.exportMidi", "Export the selected track as a MIDI file", "File", "midi export track", [m](int t) { exportTrackMidi(*m.ap, t); });
  C("view.spectrumOverlay", "Analyser of selected track", "View", "spectrum overlay analyzer see-through compare", [m](int t) { m.A()->levelSpectrum(t); });
  C("track.note", "Note on selected track", "Edit", "note comment remark reminder memo text sticky", [m](int t) {
    const SkRect h = m.A()->headers()->winRect();
    m.A()->noteMarks->edit(true, m.S()->tracks[t].id, {h.right() + 8, h.top() + 40});
  });
  rest::installSpectrum(app);
}

}  // namespace fn::cmds
