// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the marquee (arrange/range_box.h, arrange/marquee_draw.cpp), driven with real pointer and key events, no sound.
//   fortuan_native_marquee_test --out DIR [--song FILE]   (exit code 0 = every check passed; PNGs in DIR)
// Its handles on sound, notes and curves, the tooltip, the lasso, phrases, hits, Space, the strip for all tracks.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <tuple>

#include "arrange/range_box.h"
#include "arrange/lane_hand.h"
#include "core/app_core.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"
#include "platform/fontmgr.h"
#include "song/shape.h"

namespace fs = std::filesystem;
using namespace fn;
using song::Pt;

namespace {
int gFails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++gFails;
}
std::string n2(double v) { char t[32]; std::snprintf(t, sizeof t, "%.3f", v); return t; }
struct TestHost : Host {
  std::string dir;
  sk_sp<SkFontMgr> fm = makeSystemFontMgr();
  void requestFrame() override {}
  void setClipboardText(const std::string&) override {}
  std::string clipboardText() override { return {}; }
  void openFileDialog(std::function<void(std::vector<std::string>)> done) override { done({}); }
  void toggleFullScreen() override {}
  void minimize() override {}
  void quit() override {}
  std::string settingsDir() override { return dir; }
  sk_sp<SkFontMgr> fontMgr() override { return fm; }
  std::string backendName() override { return "CPU raster"; }
  double displayHz() override { return 60; }
};
}  // namespace

