// SPDX-FileCopyrightText: 2026 Ilja V. Jakovliev
// SPDX-License-Identifier: GPL-3.0-or-later
// Credit must be kept: ADDITIONAL-TERMS.md (GPLv3 section 7).
// "Your playing" in the song (engine: core/hands.h): a modulator of type "hands". p.learn (on unless 0): a knob it moves, let go
// while somebody plays, is a moment it remembers; a route keeps its own moments in "ex": [the five numbers, the knob's place, ...].
#pragma once
#include <string>
#include <vector>

#include "../engine/core/hands.h"
#include "value.h"

namespace fn::song {

class Song;
std::vector<al::hands::Moment> handsMoments(const fm::Value& route);
size_t handsLearned(const fm::Value& mod);          // moments of all its knobs
fm::Value handsForget(const fm::Value& mod);        // the same one, knowing nothing
std::string handsWatch(const std::string& pid, const std::string& mod);  // where the engine leaves how it is played now

// What the hand that lets a knob go teaches: asked at that moment, written a frame later, when the knob's own value is in the song
struct HandsLesson { std::string pid, mod; al::hands::Moment m; double was = 0, at = 0, t = 0; };  // the knob before and after the turn, and when it was let go
std::vector<HandsLesson> handsAsk(const Song& s, const std::string& pid, double at);  // at: where the hand left the knob, 0..1; empty: nobody plays, or nothing learns here
bool handsWrite(Song& s, const std::vector<HandsLesson>& L);                          // part of the newest undo step

// Voice Effects that learned the singer's notes while they sang (engine: core/note_sense.h): kept in the song with the take, so
// the take and an export are tuned by them. Returns whether the song changed
bool keepSungNotes(Song& s, int track);

}  // namespace fn::song
