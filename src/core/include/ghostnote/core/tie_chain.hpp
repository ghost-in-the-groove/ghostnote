// SPDX-License-Identifier: AGPL-3.0-or-later
// Tie chains: which note a tie continues and which continues it (ADR-0394).
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ghostnote::core {

class Song;
class Staff;
class TimeSignature;

/// A note of one voice of a staff: its measure, its beat in the voice and its
/// index in the beat's notes.
struct TiePlace {
    std::size_t measure = 0;
    std::size_t beat = 0;
    std::size_t note = 0;

    friend auto operator<=>(const TiePlace&, const TiePlace&) = default;
};

/// Whether a tie on `note` continues `earlier`, a note of the beat before it:
/// the same key (B#3 continues C4), on the same string when both have a fret
/// position. A tie to another key is no continuation (ADR-0394). Inline:
/// the passes over a whole song ask it for every tied note.
[[nodiscard]] inline bool continuesTie(const Note& earlier, const Note& note) noexcept {
    return earlier.pitch.midiNumber() == note.pitch.midiNumber() &&
           (!earlier.position || !note.position ||
            earlier.position->string == note.position->string);
}

/// The note of `before` that a tie on `note` continues: the first, in the
/// beat's order, that continuesTie(). Whether `note` carries a tie is the
/// caller's question.
[[nodiscard]] inline std::optional<std::size_t> tiedNoteIn(const Beat& before,
                                                           const Note& note) noexcept {
    for (std::size_t n = 0; n < before.notes.size(); ++n) {
        if (continuesTie(before.notes[n], note)) {
            return n;
        }
    }
    return std::nullopt;
}

/// Whether a tie reaches back over the barline after `voice`, whose measure
/// is in `time`: the voice is not empty and fills its measure exactly. After
/// a short or overfull voice, or a measure rest, the next note starts anew.
[[nodiscard]] bool tieCrossesBarline(const Voice& voice, const TimeSignature& time);

/// Which music a measure repeat (ADR-0102) holds for the chains.
enum class TieReading : std::uint8_t {
    /// The measures as written, what edits change: a measure repeat is empty
    /// and ends every chain that reaches it.
    Written,
    /// The measures as they sound, what playback and checks read: a measure
    /// repeat holds the music it repeats (repeatSource()).
    Sounding,
};

/// The tie chains of one voice of one staff (ADR-0394): the one rule for what
/// a tie continues, which validation, playback, the edits, the exports and
/// the app all ask. A chain is a note struck (its head) and the notes tied
/// on to it, each in the beat after the one before. Holds references only:
/// cheap to make, valid while the song is not changed. Nothing here allocates
/// but from().
class TieChains {
public:
    /// The chains of voice `voice` of `staff`, a staff of `song`. Throws
    /// std::out_of_range for a voice past Measure::kMaxVoices.
    TieChains(const Song& song, const Staff& staff, std::size_t voice,
              TieReading reading = TieReading::Written);

    /// The note at `place`, null when there is none.
    [[nodiscard]] const Note* noteAt(TiePlace place) const noexcept;

    /// The beat a tie on a note of beat `beat` of measure `measure` reaches
    /// back to: the one before it, or the last of the measure before when
    /// that measure's voice meets the barline (tieCrossesBarline()). Null at
    /// the start of the song, after a gap and for a missing beat.
    [[nodiscard]] const Beat* beatBefore(std::size_t measure, std::size_t beat) const;

    /// The beat after beat `beat` of measure `measure` that a tie from it
    /// reaches: the next one, or the first of the next measure when this
    /// measure's voice meets the barline. Null when there is none.
    [[nodiscard]] const Beat* beatAfter(std::size_t measure, std::size_t beat) const;

    /// The note the tie on the note at `place` continues; none when the note
    /// carries no tie, or the tie continues nothing (ADR-0394: it is struck
    /// again).
    [[nodiscard]] std::optional<TiePlace> previous(TiePlace place) const;

    /// The note tied on to the note at `place`: the first note of the beat
    /// after that carries a tie and continues it. None when the chain ends.
    [[nodiscard]] std::optional<TiePlace> next(TiePlace place) const;

    /// The head of the chain the note at `place` is in: the note struck,
    /// whose effects and played timing the chain sounds with. `place` itself
    /// when it is a head or missing.
    [[nodiscard]] TiePlace head(TiePlace place) const;

    /// The note at `place` and the notes tied on to it, in the order played;
    /// empty when there is no note at `place`. from(head(place)) is the
    /// whole chain.
    [[nodiscard]] std::vector<TiePlace> from(TiePlace place) const;

    /// How long the note at `place` and those tied on to it are written, in
    /// whole notes; 0 when there is no note at `place`.
    [[nodiscard]] Fraction lengthFrom(TiePlace place) const;

private:
    [[nodiscard]] const Voice* voiceIn(std::size_t measure) const;
    [[nodiscard]] bool meetsBarline(std::size_t measure) const;

    const Song* song_;
    const Staff* staff_;
    std::size_t voice_;
    TieReading reading_;
};

} // namespace ghostnote::core
