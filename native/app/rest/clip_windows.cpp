// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: the windows the clip's right-click menu opens, as in the old web app: Convert to MIDI (#a2m) and Slice (FTSL).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

#include "../../engine/jobs/aj_listen.h"
#include "arrange/arrange.h"
#include "clipfx/panel.h"
#include "cmds/more_commands.h"
#include "core/note_name.h"
#include "devices/catalog.h"
#include "devices/song_link.h"
#include "edits.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPath.h"
#include "json.h"
#include "rest/analysis.h"
#include "rest/audio_notes.h"
#include "rest/clip_menu.h"
#include "rest/rest.h"
#include "rest/rest_util.h"
#include "rest/slice_cuts.h"
#include "scene.h"

namespace fn::rest {
using fm::Value;
using ui::Label;
using ui::MenuItem;

namespace {
SkPaint fillOf(SkColor c) { SkPaint p; p.setAntiAlias(true); p.setColor(c); return p; }

// a picture that takes the pointer: `fn` draws, `press` gets every event with the position in the picture
class Canvas : public ui::View {
 public:
  Canvas(float w, float h) { width(w); height(h); clips = true; }
  std::function<void(SkCanvas*, const SkRect&, const Ctx&)> draw;
  std::function<bool(const PointerEvent&, SkPoint)> press;
  std::function<bool()> step;  // while animate() runs; false = done
  void paint(SkCanvas* c, const Ctx& x) override {
    c->drawRoundRect(bounds(), ui::ctlCorner(6), ui::ctlCorner(6), fillOf(ui::wellBody(0xff0b0c10)));
    if (draw) draw(c, bounds(), x);
  }
  bool pointer(const PointerEvent& e, SkPoint p) override { return press && press(e, p); }
  bool tick(double) override { const bool more = step && step(); invalidate(); return more; }
};

// "Name  [value v]": a button that opens the choices
class Pick : public ui::View {
 public:
  using Items = std::vector<std::pair<std::string, std::string>>;  // key, shown name
  Pick(const std::string& name, std::function<Items()> items, std::string now, std::function<void(const std::string&)> f) : fItems(std::move(items)), fNow(std::move(now)), fF(std::move(f)) {
    row().alignItems(1).gap(6);
    if (!name.empty()) add<Label>(name, 1, Label::Lab)->lines(1).shrink(0);
    fB = add<ui::Button>("", [this] {
      std::vector<MenuItem> m;
      for (auto& [k, l] : fItems()) { MenuItem i; i.label = l; i.check = true; i.checked = k == fNow; i.run = [this, k = k] { set(k); fF(k); }; m.push_back(i); }
      const SkRect r = fB->winRect();
      ui::openMenu(*window(), m, {r.left(), r.bottom() + 4});
    })->drop();
    set(fNow);
  }
  void set(const std::string& k) {
    fNow = k;
    for (auto& [a, l] : fItems()) if (a == k) fB->setText(l + " ▾");
  }
  const std::string& now() const { return fNow; }

