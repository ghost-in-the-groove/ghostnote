// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether a song is well formed (ADR-0399): the structural answer beside
// validate()'s musical one (validation.hpp).
#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace ghostnote::core {

class Song;

/// The finest offset into a measure a song holds: a tempo, mix or effect
/// change's offset, normalised, has a denominator of at most 2^22.
inline constexpr std::int64_t kMaxOffsetDenominator = std::int64_t{1} << 22;

/// What keeps `song` from being well formed, or nullopt when it is. A well
/// formed song holds every value in its range (tempos, rooms, trills, bends,
/// frets, velocities, played timing, mix values, layouts, signatures), every
/// change at an offset inside its measure and in order, every text as valid
/// UTF-8, and a consistent structure (each staff as many measures as the song,
/// string counts that agree, named loops inside the song with unique names,
/// effect chains, sends and rigs as they may be held). Such a song saves as a
/// .ghost file and opens again; every reader holds what it reads to this.
///
/// The answer names the first broken invariant and where it is, e.g.
/// "track 1 staff 1 measure 2 room 99 is out of range". validate() answers
/// the musical questions (do the voices fill their measures, does a fret
/// sound its pitch); a well-formed song may still have such issues.
[[nodiscard]] std::optional<std::string> malformation(const Song& song);

} // namespace ghostnote::core
