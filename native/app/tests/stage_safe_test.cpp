// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// What must not go wrong on a stage, in the running app with 421Thalamus on its pretend sound card:
//  - the sound card is pulled out: the song keeps its time, and the sound comes back where the song would be;
//  - the app is killed in the middle of a recording, as a power cut does: the next start puts the recording back;
//  - Settings > Audio says the way of the sound in one line.
// fortuan_native_stage_safe_test --out <folder>. (--record <folder> is the app that gets killed.)
#include "killed_app.h"
#include "rest/hardware_notes.h"

namespace {
int soundTracks(const song::Song& s) {
  int n = 0;
  for (auto& t : s.tracks) for (auto& c : t.clips) n += !c.buf.empty();
  return n;
}

// the app that dies while it records: a song of its own, saved, or one that was never saved
int recordUntilKilled(const std::string& dir, bool saved) {
  Rig r;
  r.start(dir);
  r.app->newSong("", 90);
  auto* A = r.app->arrangement();
  std::string err;
  if (saved && !A->song()->save(dir + "/Tour.421", err)) return 2;
  if (!r.loaded()) return 3;
  r.run(0.5);
  A->locate(4);
  A->selTrack = -1;
  r.app->frame().cmds.run("transport.record");
  if (!r.until(5, [&] { return r.app->fileServices().recording() && A->playing(); })) return 4;
  r.run(4.2);
  std::ofstream(dir + "/now") << "recording";
  r.run(20);
  return 5;  // nobody killed it
}
}  // namespace

