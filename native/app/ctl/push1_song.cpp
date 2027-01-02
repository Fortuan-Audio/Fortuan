// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Fortuan Native: a song played from the Push 1's pads (docs/native-ui/controllers.md, "Play a song"). Shift + User opens and leaves it.
// Play starts and stops the loop, Record switches between learning (you play along) and playing, Delete forgets, the arrows choose
// the song, the strip and Shift + the first dial share the speed between you and the song. The dials turn the effects, the two thin rows
// switch them; with a pad held, the effect goes to that pad's part instead of the whole song. A dial held still shows eight effects
// under it: a hit there puts that one on the dial's thin button. A hit goes to the sound on the MIDI thread
// (ctl/direct.h); here it is only shown.
#include <algorithm>
#include <cctype>
#include <cmath>

#include "ctl/push_wave.h"
#include "ctl/push1.h"
#include "ctl/push_macro_light.h"
#include "ctl/push_song_light.h"
#include "ctl/song_pads.h"

namespace fn::ctl {
using namespace p1;

bool Push1::songOn() const { return fHub.songPads().on(); }

void Push1::showSong(bool on) {
  SongPads& s = fHub.songPads();
  if (on == s.on()) return;
  if (on) {
    releasePads();
    closeBrowser();
    closeView();
    endMotion();
    fArp.setOn(false, fHub.now());
    fHitT.fill(-100);
    fSongHeld = -1;
  }
  fSongTouch = -1;
  songPick(-1);
  fSongSelect = false;
  s.show(on);
  paint();
  fHub.rewake();
}

void Push1::songPick(int i) {
  fSongPick = i;
  fHub.songPads().deck().pick(fSongSelect ? perform::Deck::kAll : i);
}
void Push1::songTouch(int i, bool on) {
  if (on && !fShift) fSongTouch = i, fSongTouchT = fHub.now(), songPick(-1);
  else if (!on && i == fSongTouch) fSongTouch = -1, songPick(-1);
  fHub.rewake();
}

void Push1::songPad(int i, bool on, int vel) {
  if (on && fSongPick >= 0 && i % 8 == fSongPick) {  // the top pad is the first effect of the row
    SongPads& s = fHub.songPads();
    s.put(fSongPick, fSongPickRow, perform::macroAt(7 - i / 8, fSongPickRow));
    const auto& m = s.deck().macros();
    if (fSongMacro >= 0 && !m.on((perform::Macro)fSongMacro)) {
      fSongMacro = -1;
      for (int k = 0; k < perform::kMacros && fSongMacro < 0; k++) if (m.on((perform::Macro)k)) fSongMacro = k;
    }
    fSongRow[(size_t)fSongPick] = fSongPickRow;
    fSongTurned = -1;
    return;
  }
  if (fSongSelect) { if (on && fHub.songPads().ready()) fHub.songPads().hold(i); return; }  // that free pad keeps its variation
  if (on) fSongHeld = i; else if (fSongHeld == i) fSongHeld = -1;
  if (!on || !fHub.songPads().ready()) return;
  if (!midiSounded()) fHub.songPads().deck().hit(i, vel / 127.f, midiNowNs());  // the Push window's pads
}

void Push1::songDial(int i, int clicks) {
  SongPads& s = fHub.songPads();
  if (i == fSongTouch) fSongTouch = -1, songPick(-1);  // turned: it is no longer held still
  if (fShift) { if (i < SongPads::DIALS) s.turn(i, clicks); return; }
  if (!s.ready()) return;
  fSongDialT = fHub.now();
  auto& m = s.deck().macros();
  const bool up = m.on(s.slot(i, 0)), low = m.on(s.slot(i, 1));
  // the one that is on. Both: the one switched on last (Ilja's pick). None: the last touched, so it can be set before it is heard
  const auto x = s.slot(i, up == low ? fSongRow[(size_t)i] : low);
  m.amount(x, m.amount(x) + .01f * (float)clicks), fSongTurned = (int)x, fSongTurnT = fHub.now();
}

void Push1::songButton(int cc, bool down) {
  if (cc == Select && (down || fSongSelect)) { fSongSelect = down; songPick(-1); fHub.rewake(); return; }
  if (!down) return;
  SongPads& s = fHub.songPads();
  if (const int row = cc >= Row1 && cc < Row1 + 8 ? 0 : cc >= Row2 && cc < Row2 + 8 ? 1 : -1; row >= 0) {
    if (!s.ready()) return;
    if (fShift && row == 0) { s.press(cc - Row1); return; }
    if (const int i = cc - (row ? Row2 : Row1); i == fSongPick) { fSongPickRow = row; return; }  // the held dial: which of its two
    const int i = cc - (row ? Row2 : Row1), stem = fSongHeld < 0 ? -1 : s.pad(fSongHeld, 100).stem;
    auto& d = s.deck();
    auto& m = d.macros();
    const auto x = s.slot(i, row);
    const bool moves = stem >= 0 && stem != d.target();  // already on, but for another part: it goes there
    bool any = false;
    for (int k = 0; k < perform::kMacros; k++) any |= m.on((perform::Macro)k);
    if (stem >= 0) d.target(stem); else if (!any) d.target(-1);
    m.on(x, moves || !m.on(x));
    if (m.on(x) || !m.on(s.slot(i, 1 - row))) fSongRow[(size_t)i] = row; else fSongRow[(size_t)i] = 1 - row;
    fSongDialT = fHub.now(); fSongTurned = -1;
    fSongMacro = m.on(x) ? (int)x : -1;
    for (int k = 0; k < perform::kMacros && fSongMacro < 0; k++) if (m.on((perform::Macro)k)) fSongMacro = k;
    return;
  }
  switch (cc) {
    case User: showSong(false); break;
    case AddTrack: if (s.making()) s.stopMaking(); else s.own(!fShift); break;  // the open song, track by track: all of it, Shift: this part
    case Left: case Right:
      if (!s.parts().empty()) { s.go((s.jumps() ? s.next() : s.part()) + (cc == Right ? 1 : -1)); break; }  // a whole song: its parts
      [[fallthrough]];
    case Up: case Down: if (s.songs().size() > 1) s.choose(s.at() + (cc == Right || cc == Down ? 1 : -1)); break;
    case Repeat: s.stay(!s.stays()); break;  // this part goes round
    case Play:
      if (!s.ready()) break;
      if (!s.deck().playing() && fM.playing()) fM.stop();
      s.deck().play(!s.deck().playing());
      break;
    case Rec: if (s.ready() && (!s.deck().learning() || !s.deck().learned().links.empty())) s.learn(!s.deck().learning()); break;
    case New: if (!s.askText().empty()) s.answer(true); break;
    case Delete: if (!s.askText().empty()) { s.answer(false); break; } s.forget(); break;
    case Undo: s.undo(); break;
    case Accent: if (s.ready()) fSongFixed = !fSongFixed, s.deck().fixed(fSongFixed); break;
    default: break;
  }
}

// a dial is turned. Ilja, 30 Dec 2026: one that has to be exact is one big bar, an effect that is a pattern in time draws it over the whole
// screen, and with the others only the part under the dial changes
static void turnScreen(std::array<std::string, 4>& L, perform::Macro m, float v, const std::string& on) {
  using M = perform::Macro;
  std::string much = std::to_string((int)std::lround(v * 100)) + "%";
  if (m == M::Pitch) { const int n = perform::macroHalfSteps(v); much = (n > 0 ? "+" : "") + std::to_string(n) + " half steps"; }
  if (m == M::Filter) much = std::fabs(v - .5f) < .015f ? "Open" : (v < .5f ? "Low " : "High ") + std::to_string((int)std::lround(std::fabs(v - .5f) * 200)) + "%";
  if (m == M::Filter || m == M::Pitch || m == M::Swing) {
    const double x = m == M::Pitch ? (perform::macroHalfSteps(v) + 12) / 24. : v;
    const int half = (int)std::lround(x * 136), mid = perform::macroMiddle(m) ? 68 : 0, a = std::min(half, mid), b = std::max(half, mid);
    std::string line(68, kEmptyGlyph);
    for (int i = 0; i < 68; i++) if (i * 2 >= a / 2 * 2 && i * 2 < b) line[(size_t)i] = i * 2 + 1 < b ? kFullGlyph : kHalfGlyph;
    L = {cells4({perform::macroName(m), much, "", on}), line, line, ""};
  } else if (m == M::Stutter || m == M::Gate || m == M::Pump || m == M::Slow || m == M::Reverse || m == M::Build) {
    for (auto& l : L) l.assign(68, ' ');
    const double beats = m == M::Build ? 8 : 4;
    for (size_t i = 0; i < 68; i++) {
      const float h = perform::macroLight(m, (double)i / 68 * beats + .005, v) * 4;
      for (size_t k = 0; k < 4; k++) L[3 - k][i] = h >= (float)k + .75f ? kFullGlyph : h >= (float)k + .3f ? kHalfGlyph : k ? ' ' : kEmptyGlyph;
    }
    std::string head = std::string(" ") + perform::macroName(m) + " " + much;
    head.resize(17, ' ');
    L[0].replace(0, 17, head);
  }
}

void Push1::wantSongPads(Want& w) {
  SongPads& s = fHub.songPads();
  if (fSongPick < 0 && fSongTouch >= 0 && s.ready() && fHub.now() - fSongTouchT >= kHoldPick) {
    fSongPickRow = fSongRow[(size_t)fSongTouch];
    songPick(fSongTouch);
  }
  const auto& loop = s.deck().loop();
  const auto& mac = s.deck().macros();
  const double beat = s.deck().beat() + .01 * s.deck().bpm() / 60;  // half the time to the next look: as often early as late
  const int part = s.deck().target();
  const bool moves = s.deck().playing() && fSongMacro >= 0 && part >= 0 && mac.on((perform::Macro)fSongMacro);
  const float move = moves ? macroPads((perform::Macro)fSongMacro, mac.amount((perform::Macro)fSongMacro), beat) : 1;
  std::array<PadFrame, 64> frame{};
  const auto& offer = s.deck().offer();  // a new shape: its pads blink with the beat
  const auto doubt = s.doubt();          // and the two a question is about
  std::array<bool, 64> answers{};  // Ilja's pick: a hit is answered by its whole shape
  for (auto& x : s.deck().learned().shapes)
    if (std::any_of(x.pads.begin(), x.pads.end(), [&](int i) { return fHub.now() - fHitT[(size_t)i] < .12; })) for (int i : x.pads) answers[(size_t)i] = true;
  for (int i = 0; i < 64; i++) {
    const auto p = s.pad(i, fHub.now() - fHitT[(size_t)i]);
    const uint32_t rgb = songColour(loop && p.look >= 0 ? loop->stemNames[(size_t)p.look] : "", p.look);
    PadLight l = songLight(p, rgb, fLv);
    using S = SongPads::Says;
    const auto kind = p.says == S::Variation ? PadFrame::Dot : p.says == S::Held ? PadFrame::Held : p.says == S::Home ? PadFrame::Home : p.says == S::Next ? p.level < 1 ? PadFrame::Soon : PadFrame::Next
                      : PadFrame::None;
    frame[(size_t)i] = {kind, rgb};
    if (answers[(size_t)i] && (p.says == SongPads::Says::Linked || p.says == SongPads::Says::Learning)) l.step = (int8_t)std::max<int>(l.step, fLv.info);
    if (p.says == S::Home && p.level > 0 && beat - std::floor(beat) >= .5) l.step = 0;  // it waits for its bar
    if (offer.any() && std::binary_search(offer.shape.pads.begin(), offer.shape.pads.end(), i) && p.says == S::Variation && beat - std::floor(beat) < .5) l.step = (int8_t)fLv.flash;
    if (doubt.any() && (i == doubt.a || i == doubt.b) && p.says == S::Linked && beat - std::floor(beat) < .5) l.step = (int8_t)fLv.flash;
    if (move < 1 && p.stem == part && p.says == SongPads::Says::Linked) l.step = (int8_t)std::max(1, (int)std::lround(l.step * move));
    lit(w, i, l.rgb, l.step);
  }
  if (fSongPick >= 0) {  // eight effects under the held dial, each moving like its sound; the upper ones amber, the one on the button green
    for (int i = 0; i < 64; i++) lit(w, i, 0, 0), frame[(size_t)i] = {};
    for (int k = 0; k < perform::kMacroDials; k++) {
      const auto m = perform::macroAt(k, fSongPickRow);
      const bool here = m == s.slot(fSongPick, fSongPickRow);
      const uint32_t rgb = fSongPickRow ? macroColour(m) : here ? 0x20ff20 : 0xffa000;
      const float x = s.deck().playing() ? macroPads(m, .7f, beat) : 1;
      const int i = (7 - k) * 8 + fSongPick;
      lit(w, i, rgb, std::max(1, (int)std::lround((here ? fLv.flash : fLv.mark) * x)));
      frame[(size_t)i] = {here ? PadFrame::Next : PadFrame::None, rgb};
    }
  }
  if (frame != fSongFrame) { fSongFrame = frame; fHub.paintPush(); }
  wantButtons(w);
  for (int cc = 0; cc < 128; cc++) if (w.btn[cc] != 255) w.btn[cc] = kOff;
  w.glow.clear();
  const bool ready = s.ready();
  w.btn[User] = kFull;
  w.btn[AddTrack] = s.making() ? kDim : kLit;
  if (ready) {  // Ilja's pick: all at full power, what is active dips slowly, down and up again in two beats
    const double u = beat / 2 - std::floor(beat / 2);
    const uint8_t dip = !s.deck().playing() || u >= .5 ? kFull : u < .125 || u >= .375 ? kLit : kDim;
    w.btn[Play] = dip;
    w.btn[Rec] = s.deck().learning() ? dip : kFull;
  }
  if (ready && !s.deck().learned().links.empty()) w.btn[Delete] = kFull;
  if (s.canUndo()) w.btn[Undo] = kFull;
  if (ready) w.btn[Accent] = fSongFixed ? kFull : kDim;
  if (ready && !s.deck().learning()) w.btn[Select] = fSongSelect ? kFull : kLit;
  if (offer.any() || doubt.any()) w.btn[New] = w.btn[Delete] = kFull;
  if (s.songs().size() > 1) w.btn[Up] = w.btn[Down] = kFull;
  if (s.songs().size() > 1 && s.parts().empty()) w.btn[Left] = w.btn[Right] = kFull;
  if (const int n = (int)s.parts().size()) {
    const int at = s.jumps() ? s.next() : s.part();
    w.btn[Left] = at > 0 ? kFull : kDim; w.btn[Right] = at + 1 < n ? kFull : kDim;
    w.btn[Repeat] = s.stays() ? kFull : kDim;
  }
  if (ready)
    for (int k = 0; k < perform::kMacros; k++) {
      const int d = k / 2, row = k & 1;
      const auto m = s.slot(d, row);
      const bool held = fSongTurned >= 0 && s.dialOf((perform::Macro)fSongTurned) == d && fHub.now() - fSongTurnT < 1.5;
      uint8_t c = macroButton(m, mac.on(m), mac.amount(m), beat, s.deck().playing(), held);
      if (fSongPick >= 0) c = d == fSongPick && row == fSongPickRow ? macroButton(m, true, 0, 0, false, true) : kOff;  // only the one that changes
      w.btn[(row ? Row2 : Row1) + d] = c;
    }

  // the strip: who leads the speed; a dial in the hand takes it over for that moment
  w.strip = {};
  if (ready) {
    if (fSongTurned >= 0 && fHub.now() - fSongTurnT < 1.5) {
      const auto m = (perform::Macro)fSongTurned;
      w.strip = stripPicture(perform::macroMiddle(m) ? StripShows::Middle : StripShows::Bar, mac.amount(m));
    } else
      w.strip = stripPicture(StripShows::Dot, s.follow() / 2);
  }
  if (ready && fShift && fSongPick < 0)
    for (int i = 0; i < 8; i++) w.btn[Row1 + i] = i < 2 ? kOff : s.dialText(i) == "On" ? kGreen : kAmberDim;

  auto& L = w.line;
  if (!ready) {
    L = {cells4({kSongPadsName, s.loading() ? "Reading" : "", "", ""}), "", s.loading() ? "" : s.making() ? "  Making the loop" : "  " + (s.error().empty() ? "No song yet" : s.error()), std::string("  User: back     Add Track: ") + (s.making() ? "stop" : "this song")};
  } else {
    auto& d = s.deck();
    const int bars = std::max(1, (int)std::lround(loop->song.len / 4)), at = (int)std::floor(d.beat() / 4) % bars + 1;
    std::string name = loop->name;
    if (const int n = (int)s.parts().size()) {
      const std::string at = " " + std::to_string(s.part() + 1) + "/" + std::to_string(n);
      name = s.jumps() ? "> " + s.parts()[(size_t)s.next()].name : name.substr(0, 17 - at.size()) + at;
    }
    L[0] = cells4({name, d.learning() ? "Learn" : "Perform", d.playing() ? std::to_string((int)std::lround(d.bpm())) + " bpm" : std::to_string((int)std::lround(loop->song.bpm)) + " bpm",
                   d.playing() ? "Bar " + std::to_string(at) + " of " + std::to_string(bars) : "Stopped"});
    const bool dials = fShift || fHub.now() - fSongDialT < 2;
    std::array<std::vector<std::string>, 4> cell;
    if (fShift) {
      for (int i = 0; i < SongPads::DIALS; i++) { cell[1].push_back(SongPads::dialName(i)); cell[2].push_back(s.dialText(i)); }
    } else if (dials) {  // Ilja's pick: both names of a dial and how far, an arrow at what is on
      for (int k = 0; k < perform::kMacros; k++) {
        const auto m = s.slot(k / 2, k & 1);
        cell[(size_t)(k & 1) * 2].push_back((mac.on(m) ? kSelGlyph : ' ') + std::string(perform::macroName(m)));
        cell[(size_t)(k & 1) * 2 + 1].push_back(mac.on(m) ? bar(mac.amount(m), perform::macroMiddle(m)) : "");
      }
    }
    const auto n = std::to_string(d.learned().links.size());
    L[3] = !d.playing() ? (d.learning() ? "  Play: start, then map pads by playing along" : "  Play: start. Record: add pads to the map")
           : !d.learning() ? "  Select + free pad: keep variation. Record: add pads"
           : d.learned().links.empty() ? s.canUndo() ? "  Map cleared. Undo: back. Or play along" : "  Play along to map pads" : "  " + n + (n == "1" ? " pad" : " pads") + " mapped. Record: Perform";
    if (fSongPick >= 0) {
      const auto now = s.slot(fSongPick, fSongPickRow);
      std::vector<std::string> names;
      for (int k = 0; k < perform::kMacroDials; k++) {
        const auto m = perform::macroAt(k, fSongPickRow);
        names.push_back((m == now ? kSelGlyph : ' ') + std::string(perform::macroName(m)));
      }
      L = {cells4({"Dial " + std::to_string(fSongPick + 1), fSongPickRow ? "Lower button" : "Upper button", perform::macroName(now), ""}), cells8(names),
           "  First name: top pad. Thin buttons: upper or lower", "  Hit a pad under the dial. Let go when done"};
    }
    else if (dials && !fShift) {
      for (size_t i = 0; i < 4; i++) L[i] = cells8(cell[i]);
      if (fSongTurned >= 0 && fHub.now() - fSongTurnT < 2) turnScreen(L, (perform::Macro)fSongTurned, mac.amount((perform::Macro)fSongTurned), part < 0 ? "Whole song" : loop->stemNames[(size_t)part]);
    }
    else if (dials) L[1] = cells8(cell[1]), L[2] = cells8(cell[2]);
    // Ilja's pick while performing: the pad shapes, each one in miniature, flashing with the song. A cell is a pad: its left half
    // at rest, whole while it sounds. A shape higher than the three lines is squeezed into them. In front how sure it is, going up
    else if (!d.learning() && !d.learned().shapes.empty()) {
      size_t box = 0;
      for (size_t i = 1; i < 4; i++) L[i] = std::string(68, ' ');
      for (auto& x : d.learned().shapes) {
        const perform::Link* k = nullptr;
        for (int i : x.pads) if (!k) k = d.learned().of(i);
        if (!k || box == 4) continue;
        const size_t at = box++ * 17;
        int left = 7, right = 0, low = 7, high = 0;
        bool sounds = false;
        for (int i : x.pads) {
          left = std::min(left, i % 8), right = std::max(right, i % 8), low = std::min(low, i / 8), high = std::max(high, i / 8);
          sounds |= s.pad(i, fHub.now() - fHitT[(size_t)i]).says == SongPads::Says::Now || fHub.now() - fHitT[(size_t)i] < .12;
        }
        const int rows = high - low + 1;
        for (int i : x.pads) {
          const int up = i / 8 - low, line = 3 - (rows <= 3 ? up : up * 3 / rows);
          L[(size_t)line][at + 2 + (size_t)(i % 8 - left)] = sounds ? kFullGlyph : kHalfGlyph;
        }
        for (int n = 0; n < 3; n++)
          L[(size_t)(3 - n)][at] = k->sure * 3 >= (float)n + .75f ? kFullGlyph : k->sure * 3 >= (float)n + .3f ? kHalfGlyph : n ? ' ' : kEmptyGlyph;
        std::string name = k->stem >= 0 ? loop->stemNames[(size_t)k->stem] : "several";
        if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]);
        const size_t col = at + 2 + (size_t)(right - left + 1) + 1, room = col < at + 16 ? at + 16 - col : 0;
        const auto put = [&](size_t line, const std::string& t) { if (room) L[line].replace(col, std::min(room, t.size()), t.substr(0, room)); };
        put(1, name);
        if (k->stem >= 0 && k->stem == part && fSongMacro >= 0) put(2, perform::macroName((perform::Macro)fSongMacro));
      }
    }
    // While it learns: the shapes in words. Their sound, their form, how sure it is, what they do. How sure is a column that goes
    // up: on this display up and down is a level, left and right is what a dial turns (Ilja, 31 Dec 2026)
    else if (!d.learned().shapes.empty()) {
      std::vector<float> sure;
      for (auto& x : d.learned().shapes) {
        const perform::Link* k = nullptr;
        for (int i : x.pads) if (!k) k = d.learned().of(i);
        if (!k || cell[0].size() == 4) continue;
        std::string name = k->stem >= 0 ? loop->stemNames[(size_t)k->stem] : "several";
        if (!name.empty()) name[0] = (char)std::toupper((unsigned char)name[0]);
        const bool under = k->stem >= 0 && k->stem == part && fSongMacro >= 0;
        sure.push_back(k->sure);
        cell[0].push_back("  " + name); cell[1].push_back("  " + x.name()); cell[2].push_back("");
        cell[3].push_back(under ? std::string("  ") + kSelGlyph + perform::macroName((perform::Macro)fSongMacro) : "");
      }
      for (size_t i = 0; i < 4; i++) { cell[i].resize(4); L[i] = cells4(cell[i]); }
      for (size_t n = 0; n < sure.size(); n++)
        for (size_t k = 0; k < 4; k++)  // from the bottom line up, in the signs of the effect pictures
          L[3 - k][n * 17] = sure[n] * 4 >= (float)k + .75f ? kFullGlyph : sure[n] * 4 >= (float)k + .3f ? kHalfGlyph : k ? ' ' : kEmptyGlyph;
    }
    // nothing else to say: the loop's sound, and while it plays where it is
    else if (loop->stems) {
      if (fShapeOf != loop) {
        const auto& a = *loop->stems;
        std::vector<std::pair<const float*, const float*>> parts;
        long long n = a.frames;
        for (auto& x : a.stem) n = std::min(n, (long long)x.l.size() - a.pre);
        if (n > 0)
          for (auto& x : a.stem) parts.push_back({x.l.data() + a.pre, x.r.size() >= x.l.size() ? x.r.data() + a.pre : nullptr});
        fShape = waveMoments(parts, std::max<long long>(0, n));
        fShapeOf = loop;
      }
      // the hint stays while stopped, and while there is nothing mapped yet
      const bool hint = !d.playing() || (d.learning() && d.learned().links.empty());
      const double len = loop->song.len;
      const int now = d.playing() ? std::clamp((int)(std::fmod(std::max(0.0, d.beat()), len) / len * kWaveMoments), 0, kWaveMoments - 1) : -1;
      const auto wave = waveLines(fShape, hint ? 2 : 3, now);
      for (size_t i = 0; i < wave.size(); i++) L[i + 1] = wave[i];
    }
    if (fSongSelect && !d.learning()) L[3] = "  Hit a free pad: it keeps its variation, or lets it go";
    else if (offer.any() && !dials && fSongPick < 0) L[3] = "  New shape: " + s.offerText().substr(0, 26) + ". New: map. Delete: no";
    else if (doubt.any() && !dials && fSongPick < 0) L[3] = "  " + s.askText() + " New: yes. Delete: no";
    else if (!d.learning() && !dials && fSongPick < 0 && (d.learned().shapes.empty() || !d.playing())) if (const auto t = s.roundText(); !t.empty()) L[3] = "  " + t;
  }
  for (auto& l : L) { l.resize(68, ' '); for (auto& c : l) if ((unsigned char)c > 127) c = '?'; }
}

}  // namespace fn::ctl
