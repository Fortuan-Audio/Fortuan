// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: recording into slots with a recorder that answers when the test says so (clips/slot_rec.cpp). Part of clips_test.cpp.
#pragma once
#include "clips/clips.h"
#include "clips/slot_rec.h"
#include "json.h"

struct SlotHost : ui::ClipsHost {
  song::Song S;
  song::Launcher L;
  std::unique_ptr<song::Engine> eng = song::makeSimEngine();
  ui::SlotRec R{this};
  double beat = 0;
  bool on = false, song = true;
  int starts = 0, stops = 0, plays = 0;
  std::vector<std::function<void(bool)>> started;
  std::vector<std::function<void(ui::SlotSound&&)>> done;
  std::vector<std::string> said;
  explicit SlotHost(const std::string& dir, const std::string& more = "") {
    fm::Value v;
    std::string err;
    const bool ok = fm::json::read(R"({"bpm":120,)" + more + R"("tracks":[{"id":"a","kind":"audio","name":"Voice","clips":[]},{"id":"b","kind":"audio","name":"Guitar","clips":[]},
      {"id":"m","kind":"inst","name":"Keys","clips":[]}]})", v, err);
    check(ok, "the slot song reads " + err);
    S.openValue(v, "slots");
    S.writeAudio(dir, err);
    L.bind(&S, eng.get());
  }
  song::Song* hSong() override { return song ? &S : nullptr; }
  song::Launcher& hLauncher() override { return L; }
  double hBeat() override { return beat; }
  bool hPlaying() override { return on; }
  void hEdited(bool) override {}
  void hNotify(const std::string& t, int) override { said.push_back(t); }
  float hRowTop(int) override { return 0; }
  float hRowH(int) override { return 0; }
  float hY0() override { return 0; }
  void hScrollY(float) override {}
  void hLiveChanged() override {}
  void hRestoreLoop() override {}
  void hPlayFrom(double) override {}
  ui::Window* hWindow() override { return nullptr; }
  bool hPress(const std::string& t, const std::string& s) override { return L.launch(t, s, beat); }
  int hScene(const std::string&) override { return 0; }
  bool hEditSlot(const std::string&, const std::string&) override { return false; }
  void hSelectTrack(int) override {}
  int hSelTrack() override { return 0; }
  std::vector<std::string> hSelClips() override { return {}; }
  void hCommand(const std::string&) override {}
  bool hCommandOn(const std::string&) override { return false; }
  bool hArmed(const std::string&) override { return true; }
  void hArm(const std::string&, bool) override {}
  ui::SlotRec& hSlotRec() override { return R; }
  void hShowInClips(const std::string&, const std::string&) override {}
  bool hSoundStart(const std::string&, std::function<void(bool)> f) override { ++starts; started.push_back(std::move(f)); return true; }
  void hSoundStop(std::function<void(ui::SlotSound&&)> f) override { ++stops; done.push_back(std::move(f)); }
  void hPlayClips() override { ++plays; on = true; }
  void hPref(const char*, const std::string&) override {}
  void answer() { auto f = std::move(started.back()); started.pop_back(); f(true); }
  // the recorder hands over `secs` seconds that began at song beat `from`: the number of every sample is in it
  void hand(double from, double secs, float level = 0) {
    ui::SlotSound t;
    t.beat = from;
    t.L.resize((size_t)(secs * t.sr));
    for (size_t i = 0; i < t.L.size(); ++i) t.L[i] = level ? level : (float)((double)i / t.sr / 100);
    auto f = std::move(done.back());
    done.pop_back();
    f(std::move(t));
  }
  void go(double to) { for (double b = beat; b < to; b += .05) { beat = b; L.update(b); R.update(b); } beat = to; R.update(to); }
  files::Pcm sound(const std::string& t, const std::string& s) {
    files::Pcm p;
    std::string err;
    if (const song::SlotClip* c = S.ses.slot(t, s)) files::readAudio(S.wavPath(c->buf), p, err);
    return p;
  }
};