int main(int argc, char** argv) {
  {
    rest::HardwareDelivery delivery;
    rest::HardwarePorts ports;
    std::vector<std::vector<unsigned char>> received;
    const auto receive = [&](const unsigned char* bytes, int n) {
      received.emplace_back(bytes, bytes + n);
      return true;
    };
    const rest::HardwarePort port{receive};
    const int64_t now = 1000000000;
    std::vector<song::Engine::HardwareNote> wait{{now, "Desk", {0x92, 60, 90}}};
    ports["Desk"] = port;
    delivery.send(wait, ports, now);
    ports.clear();
    wait = {{now, "Desk", {0x82, 60, 20}}, {now, "Desk", {0x92, 60, 0}}, {now, "Desk", {0x92, 61, 90}}};
    delivery.send(wait, ports, now);
    check(wait.empty() && received.size() == 1, "an unplugged MIDI output keeps the release without sending to another output");
    ports["Desk"] = port;
    wait = {{now, "Desk", {0x92, 60, 80}}};
    delivery.send(wait, ports, now);
    check(received == std::vector<std::vector<unsigned char>>{{0x92, 60, 90}, {0x82, 60, 0}, {0x92, 60, 80}},
          "the reconnected output gets one release before it plays the key again");

    int refused = 0;
    ports["Desk"] = {[&](const unsigned char* bytes, int n) {
      if (bytes[0] == 0x82 && refused < 2) { ++refused; return false; }
      return receive(bytes, n);
    }};
    wait = {{now, "Desk", {0x82, 60, 20}}};
    delivery.send(wait, ports, now);
    check(delivery.waiting(), "a port that still appears open can refuse the release");
    wait = {{now, "Desk", {0x92, 60, 70}}};
    delivery.send(wait, ports, now);
    check(delivery.waiting() && received.size() == 3, "a refused retry keeps the release ahead of another strike");
    wait = {{now, "Desk", {0x92, 60, 60}}};
    delivery.send(wait, ports, now);
    check(!delivery.waiting() && received == std::vector<std::vector<unsigned char>>{
          {0x92, 60, 90}, {0x82, 60, 0}, {0x92, 60, 80}, {0x82, 60, 0}, {0x92, 60, 60}},
          "the output accepts the pending release before it plays again");
  }
  std::string only, out = "stage-safe-out", record;
  bool saved = false;
  for (int i = 1; i + 1 < argc; i += 2) {
    const std::string a = argv[i];
    if (a == "--out") out = argv[i + 1];
    if (a == "--record") record = argv[i + 1];
    if (a == "--only") only = argv[i + 1];
    if (a == "--saved") saved = argv[i + 1][0] == '1';
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  env("AL_NULL_INPUT_TONE", "440");
  song::useThalamus();
  if (!record.empty()) return recordUntilKilled(record, saved);
  out = fs::absolute(out).string();
  fs::remove_all(out);
  fs::create_directories(out);

  if (only != "kill") {  // ---- the sound card goes and comes back
    Rig r;
    r.start(out + "/unplug");
    auto& P = r.app->frame().prefs;
    auto* A = r.app->arrangement();
    r.app->newSong("");
    check(r.loaded(), "421Thalamus plays an empty song");
    P.set("audio.output", Json("al-null-1"));
    r.run(1);
    auto& path = settingLive()["audio.path"];
    path.value(); settingLive()["audio.nowDevice"].value();
    r.run(0.5);
    const std::string way = path.value();
    check(way.find("48 kHz, 32-bit float") == 0 && way.find("shared") != std::string::npos && way.find("not converted") != std::string::npos && way.find(" ms") != std::string::npos, "Signal path: " + way);
    auto beat = [&] { return A->engine().heardBeat(0, nullptr); };
    A->play(0);
    r.run(1);
    const double t0 = r.now(), b0 = beat();
    auto late = [&] { return ((beat() - b0) * 0.5 - (r.now() - t0)) * 1000; };  // ms, at 120 bpm
    r.ask("{\"cmd\":\"null\",\"change\":\"unplug\",\"id\":1}");
    check(r.until(3, [&] { return r.named("goes on silently") != nullptr; }), "Pulled out: it says that the song goes on");
    double worst = 0;
    for (int i = 0; i < 20; ++i) { r.run(0.1); worst = std::max(worst, std::fabs(late())); }
    check(A->playing() && worst < 40, "Without the card the song keeps its time (at most " + std::to_string((int)worst) + " ms off)");
    check(r.ask("{\"cmd\":\"running\"}").find("standin")->boolean(), "the engine plays into nothing");
    settingLive()["audio.nowDevice"].value();
    r.run(0.3);
    check(path.value().find("Silent until") == 0, "Signal path: " + path.value());
    r.ask("{\"cmd\":\"null\",\"change\":\"plug\",\"id\":1}");
    check(r.until(3, [&] { const Json j = r.ask("{\"cmd\":\"running\"}"); return j.get("uid") == "al-null-1" && !j.find("standin")->boolean(); }) && A->playing(), "Back: it plays on the card again by itself");
    r.run(0.5);
    worst = 0;
    for (int i = 0; i < 10; ++i) { r.run(0.1); worst = std::max(worst, std::fabs(late())); }
    check(worst < 40, "and is where the song would be (at most " + std::to_string((int)worst) + " ms off)");
    check(r.until(2, [&] { return r.named("plays again") != nullptr; }), "it says so");
    // back, but the system holds it for a moment: neither the chosen nor the default output opens at first (Fortuan OS, 31 Dec 2026)
    r.ask("{\"cmd\":\"null\",\"change\":\"unplug\",\"id\":1}");
    r.run(0.5);
    r.ask("{\"cmd\":\"null\",\"change\":\"busy\",\"value\":4,\"id\":1}");
    r.ask("{\"cmd\":\"null\",\"change\":\"plug\",\"id\":1}");
    r.run(0.3);
    check(r.ask("{\"cmd\":\"running\"}").find("standin")->boolean() && A->playing(), "Back but held by the system: the song keeps going");
    check(r.until(5, [&] { const Json j = r.ask("{\"cmd\":\"running\"}"); return j.find("open")->boolean() && j.get("uid") == "al-null-1" && !j.find("standin")->boolean(); }) && A->playing(), "it is tried again until it opens");
    r.run(0.5);
    worst = 0;
    for (int i = 0; i < 10; ++i) { r.run(0.1); worst = std::max(worst, std::fabs(late())); }
    check(worst < 40, "and the song is in time (at most " + std::to_string((int)worst) + " ms off)");
    check(!r.named("did not open"), "no warning about it");
    // Stop and Play while it is gone
    r.ask("{\"cmd\":\"null\",\"change\":\"unplug\",\"id\":1}");
    r.run(0.5);
    A->stop();
    check(r.until(2, [&] { return !r.ask("{\"cmd\":\"status\"}").find("playing")->boolean(); }), "Stop works without a card");
    A->play(8);
    r.run(1);
    check(A->playing() && std::fabs(beat() - 10) < 0.4, "and Play too: beat " + std::to_string(beat()));
    P.set("audio.output", Json("al-null-2"));
    check(r.until(3, [&] { return r.ask("{\"cmd\":\"running\"}").get("uid") == "al-null-2"; }) && A->playing(), "Another output: the song goes on there");
    A->stop();
    r.run(0.3);
    // the other choices
    r.ask("{\"cmd\":\"null\",\"change\":\"plug\",\"id\":1}");
    r.run(0.4);
    P.set("audio.unplug", Json("ask"));
    A->play(0);
    r.run(0.4);
    r.ask("{\"cmd\":\"null\",\"change\":\"unplug\",\"id\":2}");
    check(r.until(3, [&] { return !A->playing(); }), "Stop and ask: it stops");
    // Live, on "System default": the card it leads to is pulled out. The system moves its default, the sound does not follow
    r.ask("{\"cmd\":\"null\",\"change\":\"plug\",\"id\":2}");
    r.ask("{\"cmd\":\"null\",\"change\":\"default\",\"id\":1}");
    r.run(0.4);
    P.set("audio.unplug", Json("hold"));
    P.set("audio.output", Json(""));
    auto on = [&](const char* uid) { const Json j = r.ask("{\"cmd\":\"running\"}"); return j.find("open")->boolean() && j.get("uid") == uid && !j.find("standin")->boolean(); };
    check(r.until(3, [&] { return on("al-null-1"); }), "On the system default again");
    r.app->frame().cmds.run("live.on");
    A->play(0);
    r.run(0.6);
    auto pull = [&] {
      r.ask("{\"cmd\":\"null\",\"change\":\"unplug\",\"id\":1}");
      r.run(0.2);
      r.ask("{\"cmd\":\"null\",\"change\":\"default\",\"id\":2}");
      r.run(1);
    };
    pull();
    check(r.ask("{\"cmd\":\"running\"}").find("standin")->boolean() && A->playing(), "In Live it does not move to the other output by itself: silent, and the song goes on");
    check(r.named("Live stays silent") != nullptr, "and it says so");
    r.ask("{\"cmd\":\"null\",\"change\":\"plug\",\"id\":1}");
    r.run(0.5);
    check(r.ask("{\"cmd\":\"running\"}").find("standin")->boolean(), "The card is back, the default not yet: still silent");
    r.ask("{\"cmd\":\"null\",\"change\":\"default\",\"id\":1}");
    check(r.until(3, [&] { return on("al-null-1"); }) && A->playing(), "The default leads to it again: it plays there");
    r.app->frame().cmds.run("live.on");
    r.run(0.3);
    pull();
    check(r.until(3, [&] { return on("al-null-2"); }), "Out of Live the system default is followed, as before");
    A->stop();
  }

  // ---- the power goes in the middle of a recording
  for (const bool ownFile : {true, false}) {
    const std::string dir = out + (ownFile ? "/killed-saved" : "/killed-new"), what = ownFile ? "A saved song: " : "A song that was never saved: ";
    fs::create_directories(dir);
    Other app;
#ifndef _WIN32
    app.exe = argv[0];
#endif
    int code = 0;
    bool dead = !app.start(dir, ownFile);
    for (int i = 0; i < 600 && !fs::exists(dir + "/now") && !dead; ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(100)); dead = app.ended(code); }
    check(!dead && fs::exists(dir + "/now"), what + "it records" + (dead ? " (it ended with " + std::to_string(code) + ")" : ""));
    if (dead) continue;
    app.kill();
    std::string wav;
    for (auto& e : fs::recursive_directory_iterator(dir + "/takes")) if (e.path().extension() == ".wav") wav = e.path().string();
    check(!wav.empty(), what + "its sound lies in the settings folder");
    if (wav.empty()) continue;
    {  // the last header was written up to a second ago; make it as bad as it gets
      std::fstream f(wav, std::ios::in | std::ios::out | std::ios::binary);
      const char zero[4] = {};
      f.seekp(76); f.write(zero, 4);  // the size of its sound (common/wav64.h)
    }
    {
      Rig r;
      r.start(dir, true);
      const bool asked = r.until(3, [&] { return r.named("Start normally") != nullptr; });
      check(asked, what + "it asks how to start");
      r.run(0.5);
      if (asked) r.click(r.named("Start normally"));
      check(r.loaded(), what + "the app starts again");
      if (ownFile) {
        const song::Song* s = r.app->arrangement()->song();
        if (!s || s->path != dir + "/Tour.421") r.app->frame().openProject(dir + "/Tour.421");
      }
      check(r.until(6, [&] { const song::Song* s = r.app->arrangement()->song(); return s && soundTracks(*s) == 1; }), what + "the recording is back in it");
      if (r.app->fileServices().safe.lost().size()) for (View* l : r.app->ui().layers()) { std::printf("     on the screen: %s\n", l->describe().c_str()); std::function<void(View*)> all = [&](View* v) { if (v->hidden()) return; if (!v->describe().empty()) std::printf("       %s\n", v->describe().c_str()); for (auto& k : v->children()) all(k.get()); }; all(l); }
      song::Song* s = r.app->arrangement()->song();
      double start = -1, secs = 0;
      if (s) for (auto& t : s->tracks) for (auto& c : t.clips) { start = c.start; secs = s->tempo.span(c.start, c.start + c.len); }
      check(std::fabs(start - 4) < 0.15 && secs > 3.5 && secs < 7, what + "at beat " + std::to_string(start) + ", " + std::to_string(secs) + " s long");
      check(s && std::fabs(s->bpm - 90) < 0.01, what + "at its tempo");
      check(r.named("Recording is back") != nullptr, what + "a note says so");
      check(fs::exists(wav), what + "the file stays until the song is kept");
      r.app->arrangement()->song()->save(dir + "/Kept.421", wav);
      r.run(0.3);
      bool left = false;
      for (auto& e : fs::recursive_directory_iterator(dir + "/takes")) left |= e.path().extension() == ".wav";
      check(!left, what + "then it goes");
    }
    Rig r;
    r.start(dir);
    check(r.app->fileServices().safe.lost().empty(), what + "and nothing comes back twice");
  }
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
