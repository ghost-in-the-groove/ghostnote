// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/shared_value.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

class Tuning;

/// What code paths an instrument needs (docs/instruments.md). Everything else
/// about an instrument is data.
enum class InstrumentKind : std::uint8_t {
    Fretted,    // has a tuning; can show tablature
    Percussion, // notes are General MIDI percussion keys placed by a drum map
    Keyboard,   // usually two staves
    Pitched,    // any other melodic instrument or voice
};
template <>
struct EnumNames<InstrumentKind> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"fretted", "percussion", "keyboard", "pitched"});
};
static_assert(namesEnd(InstrumentKind::Pitched));

enum class Clef : std::uint8_t {
    Treble,
    Treble8vb, // guitar: sounds an octave below the written note
    Bass,
    Bass8vb, // bass guitar
    Alto,
    Tenor,
    Percussion,
};
template <>
struct EnumNames<Clef> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"treble", "treble-8vb", "bass", "bass-8vb", "alto", "tenor", "percussion"});
};
static_assert(namesEnd(Clef::Percussion));

/// Whether `clef` is written with the 8 under it: an octave above the sound.
[[nodiscard]] constexpr bool hasOctave(Clef clef) noexcept {
    return clef == Clef::Treble8vb || clef == Clef::Bass8vb;
}

/// The clef of a fretted staff that is given none: the bass's when its highest
/// open string is F3 or lower, else the guitar's.
[[nodiscard]] Clef frettedClef(const Tuning& tuning) noexcept;

/// The clef a change to `clef` writes on a staff whose own clef is `own`
/// (ADR-0087): the staff keeps its octave, which is in the instrument's written
/// offset, so on a staff with an octave clef the treble and bass clefs become
/// their octave forms and elsewhere the octave forms become the plain ones.
[[nodiscard]] constexpr Clef writtenClef(Clef own, Clef clef) noexcept {
    const bool octave = hasOctave(own);
    if (clef == Clef::Treble || clef == Clef::Treble8vb) {
        return octave ? Clef::Treble8vb : Clef::Treble;
    }
    if (clef == Clef::Bass || clef == Clef::Bass8vb) {
        return octave ? Clef::Bass8vb : Clef::Bass;
    }
    return clef;
}

/// Portable labels from the score. They never designate local files.
struct GpSound {
    int program = 0;
    std::string patch{};
    std::string name{};
    friend bool operator==(const GpSound&, const GpSound&) = default;
};
using GpSounds = std::vector<GpSound>;
struct Instrument {
    std::string name{};
    InstrumentKind kind = InstrumentKind::Pitched;
    int midiProgram = 0;   // General MIDI program, 0-based
    int writtenOffset = 0; // semitones the written note sits above the sound

    SharedOptional<DrumKit> kit{};
    SharedOptional<GpSounds> gpSounds{};

    friend bool operator==(const Instrument&, const Instrument&) = default;
};

/// The catalogue family an instrument preset belongs to (docs/instruments.md).
enum class InstrumentFamily : std::uint8_t {
    Guitars,
    Basses,
    Keyboards,
    Percussion,
    Strings,
    Winds,
    Brass,
    Voices,
    Folk,
};
template <>
struct EnumNames<InstrumentFamily> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"guitars", "basses", "keyboards", "percussion", "strings",
                                         "winds", "brass", "voices", "folk"});
};
static_assert(namesEnd(InstrumentFamily::Folk));

/// A family of the instrument catalogue, with its stable identifier and English
/// label.
struct InstrumentFamilyInfo {
    InstrumentFamily family;
    std::string_view id;
    std::string_view name;
};

/// The kind of instrument General MIDI's `program` sounds like: pianos (0-7) are
/// keyboards, guitars and basses (24-39) are fretted, everything else is
/// pitched.
[[nodiscard]] constexpr InstrumentKind instrumentKindOf(int program) noexcept {
    return program >= 0 && program <= 7     ? InstrumentKind::Keyboard
           : program >= 24 && program <= 39 ? InstrumentKind::Fretted
                                            : InstrumentKind::Pitched;
}

/// A ready-made instrument: what a new track of this kind starts with.
struct InstrumentPreset {
    std::string_view id;   // stable identifier, e.g. "electric-guitar"
    std::string_view name; // default track name
    InstrumentFamily family;
    InstrumentKind kind;
    int midiProgram;
    int writtenOffset;
    int staffCount;                            // 1 or 2
    std::array<Clef, 2> clefs;                 // one per staff
    std::string_view tuningPreset;             // Tuning::preset() id; empty when not fretted
    std::span<const std::string_view> aliases; // searchable alternate English names
};

/// The nine catalogue families in display order.
[[nodiscard]] std::span<const InstrumentFamilyInfo> instrumentFamilies() noexcept;

/// nullptr when there is no family with that id.
[[nodiscard]] const InstrumentFamilyInfo* findInstrumentFamily(std::string_view id) noexcept;

/// English label of `family`.
[[nodiscard]] std::string_view instrumentFamilyName(InstrumentFamily family) noexcept;

/// Every supported instrument preset, grouped in `instrumentFamilies()` order.
[[nodiscard]] std::span<const InstrumentPreset> instrumentPresets() noexcept;

/// The presets belonging to `family` (zero allocation, contiguous subspan).
[[nodiscard]] std::span<const InstrumentPreset> instrumentPresets(InstrumentFamily family) noexcept;

/// One preset for each General MIDI program, "midi-0" to "midi-127", so that a
/// track can start from any sound (ADR-0485). Each is staved, tuned and
/// transposed as the first of `instrumentPresets()` with that program, or as
/// instrumentKindOf() says where there is none. They belong to no list of
/// instruments and have no aliases.
[[nodiscard]] std::span<const InstrumentPreset> soundPresets() noexcept;

/// The preset with that id among `instrumentPresets()` and `soundPresets()`;
/// nullptr when there is none.
[[nodiscard]] const InstrumentPreset* findInstrumentPreset(std::string_view id) noexcept;

/// Default string count for a preset's tuning, or 0 when not fretted.
[[nodiscard]] int defaultStringCount(const InstrumentPreset& preset);

/// The General MIDI name of `program`, counting from 0 ("Overdriven Guitar"
/// is 29); empty outside 0 to 127.
[[nodiscard]] std::string_view generalMidiName(int program) noexcept;
/// Whether `instrument` is played with a bow: General MIDI's strings but its
/// plucked ones and its timpani, and the string ensembles.
[[nodiscard]] bool isBowed(const Instrument& instrument) noexcept;
/// The General MIDI program of plucked strings, "Pizzicato Strings".
inline constexpr int kPizzicatoProgram = 45;

/// The General MIDI family of `program`, one for each eight programs
/// ("Guitar" for 24 to 31); empty outside 0 to 127.
[[nodiscard]] std::string_view generalMidiFamily(int program) noexcept;

/// A piece of the drum kit: its General MIDI percussion key and English name.
struct DrumPiece {
    int key;
    std::string_view name;
};

/// The kit pieces drum entry offers (ADR-0035), from the top of the staff down
/// as the default drum map places them (docs/instruments.md): crash, hi-hats,
/// ride, toms, snare, bass drum and hi-hat pedal.
[[nodiscard]] std::span<const DrumPiece> drumPieces() noexcept;

} // namespace ghostnote::core
