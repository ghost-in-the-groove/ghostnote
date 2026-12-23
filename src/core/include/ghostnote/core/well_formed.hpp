// SPDX-License-Identifier: AGPL-3.0-or-later
// Whether a song is well formed (ADR-0399): the structural answer beside
// validate()'s musical one (validation.hpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace ghostnote::core {

class Song;

/// The finest offset into a measure a song holds: a tempo, mix or effect
/// change's offset, normalised, has a denominator of at most 2^22.
inline constexpr std::int64_t kMaxOffsetDenominator = std::int64_t{1} << 22;

/// The most a song holds. A file is not written with more, and no reader
/// takes more, so that what saves opens again. Beats count grace chords, and
/// notes their notes.
inline constexpr std::size_t kMaxSongTracks = 128;
inline constexpr std::size_t kMaxTrackStaves = 16;
inline constexpr std::size_t kMaxFileMeasures = 100'000;
inline constexpr std::size_t kMaxSongMeasureSlots = 500'000; ///< tracks * staves * measures
inline constexpr std::size_t kMaxVoiceBeats = 4096;          ///< in one measure
inline constexpr std::size_t kMaxBeatNotes = 128;            ///< of a beat or a grace chord
inline constexpr std::size_t kMaxBeatGraces = 128;
inline constexpr std::size_t kMaxSongBeats = 1'000'000;
inline constexpr std::size_t kMaxSongNotes = 2'000'000;

// The limits a person can reach by editing are held at the edit, so that the
// song in their hands can always be saved.

/// Whether `song` takes `added` more measures: at most kMaxFileMeasures, and
/// kMaxSongMeasureSlots over all its staves.
[[nodiscard]] bool hasRoomForMeasures(const Song& song, std::size_t added) noexcept;

/// Whether `song` takes one more track, of `staves` staves: at most
/// kMaxSongTracks, and kMaxSongMeasureSlots over all the staves.
[[nodiscard]] bool hasRoomForTrack(const Song& song, std::size_t staves) noexcept;

/// What keeps `song` from being well formed, or nullopt when it is. A well
/// formed song holds every value in its range (tempos, rooms, trills, bends,
/// frets, velocities, played timing, mix values, layouts, signatures), every
/// change at an offset inside its measure and in order, every text as valid
/// UTF-8, a consistent structure (each staff as many measures as the song,
/// string counts that agree, named loops inside the song with unique names,
/// effect chains, sends and rigs as they may be held), and no more than the
/// limits above. Such a song saves as a .ghost file and opens again; every
/// reader holds what it reads to this.
///
/// The answer names the first broken invariant and where it is, e.g.
/// "track 1 staff 1 measure 2 room 99 is out of range". validate() answers
/// the musical questions (do the voices fill their measures, does a fret
/// sound its pitch); a well-formed song may still have such issues.
[[nodiscard]] std::optional<std::string> malformation(const Song& song);

} // namespace ghostnote::core
