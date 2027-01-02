// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
#include "core/sound_page.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <initializer_list>
#include <sstream>
#include <utility>

#include "arrange/arrange.h"
#include "clips/clips.h"
#include "core/safe_text.h"
#include "frame/frame.h"
#include "frame/settings.h"
#include "json.h"
#include "song/input_peak.h"
#include "song/song.h"

namespace fn {
namespace {
std::string quoted(const std::string& s) {
  std::string o = "\"";
  for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
  return o + "\"";
}
std::string num(double v, int digits = 1) {  // 9.9, 48, 44.1
  char b[32];
  std::snprintf(b, sizeof b, "%.*f", digits, v);
  std::string s = b;
  if (s.find('.') != std::string::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
  return s == "-0" ? "0" : s;
}
// levels kept as one line for each output: the level (0..1), a space, the output's uid. -1 = none
double levelIn(const std::string& lines, const std::string& uid) {
  std::istringstream in(lines);
  for (std::string l; !uid.empty() && std::getline(in, l);) {
    const size_t sp = l.find(' ');
    if (sp != std::string::npos && l.substr(sp + 1) == uid) return std::clamp(std::atof(l.c_str()), 0.0, 1.0);
  }
  return -1;
}
std::string levelsWith(const std::string& lines, const std::string& uid, double v) {
  std::string all;
  std::istringstream in(lines);
  for (std::string l; std::getline(in, l);) {
    const size_t sp = l.find(' ');
    if (sp != std::string::npos && l.substr(sp + 1) != uid) all += l + "\n";
  }
  return v < 0 ? all : all + num(v, 4) + " " + uid + "\n";
}
const char* kAuto = "*";  // a part of the Recording setup nobody chose

bool has(const std::string& text, std::initializer_list<const char*> words) {
  std::string l;
  for (char c : text) l += (char)std::tolower((unsigned char)c);
  for (const char* w : words) if (l.find(w) != std::string::npos) return true;
  return false;
}
// the name a card has on both sides and systems: "Speakers (Zoom AMS-24)" and "Zoom AMS-24" both give "zoom ams 24"
std::string core(std::string n) {
  const size_t o = n.rfind('(');
  if (o != std::string::npos && o > 0 && n.back() == ')') n = n.substr(o + 1, n.size() - o - 2);
  std::string r;
  for (unsigned char c : n) {
    if (std::isalnum(c) || c > 127) r += (char)std::tolower(c);
    else if (!r.empty() && r.back() != ' ') r += ' ';
  }
  while (!r.empty() && r.back() == ' ') r.pop_back();
  return r;
}
bool bluetooth(const std::string& transport, const std::string& name) {
  return has(transport, {"bluetooth"}) || has(name, {"airpods", "bluetooth", "hands-free", "handsfree", "soundlink"});
}
bool isAsio(const std::string& transport) { return transport == "ASIO"; }
bool passesOn(const std::string& transport, const std::string& name) {  // a virtual device: other software in between
  if (isAsio(transport)) return passesAsioOn(name);
  return has(transport, {"virtual", "aggregate"}) || has(name, {"eqmac", "background music", "blackhole", "soundflower", "loopback", "sound link", "vb-audio", "voicemeeter", "krisp"});
}
}  // namespace

SoundPage::SoundPage(ui::ArrangeScreen& a, frame::AppFrame& f, ui::Window& w, std::function<void(bool)> openOutput)
    : fArr(a), fFrame(f), fUi(w), fOpen(std::move(openOutput)) {
  frame::settingChoices()["audio.output"] = {"|System default"};
  frame::settingChoices()["audio.input"] = {"|System default"};
  fArr.engine().inputIsNetwork = fFrame.prefs.text("audio.input") == "link";
  frame::settingChoices()["audio.outPair"] = {"0|1 + 2"};
  std::vector<std::string> prof = {"|Automatic"};
  for (auto& [id, name] : deviceProfiles()) prof.push_back(id + "|" + name);
  frame::settingChoices()["audio.profile"] = prof;
  fArr.engine().onDevice = [this](const std::string& l) { event(l); };
  fArr.engine().beforePlay = [this] { endPull(); };
  command("audio.byRank", "Connect main device by itself: on or off", "rank priority automatic switch sound card microphone", [this] {
    setByRank(!byRank());
    fUi.notify(byRank() ? "Main device connects by itself. Rank devices in Settings > Audio" : "Devices stay as chosen", 1);
  });
  frame::settingsTop()["audio/0"] = [this](ui::View* page) { addUseBox(page, *this); addDelayBox(page); addRankBox(page, *this); addAsioBox(page, *this); };
  frame::settingsTop()["audio/1"] = [this](ui::View* page) { addOwnSetups(page, *this); };
  command("audio.asio", "ASIO: driver settings, or use sound card's ASIO driver", "asio driver panel control direct latency interface windows", [this] {
    if (asio().button.empty()) fUi.notify(asio().any ? asio().text : "No ASIO driver found", 0);
    else asioGo();
  });
  command("audio.refresh", "Look for sound cards again", "device output input refresh", [this] { findDevices(true); });
  command("audio.howlguard", "Howl guard", "feedback microphone speakers", [this] {
    if (fHowlOn || fHowlStarting) stopHowl("Switched off");
    else startHowl();
  });
  command("audio.howlFreeze", "Freeze howl guard", "hold feedback notch", [this] { howlAction(fHowlFrozen ? "resume" : "freeze"); });
  command("audio.howlUndo", "Undo howl notch", "feedback cut restore", [this] { howlAction("undo"); });
  command("audio.howlLog", "Howl guard change log", "feedback frequency input time", [this] { howlLog(); });
  command("audio.howlWrong", "Last howl warning was wrong", "feedback false alarm", [this] { howlMark(false); });
  command("audio.howlMissed", "A howl was missed", "feedback miss", [this] { howlMark(true); });
  command("audio.panic", "Stop all sound", "panic hanging note silence tail", [this] { panic(); });
  command("audio.restartEngine", "Restart audio engine", "sound reset crackle", [this] { restart(); });
  command("audio.tone", "Test tone on or off", "sine noise sweep speaker check", [this] { toneOn(!fTone); });
  command("audio.measure", "Measure recording delay", "latency round trip loopback", [this] { measure(); });
  command("audio.keyDelay", "Measure key to ear", "latency real delay keyboard pad played note microphone", [this] { keyDelay(); });
  command("audio.useMeasured", "Set the recording delay to what was measured", "latency offset", [this] {
    if (!fHeard) { fUi.notify("Measure delay first", 0); return; }
    fFrame.prefs.set("audio.recOffset", frame::Json(std::round(fExtra * 10) / 10));
    fUi.notify("Recordings now land " + num(std::fabs(fExtra)) + (fExtra < 0 ? " ms later" : " ms earlier"), 1);
  });
  command("audio.testInput", "Test input", "microphone level", [this] { testInput(!fTesting); });
  command("audio.normalLevel", "Output: normal level", "safe volume quiet", [this] { normalLevel(); });
  command("audio.setupListen", "Use Listening setup", "output device", [this] { fFrame.prefs.set("audio.setup", frame::Json("listen")); });
  command("audio.setupRecord", "Use Recording setup", "input interface", [this] { fFrame.prefs.set("audio.setup", frame::Json("rec")); });
  command("audio.setupAuto", "Fill Recording setup by itself", "interface", [this] {
    store("rec", {kAuto, kAuto});
    if (fSetup == "rec") setup("rec");
    fUi.notify("Recording setup: " + nameOf(recording().in, false) + " in, " + nameOf(recording().out, true) + " out", 1);
  });
  command("audio.recommended", "Use recommended sound card settings", "dac interface buffer", [this] { recommended(); });
  command("audio.listenLevel", "Back to listening level", "volume output monitor level saved reference loudness", [this] {
    if (listenLevel() >= 0) { toListenLevel(); return; }
    keepListenLevel(true);
    if (listenLevel() >= 0) fUi.notify("Listening level saved: " + num(std::round(listenLevel() * 100)) + " %. This brings you back to it", 1);
  });
  command("audio.volumeFull", "Sound card's own volume at 100 %", "dac loud", [this] { setDeviceVolume(100); });
  fSetup = fFrame.prefs.text("audio.setup");
  fUsed = fFrame.prefs.text("audio.use");
  setLive();
  findDevices(false, [this] {  // the output the app starts with is no news: it plays at its normal level
    fOn = outputNow();
    if (fFrame.prefs.text("state.audio.known").empty()) for (auto& d : fDevices) if (d.outs > 0) heardBefore(d.uid);
    heardBefore(fOn);
    applyRanks(false, false);
    if (const double v = keptLevel(fOn); v < 0.995) ownLevel(v, 0.05);  // as loud as it was left
    // the Recording setup an armed track chose last time, with nothing armed now
    if (!fArmed && fSetup == "rec" && fFrame.prefs.flag("state.audio.byArming")) setup(fFrame.prefs.text("state.audio.back").empty() ? std::string("listen") : fFrame.prefs.text("state.audio.back"), true, false);
    checkOutput();
  });
  changed("audio.outPair");
  changed("audio.recOffset");
  if (!f.prefs.isDefault("audio.threads")) changed("audio.threads");
}

SoundPage::~SoundPage() {
  for (auto& id : fLive) frame::settingLive()[id] = {};
  frame::settingsClosed() = nullptr;
  frame::settingsTop().erase("audio/0");
  frame::settingsTop().erase("audio/1");
}

std::string SoundPage::howlState() const {
  if (fHowlStarting) return "Checking speaker output";
  if (!fHowlOn) return "Off. Enable for a speaker output";
  const std::string status = fHowlRecording ? "Paused during recording" : fHowlFrozen ? "Frozen" :
                             fFrame.prefs.flag("audio.howlCut") ? "Watching live inputs, may cut" : "Only watching, cuts nothing";
  return status + " at " + fHowlPlace + (fHowlLast.empty() ? "" : ". " + fHowlLast);
}

double SoundPage::howlCount(const char* what) const { return fFrame.prefs.number("state.howl." + std::string(what)); }

void SoundPage::howlAdd(const char* what, double by) {
  fFrame.prefs.set("state.howl." + std::string(what), frame::Json(howlCount(what) + by));
}

std::string SoundPage::howlCounts() const {
  const double hours = howlCount("seconds") / 3600, wrong = howlCount("wrong"), missed = howlCount("missed");
  std::string text = num(howlCount("warned"), 0) + " warnings, " + num(wrong, 0) + " false, " + num(missed, 0) +
                     " missed, " + num(hours, 1) + " hours watched";
  if (hours >= 0.1) text += ". Per hour: " + num(wrong / hours, 1) + " false, " + num(missed / hours, 1) + " missed";
  return text;
}

void SoundPage::howlMark(bool missed) {
  if (!missed && !fHowlUnmarked) { fUi.notify("No unmarked howl warning", 0); return; }
  howlAdd(missed ? "missed" : "wrong", 1);
  if (!missed) fHowlUnmarked = false;
  const std::string line = missed ? "Marked: howl was missed" : "Marked: warning was wrong";
  logHowl(line);
  fUi.notify(line, 0);
}

void SoundPage::logHowl(const std::string& line) {
  const std::time_t now = std::time(nullptr);
  std::tm when{};
#ifdef _WIN32
  localtime_s(&when, &now);
#else
  localtime_r(&now, &when);
#endif
  char time[32];
  std::strftime(time, sizeof time, "%d %b %H:%M:%S", &when);
  fHowlLog.push_back(std::string(time) + "  " + fHowlPlace + "  " + line);
}

void SoundPage::howlLog(size_t offset) {
  std::string body;
  constexpr size_t page = 5;
  for (size_t i = offset; i < std::min(fHowlLog.size(), offset + page); ++i) {
    if (!body.empty()) body += "\n\n";
    body += fHowlLog[fHowlLog.size() - i - 1];
  }
  // a button only where it leads somewhere: an empty or one-page log has Close alone (docs/design/clear-controls.md)
  const bool newer = offset > 0, older = offset + page < fHowlLog.size();
  std::vector<std::string> buttons;
  if (newer) buttons.push_back("Newer");
  if (older) buttons.push_back("Older");
  buttons.push_back("Close");
  ui::openDialog(fUi, "Howl Guard Change Log", body.empty() ? "No changes yet" : body,
                 std::move(buttons), [this, offset, newer, older](int button) {
    if (newer && button == 0) howlLog(offset >= page ? offset - page : 0);
    if (older && button == (newer ? 1 : 0)) howlLog(offset + page);
  });
}

void SoundPage::stopHowl(const std::string& reason) {
  if (!fHowlOn && !fHowlStarting) return;
  if (fHowlOn) logHowl("Off. " + reason + ". Any notch removed");
  fHowlOn = fHowlFrozen = fHowlStarting = false;
  fHowlLast.clear();
  fUi.dropNote("howl");
  ++fHowlSession;
  fArr.engine().send("{\"cmd\":\"howlguard\",\"action\":\"stop\"}", nullptr);
}

void SoundPage::howlRecording(bool recording) {
  if (fHowlRecording == recording) return;
  fHowlRecording = recording;
  if (fHowlOn) logHowl(recording ? "Paused for recording" : "Recording ended");
  fArr.engine().send(std::string("{\"cmd\":\"howlguard\",\"action\":\"recording\",\"on\":") +
                     (recording ? "true}" : "false}"), nullptr);
}

void SoundPage::startHowl() {
  const std::string output = outputNow();
  const std::string pair = fFrame.prefs.text("audio.outPair");
  auto* song = fArr.song();
  if (output.empty() || !song) { fUi.notify("Open a song and choose a speaker output", 1); return; }
  ui::askText(fUi, "Name this place for howl guard", fHowlPlace, [this, song, output, pair](const std::string& name) {
    if (name.empty() || song != fArr.song()) return;
    ui::openDialog(fUi, "Use Howl Guard?", "Confirm speakers on " + nameOf(output, true) +
                   ". Use a live mic monitored through Fortuan. Howl detection starts at 120 Hz.",
                   {"Cancel", "Enable for speakers"},
                   [this, song, output, pair, name](int button) {
      if (button != 1 || fHowlOn || fHowlStarting || song != fArr.song() ||
          output != outputNow() || pair != fFrame.prefs.text("audio.outPair")) return;
      using frame::Json;
      const std::string place = utf8::cut(name, 120);
      Json placeKey = Json::array();
      placeKey.push(place); placeKey.push(output); placeKey.push(pair);
      const std::string key = placeKey.dump();
      const fm::Value known = song->viewValue("howlFrequencies").get(key);
      Json hz = Json::array();
      for (size_t i = 0; i < std::min<size_t>(16, known.size()); ++i) hz.push(known.at(i).num());
      Json cmd = Json::object();
      const unsigned session = ++fHowlSession;
      cmd.set("cmd", "howlguard").set("action", "start").set("session", double(session))
          .set("cut", fFrame.prefs.flag("audio.howlCut"))
          .set("output", output).set("pair", std::atoi(pair.c_str())).set("frequencies", hz.dump());
      fHowlStarting = true;
      fArr.engine().send(cmd.dump(), [this, session, place, key](const std::string& answer) {
        if (session != fHowlSession) return;
        fHowlStarting = false;
        const frame::Json result = frame::Json::parse(answer);
        if (!result.find("ok") || !result.find("ok")->boolean()) {
          fUi.notify(result.get("error", "Could not start howl guard"), 1);
          return;
        }
        fHowlOn = true;
        fHowlFrozen = false;
        fHowlLast.clear();
        fHowlPlace = place;
        fHowlKey = key;
        logHowl("On. Speaker output confirmed");
        fUi.notify("Howl guard on at " + place, 0);
      });
    });
  });
}

void SoundPage::howlAction(const std::string& action) {
  if (!fHowlOn) { fUi.notify("Howl guard is off", 0); return; }
  const unsigned session = fHowlSession;
  fArr.engine().send("{\"cmd\":\"howlguard\",\"action\":" + quoted(action) + "}", [this, action, session](const std::string& answer) {
    if (session != fHowlSession) return;
    const frame::Json result = frame::Json::parse(answer);
    if (!result.find("ok") || !result.find("ok")->boolean()) return;
    fHowlFrozen = action != "resume";
    if (action == "undo") fHowlLast = "Notch undone";
    const std::string line = action == "undo" ? "Undo requested. Guard frozen" :
                             fHowlFrozen ? "Frozen. Current notch held" : "Resumed. Watching live inputs";
    logHowl(line);
    fUi.notify(line, 0);
  });
}

void SoundPage::howlEvent(const frame::Json& event) {
  if ((!fHowlOn && !fHowlStarting) || event.getNum("session") != fHowlSession) return;
  const std::string action = event.get("action"), reason = event.get("reason");
  if (action == "off") { stopHowl(reason); return; }
  if (action == "time") { howlAdd("seconds", event.getNum("seconds")); return; }
  const double hz = event.getNum("hz");
  const int input = int(event.getNum("input")), db = int(event.getNum("db"));
  const std::string where = num(hz, 0) + " Hz, input " + std::to_string(input);
  const std::string change = action == "cut" ? "Notch " + std::to_string(db) + " dB" :
                             action == "warn" ? "Ringing detected" :
                             action == "would" ? "Would have cut" :
                             action == "release" ? "Notch releasing" : "Notch removed";
  fHowlLast = change + " at " + where;
  logHowl(fHowlLast + ". " + reason);
  if (action == "warn") { howlAdd("warned", 1); fHowlUnmarked = true; }
  if (action == "warn" || action == "cut" || action == "would") {
    const std::string text = fHowlLast + ". Turn mic away, move monitor or lower gain";
    if (fFrame.prefs.flag("audio.howlCut"))
      fUi.notify("howl", text, 2, {{"Freeze", [this] { howlAction("freeze"); }}, {"Undo", [this] { howlAction("undo"); }}}, 8);
    else
      fUi.notify("howl", text, 2, {{"Wrong warning", [this] { howlMark(false); }}}, 8);
  }
  if (action == "cut" && fArr.song() && hz >= 120 && hz <= 9000) {
    auto* song = fArr.song();
    const fm::Value all = song->viewValue("howlFrequencies");
    const fm::Value list = all.get(fHowlKey);
    std::vector<fm::Value> remembered;
    for (size_t i = 0; i < std::min<size_t>(16, list.size()); ++i) {
      const auto frequency = list.at(i);
      if (std::abs(frequency.num() - hz) < 6) return;
      remembered.push_back(frequency);
    }
    if (remembered.size() == 16) remembered.erase(remembered.begin());
    remembered.push_back(fm::Value::num(hz));
    song->setViewValue("howlFrequencies", fm::objWith(all.isObj() ? all : fm::emptyObj(),
                       fm::key(fHowlKey), fm::makeArr(std::move(remembered))));
  }
}

void SoundPage::command(const char* id, const char* title, const char* keywords, std::function<void()> run) {
  frame::CommandDef d;
  d.id = id; d.title = title; d.group = "Sound"; d.keywords = keywords; d.run = std::move(run);
  fFrame.cmds.add(std::move(d));
}

void SoundPage::setLive() {
  auto live = [this](const char* id) -> frame::SettingLive& { fLive.push_back(id); return frame::settingLive()[id] = {}; };
  frame::SettingLive& di = live("audio.directIs");
  di.value = [this] { askNow(); return directLine(); };
  di.hint = [this] { return direct().why; };
  live("audio.nowDevice").value = [this] {
    askNow();  // the page is open: new numbers for the next look
    if (!fNow.known) return std::string("–");
    if (!fNow.open) return std::string("Nothing: no output is open");
    return fNow.device + (fNow.outs > 2 ? ", outputs " + std::to_string(fNow.first) + " + " + std::to_string(fNow.first + 1) : "");
  };
  live("audio.path").value = [this] { return pathText(); };
  live("audio.nowRate").value = [this] {
    if (!fNow.open || fNow.rate <= 0) return std::string("–");
    return num(fNow.rate / 1000) + " kHz, " + std::to_string(fNow.buffer) + " samples (" + num(fNow.buffer / fNow.rate * 1000) + " ms)" + (fNow.low ? ", small while you play or record" : "") +
           (fNow.ups > 1 ? ". The sound card runs at " + num(fNow.cardRate / 1000) + " kHz" : "");
  };
  live("audio.nowDelay").value = [this] {
    return fNow.open && fNow.rate > 0 ? num(fNow.latency / fNow.rate * 1000) + " ms" : std::string("–");
  };
  live("audio.nowDrops").value = [this] {
    // the sound was ready, but the device left time out (a late block of Fortuan's own makes it do so too: those are the drops)
    const long long skips = fNow.skips - fNow.drops;
    const std::string own = skips > 0 ? ". The sound device itself skipped " + std::to_string(skips) + (skips == 1 ? " time" : " times") : "";
    return !fNow.open ? std::string("–") : (fNow.drops == 0 ? std::string("None since output opened") : std::to_string(fNow.drops) + " since the output opened" + (fDropWho.empty() ? "" : ", the last one with " + fDropWho)) + own;
  };
  live("audio.restartEngine").button = [] { return std::string("Restart"); };
  frame::SettingLive& howl = live("audio.howlguard");
  howl.button = [this] { return std::string(fHowlOn || fHowlStarting ? "Turn off" : "Set up"); };
  howl.hint = [this] { return howlState(); };
  frame::SettingLive& freeze = live("audio.howlFreeze");
  freeze.button = [this] { return std::string(fHowlFrozen ? "Resume" : "Freeze"); };
  freeze.hint = [this] { return std::string(fHowlFrozen ? "Watch live inputs again" : "Hold current notch and pause changes"); };
  live("audio.howlCounts").value = [this] { return howlCounts(); };
  live("audio.howlWrong").button = [] { return std::string("Mark"); };
  live("audio.howlMissed").button = [] { return std::string("Mark"); };
  live("audio.howlUndo").button = [] { return std::string("Undo"); };
  live("audio.howlLog").button = [] { return std::string("Open"); };
  live("audio.panic").button = [] { return std::string("Stop"); };
  live("audio.refresh").button = [] { return std::string("Look"); };
  frame::SettingLive& in = live("audio.testInput");
  in.button = [this] { return std::string(fTesting ? "Stop" : "Test"); };
  in.hint = [this] { return inputHint(); };
  live("audio.tone").button = [this] { return std::string(fTone ? "Stop" : "Play"); };
  frame::SettingLive& m = live("audio.measure");
  m.button = [this] { return std::string(fMeasuring ? "Listening…" : fHeard ? "Again" : "Measure"); };
  m.hint = [this] { return measureHint(); };
  frame::SettingLive& kd = live("audio.keyDelay");
  kd.button = [this] { return std::string(fKeying ? "Stop" : fKeySaid.empty() ? "Measure" : "Again"); };
  kd.hint = [this] {
    if (fKeying) return fKeys ? "Heard " + std::to_string(fKeys) + " of 6. Keep going" : std::string("Hit one key of your MIDI keyboard or pad 6 times, about one a second");
    return !fKeySaid.empty() ? fKeySaid : std::string("Real delay, keyboard and speaker included. Select an instrument track, put a microphone near both");
  };
  live("audio.normalLevel").button = [this] { return std::string(fLow ? "Normal level" : "It is normal"); };
  live("audio.setupAuto").button = [] { return std::string("Fill"); };
  live("audio.setupUses").value = [this] {
    const bool rec = fSetup == "rec";
    const Pair o = rec ? stored("listen") : recording();
    return std::string(rec ? "Listening: " : "Recording: ") + nameOf(o.out, true) + " out, " + nameOf(o.in, false) + " in";
  };
  live("audio.useMeasured").button = [this] { return fHeard ? "Use " + num(fExtra) + " ms" : std::string("Not measured"); };
  live("audio.deviceIs").value = [this] {
    if (fUi.now() - fLookT > 5) { fLookT = fUi.now(); findDevices(false); }  // the page is open: its rate, volume and owner as they are now
    return whatItIs();
  };
  live("audio.profile").hint = [this] { return tipsText(); };
  live("audio.deviceMode").hint = [this] { return modeText(); };
  frame::SettingLive& rec = live("audio.recommended");
  rec.button = [] { return std::string("Apply"); };
  rec.hint = [this] { return recommendedText(); };
  live("audio.checkDevice").hint = [this] {
    const Device* d = device(outputNow(), true);
    const std::string w = d ? trouble(*d, false) : "";
    return w.empty() ? std::string("Tells you once when sound goes through Bluetooth, a program like eqMac or BlackHole, or a headset in call mode, and offers a better output") : d->name + " " + w;
  };
  live("audio.buffer").hint = [this] { return bufferText(); };
  live("audio.upsample").hint = [this] { askNow(); return upsampleText(); };
  live("audio.direct").works = [this] { return direct().state == 3; };
  live("audio.keepRate").hint = [this] { return rateText(); };
  live("audio.deviceVolume").hint = [this] { return volumeText(); };
  live("audio.volumeFull").button = [this] {
    const Device* d = device(outputNow(), true);
    return std::string(!d || !d->volumeSettable ? "Fixed" : d->volume >= 0.995 ? "It is at 100 %" : "Set 100 %");
  };
  frame::SettingLive& bp = live("audio.bitCheck");
  bp.value = [this] { return bitCheck(nullptr); };
  bp.hint = [this] { std::string w; bitCheck(&w); return w; };
  frame::settingsClosed() = [this] { if (fTone) toneOn(false); if (fTesting) testInput(false); };
}

std::string SoundPage::measureHint() const {
  if (fMeasuring) return "Six short clicks play now…";
  if (!fTrouble.empty()) return fTrouble;
  if (!fMeasured.empty()) return fMeasured;
  return "Plays six short clicks and listens. Exact with a cable from output to input; a microphone near the speaker works too";
}

void SoundPage::changed(const std::string& id) {
  auto& p = fFrame.prefs;
  song::Engine& e = fArr.engine();
  if (id == "audio.output" || id == "audio.sampleRate" || id == "audio.keepRate" || id == "audio.upsample") fLoose = false;
  if (fRecord > 0 && (id == "audio.output" || id == "audio.sampleRate" || id == "audio.direct" || id == "audio.directHow" || id == "audio.use" || id == "audio.upsample")) recordOver();
  if (id == "audio.direct") movedDirect();
  useChanged(id);
  if (id == "audio.output" || id == "audio.outPair" || id == "audio.input") stopHowl("Audio route changed");
  if (id == "audio.howlCut" && (fHowlOn || fHowlStarting)) {
    const bool cut = fFrame.prefs.flag(id);
    fArr.engine().send(std::string("{\"cmd\":\"howlguard\",\"action\":\"mode\",\"cut\":") + (cut ? "true}" : "false}"), nullptr);
    logHowl(cut ? "May cut now" : "Only watching now");
  }
  const bool paused = fUpPaused;
  if (id == "audio.output" || id == "audio.sampleRate" || id == "audio.keepRate" || id == "audio.upsample") fUpPaused = false;
  if (id == "audio.upsample") fKeepT = -100;  // chosen anew: another program's change is set back once more
  if (id == "audio.volumeKeys") {
    if (onKeys) onKeys();
    if (p.flag(id) && keysWanted() && askKeys && keysAllowed && !keysAllowed()) askKeys();
  }
  else if (id == "audio.deviceVolume") { if (!fShowing) setDeviceVolume(p.isDefault(id) ? -1 : p.number(id)); }  // a reset: what the device has
  else if (id == "audio.keepRate") {  // on again after another program moved it
    const Device* d = device(outputNow(), true);
    if (p.flag(id) && wantedRate() > 0 && d && d->rate > 0 && (paused || std::fabs(d->rate - wantedRate() * std::max(1, fNow.ups)) > 0.5)) fOpen(false);
  }
  else if (id == "audio.deviceMode" || id == "audio.profile") checkDirect();
  else if (id == "audio.setup") { if (!fBusy && p.text(id) != fSetup) setup(p.text(id)); }
  else if (id == "audio.outPair") e.send("{\"cmd\":\"outpair\",\"pair\":" + std::to_string(std::atoi(p.text(id).c_str())) + "}", nullptr);
  else if (id == "audio.threads") e.send("{\"cmd\":\"twobuf\",\"threads\":" + std::to_string(std::atoi(p.text(id).c_str())) + "}", nullptr);
  else if (id == "link.on" || id == "link.audio") findDevices(false);
  else if (id == "audio.recOffset") e.send("{\"cmd\":\"recoffset\",\"ms\":" + num(p.number(id), 2) + "}", nullptr);
  else if (id == "audio.toneKind" || id == "audio.toneHz" || id == "audio.toneDb") { if (fTone) sendTone(); }
  else if (id == "audio.output" || id == "audio.input") {  // another card: its own pairs, its own delay
    fHeard = false;
    fMeasured.clear(); fKeySaid.clear();
    if (id == "audio.output") { fStaged.clear(); fGone.clear(); fUi.dropNote("unplug"); }
    if (id == "audio.input") { fArr.engine().inputIsNetwork = p.text(id) == "link"; fTested.clear(); if (fTesting) testInput(false); }
    oneAsio(id == "audio.output");
    if (!fBusy) { keepChoice(); if (byRank()) learnPick(id == "audio.output"); }
    findDevices(false, [this] { checkOutput(); });
  }
  else if (id == "audio.buffer" || id == "audio.sampleRate") { fHeard = false; fMeasured.clear(); fKeySaid.clear(); }
}

frame::Prefs& SoundPage::prefs() const { return fFrame.prefs; }

void SoundPage::findDevices(bool say, std::function<void()> then) {
  fArr.engine().send("{\"cmd\":\"devices\"}", [this, say, then = std::move(then)](const std::string& a) {
    bool ok = false;
    frame::Json j = frame::Json::parse(a, &ok);
    const frame::Json* d = ok ? j.find("devices") : nullptr;
    if (!d) return;
    std::vector<std::string> out = {"|System default"}, in = out, pairs;
    auto lists = [] {  // what an open list shows
      auto& c = frame::settingChoices();
      return std::vector<std::vector<std::string>>{c["audio.output"], c["audio.input"], c["audio.outPair"], c["audio.inputChannels"], c["audio.sampleRate"]};
    };
    const auto was = lists();
    const std::string chosen = fFrame.prefs.text("audio.output");
    int chans = 2;
    // the card the sound is on: the chosen one, or what "System sound" leads to
    const Device* at = fOn.empty() ? nullptr : device(fOn, true);
    const std::string used = !at ? std::string() : at->playsOn.empty() ? at->uid : at->playsOn;
    fDevices.clear();
    for (auto& x : d->a) {
      const std::string uid = x.get("uid"), name = x.get("name", uid);
      const int n = (int)x.getNum("outChannels");
      const frame::Json* def = x.find("defaultOutput");
      const frame::Json* defIn = x.find("defaultInput");
      if (x.getNum("inChannels") > 0) {
        frame::inputChannels()[uid] = (int)x.getNum("inChannels");
        if (defIn && defIn->boolean()) frame::inputChannels()[""] = (int)x.getNum("inChannels");
      }
      Device v;
      v.uid = uid; v.name = name; v.transport = x.get("transport");
      v.outs = n; v.ins = (int)x.getNum("inChannels");
      v.defOut = def && def->boolean(); v.defIn = defIn && defIn->boolean();
      v.pretend = x.find("null") != nullptr;
      v.rate = x.getNum("rate");
      if (v.rate > 0) v.delayMs = (x.getNum("latencyFrames") + x.getNum("safetyOffsetFrames") + x.getNum("streamLatencyFrames") + x.getNum("buffer")) / v.rate * 1000;
      if (const frame::Json* r = x.find("rates")) for (auto& k : r->a) if (k.num() > 0) v.rates.push_back(k.num());
      v.bufMin = (int)x.getNum("bufferMin"); v.bufMax = (int)x.getNum("bufferMax");
      auto yes = [&x](const char* k) { const frame::Json* b = x.find(k); return b && b->boolean(); };
      v.rateSettable = yes("rateSettable");
      v.volumeSettable = yes("volumeSettable");
      v.volume = yes("hasVolume") ? x.getNum("volume", -1) : -1;
      v.owner = (int)x.getNum("hogPid", -1);
      v.wire = x.get("physicalFormat");
      v.playsOn = x.get("playsOn");
      if (uid.empty() || uid.find('|') != std::string::npos) continue;
      fDevices.push_back(v);
      if (n > 0) out.push_back(uid + "|" + name);
      if (x.getNum("inChannels") > 0) in.push_back(uid + "|" + name);
      if (n > 2 && (chosen.empty() ? def && def->boolean() : uid == chosen)) chans = n;
    }
    if (!used.empty() && std::none_of(fDevices.begin(), fDevices.end(), [&](const Device& k) { return k.uid == used; })) fVanished = used;
    for (int k = 0; k < std::min(32, chans / 2); ++k) pairs.push_back(std::to_string(k) + "|" + std::to_string(2 * k + 1) + " + " + std::to_string(2 * k + 2));
    if (fFrame.prefs.text("link.on") == "on" && fFrame.prefs.text("link.audio") == "on") {  // others on the network (rest/link_sync.cpp)
      in.push_back("link|Ableton Link Audio");
      frame::inputChannels()["link"] = 8;
    }
    if (say) fUi.notify(std::to_string(out.size() - 1) + (out.size() == 2 ? " output and " : " outputs and ") + std::to_string(in.size() - 1) + (in.size() == 2 ? " input found" : " inputs found"), 1);
    // a chosen card that is not connected stays in its list by name, so the choice is not lost
    auto keep = [](const std::string& id, std::vector<std::string>& now, const std::string& uid) {
      for (auto& o : now) if (o.substr(0, o.find('|')) == uid) return;
      for (auto& o : frame::settingChoices()[id]) if (o.substr(0, o.find('|')) == uid) {
        static const std::string gone = " (not connected)";
        now.push_back(o.size() > gone.size() && o.compare(o.size() - gone.size(), gone.size(), gone) == 0 ? o : o + gone);
        return;
      }
      now.push_back(uid + "|Not connected");
    };
    keep("audio.output", out, chosen);
    keep("audio.input", in, fFrame.prefs.text("audio.input"));
    keep("audio.outPair", pairs, fFrame.prefs.text("audio.outPair"));
    frame::settingChoices()["audio.output"] = out;
    frame::settingChoices()["audio.input"] = in;
    frame::settingChoices()["audio.outPair"] = pairs;
    {  // the input channels: pairs, then single ones
      auto& n = frame::inputChannels();
      auto it = n.find(fFrame.prefs.text("audio.input"));
      const int c = std::clamp(it == n.end() ? 2 : it->second, 1, 32);
      std::vector<std::string> ch;
      if (c == 1) ch = {"1+2|Input 1"};  // a one-channel microphone: both sides get it
      for (int i = 1; c > 1 && i + 1 <= c; i += 2) ch.push_back(std::to_string(i) + "+" + std::to_string(i + 1) + "|Stereo: inputs " + std::to_string(i) + " + " + std::to_string(i + 1));
      for (int i = 1; c > 1 && i <= c; ++i) ch.push_back(std::to_string(i) + "|Input " + std::to_string(i) + " only");
      keep("audio.inputChannels", ch, fFrame.prefs.text("audio.inputChannels"));
      frame::settingChoices()["audio.inputChannels"] = ch;
    }
    {  // the sample rates: the usual ones, and what the card offers beyond them
      std::vector<double> r = {44100, 48000, 96000};
      const Device* o = device(outputNow(), true);
      if (o) for (double x : o->rates) if (x >= 44100 && x <= 192000) r.push_back(x);
      const double w = std::atof(fFrame.prefs.text("audio.sampleRate").c_str());
      if (w > 0) r.push_back(w);
      std::sort(r.begin(), r.end());
      r.erase(std::unique(r.begin(), r.end()), r.end());
      std::vector<std::string> c = {"auto|Follow device"};
      for (double x : r) {
        const bool can = !o || o->rates.empty() || std::find(o->rates.begin(), o->rates.end(), x) != o->rates.end();
        c.push_back(num(x, 0) + "|" + num(x / 1000) + " kHz" + (can ? "" : " (not offered by this sound card)"));
      }
      frame::settingChoices()["audio.sampleRate"] = c;
      showVolume(o ? o->volume : -1);
    }
    if (byRank()) mergeLists();
    checkDirect();
    if (then) then();
    if (lists() != was) ui::refreshLiveMenus();  // a list that is open shows the card that came or went at once
    ranksChanged();
    if (onVolume) onVolume();
    if (onKeys) onKeys();
  });
}

// ---- the devices by name, and the two setups

const SoundPage::Device* SoundPage::device(const std::string& uid, bool out) const {
  for (auto& d : fDevices) if ((out ? d.outs : d.ins) > 0 && (uid.empty() ? (out ? d.defOut : d.defIn) : d.uid == uid)) return &d;
  return nullptr;
}

std::string SoundPage::nameOf(const std::string& uid, bool out) const {
  const Device* d = device(uid, out);
  if (uid.empty()) return d ? "the system default (" + d->name + ")" : "the system default";
  return d ? d->name : std::string(out ? "an output" : "an input") + " that is not connected";
}

bool SoundPage::outputHere() const {
  const std::string u = fFrame.prefs.text("audio.output");
  return u.empty() || device(u, true);
}

std::string SoundPage::outputNow() const {
  const std::string want = fFrame.prefs.text("audio.output");
  const Device* d = device(want, true);
  if (!d) d = device("", true);  // the engine falls back to the default
  return d ? d->uid : want;
}

SoundPage::Pair SoundPage::stored(const char* which) const {
  const std::string t = fFrame.prefs.text(std::string("state.audio.") + which);
  const size_t bar = t.find('|');
  if (bar == std::string::npos) return std::string(which) == "rec" ? Pair{kAuto, kAuto} : Pair{};
  return {t.substr(0, bar), t.substr(bar + 1)};
}
void SoundPage::store(const char* which, const Pair& p) { fFrame.prefs.set(std::string("state.audio.") + which, frame::Json(p.out + "|" + p.in)); }

std::string SoundPage::sameCard(const std::string& input) const {
  const Device* i = device(input, false);
  if (!i || input.empty()) return "";
  if (i->outs > 0) return i->uid;  // the Mac: one device for both sides
  for (auto& d : fDevices) if (d.outs > 0 && core(d.name) == core(i->name)) return d.uid;
  return "";
}

SoundPage::Pair SoundPage::recording() const {
  Pair p = stored("rec"), l = fSetup == "rec" ? stored("listen") : Pair{fFrame.prefs.text("audio.output"), fFrame.prefs.text("audio.input")};
  if (p.in == kAuto) {  // an audio interface before anything built in, never Bluetooth or a virtual device
    p.in = l.in;
    int best = 0;
    for (auto& d : fDevices) {
      if (d.ins <= 0 || isAsio(d.transport)) continue;  // an ASIO driver is only loaded when it was chosen
      int s = (has(d.transport, {"usb", "thunderbolt", "firewire", "pci"}) ? 4 : 0) + (sameCard(d.uid).empty() ? 0 : 2);
      if (has(d.name, {"built-in", "macbook", "imac", "internal", "realtek", "webcam", "camera", "facetime", "array", "headset"}) || has(d.transport, {"built-in"})) s -= 5;
      if (bluetooth(d.transport, d.name) || passesOn(d.transport, d.name)) s -= 8;
      if (s > best) { best = s; p.in = d.uid; }
    }
  }
  if (p.out == kAuto) { p.out = sameCard(p.in); if (p.out.empty()) p.out = l.out; }
  return p;
}

void SoundPage::keepChoice() {
  auto& p = fFrame.prefs;
  const Pair now{p.text("audio.output"), p.text("audio.input")};
  if (fSetup != "rec") { store(fSetup.c_str(), now); if (fSetup != "listen") keepFormat(fSetup); return; }
  Pair r = stored("rec"), was = recording();  // only the part that was changed by hand is a choice
  if (now.out != was.out) r.out = now.out;
  if (now.in != was.in) r.in = now.in;
  store("rec", r);
}

void SoundPage::setup(const std::string& mode, bool byArming, bool say) {
  auto& p = fFrame.prefs;
  const Pair now{p.text("audio.output"), p.text("audio.input")};
  // a setup of your own also carries the sample rate and the buffer; Listening keeps its own while one of yours is on
  const std::string was = fSetup;
  const bool formats = was.rfind("own:", 0) == 0 || mode.rfind("own:", 0) == 0;
  if (mode != was && was != "rec") { store(was.c_str(), now); if (formats) keepFormat(was); }
  if (mode == "rec" && was != "rec") p.set("state.audio.back", frame::Json(was));
  const Pair to = mode == "rec" ? recording() : stored(mode.c_str());
  fSetup = mode;
  Pair use = to;  // a setup whose device is not here takes the best ranked one instead
  if (byRank()) {
    if (!use.out.empty() && !device(use.out, true)) if (const std::string b = bestRank(parseRanks(p.text("state.audio.rankOut")), present(true)); !b.empty()) use.out = b;
    if (!use.in.empty() && use.in != "link" && !device(use.in, false)) if (const std::string b = bestRank(parseRanks(p.text("state.audio.rankIn")), present(false)); !b.empty()) use.in = b;
  }
  fBusy = true;
  p.set("audio.setup", frame::Json(mode));
  p.set("state.audio.byArming", frame::Json(byArming && mode == "rec"));
  if (use.in != now.in) p.set("audio.input", frame::Json(use.in));
  if (use.out != now.out) p.set("audio.output", frame::Json(use.out));
  if (mode != "rec" && formats) useFormat(mode);
  fBusy = false;
  if (mode != "rec") fUi.dropNote("setup");
  if (!say || (byArming && to.in == now.in && to.out == now.out)) return;
  if (mode != "rec") { fUi.notify((mode == "listen" ? std::string("Listening") : mode.substr(4)) + " setup: " + nameOf(to.out, true), 1); return; }
  const std::string t = "Recording setup: from " + nameOf(to.in, false) + ", listening through " + nameOf(to.out, true);
  if (byArming) fUi.notify("setup", t, 1, {{"Back to Listening", [this] { fFrame.prefs.set("audio.setup", frame::Json("listen")); }}}, 7);
  else fUi.notify(t, 1);
}

void SoundPage::armed(bool any) {
  const bool was = fArmed;
  fArmed = any;
  if (any && !was && fSetup != "rec") setup("rec", true);
  else if (!any && fSetup == "rec" && fFrame.prefs.flag("state.audio.byArming")) {
    const std::string back = fFrame.prefs.text("state.audio.back");  // to the setup it came from
    setup(back.empty() ? "listen" : back, true);
  }
}

// ---- the main device by rank

bool SoundPage::byRank() const { return fFrame.prefs.flag("state.audio.byRank"); }

void SoundPage::setByRank(bool on) {
  fFrame.prefs.set("state.audio.byRank", frame::Json(on));
  fBestOut.clear();
  fBestIn.clear();
  if (on) findDevices(false, [this] { applyRanks(true, true); });
  ranksChanged();
}

std::vector<PresentDevice> SoundPage::present(bool out) const {
  std::vector<PresentDevice> here;
  for (auto& d : fDevices)  // Bluetooth, programs in between and an ASIO driver that nobody chose yet start unticked
    if ((out ? d.outs : d.ins) > 0) here.push_back({d.uid, d.name, !isAsio(d.transport) && (d.pretend || !(bluetooth(d.transport, d.name) || passesOn(d.transport, d.name))),
                                                   isAsio(d.transport) ? 0 : deviceScore(d.name, d.transport, d.ins, d.outs, out, out ? d.defOut : d.defIn)});
  if (std::none_of(here.begin(), here.end(), [](const PresentDevice& p) { return p.on; }))  // only Bluetooth here: it is what there is
    for (auto& p : here) p.on = p.score >= 10;
  return here;
}

void SoundPage::mergeLists() {
  auto& p = fFrame.prefs;
  for (const bool out : {true, false}) {
    const std::string key = out ? "state.audio.rankOut" : "state.audio.rankIn", was = p.text(key);
    std::vector<PresentDevice> here = present(out);
    std::vector<RankedDevice> list = parseRanks(was);
    if (list.empty()) {  // a new list starts with what is in use now, so ticking the box changes nothing
      const std::string cur = p.text(out ? "audio.output" : "audio.input");
      const Device* d = device(cur, out);
      if (d) for (size_t i = 0; i < here.size(); ++i) if (here[i].uid == d->uid) {
        here[i].on = true;
        std::rotate(here.begin(), here.begin() + (long)i, here.begin() + (long)i + 1);
        break;
      }
    }
    mergeRanks(list, here);
    if (const std::string now = ranksText(list); now != was) p.set(key, frame::Json(now));
  }
}

void SoundPage::applyRanks(bool forceOut, bool forceIn) {
  if (!byRank()) return;
  auto& p = fFrame.prefs;
  for (const bool out : {true, false}) {
    const std::string id = out ? "audio.output" : "audio.input", cur = p.text(id);
    if (!out && cur == "link") continue;  // others on the network: chosen on purpose
    std::string& best = out ? fBestOut : fBestIn;
    std::string b = bestRank(parseRanks(p.text(out ? "state.audio.rankOut" : "state.audio.rankIn")), present(out));
    if (!out) if (const Device *i = device(b, false), *o = device(p.text("audio.output"), true); i && o && isAsio(i->transport) && isAsio(o->transport) && o->ins > 0) b = o->uid;  // one ASIO card at a time
    const bool here = cur.empty() || device(cur, out);
    if (b.empty()) { best.clear(); continue; }
    if (!(out ? forceOut : forceIn) && b == best && here) continue;  // a device picked by hand stays
    if (b != cur && !cur.empty() && here && taking && taking()) continue;  // not in the middle of a take
    best = b;
    if (b == cur) continue;
    const bool busy = fBusy;
    fBusy = true;  // not a choice made by hand: the setups keep theirs, and the line below says it
    p.set(id, frame::Json(b));
    fBusy = busy;
    if (!fPicking) fUi.notify(out ? "rankOut" : "rankIn", (out ? "Plays through " : "Records from ") + nameOf(b, out), 1, {}, 4);
  }
}

// ---- the right one without asking, and learning from what is picked

void SoundPage::ranksChanged() {
  std::erase_if(fRankWatch, [](const std::function<bool()>& f) { return !f(); });
}

void SoundPage::autoPick(bool again) {
  auto& p = fFrame.prefs;
  if (!again && (p.flag("state.audio.autoPicked") || !p.text("audio.output").empty() || !p.text("audio.input").empty())) return;
  p.set("state.audio.autoPicked", frame::Json(true));
  findDevices(false, [this] {
    auto& p = fFrame.prefs;
    for (const bool out : {true, false}) {
      std::vector<PresentDevice> here = present(out);
      std::stable_sort(here.begin(), here.end(), [](const PresentDevice& a, const PresentDevice& b) { return a.on != b.on ? a.on : a.score > b.score; });
      std::vector<RankedDevice> list;
      mergeRanks(list, here);
      p.set(out ? "state.audio.rankOut" : "state.audio.rankIn", frame::Json(ranksText(list)));
    }
    p.set("state.audio.byRank", frame::Json(true));
    fPicking = true;
    applyRanks(true, true);
    fPicking = false;
    ranksChanged();
  });
}

void SoundPage::learnPick(bool out) {
  auto& p = fFrame.prefs;
  const std::string key = out ? "state.audio.rankOut" : "state.audio.rankIn", mem = out ? "state.audio.learnOut" : "state.audio.learnIn";
  const std::string c = p.text(out ? "audio.output" : "audio.input");
  std::vector<RankedDevice> list = parseRanks(p.text(key));
  const std::string best = bestRank(list, present(out));
  auto at = [&](const std::string& uid) { return std::find_if(list.begin(), list.end(), [&](const RankedDevice& d) { return d.uid == uid; }); };
  auto pick = at(c), top = at(best);
  if (pick == list.end() || top == list.end() || pick == top || (pick->on && pick < top)) return;
  if (p.text(mem) != c + "\t" + best) { p.set(mem, frame::Json(c + "\t" + best)); return; }  // once may be by chance
  RankedDevice d = *pick;
  d.on = true;
  list.erase(pick);
  list.insert(at(best), d);
  p.set(key, frame::Json(ranksText(list)));
  p.set(mem, frame::Json(std::string()));
  (out ? fBestOut : fBestIn) = c;
  fUi.notify("rankLearn", d.name + " is ranked higher now: you picked it twice", 1, {}, 5);
  ranksChanged();
}

SoundPage::Heard SoundPage::heard(bool out) const {
  const std::string uid = fFrame.prefs.text(out ? "audio.output" : "audio.input");
  if (!out && uid == "link") return {"Ableton Link Audio", "Over network", true};
  const Device* d = device(uid, out);
  const bool gone = !d && !uid.empty();
  if (!d) d = device("", out);
  if (!d) return {out ? "No speakers" : "No microphone", out ? "Plug some in" : "Recording needs one", false};
  if (gone) return {d->name, "Chosen one is unplugged", false};
  if (out) if (const std::string w = trouble(*d, true); !w.empty()) return {d->name, w, false};
  DeviceProfile prof;
  const DeviceKind k = d->pretend ? DeviceKind::Other : deviceKind(d->name, d->transport, d->ins, d->outs, deviceProfile(d->name, "", prof) ? &prof : nullptr);
  switch (k) {
    case DeviceKind::Interface: return {d->name, "Your interface", true};
    case DeviceKind::Dac: return {d->name, "Your DAC", true};
    case DeviceKind::Usb: return {d->name, "Plugged in by USB", true};
    case DeviceKind::Headphones: return {d->name, "Headphones", true};
    case DeviceKind::BuiltIn: return {d->name, "Built into computer", true};
    case DeviceKind::Display: return {d->name, "Screen's sound", true};
    case DeviceKind::Bluetooth: return {d->name, out ? "Bluetooth: sound comes late" : "Bluetooth mic: low quality", false};
    case DeviceKind::Virtual: return {d->name, "Other software in between", false};
    default: return {d->name, (out ? d->defOut : d->defIn) ? "Computer's choice" : "Connected", true};
  }
}

// ---- ASIO (Windows): the card maker's own driver

const SoundPage::Device* SoundPage::asioFor() const {
  const Device* o = device(outputNow(), true);
  if (!o || isAsio(o->transport)) return nullptr;
  for (auto& d : fDevices) if (isAsio(d.transport) && !passesAsioOn(d.name) && sameMaker(o->name, d.name)) return &d;
  return nullptr;
}

SoundPage::Asio SoundPage::asio() const {
  Asio a;
  for (auto& d : fDevices) a.any = a.any || isAsio(d.transport);
  if (!a.any) return a;
  const Device* o = device(outputNow(), true);
  if (o && isAsio(o->transport)) {
    a.text = passesAsioOn(o->name) ? o->name + " goes through Windows. A sound card's own ASIO driver is more direct" : "ASIO: straight to " + o->name + ", past Windows";
    a.button = "Driver settings";
  } else if (const Device* d = asioFor()) {
    a.text = d->name + " is installed: straight to the card, shortest delay";
    a.button = "Use ASIO";
  } else a.text = "ASIO drivers are in output list";
  return a;
}

void SoundPage::asioGo() {
  auto& p = fFrame.prefs;
  const Device* o = device(outputNow(), true);
  if (o && isAsio(o->transport)) {
    fArr.engine().send("{\"cmd\":\"asiopanel\",\"uid\":" + quoted(o->uid) + "}", [this](const std::string& a) {
      bool ok = false;
      const frame::Json j = frame::Json::parse(a, &ok);
      if (!ok || !j.find("ok") || !j.find("ok")->boolean()) fUi.notify("Driver settings did not open: " + j.get("error", "the driver does not answer"), 2);
    });
    return;
  }
  const Device* d = asioFor();
  if (!d) return;
  const std::string uid = d->uid, in = p.text("audio.input");
  const Device* i = device(in, false);
  const bool both = d->ins > 0 && i && sameMaker(i->name, d->name);  // it records from this card too
  for (const bool out : {true, false}) {  // chosen on purpose: the first of its list from now on
    const std::string key = out ? "state.audio.rankOut" : "state.audio.rankIn";
    std::vector<RankedDevice> list = parseRanks(p.text(key));
    auto it = std::find_if(list.begin(), list.end(), [&](const RankedDevice& r) { return r.uid == uid; });
    if (it == list.end() || (!out && !both)) continue;
    it->on = true;
    std::rotate(list.begin(), it, it + 1);
    p.set(key, frame::Json(ranksText(list)));
    (out ? fBestOut : fBestIn) = uid;
  }
  p.set("audio.output", frame::Json(uid));
  if (both) p.set("audio.input", frame::Json(uid));
  ranksChanged();
}

void SoundPage::oneAsio(bool outLeads) {
  auto& p = fFrame.prefs;
  const Device *o = device(p.text("audio.output"), true), *i = device(p.text("audio.input"), false);
  if (!o || !i || o->uid == i->uid || !isAsio(o->transport) || !isAsio(i->transport)) return;
  const Device* lead = outLeads ? o : i;
  if ((outLeads ? lead->ins : lead->outs) <= 0) return;
  const std::string uid = lead->uid, name = lead->name;
  p.set(outLeads ? "audio.input" : "audio.output", frame::Json(uid));
  fUi.notify("asio", "One ASIO sound card at a time: " + name + (outLeads ? " records too" : " plays too"), 0, {}, 5);
}

void SoundPage::rankMove(bool out, const std::string& uid, int by) {
  const std::string key = out ? "state.audio.rankOut" : "state.audio.rankIn";
  std::vector<RankedDevice> list = parseRanks(fFrame.prefs.text(key));
  for (int i = 0; i < (int)list.size(); ++i)
    if (list[(size_t)i].uid == uid && i + by >= 0 && i + by < (int)list.size()) {
      std::swap(list[(size_t)i], list[(size_t)(i + by)]);
      break;
    }
  fFrame.prefs.set(key, frame::Json(ranksText(list)));
  applyRanks(out, !out);
  ranksChanged();
}

void SoundPage::rankOn(bool out, const std::string& uid, bool on) {
  const std::string key = out ? "state.audio.rankOut" : "state.audio.rankIn";
  std::vector<RankedDevice> list = parseRanks(fFrame.prefs.text(key));
  for (auto& d : list) if (d.uid == uid) d.on = on;
  fFrame.prefs.set(key, frame::Json(ranksText(list)));
  applyRanks(out, !out);
  ranksChanged();
}

std::vector<SoundPage::RankRow> SoundPage::ranks(bool out) const {
  const std::string cur = fFrame.prefs.text(out ? "audio.output" : "audio.input");
  const Device* used = device(cur, out);
  std::vector<RankRow> rows;
  for (auto& d : parseRanks(fFrame.prefs.text(out ? "state.audio.rankOut" : "state.audio.rankIn"))) {
    const bool here = device(d.uid, out) != nullptr && !d.uid.empty();
    rows.push_back({d.uid, d.name, d.on, here, used && used->uid == d.uid});
  }
  return rows;
}

// ---- the input test: its level for 8 seconds, read while the page is on screen

void SoundPage::testInput(bool on) {
  if (on == fTesting) return;
  const bool used = inputInUse && inputInUse();
  fTesting = on;
  if (!on) {
    if (!used) fArr.engine().send("{\"cmd\":\"input\",\"on\":false}", nullptr);
    return;
  }
  fTestT = fUi.now(); fTestPeak = fTestNow = 0;
  fTested.clear();
  auto fail = [this](const std::string& why) { fTesting = false; fTested = "Input did not open: " + why; };
  if (fArr.engine().microphone(true) < 0) { fail("this computer does not let Fortuan use the microphone"); return; }
  if (used) return;
  const std::string uid = fFrame.prefs.text("audio.input");
  fArr.engine().send("{\"cmd\":\"input\",\"on\":true" + (uid.empty() ? std::string() : ",\"uid\":" + quoted(uid)) + "}", [this, fail](const std::string& a) {
    bool ok = false;
    const frame::Json j = frame::Json::parse(a, &ok);
    if (ok && fTesting && j.find("ok") && !j.find("ok")->boolean()) fail(j.get("error"));
  });
}

void SoundPage::pollTest() {
  fArr.engine().send("{\"cmd\":\"status\"}", [this](const std::string& a) {
    const frame::Json j = frame::Json::parse(a);
    fToneNow = j.getNum("tonePeak");
    if (!fTesting) { fTestNow = 0; return; }
    fTestNow = song::inputPeak(song::InReader::Test, j.getNum("inPeak"));
    fTestPeak = std::max(fTestPeak, fTestNow);
  });
}

std::string SoundPage::inputHint() {
  if (!fTesting) return fTested.empty() ? "Shows for 8 seconds how loud it is. Nothing is recorded" : fTested;
  if (fUi.now() - fTestT > 8) {
    testInput(false);
    return fTested = fTestPeak > 0.003 ? "Working: this input hears you. Loudest " + num(20 * std::log10(fTestPeak)) + " dB"
                                       : "No signal: check the cable, the channel, or pick another input";
  }
  pollTest();
  const double db = fTestNow > 1e-5 ? 20 * std::log10(fTestNow) : -100;
  std::string bar;
  for (int k = 0; k < 20; ++k) bar += db > -60 + 3 * k ? "▮" : "▯";
  return bar + (db > -99 ? "  " + num(db, 0) + " dB" : std::string("  silence"));
}

// ---- safe volume: Fortuan's own level at the output; the device's volume is not touched

bool SoundPage::heardBefore(const std::string& uid) {
  if (uid.empty()) return true;
  std::string k = fFrame.prefs.text("state.audio.known");
  if (("\n" + k).find("\n" + uid + "\n") != std::string::npos) return true;
  fFrame.prefs.set("state.audio.known", frame::Json(k + uid + "\n"));
  return false;
}

void SoundPage::opening() {
  const std::string to = outputNow();
  if (fOn.empty() || to.empty() || (to == fOn && fGone.empty())) return;  // the start, or the same device again
  const bool back = to == fGone, isNew = !heardBefore(to) && !back;
  fOn = to;
  auto& p = fFrame.prefs;
  const double level = std::clamp(p.number("audio.newDeviceLevel") / 100, 0.0, 1.0);
  fQuiet = isNew && level < 1;
  fLevel = fQuiet ? level : keptLevel(to);
  fLow = fLevel < 0.995;
  if (fQuiet && volume().bluetooth) keepLevel(to, level);  // and no louder after a restart
  const bool fade = p.flag("audio.fadeIn");
  fUi.dropNote("quiet");
  if (fHush) return hush(true);
  fArr.engine().outLevel(fLevel, fade ? 1.5 : 0.05, 0);
  if (fQuiet) fUi.notify("quiet", nameOf(to, true) + " is new here: it starts at " + num(level * 100) + " %", 0, {{"Normal level", [this] { normalLevel(); }}}, 10);
}

void SoundPage::normalLevel() {
  fUi.dropNote("quiet");
  if (!fLow) return;
  ownLevel(1, 1.5);
  if (onVolume) onVolume();
}

std::string SoundPage::pathText() const {
  if (!fNow.known) return "–";
  if (fNow.standin) return "Silent until " + (fGoneName.empty() ? std::string("the sound card") : fGoneName) + " is back";
  if (!fNow.open || fNow.rate <= 0) return "Nothing: no output is open";
  // the format on the cable is the one that counts; a system that does not tell it names the one it takes from Fortuan
  std::string f = fNow.wire.empty() ? fNow.sent : fNow.wire;
  f = f.substr(0, f.find(','));
  const Device* d = device(outputNow(), true);
  const bool same = fNow.songRate <= 0 || std::fabs(fNow.rate - fNow.songRate) < 0.5;
  std::string way = same ? "not converted" : "converted from " + num(fNow.songRate / 1000) + " kHz";
  if (fNow.ups > 1 && fNow.cardRate > 0) way = "upsampled to " + num(fNow.cardRate / 1000) + " kHz";
  if (d && bluetooth(d->transport, d->name)) way = "compressed for Bluetooth";
  else if (d && !d->pretend && passesOn(d->transport, d->name)) way = "goes on through other software";
  std::string t = num(fNow.rate / 1000) + " kHz" + (f.empty() ? "" : ", " + f) + "  ·  " + (d && isAsio(d->transport) ? "ASIO" : fNow.alone ? (fNow.unmixed ? "direct" : "exclusive") : "shared") + "  ·  " + way +
                  "  ·  " + num(fNow.latency / fNow.rate * 1000) + " ms";
  return fHeard ? t + ", measured " + num(fTrip) + " ms out and in" : t;
}

void SoundPage::lost() {
  auto& p = fFrame.prefs;
  const std::string mode = p.text("audio.unplug");
  fGone = fOn;
  endPull();
  if (mode == "keep") { fOpen(false); return; }  // the default output, brought in softly; it says so itself
  // the engine keeps the song's time by itself (parts/standin.inc): Live, the lights and the notes go on. A recording ends,
  // so that its take is kept
  const bool goesOn = mode == "hold" && fArr.playing() && !(taking && taking());
  if (fArr.playing() && !goesOn) fArr.stop();
  const Device* next = device("", true);
  if (!next) for (auto& d : fDevices) if (d.outs > 0 && !isAsio(d.transport)) { next = &d; break; }
  std::vector<ui::Window::NoteButton> b;
  if (goesOn) {
    if (next) b.push_back({"Play through " + next->name, [this, uid = next->uid] { fFrame.prefs.set("audio.output", frame::Json(uid)); }});
    b.push_back({"Stop", [this] { if (fArr.playing()) fArr.stop(); }});
    fUi.notify("unplug", fGoneName + " was unplugged. Song goes on silently until it is back", 2, std::move(b), 0);
    return;
  }
  const std::string t = fGoneName + " was unplugged. Playback stopped";
  if (next) b.push_back({"Play through " + next->name, [this, uid = next->uid] { fFrame.prefs.set("audio.output", frame::Json(uid)); }});
  if (mode != "wait") b.push_back({"Wait for it", nullptr});
  fUi.notify("unplug", mode == "wait" ? t + " until it is back" : t, 2, std::move(b), mode == "wait" ? 10 : 0);  // "ask" is a question: it stays
}

// "No jump to the inside speakers during a show" (Fortuan OS brief). While Live is on, neither the system's default nor the ranks
// take the sound to another output: the engine goes on into nothing, and a button moves it by hand.
void SoundPage::holdForShow() {
  const std::string v = std::exchange(fVanished, std::string());
  if (v.empty() || !fStaged.empty() || !fArr.livePlay().on()) return;
  const std::string mode = fFrame.prefs.text("audio.unplug");
  if (mode == "keep") return;  // asked for: keep playing on the default output
  fStaged = fGone = v;
  endPull();
  if (fArr.playing() && (mode != "hold" || (taking && taking()))) fArr.stop();  // a take ends, so that it is kept
  fArr.engine().send("{\"cmd\":\"hold\"}", nullptr);
  const Device* next = device("", true);
  std::vector<ui::Window::NoteButton> b;
  if (next) b.push_back({"Play through " + next->name, [this, uid = next->uid] {
    fStaged.clear();
    fGone.clear();
    if (fFrame.prefs.text("audio.output") == uid) fOpen(false);
    else fFrame.prefs.set("audio.output", frame::Json(uid));
  }});
  fUi.notify("unplug", fGoneName + " was unplugged. Live stays silent until it is back", 2, std::move(b), 0);
}

// back: the card is here, and what was chosen leads to it again (the system moves its default a moment after the card)
void SoundPage::freed() {
  const Device* c = device(fStaged, true);
  if (!c || c->uid != fStaged) return;
  const std::string chosen = fFrame.prefs.text("audio.output");
  if (chosen != fStaged) {
    const Device* d = device(chosen, true);
    if (!d || !(d->uid == fStaged || d->playsOn == fStaged)) return;
  }
  fStaged.clear();
  cameBack();
}

void SoundPage::cameBack() {
  fUi.dropNote("unplug");
  fOpen(false);
  fGone.clear();
  fUi.notify(fGoneName + (fArr.playing() ? " is back and plays again" : " is back. Playback stays stopped; press Play when you are ready"), 0);
}

std::string SoundPage::trouble(const Device& d, bool brief) {
  if (d.rate > 0 && d.rate <= 16000) return brief ? "Headset in call mode: music loses its highs" : "runs at " + num(d.rate / 1000) + " kHz: a headset in call mode, because a program uses its microphone. Music loses its highs";
  if (bluetooth(d.transport, d.name)) return brief ? "Bluetooth output: about 150 ms delay" : "is Bluetooth, which adds about 150 ms or more";
  if (!d.pretend && passesOn(d.transport, d.name)) return brief ? "Sound goes through other software first" : "passes the sound through other software before it reaches a speaker";
  if (d.delayMs > 40) return brief ? "This output has " + num(d.delayMs, 0) + " ms of delay" : "reports " + num(d.delayMs, 0) + " ms of delay";
  return "";
}

// Bluetooth, other software in between, a headset in call mode, a long delay: one small line, once for each output (call
// mode comes and goes, so it has its own once). Settings > Audio > Check the output device keeps saying it
void SoundPage::checkOutput() {
  if (!fFrame.prefs.flag("audio.checkDevice")) return;
  const Device* d = device(outputNow(), true);
  const std::string w = d ? trouble(*d, true) : "";
  if (w.empty()) return;
  const std::string told = fFrame.prefs.text("state.audio.fine"), id = d->uid + (d->rate > 0 && d->rate <= 16000 ? "|call" : "");
  if (("\n" + told).find("\n" + id + "\n") != std::string::npos) return;
  fFrame.prefs.set("state.audio.fine", frame::Json(told + id + "\n"));
  const Device* better = nullptr;
  for (auto& x : fDevices)
    if (x.outs > 0 && x.uid != d->uid && !isAsio(x.transport) && trouble(x, true).empty() && (!better || (has(better->transport, {"built-in"}) && !has(x.transport, {"built-in", "hdmi", "displayport", "airplay"})))) better = &x;
  std::vector<ui::Window::NoteButton> b;
  if (better) b.push_back({"Use " + better->name, [this, uid = better->uid] { fFrame.prefs.set("audio.output", frame::Json(uid)); }});
  fUi.notify("output", w, 0, std::move(b), 6);
}

void SoundPage::askNow(std::function<void()> then) {
  const double t = fUi.now();
  if (!then && fAsking && t - fAskT < 3) return;
  fAsking = true;
  fAskT = t;
  fArr.engine().send("{\"cmd\":\"running\"}", [this, then = std::move(then)](const std::string& a) {
    fAsking = false;
    bool ok = false;
    frame::Json j = frame::Json::parse(a, &ok);
    fNow = {};
    fNow.known = true;
    if (ok && j.find("standin")) fNow.standin = j.find("standin")->boolean();
    if (ok && j.find("open") && j.find("open")->boolean()) {
      fNow.open = true;
      auto yes = [&j](const char* k) { const frame::Json* b = j.find(k); return b && b->boolean(); };
      fNow.device = j.get("device"); fNow.uid = j.get("uid"); fNow.wire = j.get("onTheWire"); fNow.sent = j.get("handedToUs");
      fNow.alone = yes("exclusive"); fNow.unmixed = yes("unmixed"); fNow.flows = yes("flows");
      if (const frame::Json* d = j.find("direct")) { fNow.asked = (int)d->getNum("asked"); fNow.why = d->get("why"); }
      fNow.rate = j.getNum("rate"); fNow.songRate = j.getNum("songRate"); fNow.latency = j.getNum("latencyFrames");
      fNow.buffer = (int)j.getNum("buffer"); fNow.low = j.getNum("lowBuffer") > 0; fNow.outs = (int)j.getNum("outChannels", 2); fNow.first = (int)j.getNum("outFirst", 1);
      fNow.drops = (long long)j.getNum("overloads");
      fNow.skips = (long long)j.getNum("deviceSkips");
      if (const frame::Json* u = j.find("upsample")) {
        fNow.ups = std::max(1, (int)u->getNum("runs", 1)); fNow.cardRate = u->getNum("deviceRate"); fNow.upsMs = u->getNum("ms");
        fNow.over = (long long)u->getNum("over"); fNow.upsNote = u->get("note"); fNow.outside = u->find("outside") && u->find("outside")->boolean();
      }
    }
    if (const std::string l = directLine(); l != fDirectSaid) {
      fDirectSaid = l;
      const auto all = fWatch;  // a watcher may leave
      for (auto& w : all) w.second();
    }
    if (then) then();
  });
}

// ---- straight to the DAC

// On and Off are the whole choice (Roast Room, 2 Jan 2027). "on" and "mixed" from before: On, for any device
void SoundPage::movedDirect() {
  auto& p = fFrame.prefs;
  const std::string s = p.text("audio.direct");
  if (s != "on" && s != "mixed") return;
  p.set("audio.directHow", frame::Json(s == "on" ? "any" : "mixed"));
  p.set("audio.direct", frame::Json("auto"));
}

int SoundPage::wantedDirect() const {
  if (fFrame.prefs.text("audio.direct") == "off" || fFrame.prefs.text("audio.output").empty()) return 0;
  const std::string how = fFrame.prefs.text("audio.directHow");
  if (how != "dac") return how == "mixed" ? 2 : 1;
  const Device* d = device(outputNow(), true);
  if (!d || interfaceMode()) return 0;
  const DeviceKind k = deviceKind(d->name, d->transport, d->ins, d->outs, known());
  return k == DeviceKind::Dac || (k == DeviceKind::Usb && d->ins == 0 && has(d->transport, {"usb"})) ? 1 : 0;
}

SoundPage::Direct SoundPage::direct() const {
  Direct r;
  if (!fNow.known) { r.line = "\xE2\x80\xA6"; return r; }
  if (!fNow.open) { r.line = "Nothing plays: no output is open"; return r; }
  const std::string dot = " \xC2\xB7 ";
  const int bits = std::atoi(fNow.wire.c_str());
  const bool record = fRecord > 0 && std::fabs(fNow.rate - fRecord) < 0.5;  // its own rate, or a whole number of times that
  const std::string what = fNow.device + (bits > 0 ? dot + std::to_string(bits) + " bit" + (has(fNow.wire, {"float"}) ? " float" : "") : "") +
                           dot + num((fNow.ups > 1 ? fNow.cardRate : fNow.rate) / 1000) + " kHz" +
                           (!record ? "" : fNow.ups > 1 ? ", " + std::to_string(fNow.ups) + " \xC3\x97 the record" : ", as the record");
  if (!fNow.flows) { r.line = "No sound is taken" + dot + what; r.why = "The device is open but asks for no sound"; return r; }
  const Device* d = device(fNow.uid, true);
  const bool own = d && isAsio(d->transport);
  if (fNow.unmixed && (fNow.alone || own)) { r.state = 3; r.line = "Direct" + dot + what + dot + "nothing else mixed in"; r.why = "Nothing stands between Fortuan and it"; return r; }
  if (fNow.alone) { r.state = 2; r.line = "Only Fortuan" + dot + what + dot + "system converts"; }
  else { r.state = 1; r.line = "Shared" + dot + what + dot + "other programs can mix in"; }
  if (fNow.asked && !fNow.why.empty()) r.why = "Not direct: " + fNow.why;
  else if (wantedDirect() > 0) r.why = "Opening it for Fortuan alone";
  else if (r.state == 2) r.why = "Other programs are silent on it";
  else r.why = fFrame.prefs.text("audio.output").empty() ? "Choose your DAC as output device: the system default is always shared"
                               : fFrame.prefs.text("audio.direct") == "off" ? "Straight to DAC is off" : "Kept shared, because it is no DAC: other programs are heard too";
  return r;
}

void SoundPage::watch(const void* who, std::function<void()> changed) {
  fWatch.erase(std::remove_if(fWatch.begin(), fWatch.end(), [who](auto& w) { return w.first == who; }), fWatch.end());
  if (changed) fWatch.emplace_back(who, std::move(changed));
}

void SoundPage::opened() {
  askNow([this] {
    const Direct d = direct();
    const std::string note = fNow.open && fNow.asked && d.state < 3 && !fNow.why.empty() ? fNow.device + " plays, but not direct: " + fNow.why : "";
    if (note == fDirectNote) return;
    fDirectNote = note;
    if (!note.empty()) fUi.notify("direct", note, 0, {}, 8);
  });
}

// what the device is shows a moment after the output opened (the start), or changes by hand: open it again the right way
void SoundPage::checkDirect() {
  if (!fGone.empty() || !device(fFrame.prefs.text("audio.output"), true) || (taking && taking())) return;
  if (wantedDirect() != fArr.engine().outputDirect) fOpen(false);
}

std::vector<ui::MenuItem> SoundPage::outputMenu() {
  std::vector<ui::MenuItem> items;
  const std::string cur = fFrame.prefs.text("audio.output");
  for (auto& o : frame::settingChoices()["audio.output"]) {
    const size_t bar = o.find('|');
    ui::MenuItem m;
    const std::string uid = o.substr(0, bar);
    m.label = o.substr(bar + 1);
    m.check = true;
    m.checked = uid == cur;
    m.run = [this, uid] { fFrame.prefs.set("audio.output", frame::Json(uid)); };
    items.push_back(std::move(m));
  }
  ui::MenuItem line; line.label = "-";
  items.push_back(std::move(line));
  ui::MenuItem on;
  on.label = "Straight to DAC";
  on.sub = cur.empty() ? "Choose a device above first" : "Only Fortuan plays on it";
  on.disabled = cur.empty();
  on.onOff = true;
  const bool now = fFrame.prefs.text("audio.direct") != "off";
  if (now && !cur.empty() && wantedDirect() == 0) on.sub = "Not on this one: it is no DAC";
  on.checked = now;
  on.run = [this, now] { fFrame.prefs.set("audio.direct", frame::Json(now ? "off" : "auto")); };
  items.push_back(std::move(on));
  return items;
}

void SoundPage::takeOutput(double rate, std::function<void(float*, float*, int)> source, std::function<void(double, const Direct&)> done, std::function<void()> ended) {
  if (fArr.playing()) fArr.stop();
  if (fHeld) fArr.engine().playPull([](float* l, float* r, int n) { std::fill(l, l + n, 0.0f); std::fill(r, r + n, 0.0f); });  // the source before was made for the old rate
  if (fRecord > 0) { fRecord = fRecordFrom = 0; fRecordSounds = nullptr; fArr.engine().previewStop(); fArr.engine().holdPreviews(false); }  // what it ran at before is known
  else if (!fHeld) { fPullBack = fNow.open ? fNow.rate : 0; fPullUid = outputNow(); }
  fHeld = true;
  fPullEnded = std::move(ended);
  const Device* d = device(outputNow(), true);
  const bool can = d && d->rateSettable && (d->rates.empty() || std::find(d->rates.begin(), d->rates.end(), rate) != d->rates.end());
  const double was = wantedRate();
  fPullRate = can ? rate : 0;
  if (wantedRate() != was || fNow.ups > 1) fOpen(false);
  // through the engine's own line, so it is asked after the output has opened
  askNow([this, mine = ++fPull, source = std::move(source), done = std::move(done)]() mutable {
    if (!fHeld || mine != fPull) return;
    if (fNow.open) fArr.engine().playPull(std::move(source));
    if (done) done(fNow.open ? fNow.rate : 0, direct());
  });
}

double SoundPage::highestRate() const {
  const Device* d = device(outputNow(), true);
  double base = fNow.open ? fNow.rate : 0;
  if (!d || !d->rateSettable || base <= 0) return base;
  while (base > 48000.5) base /= 2;
  for (int f : {8, 4, 2}) for (double r : d->rates) if (std::fabs(r - base * f) < 0.5) return r;
  return base;
}

void SoundPage::giveOutput() {
  if (!fHeld) return;
  fHeld = false;
  fPullEnded = nullptr;
  fArr.engine().playPull(nullptr);
  if (fPullRate > 0) rateBack();
}

void SoundPage::rateBack() {
  // "follow the device" leaves the card at the rate it has, and that is the test's now: first the one it had before
  fPullRate = fPullBack;
  const bool back = fPullBack > 0 && wantedRateOwn() <= 0 && outputNow() == fPullUid;
  if (back) fOpen(false);
  fPullRate = 0;
  if (!back || wantedUpsample() != 0) fOpen(false);
  askNow();
}

struct SoundPage::RecordWatch : ui::View {
  explicit RecordWatch(SoundPage& p) : page(p) { setHidden(true); }
  void wake(double t) override {
    SoundPage& s = page;
    if (s.fRecord <= 0) return;
    if (s.fRecordFrom > 0) {
      if (t < s.fRecordFrom) return wakeAt(s.fRecordFrom);
      s.fRecordFrom = 0;
      s.fArr.engine().holdPreviews(false);
    }
    if (s.fRecordSounds && s.fRecordSounds()) s.fRecordQuiet = t;
    else if (t - s.fRecordQuiet > 5) return s.recordOver();  // the next record of the same rate comes without a gap until then
    wakeAt(t + 1);
  }
  SoundPage& page;
};

bool SoundPage::recordRate(double rate, std::function<bool()> sounds) {
  const Device* d = device(outputNow(), true);
  const bool can = !fHeld && rate > 0 && d && d->rateSettable && std::any_of(d->rates.begin(), d->rates.end(), [rate](double r) { return std::fabs(r - rate) < 0.5; }) &&
                   wantedDirect() > 0 && direct().state >= 2 && wantedRateOwn() <= 0 && !fLoose &&
                   !fArr.playing() && !(taking && taking()) && !fArr.livePlay().on();
  if (!can) { recordOver(); return false; }
  const double was = fRecord > 0 ? fRecord : fNow.rate;
  if (fRecord <= 0) { fPullBack = fNow.rate; fPullUid = outputNow(); }
  fRecord = fPullRate = rate;
  fRecordSounds = std::move(sounds);
  fRecordQuiet = fUi.now();
  if (!fRecordWatch) fRecordWatch = fUi.root()->add<RecordWatch>(*this);
  fRecordWatch->wakeAt(fUi.now() + 1);
  if (std::fabs(was - rate) < 0.5) return true;
  fArr.engine().holdPreviews(true);
  fOpen(false);
  fRecordFrom = 0;
  askNow([this, mine = ++fPull] {
    if (mine != fPull) return;
    fRecordFrom = fUi.now() + 0.5;  // many DACs are silent for a moment after another rate: the first notes are not lost in it
    fRecordWatch->wakeAt(fRecordFrom);
  });
  return true;
}

void SoundPage::recordOver() {
  if (fRecord <= 0) return;
  const bool moved = std::fabs(fRecord - fPullBack) > 0.5;
  fRecord = 0;
  fRecordSounds = nullptr;
  fRecordFrom = 0;
  ++fPull;
  fArr.engine().holdPreviews(false);
  if (!moved) { fPullRate = 0; return; }
  fRateSoon = fPullBack;
  rateBack();
  askNow([this] { fRateSoon = 0; });
}

void SoundPage::endPull() {
  recordOver();
  if (!fHeld) return;
  auto ended = std::move(fPullEnded);
  giveOutput();
  if (ended) ended();
}

void SoundPage::sendTone() {
  auto& p = fFrame.prefs;
  fArr.engine().testTone(fTone, p.text("audio.toneKind"), std::clamp(p.number("audio.toneHz"), 20.0, 20000.0), std::clamp(p.number("audio.toneDb"), -60.0, 0.0));
}

void SoundPage::toneOn(bool on) {
  fTone = on;
  sendTone();
}

void SoundPage::panic() {
  stopHowl("Sound stopped");
  if (fArr.playing()) fArr.stop();
  if (fTone) toneOn(false);
  fArr.engine().previewStop();
  fArr.engine().hush();
}

void SoundPage::restart() {
  const bool was = fArr.playing();
  const double at = fArr.beatNow();
  if (was) fArr.stop();
  if (fTone) toneOn(false);
  fArr.engine().send("{\"cmd\":\"close\"}", nullptr);
  fOpen(false);
  fArr.soundChanged(true);  // the song goes in fresh
  if (was) fArr.play(at);
  askNow([this] {
    if (fNow.open) fUi.notify("Audio engine started again at " + num(fNow.rate / 1000) + " kHz", 1);
    else fUi.notify("The audio engine did not find an output to play on", 2);
  });
}

void SoundPage::keyDelay() {
  if (fKeying) { fArr.engine().send("{\"cmd\":\"keydelay\",\"stop\":true}", nullptr); return; }
  if (fMeasuring) return;
  if (fArr.playing()) fArr.stop();
  if (fTone) toneOn(false);
  fKeying = true;
  fKeys = 0;
  fKeySaid.clear();
  const std::string in = fFrame.prefs.text("audio.input");
  fArr.engine().send("{\"cmd\":\"keydelay\"" + (in.empty() ? std::string() : ",\"uid\":" + quoted(in)) + "}", [this](const std::string& a) {
    bool ok = false;
    frame::Json j = frame::Json::parse(a, &ok);
    if (ok && j.find("ok") && j.find("ok")->boolean()) return;  // events say each key and the result
    fKeying = false;
    fKeySaid = "Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer"));
  });
}

