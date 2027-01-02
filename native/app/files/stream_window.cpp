// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: "Hear as Stream" beside Export (Roast Room). The song is rendered as Export would write it (its loudness
// target and limiter), put through a streaming service's squeezing (stream_codec.h) and played: your file, the stream and
// what is lost, switched at the same place. The render is a temporary file of its own; the export is never written.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <thread>

#include "arrange/arrange.h"
#include "core/ui/widgets.h"
#include "core/ui/win_tab.h"
#include "files/files.h"
#include "files/stream_codec.h"
#include "frame/frame.h"
#include "song/engine.h"
#include "song/song.h"

namespace fn::files {

namespace fs = std::filesystem;
using ui::Button;
using ui::Label;
using ui::View;

namespace {

class StreamPanel : public ui::Box {
 public:
  StreamPanel(song::Song& s, song::Engine& e, ExportSettings es, double cursor, std::string work)
      : Box(Box::Panel2, 8, true), fSong(s), fEngine(e), fEs(std::move(es)), fCursor(cursor), fWork(std::move(work)) {
    width(520).padding(14).gap(8);
    outset = 14;
    View* top = add<View>();
    top->row().alignItems(1).gap(8);
    ui::addWinTab(this, top, "Hear as stream", [this] { shut(); });
    // the services, then what is heard. Every row keeps its place whatever it says
    View* kinds = add<View>();
    kinds->row().gap(6);
    for (size_t i = 0; i < streamKinds().size(); ++i) {
      fKind[i] = kinds->add<Button>(streamKinds()[i].name, [this, i] { pick((int)i); });
      fKind[i]->grow();
    }
    fWhat = add<Label>("", 1, Label::Lab);
    View* ears = add<View>();
    ears->row().gap(6);
    static const char* kEars[3] = {"Your file", "Stream", "Only what is lost"};
    for (int i = 0; i < 3; ++i) {
      fEar[i] = ears->add<Button>(kEars[i], [this, i] { hear(i); });
      fEar[i]->grow();
    }
    fSays = add<Label>("", 2, Label::Ink);
    fSays->lines(4);
    fSays->height(72);
    View* row = add<View>();
    row->row().alignItems(1).gap(8);
    row->add<Label>("Space plays and stops, 1 2 3 switch", 1, Label::Mut);
    row->add<View>()->grow();
    fPlay = row->add<Button>("Play", [this] { toggle(); });
    fPlay->width(80);
    fPlay->setOn(true);
    mark();
  }
  ~StreamPanel() override {
    fStop = true;
    if (fThread.joinable()) fThread.join();
    if (fAt >= 0) fEngine.previewStop();
    fEx.reset();
    std::error_code ec;
    fs::remove_all(fs::u8path(fWork), ec);
  }
  void begin() {
    fEx = std::make_unique<Exporter>(fSong, fEngine, fWork);
    ExportSettings es = fEs;
    es.format = Format::Wav;
    es.bits = 32;
    es.dither = "off";
    es.mix = true;
    es.stems = es.report = es.midi = es.songTags = false;
    std::error_code ec;
    fs::create_directories(fs::u8path(fWork), ec);
    std::string err;
    fFile = fWork + "/as-exported.wav";
    if (!fEx->start(es, fFile, fCursor, err)) { fEx.reset(); fSays->setText("Could not start: " + err); return; }
    fState = Rendering;
    fSays->setText("Rendering your song…");
    animate();
  }
  bool tick(double now) override {
    if (fState == Rendering) {
      fEx->poll();
      if (fEx->busy()) { say("Rendering your song… " + std::to_string((int)(fEx->progress() * 100)) + " %"); return true; }
      if (!fEx->ok()) { fSays->setText(fEx->summary()); fState = Idle; return false; }
      squeeze();
    }
    if (fState == Squeezing) {
      if (!fDone.load()) return true;
      fThread.join();
      fState = Idle;
      if (!fErr.empty()) { fSays->setText(fErr); return false; }
      show();
    }
    if (fAt >= 0 && now - fSince + fAt > fSeconds) { fAt = -1; fPlay->setText("Play"); }  // it ran out
    return fAt >= 0;
  }
  bool key(const KeyEvent& e) override {
    if (e.key == Key::Escape) { shut(); return true; }
    if (e.key == Key::Space) { toggle(); return true; }
    if (e.key == Key::Num1 || e.key == Key::Num2 || e.key == Key::Num3) { hear(e.key == Key::Num1 ? 0 : e.key == Key::Num2 ? 1 : 2); return true; }
    return false;
  }
  std::string describe() const override { return "Hear as stream"; }