int main(int argc, char** argv) {
  std::string out = "marquee-out", songPath = std::string(FN_REPO_DIR) + "/tools/test-songs/Fractals_remake.audiolab";
  for (int i = 1; i + 1 < argc; i += 2) {
    std::string a = argv[i];
    if (a == "--out") out = argv[i + 1];
    else if (a == "--song") songPath = argv[i + 1];
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  fs::create_directories(out + "/state");
  for (auto& e : fs::directory_iterator(out + "/state")) fs::remove_all(e.path());
  TestHost host;
  host.dir = out + "/state";
  const int W = 1440, H = 900;
  AppCore app(host, 0, false);
  auto surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W, H, SkColorSpace::MakeSRGB()));
  double now = 0;
  auto frame = [&] {
    now += 1 / 60.0;
    if (!app.needsFrame(now)) return;
    app.draw(surf->getCanvas(), W, H, 1, now);
    app.frameDone({1, -1, 16});
  };
  auto settle = [&](double s) { for (double t = 0; t < s; t += 1 / 60.0) frame(); };
  auto shot = [&](const std::string& name) {
    app.draw(surf->getCanvas(), W, H, 1, now, true);
    SkPixmap pm;
    surf->peekPixels(&pm);
    SkFILEWStream f((out + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  };
  settle(0.2);
  check(app.openSong(songPath), "the song opens");
  ui::ArrangeScreen* A = app.arrangement();
  settle(0.5);
  song::Song* S = A->song();
  // three tracks of our own, far behind the song: a recording with hits, notes, and a curve on each
  auto& run = app.frame().cmds;
  const std::string mid = "ubtuq6r6";  // the song's Pad, emptied
  { std::vector<std::string> ids; for (const song::Clip& c : S->tracks[(size_t)S->trackIndex(mid)].clips) ids.push_back(c.id); S->deleteClips(ids); }
  A->selectTrack(S->trackIndex(mid));
  run.run("track.newAudio"); settle(0.1); S = A->song();
  const std::string aid = S->tracks[(size_t)A->selTrack].id;
  check(aid != mid && S->trackIndex(aid) >= 0 && S->trackIndex(mid) >= 0, "an audio and an instrument track");
  const double O = 800, bps = S->tempo.bpmAt(O) / 60;
  auto at = [&] { return S->trackIndex(aid); };
  auto mt = [&] { return S->trackIndex(mid); };
  const double sr = 48000, H1 = 0.137, H2 = 1.31;  // two sounds with silence between them, off every line of the grid
  std::vector<float> L((size_t)(sr * 4), 0.f);
  for (double h : {H1, H1 + 0.4, H2, H2 + 0.35}) for (int i = 0; i < 9600; ++i) L[(size_t)(h * sr) + (size_t)i] = 0.8f * float(std::sin(i * 0.05) * std::exp(-i / 2400.0));
  std::string err;
  const std::string buf = S->addRecording(L, L, sr, err);
  const std::string clip = S->addAudioClip(at(), buf, O, "Hits");
  std::string midi = S->addMidiClip(mt(), O, 16);
  auto notes = [&](std::vector<std::array<double, 4>> v) {
    std::vector<song::Song::ENote> n;
    for (auto& q : v) { song::Song::ENote e; e.s = q[0]; e.l = q[1]; e.p = (int)q[2]; e.v = q[3]; n.push_back(e); }
    S->setClipNotes(midi, n, false, "test");
    A->edited(true);
    frame();
  };
  const std::vector<std::array<double, 4>> tune = {{0, 1, 60, 0.5}, {1, 1, 64, 0.5}, {2, 1, 67, 0.5}, {6, 1, 72, 0.5}, {7, 1, 60, 0.5}};
  notes(tune);
  const std::string pa = "t:" + aid + ":vol", pm = "t:" + mid + ":vol", ka = "p:" + pa, km = "p:" + pm;
  auto set = [&](int t, const std::string& k, std::vector<std::pair<double, double>> v) {
    std::vector<Pt> p;
    for (auto& q : v) { Pt d; d.b = O + q.first; d.v = q.second; p.push_back(d); }
    S->setPoints(t, k, "", p, false, "test");
    A->autoChanged();
    frame();
  };
  S->showLane(at(), ka, true);
  S->showLane(mt(), km, true);
  const std::vector<std::pair<double, double>> hill = {{0, 0.3}, {4, 0.3}, {6, 0.6}, {8, 0.3}, {16, 0.3}};
  auto fresh = [&] {
    A->setRange({});
    std::vector<std::string> ids;
    for (const song::Clip& c : S->tracks[(size_t)mt()].clips) ids.push_back(c.id);
    S->deleteClips(ids);
    midi = S->addMidiClip(mt(), O, 16);
    A->edited(true);
    set(at(), ka, hill);
    set(mt(), km, hill);
    notes(tune);
    frame();
  };
  A->snap = "1/4";
  A->view().ppb = 40; A->view().x0 = O - 2; A->view().laneH = 60;
  A->edited(true);
  settle(0.3);
  A->view().y0 = std::max(0.f, A->rowTop(std::min(at(), mt())) - 60);
  A->viewChanged();
  settle(0.3);
  const SkRect tw = A->timeline()->winRect();
  ui::RangeBox& box = *A->box();
  auto X = [&](double b) { return tw.left() + float((O + b - A->view().x0) * A->view().ppb); };
  auto rowY = [&](int t) { return tw.top() + A->rowTop(t) - A->view().y0; };
  auto laneOf = [&](int t, const std::string& k) { for (size_t i = 0; i < S->tracks[(size_t)t].lanes.size(); ++i) if (S->tracks[(size_t)t].lanes[i].key == k) return (int)i; return -1; };
  auto Y = [&](int t, const std::string& k, double v) { return tw.top() + ui::LaneHand::yOf(v, A->laneTop(t, laneOf(t, k)) - A->view().y0, A->view().laneH, true); };
  auto move = [&](float x, float y, int b = 0, uint32_t m = 0) { app.pointer({PointerEvent::Move, x, y, b, 1, m}); frame(); };
  auto press = [&](float x, float y, int b = 0, uint32_t m = 0, int clicks = 1) { app.pointer({PointerEvent::Move, x, y, 0, 1, m}); app.pointer({PointerEvent::Down, x, y, b, clicks, m}); };
  auto release = [&](float x, float y, int b = 0, uint32_t m = 0) { app.pointer({PointerEvent::Up, x, y, b, 1, m}); frame(); };
  auto drag = [&](float x0, float y0, float x1, float y1, int b = 0, uint32_t m = 0) {
    press(x0, y0, b, m);
    for (int i = 1; i <= 8; ++i) move(x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8, b, m);
    release(x1, y1, b, m);
  };
  auto click = [&](float x, float y, int b = 0, uint32_t m = 0, int clicks = 1) { press(x, y, b, m, clicks); release(x, y, b, m); };
  auto key1 = [&](Key k, uint32_t m = 0) { KeyEvent e; e.key = k; e.mods = m; e.down = true; app.key(e); e.down = false; app.key(e); frame(); };
  auto keyDown = [&](Key k, bool down, uint32_t m = 0) { KeyEvent e; e.key = k; e.mods = m; e.down = down; app.key(e); };
  auto steps = [&] { return S->history().undoSteps().size(); };
  auto about = [](double a, double b, double t = 0.02) { return std::fabs(a - b) <= t; };
  auto val = [&](const std::string& pid, double b) { auto it = S->pauto.find(pid); return it == S->pauto.end() ? -1 : song::ptsAt(it->second, O + b, -1); };
  auto tuneNow = [&] {
    std::vector<std::array<double, 4>> r;
    for (const song::Clip& c : S->tracks[(size_t)mt()].clips) for (const auto& n : S->clipNotes(c.id)) if (n.s >= c.off - 1e-6 && n.s < c.off + c.len) r.push_back({c.start + n.s - c.off - O, n.l, (double)n.p, n.v});
    std::sort(r.begin(), r.end());
    return r;
  };
  auto say = [&](const std::vector<std::array<double, 4>>& n) { std::string s; for (auto& q : n) s += "(" + n2(q[0]) + " " + n2(q[1]) + " " + n2(q[2]) + " " + n2(q[3]) + ") "; return s; };
  auto R = [&] { SkRect r = box.at(); r.offset(tw.left(), tw.top()); return r; };          // the box with the handles
  auto M = [&] { SkRect r = A->rangeRect(); r.offset(tw.left(), tw.top()); return r; };    // the whole marquee
  const std::string rowA = aid + "|", rowM = mid + "|", laneA = aid + "|" + ka, laneM = mid + "|" + km;
  auto around = [&](double a, double b, const std::string& top, const std::string& bottom) { A->setRange({O + a, O + b, top, bottom}); frame(); };
  A->focus();

  // ================================================================ drawing
  fresh();
  A->setTool(ui::ArrangeScreen::Tool::Marquee);
  drag(X(1), rowY(mt()) + 30, X(3), rowY(mt()) + 34);
  check(A->range.on() && about(A->range.a, O + 1, 1e-6) && about(A->range.b, O + 3, 1e-6), "the Marquee tool draws on the grid");
  settle(0.2);
  shot("marquee");
  check(!box.tip()->hidden() && !box.tip()->length->focused(), "its numbers stand under it, the keyboard stays with the song: " + box.tip()->text());
  check(box.shown(), "and its handles are there at once");
  A->setRange({});
  press(X(1), rowY(mt()) + 30);
  move(X(2), rowY(mt()) + 30); move(X(3), rowY(mt()) + 30);
  check(A->ownsSpace(), "Space belongs to the hand while it draws");
  keyDown(Key::Space, true);
  move(X(4), rowY(mt()) + 30); move(X(5), rowY(mt()) + 30);
  check(about(A->range.a, O + 3, 1e-6) && about(A->range.b, O + 5, 1e-6), "Space held: it moves as it is " + n2(A->range.a - O) + " " + n2(A->range.b - O));
  keyDown(Key::Space, false);
  move(X(6), rowY(mt()) + 30);
  check(about(A->range.a, O + 3, 1e-6) && about(A->range.b, O + 6, 1e-6), "let go: it grows again");
  release(X(6), rowY(mt()) + 30);
  check(!A->playing() && !A->ownsSpace(), "and the song did not start");
  // an edge finds a hit
  A->setRange({});
  const double hit = H2 * bps;
  drag(X(0.5), rowY(at()) + 40, X(hit) + 3, rowY(at()) + 44);
  check(about(A->range.b, O + hit, 0.02) && std::fabs(A->range.b - O - std::round(hit * 4) / 4) > 0.01, "its end sits on the hit at " + n2(hit) + ": " + n2(A->range.b - O));
  A->setRange({});
  drag(X(0.5), rowY(at()) + 40, X(hit) + 3, rowY(at()) + 44, 0, kAlt);
  check(about(A->range.b, O + hit + 3 / 40.0, 0.002), "Option: exactly where the pointer is");
  // phrases
  A->setRange({});
  click(X((H1 + 0.45) * bps), rowY(at()) + 40, 0, 0, 2);
  check(A->range.on() && about(A->range.a, O + H1 * bps, 0.05) && A->range.b < O + H2 * bps - 0.2 && A->range.b > O + (H1 + 0.4) * bps, "a double-click takes the sound up to the silence " + n2(A->range.a - O) + " " + n2(A->range.b - O));
  A->setRange({});
  click(X(1.5), rowY(mt()) + 40, 0, 0, 2);
  check(A->range.on() && about(A->range.a, O, 1e-6) && about(A->range.b, O + 3, 1e-6), "in notes: one melody " + n2(A->range.a - O) + " " + n2(A->range.b - O));
  A->setRange({});
  click(X(5), Y(mt(), km, 0.4), 0, 0, 2);
  check(A->range.on() && about(A->range.a, O + 4, 1e-3) && about(A->range.b, O + 8, 1e-3) && A->range.top == laneM, "on a curve: one hump " + n2(A->range.a - O) + " " + n2(A->range.b - O));
  shot("phrase");
  // all tracks
  A->setRange({});
  drag(X(1), tw.top() + 3, X(3), tw.top() + 3);
  check(A->range.on() && (int)A->rangeRows().size() >= (int)S->tracks.size() / 2 && A->range.top.rfind(S->tracks[0].id, 0) == 0, "the strip along the top takes all tracks");
  shot("all-tracks");

  // ================================================================ the handles on several rows
  A->setTool(ui::ArrangeScreen::Tool::Pointer);
  fresh();
  around(0, 8, rowM, laneM);
  check(!box.shown(), "one that was not drawn by hand has none yet");
  key1(Key::T, kPrimary);
  check(box.on() && box.shown() && S->trackIndex(mid) >= 0, "Cmd+T brings the handles");
  const size_t many = S->tracks.size();
  // the Mac's menu bar takes Cmd+T before the app sees it: the same key, the same handles. A click on the entry makes a track
  Command audio = Command::None;
  for (const MenuItem& it : AppCore::menuItems(AppCore::menus())) if (const char* id = AppCore::menuCommand(it.cmd); id && std::string(id) == "track.newAudio") audio = it.cmd;
  check(audio != Command::None, "New audio track is in the menu bar");
  app.command(audio, true); frame();
  check(!box.on() && S->tracks.size() == many, "Cmd+T by the menu bar: the handles go");
  app.command(audio, true); frame();
  check(box.on() && S->tracks.size() == many, "and come again, no track is made");
  box.tip()->length->focus(); frame();
  key1(Key::T, kPrimary);
  check(!box.on() && S->tracks.size() == many, "the same while the numbers have the keyboard");
  box.setOn(true);
  A->focus();
  app.command(audio); frame();
  S = A->song();
  check(S->tracks.size() == many + 1, "a click on the menu entry makes a track");
  A->undo(); frame();
  S = A->song();
  key1(Key::A, kPrimary | kShift);
  S = A->song();
  check(S->tracks.size() == many + 1, "and so does its second key");
  A->undo(); frame();
  S = A->song();
  fresh(); around(0, 8, rowM, laneM); box.setOn(true); frame();
  settle(0.2);
  shot("handles");
  size_t n = steps();
  drag(R().right(), R().centerY(), X(16), R().centerY());
  auto t = tuneNow();
  check(about(A->range.b, O + 16, 0.01) && t.size() == 5 && about(t[1][0], 2) && about(t[1][1], 2) && about(t[3][0], 12) && about(val(pm, 12), 0.6) && steps() == n + 1, "the right side to twice the length: notes and curve " + say(t));
  A->undo(); frame();
  t = tuneNow();
  check(t.size() == 5 && about(t[1][0], 1, 1e-6) && about(val(pm, 6), 0.6), "one undo brings it back " + say(t));
  // up, down
  fresh(); around(0, 8, rowM, laneM); box.setOn(true); frame();
  const float h = R().height();
  drag(X(4), R().top(), X(4), R().top() - h * 0.5f);
  t = tuneNow();
  check(t.size() == 5 && about(t[0][3], 0.75) && about(val(pm, 6), 0.75) && about(val(pm, 4.01), 0.3), "the top up: harder notes, a higher hill " + say(t) + n2(val(pm, 6)));
  // Cmd: slants
  fresh(); around(0, 8, rowM, laneM); box.setOn(true); frame();
  drag(R().right(), R().centerY(), R().right(), R().centerY() - h * 0.4f, 0, kPrimary);
  t = tuneNow();
  check(t.size() == 5 && t[0][3] < 0.45 && t[4][3] > 0.6, "Cmd on a side: one end up, the other down " + say(t));
  check(val(pm, 7.9) > val(pm, 0.1) + 0.1, "the curve too " + n2(val(pm, 0.1)) + " " + n2(val(pm, 7.9)));
  fresh(); around(0, 8, rowM, laneM); box.setOn(true); frame();
  drag(X(4), R().top(), X(5), R().top(), 0, kPrimary);
  settle(0.1);
  shot("slant-top");
  t = tuneNow();
  { double hi = -9, lo = -9; for (auto& q : t) { if (q[2] == 72) hi = q[0]; if (q[2] == 60 && q[0] < 4) lo = q[0]; }
    check(hi > 6.3 && hi <= 7.05 && lo > 0.2 && lo < hi - 6 + 0.01, "Cmd on the top: high notes come later than low ones " + say(t)); }
  // squeeze, bend, rubber time, backwards, upside down
  fresh(); around(0, 8, laneA, laneA);
  check(box.shown(), "one curve always has its handles");
  auto around1 = [&] { fresh(); around(0, 16, laneA, laneA); SkRect r = A->timeline()->hand().boxRect(); r.offset(tw.left(), tw.top()); return r; };
  SkRect q = around1();
  drag(q.right(), q.top(), q.right(), q.top() + q.height() * 0.4f, 0, kPrimary);
  check(val(pa, 6) < 0.6 && val(pa, 0.01) > 0.28, "Cmd on a corner squeezes that end " + n2(val(pa, 6)));
  q = around1();
  set(at(), ka, {{0, 0.5}, {16, 0.5}});
  around(0, 16, laneA, laneA);
  q = A->timeline()->hand().boxRect(); q.offset(tw.left(), tw.top());
  drag(q.centerX(), q.centerY(), q.centerX(), q.centerY() - 20);
  check(val(pa, 8) > 0.6 && about(val(pa, 0.01), 0.5) && about(val(pa, 15.99), 0.5), "the dot in the middle up: a bend " + n2(val(pa, 0.01)) + " " + n2(val(pa, 8)) + " " + n2(val(pa, 15.99)));
  shot("bend");
  q = around1();
  drag(q.centerX(), q.centerY(), q.centerX() + q.width() * 0.2f, q.centerY());
  check(val(pa, 6) < 0.4 && val(pa, 9.65) > 0.57, "sideways: its middle comes later " + n2(val(pa, 6)) + " " + n2(val(pa, 9.65)));
  fresh(); around(0, 8, rowM, laneM);
  check(box.turnTime(), "backwards");
  t = tuneNow();
  check(t.size() == 5 && t[0][2] == 60 && about(t[0][0], 0) && about(t[1][0], 1) && t[1][2] == 72 && about(val(pm, 2), 0.6), "backwards " + say(t));
  check(box.turnTime() && about(tuneNow()[1][0], 1, 1e-3) && tuneNow()[1][2] == 64, "twice = as it was");
  check(box.turnOver(), "upside down");
  t = tuneNow();
  check(t[0][2] == 72 && t[3][2] == 60 && about(val(pm, 6), 0.3) && about(val(pm, 1), 0.6), "upside down " + say(t));
  // the inside, up: curves alone move as they are, on several tracks at once
  fresh(); around(4, 8, laneA, laneA);
  drag(X(5), Y(at(), ka, 0.35), X(5), Y(at(), ka, 0.35) - 13);
  check(val(pa, 6) > 0.75 && about(val(pa, 7.99), 0.3 + (val(pa, 6) - 0.6), 0.03) && about(val(pa, 2), 0.3), "a curve pulled up inside moves as it is " + n2(val(pa, 6)));
  // soft edges, room, fill
  fresh(); around(0, 16, laneA, laneA);
  box.setStrength(2); box.setSoft(0.25);
  check(val(pa, 6) > 0.7 && about(val(pa, 0.1), 0.3, 0.03), "soft edges");
  fresh(); around(0, 4, rowM, laneM);
  box.setRoom(true);
  box.setLength(2);
  t = tuneNow();
  check(t.size() == 5 && about(t[3][0], 10) && about(val(pm, 10), 0.6), "make room: what comes after moves along " + say(t));
  box.setRoom(false);
  fresh(); around(0, 4, rowM, laneM); box.setOn(true); frame();
  box.repeats = true;
  drag(R().right(), R().centerY(), X(12), R().centerY());
  box.repeats = false;
  t = tuneNow();
  check(t.size() == 9 && about(t[3][0], 4) && about(t[6][0], 8) && t[3][2] == 60, "a side that repeats " + say(t));
  // copy and change again
  fresh(); set(mt(), km, {{0, 0.2}, {16, 0.2}}); around(0, 2, rowM, laneM); box.setOn(true); frame();
  box.setStrength(0.5);
  n = steps();
  key1(Key::D, kAlt);
  t = tuneNow();
  check(t.size() >= 4 && about(t[2][0], 2) && about(t[2][3], 0.125, 0.01) && about(A->range.a, O + 2, 1e-6) && steps() == n + 1, "Option+D: a copy, once more as soft " + say(t));
  // a recording
  fresh(); around(0, 4, rowA, rowA); box.setOn(true); frame();
  n = steps();
  drag(X(2), R().bottom(), X(2), R().bottom() - R().height() * 0.5f);
  { bool half = false; for (const song::Clip& c : S->tracks[(size_t)at()].clips) half = half || std::fabs(c.gain - 20 * std::log10(0.5)) < 0.7 || std::fabs(c.gain - 0.5) < 0.05;
    check(half && steps() == n + 1, "a recording gets softer as its box gets lower"); }
  while (steps() > n) A->undo();
  check(box.turnTime() && std::any_of(S->tracks[(size_t)at()].clips.begin(), S->tracks[(size_t)at()].clips.end(), [](const song::Clip& c) { return c.rev; }), "and plays backwards");
  A->undo(); frame();
  // the tooltip
  fresh(); around(0, 4, rowM, laneM);
  settle(0.1);
  SkRect tip = box.tip()->length->winRect();
  move(tip.centerX(), tip.centerY()); settle(0.2);
  check(!box.tip()->length->focused(), "the pointer over the numbers does not take the keyboard");
  check(box.tip()->winRect().left() >= box.winRect().left() && box.tip()->winRect().right() <= box.winRect().right(), "all of them are in sight, none under the headers");
  n = steps();
  drag(tip.centerX(), tip.centerY(), tip.centerX() + 50, tip.centerY());
  check(about(A->range.b, O + 6, 1e-3) && steps() == n + 1 && !box.tip()->length->focused(), "a number pulled 50 points: 150 % " + box.tip()->text() + " " + n2(A->range.b - O) + " " + std::to_string(steps() - n) + " " + n2(box.shape().length()));
  A->undo(); around(0, 4, rowM, laneM); settle(0.1);
  tip = box.tip()->strength->winRect();
  drag(tip.centerX(), tip.centerY(), tip.centerX() - 50, tip.centerY());
  t = tuneNow();
  check(about(t[0][3], 0.25) && about(box.shape().strength(), 0.5), "the other one: half as strong " + say(t));
  A->undo(); around(0, 4, rowM, laneM); settle(0.1);
  tip = box.tip()->length->winRect();
  click(tip.centerX(), tip.centerY()); settle(0.1);
  check(box.tip()->length->focused(), "a click: type");
  shot("tip-typing");
  for (char c : {'5', '0'}) app.text({std::string(1, c)});
  key1(Key::Enter);
  t = tuneNow();
  check(about(A->range.b, O + 2, 1e-3) && about(t[1][0], 0.5), "50 typed: half as long " + n2(A->range.b - O) + " " + say(t));
  check(!box.tip()->length->focused(), "and the keyboard is the song's again");
  { SkRect b = box.tip()->back->winRect(); click(b.centerX(), b.centerY()); }
  check(box.shape().back, "the picture buttons work: backwards");
  A->undo(); frame();

  // ================================================================ 26 Dec: the diamonds, the band's ends, one meaning per key
  auto hands = [&](double a, double b, const std::string& top, const std::string& bottom) { fresh(); around(a, b, top, bottom); box.setOn(true); frame(); };
  hands(0, 8, rowM, laneM);
  settle(0.1);
  shot("diamonds");
  check(box.part({R().right() - tw.left(), R().top() - tw.top() + R().height() * 0.25f}) == ui::RangeBox::SlantR, "a green diamond on the side");
  drag(R().right(), R().top() + R().height() * 0.25f, R().right(), R().top() + R().height() * 0.25f - h * 0.4f);
  check(val(pm, 7.9) > val(pm, 0.1) + 0.1, "it slants, without a key " + n2(val(pm, 0.1)) + " " + n2(val(pm, 7.9)));
  hands(0, 8, rowM, laneM);
  drag(R().right(), R().top() + R().height() * 0.75f, R().right(), R().top() + R().height() * 0.75f - R().height() * 0.4f);
  t = tuneNow();
  check(t.size() == 5 && t[4][3] < 0.25 && t[0][3] > 0.45, "an orange one squeezes its end " + say(t));
  hands(0, 8, rowM, laneM);
  drag(R().right(), R().top() + R().height() * 0.75f, R().right(), R().top() + R().height() * 0.75f - R().height() * 0.25f, 0, kAlt);
  t = tuneNow();
  check(t.size() == 5 && about(t[0][3], 0.25, 0.04) && about(t[4][3], 0.25, 0.04), "with Option both ends " + say(t));
  hands(0, 8, rowM, laneM);
  drag(X(6), R().top(), X(7), R().top());
  { t = tuneNow(); double hi = -9; for (auto& q : t) if (q[2] == 72) hi = q[0]; check(hi > 6.3, "the one on the top leans it " + say(t)); }
  // the ends of the blue band
  hands(0, 8, rowM, laneM);
  n = steps();
  drag(M().right() - 3, M().top() + 7, X(12) - 3, M().top() + 7);
  check(about(A->range.b, O + 12, 1e-6) && steps() == n && tuneNow().size() == 5 && about(tuneNow()[3][0], 6), "an end of the blue band changes the marquee alone " + n2(A->range.b - O));
  drag(M().right() - 3, M().top() + 7, X(10) - 3, M().top() + 7, 0, kAlt);
  check(about(A->range.b, O + 10, 1e-6) && about(A->range.a, O + 2, 1e-6), "Option: both ends " + n2(A->range.a - O) + " " + n2(A->range.b - O));
  drag(M().right() - 3, M().top() + 7, X(11.13) - 3, M().top() + 7, 0, kShift);
  check(about(A->range.b, O + 11.13, 0.02) && about(A->range.a, O + 2, 1e-6), "Shift: off the grid");
  box.setOn(false); around(0, 8, rowM, laneM);
  drag(M().right(), M().centerY(), X(9.13), M().centerY(), 0, kShift);
  check(about(A->range.b, O + 9.13, 0.02) && steps() == n, "without handles a side does the same with the same key " + n2(A->range.b - O));
  // with handles: Shift is finer and off the grid on a side too
  hands(0, 8, rowM, laneM);
  drag(R().right(), R().centerY(), X(10), R().centerY(), 0, kShift);
  check(about(A->range.b, O + 8.2, 0.02), "Shift on a side: finer " + n2(A->range.b - O));
  // while it is pulled: where it was, and what the hand does
  hands(0, 8, rowM, laneM);
  press(R().right(), R().centerY());
  for (int i = 1; i < 5; ++i) move(X(8 + i), R().centerY());
  settle(0.1);
  check(A->hintLine()->hint().find("stretch") != std::string::npos, "the line at the bottom says what the hand does: " + A->hintLine()->hint());
  shot("pulling");
  key1(Key::Escape);
  release(X(12), R().centerY());
  check(about(A->range.b, O + 8, 1e-6), "Escape puts it back");
  // only around the tracks that have something in them
  {
    fresh();
    int e = -1;  // a track above with nothing here
    for (int i = std::min(at(), mt()) - 1; i >= 0 && e < 0; --i) if (!S->tracks[(size_t)i].hidden && !S->tracks[(size_t)i].bus) e = i;
    if (e >= 0) {
      around(0, 8, S->tracks[(size_t)e].id + "|", laneM);
      box.setOn(true); frame();
      const int first = std::min(at(), mt());
      check(M().top() < R().top() - 25 && about(R().top(), rowY(first), 1.5), "the handles stand around the tracks with something in them " + n2(R().top()) + " " + n2(rowY(first)));
      shot("filled");
    }
  }
  // the key on selected clips
  fresh();
  A->select({midi}, false); frame();
  key1(Key::T, kPrimary);
  check(box.on() && box.shown() && about(A->range.a, O, 1e-6) && about(A->range.b, O + 16, 1e-6) && A->range.top == rowM && A->selected().empty() && S->tracks.size() == many, "Cmd+T on a selected clip: the handles stand around it");
  shot("around-clip");
  A->setRange({});
  key1(Key::T, kPrimary);
  S = A->song();
  check(S->tracks.size() == many + 1, "with nothing drawn and nothing selected it is a new audio track");
  A->undo(); frame();
  S = A->song();

  // ================================================================ the Lasso
  fresh();
  A->setTool(ui::ArrangeScreen::Tool::Lasso);
  auto loop = [&](std::vector<SkPoint> p) {
    press(p[0].x(), p[0].y());
    for (size_t i = 0; i < p.size(); ++i) for (int k = 1; k <= 6; ++k) { const SkPoint a = p[i], b = p[(i + 1) % p.size()]; move(a.x() + (b.x() - a.x()) * k / 6, a.y() + (b.y() - a.y()) * k / 6); if (i == 2 && k == 3) shot("lasso"); }
    release(p[0].x(), p[0].y());
  };
  loop({{X(5.4), Y(at(), ka, 0.75)}, {X(6.6), Y(at(), ka, 0.75)}, {X(8.6), Y(at(), ka, 0.15)}, {X(7.4), Y(at(), ka, 0.15)}});
  check(box.picked().dots.size() == 1 && box.picked().dots.begin()->second == std::vector<int>({2, 3}) && box.shown(), "the lasso takes the two dots inside it");
  settle(0.1);
  shot("lasso-picked");
  {  // the lane made thin: the rings stand on the dots there too (2 Jan 2027)
    const int li = laneOf(at(), ka);
    auto ringed = [&](int i) {  // white on both sides of the dot, at the ring's radius
      const song::Pt d = S->pauto.at(pa)[(size_t)i];
      const float x = float((d.b - A->view().x0) * A->view().ppb), y = ui::LaneHand::yOf(d.v, A->laneTop(at(), li) - A->view().y0, A->laneHeight(at(), li), true);
      const SkPoint w{tw.left() + x, tw.top() + y};
      SkPixmap pm; surf->peekPixels(&pm);
      int lit = 0;
      for (float side : {-4.5f, 4.5f}) { const SkColor c = pm.getColor(int(w.x() + side), int(w.y())); lit += std::min({SkColorGetR(c), SkColorGetG(c), SkColorGetB(c)}) > 190; }
      return lit == 2;
    };
    check(ringed(2) && ringed(3), "the dots the lasso took have rings");
    A->setLaneThin(at(), li, true);
    settle(0.1);
    shot("lasso-thin");
    check(A->laneHeight(at(), li) < 20 && ringed(2) && ringed(3), "and in a thin lane the rings stay on them");
    A->setLaneThin(at(), li, false);
    settle(0.1);
  }
  A->setTool(ui::ArrangeScreen::Tool::Pointer);
  n = steps();
  drag(X(6.4), Y(at(), ka, 0.45), X(7.4), Y(at(), ka, 0.45));
  { const auto& p = S->pauto.at(pa); check(p.size() == 5 && about(p[2].b, O + 7) && about(p[3].b, O + 9) && about(p[1].b, O + 4) && steps() == n + 1, "dragged inside: only they move"); }
  box.turnOver();
  { const auto& p = S->pauto.at(pa); check(about(p[2].v, 0.3) && about(p[3].v, 0.6) && about(p[4].v, 0.3), "and turn over " + n2(p[2].v) + " " + n2(p[3].v)); }
  key1(Key::Delete);
  check(S->pauto.at(pa).size() == 3 && !A->range.on(), "Delete takes them away, nothing else");
  fresh();
  A->setTool(ui::ArrangeScreen::Tool::Lasso);
  { const float y = rowY(mt());
    loop({{X(5.8), y + 17}, {X(7.0), y + 17}, {X(7.0), y + A->rowHeight(mt()) - 2}, {X(5.8), y + A->rowHeight(mt()) - 2}}); }
  check(box.picked().notes.size() == 1 && box.picked().notes.begin()->second == std::vector<int>({3}), "round one note: that note");
  box.setStrength(1.5);
  t = tuneNow();
  check(t.size() == 5 && about(t[3][3], 0.75) && about(t[4][3], 0.5) && about(t[0][3], 0.5), "only it gets harder " + say(t));
  check((int)S->tracks[(size_t)mt()].clips.size() == 1, "and its clip is not cut");

  // ================================================================ where two things that can be grabbed meet: what is lit is what a press takes
  {
    using Aim = ui::ArrTimeline::Aim;
    using Hit = ui::ArrHit;
    ui::ArrTimeline* TL = A->timeline();
    A->setTool(ui::ArrangeScreen::Tool::Pointer);
    fresh();
    box.setOn(false);
    A->setRange({});
    A->sel.clear();
    A->locate(O - 1);
    const std::string snap0 = A->snap;
    A->snap = "off";
    auto surf2 = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(W * 2, H * 2, SkColorSpace::MakeSRGB()));
    auto shot2 = [&](const std::string& name) {
      app.draw(surf2->getCanvas(), W * 2, H * 2, 2, now, true);
      SkPixmap pm;
      surf2->peekPixels(&pm);
      SkFILEWStream f((out + "/" + name + ".png").c_str());
      SkPngEncoder::Encode(&f, pm, {});
    };
    auto lit = [&] { return TL->lit(); };
    auto cursor = [&] { return app.ui().cursorNow(); };
    auto hover = [&](float x, float y) { move(tw.left() + 3, tw.bottom() - 3); move(x, y); return TL->lit(); };  // from elsewhere: nothing is held on to
    auto clipOf = [&](const std::string& id) { int t, c; return S->findClip(id, t, c) ? S->tracks[(size_t)t].clips[(size_t)c] : song::Clip(); };
    auto body = [&](int t) { return rowY(t) + A->rowHeight(t) * 0.7f; };
    auto two = [&] {  // two clips that touch
      std::vector<std::string> ids;
      for (const song::Clip& c : S->tracks[(size_t)mt()].clips) ids.push_back(c.id);
      S->deleteClips(ids);
      std::pair<std::string, std::string> r{S->addMidiClip(mt(), O, 4), S->addMidiClip(mt(), O + 4, 4)};
      A->edited(true);
      frame();
      return r;
    };
    // -- the playhead over a clip
    auto [c1, c2] = two();
    S->deleteClips({c2});
    A->edited(true);
    frame();
    A->locate(O + 4);
    frame();
    const float my = body(mt());
    Aim a = hover(X(4) - 2, my);
    check(a.what == Aim::Clip && a.hit.zone == Hit::ResizeR && cursor() == Cursor::SizeH, "the playhead on a clip's end: the end is lit, the playhead is not");
    settle(0.2);
    shot2("grab-playhead-on-edge");
    drag(X(4) - 2, my, X(5) - 2, my);
    check(about(clipOf(c1).len, 5, 0.05) && about(A->beatNow(), O + 4, 1e-6), "and a press takes the end: " + n2(clipOf(c1).len) + ", playhead " + n2(A->beatNow() - O));
    A->undo(); frame(); S = A->song();
    a = hover(X(4) + 4, my);
    check(a.what == Aim::Playhead && a.hit.zone == Hit::None && cursor() == Cursor::SizeH, "beside the clip the playhead is lit");
    drag(X(4) + 4, my, X(6) + 4, my);
    check(about(A->beatNow(), O + 6, 0.12) && about(clipOf(c1).len, 4, 1e-6), "and goes with the hand " + n2(A->beatNow() - O));
    A->locate(O + 4); frame();
    a = hover(X(4), rowY(at()) + A->rowHeight(at()) * 0.7f);
    check(a.what == Aim::Playhead, "on another track the playhead is still there to take");
    A->locate(O + 2); frame();
    a = hover(X(2) + 3, my);
    check(a.what == Aim::Playhead && a.hit.zone == Hit::Body, "over the middle of a clip the playhead has the press");
    drag(X(2) + 3, my, X(3) + 3, my);
    check(about(A->beatNow(), O + 3, 0.12) && about(clipOf(c1).start, O, 1e-6), "the clip stays where it is " + n2(A->beatNow() - O));
    A->locate(O + 3.8); frame();  // 8 points before the end
    { std::string seq;
      hover(X(3.8), my);
      for (float x = X(3.8); x <= X(4) + 1; x += 0.5f) { move(x, my); const char k = lit().what == Aim::Playhead ? 'p' : lit().hit.zone == Hit::ResizeR ? 'r' : 'b'; if (seq.empty() || seq.back() != k) seq += k; }
      const float back = X(4) - 6;
      check(seq == "pr", "from the playhead to the end: one, then the other (" + seq + ")");
      move(back + 1, my);
      const bool r1 = lit().hit.zone == Hit::ResizeR;
      move(back - 1, my);
      check(r1 && lit().what == Aim::Clip && lit().hit.zone == Hit::ResizeR, "a point past the border the end keeps the pointer");
      move(back - 2.5f, my);
      check(lit().what == Aim::Playhead, "further on the playhead has it"); }
    // -- two clips that touch
    A->locate(O - 1); frame();
    std::tie(c1, c2) = two();
    a = hover(X(4) - 1, my);
    check(a.hit.clipId == c1 && a.hit.zone == Hit::ResizeR, "on the end of the left one of two clips: its end");
    a = hover(X(4) + 1, my);
    check(a.hit.clipId == c2 && a.hit.zone == Hit::ResizeL, "a point further: the start of the right one");
    drag(X(4) - 1, my, X(3) - 1, my);
    check(about(clipOf(c1).len, 3, 0.05) && about(clipOf(c2).start, O + 4, 1e-6), "the left one gets shorter, the right one stays " + n2(clipOf(c1).len));
    a = hover(X(4) - 1, my);  // (clip edges stand on whole pixels)
    check(a.hit.clipId == c2 && a.hit.zone == Hit::ResizeL, "on empty ground a clip is still taken from just beside it");
    A->undo(); frame(); S = A->song();
    // -- a marquee's edge
    a = {};
    around(0, 6, rowM, rowM);
    box.setOn(true);
    frame();
    const float side = R().top() + R().height() * (R().height() >= 52 ? 0.375f : 0.25f), end = R().right();  // between the corner and the middle
    a = hover(X(6), side);
    check(a.what == Aim::Edge && a.zone == 4 && box.edgeLit() == 4 && cursor() == Cursor::SizeH, "the marquee's edge between its handles is lit " + std::to_string(a.what) + " " + std::to_string(a.zone));
    settle(0.2);
    shot2("grab-marquee-edge");
    size_t n0 = steps();
    drag(X(6), side, X(7), side);
    check(about(A->range.b, O + 7, 0.05) && about(clipOf(c2).len, 4, 1e-6) && steps() == n0, "a drag there makes the marquee longer, no sound is stretched " + n2(A->range.b - O));
    around(0, 6, rowM, rowM);
    a = hover(end, R().centerY());
    check(a.what == Aim::Handle && a.part == ui::RangeBox::Right && box.edgeLit() == 0, "on the drawn handle the handle");
    a = hover(end, R().bottom() - 1);
    check(a.what == Aim::Handle && a.part == (ui::RangeBox::Right | ui::RangeBox::Bottom), "and on the corner's");
    a = hover(X(1), M().bottom());
    check(a.what == Aim::Edge && a.zone == 16 && box.edgeLit() == 16 && cursor() == Cursor::SizeV, "its lower edge shows up and down");
    // over the end of a clip
    box.setOn(false);
    around(0, 8, rowM, rowM);
    a = hover(X(8), my);
    check(a.what == Aim::Edge && a.zone == 4, "a marquee that ends with its clip: on the line the marquee");
    drag(X(8), my, X(10), my);
    check(about(A->range.b, O + 10, 0.05) && about(clipOf(c2).len, 4, 1e-6), "a press takes the marquee " + n2(A->range.b - O));
    around(0, 8, rowM, rowM);
    a = hover(X(8) - 5, my);
    check(a.what == Aim::Clip && a.hit.zone == Hit::ResizeR && box.edgeLit() == 0, "a little further in the clip's end");
    drag(X(8) - 5, my, X(7) - 5, my);
    check(about(clipOf(c2).len, 3, 0.15) && about(A->range.b, O + 8, 1e-6), "and a press takes that " + n2(clipOf(c2).len));
    A->undo(); frame(); S = A->song();
    around(0, 8, rowM, rowM);
    a = hover(X(8) - 2, rowY(mt()) + 5);
    check(a.what == Aim::Clip && a.hit.zone == Hit::Repeat, "the clip's own corner is the clip's");
    around(1, 7.8, rowM, rowM);  // 8 points beside the clip's end
    a = hover(X(7.8) - 1, my);
    const Aim a2 = hover(X(8), my);
    check(a.what == Aim::Edge && a.zone == 4 && a2.what == Aim::Clip && a2.hit.zone == Hit::ResizeR, "the nearer line of the two has the press");
    { int flips = 0; bool last = false;
      for (int i = 0; i < 12; ++i) { move(X(7.9) + (i % 2 ? 0.6f : -0.6f), my); const bool e = lit().what == Aim::Edge; flips += i && e != last; last = e; }
      check(flips == 0, "between them nothing flickers (" + std::to_string(flips) + ")"); }
    { bool same = true;  // what is lit, the pointer's shape and the press: one answer all along
      for (float x = X(7.8) - 12; x <= X(8) + 8; x += 1) {
        hover(x, my);
        const Aim q = lit();
        app.pointer({PointerEvent::Down, x, my, 0, 1, 0});
        for (int i = 1; i <= 4; ++i) move(x + 5 * i, my);
        const bool frameMoved = A->range.on() && !about(A->range.b, O + 7.8, 1e-4), clipLonger = !about(clipOf(c2).len, 4, 1e-4);
        const bool moved = !about(clipOf(c2).start, O + 4, 1e-4) || (!frameMoved && !clipLonger);
        same &= q.what == Aim::Edge ? frameMoved && !clipLonger : q.hit.zone == Hit::ResizeR ? clipLonger && !frameMoved : moved && !clipLonger;
        if (!same) std::printf("     at %.1f: %d %d, frame %d clip %d\n", x - X(8), q.what, (int)q.hit.zone, frameMoved, clipLonger);
        app.pointer({PointerEvent::Up, x + 20, my, 0, 1, 0});
        frame();
        if (steps() > n0) while (steps() > n0) { A->undo(); frame(); S = A->song(); }
        around(1, 7.8, rowM, rowM);
        if (!same) break;
      }
      check(same, "what is lit is what a press takes, point for point"); }
    A->setRange({});
    // -- the fade squares of short clips
    const std::string wave = S->addAudioClip(at(), buf, O + 20, "Short");
    auto len = [&](double pt, double in, double fadeOut) { int t, c; if (S->findClip(wave, t, c)) { S->setClipEdges(wave, O + 20, pt / A->view().ppb, false); S->setFades(wave, in, fadeOut, false); } A->edited(true); frame(); };
    A->view().x0 = O + 14;
    A->viewChanged();
    frame();
    auto dots = [&] {  // where each dot is taken: its first and last point
      int t, c;
      std::array<float, 4> r{-1, -1, -1, -1};
      if (!S->findClip(wave, t, c)) return r;
      const SkRect q = TL->clipRect(t, c);
      const float y = ui::ArrTimeline::lineY(q);
      for (float x = q.left(); x < q.right(); x += 0.25f) {
        const Hit h = TL->hitAt({x, y});
        const int i = h.zone == Hit::FadeIn ? 0 : h.zone == Hit::FadeOut ? 2 : -1;
        if (i >= 0) { if (r[(size_t)i] < 0) r[(size_t)i] = x - q.left(); r[(size_t)i + 1] = x - q.left(); }
      }
      return r;
    };
    { bool apart = true, both = true;
      std::string s;
      for (double w = 24; w <= 90; w += 3) {
        len(w, 0, 0);
        const auto d = dots();
        const bool none = d[0] < 0 && d[2] < 0;
        both &= none ? w < 30 : d[0] >= 0 && d[2] >= 0;
        if (!none) apart &= d[1] <= d[2] && d[1] - d[0] >= 3 && d[3] - d[2] >= 3 && d[1] <= w / 2 + 0.5 && d[2] >= w / 2 - 0.5;
        if (!apart || !both) { s = n2(w) + ": " + n2(d[0]) + " " + n2(d[1]) + " " + n2(d[2]) + " " + n2(d[3]); break; }
      }
      check(apart && both, "short clips: fade-in on the left half, fade-out on the right, or neither " + s); }
    len(48, 0, 0);
    { int t, c;
      S->findClip(wave, t, c);
      SkRect q = TL->clipRect(t, c);
      const float y = ui::ArrTimeline::lineY(q) + tw.top();
      const auto d = dots();
      const float in = q.left() + (d[0] + d[1]) / 2 + tw.left();
      a = hover(in, y);
      check(a.hit.zone == Hit::FadeIn, "its left square is the fade-in");
      settle(0.3);
      shot2("grab-short-fades");
      const float x0 = TL->fadeX(clipOf(wave), q, true);
      press(in, y);
      move(in + 0.5f, y);
      const double fi0 = clipOf(wave).fi;
      move(in + 8, y);
      release(in + 8, y);
      const float went = TL->fadeX(clipOf(wave), TL->clipRect(t, c), true) - x0;
      check(fi0 < 0.05 && about(went, 8, 0.6) && clipOf(wave).fo < 0.01, "it is pulled from where it stands, without a jump " + n2(fi0) + " " + n2(went)); }
    S->deleteClips({wave});
    // -- the ruler: the playhead on the loop's start
    A->view().x0 = O - 2;
    A->viewChanged();
    bool on0 = false; double la = 0, lb = 0;
    A->loopNow(on0, la, lb);
    A->setLoopNow(true, O + 4, O + 8);
    A->locate(O + 4);
    frame();
    const SkRect rw = A->ruler()->winRect();
    auto ruler = [&](float x, float y) { move(tw.left() + 3, tw.bottom() - 3); move(x, rw.top() + y); return A->ruler()->loopGlow().at; };
    check(ruler(X(4) + 1, 6) == 1 && !A->phFx.grabOn && cursor() == Cursor::SizeH, "in the loop's row its start is lit, not the playhead on it");
    settle(0.3);
    shot2("grab-loop-start");
    drag(X(4) + 1, rw.top() + 6, X(3) + 1, rw.top() + 6);
    { bool on; double p, q; A->loopNow(on, p, q); check(about(p, O + 3, 0.05) && about(q, O + 8, 1e-6) && about(A->beatNow(), O + 4, 1e-6), "a press takes the loop's start " + n2(p - O)); }
    A->setLoopNow(true, O + 4, O + 8);
    frame();
    check(ruler(X(4) + 1, 24) == 0 && A->phFx.grabOn, "under that row the playhead");
    drag(X(4) + 1, rw.top() + 24, X(5) + 1, rw.top() + 24);
    { bool on; double p, q; A->loopNow(on, p, q); check(about(p, O + 4, 1e-6) && about(A->beatNow(), O + 5, 0.1), "a press takes the playhead " + n2(A->beatNow() - O)); }
    A->locate(O - 1);
    A->setLoopNow(true, O + 4, O + 4.3);  // 12 points
    frame();
    check(ruler(X(4) + 1, 6) == 1 && ruler(X(4.3) - 1, 6) == 2 && ruler(X(4.15), 6) == 3, "a short loop: start, end, and its middle to move it by");
    check(ruler(X(4) - 5, 6) == 1 && ruler(X(4.3) + 5, 6) == 2, "from outside its ends are as easy to take");
    A->setLoopNow(on0, la, lb);
    A->snap = snap0;
    A->locate(0);
    fresh();
  }

  // ================================================================ looks and frames
  A->setTool(ui::ArrangeScreen::Tool::Pointer);
  fresh();
  press(X(-1), rowY(mt()) + 10, 1);
  for (int i = 1; i < 6; ++i) move(X(-1) + i * 90, rowY(mt()) + 10 + i * 8, 1);
  shot("select");
  app.pointer({PointerEvent::Up, X(-1) + 450, rowY(mt()) + 50, 1, 1, 0});
  frame();
  around(0, 4, rowM, laneM);
  settle(35);
  { int drawn = 0; for (int i = 0; i < 120; ++i) { now += 1 / 60.0; if (app.needsFrame(now)) { ++drawn; app.draw(surf->getCanvas(), W, H, 1, now); app.frameDone({1, -1, 16}); } }
    check(drawn < 12, "after half a minute the lines rest: " + std::to_string(drawn) + " frames in two seconds"); }
  check(S->tracks.size() == many, "no track was made by Cmd+T");
  // hear only the marquee: it asks the engine for its start and stops at its end (no sound here: only the state)
  check(app.frame().cmds.find("range.play") != nullptr, "playing only the marquee is a command");
  double pa0 = 0, pb0 = 0;
  check(A->recordPiece(pa0, pb0) && about(pa0, O, 1e-6) && about(pb0, O + 4, 1e-6), "Record would replace only it");
  std::printf("%d failed\n", gFails);
  return gFails ? 1 : 0;
}
