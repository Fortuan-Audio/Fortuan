// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native (task NGP7 part C): DAWproject export / import, the send bundle with notes pinned to bars, signing the
// files you save, a device from a file, the Sampler's zones and round robin, the warp tool.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>

#include "arrange/arrange.h"
#include "copies/copies.h"
#include "devices/catalog.h"
#include "devices/song_link.h"
#include "edits.h"
#include "files/audio.h"
#include "frame/frame.h"
#include "frame/json.h"
#include "json.h"
#include "rest/dawproject.h"
#include "imports/build.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "sha256.h"
#include "zip.h"

namespace fn::rest {

namespace fs = std::filesystem;
using fm::Value;
using frame::Json;

namespace {
Value parse(const std::string& t) { Value v; std::string e; fm::json::read(t, v, e); return v; }
std::string readFile(const std::string& p) { std::ifstream f(fs::u8path(p), std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), {}); }

// ---------------------------------------------------------------- DAWproject
}  // namespace
// one line per kind of thing the other app will not get (or did not send)
void showLeftOut(AppCore& app, const std::string& title, const std::vector<std::string>& left) {
  if (left.empty()) return;
  std::string body;
  for (auto& l : left) body += (body.empty() ? "" : "\n") + ("\u2022 " + l + ".");
  ui::openDialog(app.ui(), title, body, {"OK"}, [](int) {});
}
namespace {
void writeDaw(AppCore& app, const std::string& path, const DawExtra& extra) {
  song::Song* S = songOf(app);
  std::string err;
  std::vector<std::string> left;
  if (!S) return;
  if (!exportDawproject(*S, path, err, &left, extra)) { app.ui().notify("DAWproject export failed: " + err, 3); return; }
  const auto name = fs::u8path(path).filename().u8string();
  app.ui().notify("Exported " + std::string(name.begin(), name.end()), 1);
  showLeftOut(app, "What Other Apps Get", left);
}
// asks whether the tracks' own sound goes along as audio, then where to (when that is not known yet), then writes
void exportDaw(AppCore& app, const std::string& to = "") {
  if (!songOf(app)) return needSong(app);
  AppCore* ap = &app;
  const std::string body =
      "Opens in Bitwig Studio, Cubase, Studio One, n-Track Studio and VST Live. Not in Ableton Live, Logic, Pro Tools or FL Studio.\n\n"
      "Goes along: tracks, notes, audio, tempo, automation, and plug-ins with their settings.\n\n"
      "Stays here: Fortuan's own instruments and effects. With finished sound, each track also comes as audio.";
  ui::openDialog(app.ui(), "Export as DAWproject", body, {"Cancel", "Without Sound", "With Finished Sound"}, [ap, to](int which) {
    song::Song* S = songOf(*ap);
    if (which < 1 || !S) return;
    auto write = [ap, S, which](std::string path) {
      if (path.empty() || songOf(*ap) != S) return;
      if (imports::foreignKind(path) != "DAWproject") path += ".dawproject";
      if (which == 1) return writeDaw(*ap, path, {});
      ap->fileServices().renderTracks([ap, S, path](const std::vector<files::Exporter::Stem>& files) {
        if (files.empty()) return;
        if (songOf(*ap) != S) { ap->ui().notify("Export stopped: another song is open", 2); return; }
        DawExtra extra;
        for (auto& f : files) {
          files::WavInfo w;
          if (const int t = S->trackIndex(f.track); t >= 0 && files::wavInfo(f.file, w)) extra.stems.push_back({t, f.file, w.secs, w.rate, w.channels});
        }
        writeDaw(*ap, path, extra);
      });
    };
    if (!to.empty()) return write(to);
    ap->host().saveFileDialog((S->name.empty() ? std::string("Song") : S->name) + ".dawproject", write);
  });
}
}  // namespace

