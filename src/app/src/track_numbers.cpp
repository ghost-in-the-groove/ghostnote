// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_numbers.hpp"

#include <algorithm>

namespace ghostnote::app {

// The numbers go on from those of the song before: what holds one of them
// finds no track by it.
void TrackNumbers::open(std::size_t tracks, std::uint64_t revision) {
    first_ = last_ = revision;
    tracks_.clear();
    states_.clear();
    numberNew(0, tracks);
}

// Gives new numbers to `count` tracks put in at `from`.
void TrackNumbers::numberNew(std::size_t from, std::size_t count) {
    std::vector<std::uint64_t> made(count);
    std::ranges::generate(made, [this] { return ++newest_; });
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(from), made.begin(), made.end());
}

void TrackNumbers::keepState() {
    if (const auto state = std::ranges::find(states_, first_, &State::first);
        state != states_.end()) {
        state->last = last_;
    } else {
        states_.push_back({.first = first_, .last = last_, .tracks = tracks_});
    }
}

void TrackNumbers::follow(const core::IndexMove& moved, std::size_t tracks, std::uint64_t revision,
                          std::uint64_t oldest) {
    if (!moved.moves()) {
        last_ = std::max(last_, revision);
        return;
    }
    keepState();
    std::erase_if(states_, [oldest](const State& state) { return state.last < oldest; });
    // Undone or done again: a step of several edits returns to a state before
    // the one its tracks moved in.
    if (const auto state = std::ranges::find_if(states_,
                                                [revision](const State& kept) {
                                                    return kept.first <= revision &&
                                                           revision <= kept.last;
                                                });
        state != states_.end()) {
        first_ = state->first;
        last_ = state->last;
        tracks_ = state->tracks;
        return;
    }
    first_ = last_ = revision;
    if (moved.kind == core::IndexMove::Kind::Inserted && moved.at <= tracks_.size()) {
        numberNew(moved.at, moved.count);
    } else if (moved.kind == core::IndexMove::Kind::Removed &&
               moved.at + moved.count <= tracks_.size()) {
        const auto first = tracks_.begin() + static_cast<std::ptrdiff_t>(moved.at);
        tracks_.erase(first, first + static_cast<std::ptrdiff_t>(moved.count));
    } else {
        tracks_.clear(); // which one went where is not known: none keeps what was another's
    }
    if (tracks_.size() != tracks) {
        tracks_.clear();
        numberNew(0, tracks);
    }
    keepState();
}

std::uint64_t TrackNumbers::of(std::size_t track) const noexcept {
    return track < tracks_.size() ? tracks_[track] : 0;
}

std::optional<std::size_t> TrackNumbers::at(std::uint64_t number) const noexcept {
    const auto found = std::ranges::find(tracks_, number);
    if (number == 0 || found == tracks_.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - tracks_.begin());
}

} // namespace ghostnote::app