void testSlotRec(const std::string& out) {
  const std::string dir = out + "/slotrec";
  auto f2 = [](double v) { char b[40]; std::snprintf(b, sizeof b, "%.3f", v); return std::string(b); };
  {  // the song's loop wraps before the take begins. The recorder began 40 ms before the playhead was read
    SlotHost h(dir + "1", R"("loopOn":true,"loopA":0,"loopB":16,)");
    const std::string sc = h.S.addScene("One");
    h.on = true;
    h.S.loopOn = true; h.S.loopA = 0; h.S.loopB = 16;
    h.L.transport = true;
    h.beat = 15;
    h.R.bars = 1;
    h.R.press("a", sc);
    h.answer();
    h.go(15.99);
    h.beat = 0;
    h.R.update(0);
    h.go(4.5);
    check(h.done.size() == 1, "a take after the song's wrap ends by itself");
    if (!h.done.empty()) h.hand(14.92, 3);
    const files::Pcm p = h.sound("a", sc);
    const double first = p.L.size() > 4800 ? p.L[4800] * 100 - .1 : -1;  // the second of the recording that its start holds
    check(p.L.size() == 96000 && std::fabs(first - .54) < .002, "and holds what was played from the wrap on (" + f2(first) + " s, expected 0.540)");
  }
  {  // the take goes round in a loop, and behind the loop the song is faster
    SlotHost h(dir + "2", R"("tempo":[{"b":0,"bpm":120},{"b":8,"bpm":240}],)");
    const std::string sc = h.S.addScene("One");
    h.S.loopOn = true; h.S.loopA = 0; h.S.loopB = 8;
    h.R.bars = 4;
    h.R.press("a", sc);
    h.answer();
    for (int pass = 0; pass < 2; ++pass) { h.go(7.99); h.beat = 0; h.R.update(0); }
    h.go(1);
    check(!h.done.empty(), "four bars round a loop of two end");
    if (!h.done.empty()) h.hand(0, 9);
    check(h.sound("a", sc).L.size() == 384000, "and are as long as they were played (" + std::to_string(h.sound("a", sc).L.size()) + " samples of 384000)");
  }
  {  // an input that came late
    SlotHost h(dir + "3");
    const std::string sc = h.S.addScene("One");
    h.R.bars = 1;
    h.R.press("a", sc);
    h.answer();
    h.go(4.5);
    if (!h.done.empty()) h.hand(.01, 3, .5f);
    const files::Pcm p = h.sound("a", sc);
    float most = 0;
    for (size_t i = 1; i < p.L.size(); ++i) most = std::max(most, std::fabs(p.L[i] - p.L[i - 1]));
    check(p.L.size() == 96000 && most < .02f, "an input that came late starts without a click (largest step " + f2(most) + ")");
  }
  {  // Stop while the input still starts
    SlotHost h(dir + "4");
    const std::string sc = h.S.addScene("One");
    h.R.press("a", sc);
    h.R.stopped();
    h.answer();
    check(!h.R.active() && h.plays == 0 && h.stops == 1, "Stop while the input still starts: the song stays still and the recorder is ended");
    h.R.press("a", sc);
    h.song = false;
    h.answer();
    check(!h.R.active() && h.stops == 2, "the song was closed meanwhile: the recorder is ended too");
  }
  {  // another slot while a take is saved
    SlotHost h(dir + "5");
    const std::string sc = h.S.addScene("One");
    h.R.bars = 1;
    h.R.press("a", sc);
    h.answer();
    h.go(4.5);
    h.R.press("m", sc);
    if (!h.done.empty()) h.hand(0, 3);
    check(!h.sound("a", sc).L.empty() && !h.S.ses.slot("m", sc), "a click on another slot while a take is saved: the take goes into its own");
    h.R.press("a", h.S.addScene("Two"));
    h.answer();
    h.go(6);
    h.R.press("b", sc);
    check(h.starts == 2 && h.stops == 1, "and one recorder runs at a time");
  }
  {  // a waiting take of notes, clicked again
    SlotHost h(dir + "6");
    const std::string sc = h.S.addScene("One");
    const size_t steps = h.S.history().undoSteps().size();
    h.L.launch("a", sc, 0);
    h.on = true;
    h.L.transport = true;
    h.beat = 1;
    h.R.press("m", sc);
    check(h.R.active() && !h.R.running(), "a take of notes waits for the bar line");
    h.R.press("m", sc);
    check(!h.R.active() && !h.S.ses.slot("m", sc) && h.S.history().undoSteps().size() == steps, "a second click before it begins leaves the slot empty");
  }
  {  // overdub with the song's loop off, and into another song
    SlotHost h(dir + "7");
    const std::string sc = h.S.addScene("One");
    h.S.newSlotClip("m", sc, 4);
    h.S.loopOn = false; h.S.loopA = 0; h.S.loopB = 16;
    h.on = true;
    h.L.transport = true;
    h.L.launch("m", sc, 0);
    for (double b = 0; b < 5; b += .05) { h.beat = b; h.L.update(b); }
    h.R.overdub = true;
    h.R.note("m", 60, .8f, true, 5.0);
    h.R.note("m", 60, 0, false, 4.99);
    const song::SlotClip* c = h.S.ses.slot("m", sc);
    check(c && c->notes.size() == 1 && c->notes[0].l < .1, "a short overdubbed note stays short when the loop is off (" + (c && !c->notes.empty() ? f2(c->notes[0].l) : "none") + ")");
    h.R.note("m", 62, .8f, true, 5.1);
    h.R.closed();
    h.R.note("m", 62, 0, false, 5.3);
    check(h.S.ses.slot("m", sc)->notes.size() == 1, "a key held while another song opens writes nothing into it");
  }
}
