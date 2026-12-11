// SPDX-License-Identifier: AGPL-3.0-or-later
// The song being edited and which of its states each follower holds
// (ADR-0284): the pages shown, the sequence played, the recovery copy and
// what a save writes.
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>

namespace ghostnote::app {

/// The song being edited, as its last step left it, and which of its states
/// each follower holds (ADR-0284). A step is an edit, an undo or a redo. The
/// pages shown and the sequence played are made from a state on workers and
/// arrive after the steps taken meanwhile; the recovery copy is written from
/// a state; a save writes the song now and marks its revision saved.
///
/// The pages and the sequence follow the song now while no step since the
/// state they were made from changed what they are made of: the notation for
/// the pages, the sound for the sequence (ADR-0111). Otherwise they show or
/// play that state until a newer one is made. Whatever arrives, and however
/// late, the song stays as the last step left it.
///
/// No Qt and no workers: ScoreDocument asks its lanes for the followers and
/// tells what they hand back, so any order of steps and deliveries is tested
/// here without an event loop.
class SongStates {
public:
    using Song = std::shared_ptr<const core::Song>;

    /// The followers made from a state on workers.
    enum class Follower : std::uint8_t {
        Pages,    ///< laid out again when a step changes the notation
        Sequence, ///< built again when a step changes the sound
    };

    /// One state of the song.
    struct State {
        Song song;
        /// The step that left the song in this state, counted across every
        /// song edited; 0 for a song that is no state of the song edited,
        /// such as a preview's.
        std::uint64_t step = 0;
        /// core::Document::revision() of this state: what a save of it marks
        /// saved.
        std::uint64_t revision = 0;
    };

    /// Another song, opened, recovered or new, whose document starts at
    /// `revision`: nothing follows it yet and nothing asked for the song
    /// before is awaited. The recovery copy still holds the song before until
    /// it is removed or written again.
    void replace(Song song, std::uint64_t revision);
    /// An edit, an undo or a redo left the song as `song`, at `revision`,
    /// having changed `changes`.
    void edit(Song song, std::uint64_t revision, core::Changes changes);

    /// The song as the last step left it; null before the first song.
    [[nodiscard]] const Song& song() const noexcept { return now_.song; }
    /// The song now with its step and its revision: what a save writes and
    /// the state it marks saved, together.
    [[nodiscard]] const State& now() const noexcept { return now_; }

    /// `follower` is to be made from the song now: returns that state, to
    /// hand to made() with what was made from it.
    State ask(Follower follower);
    /// The state `follower` is being made from, while it is awaited.
    [[nodiscard]] const std::optional<State>& asked(Follower follower) const noexcept;
    /// What was asked for `follower` will not come: dropped, or it failed.
    void drop(Follower follower) noexcept;
    /// `follower`, made from `from`, is shown or played from now on; what was
    /// asked for it up to that step is no longer awaited.
    void made(Follower follower, State from);
    /// Whether `follower` follows the song now: made from a state of it that
    /// no step since changed for it.
    [[nodiscard]] bool follows(Follower follower) const noexcept;
    /// The song `follower` shows or plays: the song now while it follows it,
    /// else the last state it was made of; null before it is first made.
    [[nodiscard]] const Song& followed(Follower follower) const noexcept;

    /// The recovery copy is being written from the song now: returns that
    /// state, to hand to copyEnded().
    State startCopy();
    /// The write of `state` ended, `written` or not. Returns whether the copy
    /// holds `state`: not when the write failed, which leaves the copy to be
    /// written again, nor when the copy was removed since.
    bool copyEnded(const State& state, bool written) noexcept;
    /// The copy was removed: it holds nothing.
    void copyRemoved() noexcept;
    /// Whether a recovery file may still exist, even if the latest write failed.
    [[nodiscard]] bool copyMayExist() const noexcept { return copy_.has_value(); }
    /// Whether the copy holds, or will once written, the song now: undo and
    /// redo can return to the state it holds, unless the write failed.
    [[nodiscard]] bool copyHoldsNow() const noexcept;

private:
    /// What a follower was made from, what it waits for, and what it depends on.
    struct Made {
        /// The last state the follower was made of: the one it was made
        /// from, or a later one while it followed the song.
        State from;
        std::optional<State> asked;
        std::uint64_t changed = 0; ///< the last step that changed what it is made of
    };

    [[nodiscard]] Made& of(Follower follower) noexcept;
    [[nodiscard]] const Made& of(Follower follower) const noexcept;

    struct CopyRevision {
        std::uint64_t step;
        std::uint64_t revision;
        bool failed = false;
    };

    State now_;
    std::uint64_t songStep_ = 0; ///< the step that put the song in place
    std::array<Made, 2> followers_{};
    std::optional<CopyRevision> copy_; ///< what the recovery copy holds or will
};

} // namespace ghostnote::app
