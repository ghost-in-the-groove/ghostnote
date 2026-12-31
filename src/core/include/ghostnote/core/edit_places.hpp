// SPDX-License-Identifier: AGPL-3.0-or-later
// Which notes an edit goes to: those the caret is on and, with notes chosen,
// every one of them or of their beats, as one undo step (ADR-0302).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace ghostnote::core {

// ---- The note the caret is on -----------------------------------------------

/// Whether a caret on `string` of `staff` is on `note`: the one on that string
/// of a fretted staff, those of that lane of a percussion staff by their stroke
/// (drumLane()), every note of the beat elsewhere.
[[nodiscard]] bool caretReaches(const Staff& staff, int string, const Note& note) noexcept;

/// The notes the caret is on, in the order of their beat: what caretOn() puts
/// it on, the other way. None on a rest, the free slot or a string without one.
[[nodiscard]] std::vector<RollNoteRef> notesAtCaret(const Song& song, const Caret& caret);

/// The first of them; null for none.
[[nodiscard]] const Note* noteAtCaret(const Song& song, const Caret& caret);

// ---- The places a group edit goes to ----------------------------------------

/// What an effect goes on.
enum class EffectScope : std::uint8_t {
    Note, ///< each note; a chord on a staff without strings is one place
    Beat, ///< each beat with a chosen note, once
    /// A line over beats in a row (a wedge, an octave line, the pedal): those
    /// beats and the rests between two of them, so that it stays one line.
    Line,
    /// What joins a beat to the next (a slur): as Line, less the last beat of
    /// each run, so that it ends on the last note chosen. A beat with no other
    /// chosen beside it is joined to the next one, as at the caret.
    Join,
};

/// Where an edit goes with `chosen` notes, in the order of the song: carets on
/// them, each place once, or `caret` alone when none of them is in the song. A
/// drum without a lane is no place for an effect of a note. Linear in the notes
/// chosen and the rests between them.
[[nodiscard]] std::vector<Caret> effectPlaces(const Song& song, const Caret& caret,
                                              std::span<const RollNoteRef> chosen,
                                              EffectScope scope);

/// An edit at a place of a song, as those of entry.hpp are.
using PlaceEdit = std::function<Entry(const Song&, const Caret&)>;
using PlaceTest = std::function<bool(const Song&, const Caret&)>;

/// `make` at each of `places`, each over what the ones before did, as one undo
/// step named as the first that changes something. A place that refuses is left
/// out; the first refusal is the answer only when nothing changes. The caret is
/// the first place's. What `make` throws goes on to the caller.
[[nodiscard]] Entry editPlaces(const Song& song, std::span<const Caret> places,
                               const PlaceEdit& make);

/// The palm goes from `from` on the first beat of `places` to `to` on the last, evenly from
/// one beat to the next (setPalmMute(), ADR-0523), as one undo step.
[[nodiscard]] Entry rampPalmMute(const Song& song, std::span<const Caret> places, PalmMute from,
                                 PalmMute to);

/// What togglePlaces() did, or was refused.
struct PlaceToggle {
    Entry entry{};
    bool on = true; ///< whether it put the effect on
};

/// Turns an effect on or off for the group as a whole, never each place its own
/// way: `put` where `has` says it is not, or, when that changes nothing and some
/// have it, `take` from those (nothing with an empty `take`). So a place that
/// cannot have it does not keep the others from losing it.
[[nodiscard]] PlaceToggle togglePlaces(const Song& song, std::span<const Caret> places,
                                       const PlaceTest& has, const PlaceEdit& put,
                                       const PlaceEdit& take);

} // namespace ghostnote::core
