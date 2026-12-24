// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// One sounding note (ADR-0004). `pitch` is the sounding (concert) pitch; on a
/// fretted staff `position` says where it is played and must sound `pitch` under
/// the staff's tuning and capo. Percussion notes use the General MIDI percussion
/// key as the pitch's MIDI number.
struct Note {
    Pitch pitch{};
    std::optional<FretPosition> position{};
    // These two bytes use the gap before effects. Zero uses the pitch / no source.
    std::uint8_t drumArticulation = 0;
    std::uint8_t drumSource = 0;
    NoteEffects effects{};

    friend bool operator==(const Note&, const Note&) = default;
};

/// Small notes played just before a beat, or on it, that take no time in the
/// rhythm (ADR-0079). `duration` is the written value; an on-beat grace borrows
/// its time from its own beat, the others from the beat before.
struct Grace {
    Duration duration{};
    std::vector<Note> notes{};
    bool onBeat = false;

    friend bool operator==(const Grace&, const Grace&) = default;
};

/// Where a chord's strings are stopped, drawn as a small grid (ADR-0080).
/// `frets[i]` is string i + 1, the top line of the tablature downwards, counted
/// from the capo like notes' frets; `firstFret` is the fret at the top of the
/// grid, 1 at the nut.
struct ChordDiagram {
    static constexpr std::int8_t kMuted = -1; // a string not played

    std::uint8_t firstFret = 1;
    std::vector<std::int8_t> frets{};

    /// The diagram of these frets: the grid starts at the nut unless a fret
    /// lies past the fourth, and at the lowest stopped fret then.
    [[nodiscard]] static ChordDiagram ofFrets(std::vector<std::int8_t> frets);

    friend bool operator==(const ChordDiagram&, const ChordDiagram&) = default;
};

/// The harmony named above a beat, "Am7" or "C/G", with its diagram on fretted
/// instruments (ADR-0080). It does not sound.
struct ChordSymbol {
    std::string name{};
    std::optional<ChordDiagram> diagram{};

    friend bool operator==(const ChordSymbol&, const ChordSymbol&) = default;
};

/// One syllable sung on a beat (ADR-0084). `hyphen` joins it to the next
/// syllable of its word, drawn between them; `extend` holds it over the notes
/// after it that sing nothing in its verse, drawn as a line (a melisma);
/// `lineEnd` ends the line of the poem it belongs to (ADR-0480), which the
/// score does not show. Empty text: nothing is sung there.
struct Syllable {
    std::string text{};
    bool hyphen = false;
    bool extend = false;
    bool lineEnd = false;

    friend bool operator==(const Syllable&, const Syllable&) = default;
};

/// Notes that start together and share a written duration. No notes = a rest.
/// `graces` lead into the beat, in the order they are played (ADR-0079);
/// `chord` names its harmony, shared by the beats that name the same one
/// (ADR-0080); `text` is written above it (ADR-0081); `lyrics` holds the
/// syllable of each verse sung on it, verse n + 1 at index n, never ending
/// with an empty one (ADR-0084). None of them sounds, and neither does
/// `room` (ADR-0152): space added before the beat's column, or taken from it,
/// in quarter staff spaces. It takes a byte of the padding after `duration`,
/// so a beat is no larger for it.
struct Beat {
    static constexpr int kMinRoom = -8; ///< quarter staff spaces: -2 staff spaces
    static constexpr int kMaxRoom = 40; ///< 10 staff spaces

    /// Whether `quarters` of a staff space are room a beat may have.
    [[nodiscard]] static constexpr bool roomInRange(double quarters) noexcept {
        return quarters >= kMinRoom && quarters <= kMaxRoom;
    }

    Duration duration{};
    std::int8_t room = 0;
    std::vector<Note> notes{};
    BeatEffects effects{};
    std::vector<Grace> graces{};
    SharedOptional<ChordSymbol> chord{};
    SharedOptional<std::string> text{};
    SharedOptional<std::vector<Syllable>> lyrics{};

    [[nodiscard]] bool isRest() const noexcept { return notes.empty(); }

    friend bool operator==(const Beat&, const Beat&) = default;
};

/// A sequence of beats. Positions are derived from the durations, never stored.
struct Voice {
    std::vector<Beat> beats{};

    [[nodiscard]] bool isEmpty() const noexcept { return beats.empty(); }

    /// Total length in whole notes.
    [[nodiscard]] Fraction length() const;

    /// Start of beat `index` from the start of the measure, in whole notes.
    /// Throws std::out_of_range for a missing beat.
    [[nodiscard]] Fraction startOf(std::size_t index) const;

    friend bool operator==(const Voice&, const Voice&) = default;
};

/// A measure repeat sign (simile, ADR-0102): the measure plays the music of
/// the measure, or the two measures, before it instead of music of its own.
enum class MeasureRepeat : std::uint8_t {
    None,
    One,       ///< repeats the measure before
    TwoFirst,  ///< with the next measure, repeats the two measures before
    TwoSecond, ///< the second measure of a two-measure repeat
};
template <>
struct EnumNames<MeasureRepeat> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"none", "one", "two-first", "two-second"});
};
static_assert(namesEnd(MeasureRepeat::TwoSecond));

/// The content of one staff in one measure: up to four independent voices.
struct Measure {
    static constexpr std::size_t kMaxVoices = 4;

    std::array<Voice, kMaxVoices> voices{};
    /// The tuning a fretted staff's strings change to from the start of this
    /// measure until the next change (ADR-0201), with as many strings as the
    /// staff's tuning; none keeps the tuning in force. Before the small fields,
    /// so they share its padding.
    SharedOptional<Tuning> tuning{};
    /// The clef the staff changes to from the start of this measure until the
    /// next change (ADR-0087); none keeps the clef in force.
    std::optional<Clef> clef{};
    /// The measure repeats music before it (ADR-0102); repeatSource() says
    /// which measure is played.
    MeasureRepeat repeat = MeasureRepeat::None;

    [[nodiscard]] bool isEmpty() const noexcept;

    friend bool operator==(const Measure&, const Measure&) = default;
};

/// Roughly how many bytes `measure` holds: the object and what its vectors,
/// strings and shared values hold, by capacity, without the allocator's own.
/// The vectors are those of its beats, notes and grace notes and of the points
/// of their bend and whammy curves. For choosing what to let go of (ADR-0121),
/// not an exact count.
[[nodiscard]] std::size_t approximateBytes(const Measure& measure) noexcept;

} // namespace ghostnote::core
