// SPDX-FileCopyrightText: 2027 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// Exercised by both the app's section checks and the engine's note checks.
#pragma once
#include "../engine/core/key_magnet.h"
#include <string>

namespace al::magnet::test {

inline void rules(void (*check)(bool, const std::string&)) {
    constexpr uint16_t major = 0xAB5, triad = 0x091, seventh = 0x891, colours = 0x204;
    const Source c{{triad, colours, 0}, {major, 0}}, maj7{{seventh, colours, 0}, {major, 0}};
    const Source f{{0x221, 0, 5}, {major, 0}}, db{{0x122, 0, 1}, {major, 0}};
    const Settings strict{Mode::Chord, Strength::Strict};

    // 12.3, isolated attacks. Conditional F and F# are tested below.
    struct Row { Mode mode; const char* keep; };
    for (const Row row : {Row{Mode::Off, "111111111111"}, Row{Mode::Guide, "111111111111"},
                          Row{Mode::Root, "100000000000"}, Row{Mode::Chord, "100010010001"},
                          Row{Mode::Colour, "101010010101"}, Row{Mode::Scale, "101011010101"},
                          Row{Mode::Melody, "101011010101"}}) {
        Settings s{row.mode, Strength::Strict};
        std::string got;
        for (int p = 60; p < 72; ++p) {
            const int q = decide(p, maj7, s, {});
            got += p == q ? '1' : '0';
            if (p != q) check(SongNotes::in(allowed(maj7, row.mode), q), "Cmaj7 destination belongs to the mode");
        }
        check(got == row.keep, "Cmaj7 mode " + std::to_string((int)row.mode) + " kept " + got + " expected " + row.keep);
    }
    Settings colour{Mode::Colour, Strength::Firm};
    check(decide(65, maj7, colour, {}) == 65, "Firm leaves the natural 11th");
    colour.strength = Strength::Strict;
    Source lydian = maj7;
    lydian.now.colours |= 1 << 6;
    check(decide(66, lydian, colour, {}) == 66 && decide(66, lydian, {Mode::Melody, Strength::Strict}, {}) == 66 &&
          decide(66, lydian, strict, {}) == 67, "an approved sharp 11th belongs to Colour and Melody");
    Source slash = c;
    slash.now.bass = 4;
    check(decide(60, slash, {Mode::Root}, {}) == 64 && decide(60, slash, strict, {}) == 60, "C/E keeps C as a member and E as bass");
    check(decide(61, db, strict, {}) == 61 && decide(61, db, {Mode::Scale}, {}) == 60, "explicit chord takes precedence except in Scale");
    const Source dm{{0x224, 0, 2}, {major, 0}};
    const Settings scale{Mode::Scale};
    Settings scaleUp = scale;
    scaleUp.preferUp = true;
    check(decide(61, c, scale, {}) == 60 && decide(61, dm, scale, {}) == 60 &&
          decide(61, c, scaleUp, {}) == 62 && decide(61, dm, scaleUp, {}) == 62,
          "Scale breaks the C sharp tie by preference over both C major and D minor");
    check(decide(61, {}, strict, {}) == 61, "missing source passes the key");
    Settings range = strict;
    range.low = 63;
    check(decide(60, c, range, {}) == 64, "respect the bottom of the playable range");
    range.high = 63;
    check(decide(60, c, range, {}) == 60, "no playable target passes through");
    check(decide(0, {{1 << 11, 0, 11}}, {Mode::Root}, {}) == 11 &&
          decide(127, c, {Mode::Root}, {}) == 120, "stay inside both MIDI endpoints");
    Settings up = strict;
    up.preferUp = true;
    check(decide(62, c, strict, {}) == 60 && decide(62, c, up, {}) == 64, "deterministic tie preference");

    // Use real note-on history, including a previous correction. End each
    // attack immediately so the windows can only be measured onset to onset.
    Voices<2> keys;
    History h;
    auto hit = [&](int p, Time t, Settings s, Source src) {
        const auto a = keys.on(p, src, s, t, &h);
        const Release r = keys.off(a.id);
        check(r.last && r.pitch == a.pitch && a.played == p, "attack and release belong together at " + std::to_string(p));
        return a.pitch;
    };
    auto pair = [&](int a, int b, Time t, Settings s) {
        h = {};
        hit(a, {}, s, c);
        return hit(b, t, s, c);
    };
    const Settings firm{Mode::Chord, Strength::Firm}, gentle{Mode::Chord, Strength::Gentle};
    check(pair(60, 62, {500}, strict) == 64 && pair(64, 62, {500}, strict) == 60, "strict ties follow the direction of the phrase");
    check(pair(64, 65, {600}, firm) == 65 && pair(64, 65, {601}, firm) == 64, "passing step at 600 and 601 ms");
    check(pair(64, 65, {900, 80}, firm) == 65 && pair(64, 65, {901, 80}, firm) == 64 &&
          pair(64, 65, {1001, 40}, firm) == 64, "step window grows with the beat up to one second");
    check(pair(64, 63, {500}, firm) == 63 && hit(64, {1000}, firm, c) == 64, "E D# E keeps the chromatic neighbour");
    check(pair(61, 63, {500}, firm) == 63 && pair(63, 66, {500}, firm) == 67,
          "step from the played C# or D#, never the corrected C or E");
    check(pair(64, 63, {500}, {Mode::Melody, Strength::Strict}) == 63, "Melody retains the chromatic approach even at Strict");
    check(pair(60, 68, {140, 120, 0}, firm) == 68 && pair(60, 68, {141, 120, 0}, firm) == 67, "fast run at 140 and 141 ms");
    check(pair(60, 68, {300}, firm) == 68 && pair(60, 68, {301}, firm) == 67, "without a beat clock at 300 and 301 ms");
    check(decide(68, c, firm, {0, 120, 60}) == 67 && decide(68, c, firm, {0, 120, 61}) == 68, "beat proximity at 60 and 61 ms");
    check(pair(60, 68, {600}, gentle) == 68 && pair(60, 68, {601}, gentle) == 67, "Gentle requires a gap over 600 ms");
    Settings automatic{Mode::Chord};
    check(pair(60, 68, {500}, automatic) == 68, "Auto starts at Gentle");
    automatic.automatic = Strength::Firm;
    check(pair(60, 68, {500}, automatic) == 67, "Auto accepts a supplied phrase strength");
    check(decide(70, c, firm, {}) == 70 && decide(70, c, strict, {}) == 72 &&
          decide(61, {{0x085, 0, 0}, {major, 0}}, firm, {}) == 61, "soft pull needs exactly one adjacent chord tone");
    check(pair(60, 68, {0}, firm) == 67, "simultaneous events are not a run");
    h = {};
    check(hit(68, {}, firm, c) == 67 && hit(68, {100}, firm, c) == 67 && hit(68, {450, 120, 90}, firm, c) == 67 &&
          hit(68, {801, 120, 90}, firm, c) == 68, "repeated original keeps its decision through 350 ms, expires at 351");
    Settings bypass = firm;
    bypass.bypass = true;
    h = {};
    check(hit(68, {}, firm, c) == 67 && hit(68, {100}, bypass, c) == 68 && hit(68, {300}, strict, c) == 67 &&
          hit(68, {400}, strict, db) == 68, "bypass, changed strength and new harmony beat a cached repeat");

    Source early = c;
    early.next = db.now.notes;
    early.untilMs = 126;
    h = {};
    check(hit(61, {}, strict, early) == 60, "126 ms is outside the window at 120 BPM");
    early.untilMs = 125;
    check(hit(61, {1}, strict, early) == 61 && decide(62, early, strict, {}) == 60, "anticipation protects a repeat but cannot pull towards the future");
    early.untilMs = 180;
    check(decide(61, early, strict, {0, 60}) == 61 && decide(61, early, strict, {0, 240}) == 60, "slow and fast anticipation");
    early.untilMs = 80;
    check(decide(61, early, strict, {0, 240}) == 61 && decide(61, c, strict, {}) == 60, "80 ms floor and no imaginary next chord");

    for (Kind k : {Kind::Drum, Kind::Keyswitch, Kind::Cast, Kind::Slice}) {
        h = {};
        const auto a = keys.on(61, c, strict, {}, &h, k);
        Settings s = strict;
        s.held = Held::Restrike;
        check(a.pitch == 61 && h.played == -1 && keys.change(a.id, f, s).action == Held::Hold &&
              keys.off(a.id).pitch == 61, "unpitched trigger bypasses attack, history and held correction");
    }
    const auto guide = keys.on(61, c, {Mode::Guide}, {});
    check(guide.pitch == 61 && guide.guide == triad && keys.off(guide.id).last, "Guide reports the target without changing the note");
    Settings filter = strict;
    filter.filter = true;
    const auto muted = keys.on(61, c, filter, {}), kept = keys.on(60, c, filter, {});
    check(muted.id.serial && muted.pitch == -1 && kept.pitch == 60 && keys.owners(60) == 1 &&
          keys.off(muted.id).pitch == -1 && keys.off(kept.id).last, "opt-in Filter suppresses only the rejected pitch and keeps its id");
    const auto first = keys.on(61, c, strict, {}), second = keys.on(60, c, strict, {});
    const auto full = keys.on(67, c, strict, {});
    check(first.id.serial != second.id.serial && keys.owners(60) == 2 && !full.id.serial, "collision counts two owners and overflow steals neither");
    const auto r = keys.off(second.id);
    check(r.pitch == 60 && !r.last && keys.owners(60) == 1, "releasing the second key first keeps the shared pitch alive");
    const auto again = keys.on(61, db, strict, {});
    check(keys.off(second.id).pitch == -1 && keys.off(first.id).pitch == 60 && keys.off(again.id).pitch == 61 &&
          !keys.owners(60) && !keys.owners(61), "same input across a chord change and stale id after slot reuse");

    Settings adapt = strict;
    const auto e = keys.on(64, c, strict, {});
    check(keys.change(e.id, f, adapt).action == Held::Hold, "default holds a suspension");
    adapt.held = Held::Glide;
    check(keys.change(e.id, f, adapt).action == Held::Hold, "no independent pitch control falls back to hold");
    const auto slide = keys.change(e.id, f, adapt, true);
    check(slide.action == Held::Glide && slide.from.pitch == 64 && slide.to == 65 && keys.off(e.id).pitch == 65, "glide changes release ownership");
    adapt.held = Held::Restrike;
    const auto one = keys.on(64, c, strict, {}), two = keys.on(63, c, strict, {});
    keys.sustain(two.id);
    const auto move = keys.change(one.id, f, adapt);
    check(move.action == Held::Restrike && !move.from.last && move.to == 65 &&
          keys.change(two.id, f, adapt).action == Held::Hold, "restrike leaves a pedal owner on the original pitch");
    int ended = 0;
    keys.allOff([&](Id, Release end) { if (end.last) ended += end.pitch; });
    check(ended == 129 && !keys.owners(64) && !keys.owners(65), "panic ends pedal and restruck voices");
    {
        Settings stop = adapt;
        stop.held = Held::Stop;
        const auto first = keys.on(60, c, strict, {}), tail = keys.on(60, c, strict, {});
        keys.sustain(tail.id);
        const auto cut = keys.change(first.id, f, stop);
        check(cut.action == Held::Stop && cut.from.pitch == 60 && !cut.from.last && cut.to < 0 &&
              keys.off(first.id).pitch < 0 && keys.off(tail.id).last && !keys.owners(60),
              "Stop releases a common tone without ending the pedal's separate claim on it");
    }
    {
        Voices<4> phrase;
        History chromatic;
        const auto approach = phrase.on(63, c, firm, {0, 120, 100}, &chromatic);
        const auto landing = phrase.on(64, c, firm, {200, 120, 0}, &chromatic);
        const auto clash = phrase.on(63, c, firm, {1000, 120, 100}, &chromatic);
        check(approach.pitch == 63 && landing.pitch == 64 && clash.pitch == 63 &&
              phrase.change(approach.id, f, adapt).action == Held::Hold &&
              phrase.change(clash.id, f, adapt).to == 65 &&
              phrase.off(approach.id).pitch == 63 && phrase.off(clash.id).pitch == 65,
              "a resolved chromatic approach and a held clash get different held-note treatment");
    }
    Settings scaleRestrike = scale;
    scaleRestrike.held = Held::Restrike;
    Source dbKey = db;
    dbKey.key = {0x56B, 1}; // D-flat major
    const auto sharp = keys.on(61, dbKey, scaleRestrike, {});
    const auto moved = keys.change(sharp.id, dm, scaleRestrike);
    const auto released = keys.off(sharp.id);
    check(sharp.pitch == 61 && moved.action == Held::Restrike && moved.from.pitch == 61 && moved.to == 60 &&
          released.pitch == 60 && released.last, "Scale restrike pulls C sharp down in C major over D minor");
    Voices<3> pad;
    const auto root = pad.on(60, c, strict, {}), third = pad.on(64, c, strict, {}), fifth = pad.on(67, c, strict, {});
    check(pad.change(root.id, f, adapt).action == Held::Hold && pad.change(third.id, f, adapt).to == 65 &&
          pad.change(fifth.id, f, adapt).to == 69 && pad.off(root.id).pitch == 60 &&
          pad.off(third.id).pitch == 65 && pad.off(fifth.id).pitch == 69, "C E G to F major keeps C and avoids doubling F on a tie");

    Link links[3];
    Chord played[3];
    check(links[1].follow == Follow::Auto && connect(links, 3, 0, {Follow::Song}) &&
          connect(links, 3, 1, {Follow::Auto, 0}) && connect(links, 3, 2, {Follow::Track, 1}), "Song to A, A to B, B to C");
    check(!connect(links, 3, 0, {Follow::Track, 2}) && !connect(links, 3, 1, {Follow::Auto, 1}) &&
          !connect(links, 3, 2, {Follow::Track, 3}) && links[0].follow == Follow::Song && links[1].leader == 0,
          "refuse long loops, self links and absent slots without damaging the chain");
    auto source = [&](int i) { return resolve(links[i], c, played, 3); };
    check(source(1).now == c.now && decide(61, source(2), strict, {}) == 61, "idle Auto falls back to song, idle Track plays freely");
    const int heardA = decide(66, source(0), strict, {});
    played[0].notes = 1 << 6;   // A played F sharp even though its song chord pulled it to G
    const Source leader = source(1);
    check(leader.now == c.now && leader.played.notes == 1 << 6 && leader.key == c.key &&
          decide(65, leader, {Mode::Scale}, {}) == 65 && decide(64, leader, strict, {}) == 66,
          "the song key, written chord and leader's actual pitches remain distinct");
    const auto b = keys.on(64, source(1), strict, {});
    played[1].notes = 1 << 4;
    check(heardA == 67 && b.pitch == 66 && decide(65, source(2), strict, {}) == 64 && source(0).now == c.now,
          "each track can follow its leader's played pitches, and song-only ignores the tracks");
    played[0] = {};
    const auto next = keys.on(64, source(1), strict, {});
    check(next.pitch == 64 && keys.change(b.id, source(1), adapt).action == Held::Hold &&
          keys.off(b.id).pitch == 66 && keys.off(next.id).pitch == 64, "Auto returns to the song at release without cutting a held follower");
    played[0] = db.now;
    const auto live = keys.on(61, source(1), strict, {});
    check(connect(links, 3, 1, {Follow::Song}) && keys.change(live.id, source(1), adapt).action == Held::Hold &&
          decide(61, source(1), strict, {}) == 60 && keys.off(live.id).pitch == 61, "manual source switch affects only new attacks");

    const Chord shell{(1 << 4) | (1 << 11), 0, 4, 4};
    const Chord openFifth{(1 << 0) | (1 << 7), 0, 0, 0};
    const auto inferred = infer(shell, maj7.now);
    check(inferred.notes == seventh && inferred.root == 0 && inferred.bass == 4 &&
          infer(shell, {}).notes == shell.notes && infer(openFifth, maj7.now).notes == openFifth.notes,
          "a rootless third and seventh can use written context, an open fifth stays open");
    const Chord inversion{triad, 0, 4, 4};
    check(infer(inversion, {}).root == 0 && infer(inversion, {}).bass == 4,
          "an inversion keeps its played bass and identifies the voiced chord root");
    const Chord cEandG{triad, 0, 0, 0};
    const auto exact = resolve({Follow::Track, 0}, maj7, &cEandG, 1);
    const auto interpreted = resolve({Follow::Chord, 0}, maj7, &cEandG, 1);
    check(decide(71, exact, strict, {}) == 72 && decide(71, interpreted, strict, {}) == 71,
          "Leader Only uses played pitches, while Leader Chords can infer a written extension");
    const Chord heldSeventh{seventh, 0, 0, 0};
    const auto heldColours = resolve({Follow::Track, 0}, {{}, {major, 0}}, &heldSeventh, 1);
    check(decide(62, heldColours, colour, {}) == 62 && decide(69, heldColours, colour, {}) == 69 &&
          decide(65, heldColours, colour, {}) != 65,
          "a live Cmaj7 allows the ninth and thirteenth while the unapproved eleventh still moves");
}

} // namespace al::magnet::test
