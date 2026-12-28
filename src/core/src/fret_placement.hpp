// SPDX-License-Identifier: AGPL-3.0-or-later
// Placing the notes of a fretted staff on strings that play their pitches,
// for transposition (ADR-0026) and pasting (ADR-0027). Private to ghostnote_core.
#pragma once

#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace ghostnote::core::detail {

/// A natural harmonic of the beat before that became an artificial one: the
/// key it had at its node and the pitch now fretted under it.
struct Refretted {
    int key = -1; ///< -1 for none
    Pitch pitch{};
};

/// Where the last notes of a voice went, by the string (1 the highest) they
/// were on, so a tie or a hammer-on stays with its note.
struct Followed {
    std::array<int, Tuning::kMaxStrings + 1> string{}; ///< 0 before any note
    std::array<Refretted, Tuning::kMaxStrings + 1> refretted{};
};

/// One Followed per voice, carried from measure to measure.
using FollowedByVoice = std::array<Followed, Measure::kMaxVoices>;

/// Gives every note with a fret position in `content` a position on `tuning`
/// (frets counted from `capo`) that plays its pitch. A note keeps its string
/// when its fret there is on the neck. Otherwise it takes the nearest free
/// string in its beat, the higher of two as near; a tied or hammered note
/// first tries the string its note went to. A natural harmonic keeps its
/// node: the same fret on its own or another string, else it becomes an
/// artificial harmonic over a fretted note, with the notes tied on to it at
/// the fret it went to. Throws std::invalid_argument, naming measure `measure`
/// (0-based), when no free string can play a note.
void placeOnStrings(Measure& content, const Tuning& tuning, int capo, FollowedByVoice& followed,
                    std::size_t measure);

/// The key on each string (1 the highest) in the last beat of a voice, 0 for
/// none: where a note tied from it goes on.
using KeysHeld = std::array<int, Tuning::kMaxStrings + 1>;
using KeysHeldByVoice = std::array<KeysHeld, Measure::kMaxVoices>;

/// What the last beats of `content` hold.
KeysHeldByVoice keysHeldAtEnd(const Measure& content);

/// Gives every note without a fret position in `content` the lowest fret on a
/// string that no other note starting with it is on, in any voice, as
/// tablature draws it (ADR-0150): the highest notes first, and a tied one on
/// the string it is held on. Returns the pitches that no such string plays,
/// left without; a natural harmonic is too, for its fret would be another
/// sound, and is not told.
std::vector<Pitch> giveStrings(Measure& content, const Tuning& tuning, int capo,
                               KeysHeldByVoice& held);

} // namespace ghostnote::core::detail
