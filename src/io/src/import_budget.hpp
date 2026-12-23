// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared structural and size limits for every reader in ghostnote_io (SEC-3, SEC-4, SEC-5).
// Internal to ghostnote_io and its unit tests.
#pragma once

#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/result.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::io::detail {

/// Generous bounds shared across importers so real scores, corpus files,
/// benchmarks, and large generated songs pass while crafted files asking for
/// unbounded buffers or billions of elements fail fast with FormatError.
/// What a song may hold is core's (well_formed.hpp), the same for a writer.
struct ImportBudget {
    /// Maximum raw input file size read from disk before decoding or inflating.
    std::size_t maxFileBytes = std::size_t{256} << 20U; // 256 MiB
    /// Maximum actual inflated bytes allowed for any single archive entry.
    std::size_t maxEntryBytes = std::size_t{256} << 20U; // 256 MiB
    /// Maximum cumulative actual inflated bytes read from one zip archive.
    std::size_t maxArchiveBytes = std::size_t{512} << 20U; // 512 MiB
    /// Maximum tracks in one song.
    std::size_t maxTracks = core::kMaxSongTracks;
    /// Maximum staves per track.
    std::size_t maxStavesPerTrack = core::kMaxTrackStaves;
    /// Maximum measures in one song.
    std::size_t maxMeasures = core::kMaxFileMeasures;
    /// Maximum measure slots across the whole score (tracks * staves * measures).
    std::size_t maxTrackStaffMeasures = core::kMaxSongMeasureSlots;
    /// Maximum measures one note may last across (a note held over a barline is
    /// cut into tied beats, one per measure).
    std::size_t maxMeasuresPerNote = 1000;
    /// Maximum beats per voice in a single measure.
    std::size_t maxBeatsPerVoice = core::kMaxVoiceBeats;
    /// Maximum notes per beat or grace chord.
    std::size_t maxNotesPerBeat = core::kMaxBeatNotes;
    /// Maximum grace beats attached to one beat.
    std::size_t maxGracesPerBeat = core::kMaxBeatGraces;
    /// Maximum points on a single bend or whammy curve.
    std::size_t maxBendPoints = 1000;
    /// Maximum total beats (including grace beats) instantiated across a song.
    std::size_t maxTotalBeats = core::kMaxSongBeats;
    /// Maximum total notes (including grace notes) instantiated across a song.
    std::size_t maxTotalNotes = core::kMaxSongNotes;
};

inline constexpr ImportBudget kDefaultImportBudget{};

/// Returns `a * b` when it fits in `std::size_t`, or nullopt on overflow.
[[nodiscard]] constexpr std::optional<std::size_t> checkedProduct(std::size_t a,
                                                                  std::size_t b) noexcept {
    if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) {
        return std::nullopt;
    }
    return a * b;
}

/// Saturating addition on `std::size_t` for reporting limit violations cleanly.
[[nodiscard]] constexpr std::size_t saturatingAdd(std::size_t a, std::size_t b) noexcept {
    return b <= std::numeric_limits<std::size_t>::max() - a
               ? a + b
               : std::numeric_limits<std::size_t>::max();
}

/// Formats a FormatError explicitly naming the exceeded limit.
[[nodiscard]] inline FormatError limitExceededError(std::string_view prefix, std::string_view what,
                                                    std::size_t actual, std::size_t limit) {
    if (prefix.empty()) {
        return FormatError{std::format("{} {} exceeds limit of {}", actual, what, limit)};
    }
    return FormatError{std::format("{}: {} {} exceeds limit of {}", prefix, actual, what, limit)};
}

inline void checkLimit(std::string_view prefix, std::string_view what, std::size_t actual,
                       std::size_t limit) {
    if (actual > limit) {
        throw limitExceededError(prefix, what, actual, limit);
    }
}