void SoundPage::measure() {
  if (fMeasuring || fKeying) return;
  if (fArr.playing()) fArr.stop();
  if (fTone) toneOn(false);
  fMeasuring = true;
  fHeard = false;
  fMeasured.clear(); fTrouble.clear();
  const std::string in = fFrame.prefs.text("audio.input");
  fArr.engine().send("{\"cmd\":\"roundtrip\"" + (in.empty() ? std::string() : ",\"uid\":" + quoted(in)) + "}", [this](const std::string& a) {
    bool ok = false;
    frame::Json j = frame::Json::parse(a, &ok);
    if (ok && j.find("ok") && j.find("ok")->boolean()) return;  // the result comes as an event in about 4 s
    fMeasuring = false;
    fTrouble = "Not measured: " + (ok ? j.get("error", "the engine did not answer") : std::string("the engine did not answer"));
  });
}

void SoundPage::event(const std::string& l) {
  bool ok = false;
  frame::Json j = frame::Json::parse(l, &ok);
  if (!ok) return;
  const std::string ev = j.get("ev");
  if (ev == "howl") {
    howlEvent(j);
  } else if (ev == "roomsweep" || ev == "roomlive") {
    if (onRoom) onRoom(j);
  } else if (ev == "cardline" || ev == "speakerline") {
    if (onCards) onCards(j);
  } else if (ev == "keydelay") {
    if (!j.find("ok")) { fKeys = (int)j.getNum("keys"); return; }
    fKeying = false;
    const std::string why = j.get("error");
    if (j.find("ok")->boolean()) {
      const double ms = j.getNum("ms"), rest = ms - j.getNum("insideMs") - j.getNum("cardMs");
      fKeySaid = num(ms) + " ms from key to ear (" + num(j.getNum("lo")) + " to " + num(j.getNum("hi")) + "). Fortuan " + num(j.getNum("insideMs")) + ", sound card " + num(j.getNum("cardMs")) + (rest > 0 ? ", keyboard, cable and air " + num(rest) : std::string());
    } else if (why == "stopped") fKeySaid.clear();
    else if (why == "nokeys") fKeySaid = "No key reached an instrument. Select an instrument track first, and check that it plays";
    else if (why == "input" || why == "silent") fKeySaid = "Microphone is silent. Check input device and Fortuan's microphone permission";
    else if (why == "nosound") fKeySaid = "Microphone did not hear Fortuan. Turn output up, or bring speaker or headphone closer";
    else if (why == "nohits") fKeySaid = "Microphone heard Fortuan, but not the key. Bring it closer to the key and hit harder";
    else fKeySaid = "Keys came out too different. Hit one key evenly, in a quiet room, and try again";
  } else if (ev == "roundtrip") {
    fMeasuring = false;
    if (j.find("ok") && j.find("ok")->boolean()) {
      fHeard = true;
      fExtra = j.getNum("extraMs");
      fTrip = j.getNum("ms");
      fMeasured = "Out and back in: " + num(j.getNum("ms")) + " ms. The sound card reports " + num(j.getNum("deviceMs")) + " ms of it, so " + num(fExtra) + " ms is left for the recording delay";
    } else if (j.getNum("level") < 1e-4) {
      fTrouble = "Nothing came in. Check the input device, its cable or microphone, and Fortuan's microphone permission";
    } else {
      fTrouble = "Sound came in, but not the clicks (" + j.get("error") + "). Turn the output up or bring the microphone closer, and try again";
    }
  } else if (ev == "devices") {
    if (const Device* d = device(fOn, true)) fGoneName = d->name;  // its name, while the list still has it
    findDevices(false, [this] {
      holdForShow();
      if (!fStaged.empty()) return freed();
      applyRanks(false, false);  // first: with a next one in the list, nothing stops
      const std::string chosen = fFrame.prefs.text("audio.output");
      if (chosen.empty()) return;  // the system default follows the computer
      const bool here = device(chosen, true) != nullptr;
      if (!here && chosen == fOn && fGone.empty()) lost();
      else if (here && chosen == fGone) cameBack();
    });
  } else if (ev == "default-output") {
    if (fFrame.prefs.text("audio.output").empty()) stopHowl("Default output changed");
    findDevices(false, [this] {
      holdForShow();
      if (!fStaged.empty()) return freed();
      // Linux without a sound server: "default" keeps its name when it goes to another card, and has to be opened again
      // (its rank, or a pick from the list, can have chosen "default" by name)
      const std::string chosen = fFrame.prefs.text("audio.output");
      if ((!chosen.empty() && chosen != "default") || (outputNow() == fOn && fOn != "default")) return;
      fUpPaused = false;
      fOpen(false);  // "System default" follows the computer
      if (!fQuiet) fUi.notify("Fortuan plays through " + nameOf(fOn, true) + " now", 0);
      checkOutput();
    });
  } else if (ev == "rate") {  // another program changed the sound card's rate: the song is made for the new one
    rateChanged();
  } else if (ev == "dropout") {
    dropped(j);
  } else if (ev == "volume") {
    const double v = j.getNum("value", -1);
    for (auto& d : fDevices) if (d.outs > 0 && d.uid == outputNow()) d.volume = v;
    showVolume(v);
    if (onVolume) onVolume();
    offerKeys();
  }
}

