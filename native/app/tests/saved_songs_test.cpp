// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: songs that must not get lost (the bug hunt of 31 Dec 2026), in the whole app: a song with very many tracks opens
// again, a closed song whose tracks are all in the archive is kept, the autosave comes though nothing is touched any more, and unsaved
// work that comes back never goes over a file that was saved elsewhere since.
//   fortuan_native_saved_songs_test --out DIR     (exit 0 = every check passed)
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "arrange/arrange.h"
#include "clipfx/render.h"
#include "core/app_core.h"
#include "core/ui/widgets.h"
#include "devices/dock.h"
#include "files/audio.h"
#include "frame/frame.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "json.h"
#include "pf421.h"
#include "zip.h"
#include "platform/fontmgr.h"
#include "song/engine.h"
#include "song/song.h"

namespace fs = std::filesystem;
using namespace fn;

namespace {
int gFails = 0, gChecks = 0;
void check(bool ok, const std::string& what) {
  ++gChecks;
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  std::function<void(std::string)> saveReply;
  void saveFileDialog(const std::string&, std::function<void(std::string)> done) override { saveReply = std::move(done); }
  bool answerSave(const std::string& path) {
    auto done = std::exchange(saveReply, {});
    if (!done) return false;
    done(path);
    return true;
  }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
  std::vector<double> later;
  static double clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
  void callLater(double s) override { later.push_back(clock() + s); }
  std::atomic<bool> woken{false};
  void wakeFromThread() override { woken = true; }
};

struct App {
  TestHost host;
  std::unique_ptr<AppCore> app;
  sk_sp<SkSurface> surf;
  std::string out;
  double now = 0;
  const bool real;
  const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
  int drawn = 0;
  const int W = 1500, H = 1000;
  App(const std::string& o, const std::string& theme, bool realTime = false) : out(o), real(realTime) {
    host.dir = o + "/state";
    fs::create_directories(host.dir);
    app = std::make_unique<AppCore>(host, 0, false);
    if (!theme.empty()) app->frame().prefs.set("look.theme", frame::Json(theme));
    surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    settle(0.2);
    check(app->newSong(""), "a new song");
    app->showArrangement(true);
    app->showDevices(true);
    settle(0.4);
  }
  void frame() {
    if (real) {
      std::this_thread::sleep_for(std::chrono::milliseconds(8));
      now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    } else now += 1 / 60.0;
    if (host.woken.exchange(false)) app->engineReady();
    for (size_t i = host.later.size(); i-- > 0;) if (host.later[i] <= TestHost::clock()) { host.later.erase(host.later.begin() + (long)i); app->timeUp(); }
    if (!app->needsFrame(now)) return;
    ++drawn;
    app->draw(surf->getCanvas(), W * 2, H * 2, 2, now);
    app->frameDone({2.0, -1, 1000 / 60.0});
  }
  void settle(double s = 0.3) { until(nullptr, s); }
  song::Song* song() { return app->arrangement()->song(); }
  bool until(const std::function<bool()>& is, double most) {
    for (const double end = now + most; now < end && !(is && is());) frame();
    return is && is();
  }
};
int keptSongs(const App& a) {
  int n = 0;
  std::error_code ec;
  for (auto it = fs::directory_iterator(a.host.dir + "/autosave", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) n += it->path().extension() == ".421";
  return n;
}
}  // namespace

int main(int argc, char** argv) {
  std::string out = "saved-songs-out";
  for (int i = 1; i + 1 < argc; ++i) if (std::string(argv[i]) == "--out") out = argv[++i];
  fs::remove_all(out);
  fs::create_directories(out);
  out = fs::absolute(out).string();
  std::string err;
  {
    const std::string path = out + "/Recording.421";
    fm::Value root;
    fm::json::read(R"({"bpm":120,"tracks":[{"id":"rec","name":"Record","kind":"audio","clips":[]}]})", root, err);
    song::Song recording, reopened;
    check(recording.openValue(root, "Recording") && recording.save(path, err), "save before recording");
    recording.writeAudio(out + "/recording-audio", err);  // (the app gives each song its audio folder)
    const std::string id = recording.addAudio(std::vector<float>(48000, 0.1f), {}, 48000, err);
    const std::string clip = recording.addAudioClip(0, id, 0, "Take");
    const std::string sound = recording.soundBytes(id);
    check(!clip.empty() && !sound.empty(), "pending take has audio");
    std::string previous, after;
    fm::pf::readFile(path, previous);

    // The writer can serialise this metadata, but the file reader limits nesting.
    fm::Value nested = fm::Value::num(1);
    for (int i = 0; i < 70; ++i) nested = fm::makeArr({nested});
    auto edit = recording.store().begin("Deep metadata");
    edit.set({fm::Seg::key(fm::key("testMetadata"))}, nested);
    edit.commit();
    check(!recording.save("", err) && recording.dirty() && recording.soundBytes(id) == sound,
          "unreadable save keeps the recording pending");
    check(fm::pf::readFile(path, after) && after == previous && !previous.empty(), "prior song survives the failed save");
    check(recording.undo(), "remove the unreadable metadata");

    auto hook = song::Song::beforeWrite;
    song::Song::beforeWrite = [](const song::Song&) { return false; };
    const std::string copy = out + "/Recording copy.421";
    check(!recording.save("", err) && recording.dirty() && fm::pf::readFile(path, after) && after == previous,
          "pending plug-in state refuses to replace the saved song");
    check(!recording.saveCopy(copy, err) && !fs::exists(copy), "pending plug-in state refuses a saved copy");
    song::Song::beforeWrite = std::move(hook);
    check(recording.save("", err) && reopened.open(path, err) && reopened.soundBytes(id) == sound && !sound.empty(),
          "retry saves the complete take");

    std::vector<double> cuts;
    for (int i = 1; i <= 1050; ++i) cuts.push_back(i / 2000.0);
    const auto kept = recording.keepMark();
    recording.setAudioCuts(id, cuts);
    check(recording.dirty() && recording.keepMark() != kept, "editing only slice markers marks a song for recovery");
    check(recording.save("", err) && reopened.open(path, err) && reopened.audio.count(id) && reopened.audio.at(id).cuts == cuts,
          "save and reopen all edited slice markers on archived audio");
    recording.setAudioCuts(id, {});
    check(recording.saveCopy(copy, err) && reopened.open(copy, err) && reopened.audio.count(id) && reopened.audio.at(id).cuts.empty(),
          "a saved copy keeps the removal of slice markers");
    recording.name = "Vocal edit";
    recording.setUnsaved();
    check(recording.save("", err) && reopened.open(path, err) && reopened.name == "Vocal edit", "a tab rename survives opening the file directly");
    fs::copy_file(path, out + "/Renamed outside.421");
    check(reopened.open(out + "/Renamed outside.421", err) && reopened.name == "Renamed outside", "a file renamed outside shows its new name");
  }
  err.clear();
  {  // more tracks than the readers used to take
    std::string T;
    for (int i = 0; i < 2100; ++i) T += (i ? "," : "") + std::string("{\"id\":\"t") + std::to_string(i) + "\",\"name\":\"T\",\"kind\":\"audio\",\"color\":\"#4cc9f0\",\"clips\":[]}";
    fm::Value v;
    fm::json::read("{\"bpm\":120,\"tracks\":[" + T + "]}", v, err);
    song::Song a, b;
    a.openValue(v, "Many");
    check(a.save(out + "/Many.421", err), "2100 tracks: saved " + err);
    check(b.open(out + "/Many.421", err) && b.tracks.size() == 2100, "and opened again " + err);
  }
  {  // the sound inside an old .audiolab goes along into the .421
    std::vector<float> L(4800), R(4800);
    for (size_t i = 0; i < L.size(); ++i) { L[i] = (float)(i % 100) / 200; R[i] = -L[i]; }
    const std::string js = "{\"format\":\"audiolab\",\"formatVersion\":1,\"name\":\"Old\",\"project\":{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"name\":\"Rec\",\"kind\":\"audio\","
                           "\"color\":\"#4cc9f0\",\"clips\":[{\"id\":\"c1\",\"name\":\"Take\",\"buf\":\"b7\",\"start\":0,\"len\":0.2,\"off\":0}]}]},\"view\":{},"
                           "\"audio\":[{\"id\":\"b7\",\"sr\":48000,\"ch\":2,\"len\":4800,\"off\":0}]}";
    std::string raw = "AUDIOLAB", z;
    for (const uint32_t v : {1u, (uint32_t)js.size()}) for (int k = 0; k < 4; ++k) raw += (char)(v >> (8 * k) & 255);
    raw += js;
    raw.append((const char*)L.data(), L.size() * 4).append((const char*)R.data(), R.size() * 4);
    fm::zip::deflateRaw(raw, z, 6);
    std::ofstream(out + "/Old.audiolab", std::ios::binary) << std::string("\x1f\x8b\x08\0\0\0\0\0\0\x03", 10) + z + std::string(8, '\0');
    song::Song a, b;
    check(a.open(out + "/Old.audiolab", err), "an old .audiolab opens " + err);
    check(!a.save("", err), "its sounds were not read yet: it is not saved without them");
    err.clear();
    check(a.writeAudio(out + "/old-audio", err) == 1, "its sound is read " + err);
    check(a.save("", err) && a.path == out + "/Old.421", "and saved as .421 " + err);
    check(b.open(out + "/Old.421", err) && b.writeAudio(out + "/new-audio", err) == 1 && b.audio.count("b7") && b.audio.at("b7").len == 4800, "the sound is in it " + err);
    auto bytes = [](const std::string& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), {}); };
    check(!bytes(out + "/old-audio/a_b7.wav").empty() && bytes(out + "/old-audio/a_b7.wav") == bytes(out + "/new-audio/a_b7.wav"), "sample for sample");
  }
  {  // A new standby recording uses the same archive entry as the earlier one.
    fm::Value root;
    check(fm::json::read(R"({"bpm":120,"tracks":[{"id":"t1","name":"Lead","kind":"audio","clips":[]}]})", root, err),
          "standby song fixture is valid");
    song::Song s;
    check(s.openValue(root, "Standby"), "standby song is open");
    files::Pcm pcm;
    pcm.L.assign(1024, 0.25f);
    const song::Song::Standby first{"first", files::encodeFlac(pcm, 24), ""};
    pcm.L.assign(1024, -0.25f);
    const song::Song::Standby second{"second", files::encodeFlac(pcm, 24), ""};
    check(!first.flac.empty() && !second.flac.empty() && first.flac != second.flac, "the two recordings have different sound");
    const std::string path = out + "/Standby.421";
    auto reopenedWith = [&](const song::Song::Standby& take) {
      fm::pf::Song opened;
      fm::zip::Reader zip;
      std::string recording;
      return fm::pf::open(path, opened, err) && zip.open(opened.bytes, err) &&
             zip.get("standby/t1.flac", 1 << 20, recording, err) && recording == take.flac &&
             opened.view.get("standby").get("t1").get("sig").str() == take.sig;
    };
    s.putStandby("t1", first);
    check(s.save(path, err) && reopenedWith(first), "the first standby recording and its signature reopen");
    s.putStandby("t1", second);
    check(s.save("", err) && reopenedWith(second),
          "the reopened song holds the replacement standby recording and its signature");
  }
  {  // a sound comes back from the file as it played before: 24-bit sound bit for bit, sound over full scale not cut off, the rest as it was rounded
    fm::Value root;
    song::Song s, t;
    fm::json::read(R"({"bpm":120,"tracks":[{"id":"t","kind":"audio","clips":[]}]})", root, err);
    s.openValue(root, "Kept");
    s.writeAudio(out + "/kept-a", err);
    std::vector<float> grid(20000), loud(20000), fine(20000);
    uint32_t q = 5;
    for (size_t i = 0; i < grid.size(); ++i) {
      q ^= q << 13; q ^= q >> 17; q ^= q << 5;
      grid[i] = (float)((int)(q % 16000001) - 8000000) / 8388608.f;
      loud[i] = 1.7f * std::sin(0.05f * (float)i);
      fine[i] = 0.3f * std::sin(0.031f * (float)i);
    }
    const std::pair<const char*, const std::vector<float>*> all[] = {{"grid", &grid}, {"loud", &loud}, {"fine", &fine}};
    for (auto& [id, x] : all) s.addAudioAs(id, *x, {}, 48000, err);
    check(s.save(out + "/Kept.421", err) && t.open(out + "/Kept.421", err) && t.writeAudio(out + "/kept-b", err) == 3, "a song with three sounds opens again");
    for (auto& [id, x] : all) {
      files::Pcm before, after;
      const bool read = files::readAudio(s.wavPath(id), before, err) && files::readAudio(t.wavPath(id), after, err);
      check(read && before.L == after.L && after.L.size() == x->size(), std::string(id) + ": opened again it plays the same samples as before");
      if (x != &fine) check(read && after.L == *x, std::string(id) + ": and they are the ones that came in");
    }
  }
  {  // two files may use the same buffer and clip IDs for different sounds
    const std::string one = out + "/Positive.421", two = out + "/Negative.421";
    fm::Value root;
    check(fm::json::read(R"({"bpm":120,"tracks":[{"id":"t","kind":"audio","clips":[{"id":"c","buf":"b7","start":0,"len":0.2,"cd":{"pol":true}}]}]})",
                         root, err), "a clip with a polarity effect");
    auto make = [&](const std::string& path, float sample) {
      song::Song s;
      if (!s.openValue(root, "Audio")) return false;
      s.writeAudio(path + "-source", err);
      return s.addAudioAs("b7", std::vector<float>(4800, sample), {}, 48000, err) == "b7" && s.save(path, err);
    };
    check(make(one, 0.25f) && make(two, -0.5f), "two files with the same buffer ID and different audio");
    App a(out + "/audio-tabs", "");
    clipfx::SongHooks hooks;
    hooks.song = [&] { return a.song(); };
    const auto model = clipfx::makeSongModel(hooks);
    clipfx::RenderCache cache(*model, out + "/audio-tabs/renders");
    auto firstSample = [&](const std::string& path, float sample) {
      files::Pcm p;
      return files::readAudio(path, p, err) && !p.L.empty() && std::abs(p.L.front() - sample) < 0.001f;
    };
    auto rendered = [&] {
      cache.forget();
      cache.changed(0);
      cache.waitIdle(0);
      const auto* state = cache.state("c");
      return state ? state->file : std::string();
    };
    auto warpSource = [&](std::string& key) {
      song::Clip clip;
      clip.buf = "b7";
      clip.warpOn = true;
      clip.warpMode = "pitch";
      clip.warp = {{0, 0}, {0.1, 0.2}};
      fm::Value job;
      return fm::json::read(a.song()->warpJob(clip, "warp.raw", key), job, err) &&
             job.get("kind").str() == "stretch" && job.get("in").str() == a.song()->wavPath("b7");
    };
    check(a.app->openSong(one) && firstSample(a.song()->wavPath("b7"), 0.25f), "first tab decodes its own recording");
    const int first = a.app->tab();
    std::string firstWarp, secondWarp;
    check(warpSource(firstWarp), "the first warp job reads its song's recording");
    check(firstSample(rendered(), -0.25f), "first recording with the polarity effect");
    check(a.app->openSong(two) && firstSample(a.song()->wavPath("b7"), -0.5f), "second tab decodes its own recording");
    check(warpSource(secondWarp) && firstWarp != secondWarp, "the second warp job reads its own recording and uses a different cache key");
    check(firstSample(rendered(), 0.5f), "same clip IDs and effects render the second recording");
    check(a.app->switchTab(first) && firstSample(a.song()->wavPath("b7"), 0.25f), "switching back plays the first recording");
  }
  {
    App a(out + "/save-tabs", "");
    const std::string one = a.host.dir + "/One.421", alias = a.host.dir + "/./One.421";
    a.song()->setBpm(101);
    check(a.song()->save(one, err), "save the first tab");
    const int first = a.app->tab();
    check(a.app->newSong("beat", 145), "make a different song in the next tab");
    const int second = a.app->tab();
    a.song()->setBpm(146);
    auto originalOnDisk = [&] {
      song::Song disk;
      return disk.open(one, err) && disk.bpm == 101;
    };
    auto& cmds = a.app->frame().cmds;
    cmds.run("project.saveCopy");
    check(a.host.answerSave(alias) && originalOnDisk(), "Save a Copy cannot replace the file of another open tab");
    cmds.run("file.saveAs");
    check(a.host.answerSave(alias) && originalOnDisk() && a.song()->path.empty() && a.song()->dirty(),
          "Save As cannot give two tabs the same file");
    const int count = a.app->tabCount();
    check(a.app->openSong(alias) && a.app->tab() == first && a.app->tabCount() == count,
          "opening a different spelling of the same path goes to its existing tab");
    for (const char* command : {"file.saveAs", "project.saveCopy"}) {
      const std::string to = a.host.dir + "/" + command + ".421";
      check(a.app->switchTab(second), "return to the song to save");
      cmds.run(command);
      check(a.app->switchTab(first) && a.host.answerSave(to) && !fs::exists(to) && a.song()->path == one,
            std::string(command) + " never saves a different tab after the dialog opens");
    }
    auto* arrangement = a.app->arrangement();
    a.song()->addFx(0, "filter", {{"freq", 800}}, 0);
    arrangement->selectTrack(0);
    arrangement->edited(true);
    a.settle();
    check(a.song()->save("", err), "save the song before changing a dial");
    const auto effect = a.song()->fxValue(0, 0);
    auto* panel = a.app->devicesDock()->chain()->panel(std::string(effect.get("id").str()));
    check(panel != nullptr, "filter is shown");
    if (panel) {
      panel->setValue("freq", 1100);
      check(!a.song()->dirty(), "the dial is waiting to write its value into the song");
      check(a.app->openSong(one) && a.app->tab() == first && a.app->tabCount() == count && a.song()->path == one &&
            a.song()->dirty() && a.song()->fxValue(0, 0).get("p").get("freq").num() == 1100,
            "reopening the current file settles the dial without switching tabs or detaching the song from its file");
    }
  }
  {
    App a(out + "/linked-tabs", "");
    const fs::path folder = a.host.dir;
    fs::create_directories(folder / "other" / "sub");
    std::error_code ec;
    fs::create_directory_symlink(folder / "other" / "sub", folder / "link", ec);
    if (!ec) {
      const auto one = folder / "One.421";
      const auto two = folder / "other" / "One.421";
      const auto throughLink = folder / "link" / ".." / "One.421";
      a.song()->setBpm(101);
      check(a.song()->save(one.string(), err), "save the first One.421");
      song::Song disk;
      check(disk.open(one.string(), err), "read the first One.421");
      disk.setBpm(146);
      check(disk.save(two.string(), err), "save the other One.421");
      if (fs::equivalent(throughLink, two, ec)) {
        const int count = a.app->tabCount();
        check(a.app->openSong(throughLink.string()) && a.app->tabCount() == count + 1 && a.song()->bpm == 146,
              "opening through a link and its parent follows the real path to a different song");
      }
    }
  }
  const std::string file = out + "/Two computers.421";
  {
    App a(out + "/one", "", true);
    song::Song* S = a.song();
    for (int i = (int)S->tracks.size(); i-- > 0;) S->archiveTrack(i);
    check(S->tracks.empty() && !S->nothing(), "every track in the archive: there is still something in the song");
    a.app->appShown(false);
    check(keptSongs(a) == 1, "and it is kept");
    a.app->appShown(true);
    check(a.app->newSong(""), "another song");
    S = a.song();
    a.app->frame().prefs.set("project.autosaveMin", frame::Json(1.0));
    S->setBpm(131);
    a.app->arrangement()->edited(true);
    const int was = keptSongs(a);
    check(a.until([&] { return keptSongs(a) > was; }, 64), "one edit, then nothing for a minute: the autosave comes all the same");
    check(S->save(file, err), "saved " + err);
    S->setBpm(150);
    a.app->arrangement()->edited(true);
    a.app->appShown(false);  // the unsaved 150 is kept, as when the computer goes to sleep
  }
  {  // the safety copy while the song plays (core/keep_beside.h): written by a thread of its own, the screen goes on
    App a(out + "/plays", "", true);
    song::Song* S = a.song();
    auto kept = [&] { return a.host.dir + "/autosave/" + S->keepId + ".421"; };
    auto bpmOf = [&](const std::string& f) { song::Song b; std::string e; return b.open(f, e) ? b.bpm : -1.0; };
    S->setBpm(121);
    a.app->arrangement()->edited(true);
    a.app->arrangement()->togglePlay();
    a.settle(0.2);
    check(a.app->arrangement()->playing(), "the song plays");
    a.app->beside().slowS = 0.7;  // a slow disk
    const auto t0 = std::chrono::steady_clock::now();
    check(a.app->keepBeside(*S), "a copy is begun while it plays");
    const double hold = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    check(hold < 0.05 && a.app->beside().busy(), "and nothing waits for it (" + std::to_string(hold * 1000) + " ms)");
    S->setBpm(122);
    a.app->arrangement()->edited(true);
    a.settle(0.3);
    check(a.app->arrangement()->playing() && a.app->beside().busy() && bpmOf(kept()) < 0, "the song goes on and is edited while the copy is written");
    check(a.until([&] { return !a.app->beside().busy() && S->keepSeq; }, 4) && bpmOf(kept()) == 121, "the copy is the song as it was when it began");
    check(S->keepSeq != S->keepMark(), "and the edit since then still waits for the next one");
    check(a.app->keepBeside(*S) && a.until([&] { return !a.app->beside().busy() && S->keepSeq == S->keepMark(); }, 4) && bpmOf(kept()) == 122, "the next copy has it");
    const std::string id = S->keepId, own = out + "/Saved meanwhile.421";
    S->setBpm(123);
    a.app->arrangement()->edited(true);
    check(a.app->keepBeside(*S), "one more copy");
    check(S->save(own, err), "the song itself is saved before that copy is done " + err);
    a.app->frame().cmds.run("project.save");  // the app's own Save: the kept copy goes
    a.settle(1.2);
    check(!fs::exists(fs::u8path(a.host.dir + "/autosave/" + id + ".421")) && !a.app->beside().busy() && bpmOf(own) == 123, "then the older copy never comes back");
    a.app->beside().slowS = 0;
    a.app->frame().prefs.set("project.autosaveMin", frame::Json(1.0));
    S->setBpm(124);
    a.app->arrangement()->edited(true);
    check(a.until([&] { return !S->keepId.empty() && bpmOf(kept()) == 124; }, 64) && a.app->arrangement()->playing(), "and by itself, a minute after the last one, while it plays");
  }
  {
    song::Song b;
    check(b.open(file, err), "another computer opens it " + err);
    b.setBpm(99);
    check(b.save("", err), "and saves it");
    fs::last_write_time(fs::u8path(file), fs::file_time_type::clock::now() + std::chrono::seconds(30));
  }
  {
    App a(out + "/one", "", true);
    check(a.app->frame().reopenLast && a.app->frame().reopenLast(), "the next start brings the songs back");
    a.settle(0.3);
    check(a.song()->bpm == 150, "the unsaved work is there");
    check(a.song()->path.empty(), "as a song of its own: Save does not go over the newer file");
  }
  std::printf("%d checks, %d failed\n", gChecks, gFails);
  return gFails ? 1 : 0;
}