/// Verifies `totalStaves * measures <= budget.maxTrackStaffMeasures` without
/// integer overflow.
inline void checkTrackStaffMeasures(std::string_view prefix, std::size_t totalStaves,
                                    std::size_t measures, const ImportBudget& budget) {
    const std::optional<std::size_t> slots = checkedProduct(totalStaves, measures);
    if (!slots) {
        if (prefix.empty()) {
            throw FormatError{std::format("{} * {} tracks * staves * measures exceeds limit of {}",
                                          totalStaves, measures, budget.maxTrackStaffMeasures)};
        }
        throw FormatError{std::format("{}: {} * {} tracks * staves * measures exceeds limit of {}",
                                      prefix, totalStaves, measures, budget.maxTrackStaffMeasures)};
    }
    checkLimit(prefix, "measure slots (tracks * staves * measures)", *slots,
               budget.maxTrackStaffMeasures);
}

/// Single-threaded budget tracker for sequential importers.
class BudgetCounter {
public:
    explicit BudgetCounter(const ImportBudget& budget = kDefaultImportBudget,
                           std::string_view prefix = {}) noexcept
        : budget_(budget), prefix_(prefix) {}

    [[nodiscard]] const ImportBudget& budget() const noexcept { return budget_; }
    [[nodiscard]] std::string_view prefix() const noexcept { return prefix_; }

    void checkTracks(std::size_t count) const {
        checkLimit(prefix_, "tracks", count, budget_.maxTracks);
    }
    void checkStavesPerTrack(std::size_t count) const {
        checkLimit(prefix_, "staves per track", count, budget_.maxStavesPerTrack);
    }
    void checkMeasures(std::size_t count) const {
        checkLimit(prefix_, "measures", count, budget_.maxMeasures);
    }
    void checkTrackStaffMeasures(std::size_t totalStaves, std::size_t measures) const {
        detail::checkTrackStaffMeasures(prefix_, totalStaves, measures, budget_);
    }
    void checkBeatsPerVoice(std::size_t count) const {
        checkLimit(prefix_, "beats per voice", count, budget_.maxBeatsPerVoice);
    }
    void checkNotesPerBeat(std::size_t count) const {
        checkLimit(prefix_, "notes per beat", count, budget_.maxNotesPerBeat);
    }
    void checkGracesPerBeat(std::size_t count) const {
        checkLimit(prefix_, "grace notes per beat", count, budget_.maxGracesPerBeat);
    }
    void checkBendPoints(std::size_t count) const {
        checkLimit(prefix_, "bend points", count, budget_.maxBendPoints);
    }

    void addStaves(std::size_t count, std::size_t measures) {
        staves_ = saturatingAdd(staves_, count);
        checkTrackStaffMeasures(staves_, measures);
    }

    void addBeats(std::size_t count = 1) {
        if (count > budget_.maxTotalBeats - beats_) {
            throw limitExceededError(prefix_, "total beats", saturatingAdd(beats_, count),
                                     budget_.maxTotalBeats);
        }
        beats_ += count;
    }

    void addNotes(std::size_t count = 1) {
        if (count > budget_.maxTotalNotes - notes_) {
            throw limitExceededError(prefix_, "total notes", saturatingAdd(notes_, count),
                                     budget_.maxTotalNotes);
        }
        notes_ += count;
    }

private:
    ImportBudget budget_;
    std::string_view prefix_;
    std::size_t staves_ = 0;
    std::size_t beats_ = 0;
    std::size_t notes_ = 0;
};

/// Thread-safe cumulative budget shared by readers that parse tracks, parts, or
/// staves on worker threads. Workers accumulate counts in a `Local` batch to
/// avoid cache-line contention on normal songs while catching runaways fast.
class SharedBudget {
public:
    explicit SharedBudget(const ImportBudget& budget = kDefaultImportBudget,
                          std::string_view prefix = {}) noexcept
        : budget_(budget), prefix_(prefix),
          beatBatch_(std::clamp<std::size_t>(budget.maxTotalBeats / 16, 1, 256)),
          noteBatch_(std::clamp<std::size_t>(budget.maxTotalNotes / 16, 1, 256)) {}

    [[nodiscard]] const ImportBudget& budget() const noexcept { return budget_; }
    [[nodiscard]] std::string_view prefix() const noexcept { return prefix_; }