 private:
  std::function<Items()> fItems;
  std::string fNow;
  std::function<void(const std::string&)> fF;
  ui::Button* fB;
};

void drawWave(SkCanvas* c, const SkRect& r, const std::vector<float>& x, size_t a, size_t n, SkColor col) {
  if (!n) return;
  const SkPaint p = fillOf(col);
  const int w = (int)r.width();
  for (int i = 0; i < w; ++i) {
    const size_t s0 = a + n * i / w, s1 = std::max(s0 + 1, a + n * (i + 1) / w), st = std::max<size_t>(1, (s1 - s0) / 32);
    float lo = 0, hi = 0;
    for (size_t k = s0; k < s1 && k < x.size(); k += st) { lo = std::min(lo, x[k]); hi = std::max(hi, x[k]); }
    c->drawRect(SkRect::MakeLTRB(r.left() + i, r.centerY() - std::max(.5f, hi * r.height() * .46f), r.left() + i + 1, r.centerY() + std::max(.5f, -lo * r.height() * .46f)), p);
  }
}

// =================================================================================================== Convert to MIDI
A2mSettings gA2m;  // the last used settings stay while the app runs
std::string gA2mDest = "new";

class AudioToMidi : public Sheet {
 public:
  AudioToMidi(AppCore& app, const std::string& id) : Sheet("Audio to MIDI", 860), fApp(app), fId(id) {
    song::Song* S = songOf(app);
    int t, c;
    S->findClip(id, t, c);
    const song::Clip& k = S->tracks[t].clips[c];
    fName = k.name.empty() ? S->tracks[t].name : k.name;
    fTrack = S->tracks[t].id;
    fStart = k.start;
    fH.len = k.len;
    fH.spb = S->tempo.span(k.start, k.start + k.len) / std::max(1e-6, k.len);  // the clip's own tempo (its mean when it changes inside)
    P = gA2m;
    View* top = body->add<View>();
    top->row().alignItems(1).gap(4);
    for (auto [m, l] : {std::pair{"melody", "Melody"}, {"chords", "Chords"}, {"drums", "Drums"}})
      fModes.push_back({m, top->add<ui::Button>(l, [this, m = std::string(m)] { P.mode = m; if (m == "drums") { P.inst = "drums"; fInst->set("drums"); } sliders(); detect(); })});
    top->add<Label>(fName, 2, Label::Lab)->typed().lines(1);
    top->add<View>()->grow();
    fRoll = top->add<ui::SignView>(ui::Sign::Roll, 18);
    fRoll->run(true);
    fCount = top->add<Label>("Analysing…", 2, Label::Ink);
    View* mid = body->add<View>();
    mid->row().gap(10);
    fPic = mid->add<Canvas>(550.f, 400.f);
    fPic->draw = [this](SkCanvas* cv, const SkRect& r, const Ctx& x) { paintNotes(cv, r, x); };
    fPic->step = [this] { return fPlay > 0 && now() - fPlay < fH.len * fH.spb ? true : (fPlay = 0, false); };
    fSide = mid->add<View>();
    fSide->width(272).gap(3);
    View* f = body->add<View>();
    f->row().alignItems(1).gap(6);
    for (auto [m, l] : {std::pair{"orig", "▶ Original"}, {"midi", "▶ MIDI"}, {"both", "▶ Both"}, {"stop", "■"}})
      f->add<ui::Button>(l, [this, m = std::string(m)] { preview(m); });
    fInst = f->add<Pick>("", [] {
      Pick::Items o;
      for (const char* k : {"pluck", "keys", "saw", "square", "pad", "strings", "bass", "sub", "acid", "plant", "drums"})
        if (auto* d = dev::Catalog::get().inst(k)) o.push_back({k, d->name});
      return o;
    }, P.inst, [this](const std::string& k) { P.inst = k; });
    fInst->tip = "Instrument for the preview and the new track";
    f->add<View>()->grow();
    bool there = false;
    for (auto& t : S->tracks) there |= t.id == gA2mDest;
    fDest = f->add<Pick>("", [ap = &app] {
      Pick::Items o{{"new", "New instrument track"}};
      for (auto& t : songOf(*ap)->tracks) if (t.kind == "inst") o.push_back({t.id, t.name});
      return o;
    }, there ? gA2mDest : "new", [](const std::string& k) { gA2mDest = k; });
    fDest->tip = "Where MIDI goes";
    f->add<ui::Button>("Create MIDI clip", [this] { create(); })->setOn(true);
    sliders();
  }
  ~AudioToMidi() override { fApp.arrangement()->engine().previewStop(); }
  std::string describe() const override { return "Convert to MIDI"; }
  const std::vector<HeardNote>& notes() const { return fN; }

  void listen(std::shared_ptr<const clipfx::Buf> b) {
    song::Song* S = songOf(fApp);
    int t, c;
    S->findClip(fId, t, c);
    const song::Clip& k = S->tracks[t].clips[c];
    fPart = b->slice((size_t)(k.off * 60 / S->bpm * b->sr), (size_t)(k.len * fH.spb * b->sr));
    // the window may be closed by then, and another one stand at its address: View::alive() alone would take that one for it
    background(fApp, [this, life = std::weak_ptr<int>(fLife), part = fPart, spb = fH.spb, len = fH.len]() -> std::function<void()> {
      auto h = std::make_shared<Heard>(hear(part.ch, part.sr, spb, len));
      return [this, life, h] { if (!life.expired()) { fRoll->rest(); fH = std::move(*h); detect(); } };
    });
  }

