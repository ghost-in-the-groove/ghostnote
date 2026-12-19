// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// How an edit moved the indices of a song's tracks, or of its measures
/// (ADR-0400), so that whoever holds one can follow it: `count` of them
/// inserted before index `at`, or removed from `at`. Unknown when the edit
/// moved them in a way one insertion or removal does not say, as another song
/// put in the song's place does: what holds an index then only keeps it
/// inside the song.
struct IndexMove {
    enum class Kind : std::uint8_t { None, Inserted, Removed, Unknown };

    Kind kind = Kind::None;
    std::size_t at = 0;
    std::size_t count = 0;

    [[nodiscard]] static constexpr IndexMove inserted(std::size_t at, std::size_t count) noexcept {
        return {.kind = Kind::Inserted, .at = at, .count = count};
    }
    [[nodiscard]] static constexpr IndexMove removed(std::size_t at, std::size_t count) noexcept {
        return {.kind = Kind::Removed, .at = at, .count = count};
    }
    [[nodiscard]] static constexpr IndexMove unknown() noexcept {
        return {.kind = Kind::Unknown, .at = 0, .count = 0};
    }

    /// Whether any index may have moved.
    [[nodiscard]] constexpr bool moves() const noexcept { return kind != Kind::None; }

    /// The index `index` has after the move; none when the move removed it.
    /// The same index when nothing moved or the move is unknown.
    [[nodiscard]] constexpr std::optional<std::size_t> follow(std::size_t index) const noexcept {
        if (kind == Kind::Inserted) {
            return index < at ? index : index + count;
        }
        if (kind == Kind::Removed && index >= at) {
            if (index - at < count) {
                return std::nullopt;
            }
            return index - count;
        }
        return index;
    }

    /// follow(), or for an index the move removed, the index the removed ones
    /// started at: where the one after them now is, as a caret lands.
    [[nodiscard]] constexpr std::size_t followOrNext(std::size_t index) const noexcept {
        return follow(index).value_or(at);
    }

    /// followOrNext() for an index that remembers in `landed` whether a
    /// removal took its own track or measure: an insertion where it landed,
    /// as undoing that removal makes, puts it back on the one inserted
    /// instead of past it. A move of nothing keeps what it remembers.
    [[nodiscard]] constexpr std::size_t followOrNext(std::size_t index,
                                                     bool& landed) const noexcept {
        switch (kind) {
        case Kind::None:
            return index;
        case Kind::Removed: {
            const std::optional<std::size_t> now = follow(index);
            landed = !now;
            return now.value_or(at);
        }
        case Kind::Inserted: {
            const bool back = landed && index == at;
            landed = false;
            return back ? index : *follow(index);
        }
        case Kind::Unknown:
            break;
        }
        landed = false;
        return index;
    }

    /// The move that undoing this one makes.
    [[nodiscard]] constexpr IndexMove undone() const noexcept {
        switch (kind) {
        case Kind::Inserted:
            return removed(at, count);
        case Kind::Removed:
            return inserted(at, count);
        case Kind::None:
        case Kind::Unknown:
            break;
        }
        return *this;
    }

    /// This move, then `next`: either one when the other moves nothing,
    /// unknown when both move.
    [[nodiscard]] constexpr IndexMove then(IndexMove next) const noexcept {
        if (!moves()) {
            return next;
        }
        if (!next.moves()) {
            return *this;
        }
        return unknown();
    }

    friend constexpr bool operator==(IndexMove, IndexMove) noexcept = default;
};

/// What an edit changes (ADR-0111), so that what is derived from the song,
/// its pages and the sequence playback plays, is made again only when the
/// edit can have changed it. Both are true when that is not known. The moves
/// say how the edit moved the tracks and measures (ADR-0400), so that what
/// holds their indices follows them.
struct Changes {
    bool notation = true; ///< what the pages show
    bool sound = true;    ///< what playback plays
    IndexMove tracks{};   ///< how the song's tracks moved
    IndexMove measures{}; ///< how its measures moved, in every staff at once

    /// What this edit, then `other`, changes.
    [[nodiscard]] constexpr Changes operator|(Changes other) const noexcept {
        return {.notation = notation || other.notation,
                .sound = sound || other.sound,
                .tracks = tracks.then(other.tracks),
                .measures = measures.then(other.measures)};
    }
    /// What undoing the edit changes: the same, the moves undone.
    [[nodiscard]] constexpr Changes undone() const noexcept {
        return {.notation = notation,
                .sound = sound,
                .tracks = tracks.undone(),
                .measures = measures.undone()};
    }
    friend constexpr bool operator==(Changes, Changes) noexcept = default;
};

/// One reversible edit of a song (ADR-0005). Commands exchange data with the
/// song (swap, move) instead of copying it, so the history only holds what the
/// song no longer holds.
class Command {
public:
    Command() = default;
    Command(const Command&) = delete;
    Command& operator=(const Command&) = delete;
    Command(Command&&) = delete;
    Command& operator=(Command&&) = delete;
    virtual ~Command() = default;

    /// Applies the edit. Checks everything that can fail before changing the
    /// song, so a throwing apply() leaves it unchanged.
    virtual void apply(Song& song) = 0;

    /// Undoes apply() exactly. Only called on the state apply() produced.
    virtual void revert(Song& song) = 0;

