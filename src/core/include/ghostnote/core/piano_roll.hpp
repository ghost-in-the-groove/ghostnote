// SPDX-License-Identifier: AGPL-3.0-or-later
// Piano roll editing (ADR-0005, ADR-0196): written-grid note placement, move,
// resize, removal, and fretted string shifting as single undoable commands.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/duration_split.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::core {

/// Written address of a note in a song's voice.
struct RollNoteRef {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    std::size_t note = 0;

    friend bool operator==(const RollNoteRef&, const RollNoteRef&) = default;
};

/// Written position inside a song's voice: measure and offset in whole notes.
struct RollPlace {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    Fraction offset{};

    friend bool operator==(const RollPlace&, const RollPlace&) = default;
};

/// Adds a note of `midiKey` and `duration` at `place` ("Add note").
///
/// Slices across measure barlines with `tiedFromPrevious` continuations,
/// stopping cleanly at song end. Inside each measure, fills leading gaps with
/// exact rests, splits rests around `[start, end)`, and joins an existing
/// sounded beat's chord when landing at its exact start and duration. Refuses
/// cleanly when `midiKey` is outside MIDI `0..127`, when landing inside an
/// incompatible sounded beat, or when no reachable free string can play it on a
/// fretted staff.
[[nodiscard]] Entry addRollNote(const Song& song, const RollPlace& place, int midiKey,
                                Duration duration,
                                std::optional<int> preferredString = std::nullopt);

/// Copy one attack or its whole chord into free space in the same voice.
/// Reject continuations and partial chains instead of shortening a copy.
[[nodiscard]] Entry copyRollNotes(const Song& song, const RollNoteRef& source, std::size_t measure,
                                  Fraction offset, bool chord);

/// Removes the note at `ref` and any tied continuation notes across subsequent
/// beats and measures ("Delete note"). Turns a beat into a rest of the same
/// duration when its last note is removed so later beats keep their offsets.
/// Refuses `Refusal::NothingAtCaret` when `ref` points to no note.
[[nodiscard]] Entry removeRollNote(const Song& song, const RollNoteRef& ref);

/// Moves the note at `ref` (and any tied continuation chain) to
/// `(toMeasure, toOffset)` at `toMidiKey` in one undo step ("Move note").
/// Preserves effects (clearing `tiedFromPrevious` on the moved attack) and
/// single-beat duration/tuplet when untied. On fretted staves, keeps the string
/// when finger-locked (`Refusal::OffTheNeck` / `Refusal::NoString` if
/// unreachable or occupied), otherwise keeps the string when reachable, else
/// chooses the free reachable string nearest the local hand fret position
/// (ADR-0196), and refuses `Refusal::NoNaturalHarmonic` when a natural harmonic
/// would land on a fret with no natural harmonic node (updating `fretTenths`
/// when valid). Returns no-op (`command == nullptr`) when unchanged.
[[nodiscard]] Entry moveRollNote(const Song& song, const RollNoteRef& ref, std::size_t toMeasure,
                                 const Fraction& toOffset, int toMidiKey);

/// Resizes the note at `ref` to `newDuration` in one undo step ("Resize note").
/// Shortening fills the freed tail with exact rests so later beats never shift;
/// lengthening consumes following rests and creates cross-barline ties,
/// stopping cleanly before any following sounded note in the voice. Returns
/// no-op (`command == nullptr`) when already that duration or blocked.
[[nodiscard]] Entry resizeRollNote(const Song& song, const RollNoteRef& ref, Duration newDuration);

/// Resizes the note at `ref` to `newLength` in whole notes ("Resize note").
/// Throws `std::invalid_argument` unless `newLength > 0`.
[[nodiscard]] Entry resizeRollNote(const Song& song, const RollNoteRef& ref,
                                   const Fraction& newLength);