// the sound had a gap: which track took the longest then. The note comes only when it keeps happening.
void SoundPage::dropped(const frame::Json& j) {
  const std::string id = j.get("track");
  std::string name = id == "master" ? "Master" : "";
  if (fArr.song()) for (auto& t : fArr.song()->tracks) if (t.id == id) name = t.name;
  const int share = (int)j.getNum("share");
  fDropWho = !name.empty() && share >= 15 ? "\xE2\x80\x9C" + name + "\xE2\x80\x9D at " + std::to_string(share) + " %" : "";
  const double now = fUi.now();
  if (now - fDropT > 3) fDrops = 0;
  fDropT = now;
  fDrops += (int)j.getNum("n");
  if (fDrops < 3 || now - fDropNoteT < 60) return;
  fDropNoteT = now;
  if (fDropWho.empty()) fUi.notify("dropout", "The sound drops out: the computer is busy with something else", 0, {}, 8);
  else fUi.notify("dropout", "The sound drops out. The heaviest track is \xE2\x80\x9C" + name + "\xE2\x80\x9D: it needs " + std::to_string(share) + " % of the time" + (j.find("live") && j.find("live")->boolean() ? " while it plays live" : " of one core"), 0, {}, 8);
}

struct SoundPage::LastLook : ui::View {
  explicit LastLook(SoundPage& p) : page(p) { setHidden(true); }
  void wake(double) override { page.rateChanged(); }
  SoundPage& page;
};

