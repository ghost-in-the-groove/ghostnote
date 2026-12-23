// SPDX-License-Identifier: AGPL-3.0-or-later
// Why an edit at the caret was not made (ADR-0180).
#pragma once

#include <ghostnote/core/names.hpp>

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ghostnote::core {

/// Why an edit at the caret was not made: what the song, the staff or the note
/// lacks for it. A refused edit changes nothing. Each front end says why in its
/// own words: the app in the interface's language, the command line by name.
///
/// An edit that changes nothing because what it asks is so already is not
/// refused.
enum class Refusal : std::uint8_t {
    /// Nothing at the caret takes the edit: a rest, the free slot or a string
    /// without a note for what goes on notes (ADR-0123), the free slot for what
    /// goes on beats, no note after the caret for a dynamic.
    NothingAtCaret,
    /// A fret, a technique of strings, a harmonic or a plucking finger on a
    /// staff without strings.
    NeedsStrings,
    /// A drum hit on a staff that is not a percussion staff.
    NeedsDrums,
    /// A note name on a percussion staff.
    NoNoteNames,
    /// No string of the staff can play the note.
    NoString,
    /// A fret past the neck, or a note moved off it.
    OffTheNeck,
    /// A note outside MIDI 0..127.
    OutOfRange,
    /// A tie with no note before it to continue.
    NoNoteToTie,
    /// A hammer-on or pull-off with no earlier note on its string.
    NoNoteBefore,
    /// A natural harmonic at a fret near no node.
    NoNaturalHarmonic,
    /// A trill more than an octave away.
    TrillTooWide,
    /// Another note is where a note would go: one it cannot join in a chord, or
    /// one of the same key.
    Occupied,
    /// A note moved or copied before the start of the song, past its end or
    /// into a measure repeat.
    NoRoom,
    /// A voice moved onto one that has notes of its own in the measure.
    VoiceTaken,
};
template <>
struct EnumNames<Refusal> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"nothing-at-caret", "needs-strings", "needs-drums", "no-note-names", "no-string",
         "off-the-neck", "out-of-range", "no-note-to-tie", "no-note-before", "no-natural-harmonic",
         "trill-too-wide", "occupied", "no-room", "voice-taken"});
};
static_assert(namesEnd(Refusal::VoiceTaken));

/// The exception an edit throws when it is one the player can ask for: an
/// invalid argument that also says why by code, so that a window can word it
/// (what() stays in English).
class Refused : public std::invalid_argument {
public:
    Refused(Refusal why, const std::string& words) : std::invalid_argument(words), why_(why) {}
    [[nodiscard]] Refusal why() const noexcept { return why_; }

private:
    Refusal why_;
};

} // namespace ghostnote::core