 private:
  std::shared_ptr<int> fLife = std::make_shared<int>(0);  // gone with the window
  void detect() {
    gA2m = P;
    for (auto& [m, b] : fModes) b->setOn(m == P.mode);
    if (fH.a.F < 1) return;
    fN = audioNotes(fH, P, &fCurve);
    fCount->setText(std::to_string(fN.size()) + (fN.size() == 1 ? " note" : " notes"));
    fPic->invalidate();
  }
  void slider(const char* name, double& v, double lo, double hi, double step, const char* unit, const char* hint) {
    View* r = fSide->add<View>();
    r->row().alignItems(1).height(22).gap(6);
    r->tip = hint;
    r->add<Label>(name, 1, Label::Lab)->lines(1).width(104);
    ui::Slider* s = r->add<ui::Slider>(104.f);
    Label* o = r->add<Label>("", 1, Label::Ink);
    o->lines(1).width(50);
    auto show = [o, unit](double x) { o->setText(std::to_string((int)std::lround(x)) + unit); };
    s->setValue((float)((v - lo) / (hi - lo)));
    s->defaultValue = s->value();
    show(v);
    s->onChange = [this, &v, lo, hi, step, show](float x) { v = std::round((lo + x * (hi - lo)) / step) * step; show(v); detect(); };
  }
  void check(const char* name, bool& v, const char* hint, bool rebuild = false) {
    View* r = fSide->add<View>();
    r->row().alignItems(1).height(22).gap(6);
    r->tip = hint;
    r->add<ui::Toggle>(v, [this, &v, rebuild](bool on) { v = on; detect(); if (rebuild) sliders(); });
    r->add<Label>(name, 1, Label::Lab)->lines(1);
  }
  void choice(const char* name, std::string& v, Pick::Items items, bool rebuild = false) {
    fSide->add<Pick>(name, [items] { return items; }, v, [this, &v, rebuild](const std::string& k) { v = k; detect(); if (rebuild) sliders(); });
  }
  void sliders() {
    fSide->clearChildren();
    const bool drums = P.mode == "drums";
    fSide->add<Label>("Detection", 2, Label::Ink, 600);
    slider("Gate", P.thr, -80, -10, 1, " dB", "Quieter parts than this are ignored");
    if (P.mode == "melody") {
      slider("Pitch confidence", P.conf, 5, 80, 1, " %", "Higher accepts more uncertain pitches (noisy, breathy)");
      slider("Onset split", P.onset, 5, 100, 1, " %", "How easily a new attack starts a new note");
      slider("Pitch smoothing", P.smooth, 0, 8, 1, "", "Median smoothing of pitch curve");
    } else if (P.mode == "chords") {
      slider("Max notes", P.poly, 1, 8, 1, "", "Notes per chord");
      slider("Note threshold", P.peak, 5, 90, 1, " %", "How strong a pitch must be compared to the loudest");
      slider("Overtone removal", P.harm, 0, 100, 1, " %", "Removes octaves and fifths that are just overtones");
    } else slider("Hit sensitivity", P.onset, 5, 100, 1, " %", "Higher finds more hits");
    if (!drums) {
      slider("Lowest note", P.lo, 24, 84, 1, "", "");
      slider("Highest note", P.hi, 48, 108, 1, "", "");
      if (P.mode == "melody") check("Fix octave jumps", P.oct, "Folds short octave errors back");
      slider("Shortest note", P.minL, 10, 400, 5, " ms", "");
      slider("Merge gaps", P.merge, 0, 300, 5, " ms", "Joins the same pitch across short gaps");
    }
    fSide->add<Label>("Clean-up", 2, Label::Ink, 600);
    choice("Quantize", P.q, {{"off", "Off"}, {"1/4", "1/4"}, {"1/8", "1/8"}, {"1/16", "1/16"}, {"1/32", "1/32"}, {"1/8T", "1/8 triplet"}, {"1/16T", "1/16 triplet"}});
    slider("Strength", P.qs, 0, 100, 5, " %", "");
    if (!drums) {
      check("Quantize note ends", P.qe, "");
      check("Legato (fill gaps)", P.legato, "");
      check("Snap to key", P.keySnap, "", true);
      if (P.keySnap) {
        Pick::Items keys;
        for (int i = 0; i < 12; ++i) keys.push_back({std::to_string(i), noteClass(i)});
        fSide->add<Pick>("Key", [keys] { return keys; }, std::to_string(P.key), [this](const std::string& k) { P.key = std::atoi(k.c_str()); detect(); });
        choice("Scale", P.scale, {{"major", "Major"}, {"minor", "Minor"}, {"dorian", "Dorian"}, {"phrygian", "Phrygian"}, {"harmonic", "Harmonic minor"}, {"penta", "Pentatonic minor"}});
      }
      slider("Pitch", P.tr, -24, 24, 1, " st", "");
    }
    fSide->add<Pick>("Velocity", [] { return Pick::Items{{"dyn", "From loudness"}, {"fix", "Fixed"}}; }, P.dyn ? "dyn" : "fix",
                     [this](const std::string& k) { P.dyn = k == "dyn"; detect(); sliders(); });
    if (!P.dyn) slider("Level", P.velf, 10, 127, 1, "", "");
    for (auto& [m, b] : fModes) b->setOn(m == P.mode);
  }
  void paintNotes(SkCanvas* cv, const SkRect& r, const Ctx& x) {
    const float w = r.width(), top = 60;
    auto px = [&](double b) { return (float)(b / fH.len * w); };
    drawWave(cv, SkRect::MakeWH(w, 54), fH.x, 0, fH.x.size(), 0xff4cc9f0);
    int lo = 34, hi = 46;
    if (P.mode != "drums") {
      lo = (int)P.lo; hi = fN.empty() ? (int)std::min(P.hi, P.lo + 36) : (int)P.lo + 12;
      for (auto& n : fN) { lo = std::min(lo, n.p); hi = std::max(hi, n.p); }
      --lo; ++hi;
    }
    const float rh = (r.height() - top - 4) / (float)(hi - lo + 1);
    auto y = [&](double p) { return top + (float)(hi - p) * rh; };
    for (int p = lo; p <= hi; ++p) {
      const int k = p % 12;
      const bool black = k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
      cv->drawRect(SkRect::MakeXYWH(0, y(p), w, rh - 1), fillOf(black ? 0x05ffffff : 0x0bffffff));
      if (k == 0 && rh > 6) drawText(cv, x, noteName(p), 3, y(p) + rh - 2, 9, 0xff6c6f7a);
    }
    const double G = gridBeats(P.q) > 0 ? gridBeats(P.q) : .25;
    for (int i = 0; i * G <= fH.len; ++i) {
      const double b = i * G;
      const bool beat = std::fabs(b - std::round(b)) < 1e-6, bar = beat && std::lround(b) % 4 == 0;
      if (beat || px(G) > 3) cv->drawRect(SkRect::MakeXYWH(px(b), top, 1, r.height() - top), fillOf(bar ? 0x2effffff : beat ? 0x14ffffff : 0x09ffffff));
    }
    if (P.mode == "melody" && !fCurve.empty()) {
      SkPath path;
      bool pen = false;
      const double fs = fH.a.H / fH.sr / fH.spb;
      for (size_t f = 0; f < fCurve.size(); ++f) {
        if (std::isnan(fCurve[f])) { pen = false; continue; }
        const float X = px(f * fs), Y = y(fCurve[f]) + rh / 2;
        if (pen) path.lineTo(X, Y); else path.moveTo(X, Y);
        pen = true;
      }
      SkPaint l = fillOf(0xbff5c84c);
      l.setStyle(SkPaint::kStroke_Style);
      l.setStrokeWidth(1.2f);
      cv->drawPath(path, l);
    }
    for (auto& n : fN) {
      const float hsv[3] = {(float)(150 - n.v * 120), .75f, (float)(.65 + n.v * .3)};
      cv->drawRoundRect(SkRect::MakeXYWH(px(n.s), y(n.p) + 1, std::max(2.f, px(n.l)), std::max(2.f, rh - 2)), ui::markCorner(2), ui::markCorner(2), fillOf(SkHSVToColor(hsv)));
    }
    if (fPlay > 0) cv->drawRect(SkRect::MakeXYWH(px((now() - fPlay) / fH.spb), 0, 1.5f, r.height()), fillOf(0xffffffff));
  }
  void play(const std::vector<float>& L, const std::vector<float>& R, double sr) {
    fApp.arrangement()->engine().previewStop();
    fApp.arrangement()->engine().preview(L, R, sr);
    fPlay = now();
    fPic->animate();
  }
  void preview(const std::string& k) {
    song::Engine& e = fApp.arrangement()->engine();
    const int gen = ++fGen;
    e.previewStop();
    fPlay = 0;
    fPic->invalidate();
    if (k == "stop" || !fPart.frames()) return;
    if (k == "orig") { play(fPart.ch[0], fPart.ch.size() > 1 ? fPart.ch[1] : std::vector<float>(), fPart.sr); return; }
    const dev::DeviceDef* d = dev::Catalog::get().inst(P.inst);
    if (!d || fN.empty()) { note->setText("No notes to play yet"); return; }
    // the notes on the picked instrument: a song of one track, rendered by the engine
    Value song;
    std::string err;
    const std::string head = "{\"bpm\":" + fm::json::toText(Value::num(60 / fH.spb)) + ",\"tracks\":[{\"id\":\"a2m\",\"kind\":\"inst\",\"vol\":1,\"pan\":0,\"fx\":[],\"inst\":" +
                             fm::json::toText(dev::newInst(*d)) + ",\"clips\":[{\"id\":\"n\",\"start\":0,\"off\":0,\"len\":" + fm::json::toText(Value::num(fH.len)) +
                             ",\"notes\":" + fm::json::toText(notesOf(fN)) + "}]}]}";
    if (!fm::json::read(head, song, err)) return;
    fm::scene::Options o;
    song::Engine::BounceJob j;
    j.scene = fm::json::toText(fm::objWith(fm::scene::build(song, o), fm::key("master"), Value::num(1)));
    const std::string work = (std::filesystem::temp_directory_path() / "fortuan-render").string();
    std::error_code ec;
    std::filesystem::create_directories(work, ec);
    j.out = work + "/a2m.wav";
    j.to = fH.len;
    j.tail = 1;
    note->setText("Rendering notes…");
    bouncePending(fApp, 1);
    AppCore* ap = &fApp;
    e.bounce(j, work, [this, ap, life = std::weak_ptr<int>(fLife), gen, both = k == "both", out = j.out](bool ok, std::string res) {
      bouncePending(*ap, -1);
      if (life.expired() || gen != fGen) return;
      files::Pcm a;
      std::string err;
      if (!ok || !files::readAudio(out, a, err)) { note->setText("Could not play notes: " + (ok ? err : res)); return; }
      note->setText("");
      if (a.R.empty()) a.R = a.L;
      if (both) for (size_t i = 0; i < a.L.size(); ++i) {
        const double at = i / a.sr * fPart.sr;
        const size_t q = (size_t)at;
        const float f = (float)(at - q);
        if (q + 1 >= fPart.frames()) break;
        auto mix = [&](const std::vector<float>& c) { return .6f * (c[q] * (1 - f) + c[q + 1] * f); };
        a.L[i] += mix(fPart.ch[0]);
        a.R[i] += mix(fPart.ch.back());
      }
      play(a.L, a.R, a.sr);
    });
  }
  void create() {
    song::Song* S = songOf(fApp);
    if (fN.empty()) { note->setText("No notes found. Lower the gate or the thresholds."); return; }
    const size_t steps = S->history().undoSteps().size();
    int t = fDest->now() == "new" ? -1 : S->trackIndex(fDest->now());
    if (t < 0) {
      fApp.arrangement()->selTrack = S->trackIndex(fTrack);  // right below the audio
      t = cmds::addInstrumentTrack(fApp, P.inst);
      if (t < 0) return;
    }
    const bool made = fDest->now() == "new";
    const Value notes = notesOf(fN);
    const std::string cid = fm::edits::newId();
    S->editTrack(t, "Convert to MIDI", [&](Value& v) {
      fm::ObjBuilder c;
      c.set(fm::key("id"), Value::str(cid));
      c.set(fm::key("name"), Value::str(fName + " MIDI"));
      c.set(fm::key("start"), Value::num(fStart));
      c.set(fm::key("len"), Value::num(fH.len));
      c.set(fm::key("off"), Value::num(0));
      c.set(fm::key("notes"), notes);
      std::vector<Value> cl;
      for (size_t i = 0; i < v.get("clips").size(); ++i) cl.push_back(v.get("clips").at(i));
      cl.push_back(c.build());
      v = fm::objWith(v, fm::key("clips"), fm::makeArr(std::move(cl)));
      if (made) v = fm::objWith(v, fm::key("name"), Value::str(fName + " (MIDI)"));
      return true;
    });
    S->squashSince(steps, "Convert to MIDI");
    AppCore* app = &fApp;
    const std::string msg = "Created a MIDI clip with " + std::to_string(fN.size()) + " notes on " + S->tracks[t].name;
    close();
    app->arrangement()->edited(true);
    app->arrangement()->select({cid}, false);
    app->ui().notify(msg, 1);
  }
  AppCore& fApp;
  std::string fId, fName, fTrack;
  double fStart = 0, fPlay = 0;
  int fGen = 0;
  A2mSettings P;
  Heard fH;
  clipfx::Buf fPart;
  std::vector<HeardNote> fN;
  std::vector<float> fCurve;
  std::vector<std::pair<std::string, ui::Button*>> fModes;
  Canvas* fPic = nullptr;
  View* fSide = nullptr;
  ui::SignView* fRoll = nullptr;
  Label* fCount = nullptr;
  Pick *fInst = nullptr, *fDest = nullptr;
};

// =================================================================================================== Slice
class Slicer : public Sheet {
 public:
  Slicer(AppCore& app, const std::string& id, std::shared_ptr<const clipfx::Buf> b) : Sheet("Slice audio", 720), fApp(app) {
    fK.take(app, id, std::move(b));
    View* r = body->add<View>();
    r->row().alignItems(1).gap(12);
    r->add<Pick>("Cut at", [own = !fK.own.empty()] {
      Pick::Items v{{"hits", "Hits"}, {"grid", "Beat grid"}, {"equal", "Equal parts"}};
      if (own) v.insert(v.begin(), {"file", "Slices of file"});
      return v;
    }, fK.mode, [this](const std::string& k) { fK.mode = k; find(); });
    fGridV = r->add<Pick>("Every", [] { return Pick::Items{{"0.25", "1/16"}, {"0.5", "1/8"}, {"1", "1/4"}, {"2", "1/2"}, {"4", "1 bar"}}; }, "0.5", [this](const std::string& k) { fK.grid = std::atof(k.c_str()); find(); });
    fPartsV = r->add<View>();
    fPartsV->row().alignItems(1).gap(6);
    fPartsV->add<Label>("Parts", 1, Label::Lab);
    ui::NumberField* n = fPartsV->add<ui::NumberField>(8, 2, 64, "", 0);
    n->step = 1;
    n->width(52);
    n->onChange = [this](double v) { fK.parts = (int)std::lround(v); find(); };
    r->add<ui::Button>("Find again", [this] { find(); })->tip = "Find the points again (your edits are replaced)";
    fCount = r->add<Label>("", 1, Label::Mut);
    fPic = body->add<Canvas>(692.f, 150.f);
    fPic->tip = "Click a slice to hear it. Double-click adds a point, drag moves one, Alt-click or right-click removes it.";
    fPic->draw = [this](SkCanvas* cv, const SkRect& q, const Ctx& x) {
      auto L = fK.slices();
      auto X = [&](double s) { return (float)((s - fK.f0) / (fK.f1 - fK.f0)) * q.width(); };
      for (size_t i = 0; i < L.size(); ++i) {
        const float a = X(L[i].first), z = X(L[i].second);
        cv->drawRect(SkRect::MakeLTRB(a, 0, z, q.height()), fillOf((int)i == fSel ? 0x38f5c84c : i % 2 ? 0x08ffffff : 0x12ffffff));
        if (z - a > 14) drawText(cv, x, std::to_string(i + 1), a + 4, 13, 10, 0x90ffffff);
      }
      drawWave(cv, q, fK.buf->ch[0], (size_t)(fK.f0 * fK.buf->sr), (size_t)((fK.f1 - fK.f0) * fK.buf->sr), 0xd8ececf1);
      for (size_t i = 1; i < fK.cuts.size(); ++i) { cv->drawRect(SkRect::MakeXYWH(X(fK.cuts[i]) - .5f, 0, 1.5f, q.height()), fillOf(0xfff5c84c)); cv->drawRect(SkRect::MakeXYWH(X(fK.cuts[i]) - 3, 0, 7, 5), fillOf(0xfff5c84c)); }
    };
    fPic->press = [this](const PointerEvent& e, SkPoint p) { return press(e, p); };
    View* b2 = body->add<View>();
    b2->row().alignItems(1).gap(6);
    fClipToo = b2->add<ui::Toggle>(true);
    b2->add<Label>("Add a clip that plays them in order", 1, Label::Lab)->lines(1);
    b2->add<View>()->grow();
    b2->add<ui::Button>("To pads", [this] { make(true); })->tip = "A new Drum kit, one pad per slice (first 16)";
    ui::Button* sm = b2->add<ui::Button>("To Sampler", [this] { make(false); });
    sm->tip = "A new Sampler: keys from " + noteName(36) + " up play slice 1, 2, 3...";
    sm->setOn(true);
    find();
  }
  ~Slicer() override { fApp.arrangement()->engine().previewStop(); }
  std::string describe() const override { return "Slice window"; }