void SoundPage::rateChanged() {
  if (fUi.now() - fFollowT < 2 && wantedRate() <= 0 && wantedUpsample() == 0) {  // never in a loop with a program that sets it back: one last look when it has settled
    if (!fLook) fLook = fUi.root()->add<LastLook>(*this);
    fLook->wakeAt(fFollowT + 2.05);
    return;
  }
  askNow([this] {
    if (!fNow.open || fNow.songRate <= 0) return;
    for (auto& d : fDevices) if (d.uid == outputNow()) d.rate = fNow.rate * fNow.ups;
    const bool ended = fNow.outside && wantedUpsample() != 0;  // the output was upsampled until then
    if (std::fabs(fNow.songRate - fNow.rate) < 0.5 && !ended) return;
    fFollowT = fUi.now();
    const double chosen = std::atof(fFrame.prefs.text("audio.sampleRate").c_str());
    if (chosen > 0 && !fLoose) {
      // set back, but a program that insists wins: the second time within half a minute the song follows it
      const bool insists = fUi.now() - fKeepT < 30;
      fLoose = !fFrame.prefs.flag("audio.keepRate") || insists;
      fKeepT = fUi.now();
      fUi.notify("Another program set sound card to " + num(fNow.rate / 1000) + " kHz. " +
                     (fLoose ? "Fortuan follows it" : "Fortuan set it back to " + num(chosen / 1000) + " kHz"), 0);
    } else if (ended) {
      fUpPaused = true;
      fUi.notify("Another program set sound card to " + num(fNow.rate / 1000) + " kHz. Upsampling pauses until you choose it again in Settings > Audio", 0);
    }
    fOpen(false);
  });
}

