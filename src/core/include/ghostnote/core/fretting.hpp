// SPDX-License-Identifier: AGPL-3.0-or-later
// Fretting (ADR-0196): strings and frets chosen for the notes of a passage so
// that the fretting hand moves and stretches as little as it can.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace ghostnote::core {

/// What to fret: measures [first, first + count) of the fretted staves of
/// `tracks`, every track when empty.
struct Fretting {
    std::size_t first = 0;
    std::size_t count = std::numeric_limits<std::size_t>::max(); ///< to the end
    std::vector<std::size_t> tracks{};
};

/// How far the fretting hand travels over some notes. The hand covers four
/// frets, one a finger; it shifts when the next notes lie outside them.
struct HandMoves {
    std::size_t shifts = 0;    ///< times the hand goes to another position
    std::size_t frets = 0;     ///< frets it goes over in all
    std::size_t stretches = 0; ///< moments its notes lie over more than four frets

    friend constexpr bool operator==(const HandMoves&, const HandMoves&) noexcept = default;
};

/// A note fretting moves: where it is in the song, and where it was and goes.
struct FretMove {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    std::optional<std::size_t> grace{}; ///< in the beat's grace notes, or one of its notes
    std::size_t note = 0;
    FretPosition from{};
    FretPosition to{};

    friend bool operator==(const FretMove&, const FretMove&) = default;
};

struct FrettingResult {
    /// One undo step, "Choose strings and frets"; null when no note moves.
    std::unique_ptr<Command> command{};
    std::vector<FretMove> moves{}; ///< in the order of the staves, measures and voices
    HandMoves before{};            ///< the hand over the notes as they were
    HandMoves after{};             ///< and as they are placed
};

/// Chooses a string and fret for each note of `what` (ADR-0196): of every
/// way to play the passage, one where the hand shifts least and least far,
/// stretches least, and, of ways as good, moves the fewest notes and stays
/// lowest on the neck. Open strings leave the hand free; a rest or an open
/// string before a shift makes it cheaper. A note keeps the string of the
/// note it is tied from, a hammer-on, pull-off or slide stays on its string
/// when it can, and a bent note or one with vibrato avoids open strings. The
/// passage joins the measures on either side as they are.
///
/// These notes keep their place: a natural harmonic (its node is the sound),
/// a note with its finger written (ADR-0093), one tied to or from a note
/// outside the measures, over a measure repeat (ADR-0102) or into a change of
/// tuning (ADR-0201), and one its tuning cannot play elsewhere.
///
/// Throws std::out_of_range for a missing track or a first measure past the
/// end. Staves without strings are left alone.
[[nodiscard]] FrettingResult chooseFrets(const Song& song, const Fretting& what);

/// The notes of a track that no string of its tuning plays.
struct StringlessNotes {
    std::size_t track = 0;
    std::size_t measure = 0; ///< the first with one
    std::size_t count = 0;
};

/// Gives a string and a fret to the notes on fretted staves that have none, as
/// music read from a file that says none does: those where tablature shows
/// them (ADR-0150), so that they are edited there. Returns those left without.
std::vector<StringlessNotes> giveStrings(Song& song);

} // namespace ghostnote::core