 private:
  void find() {
    fK.find();
    fSel = -1;
    fGridV->setHidden(fK.mode != "grid");
    fPartsV->setHidden(fK.mode != "equal");
    changed();
  }
  void changed() {
    fCount->setText(std::to_string(fK.slices().size()) + " slices");
    fPic->invalidate();
  }
  bool press(const PointerEvent& e, SkPoint p) {
    const float w = fPic->bounds().width();
    const double s = fK.f0 + std::clamp(p.x() / w, 0.f, 1.f) * (fK.f1 - fK.f0);
    if (e.kind == PointerEvent::Move) {
      if (fDrag > 0) { fK.cuts[(size_t)fDrag] = std::clamp(s, fK.f0 + .005, fK.f1 - .005); changed(); }
      return fDrag > 0;
    }
    if (e.kind == PointerEvent::Up) { if (fDrag > 0) { fDrag = -1; std::sort(fK.cuts.begin(), fK.cuts.end()); changed(); } return true; }
    if (e.kind != PointerEvent::Down) return false;
    int hit = -1;
    float d = 7;
    for (size_t i = 1; i < fK.cuts.size(); ++i) { const float q = std::fabs((float)((fK.cuts[i] - fK.f0) / (fK.f1 - fK.f0)) * w - p.x()); if (q < d) { d = q; hit = (int)i; } }
    if (e.button == 1 || (e.mods & kAlt)) { if (hit > 0) { fK.cuts.erase(fK.cuts.begin() + hit); changed(); } return true; }
    if (hit > 0) { fDrag = hit; return true; }
    if (e.clicks >= 2) { if (fK.add(s)) changed(); return true; }
    auto L = fK.slices();
    fSel = -1;
    for (size_t i = 0; i < L.size(); ++i) if (s >= L[i].first && s < L[i].second) fSel = (int)i;
    fK.hear(fApp, fSel);
    fPic->invalidate();
    return true;
  }
  void make(bool pads) { if (const std::string t = fK.make(fApp, pads, fClipToo->on()); !t.empty()) note->setText(t); }
  AppCore& fApp;
  SliceCuts fK;
  int fSel = -1, fDrag = -1;
  Pick* fGridV;
  View* fPartsV;
  Label* fCount;
  Canvas* fPic;
  ui::Toggle* fClipToo;
};

std::shared_ptr<const clipfx::Buf> soundOf(AppCore& app, const std::string& id) {
  song::Song* S = songOf(app);
  int t, c;
  auto fx = clipfx::lastInstalled().lock();
  if (!S || !fx || !S->findClip(id, t, c) || S->tracks[t].clips[c].midi) return nullptr;
  auto b = fx->model().source(S->tracks[t].clips[c].buf);
  if (!b || !b->frames()) { app.ui().notify("The audio for this clip is not loaded", 2); return nullptr; }
  return b;
}
}  // namespace

void openAudioToMidi(AppCore& app, const std::string& id) {
  auto b = soundOf(app, id);
  if (!b) return;
  auto w = std::make_unique<AudioToMidi>(app, id);
  AudioToMidi* p = w.get();
  openSheet(app, "a2m", std::move(w));
  p->listen(b);
}
void openSlicer(AppCore& app, const std::string& id) {
  if (auto b = soundOf(app, id)) openSheet(app, "slicer", std::make_unique<Slicer>(app, id, b));
}

std::vector<std::pair<std::string, std::string>> partSources(const song::Song& S, const std::string& trackId) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& t : S.tracks) {
    const auto has = [&](bool midi) { return std::any_of(t.clips.begin(), t.clips.end(), [&](const song::Clip& k) { return k.midi == midi && !k.mute && (!midi || !k.notes.empty()); }); };
    if (t.id == trackId && has(false)) out.insert(out.begin(), {"", "Take on this track"});
    else if (t.id != trackId && t.sound() && has(true)) {
      const fm::Value inst = S.trackValue(S.trackIndex(t.id)).get("inst");
      const std::string type = inst.isObj() ? std::string(inst.get("preset").str()) : "";
      if (type != "drums" && type != "vxkit" && type != "kick") out.push_back({t.id, t.name});  // a beat is no melody
    }
  }
  return out;
}