// ---- the group "Interface and DAC": the old app's page for sound cards and converters

double SoundPage::wantedRate() const { return fPullRate > 0 ? fPullRate : wantedRateOwn(); }
double SoundPage::wantedRateOwn() const { return fLoose ? 0 : std::atof(fFrame.prefs.text("audio.sampleRate").c_str()); }

int SoundPage::wantedUpsample() const {
  const std::string s = fFrame.prefs.text("audio.upsample");
  return fLoose || fUpPaused || (fPullRate > 0 && fRecord <= 0) ? 0 : s == "max" ? -1 : std::atoi(s.c_str());
}

std::string SoundPage::upsampleText() const {
  const frame::SettingRow* r = frame::findSetting("audio.upsample");
  const std::string usual = r ? r->hint : std::string();
  if (fFrame.prefs.text("audio.upsample") == "off" || !fNow.open || fNow.rate <= 0) return usual;
  if (fLoose || fUpPaused) return "Paused, because another program set the sound card to " + num(fNow.rate / 1000) + " kHz. To go on, choose Off and then a rate again";
  if (fNow.ups < 2) return "Off for now: " + (fNow.upsNote.empty() ? "the output has not opened yet" : fNow.upsNote);
  return num(fNow.rate / 1000) + " kHz in the engine, " + num(fNow.cardRate / 1000) + " kHz to the DAC, adds " + num(fNow.upsMs) + " ms" + (fNow.upsNote.empty() ? "" : ". Note: " + fNow.upsNote) +
         (fNow.over > 0 ? ". Some peaks between the samples passed full scale and were held there: set Limiter holds peaks at to −1 dBFS" : "");
}

