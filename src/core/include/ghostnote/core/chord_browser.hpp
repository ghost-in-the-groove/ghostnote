// SPDX-License-Identifier: AGPL-3.0-or-later
// Ranked multi-position chord browser, synchronised staff/tab/fretboard/keyboard
// preview builders, and audition-song helper (Milestone 9E, CH-08).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_rank.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Compact difficulty rating summarised on each browsed position card.
enum class ChordDifficultyLabel : std::uint8_t {
    Easy,
    Intermediate,
    Advanced,
};
template <>
struct EnumNames<ChordDifficultyLabel> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"easy", "intermediate", "advanced"});
};
static_assert(namesEnd(ChordDifficultyLabel::Advanced));

/// Per-string diagram, tablature, and fretboard state for one position card.
struct ChordDiagramString {
    int string = 1; // 1-based physical string
    int fret = -1;  // -1 muted, 0 open/at capo, >0 relative fret
    int physicalFret = -1;
    int finger = 0; // 0 none/open, 1..4 fretting finger
    bool muted = true;
    bool open = false;
    std::optional<int> midi{};
    std::optional<Pitch> pitch{};
    std::string pitchName{};

    friend constexpr bool operator==(const ChordDiagramString&,
                                     const ChordDiagramString&) = default;
};

/// One ranked chord position card ready for grid/list rendering and preview.
struct ChordPositionCard {
    std::size_t rank = 1;
    std::string shapeText{};
    bool fretted = true;
    int baseFret = 1;
    int lowestFret = 0;
    int highestFret = 0;
    int capo = 0;
    std::vector<ChordDiagramString> strings{};
    std::vector<BarreSpan> barres{};
    std::vector<int> soundingMidi{};
    std::vector<std::string> soundingNoteNames{};
    ChordDifficultyLabel difficulty = ChordDifficultyLabel::Easy;
    std::int64_t totalPenalty = 0;
    std::string explanation{};

    friend bool operator==(const ChordPositionCard&, const ChordPositionCard&) = default;
};

/// Synchronised notation, tablature, fretboard, keyboard, and audition snapshot
/// for the currently selected position card.
struct ChordPreviewSnapshot {
    bool hasSelection = false;
    bool fretted = false;
    bool keyboard = false;
    int capo = 0;
    int baseFret = 1;
    std::string chordSymbol{};
    std::string trackName{};
    std::vector<int> staffMidi{};
    std::vector<std::string> staffNoteNames{};
    std::vector<ChordDiagramString> tablatureStrings{};
    std::vector<BarreSpan> fretboardBarres{};
    std::vector<int> keyboardMidi{};
    std::vector<int> auditionMidi{};

    friend bool operator==(const ChordPreviewSnapshot&, const ChordPreviewSnapshot&) = default;
};

/// One page of ranked chord position cards with status and paging metadata.
struct ChordBrowsePage {
    ChordSearchStatus status = ChordSearchStatus::NoValidShape;
    std::vector<ChordPositionCard> cards{};
    std::size_t pageOffset = 0;
    std::size_t pageSize = 12;
    std::size_t totalRetained = 0;
    std::size_t nextPageOffset = 0;
    bool hasMore = false;
    std::string limitation{};
    std::string suggestionReason{};
    std::vector<FilterValidationIssue> filterIssues{};
    ChordSearchStats stats{};

    friend bool operator==(const ChordBrowsePage&, const ChordBrowsePage&) = default;
};

/// Maps rank metrics into an Easy / Intermediate / Advanced difficulty label.
[[nodiscard]] ChordDifficultyLabel classifyChordDifficulty(const ChordRankScore& score) noexcept;

/// Computes a chord diagram's starting fret (`1` at the nut when `highestFret <= 4`, ADR-0080).
[[nodiscard]] int computeDiagramBaseFret(int lowestStoppedFret, int highestFret) noexcept;

/// Converts a ranked fretted shape into a full UI-ready ChordPositionCard.
[[nodiscard]] ChordPositionCard buildFrettedPositionCard(const RankedChordCandidate& ranked,
                                                         int capo);

/// Builds deterministic root-position and inversion voicings for keyboard/pitched instruments.
[[nodiscard]] std::vector<ChordPositionCard>
buildKeyboardPositionCards(const ChordAnalysis& chord, const ResolvedInstrument& instrument,
                           int minMidi = 48, int maxMidi = 84,
                           SpellingPreference spelling = SpellingPreference::Sharps);

/// What a chord search needs to know about one place in the song: the instrument
/// there, the strings other voices (or ties) hold, and the accidental spelling
/// the key signature asks for. The app and the CLI both build it here.
struct ChordSearchPlace {
    ResolvedInstrument instrument{};
    std::vector<int> reservedStrings{};
    SpellingPreference spelling = SpellingPreference::Sharps;
};

/// Resolves the chord search context at `place` (`track`, `staff`, `measure`,
/// `voice` and the `beat` index within that voice; `string` is ignored). The
/// reserved strings are those of `reservedStringsAt` at the beat's offset, and
/// the spelling is flats for a key signature with flats, sharps otherwise.
/// Throws `std::out_of_range` if the place is outside the song or
/// `maxPhysicalFret < 0`.
[[nodiscard]] ChordSearchPlace chordSearchPlaceAt(const Song& song, const Caret& place,
                                                  int maxPhysicalFret = 24);

/// Searches, ranks, and pages playable chord positions for `instrument` (fretted or keyboard).
[[nodiscard]] ChordBrowsePage browseChordPositions(
    const ResolvedInstrument& instrument, const ChordAnalysis& chord,
    const ChordShapeFilters& filters = chordFilterPreset(ChordDifficulty::Intermediate),
    const ChordRankContext& context = {}, std::span<const int> reservedStrings = {},
    SpellingPreference spelling = SpellingPreference::Sharps, const ChordSearchBounds& bounds = {},
    std::size_t pageOffset = 0, ChordSearchCache* cache = nullptr);

/// Synchronises staff, tablature/fretboard, keyboard, and audition state for `selectedCard`.
[[nodiscard]] ChordPreviewSnapshot buildChordPreview(const ChordPositionCard* selectedCard,
                                                     const ResolvedInstrument& instrument,
                                                     std::string_view chordSymbol);

/// Builds a 1-measure audition Song sounding `card` with `(track, staff, measure)`'s
/// active instrument, mix, clef, tuning, and capo.
[[nodiscard]] Song buildChordAuditionSong(const Song& sourceSong, std::size_t track,
                                          std::size_t staff, std::size_t measure,
                                          const ChordPositionCard& card);

} // namespace ghostnote::core
