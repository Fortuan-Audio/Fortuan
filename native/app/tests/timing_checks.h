// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the checks of "Make the tempo follow this clip" and "Line up with the lead" (timing/, song/tempo_follow.cpp).
// Part of clip_menu_test.cpp (--only timing), which brings the Rig.
#pragma once
#include "timing/beats.h"
#include "rest/double_bar.h"
#include "timing/double.h"
#include "timing_small_checks.h"
#include "timing/lineup.h"
#include "timing/windows.h"
#include "tips/demo_song.h"

struct FreePlay { std::vector<float> x; std::vector<double> beat; };  // a player without a click: the tempo wanders 12 % both ways
FreePlay freePlay(int beats, double bpm) {
  FreePlay k;
  double t = .5;
  for (int i = 0; i < beats; ++i) { k.beat.push_back(t); t += 60 / (bpm * (1 + .12 * std::sin(i * .21))); }
  k.x.assign((size_t)((t + .4) * 48000), 0.f);
  uint32_t r = 7;
  auto hit = [&](double at, double amp, double hz) {
    for (size_t i = 0, a = (size_t)(at * 48000); i < 6000 && a + i < k.x.size(); ++i) {
      r = r * 1664525u + 1013904223u;
      k.x[a + i] += (float)(amp * (std::sin(kTau * hz * (double)i / 48000) * std::exp(-(double)i / 2200) + .5 * (((r >> 8) / 16777216.0) - .5) * std::exp(-(double)i / 300)));
    }
  };
  for (int i = 0; i < beats; ++i) {
    hit(k.beat[(size_t)i], i % 4 ? .45 : .8, i % 4 ? 220 : 65);
    if (i + 1 < beats && i % 2) hit((k.beat[(size_t)i] + k.beat[(size_t)i + 1]) / 2, .25, 330);
  }
  return k;
}
// sung words: (start, length, pitch)
struct SungWord { double a, len, hz; };
std::vector<float> sung(const std::vector<SungWord>& W, double secs, double pitch) {
  std::vector<float> o((size_t)(secs * 48000), 0.f);
  int j = 0;
  for (const SungWord& w : W) {
    const double f1 = 350 + 90 * (j * 5 % 7), f2 = 1100 + 230 * (j * 3 % 8);
    ++j;
    double ph = 0;
    for (size_t i = 0, a = (size_t)(w.a * 48000), n = (size_t)(w.len * 48000); i < n && a + i < o.size(); ++i) {
      const double t = (double)i / 48000, hz = w.hz * pitch;
      ph += kTau * hz / 48000;
      double v = 0;
      for (int h = 1; h <= 12; ++h) v += std::sin(h * ph) / h * (.15 + std::exp(-std::pow((h * hz - f1) / 160, 2)) + .7 * std::exp(-std::pow((h * hz - f2) / 260, 2)));
      o[a + i] += (float)(.25 * v * std::min({1.0, t / .02, (w.len - t) / .05}));
    }
  }
  return o;
}

void openTiming(Rig& R, const std::string& text, const std::vector<std::pair<std::string, std::vector<float>>>& sounds) {
  Value v;
  std::string err;
  if (!fm::json::read(text, v, err)) { check(false, "the timing song reads: " + err); return; }
  R.closeAll();
  auto s = std::make_unique<song::Song>();
  s->openValue(v, "timing test " + std::to_string(++R.songs));
  R.A->openSong(std::move(s));
  R.S = R.A->song();
  if (R.S->audioDir().empty()) R.S->writeAudio(R.dir + "/audio" + std::to_string(R.songs), err);
  for (auto& [id, x] : sounds) if (R.S->addAudioAs(id, x, x, 48000, err).empty()) check(false, "the test audio: " + err);  // into the open song's own folder: the engine warps from there
  R.A->edited();
  R.settle();
}
double lineAt(const std::vector<std::pair<double, double>>& L, double x) {
  size_t i = 1;
  while (i + 1 < L.size() && L[i].first < x) ++i;
  return L[i - 1].second + (L[i].second - L[i - 1].second) * (x - L[i - 1].first) / (L[i].first - L[i - 1].first);
}
files::Pcm heardFrom(Rig& R, const std::string& track, const std::string& clip) {
  files::Pcm out;
  song::Song::BouncePart p;
  p.tracks = {track};
  p.clips = {clip};
  p.fx = false;
  p.level = false;
  const song::Clip* c = R.clip(clip);
  bool done = false;
  if (c->warpOn) check(R.until([&] { return (R.S->playAs.count(clip) || R.S->warpWav.count(clip)) > 0; }, 60), "the warped sound of " + clip + " is made");
  rest::renderPart(*R.app, p, c->start, c->start + c->len, 0, [&](files::Pcm a) { out = std::move(a); done = true; }, [&] { done = true; });
  R.until([&] { return done; }, 60);
  return out;
}