void SoundPage::sayUpsampling() {
  if (fFrame.prefs.text("audio.upsample") == "off") { fUi.notify("upsample", "Upsampling is off", 0, {}, 5); return; }
  askNow([this] { if (fNow.open) fUi.notify("upsample", upsampleText(), fNow.ups > 1 ? 1 : 0, {}, 8); });
}

const DeviceProfile* SoundPage::known() const {
  const Device* d = device(outputNow(), true);
  const std::string id = fFrame.prefs.text("audio.profile"), key = (d ? d->name : "") + "|" + id;
  if (key != fKnownFor) {  // the names are matched once for each device
    fKnownFor = key;
    fIsKnown = d && deviceProfile(d->name, id, fKnown);
  }
  return fIsKnown ? &fKnown : nullptr;
}

bool SoundPage::interfaceMode() const {
  const std::string m = fFrame.prefs.text("audio.deviceMode");
  if (m == "dac" || m == "int") return m == "int";
  const Device* d = device(outputNow(), true);
  return d && deviceKind(d->name, d->transport, d->ins, d->outs, known()) == DeviceKind::Interface;
}

std::string SoundPage::whatItIs() const {
  const Device* d = device(outputNow(), true);
  if (!d) return "No output found";
  const DeviceProfile* p = known();
  std::string t = p ? p->name : d->name;
  double top = p ? p->maxRate : 0;
  if (!p) for (double r : d->rates) top = std::max(top, r);
  if (top > 0) t += ", up to " + num(top / 1000) + " kHz";
  if (p) t += ", " + std::to_string(p->bits) + " bit";
  if (d->ins > 0) t += ", " + std::to_string(d->ins) + " in";
  t += ", " + std::to_string(d->outs) + " out";
  return d->owner > 0 && !fNow.alone && !has(d->transport, {"exclusive"}) ? t + ". Another program has taken it for itself" : t;
}