/// Shifts the fretted note at `caret` (and any notes tied to it across beats
/// and barlines) to the next reachable unoccupied string in the direction of
/// `deltaString` (`< 0` for higher-pitched strings, `> 0` for lower-pitched
/// strings, `0` for no-op) in one undo step ("Move note to another string").
/// Updates `caret.string` to the new string.
[[nodiscard]] Entry shiftNoteString(const Song& song, const Caret& caret, int deltaString);

/// Sets the per-note velocity of the note at `ref` (and any tied chain it
/// belongs to) to `velocity` in one undo step ("Change note velocity",
/// ADR-0303). Returns no-op (`command == nullptr`) when unchanged; refuses
/// `Refusal::NothingAtCaret` when `ref` points to no note. Throws
/// `std::invalid_argument` if `velocity` is out of range for its mode.
[[nodiscard]] Entry setRollNoteVelocity(const Song& song, const RollNoteRef& ref,
                                        NoteVelocity velocity);

/// Sets the played timing override of the attack note of `ref`'s tied chain,
/// keeping any tied continuations default `{}` (ADR-0306), in one undo step
/// ("Change note timing"). Returns no-op (`command == nullptr`) when unchanged;
/// refuses `Refusal::NothingAtCaret` when `ref` points to no note. Throws
/// `std::invalid_argument` if `timing` is out of range.
[[nodiscard]] Entry setRollNoteTiming(const Song& song, const RollNoteRef& ref, NoteTiming timing);

/// Parameters for `quantizePlayedStarts()` (ADR-0372): grid spacing in whole
/// notes, blend `strength` (`0..1`), and triplet `swing` (`0..1`, shifting odd
/// grid subdivisions up to 2:1 triplet feel).
struct QuantizeOptions {
    Fraction grid{1, 16};
    double strength = 1.0;
    double swing = 0.0;

    friend bool operator==(const QuantizeOptions&, const QuantizeOptions&) = default;
};

/// Quantizes played attack starts (`NoteEffects::timing.startOffset`) of the
/// addressed notes onto `options.grid` without altering written notation or
/// `playedLength` (ADR-0306, ADR-0372), in one undo step ("Quantize played
/// starts"). Resolves tied chains back to their attack notes and deduplicates in
/// canonical note order. Returns no-op (`command == nullptr`) when `refs` is
/// empty, `options.strength == 0`, or no attack start changes; refuses
/// `Refusal::NothingAtCaret` when non-empty `refs` addresses no valid note.
/// Throws `std::invalid_argument` when options are out of range.
[[nodiscard]] Entry quantizePlayedStarts(const Song& song, std::span<const RollNoteRef> refs,
                                         QuantizeOptions options = {});

/// Parameters for `humanizeRollNotes()` (ADR-0372): overall `amount` (`0..1`),
/// peak timing scatter in 480-ppqn ticks, peak MIDI velocity scatter, and PRNG
/// `seed` for deterministic per-note variation.
struct HumanizeOptions {
    double amount = 0.35;
    int maxTimingTicks = 24;
    int maxVelocityDelta = 16;
    std::uint64_t seed = 0;

    friend constexpr bool operator==(const HumanizeOptions&,
                                     const HumanizeOptions&) noexcept = default;
};

/// Adds deterministic, bounded timing and velocity variation to the addressed
/// notes without altering written notation or `playedLength` (ADR-0303,
/// ADR-0306, ADR-0372), in one undo step ("Humanize notes"). Resolves tied
/// chains to canonical attack notes before seeding so input order never
/// affects the result; applies timing shifts to attack notes only and velocity
/// deltas across each full tied chain. Returns no-op (`command == nullptr`)
/// when `refs` is empty, `options.amount == 0`, both maxima are zero, or no
/// note changes; refuses `Refusal::NothingAtCaret` when non-empty `refs`
/// addresses no valid note. Throws `std::invalid_argument` when options are
/// out of range.
[[nodiscard]] Entry humanizeRollNotes(const Song& song, std::span<const RollNoteRef> refs,
                                      HumanizeOptions options = {});

} // namespace ghostnote::core