bool openOtherApp(AppCore& app, const std::string& path) {
  const auto name8 = fs::u8path(path).filename().u8string();
  const std::string file(name8.begin(), name8.end());
  imports::Report rep;
  std::string err;
  auto s = imports::openForeign(path, rep, err);
  if (!s) { app.ui().notify(file + " " + err, 3); return false; }
  if (!app.arrangement() || !app.openInNewTab(std::move(s))) { app.ui().notify(file + " cannot be opened", 3); return false; }
  app.ui().notify("Opened " + file + " as new song", 1);
  std::string body;
  for (auto& l : rep.lines()) body += (body.empty() ? "" : "\n") + ("\u2022 " + l + ".");
  if (!body.empty()) ui::openDialog(app.ui(), "From " + (rep.app.empty() ? imports::foreignApp(path) : rep.app), body, {"OK"}, [](int) {});
  return true;
}

namespace {
// ---------------------------------------------------------------- the bundle and notes per bar
// S.barNotes = [{bar (1 = the first), text}]
std::vector<Value> barNotes(const song::Song& s) {
  std::vector<Value> v;
  Value N = s.value().get("barNotes");
  for (size_t i = 0; i < N.size(); ++i) v.push_back(N.at(i));
  return v;
}
void fillBundle(AppCore& app, Sheet* sh);
void fillBundle(AppCore& app, Sheet* sh) {
  AppCore* ap = &app;
  sh->body->clearChildren();
  song::Song* S = songOf(app);
  if (!S) return;
  const int bar = S->sigs.pos(std::max(0.0, app.arrangement()->cursor())).bar + 1;
  View* r = sh->body->add<View>();
  r->row().alignItems(1).gap(6);
  auto* tf = r->add<ui::TextField>("", "A note for bar " + std::to_string(bar), 260);
  auto pin = [ap, sh, tf, bar] {
    song::Song* S = songOf(*ap);
    if (!S || tf->value().empty()) return;
    auto v = barNotes(*S);
    fm::ObjBuilder b;
    b.set(fm::key("bar"), Value::num(bar));
    b.set(fm::key("text"), Value::str(tf->value()));
    v.push_back(b.build());
    std::stable_sort(v.begin(), v.end(), [](const Value& x, const Value& y) { return x.get("bar").num() < y.get("bar").num(); });
    S->setSongKey("barNotes", fm::makeArr(std::move(v)));
    ap->arrangement()->edited(false);
    fillBundle(*ap, sh);
  };
  tf->onEnter = [pin](const std::string&) { pin(); };
  r->add<ui::Button>("Pin to bar " + std::to_string(bar), pin);
  auto notes = barNotes(*S);
  for (int i = 0; i < (int)notes.size(); ++i) {
    View* n = sh->body->add<View>();
    n->row().alignItems(1).gap(6);
    n->add<ui::Label>("Bar " + std::to_string((int)notes[i].get("bar").num()) + ": " + std::string(notes[i].get("text").str()), 2, ui::Label::Ink)->grow();
    n->add<ui::Button>("Remove", [ap, sh, i] {
      song::Song* S = songOf(*ap);
      if (!S) return;
      auto v = barNotes(*S);
      if (i < (int)v.size()) v.erase(v.begin() + i);
      S->setSongKey("barNotes", fm::makeArr(std::move(v)));
      ap->arrangement()->edited(false);
      fillBundle(*ap, sh);
    });
  }
  sh->body->add<ui::Button>("Save bundle…", [ap] {
    song::Song* S = songOf(*ap);
    if (!S) return;
    if (S->path.empty() || S->dirty()) { ap->ui().notify("Save the song first: the bundle takes the saved file.", 2); return; }
    copies::leave(*ap, [ap](bool go) {
      song::Song* S = songOf(*ap);
      if (!go || !S) return;
      if (S->dirty() && !ap->arrangement()->save()) return;  // copies were taken out
      ap->host().saveFileDialog(fs::path(S->path).stem().string() + " bundle.zip", [ap](std::string out) {
        std::string err;
        if (!out.empty() && !saveBundle(*ap, out, err)) ap->ui().notify("Bundle failed: " + err, 3);
        else if (!out.empty()) ap->ui().notify("Bundle saved: " + fs::path(out).filename().string(), 1);
      });
    });
  });
  sh->note->setText("Notes are pinned to bars and saved in the song. The bundle is one ZIP: the song, its audio and the notes as text.");
}
}  // namespace