std::string SoundPage::tipsText() const {
  const DeviceProfile* p = known();
  if (!p) return "Unknown sound card, so general settings are used. You can choose a model yourself";
  std::string t = p->name + ".";
  const Device* d = device(outputNow(), true);
  if (d && d->rate > p->maxRate + 0.5) t += " It runs at " + num(d->rate / 1000) + " kHz, more than this model supports: choose another sample rate.";
  for (auto& s : p->tips) t += " " + s;
  return t;
}

std::string SoundPage::modeText() const {
  const bool in = interfaceMode();
  const Device* d = device(outputNow(), true);
  std::string t;
  if (fFrame.prefs.text("audio.deviceMode") == "auto" && d) {
    const DeviceProfile* p = known();
    const DeviceKind k = deviceKind(d->name, d->transport, d->ins, d->outs, p);
    t = std::string("Automatic chose ") + (in ? "Interface mode" : "DAC mode") + " because this " +
        (p ? "is recognised as " + p->name : k == DeviceKind::Interface ? "device has inputs and outputs" : std::string("looks like ") + deviceKindName(k)) + ". ";
  }
  return t + (in ? "For recording and playing live: short delays" : "For listening and mixing: the steadiest path from the mix to your ears");
}

std::string SoundPage::recommendedText() const {
  return interfaceMode() ? "For Interface mode: a buffer of 128 samples, so you hear yourself with little delay"
                         : "For DAC mode: a steady 1024 samples, at the sound card's sample rate";
}

