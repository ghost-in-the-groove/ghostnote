// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_memory.hpp"

#include <ghostnote/core/song.hpp>

#include "score_document.hpp"

#include <algorithm>

namespace ghostnote::app {

SongMemory& SongMemory::of(ScoreDocument& document) {
    auto* memory = document.findChild<SongMemory*>(Qt::FindDirectChildrenOnly);
    if (memory == nullptr) {
        memory = new SongMemory(&document); // the document's child, gone with it
        memory->open(document);
    } else if (memory->song_ != document.documentNumber()) {
        memory->effects.clear();
        memory->offInserts.clear();
        memory->copiedEffect.reset();
        memory->recalledSolos.clear();
        memory->open(document);
    }
    return *memory;
}

// The numbers go on from those of the song before: what holds one of them
// finds no track by it.
void SongMemory::open(const ScoreDocument& document) {
    song_ = document.documentNumber();
    revision_ = document.editRevision();
    tracks_.clear();
    states_.clear();
    const core::Song* song = document.editedSong();
    numberNew(0, song != nullptr ? song->trackCount() : 0);
}

// Gives new numbers to `count` tracks put in at `from`.
void SongMemory::numberNew(std::size_t from, std::size_t count) {
    std::vector<std::uint64_t> made(count);
    std::ranges::generate(made, [this] { return ++lastNumber_; });
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(from), made.begin(), made.end());
}

void SongMemory::keepState() {
    if (std::ranges::find(states_, revision_, &State::revision) == states_.end()) {
        states_.push_back({.revision = revision_, .tracks = tracks_});
    }
}

void SongMemory::follow(ScoreDocument& document, const core::IndexMove& tracks,
                        std::uint64_t oldest) {
    auto* memory = document.findChild<SongMemory*>(Qt::FindDirectChildrenOnly);
    const core::Song* song = document.editedSong();
    if (memory == nullptr || song == nullptr || memory->song_ != document.documentNumber()) {
        return;
    }
    if (!tracks.moves()) {
        memory->revision_ = document.editRevision();
        return;
    }
    memory->keepState();
    memory->revision_ = document.editRevision();
    std::erase_if(memory->states_,
                  [oldest](const State& state) { return state.revision < oldest; });
    std::vector<std::uint64_t>& numbers = memory->tracks_;
    const std::size_t count = song->trackCount();
    if (const auto state = std::ranges::find(memory->states_, memory->revision_, &State::revision);
        state != memory->states_.end()) {
        numbers = state->tracks; // undone or done again
        return;
    }
    if (tracks.kind == core::IndexMove::Kind::Inserted && tracks.at <= numbers.size()) {
        memory->numberNew(tracks.at, tracks.count);
    } else if (tracks.kind == core::IndexMove::Kind::Removed &&
               tracks.at + tracks.count <= numbers.size()) {
        const auto first = numbers.begin() + static_cast<std::ptrdiff_t>(tracks.at);
        numbers.erase(first, first + static_cast<std::ptrdiff_t>(tracks.count));
    } else {
        numbers.clear(); // which one went where is not known: none keeps what was another's
    }
    if (numbers.size() != count) {
        numbers.clear();
        memory->numberNew(0, count);
    }
    memory->keepState();
}

std::uint64_t SongMemory::trackNumber(std::size_t track) const noexcept {
    return track < tracks_.size() ? tracks_[track] : 0;
}

std::optional<std::size_t> SongMemory::trackNumbered(std::uint64_t number) const noexcept {
    const auto found = std::ranges::find(tracks_, number);
    if (number == 0 || found == tracks_.end()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(found - tracks_.begin());
}

} // namespace ghostnote::app