 private:
  using Buf = std::shared_ptr<const std::vector<float>>;
  enum State { Idle, Rendering, Squeezing };
  void shut() { if (window()) window()->closeLayer(this); }
  void say(const std::string& s) { if (fSays->text() != s) fSays->setText(s); }
  void mark() {
    for (size_t i = 0; i < streamKinds().size(); ++i) fKind[i]->setOn((int)i == fK);
    for (int i = 0; i < 3; ++i) fEar[i]->setOn(i == fWhich);
    fWhat->setText(streamKinds()[(size_t)fK].what);
  }
  void pick(int i) {
    if (fState != Idle || i == fK) return;
    fK = i;
    mark();
    if (fPcm) { stop(); squeeze(); animate(); }
  }
  // the rendered song through the picked service, on a thread of its own (joined by the next tick or the destructor)
  void squeeze() {
    if (!fPcm) {
      auto p = std::make_shared<Pcm>();
      std::string err;
      const bool ok = readAudio(fFile, *p, err);
      std::error_code ec;
      fs::remove(fs::u8path(fFile), ec);
      if (!ok) { fSays->setText(err); fState = Idle; return; }
      fPcm = std::move(p);
    }
    for (Buf& b : fL) b.reset();
    for (Buf& b : fR) b.reset();
    fSays->setText(std::string("Squeezing it like ") + streamKinds()[(size_t)fK].name + "…");
    fState = Squeezing;
    fDone = false;
    fErr.clear();
    if (fThread.joinable()) fThread.join();
    fThread = std::thread([this, pcm = fPcm, kind = streamKinds()[(size_t)fK]] {
      std::string err;
      if (!streamSound(*pcm, kind, fGot, err, [this](double) { return !fStop.load(); })) fErr = err;
      fDone = true;
    });
  }
  void show() {
    const Pcm* three[3] = {&fGot.yours, &fGot.stream, &fGot.lost};
    for (int i = 0; i < 3; ++i) {
      fL[i] = std::make_shared<std::vector<float>>(three[i]->L);
      fR[i] = three[i]->R.empty() ? nullptr : std::make_shared<std::vector<float>>(three[i]->R);
    }
    fRate = fGot.yours.sr;
    fSeconds = (double)fGot.yours.frames() / fRate;
    char b[400];
    std::string over = "No new peaks over 0.";
    if (fGot.newPeaks) {
      std::snprintf(b, sizeof b, "%d new %s over 0 (highest %+.1f dB). A lower ceiling in Export stops them.", fGot.newPeaks, fGot.newPeaks == 1 ? "peak" : "peaks", fGot.after.truePeak);
      over = b;
    }
    if (fGot.turnedDown < -0.05) std::snprintf(b, sizeof b, "%s\nIt is turned down %.1f dB to -14 LUFS; you hear it like that.", over.c_str(), -fGot.turnedDown);
    else std::snprintf(b, sizeof b, "%s\nIt plays at the level of your file (%.1f LUFS).", over.c_str(), fGot.after.integrated);
    fSays->setText(b);
    fGot = Streamed{{}, {}, {}, fGot.before, fGot.after, fGot.newPeaks, fGot.turnedDown};  // the buffers hold the sound now
  }
  double place() const { return fAt < 0 ? fHeld : fAt + (window()->now() - fSince); }
  void start(double at) {
    if (!fL[fWhich]) return;
    fEngine.previewStop();
    // all three at the same level: the service's turning down, never a gain for one of them alone
    fEngine.previewFrom(fL[fWhich], fR[fWhich], fRate, at, (float)std::pow(10, fGot.turnedDown / 20));
    fAt = at;
    fSince = window()->now();
    fPlay->setText("Stop");
    animate();
  }
  void stop() {
    if (fAt >= 0) { fHeld = place(); fEngine.previewStop(); }
    fAt = -1;
    fPlay->setText("Play");
  }
  void toggle() {
    if (fAt >= 0) stop();
    else start(fHeld < fSeconds - 0.1 ? fHeld : 0);
  }
  void hear(int i) {
    const bool on = fAt >= 0;
    const double at = on ? place() : fHeld;
    fWhich = i;
    mark();
    if (on) start(at);
  }

  song::Song& fSong;
  song::Engine& fEngine;
  ExportSettings fEs;
  double fCursor;
  std::string fWork, fFile, fErr;
  std::unique_ptr<Exporter> fEx;
  std::shared_ptr<const Pcm> fPcm;  // the rendered song
  Streamed fGot;
  Buf fL[3], fR[3];
  std::thread fThread;
  std::atomic<bool> fDone{false}, fStop{false};
  State fState = Idle;
  int fK = 0, fWhich = 1;
  double fRate = 48000, fSeconds = 0, fAt = -1, fSince = 0, fHeld = 0;
  Button* fKind[3] = {};
  Button* fEar[3] = {};
  Button* fPlay = nullptr;
  Label *fWhat = nullptr, *fSays = nullptr;
};

}  // namespace

std::unique_ptr<ui::View> makeStreamPanel(song::Song& s, song::Engine& e, const ExportSettings& es, double cursor, const std::string& work, std::function<void()>& begin) {
  auto p = std::make_unique<StreamPanel>(s, e, es, cursor, work);
  StreamPanel* raw = p.get();
  begin = [raw] { raw->begin(); };
  return p;
}

}  // namespace fn::files