void testFollow(Rig& R) {
  const FreePlay k = freePlay(48, 97);
  const double dur = (double)k.x.size() / 48000;
  auto song = [&](bool before) {
    char s[2600];
    std::snprintf(s, sizeof s, R"({"bpm":120,"tracks":[
      {"id":"t1","kind":"audio","name":"Guitar","color":"#f72585","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"g1","name":"Free","buf":"b1","start":9,"len":%.4f,"off":0.5,"dur":%.4f,"fi":0.2,"fo":0.5,"env":{"vol":[{"b":0,"v":0.2},{"b":10,"v":0.8}]}}]},
      {"id":"t2","kind":"audio","name":"Room","color":"#4cc9f0","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"g2","name":"Room","buf":"b1","start":9,"len":%.4f,"off":0.5,"dur":%.4f}]},
      {"id":"t3","kind":"inst","name":"Keys","color":"#80ed99","vol":0.8,"pan":0,"fx":[],"inst":{"type":"pluck","p":{}},"clips":[{"id":"n1","name":"Later","start":%d,"len":8,"off":0,"notes":[{"s":0,"l":1,"p":60,"v":0.8},{"s":3,"l":1,"p":64,"v":0.8}]}]},
      {"id":"t4","kind":"audio","name":"Shot","color":"#ffd166","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"h1","name":"Shot","buf":"b1","start":120,"len":4,"off":3,"dur":%.4f}]}]})",
      (dur - .25) * 2, dur, (dur - .25) * 2, dur, before ? 0 : 80, dur);
    openTiming(R, s, {{"b1", k.x}});
  };
  for (bool before : {false, true}) {
    const std::string which = before ? " (something plays before it)" : " (nothing before it)";
    song(before);
    song::Song* S = R.S;
    const auto g0 = S->recordingLine("g1");
    const double cut0 = S->offSec(*R.clip("h1")), n0 = R.clip("n1")->start, early = before ? S->tempo.secOf(8) : 0;
    const Value was = S->value();
    files::Pcm a;
    if (gEngine && !before) a = heardFrom(R, "t1", "g1");
    const size_t steps = S->history().undoSteps().size();
    R.run("g1", "Make tempo follow this clip…");
    rest::Sheet* w = rest::findSheet("tempoFollow");
    check(w != nullptr, "the window opens from the clip's menu");
    if (!w) return;
    auto text = [&](const char* part) { return Rig::find(w, part); };
    R.until([&] { return !text("Listening…"); });
    check(S->value().sameNode(was) || fm::equal(S->value(), was), "nothing is changed before Keep");
    if (!before) R.shot("follow_window");
    R.click("Keep");
    R.settle();
    check(!rest::findSheet("tempoFollow") && S->tempo.on() && S->history().undoSteps().size() == steps + 1, "Keep: a tempo map, one undo step, the window is closed" + which);
    const auto g1 = S->recordingLine("g1"), g2 = S->recordingLine("g2");
    const double shift = lineAt(g1, 1) - lineAt(g0, 1);
    double off = 0, other = 0, beats = 0;
    int bars = 0;
    for (size_t i = 0; i < k.beat.size(); ++i) {
      const double t = lineAt(g1, k.beat[i]), b = S->tempo.beatOf(t);
      off = std::max(off, std::fabs(t - lineAt(g0, k.beat[i]) - shift));
      other = std::max(other, std::fabs(lineAt(g2, k.beat[i]) - t));
      beats = std::max(beats, std::fabs(S->tempo.secOf(std::round(b)) - t));
      if (i % 4 == 0) bars += std::fabs(b / 4 - std::round(b / 4)) < .02;
    }
    check(off < 1e-4, "the clip sounds as it was played: every beat of it by the same distance" + which);
    check(other < 1e-4, "the recording made at the same moment stays with it" + which);
    check(beats < .02, "every played beat is on a beat of the song (at most " + std::to_string(beats * 1000) + " ms)" + which);
    check(bars == 12, "beat 1 of every bar is on a bar line (" + std::to_string(bars) + " of 12)" + which);
    check(std::fabs(R.clip("n1")->start - n0) < 1e-9 && std::fabs(S->offSec(*R.clip("h1")) - cut0) < 1e-6 && std::fabs(R.clip("h1")->start - 120) < 1e-9, "the other clips stay on their beats, and at their place in their recording" + which);
    if (before) check(std::fabs(S->tempo.secOf(8) - early) < 1e-6 && std::fabs(S->bpm - 120) < 1e-9, "the tempo before the clip is the old one");
    check(std::fabs(S->tempo.bpmAt(119) - 120) < 1e-6, "after the clip the old tempo comes back" + which);
    const song::Clip* c = R.clip("g1");
    const auto env = c->env.at("vol");
    const double dot = S->tempo.span(c->start, c->start + env.back().b);
    check(std::fabs(dot - 5) < 1e-3 && std::fabs(S->tempo.span(c->start, c->start + c->fi) - .1) < 1e-3, "its fade and its volume envelope keep their seconds (" + std::to_string(dot) + ")" + which);
    if (!before) R.shot("follow_after");
    if (gEngine && !before) {
      const files::Pcm b = heardFrom(R, "t1", "g1");
      // the loudness in steps of 5 ms: the clip starts between two samples, so the samples themselves differ
      auto steps5 = [](const std::vector<float>& x) { std::vector<double> o; for (size_t i = 0; i + 240 <= x.size(); i += 240) { double e = 0; for (size_t q = i; q < i + 240; ++q) e += x[q] * x[q]; o.push_back(std::sqrt(e / 240)); } return o; };
      const auto p = steps5(a.L), q = steps5(b.L);
      double sum = 0, d = 0;
      for (size_t i = 0; i < std::min(p.size(), q.size()); ++i) { sum += p[i] * p[i]; d += (p[i] - q[i]) * (p[i] - q[i]); }
      check(p.size() > 5000 && sum > 1 && d < sum * .001, "421Thalamus plays the clip as before (difference " + std::to_string(sum > 0 ? d / sum : 1) + ")");
    }
    const std::string saved = fm::json::toText(S->value());
    Value again;
    std::string err;
    song::Song T;
    check(fm::json::read(saved, again, err), "the song reads again");
    T.openValue(again, "again");
    check(T.tempo == S->tempo && fm::equal(T.clipValue("g1"), S->clipValue("g1")), "saved and opened again: the same tempo map and clip" + which);
    S->undo();
    check(fm::equal(S->value(), was), "one Undo brings everything back" + which);
    R.A->edited(true);
  }
  // half and double speed, beat 1 somewhere else, bars only
  song(false);
  R.run("g1", "Make tempo follow this clip…");
  rest::Sheet* w = rest::findSheet("tempoFollow");
  R.until([&] { return !Rig::find(w, "Listening…"); });
  R.click("Half speed");
  R.click("On every beat ▾");
  R.click("On every bar");
  R.click("Keep");
  R.settle();
  check(R.S->tempo.on() && R.S->tempo.bpmAt(20) > 38 && R.S->tempo.bpmAt(20) < 60, "Half speed: the tempo is half as fast (" + std::to_string(R.S->tempo.bpmAt(20)) + ")");
  for (size_t i = 1; i < R.S->tempo.pts.size(); ++i) if (const double b = R.S->tempo.pts[i].b / 4; std::fabs(b - std::round(b)) > 1e-6 && i + 1 < R.S->tempo.pts.size()) { check(false, "On every bar: a change beside a bar line at beat " + std::to_string(b * 4)); break; }
  // notes
  {
    std::string ns;
    for (size_t i = 0; i < k.beat.size(); ++i) { char q[120]; std::snprintf(q, sizeof q, "%s{\"s\":%.5f,\"l\":0.5,\"p\":%d,\"v\":0.8}", i ? "," : "", k.beat[i] * 2, i % 4 ? 64 : 40); ns += q; }
    openTiming(R, "{\"bpm\":120,\"tracks\":[{\"id\":\"t1\",\"kind\":\"inst\",\"name\":\"Piano\",\"color\":\"#80ed99\",\"vol\":0.8,\"pan\":0,\"fx\":[],\"inst\":{\"type\":\"pluck\",\"p\":{}},\"clips\":[{\"id\":\"m1\",\"name\":\"Free\",\"start\":0,\"len\":72,\"off\":0,\"notes\":[" + ns + "]}]}]}", {});
    song::Song* S = R.S;
    auto secs = [&] { std::vector<double> o; const song::Clip* c = R.clip("m1"); for (auto& n : S->clipNotes("m1")) { o.push_back(S->tempo.secOf(c->start - c->off + n.s)); o.push_back(S->tempo.secOf(c->start - c->off + n.s + n.l)); } return o; };
    const auto a = secs();
    R.run("m1", "Make tempo follow this clip…");
    R.shot("follow_notes");
    R.click("Keep");
    R.settle();
    const auto b = secs();
    double d = 0, grid = 0;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) d = std::max(d, std::fabs(b[i] - a[i] - (b[0] - a[0])));
    const song::Clip* c = R.clip("m1");
    for (auto& n : S->clipNotes("m1")) { const double at = c->start - c->off + n.s; grid = std::max(grid, std::fabs(at - std::round(at))); }
    check(a.size() == b.size() && a.size() == 96 && d < 1e-4, "a MIDI clip plays as it was played (" + std::to_string(d) + " s)");
    check(S->tempo.on() && grid < .02, "and its notes stand on the beats now (" + std::to_string(grid) + ")");
  }
}

void testLineUp(Rig& R) {
  std::vector<SungWord> A, B;
  double t = .6;
  for (int i = 0; i < 16; ++i) { const double len = .22 + .05 * (i * 3 % 6); A.push_back({t, len, 170 + 25.0 * (i * 5 % 7)}); t += len + (i % 4 == 3 ? .45 : .09); }
  for (int i = 0; i < 16; ++i) { SungWord w = A[(size_t)i]; w.a += .11 * std::sin(i * .7) + .03; w.len *= 1 + .1 * std::sin(i * 1.9); B.push_back(w); }
  const double dur = t + .6;
  const auto xa = sung(A, dur, 1), xb = sung(B, dur, 1.26);
  auto open = [&](const char* tempo) {
    char s[1800];
    std::snprintf(s, sizeof s, R"({"bpm":100,%s"tracks":[
      {"id":"t1","kind":"audio","name":"Lead","color":"#f72585","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"a1","name":"Lead","buf":"v1","start":4,"len":%.4f,"off":0,"dur":%.4f}]},
      {"id":"t2","kind":"audio","name":"Double","color":"#4cc9f0","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"d1","name":"Double","buf":"v2","start":4,"len":%.4f,"off":0,"dur":%.4f}]}]})",
      tempo, dur * 100 / 60, dur, dur * 100 / 60, dur);
    openTiming(R, s, {{"v1", xa}, {"v2", xb}});
  };
  auto apart = [&] {
    const auto a = R.S->recordingLine("a1"), b = R.S->recordingLine("d1");
    double s = 0;
    for (size_t i = 0; i < A.size(); ++i) s += std::fabs(lineAt(b, B[i].a) - lineAt(a, A[i].a));
    return s / (double)A.size() * 1000;
  };
  for (const char* tempo : {"", "\"tempo\":[{\"b\":8,\"bpm\":130,\"ramp\":true},{\"b\":14,\"bpm\":90,\"ramp\":false}],"}) {
    const std::string which = *tempo ? " (the tempo changes)" : "";
    open(tempo);
    song::Song* S = R.S;
    const Value lead = S->clipValue("a1"), was = S->clipValue("d1");
    const double before = apart();
    const size_t steps = S->history().undoSteps().size();
    R.run("d1", "Line up with lead…");
    rest::Sheet* w = rest::findSheet("lineUp");
    check(w != nullptr, "the window opens from the clip's menu");
    if (!w) return;
    R.until([&] { return !Rig::find(w, "Listening…"); });
    check(fm::equal(S->clipValue("d1"), was), "nothing is changed before Line up");
    if (!*tempo) R.shot("lineup_window");
    R.click("Line up");
    R.settle();
    const double after = apart();
    check(after < 20 && before > 50, "the words are on the lead's: " + std::to_string(before) + " ms apart before, " + std::to_string(after) + " after" + which);
    check(fm::equal(S->clipValue("a1"), lead), "the lead is not changed" + which);
    check(R.clip("d1")->warpOn && R.clip("d1")->warp.size() > 10 && S->history().undoSteps().size() == steps + 1, "warp markers in the second clip, one undo step" + which);
    if (gEngine && !*tempo) {
      const files::Pcm a = heardFrom(R, "t1", "a1"), b = heardFrom(R, "t2", "d1");
      const double d = S->tempo.secOf(R.clip("d1")->start) - S->tempo.secOf(R.clip("a1")->start);
      std::vector<float> y((size_t)a.L.size(), 0.f);
      for (size_t i = 0; i < y.size(); ++i) if (const long q = (long)i - std::lround(d * a.sr); q >= 0 && (size_t)q < b.L.size()) y[i] = b.L[(size_t)q];
      double s = 0;
      int n = 0;
      if (a.L.size() > 48000) for (const auto& p : timing::lineUp(timing::framesOf(a.L.data(), nullptr, a.L.size(), a.sr), timing::framesOf(y.data(), nullptr, y.size(), a.sr), .3)) if (p.start) { s += std::fabs(p.from - p.to); ++n; }
      check(n > 10 && s / n < .025, "421Thalamus plays them together (" + std::to_string(n ? s / n * 1000 : 0) + " ms apart in " + std::to_string(n) + " places)");
    }
    // half as tight: the same undo step
    ui::View* sl = nullptr;
    std::function<void(ui::View*)> seek = [&](ui::View* v) { if (v->tip.rfind("100 %: every word", 0) == 0) sl = v; for (auto& q : v->children()) seek(q.get()); };
    seek(w);
    check(sl != nullptr, "there is a slider for how tight");
    if (sl) {
      const SkRect r = sl->winRect();
      R.at(PointerEvent::Move, r.right() - 4, r.centerY());
      R.at(PointerEvent::Down, r.right() - 4, r.centerY());
      R.at(PointerEvent::Move, r.centerX() + 20, r.centerY());
      R.at(PointerEvent::Move, r.centerX(), r.centerY());
      R.frame();
      R.at(PointerEvent::Up, r.centerX(), r.centerY());
      R.settle();
      const double half = apart();
      check(half > before * .3 && half < before * .75, "How tight at half: about half as far apart (" + std::to_string(half) + ")" + which);
      check(S->history().undoSteps().size() == steps + 1, "still one undo step");
      if (!*tempo) R.shot("lineup_half");
    }
    S->undo();
    R.A->edited(true);
    check(fm::equal(S->clipValue("d1"), was) && fm::equal(S->clipValue("a1"), lead), "one Undo brings the clip back" + which);
    R.click("Line up");
    check(S->history().undoSteps().size() == steps + 1 && !fm::equal(S->clipValue("d1"), was), "Line up works again after Undo" + which);
    R.click("Close");
  }
}

// S, T and unsure spots in what was heard; what a lined-up clip keeps; a double worked out from one take
std::vector<float> sungWithS(const std::vector<SungWord>& W, double secs, double pitch, uint32_t seed) {  // an S or a T before every other word
  std::vector<float> x = sung(W, secs, pitch);
  uint32_t r = seed;
  float was = 0;
  for (size_t w = 0; w < W.size(); w += 2) {
    const bool t = w % 4 == 2;
    const double len = t ? .02 : .09;
    for (size_t i = 0, a = (size_t)((W[w].a - len) * 48000); i < (size_t)(len * 48000) && a + i < x.size(); ++i) {
      r = r * 1664525u + 1013904223u;
      const float v = (float)((r >> 8) / 16777216.0 - .5), p = (float)i / (float)(len * 48000);
      x[a + i] += .22f * (v - was) * (t ? std::exp(-5 * p) : std::min({1.f, p * 8, (1 - p) * 8}));
      was = v;
    }
  }
  return x;
}
void testTakes(Rig& R) {
  std::vector<SungWord> A, B;
  double t = .6;
  for (int i = 0; i < 16; ++i) { const double len = .24 + .05 * (i * 3 % 6); A.push_back({t, len, 170 + 25.0 * (i * 5 % 7)}); t += len + (i % 4 == 3 ? .45 : .16); }
  for (int i = 0; i < 16; ++i) { SungWord w = A[(size_t)i]; w.a += .08 * std::sin(i * .7) + .03; B.push_back(w); }
  const double dur = t + .6;
  const auto xa = sungWithS(A, dur, 1, 5), xb = sungWithS(B, dur, 1.02, 9);
  char s[1800];
  std::snprintf(s, sizeof s, R"({"bpm":100,"tracks":[
    {"id":"t1","kind":"audio","name":"Lead","color":"#f72585","vol":0.7,"pan":0,"fx":[],"clips":[{"id":"a1","name":"Lead","buf":"tk1","start":4,"len":%.4f,"off":0,"dur":%.4f}]},
    {"id":"t2","kind":"audio","name":"Take 2","color":"#4cc9f0","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"d1","name":"Take 2","buf":"tk2","start":4,"len":%.4f,"off":0,"dur":%.4f}]},
    {"id":"t3","kind":"audio","name":"Below","color":"#80ed99","vol":0.8,"pan":0,"fx":[],"clips":[]}]})",
    dur * 100 / 60, dur, dur * 100 / 60, dur);
  openTiming(R, s, {{"tk1", xa}, {"tk2", xb}});
  song::Song* S = R.S;
  const auto fa = timing::framesOf(xa.data(), nullptr, xa.size(), 48000, .005, true), fb = timing::framesOf(xb.data(), nullptr, xb.size(), 48000, .005, true);
  int hiss = 0, right = 0;
  for (const auto& p : timing::lineUp(fa, fb, .8)) {
    if (p.kind != timing::Pull::Hiss && p.kind != timing::Pull::Hit) continue;
    ++hiss;
    double best = 9;
    for (size_t w = 0; w < A.size(); w += 2) if (std::fabs(B[w].a - p.from) < .13) best = std::min(best, std::fabs((p.to - A[w].a) - (p.from - B[w].a)));
    right += best < .012 && p.sure;
  }
  check(hiss == 8 && right == 8, "every S and T goes onto the lead's own (" + std::to_string(right) + " of 8 within 12 ms, " + std::to_string(hiss) + " found)");
  {  // an S the lead does not have
    auto xc = xa;
    for (size_t i = (size_t)((A[4].a - .1) * 48000); i < (size_t)(A[4].a * 48000); ++i) xc[i] = 0;
    int unsure = 0, there = 0;
    for (const auto& p : timing::lineUp(timing::framesOf(xc.data(), nullptr, xc.size(), 48000, .005, true), fb, .8)) { unsure += !p.sure; there += !p.sure && std::fabs(p.from - B[4].a) < .15; }
    check(there == 1 && unsure <= 2, "an S that only one of them sings is marked as unsure (" + std::to_string(unsure) + ")");
  }
  auto apart = [&](song::Song& Q, double lead = 0) {
    const auto a = Q.recordingLine("a1"), b = Q.recordingLine("d1");
    double d = 0;
    for (size_t i = 0; i < A.size(); ++i) d += std::fabs(lineAt(b, B[i].a) - lineAt(a, A[i].a) - lead);
    return d / (double)A.size() * 1000;
  };
  const Value was = S->clipValue("d1");
  const double before = apart(*S);
  R.run("d1", "Line up with lead…");
  rest::Sheet* w = rest::findSheet("lineUp");
  if (!w) { check(false, "the window opens"); return; }
  R.until([&] { return !Rig::find(w, "Listening…"); });
  R.click("Line up");
  R.settle();
  R.click("Close");
  const double after = apart(*S);
  const song::Song::LinedUp k = S->linedUpOf("d1");
  check(after < 12 && before > 40, "a second take with S and T: " + std::to_string(before) + " ms apart before, " + std::to_string(after) + " after");
  check(k.spots.size() > 20 && k.tight == 1 && k.leads == std::vector<std::string>{"a1"}, "the clip keeps where its words lie in both recordings (" + std::to_string(k.spots.size()) + ")");
  const size_t steps = S->history().undoSteps().size(), marks = R.clip("d1")->warp.size();
  check(S->tightenLineUp("d1", .5) && S->history().undoSteps().size() == steps + 1, "looser later on: one undo step");
  const double half = apart(*S);
  check(half > before * .35 && half < before * .65, "half as tight: half of its own timing is back (" + std::to_string(half) + " ms)");
  check(S->tightenLineUp("d1", 0) && std::fabs(apart(*S) - before) < 1, "tight 0: as it was sung (" + std::to_string(apart(*S)) + " ms)");
  check(S->tightenLineUp("d1", 1) && std::fabs(apart(*S) - after) < 1 && R.clip("d1")->warp.size() == marks, "and tight again: the same markers, none added");
  size_t word = 0;
  while (word < k.spots.size() && std::fabs(k.spots[word].s - B[7].a) > .02) ++word;
  if (word + 2 < k.spots.size()) {
    const double p0 = lineAt(S->recordingLine("d1"), k.spots[word].s), n0 = lineAt(S->recordingLine("d1"), k.spots[word + 2].s);
    check(S->moveSpot("d1", word, .02) && std::fabs(lineAt(S->recordingLine("d1"), k.spots[word].s) - p0 - .02) < .001 && std::fabs(lineAt(S->recordingLine("d1"), k.spots[word + 2].s) - n0) < 1e-4, "one spot moved by hand by 20 ms: the others stay");
    S->moveSpot("d1", word, 5);
    const auto L = S->recordingLine("d1");
    check(lineAt(L, k.spots[word].s) < lineAt(L, k.spots[word + 1].s) - .003, "it can not be moved across the next one");
    check(S->moveSpot("d1", word, 0) && std::fabs(lineAt(S->recordingLine("d1"), k.spots[word].s) - p0) < 1e-3, "and back to its place");
  } else check(false, "a word's spot is there");
  // the lead goes elsewhere: the next pull follows it
  S->moveClips({{"a1", 4.05}}, false, false);
  S->tightenLineUp("d1", .99);
  check(apart(*S) < 14, "the lead was moved: lined up again it follows (" + std::to_string(apart(*S)) + " ms)");
  {
    Value v;
    std::string err;
    song::Song T;
    check(fm::json::read(fm::json::toText(S->value()), v, err), "the song reads again");
    T.openValue(v, "again");
    const auto q = T.linedUpOf("d1");
    check(q.spots.size() == k.spots.size() && std::fabs(q.spots[3].l - k.spots[3].l) < 1e-5 && T.tightenLineUp("d1", .5), "saved and opened again it can still be made looser");
  }
  while (S->history().undoSteps().size() > steps - 1) S->undo();
  check(fm::equal(S->clipValue("d1"), was), "Undo brings the take back as it was sung");

  // ---- a double from one take
  clipfx::Buf lead;
  lead.ch = {xa};
  timing::DoubleSet set;
  const timing::Doubled one = timing::makeDouble(lead, set), same = timing::makeDouble(lead, set);
  set.seed = 2;
  const timing::Doubled two = timing::makeDouble(lead, set);
  check(one.sound.ch == same.sound.ch && one.sound.ch != two.sound.ch, "the same settings make the same double, another seed another one");
  double lo = 9, hi = 0, off = 0;
  for (const auto& p : one.ties) off = std::max(off, std::fabs(p.d - p.s));
  auto rms = [](const std::vector<float>& x, size_t a, size_t z) { double e = 0; for (size_t i = a; i < z; ++i) e += x[i] * x[i]; return std::sqrt(e / (double)(z - a)); };
  for (const SungWord& q : A) { const size_t a = (size_t)((q.a + .08) * 48000), z = (size_t)((q.a + q.len - .08) * 48000); const double g = rms(one.sound.ch[0], a, z) / rms(xa, a, z); lo = std::min(lo, g); hi = std::max(hi, g); }
  check(one.sound.frames() == xa.size() && lo > .75 && hi < 1.33, "it is as long and as loud as the lead, word by word (" + std::to_string(lo) + " to " + std::to_string(hi) + ")");
  check(one.ties.size() > 20 && off > .003 && off <= .08, "its words are a little beside the lead's (at most " + std::to_string(off * 1000) + " ms)");
  double s0 = 0, s1 = 0;
  for (size_t q = 0; q < A.size(); q += 4) { const size_t a = (size_t)((A[q].a - .07) * 48000), z = (size_t)((A[q].a - .02) * 48000); s0 += rms(xa, a, z); s1 += rms(one.sound.ch[0], a, z); }
  check(s1 < s0 * .72 && s1 > s0 * .3, "S and T are quieter in it (" + std::to_string(s1 / s0) + ")");
  for (float v : one.sound.ch[0]) if (!std::isfinite(v) || std::fabs(v) > 1.5f) { check(false, "a sample that is no sound"); break; }
  clipfx::Buf none;
  none.ch = {std::vector<float>(48000, 0.f)};
  check(timing::makeDouble(none, set).sound.frames() == 48000 && timing::makeDouble(clipfx::Buf{}, set).sound.frames() == 0, "silence and nothing at all are no trouble");
  auto spots = [](const timing::Doubled& d) { std::vector<song::Song::WordSpot> r; for (const auto& p : d.ties) { song::Song::WordSpot q; q.s = p.d; q.l = p.s; q.d = p.d - p.s; q.kind = p.kind; r.push_back(q); } return r; };
  std::string err;
  S->addAudioAs("w1", one.sound.ch[0], one.sound.ch[0], 48000, err);
  S->addAudioAs("w2", two.sound.ch[0], two.sound.ch[0], 48000, err);
  const Value all = S->value();
  const size_t n0 = S->history().undoSteps().size();
  song::Song::NewDouble d1, d2;
  d1.name = "Lead double 1"; d1.buf = "w1"; d1.pan = -.6; d1.spots = spots(one);
  d2.name = "Lead double 2"; d2.buf = "w2"; d2.pan = .6; d2.set.seed = 2; d2.spots = spots(two);
  const auto ids = S->addDoubles("a1", {d1, d2});
  R.A->edited(true);
  R.settle();
  check(ids.size() == 2 && S->tracks.size() == 5 && S->tracks[1].name == "Lead double 1" && S->tracks[2].name == "Lead double 2" && S->tracks[3].id == "t2" && S->history().undoSteps().size() == n0 + 1, "two doubles below the lead, one undo step");
  if (ids.size() != 2) return;
  const song::Clip *L = R.clip("a1"), *D = R.clip(ids[0]);
  check(D && D->start == L->start && D->len == L->len && !D->warpOn && std::fabs(D->gain - L->gain + 7) < 1e-9 && std::fabs(S->tracks[1].pan + .6) < 1e-9, "each lies where the lead lies, quieter and to one side");
  std::string of;
  song::Song::DoubleSetting ds;
  check(S->doubleOf(ids[1], of, ds) && of == "a1" && ds.seed == 2 && !S->doubleOf("a1", of, ds), "a double knows its lead and its settings");
  if (gEngine) {
    const files::Pcm a = heardFrom(R, "t1", "a1"), b = heardFrom(R, S->tracks[1].id, ids[0]);
    double e = 0, f = 0;
    for (float v : a.L) e += v * v;
    for (float v : b.L) f += v * v;
    check(e > 1 && f > e * .08 && f < e * .35, "421Thalamus plays it (" + std::to_string(10 * std::log10(f / e)) + " dB against the lead)");
  }
  check(S->tightenLineUp(ids[0], 1), "a double can be pulled onto the lead like a take");
  {
    const auto a = S->recordingLine("a1"), b = S->recordingLine(ids[0]);
    double d = 0;
    for (const auto& p : one.ties) d = std::max(d, std::fabs(lineAt(b, p.d) - lineAt(a, p.s)));
    check(d < .015, "then its words are on the lead's (" + std::to_string(d * 1000) + " ms at most)");
  }
  d2.set.seed = 1;
  S->addAudioAs("w3", two.sound.ch[0], two.sound.ch[0], 48000, err);
  d2.buf = "w3";
  const size_t n1 = S->history().undoSteps().size();
  check(S->redoDouble(ids[0], d2) && R.clip(ids[0])->buf == "w3" && S->history().undoSteps().size() == n1 + 1 && S->linedUpOf(ids[0]).tight == 1, "other settings: the new sound takes its place, still lined up, one undo step");
  {
    const auto a = S->recordingLine("a1"), b = S->recordingLine(ids[0]);
    double d = 0;
    for (const auto& p : two.ties) d = std::max(d, std::fabs(lineAt(b, p.d) - lineAt(a, p.s)));
    check(d < .015, "its words are on the lead's too (" + std::to_string(d * 1000) + " ms at most)");
  }
  while (S->history().undoSteps().size() > n0) S->undo();
  check(fm::equal(S->value(), all), "Undo takes the doubles away");
  R.A->edited(true);
}

// both windows on a screen with no app around it, as the Tips show them, with the Tips' own song
void testTimingAlone(Rig& R) {
  ui::Window win(R.host, R.app->ui().text());
  win.setTheme(R.app->ui().theme().id);
  auto root = std::make_unique<ui::View>();
  ui::ArrangeScreen* A = root->add<ui::ArrangeScreen>(song::makeSimEngine());
  win.setRoot(std::move(root));
  A->openSong(tips::demoSong());
  tips::fillDemo(*A->song());
  A->edited(true);
  double now = 1;
  auto draw = [&](const char* name) {
    for (int i = 0; i < 20; ++i) { win.prepare(1000, 700, 1, now); now += 1 / 60.0; }
    win.draw(R.surf->getCanvas(), 1000, 700, 1, now);
    if (!name) return;
    SkPixmap pm;
    R.surf->peekPixels(&pm);
    SkFILEWStream f((gOut + "/" + name + ".png").c_str());
    SkPngEncoder::Encode(&f, pm, {});
  };
  auto press = [&](const char* what) {
    for (ui::View* l : win.layers())
      if (ui::View* b = Rig::find(l, what); b && b->enabled()) {
        PointerEvent e;
        e.x = b->winRect().centerX();
        e.y = b->winRect().centerY();
        for (auto k : {PointerEvent::Move, PointerEvent::Down, PointerEvent::Up}) { e.kind = k; e.clicks = 1; win.pointer(e); }
        return true;
      }
    return false;
  };
  song::Song* S = A->song();
  auto id = [&](int track) { return S->tracks[(size_t)track].clips[0].id; };
  std::string said;
  timing::Hooks h;
  h.say = [&](const std::string& t, int) { said = t; };

  auto L = timing::lineUpWindow(A, id(tips::kGuitar), h);
  check(L != nullptr, "without an app: Line up with the lead can be made" + (said.empty() ? "" : ": " + said));
  if (L) {
    win.openLayer(std::move(L), {120, 60}, false, false);
    draw("lineup_alone");
    const size_t steps = S->history().undoSteps().size();
    check(press("Line up") && S->history().undoSteps().size() == steps + 1, "without an app: Line up writes its step at once, with nothing to wait for");
    press("Close");
    draw(nullptr);
    S->undo();
    A->edited(true);
  }
  auto F = timing::followWindow(A, id(tips::kDrums));  // no functions given at all
  check(F != nullptr, "without an app: Make the tempo follow this clip can be made");
  if (F) {
    win.openLayer(std::move(F), {120, 60}, false, false);
    draw("follow_alone");
    std::string head;
    std::function<void(ui::View*)> seek = [&](ui::View* v) { if (const std::string d = v->describe(); d.find(" on average") != std::string::npos) head = d; for (auto& q : v->children()) seek(q.get()); };
    for (ui::View* l : win.layers()) seek(l);  // the last layer may be a tip: the pointer is where the X of the window before was
    check(head.rfind("8 beats, 120 to 1", 0) == 0, "a recording that starts right on its first hit keeps that beat: " + head);
    const size_t steps = S->history().undoSteps().size();
    const bool kept = press("Keep");
    draw(nullptr);
    check(kept && (win.layers().empty() || S->history().undoSteps().size() == steps), "without an app: Keep closes the window or says that there is nothing to change");
  }
  // what is heard late: answers that belong to a clip or a lead that is not there any more
  {
    std::vector<std::function<std::function<void()>()>> jobs;
    timing::Hooks late = h;
    late.background = [&](std::function<std::function<void()>()> w) { jobs.push_back(std::move(w)); };
    auto finish = [&] { auto now = std::move(jobs); jobs.clear(); for (auto& w : now) if (auto then = w()) then(); draw(nullptr); };
    auto head = [&](const char* what) { for (ui::View* l : win.layers()) if (Rig::find(l, what)) return true; return false; };
    auto enabled = [&](const char* what) { for (ui::View* l : win.layers()) if (ui::View* b = Rig::find(l, what)) return b->enabled(); return false; };
    const std::string drums = id(tips::kDrums), guitar = id(tips::kGuitar);
    win.openLayer(timing::followWindow(A, drums, late), {120, 60}, false, false);
    draw(nullptr);
    finish();
    S->setClipGain(drums, -3);  // changed while the window is open
    A->edited(true);
    press("Keep");
    draw(nullptr);
    check(head("Listening…") && !enabled("Keep"), "the clip was changed: Keep waits until it was listened to again");
    const size_t steps = S->history().undoSteps().size();
    press("Keep");
    check(S->history().undoSteps().size() == steps, "and the beats of before are not written into it");
    finish();
    check(!head("Listening…"), "then the beats are there");
    press("Cancel");
    draw(nullptr);

    std::vector<std::string> all;
    for (auto& c : S->tracks[tips::kDrums].clips) all.push_back(c.id);
    double at = 4000;
    for (auto& k : all) S->editClip(k, "Move", [&](Value& c) { c = fm::objWith(c, fm::key("start"), Value::num(at += 100)); return true; });
    A->edited(true);
    win.openLayer(timing::lineUpWindow(A, guitar, late), {120, 60}, false, false);
    draw(nullptr);
    const auto first = std::move(jobs);
    jobs.clear();
    const std::string drumsName = S->tracks[tips::kDrums].name;
    bool picked = false;
    for (const song::Track& t : S->tracks) if (!picked) picked = press((t.name + " ▾").c_str());
    draw(nullptr);
    picked = picked && press(drumsName.c_str());
    draw(nullptr);
    check(picked && head("No lead here"), std::string("a lead with no sound where the clip plays is said so") + (picked ? "" : " (not picked)"));
    for (auto& w : first) if (auto then = w()) then();
    draw(nullptr);
    check(head("No lead here") && !enabled("Line up"), "what was heard of the lead before comes too late and changes nothing");
    press("Close");
    draw(nullptr);
    while (S->history().undoSteps().size() > steps - 1 && S->undo()) {}
    A->edited(true);
  }
  S->lockClips({id(tips::kGuitar), id(tips::kDrums)}, true);
  check(!timing::lineUpWindow(A, id(tips::kGuitar), h) && !timing::followWindow(A, id(tips::kDrums), h), "a locked clip is neither lined up nor moved for the tempo");
  check(!timing::lineUpWindow(A, id(tips::kBass), h) && !said.empty(), "without an app: a clip with notes is turned down with the reason");
}

// the Double tab of the clip editor: one click makes two doubles or lines up the other takes; lines are dragged, orange ones checked
void testDoubleTab(Rig& R) {
  std::vector<SungWord> A, B;
  double t = .6;
  for (int i = 0; i < 16; ++i) { const double len = .24 + .05 * (i * 3 % 6); A.push_back({t, len, 170 + 25.0 * (i * 5 % 7)}); t += len + (i % 4 == 3 ? .45 : .16); }
  for (int i = 0; i < 16; ++i) { SungWord w = A[(size_t)i]; w.a += .08 * std::sin(i * .7) + .03; B.push_back(w); }
  const double dur = t + .6;
  auto xa = sungWithS(A, dur, 1, 5);
  const auto xb = sungWithS(B, dur, 1.02, 9);
  std::vector<float> beat(xa.size(), 0.f);
  for (size_t k = 0; k + 24000 < beat.size(); k += 24000) for (size_t i = 0; i < 6000; ++i) beat[k + i] = .6f * (float)(std::sin(i * .008) * std::exp(-(double)i / 1500));
  for (size_t i = (size_t)((A[4].a - .1) * 48000); i < (size_t)(A[4].a * 48000); ++i) xa[i] = 0;  // an S that only the other take has
  char s[2200];
  const double L = dur * 100 / 60;
  std::snprintf(s, sizeof s, R"({"bpm":100,"tracks":[
    {"id":"t0","kind":"audio","name":"Drums","color":"#f9a03f","vol":0.7,"pan":0,"fx":[],"clips":[{"id":"k1","name":"Drums","buf":"db3","start":0,"len":%.4f,"off":0,"dur":%.4f}]},
    {"id":"t1","kind":"audio","name":"Vocal","color":"#3b6fc0","vol":0.7,"pan":0,"fx":[],"clips":[{"id":"a1","name":"Vocal","buf":"db1","start":0,"len":%.4f,"off":0,"dur":%.4f}]},
    {"id":"t2","kind":"audio","name":"Vocal take 2","color":"#4cc9f0","vol":0.8,"pan":0,"fx":[],"clips":[{"id":"d1","name":"Take 2","buf":"db2","start":0,"len":%.4f,"off":0,"dur":%.4f}]}]})", L, dur, L, dur, L, dur);
  openTiming(R, s, {{"db1", xa}, {"db2", xb}, {"db3", beat}});
  using MB = rest::ModeBar;
  using DB = rest::DoubleBar;
  MB* M = rest::clipModes();
  DB* D = rest::doubleBar();
  song::Song* S = R.S;
  auto wait = [&] { R.settle(); R.until([&] { return !D->busy(); }); R.settle(.4); };
  auto steps = [&] { return S->history().undoSteps().size(); };
  auto drag = [&](float x0, float x1, float y) {
    const SkRect q = R.A->timeline()->winRect();
    R.at(PointerEvent::Move, q.left() + x0, q.top() + y);
    R.at(PointerEvent::Down, q.left() + x0, q.top() + y);
    if (x0 != x1) for (int i = 1; i <= 4; ++i) R.at(PointerEvent::Move, q.left() + x0 + (x1 - x0) * i / 4, q.top() + y);
    R.at(PointerEvent::Up, q.left() + x1, q.top() + y);
    R.settle();
  };
  const Value all = S->value();
  R.run("a1", "Double vocal…");
  wait();
  check(M->mode() == MB::Double && D->clipId() == "a1" && !D->hidden() && D->lanes().empty() && D->source() == DB::Worked, "Double vocal opens the tab");
  R.shot("double_empty");
  const size_t n0 = steps();
  R.clickAt(Rig::find(D, "Double it")->winRect().centerX(), D->winRect().centerY());
  wait();
  check(S->tracks.size() == 5 && D->lanes().size() == 2 && steps() == n0 + 1 && M->mode() == MB::Double && D->clipId() == "a1", "one click: two doubles, one undo step, the tab stays open");
  check(!Rig::find(D, "Double it") && S->tracks[2].pan < -.5 && S->tracks[3].pan > .5, "left and right, and the button is gone");
  R.shot("double_made");
  if (D->lanes().size() != 2) return;
  const std::string one = D->lanes()[0].id;
  std::vector<ui::Slider*> K;
  std::function<void(ui::View*)> seek = [&](ui::View* v) { if (v->describe() == "Slider" && !v->hidden()) K.push_back(static_cast<ui::Slider*>(v)); for (auto& c : v->children()) seek(c.get()); };
  seek(D);
  check(K.size() == 4, "Tight, Level, Width and Soften S");
  if (K.size() != 4) return;
  auto pull = [&](ui::Slider* q, float to) {
    const SkRect r = q->winRect(), b = q->bar();
    const float y = r.centerY(), x0 = r.left() + b.left() + 2 + (b.width() - 4) * q->value(), x1 = r.left() + b.left() + 2 + (b.width() - 4) * to;
    R.at(PointerEvent::Move, x0, y);
    R.at(PointerEvent::Down, x0, y);
    for (int i = 1; i <= 4; ++i) { R.at(PointerEvent::Move, x0 + (x1 - x0) * i / 4, y); R.frame(); }
    R.at(PointerEvent::Up, x1, y);
    wait();
  };
  size_t n = steps();
  pull(K[2], .3f);
  check(std::fabs(std::fabs(S->tracks[2].pan) - .3) < .06 && S->tracks[2].pan < 0 && S->tracks[3].pan > 0 && steps() == n + 1, "Width: both nearer to the middle, one undo step (" + std::to_string(S->tracks[2].pan) + ")");
  n = steps();
  pull(K[1], .5f);
  check(std::fabs(R.clip(one)->gain - R.clip("a1")->gain + 12) < 1.5 && steps() == n + 1, "Level: " + std::to_string(R.clip(one)->gain) + " dB");
  n = steps();
  const std::string buf = R.clip(one)->buf;
  auto slack = [&] { double d = 0; for (const auto& m : D->lanes()[0].marks) d += std::fabs(m.own - m.lead); return d / (double)D->lanes()[0].marks.size() * 1000; };
  const double loose = slack();
  pull(K[0], 1);
  check(R.clip(one)->buf != buf && steps() == n + 1 && slack() < loose * .7, "Tight: sung anew and closer, one undo step (" + std::to_string(loose) + " to " + std::to_string(slack()) + " ms)");
  n = steps();
  pull(K[3], 1);
  std::string of;
  song::Song::DoubleSetting ds;
  check(S->doubleOf(one, of, ds) && ds.soft > 16 && steps() == n + 1, "Soften S");
  // a line by hand
  size_t w = 0;
  { const auto& m = D->lanes()[0].marks; const float mid = R.A->timeline()->frame().width() / 2; for (size_t i = 1; i + 1 < m.size(); ++i) if (std::fabs(D->markX(0, i) - mid) < std::fabs(D->markX(0, w) - mid) && m[i + 1].own - m[i].own > .1 && m[i].own - m[i - 1].own > .1) w = i; }
  const double at = D->lanes()[0].marks[w].own;
  const float x0 = D->markX(0, w), y = D->laneRect(0).bottom() - 12;
  n = steps();
  drag(x0, x0 + 8, y);
  check(std::fabs(D->markX(0, w) - x0 - 8) < 1.5f && steps() == n + 1, "a line is dragged: its word goes along, one undo step");
  drag(D->markX(0, w), D->markX(0, w), y);
  { const SkRect q = R.A->timeline()->winRect(); R.clickAt(q.left() + D->markX(0, w), q.top() + y, 0, 2); R.settle(); }
  check(std::fabs(D->lanes()[0].marks[w].own - at) < .002, "a double-click puts it back");
  const int tr = D->lanes()[0].track;
  { const SkRect q = R.A->timeline()->winRect(), l = D->laneRect(0); R.clickAt(q.left() + std::max(0.f, l.left()) + 12, q.top() + l.top() + 24); R.settle(); }
  check(S->tracks[(size_t)tr].mute && D->lanes()[0].mute, "a click on its name: off");
  R.shot("double_set");
  M->open(MB::All, "a1");
  R.settle();
  M->open(MB::Double, one);
  R.settle();
  check(M->mode() == MB::Double && D->clipId() == "a1" && D->lanes().size() == 2, "opened from a double, it shows the lead with its doubles");
  while (steps() > n0) S->undo();
  R.A->edited(true);
  wait();
  check(fm::equal(S->value(), all) && D->lanes().empty() && Rig::find(D, "Double it"), "Undo takes it all back, the button is there again");
  // the other takes
  D->setSource(DB::Takes);
  wait();
  check(D->lanes().size() == 1 && D->lanes()[0].id == "d1" && D->lanes()[0].use && !D->lanes()[0].lined && D->state() == "1 take found, not lined up yet", "My other takes: take 2 is found, the drums are not taken for one");
  R.shot("double_takes");
  if (D->lanes().size() != 1) return;
  R.clickAt(Rig::find(D, "Line up")->winRect().centerX(), D->winRect().centerY());
  wait();
  check(D->lanes()[0].lined && steps() == n0 + 1 && slack() < 5 && D->unsure() >= 1, "Line up: every word on the lead, " + std::to_string(D->unsure()) + " unsure");
  check(D->state().find("Check orange") != std::string::npos, "it says so: " + D->state());
  R.shot("double_lined");
  { const SkRect q = R.A->timeline()->winRect(); R.at(PointerEvent::Move, q.left() + D->markX(0, 3), q.top() + D->laneRect(0).bottom() - 12); R.settle(); }
  { const std::string h = D->hint({D->markX(0, 3), D->laneRect(0).bottom() - 12}); check(h.find("Drag a line") == 0 && h.find("orange") != std::string::npos && h.find("Double-click") != std::string::npos, "the bottom line names what a line can do"); }
  R.shot("double_hint");
  size_t u = 0;
  while (u + 1 < D->lanes()[0].marks.size() && !D->lanes()[0].marks[u].unsure) ++u;
  const int before = D->unsure();
  drag(D->markX(0, u), D->markX(0, u), D->laneRect(0).bottom() - 12);
  check(D->unsure() == before - 1, "a click on an orange line: it is right");
  K.clear();
  seek(D);
  if (K.size() == 4) {
    n = steps();
    pull(K[3], .5f);
    check(R.val("d1").get("cd").get("sp").get("rp").get("ess").get("p").get("r").num() > 7 && steps() == n + 1, "Soften S of a take: its clip's De-ess");
    pull(K[0], .5f);
    check(std::fabs(S->linedUpOf("d1").tight - .5) < .06, "Tight of a take");
    check(D->state().find("50 % tight") != std::string::npos || D->unsure(), "half tight is not called lined up: " + D->state());
  }
  const int W = R.W, H = R.H;
  R.W = 1000;
  R.H = 640;
  R.surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(R.W, R.H, SkColorSpace::MakeSRGB()));
  R.app->devicesDock()->setHidden(true);
  R.settle(.5);
  R.shot("double_small");
  R.app->devicesDock()->setHidden(false);
  const SkRect bar = D->winRect(), room = R.A->timeline()->winRect();
  check(bar.left() >= room.left() - 1 && bar.right() <= room.right() + 1, "in a small window the bar has room (" + std::to_string(bar.width()) + " of " + std::to_string(room.width()) + ")");
  R.W = W;
  R.H = H;
  R.surf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(R.W, R.H, SkColorSpace::MakeSRGB()));
  R.settle(.3);
  M->close();
  R.settle();
  check(M->mode() == MB::None && D->hidden(), "closed");
}