std::string melodyPart(const song::Song& S, const std::string& trackId, int* count) {
  struct N { double s, e; int p; };
  std::vector<N> all, line;
  for (const auto& t : S.tracks)
    if (t.id == trackId)
      for (const auto& k : t.clips)
        if (k.midi && !k.mute)
          for (const auto& n : k.notes)
            if (const double a = std::max(0.0, (double)n.s), b = std::min(k.len, (double)n.s + n.l); b - a > .02) all.push_back({k.start + a, k.start + b, n.p});
  std::sort(all.begin(), all.end(), [](const N& a, const N& b) { return a.s < b.s - 1e-6 || (a.s < b.s + 1e-6 && a.p > b.p); });
  for (const N& n : all) {
    if (!line.empty() && n.s < line.back().e - 1e-6) {
      if (n.p < line.back().p && n.s < line.back().e - .1) continue;  // a lower one under it: it accompanies. A short overlap is legato
      if (n.s < line.back().s + 1e-6) continue;
      line.back().e = n.s;
    }
    line.push_back(n);
  }
  std::string out;
  for (const N& n : line) {
    char z[64];
    std::snprintf(z, sizeof z, "%s%.3f,%.3f,%d", out.empty() ? "" : ";", n.s, n.e - n.s, n.p);
    out += z;
  }
  if (count) *count = (int)line.size();
  return out;
}