    /// Short English name for the Edit menu, e.g. "Insert measures".
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;

    /// What apply() and revert() change, valid once apply() ran: everything
    /// unless the command knows better.
    [[nodiscard]] virtual Changes changes() const noexcept { return {}; }

    /// Roughly how many bytes of song data the command holds now, which the
    /// song does not: what keeping it in the history costs (ADR-0121). 0 for
    /// a command that holds no measures, tracks, headers, song info or heap buffers.
    [[nodiscard]] virtual std::size_t heldBytes() const noexcept { return 0; }
};

/// A song being edited: the song, its undo and redo history and its save point.
/// The song can only be changed through commands, so every edit is undoable.
class Document {
public:
    static constexpr std::size_t kDefaultUndoLimit = 1000;
    /// The bytes the undo and redo steps may hold before the oldest go
    /// (ADR-0121).
    static constexpr std::size_t kDefaultUndoBytes = std::size_t{256} << 20U;

    Document() = default;
    explicit Document(Song song, std::size_t undoLimit = kDefaultUndoLimit,
                      std::size_t undoBytes = kDefaultUndoBytes);

    [[nodiscard]] const Song& song() const noexcept { return song_; }

    /// Applies `command` and records it as the newest undo step, discarding what
    /// could be redone. Beyond the undo limit, or while the steps hold more
    /// than the undo bytes, the oldest steps are dropped; the newest is always
    /// kept. If apply() throws, the exception propagates and nothing changes.
    void execute(std::unique_ptr<Command> command);

    [[nodiscard]] bool canUndo() const noexcept { return !done_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !undone_.empty(); }
    [[nodiscard]] std::size_t undoCount() const noexcept { return done_.size(); }
    [[nodiscard]] std::size_t redoCount() const noexcept { return undone_.size(); }
    [[nodiscard]] std::size_t undoLimit() const noexcept { return undoLimit_; }
    [[nodiscard]] std::size_t undoBytes() const noexcept { return undoBytes_; }
    /// What the undo and redo steps hold, as Command::heldBytes() measured it
    /// when each was done or undone.
    [[nodiscard]] std::size_t historyBytes() const noexcept { return historyBytes_; }

    /// Name of the step undo() or redo() would apply; empty when there is none.
    [[nodiscard]] std::string_view undoName() const noexcept;
    [[nodiscard]] std::string_view redoName() const noexcept;

    /// Throw std::logic_error when there is nothing to undo or redo.
    void undo();
    void redo();

    /// Forgets the redo branch without changing the song or its revision.
    void discardRedo() noexcept;

    /// Undo all applied commands, return them in execution order and forget
    /// the redo branch (ADR-0452). For replay on a copy of the starting song.
    /// Throws std::logic_error if history limits have dropped any steps.
    [[nodiscard]] std::vector<std::unique_ptr<Command>> takeSteps();

    /// Join the last two applied steps under one name, keeping the current
    /// revision and redo branch. Returns false if the step immediately before
    /// the newest is missing or is not the caller's previous revision.
    [[nodiscard]] bool joinNewest(std::uint64_t previousRevision, std::string name);

    /// What the last execute(), undo(), redo() or takeSteps() changed; everything before
    /// any of them.
    [[nodiscard]] Changes lastChanges() const noexcept { return lastChanges_; }

    /// Names the song's present state: undo and redo return to a state and to
    /// its revision, and no other state ever has it. A save running on a
    /// worker reads it as it starts, and marks that state saved as it ends.
    [[nodiscard]] std::uint64_t revision() const noexcept {
        return done_.empty() ? base_ : done_.back().revision;
    }

    /// The revision reached after undoing every retained step.
    [[nodiscard]] std::uint64_t oldestRevision() const noexcept { return base_; }

    /// Marks the current state as saved: isModified() stays false until the song
    /// leaves this state, and is false again whenever undo or redo returns to it.
    void markSaved() noexcept { saved_ = revision(); }
    /// Marks the state that revision() named as `state` saved, though the song
    /// may have left it since.
    void markSaved(std::uint64_t state) noexcept { saved_ = state; }
    /// Marks the song as held by no file in its present state, as a song
    /// recovered after a crash is: isModified() is true until markSaved().
    void markUnsaved() noexcept { saved_.reset(); }
    [[nodiscard]] bool isModified() const noexcept { return !saved_ || *saved_ != revision(); }

private:
    /// A command and the revision of the state it makes.
    struct Step {
        std::unique_ptr<Command> command;
        std::uint64_t revision = 0;
        std::size_t bytes = 0; ///< command->heldBytes() as last measured
    };

    /// Measures again what `step` holds, now that it was done or undone.
    void remeasure(Step& step) noexcept;

    Song song_;
    std::deque<Step> done_;    // oldest first
    std::vector<Step> undone_; // next to redo last
    std::size_t undoLimit_ = kDefaultUndoLimit;
    std::size_t undoBytes_ = kDefaultUndoBytes;
    std::size_t historyBytes_ = 0;
    std::uint64_t base_ = 0;                 ///< the state before the oldest step kept
    std::uint64_t next_ = 1;                 ///< the revision of the next command executed
    std::optional<std::uint64_t> saved_ = 0; ///< the state saved; none when no state is
    Changes lastChanges_;
};

} // namespace ghostnote::core