void SoundPage::recommended() {
  auto& p = fFrame.prefs;
  const bool in = interfaceMode();
  const bool was = fBusy;
  fBusy = true;  // said once, below
  if (!in) p.set("audio.sampleRate", frame::Json("auto"));
  p.set("audio.buffer", frame::Json(in ? "128" : "1024"));
  fBusy = was;
  fUi.notify(in ? "Set for recording: a buffer of 128 samples" : "Set for listening: a steady buffer, the rate follows the sound card", 1);
}

std::string SoundPage::bufferText() const {
  const frame::SettingRow* r = frame::findSetting("audio.buffer");
  const std::string usual = r ? r->hint : std::string();
  const Device* d = device(outputNow(), true);
  const int want = std::atoi(fFrame.prefs.text("audio.buffer").c_str());
  if (d && fNow.ups > 1) return want <= 0 || d->bufMax <= 0 || want * fNow.ups <= d->bufMax ? usual : "With upsampling " + d->name + " takes up to " + std::to_string(d->bufMax / fNow.ups) + " samples of the engine: it runs with that";
  if (!d || d->bufMax <= 0 || want <= 0 || (want >= d->bufMin && want <= d->bufMax)) return usual;
  return d->name + (d->bufMin == d->bufMax ? " has one size here, " + std::to_string(d->bufMax)
                                           : " takes " + std::to_string(d->bufMin) + " to " + std::to_string(d->bufMax)) +
         " samples: it runs with " + std::to_string(std::clamp(want, d->bufMin, d->bufMax));
}

std::string SoundPage::rateText() const {
  const Device* d = device(outputNow(), true);
  std::string t;
  if (d && !d->rates.empty()) {
    for (double r : d->rates) t += (t.empty() ? "It offers " : ", ") + num(r / 1000);
    t += " kHz. ";
  }
  if (d && !d->rateSettable) return t + "The computer's sound settings decide its rate, Fortuan can't change it here";
  if (std::atof(fFrame.prefs.text("audio.sampleRate").c_str()) <= 0) return t + "Only matters with a fixed sample rate above; now Fortuan follows the sound card";
  return t + "On: when another program changes the rate, Fortuan sets it back. Off: Fortuan follows the other program";
}

void SoundPage::showVolume(double v) {
  const double shown = v < 0 ? 100 : std::round(v * 100);
  if (fFrame.prefs.number("audio.deviceVolume") == shown) return;
  fShowing = true;
  fFrame.prefs.set("audio.deviceVolume", frame::Json(shown));
  fShowing = false;
}

void SoundPage::setDeviceVolume(double percent) {
  const Device* d = device(outputNow(), true);
  if (!d || !d->volumeSettable || percent < 0) { showVolume(d ? d->volume : -1); return; }
  fHandT = fUi.now();
  // moved by hand: it may get louder than the device has been. The engine glides there and says so when it has arrived
  fArr.engine().send("{\"cmd\":\"volume\",\"value\":" + num(std::clamp(percent / 100, 0.0, 1.0), 3) + ",\"confirm\":true}", nullptr);
}

SoundPage::Volume SoundPage::volume() const {
  const Device* d = device(outputNow(), true);
  const bool bt = d && bluetooth(d->transport, d->name);
  if (d && !bt && d->volumeSettable && d->volume >= 0) return {d->name, d->volume, false, false};
  return {d ? d->name : "No output found", fLevel, true, bt};
}

void SoundPage::setVolume(double v) {
  v = std::clamp(v, 0.0, 1.0);
  if (!volume().own) { setDeviceVolume(v * 100); return; }
  fUi.dropNote("quiet");
  ownLevel(v, 0.05);
}

void SoundPage::hush(bool on) {
  fHush = on;
  fArr.engine().outLevel(on ? 0 : fLevel, on ? 0 : 1.5, 0);
}

void SoundPage::ownLevel(double v, double sec) {
  fLevel = v;
  fLow = v < 0.995;  // Settings > Audio offers the normal level again
  if (!fLow) fQuiet = false;
  if (!fHush) fArr.engine().outLevel(std::clamp(v, 0.0, 1.0), sec);
  if (volume().bluetooth) keepLevel(outputNow(), v);
}

// one line per output: its level, a space, its uid
double SoundPage::listenLevel() const { return levelIn(fFrame.prefs.text("state.audio.listenLevel"), outputNow()); }

void SoundPage::keepListenLevel(bool on) {
  const std::string uid = outputNow();
  if (uid.empty() || !device(uid, true)) return;
  fFrame.prefs.set("state.audio.listenLevel", frame::Json(levelsWith(fFrame.prefs.text("state.audio.listenLevel"), uid, on ? volume().v : -1)));
  if (onVolume) onVolume();
}

void SoundPage::toListenLevel() {
  const double v = listenLevel();
  if (v < 0) return;
  if (!volume().own) { setVolume(v); return; }
  fUi.dropNote("quiet");
  ownLevel(v, 0.4);
  if (onVolume) onVolume();
}

// one line per Bluetooth output: its level, a space, its uid
double SoundPage::keptLevel(const std::string& uid) const {
  const Device* d = device(uid, true);
  if (uid.empty() || !d || !bluetooth(d->transport, d->name)) return 1;
  const double v = levelIn(fFrame.prefs.text("state.audio.levels"), uid);
  return v < 0 ? 1 : v;
}

void SoundPage::keepLevel(const std::string& uid, double v) {
  if (uid.empty()) return;
  fFrame.prefs.set("state.audio.levels", frame::Json(levelsWith(fFrame.prefs.text("state.audio.levels"), uid, v < 0.995 ? v : -1)));
}

// Only for the output that the computer's keys would move as well: with another one chosen in Fortuan they stay the computer's
bool SoundPage::keysWanted() const {
  const Device* d = device(outputNow(), true);
  return d && d->defOut && bluetooth(d->transport, d->name) && fFrame.prefs.flag("audio.volumeKeys");
}

// 16 steps as the computer's own, on a curve that sounds even; `fine` a quarter of one. Louder than Fortuan's full level is
// the speaker's own volume: the computer gets that key.
bool SoundPage::volumeKey(int dir, bool fine) {
  if (!keysWanted() || dir == 0 || (dir > 0 && fLevel >= 0.995)) return false;
  const double n = fine ? 64 : 16;
  const double pos = std::clamp((std::round(std::cbrt(fLevel) * n) + (dir > 0 ? 1 : -1)) / n, 0.0, 1.0);
  setVolume(pos * pos * pos);
  const double shown = fLevel * 100;
  fUi.notify("level", "Fortuan's volume: " + (shown > 0 && shown < 1 ? std::string("under 1") : num(shown, 0)) + " %", 0, {}, 1.5);
  if (onVolume) onVolume();
  return true;
}

void SoundPage::offerKeys() {
  if (fKeysOffered || !keysWanted() || fUi.now() - fHandT < 3 || !askKeys || !keysAllowed || keysAllowed()) return;
  fKeysOffered = true;
  fUi.notify("keys", "Volume keys without gaps on Bluetooth: allow Fortuan under Accessibility", 0,
             {{"Allow", [this] { askKeys(); }}, {"Don't use keys", [this] { fFrame.prefs.set("audio.volumeKeys", frame::Json(false)); }}}, 20);
}

std::string SoundPage::volumeText() const {
  const Device* d = device(outputNow(), true);
  if (!d) return "No output found";
  if (!d->volumeSettable) return d->name + " has a fixed level: the computer can't change it. Use the knob on the device";
  if (bluetooth(d->transport, d->name)) return "Moves volume of " + d->name + " itself. On Bluetooth each change can drop a bit of sound. The Mixer's speaker button moves only Fortuan's level";
  return "Moves volume of " + d->name + " itself, not the mix";
}

std::string SoundPage::bitCheck(std::string* why) const {
  const Device* d = device(outputNow(), true);
  std::string no, fine;
  auto row = [&](bool ok, const std::string& t) { std::string& s = ok ? fine : no; s += (s.empty() ? "" : " ") + t; };
  const bool on = fFrame.prefs.flag("audio.bitPerfect");
  row(on, on ? "Nothing is changed after master." : "Bit-perfect is off, so headroom and limiter are active (switch it on under Listening).");
  const double m = fArr.song() ? fArr.song()->masterDb : 0;
  row(std::fabs(m) < 0.005, std::fabs(m) < 0.005 ? "Master fader is at 0 dB." : "Master fader is at " + num(m) + " dB, set it to 0.");
  if (fNow.open && fNow.ups > 1) row(false, "Upsampling is on: sound card gets " + num(fNow.cardRate / 1000) + " kHz made from the song's " + num(fNow.rate / 1000) + " kHz (switch it off under Sound card).");
  else if (fNow.open && fNow.rate > 0) {
    const bool same = fNow.songRate <= 0 || std::fabs(fNow.rate - fNow.songRate) < 0.5;
    row(same, same ? "Song and sound card both run at " + num(fNow.rate / 1000) + " kHz" + (d && !d->wire.empty() ? " (" + d->wire + ")." : ".") : "Sound card runs at " + num(fNow.rate / 1000) + " kHz, the song at " + num(fNow.songRate / 1000) + ".");
  }
  if (d && d->volume >= 0) row(d->volume >= 0.995, d->volume >= 0.995 ? "Its volume is at 100 %." : "Its volume is at " + num(d->volume * 100, 0) + " %, which many converters apply before they convert.");
  else if (d) row(true, "Its level is fixed.");
  if (fLow) row(false, "Fortuan's own level is at " + num(fLevel * 100, 0) + " %.");
  if (why) *why = no + (no.empty() || fine.empty() ? "" : " ") + fine + (direct().state >= 2 ? " No other program is mixed in." : " Sounds of other programs are mixed in by the computer.") + (direct().state == 2 ? " The system turns the sound into whole numbers." : "");
  return !fNow.open ? "Nothing plays" : no.empty() ? "Yes, as far as Fortuan can check" : "No";
}

}  // namespace fn
