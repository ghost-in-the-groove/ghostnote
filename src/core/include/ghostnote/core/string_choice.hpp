// SPDX-License-Identifier: AGPL-3.0-or-later
// Which string takes a note written by its pitch (ADR-0503).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstdint>
#include <vector>

namespace ghostnote::core {

/// What the string found for a note does to the beat, and to the hand.
enum class StringFit : std::uint8_t {
    Good,       ///< a string of its own, within reach
    Regrouped,  ///< other notes of the chord go to other strings to make room
    Replaces,   ///< it takes the place of the chord's note on that string
    Stretched,  ///< farther from the chord's other notes than a hand opens
    HighFret,   ///< past the last fret most guitars have
    OtherVoice, ///< another voice sounds on that string at the same time
    NoRoom,     ///< the chord's notes are on every string that reaches it
    OutOfReach, ///< no string of the staff plays it
};

/// Where a note would go.
struct StringPlan {
    StringFit fit = StringFit::OutOfReach;
    /// Its string and fret; string 0 when no string takes it.
    FretPosition position{.string = 0};
    /// The frets between the lowest and the highest one the chord stops with it;
    /// of those one hand stops, on a beat tapped with the other.
    int stretch = 0;
    /// `Regrouped`: where each note of the beat goes, in the beat's order.
    std::vector<FretPosition> others{};

    [[nodiscard]] bool possible() const noexcept {
        return fit != StringFit::NoRoom && fit != StringFit::OutOfReach;
    }
};

/// The last fret a note is put on unless asked for: few necks have more.
inline constexpr int kLastEasyFret = 24;

/// Where `pitch` goes on the caret's beat, a staff with strings, by `rules`:
/// joining the notes of the beat when `joins`, in their place otherwise. The
/// hand is where the last four beats of the voice with stopped notes leave it
/// (ADR-0196), at the nut at the start of a song; open strings leave it free.
/// `rules.string` is taken whenever it reaches the note, whatever that costs;
/// only without one does `rules.taken` say what a chord may lose. `caret` is
/// clamped. `OutOfReach` on a staff without strings.
[[nodiscard]] StringPlan planString(const Song& song, const Caret& caret, const Pitch& pitch,
                                    bool joins, const StringRules& rules = {});

/// planString() for the note enterWritten() would write with the same
/// arguments. `OutOfReach` for a note no pitch writes.
[[nodiscard]] StringPlan planWritten(const Song& song, const Caret& caret, int written,
                                     PitchMode mode, TypingMode typing,
                                     const StringRules& rules = {});

/// What a note written `written` steps from C0 on the caret's beat would sound,
/// as enterWritten() puts it: with the key's accidental and under the beat's
/// octave line. None on a percussion staff or outside MIDI.
[[nodiscard]] std::optional<Pitch> pitchWritten(const Song& song, const Caret& caret, int written);

} // namespace ghostnote::core