std::string learnPart(AppCore& app, const std::string& trackId, const std::string& from) {
  song::Song* S = songOf(app);
  if (!S) return "";
  if (!from.empty()) {
    int n = 0;
    const std::string part = melodyPart(*S, from, &n);
    app.ui().notify(n ? "Part learned: " + std::to_string(n) + " notes. Now sing" : "No notes on that track", 3);
    return part;
  }
  std::vector<std::pair<double, std::string>> found;
  for (const auto& t : S->tracks) {
    if (t.id != trackId) continue;
    for (const auto& k : t.clips) {
      if (k.midi || k.mute) continue;
      auto b = soundOf(app, k.id);
      if (!b) continue;
      const double spb = 60 / S->bpm;
      const auto part = b->slice((size_t)(k.off * spb * b->sr), (size_t)(k.len * spb * b->sr));
      for (const HeardNote& n : audioNotes(hear(part.ch, part.sr, spb, k.len), A2mSettings())) {
        char line[64];
        std::snprintf(line, sizeof line, "%.3f,%.3f,%d", k.start + n.s, n.l, n.p);
        found.push_back({k.start + n.s, line});
      }
    }
  }
  std::sort(found.begin(), found.end());
  std::string out;
  for (const auto& [at, line] : found) out += (out.empty() ? "" : ";") + line;
  app.ui().notify(found.empty() ? "Sing part once onto this track first" : "Part learned: " + std::to_string(found.size()) + " notes. Mute take, then sing", 3);
  return out;
}

}  // namespace fn::rest
