// SPDX-License-Identifier: AGPL-3.0-or-later
// End-of-song Write extension rules, provisional target visibility and guards
// (Milestone 9C, SE-13).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>

namespace ghostnote::core {

/// What initiated an end-of-song advance check.
enum class SongExtendTrigger {
    KeyAdvance,
    KeyAutoRepeat,
    ProvisionalTargetClick,
};

/// Outcome of evaluating whether advancing or clicking at the end of the song
/// appends a continuation measure.
enum class SongExtendOutcome {
    CanAppend,
    PreferenceDisabled,
    NotWriteMode,
    KeyHeldIgnored,
    PlaybackActive,
    NotAtFinalMeasure,
    FinalMeasureEmpty,
    FinalMeasureIncomplete,
    TargetDismissed,
    OutOfRange,
};

template <>
struct EnumNames<SongExtendOutcome> {
    static constexpr std::array<std::string_view, 10> kNames{{
        "can-append",
        "preference-disabled",
        "not-write-mode",
        "key-held-ignored",
        "playback-active",
        "not-at-final-measure",
        "final-measure-empty",
        "final-measure-incomplete",
        "target-dismissed",
        "out-of-range",
    }};
};
static_assert(namesEnd(SongExtendOutcome::OutOfRange));

/// Caller context when deciding whether to display or commit the provisional
/// end-of-song "Add measure" target.
struct SongExtendContext {
    bool preferenceEnabled = false;
    bool writeMode = false;
    bool playing = false;
    bool targetDismissed = false;
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    SongExtendTrigger trigger = SongExtendTrigger::KeyAdvance;
};

/// Result of planExtendSongAtEnd(), carrying the outcome, whether the
/// provisional "Add measure" target is shown, and an undoable `insertMeasures`
/// command when `outcome == SongExtendOutcome::CanAppend`.
struct SongExtendPlan {
    SongExtendOutcome outcome = SongExtendOutcome::OutOfRange;
    bool showProvisionalTarget = false;
    std::size_t resultingMeasureCount = 0;
    std::string message{};
    std::unique_ptr<Command> command{};
};

/// True when `ctx` is on the completed final measure during active Write mode
/// (not playing, target not dismissed).
[[nodiscard]] bool shouldShowAddMeasureTarget(const Song& song, const SongExtendContext& ctx);

/// Evaluates SE-13 guards and, when permitted, returns a single-step
/// `insertMeasures(song, song.measureCount(), 1)` command appending one
/// continuation measure across all tracks without copying repeats or section labels.
[[nodiscard]] SongExtendPlan planExtendSongAtEnd(const Song& song, const SongExtendContext& ctx);

} // namespace ghostnote::core
