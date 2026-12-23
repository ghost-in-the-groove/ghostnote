// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes a track or a sound holds, each by its identity (ADR-0486).
#pragma once

#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace ghostnote::audio {

/// The notes held, and a `T` of whoever holds them for each. Fixed in size, so
/// that the audio thread adds, finds and drops them without allocating; ordered
/// by key, those of one key with the latest struck first.
template <typename T>
class NoteTable {
public:
    /// shortcut: one place for each key, all a track without unisons can hold;
    /// past them the highest note is forgotten, and only needs more room if a
    /// track ever holds over 128 notes at once.
    static constexpr std::size_t kPlaces = core::kMidiValues;

    struct Entry {
        NoteStrike note{};
        std::int64_t frame = 0; ///< when it was struck, on its holder's clock
        T value{};
    };

    [[nodiscard]] Entry* begin() noexcept { return entries_.data(); }
    [[nodiscard]] Entry* end() noexcept { return entries_.data() + count_; }
    [[nodiscard]] const Entry* begin() const noexcept { return entries_.data(); }
    [[nodiscard]] const Entry* end() const noexcept { return entries_.data() + count_; }
    [[nodiscard]] std::size_t size() const noexcept { return count_; }

    void clear() noexcept { count_ = 0; }

    /// The latest note struck of those held on `key`; null for none.
    [[nodiscard]] Entry* onKey(int key) noexcept {
        Entry* const at = from(key);
        return at != end() && at->note.key == key ? at : nullptr;
    }

    [[nodiscard]] Entry* find(NoteRef note) noexcept {
        for (Entry* at = from(note.key); at != end() && at->note.key == note.key; ++at) {
            if (at->note.id == note.id) {
                return at;
            }
        }
        return nullptr;
    }

    /// Holds `note`, in place of one of the same identity.
    Entry& add(NoteStrike note, std::int64_t frame, T value = {}) noexcept {
        drop(note);
        if (count_ == kPlaces) {
            --count_;
        }
        Entry* const at = from(note.key);
        std::move_backward(at, end(), end() + 1);
        ++count_;
        *at = {.note = note, .frame = frame, .value = value};
        return *at;
    }

    /// Lets `note` go; false when it was not held.
    bool drop(NoteRef note) noexcept {
        Entry* const at = find(note);
        if (at == nullptr) {
            return false;
        }
        std::move(at + 1, end(), at);
        --count_;
        return true;
    }

    /// Lets go what the string `next` is struck on at `frame` was playing,
    /// calling `ended(note)` for each: notes struck on it before then, not
    /// those written on it at that very time. Nothing for a note on no string.
    template <typename Ended>
    void takeString(NoteStrike next, std::int64_t frame, Ended&& ended) noexcept {
        if (next.string <= 0) {
            return;
        }
        Entry* const kept = std::remove_if(begin(), end(), [&](const Entry& entry) {
            if (entry.note.string != next.string || entry.note.staff != next.staff ||
                entry.frame >= frame) {
                return false;
            }
            ended(entry.note);
            return true;
        });
        count_ = static_cast<std::size_t>(kept - begin());
    }

private:
    [[nodiscard]] Entry* from(int key) noexcept {
        return std::find_if(begin(), end(), [key](const Entry& e) { return e.note.key >= key; });
    }

    std::array<Entry, kPlaces> entries_{};
    std::size_t count_ = 0;
};

} // namespace ghostnote::audio
