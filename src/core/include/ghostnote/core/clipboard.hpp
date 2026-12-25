// SPDX-License-Identifier: AGPL-3.0-or-later
// Copying measures and pasting them elsewhere in a song, or in another song
// open beside it (ADR-0027, ADR-0160).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// One staff of a copied track: its measures and what its frets were played on.
/// The measures are shared with the song they were copied from (ADR-0051):
/// copying one costs a reference count, and pasting it where its frets need
/// no other strings shares it again.
struct ClipStaff {
    /// The tuning in force at the first measure copied; the measures hold the
    /// changes after it (ADR-0201).
    std::optional<Tuning> tuning{};
    int capo = 0;
    std::vector<SharedValue<Measure>> measures{};

    friend bool operator==(const ClipStaff&, const ClipStaff&) = default;
};

/// One copied track.
struct ClipTrack {
    InstrumentKind kind = InstrumentKind::Pitched;
    std::vector<ClipStaff> staves{};

    friend bool operator==(const ClipTrack&, const ClipTrack&) = default;
};

/// Measures copied from consecutive tracks of a song, with their headers.
struct MeasureClip {
    std::vector<MeasureHeader> headers{}; ///< one per measure
    std::vector<ClipTrack> tracks{};

    [[nodiscard]] std::size_t measureCount() const noexcept { return headers.size(); }
    [[nodiscard]] bool isEmpty() const noexcept { return headers.empty() || tracks.empty(); }

    friend bool operator==(const MeasureClip&, const MeasureClip&) = default;
};

/// Copies measures [first, first + count) of `trackCount` tracks from `track`
/// (every track from it to the last when 0). Throws std::out_of_range for
/// measures or tracks the song does not have, or a count of 0.
[[nodiscard]] MeasureClip copyMeasures(const Song& song, std::size_t first, std::size_t count,
                                       std::size_t track = 0, std::size_t trackCount = 0);

enum class PasteMode : std::uint8_t {
    Replace, ///< over the measures from `at`, appending measures past the end
    /// Into new measures before `at`, with the copied headers, but for alternate
    /// endings: music copied without repeats goes into those it lands in (ADR-0016).
    Insert,
};

/// One undo step that pastes `clip` at measure `at` of track `track` and the
/// tracks after it (ADR-0027). Each copied staff goes to the staff of the same
/// index; staves the target track lacks are dropped. Fretted notes are placed
/// on the target staff's strings when the tuning in force where they land or
/// the capo differs from theirs, and lose their positions on a staff without a
/// tuning; a note that parts there from the one it was tied to is struck
/// (ADR-0394). The tuning changes stay where they are (ADR-0201): a measure pasted
/// over keeps its own, and the copied ones are not pasted. Pasting over writes only
/// on the tracks of `inView`, on every one when it is empty: null when that is none
/// of those copied. New measures are every track's. Throws std::out_of_range when the
/// clip is empty, `at` is past the end, or the song lacks a target track;
/// std::invalid_argument when drums would go to a pitched track or back, or no
/// string of the target can play a note, and std::length_error when the song
/// has no room for the measures it would add (hasRoomForMeasures()).
[[nodiscard]] std::unique_ptr<Command> makePaste(const Song& song, const MeasureClip& clip,
                                                 std::size_t at, std::size_t track = 0,
                                                 PasteMode mode = PasteMode::Replace,
                                                 std::span<const std::size_t> inView = {});

struct NoteClip; // piano_roll.hpp

/// What was copied last, shared by the editing sessions of every song open
/// (ADR-0160): measures copied in one song are pasted in any of them, and
/// so are notes of the piano roll (ADR-0487), until measures are copied again.
/// A copy replaces what it held. Not for use from several threads at once.
class Clipboard {
public:
    /// Holds `clip` from now on, in place of what it held.
    void hold(MeasureClip clip) {
        clip_ = std::make_shared<const MeasureClip>(std::move(clip));
        notes_.reset();
        ++revision_;
    }
    /// Holds notes too, for the piano roll; the measures copied before stay
    /// for the score.
    void hold(std::shared_ptr<const NoteClip> notes) noexcept {
        notes_ = std::move(notes);
        ++revision_;
    }
    /// The notes copied after any measures; null when there are none.
    [[nodiscard]] const std::shared_ptr<const NoteClip>& notes() const noexcept { return notes_; }
    /// What it holds; null before the first copy. It stays as it is while
    /// later copies replace it, so a paste may go on using it.
    [[nodiscard]] std::shared_ptr<const MeasureClip> clip() const noexcept { return clip_; }
    [[nodiscard]] bool isEmpty() const noexcept { return clip_ == nullptr; }
    /// How many copies it held so far: it changes with each.
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }

private:
    std::shared_ptr<const MeasureClip> clip_;
    std::shared_ptr<const NoteClip> notes_;
    std::uint64_t revision_ = 0;
};

} // namespace ghostnote::core
