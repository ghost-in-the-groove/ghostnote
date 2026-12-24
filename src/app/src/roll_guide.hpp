// SPDX-License-Identifier: AGPL-3.0-or-later
// What a guitarist reads over the piano roll (ADR-0487): the parts of the song
// as they are played, its chords, where the fretting hand is, the runs of palm
// mute and let ring, and the strokes of the pick. Worked out from the written
// beats once for a sequence, apart from Qt Quick so that it is tested without
// a window.
#pragma once

#include <ghostnote/core/piano_roll.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::core {
class Song;
} // namespace ghostnote::core

namespace ghostnote::app {

/// A section of the song each time it plays, in seconds of the sequence.
struct RollPart {
    double start = 0.0;
    double end = 0.0;
    std::size_t measure = 0; ///< the written measure it starts at
    std::string name{};
    int pass = 1; ///< which of the times it plays from that measure
    int of = 1;   ///< how many there are
    friend bool operator==(const RollPart&, const RollPart&) = default;
};

/// A chord named over a beat, each time it is played.
struct RollChord {
    double at = 0.0;
    std::string name{};
    friend bool operator==(const RollChord&, const RollChord&) = default;
};

/// Notes the fretting hand plays without leaving a position: five frets at the
/// most, open strings and dead notes aside.
struct HandSpan {
    double start = 0.0;
    double end = 0.0;
    int low = 0; ///< the lowest fret stopped; 0 when every string is open
    int high = 0;
    int jump = 0;      ///< how far the hand came from the position before, in frets
    bool wide = false; ///< a chord in it asks for more than five frets
    friend bool operator==(const HandSpan&, const HandSpan&) = default;
};

/// Beats one after another with palm mute, or left to ring.
struct TechniqueRun {
    enum class Kind : std::uint8_t { PalmMute, LetRing };
    Kind kind = Kind::PalmMute;
    double start = 0.0;
    double end = 0.0;
    friend bool operator==(const TechniqueRun&, const TechniqueRun&) = default;
};

/// A beat struck with the pick, or strummed, down or up.
struct RollStroke {
    double at = 0.0;
    core::RollNoteRef note{}; ///< the beat's first note
    bool down = true;
    bool strum = false; ///< written as a strum, which can be opened, not a pick stroke
    int ticks = 0;      ///< how long the strum takes, in 1/480 of a quarter; 0 by itself
    friend bool operator==(const RollStroke&, const RollStroke&) = default;
};

/// Everything over the notes of one staff, in the order it is played.
struct RollGuide {
    std::vector<RollPart> parts{};
    std::vector<RollChord> chords{};
    std::vector<HandSpan> hand{};
    std::vector<TechniqueRun> runs{};
    std::vector<RollStroke> strokes{};
    friend bool operator==(const RollGuide&, const RollGuide&) = default;
};

/// The guide over staff `staff` of `track`, `sequence` being built from `song`.
/// The hand, the technique and the strokes are those of a fretted staff.
/// Chords named on another track's beats count where this one names none.
[[nodiscard]] RollGuide rollGuide(const audio::Sequence& sequence, const core::Song& song,
                                  std::size_t track, std::size_t staff);

/// The hand's distance from which a jump is worth a warning.
inline constexpr int kHandJump = 5;

/// The notes of the staff struck from `from` until `to`, in seconds of the
/// sequence: what a click on a part of the guide selects. `only` keeps those
/// with that technique.
[[nodiscard]] std::vector<core::RollNoteRef>
rollNotesBetween(const audio::Sequence& sequence, const core::Song& song, std::size_t track,
                 std::size_t staff, double from, double to,
                 const TechniqueRun::Kind* only = nullptr);

} // namespace ghostnote::app
