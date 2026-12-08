// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_states.hpp"

#include <cstddef>
#include <initializer_list>
#include <utility>

namespace ghostnote::app {

void SongStates::replace(Song song, std::uint64_t revision) {
    now_ = State{.song = std::move(song), .step = now_.step + 1, .revision = revision};
    songStep_ = now_.step;
    // What the pages and the sequence were made of belongs to the song before:
    // they show it until they are made of this one.
    for (Made& made : followers_) {
        made.asked.reset();
        made.changed = now_.step;
    }
}

void SongStates::edit(Song song, std::uint64_t revision, core::Changes changes) {
    // A follower that shows the song as it is was made of its present state
    // too, and keeps showing that state if this step changes what it is made
    // of.
    for (const Follower follower : {Follower::Pages, Follower::Sequence}) {
        if (follows(follower)) {
            of(follower).from = now_;
        }
    }
    now_ = State{.song = std::move(song), .step = now_.step + 1, .revision = revision};
    if (changes.notation) {
        of(Follower::Pages).changed = now_.step;
    }
    if (changes.sound) {
        of(Follower::Sequence).changed = now_.step;
    }
}

SongStates::State SongStates::ask(Follower follower) {
    of(follower).asked = now_;
    return now_;
}

const std::optional<SongStates::State>& SongStates::asked(Follower follower) const noexcept {
    return of(follower).asked;
}

void SongStates::drop(Follower follower) noexcept {
    of(follower).asked.reset();
}

void SongStates::made(Follower follower, State from) {
    Made& made = of(follower);
    if (made.asked && made.asked->step <= from.step) {
        made.asked.reset();
    }
    made.from = std::move(from);
}

bool SongStates::follows(Follower follower) const noexcept {
    const Made& made = of(follower);
    return made.from.step != 0 && made.from.step >= made.changed;
}

const SongStates::Song& SongStates::followed(Follower follower) const noexcept {
    return follows(follower) ? now_.song : of(follower).from.song;
}

SongStates::State SongStates::startCopy() {
    copy_ = CopyRevision{.step = now_.step, .revision = now_.revision};
    return now_;
}

bool SongStates::copyEnded(const State& state, bool written) noexcept {
    if (!copy_ || copy_->step != state.step) {
        return false; // removed since
    }
    // A failed replacement can leave files from either generation on disk.
    copy_->failed = !written;
    return written;
}

void SongStates::copyRemoved() noexcept {
    copy_.reset();
}

bool SongStates::copyHoldsNow() const noexcept {
    // A revision names one state of one song's document.
    return copy_ && !copy_->failed && copy_->step >= songStep_ && copy_->revision == now_.revision;
}

SongStates::Made& SongStates::of(Follower follower) noexcept {
    return followers_[static_cast<std::size_t>(follower)];
}

const SongStates::Made& SongStates::of(Follower follower) const noexcept {
    return followers_[static_cast<std::size_t>(follower)];
}

} // namespace ghostnote::app