    void checkTracks(std::size_t count) const {
        checkLimit(prefix_, "tracks", count, budget_.maxTracks);
    }
    void checkStavesPerTrack(std::size_t count) const {
        checkLimit(prefix_, "staves per track", count, budget_.maxStavesPerTrack);
    }
    void checkMeasures(std::size_t count) const {
        checkLimit(prefix_, "measures", count, budget_.maxMeasures);
    }
    void checkTrackStaffMeasures(std::size_t totalStaves, std::size_t measures) const {
        detail::checkTrackStaffMeasures(prefix_, totalStaves, measures, budget_);
    }
    void checkMeasuresPerNote(std::size_t count) const {
        checkLimit(prefix_, "measures per note", count, budget_.maxMeasuresPerNote);
    }
    void checkBeatsPerVoice(std::size_t count) const {
        checkLimit(prefix_, "beats per voice", count, budget_.maxBeatsPerVoice);
    }
    void checkNotesPerBeat(std::size_t count) const {
        checkLimit(prefix_, "notes per beat", count, budget_.maxNotesPerBeat);
    }
    void checkGracesPerBeat(std::size_t count) const {
        checkLimit(prefix_, "grace notes per beat", count, budget_.maxGracesPerBeat);
    }
    void checkBendPoints(std::size_t count) const {
        checkLimit(prefix_, "bend points", count, budget_.maxBendPoints);
    }

    void addStaves(std::size_t count, std::size_t measures) {
        const std::size_t total = staves_.fetch_add(count, std::memory_order_relaxed) + count;
        checkTrackStaffMeasures(total, measures);
    }

    void commitBeats(std::size_t count) {
        reserve(beats_, count, budget_.maxTotalBeats, "total beats");
    }

    void commitNotes(std::size_t count) {
        reserve(notes_, count, budget_.maxTotalNotes, "total notes");
    }

    class Local {
    public:
        explicit Local(SharedBudget& shared) noexcept : shared_(shared) {}

        [[nodiscard]] const SharedBudget& shared() const noexcept { return shared_; }

        void addBeats(std::size_t count = 1) {
            if (count > shared_.budget_.maxTotalBeats - pendingBeats_) {
                throw limitExceededError(shared_.prefix_, "total beats",
                                         saturatingAdd(pendingBeats_, count),
                                         shared_.budget_.maxTotalBeats);
            }
            pendingBeats_ += count;
            if (pendingBeats_ >= shared_.beatBatch_) {
                shared_.commitBeats(pendingBeats_);
                pendingBeats_ = 0;
            }
        }

        void addNotes(std::size_t count = 1) {
            if (count > shared_.budget_.maxTotalNotes - pendingNotes_) {
                throw limitExceededError(shared_.prefix_, "total notes",
                                         saturatingAdd(pendingNotes_, count),
                                         shared_.budget_.maxTotalNotes);
            }
            pendingNotes_ += count;
            if (pendingNotes_ >= shared_.noteBatch_) {
                shared_.commitNotes(pendingNotes_);
                pendingNotes_ = 0;
            }
        }

        void flush() {
            if (pendingBeats_ > 0) {
                const std::size_t count = pendingBeats_;
                pendingBeats_ = 0;
                shared_.commitBeats(count);
            }
            if (pendingNotes_ > 0) {
                const std::size_t count = pendingNotes_;
                pendingNotes_ = 0;
                shared_.commitNotes(count);
            }
        }

    private:
        SharedBudget& shared_;
        std::size_t pendingBeats_ = 0;
        std::size_t pendingNotes_ = 0;
    };

private:
    void reserve(std::atomic<std::size_t>& counter, std::size_t count, std::size_t limit,
                 std::string_view what) const {
        if (count == 0) {
            return;
        }
        std::size_t current = counter.load(std::memory_order_relaxed);
        for (;;) {
            if (count > limit - current) {
                throw limitExceededError(prefix_, what, saturatingAdd(current, count), limit);
            }
            if (counter.compare_exchange_weak(current, current + count,
                                              std::memory_order_relaxed)) {
                return;
            }
        }
    }

    ImportBudget budget_;
    std::string_view prefix_;
    std::size_t beatBatch_;
    std::size_t noteBatch_;
    std::atomic<std::size_t> staves_{0};
    std::atomic<std::size_t> beats_{0};
    std::atomic<std::size_t> notes_{0};
};

} // namespace ghostnote::io::detail