bool saveBundle(AppCore& app, const std::string& out, std::string& err) {
  song::Song* S = songOf(app);
  if (!S || S->path.empty()) { err = "the song has no file yet"; return false; }
  const std::string bytes = readFile(S->path);
  if (bytes.empty()) { err = "cannot read " + S->path; return false; }
  std::string name = fs::path(S->path).filename().string(), txt = "Notes per bar · " + fs::path(S->path).stem().string() + "\n\n";
  for (char& c : name) if (!(std::isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) c = '_';
  for (auto& n : barNotes(*S)) txt += "Bar " + std::to_string((int)n.get("bar").num()) + ": " + std::string(n.get("text").str()) + "\n";
  fm::zip::Writer w;
  if (!w.add(name, bytes, false) || !w.add("notes.txt", txt, true) || !w.add("notes.json", fm::json::toText(fm::makeArr(barNotes(*S))), true)) {
    err = "cannot pack";
    return false;
  }
  w.finish();
  std::ofstream o(fs::u8path(out), std::ios::binary);
  o.write(w.bytes().data(), (std::streamsize)w.bytes().size());
  if (!o) { err = "cannot write " + out; return false; }
  return true;
}

// ---------------------------------------------------------------- signing the files you save
std::string hmacHex(const std::string& key, const std::string& msg) {
  std::string k = key;
  if (k.size() > 64) { fm::Sha256 h; h.update(k.data(), k.size()); uint8_t d[32]; h.digest(d); k.assign((const char*)d, 32); }
  k.resize(64, '\0');
  std::string ip(64, 0), op(64, 0);
  for (int i = 0; i < 64; ++i) { ip[i] = (char)(k[i] ^ 0x36); op[i] = (char)(k[i] ^ 0x5c); }
  fm::Sha256 a;
  a.update(ip.data(), 64);
  a.update(msg.data(), msg.size());
  uint8_t inner[32];
  a.digest(inner);
  fm::Sha256 b;
  b.update(op.data(), 64);
  b.update(inner, 32);
  uint8_t d[32];
  b.digest(d);
  static const char* x = "0123456789abcdef";
  std::string o(64, '0');
  for (int i = 0; i < 32; ++i) { o[2 * i] = x[d[i] >> 4]; o[2 * i + 1] = x[d[i] & 15]; }
  return o;
}

std::string signingKey(const std::string& settingsDir) {
  const std::string p = settingsDir + "/sign-key.txt";
  std::string k = readFile(p);
  if (k.size() >= 64) return k.substr(0, 64);
  std::random_device rd;
  static const char* x = "0123456789abcdef";
  k.clear();
  for (int i = 0; i < 64; ++i) k += x[rd() & 15];
  std::ofstream(fs::u8path(p)) << k;
  return k;
}

std::string signatureJson(const song::Song& s, const std::string& key) {
  const std::string body = fm::json::toText(s.value()), sha = fm::Sha256::hex(body);
  char at[32];
  std::time_t t = std::time(nullptr);
  std::strftime(at, sizeof at, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
  return "{\"kind\":\"fortuan-signature\",\"v\":1,\"at\":\"" + std::string(at) + "\",\"sha256\":\"" + sha + "\",\"hmac\":\"" + hmacHex(key, sha) +
         "\",\"key\":\"" + fm::Sha256::hex(key).substr(0, 16) + "\"}";
}

bool signatureOk(const song::Song& s, const std::string& sigJson, const std::string& key) {
  Value v = parse(sigJson);
  const std::string sha = fm::Sha256::hex(fm::json::toText(s.value()));
  return std::string(v.get("sha256").str()) == sha && std::string(v.get("hmac").str()) == hmacHex(key, sha);
}

namespace {
// ---------------------------------------------------------------- a device from a file
bool importDevice(AppCore& app, const std::string& path, std::string& err) {
  song::Song* S = songOf(app);
  ui::ArrangeScreen* A = app.arrangement();
  if (!S) { err = "no song"; return false; }
  Value v = parse(readFile(path));
  if (v.get("device").isObj()) v = v.get("device");
  if (!v.isObj()) { err = "not a device file (JSON)"; return false; }
  const std::string type = v.get("type").isStr() ? std::string(v.get("type").str()) : std::string(v.get("preset").str());
  const dev::Catalog& C = dev::Catalog::get();
  const int t = A->selTrack;
  if (t < 0 || t >= (int)S->tracks.size()) { err = "select a track first"; return false; }
  if (const dev::DeviceDef* d = C.fx(type); d && d->offered) {
    Value fx = dev::newFx(*d, "fx" + fm::edits::newId());
    if (v.get("p").isObj()) fx = fm::objWith(fx, fm::key("p"), v.get("p"));
    const bool ok = S->editTrack(t, "Add a device from a file", [&](Value& tr) {
      std::vector<Value> xs;
      Value F = tr.get("fx");
      for (size_t i = 0; i < F.size(); ++i) xs.push_back(F.at(i));
      xs.push_back(fx);
      tr = fm::objWith(tr, fm::key("fx"), fm::makeArr(std::move(xs)));
      return true;
    });
    if (ok) A->edited(true);
    return ok;
  }
  if (const dev::DeviceDef* d = C.inst(type)) {
    if (!S->tracks[t].sound()) { err = "a group or a return takes no instrument"; return false; }
    Value inst = dev::newInst(*d);
    if (const auto* r = v.obj())
      for (uint32_t i = 0; i < r->size(); ++i)
        if (fm::keyText(r->keyAt(i)) != "type") inst = fm::objWith(inst, r->keyAt(i), r->valAt(i));
    inst = fm::objWith(inst, fm::key("preset"), Value::str(type));
    const bool ok = S->editTrack(t, "Add a device from a file", [&](Value& tr) { tr = fm::objWith(tr, fm::key("inst"), inst); return true; });
    if (ok) A->edited(true);
    return ok;
  }
  err = "unknown device type '" + type + "'";
  return false;
}
}  // namespace

// ---------------------------------------------------------------- the Sampler's zones and round robin
// 421Thalamus reads a zone's sample as <its key>.wav next to the scene (the arrangement's work folder, the song's audio
// folder's parent); the song keeps it as an audio buffer. Copies the missing ones; returns how many it wrote.
int ensureZoneFiles(const song::Song& s) {
  if (s.audioDir().empty()) return 0;
  const fs::path dir = fs::path(s.audioDir()).parent_path();
  int n = 0;
  for (size_t t = 0; t < s.tracks.size(); ++t) {
    Value Z = s.trackValue((int)t).get("inst").get("npz");
    for (size_t i = 0; i < Z.size(); ++i) {
      std::string k = std::string(Z.at(i).get("f").str());
      if (k.empty()) continue;
      const std::string src = s.wavPath(k);
      for (char& ch : k) if (!(std::isalnum((unsigned char)ch) || ch == '_' || ch == '.' || ch == '-')) ch = '_';
      const fs::path dst = dir / (k + ".wav");
      std::error_code ec;
      if (src.empty() || fs::exists(dst, ec)) continue;
      fs::copy_file(fs::u8path(src), dst, ec);
      n += !ec;
    }
  }
  return n;
}

// t.inst.npz = [{f (buffer id), lo, hi, root, vlo, vhi}], t.inst.zrr = "turn" | "rand"
bool addZone(AppCore& app, int track, const std::string& file, int lo, int hi, int root, std::string& err) {
  song::Song* S = songOf(app);
  if (!S || track < 0 || track >= (int)S->tracks.size()) { err = "no track"; return false; }
  Value inst = S->trackValue(track).get("inst");
  if (std::string(inst.get("preset").str()) != "sampler") { err = "the track's instrument is not the Sampler"; return false; }
  files::Pcm p;
  if (!files::readAudio(file, p, err)) return false;
  const std::string buf = S->addAudio(p.L, p.R, p.sr, err);
  if (buf.empty()) return false;
  std::vector<Value> zs;
  Value Z = inst.get("npz");
  for (size_t i = 0; i < Z.size(); ++i) zs.push_back(Z.at(i));
  fm::ObjBuilder z;
  z.set(fm::key("f"), Value::str(buf));
  z.set(fm::key("lo"), Value::num(std::clamp(lo, 0, 127)));
  z.set(fm::key("hi"), Value::num(std::clamp(std::max(lo, hi), 0, 127)));
  z.set(fm::key("root"), Value::num(std::clamp(root, 0, 127)));
  z.set(fm::key("vlo"), Value::num(0));
  z.set(fm::key("vhi"), Value::num(127));
  z.set(fm::key("name"), Value::str(fs::path(file).stem().string()));
  zs.push_back(z.build());
  const bool ok = S->editTrack(track, "Add a zone", [&](Value& t) {
    t = fm::objWith(t, fm::key("inst"), fm::objWith(t.get("inst"), fm::key("npz"), fm::makeArr(std::move(zs))));
    return true;
  });
  ensureZoneFiles(*S);
  if (ok) app.arrangement()->edited(true);
  return ok;
}

void installC(AppCore& app, Reg& C) {
  AppCore* ap = &app;
  frame::Prefs& P = app.frame().prefs;
  frame::Prefs* pp = &P;
  P.define("files.sign", Json(false));

  C("file.exportDawproject", "Export as DAWproject (for Bitwig, Studio One, Cubase and other apps)…", "File", "dawproject export bitwig studio one cubase",
    [ap] { exportDaw(*ap); });
  C("file.exportAbleton", "Save for Live (Ableton Live Set)…", "File", "ableton live set als export save", [ap] { exportLive(*ap); });
  app.fileServices().saveOther = [ap](const std::string& path, const std::string& ext) { if (ext == "als") saveForLive(*ap, path); else exportDaw(*ap, path); };
  C("file.importDawproject", "Open a DAWproject (from Bitwig, Studio One, Cubase and other apps)…", "File", "dawproject import open bitwig",
    [ap] {
      ap->host().openFileDialog([ap](std::vector<std::string> paths) {
        if (paths.empty()) return;
        if (imports::foreignKind(paths[0]) != "DAWproject") { ap->ui().notify("Not a DAWproject (.dawproject)", 2); return; }
        openOtherApp(*ap, paths[0]);
      });
    });
  C("file.importAbleton", "Open Ableton Live Set…", "File", "ableton live set als import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Ableton Live") { ap->ui().notify("Not an Ableton Live Set (.als)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importBitwig", "Open Bitwig Studio project…", "File", "bitwig studio project bwproject import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Bitwig Studio") { ap->ui().notify("Not a Bitwig Studio project (.bwproject)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importReaper", "Open REAPER project…", "File", "reaper project rpp import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "REAPER") { ap->ui().notify("Not a REAPER project (.rpp)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importCubase", "Open Cubase project…", "File", "cubase nuendo project cpr import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Cubase") { ap->ui().notify("Not a Cubase project (.cpr)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importLogic", "Open Logic Pro project…", "File", "logic pro project logicx import open other app daw apple", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Logic") { ap->ui().notify("Not a Logic Pro project (.logicx)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importFlStudio", "Open FL Studio project…", "File", "fl studio fruity loops project flp import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "FL Studio") { ap->ui().notify("Not an FL Studio project (.flp)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importStudioOne", "Open Studio One song…", "File", "studio one presonus fender song import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Studio One") { ap->ui().notify("Not a Studio One song (.song)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.importProTools", "Open Pro Tools session…", "File", "pro tools session ptx ptf avid import open other app daw", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      if (imports::foreignApp(paths[0]) != "Pro Tools") { ap->ui().notify("Not a Pro Tools session (.ptx, .ptf)", 2); return; }
      openOtherApp(*ap, paths[0]);
    });
  });
  C("file.bundle", "Send bundle and notes per bar", "File", "bundle send share notes bar collaborate", [ap] {
    if (!songOf(*ap)) return needSong(*ap);
    fillBundle(*ap, openSheet(*ap, "bundle", std::make_unique<Sheet>("Bundle and notes per bar", 480)));
  });

  // signing: every save adds sign/signature.json (an HMAC of the song's SHA-256 with this computer's own key)
  const std::string key = signingKey(app.host().settingsDir());
  auto prev = song::Song::previews;
  song::Song::previews = [prev, pp, key](const song::Song& s) {
    std::vector<std::pair<std::string, std::string>> v = prev ? prev(s) : std::vector<std::pair<std::string, std::string>>{};
    if (pp->flag("files.sign")) v.push_back({"sign/signature.json", signatureJson(s, key)});
    return v;
  };
  C("share.sign", "Sign the files I save (on or off)", "File", "sign signature trust verify", [ap, pp] {
    const bool v = !pp->flag("files.sign");
    pp->set("files.sign", Json(v));
    ap->ui().notify(v ? "Saved songs are signed by this computer (sign/signature.json in the file)" : "Saved songs are not signed", 0);
  }, [pp] { return pp->flag("files.sign"); });

  C("device.import", "Add a device from a file", "Insert", "import device preset file", [ap] {
    ap->host().openFileDialog([ap](std::vector<std::string> paths) {
      if (paths.empty()) return;
      std::string err;
      if (importDevice(*ap, paths[0], err)) ap->ui().notify("Added from " + fs::path(paths[0]).filename().string(), 1);
      else ap->ui().notify("Can't add device: " + err, 3);
    });
  });
  // a song opened with zones: their samples next to the scene, then the engine loads again
  auto before = app.arrangement()->onSongChanged;
  app.arrangement()->onSongChanged = [ap, before] {
    if (before) before();
    if (song::Song* S = songOf(*ap)) if (ensureZoneFiles(*S)) ap->arrangement()->edited(true);  // once: the files exist after
  };
  installInstWindows(app);
  installCasts(app);
  C("smp.zones", "Sampler zones and round robin…", "Devices", "sampler zones multisample round robin velocity keys", [ap] {
    song::Song* S = songOf(*ap);
    if (!S) return needSong(*ap);
    const int t = ap->arrangement()->selTrack;
    openZones(*ap, t >= 0 && t < (int)S->tracks.size() ? S->tracks[t].id : "");
  });
  C("wz.tool", "Warp tool: widen an audio clip in place and drag its hits", "Edit", "warp tool hits stretch", [ap] {
    ui::ArrangeScreen* A = ap->arrangement();
    const bool on = A->tool != ui::ArrangeScreen::Tool::Warp;
    A->setTool(on ? ui::ArrangeScreen::Tool::Warp : ui::ArrangeScreen::Tool::Pointer);
    ap->ui().notify(on ? "Warp tool (Shift+W): press an audio clip to warp it, drag to move or set a marker" : "Pointer tool", 0);
  }, [ap] { return ap->arrangement()->tool == ui::ArrangeScreen::Tool::Warp; });
}

}  // namespace fn::rest
