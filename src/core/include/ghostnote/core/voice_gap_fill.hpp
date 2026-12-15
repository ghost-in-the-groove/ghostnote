// SPDX-License-Identifier: AGPL-3.0-or-later
// Single-voice rest completion on gap markers and opt-in Write advance
// (Milestone 9C, SE-15).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace ghostnote::core {

/// Eligibility of a voice's gap at a target measure for single-voice filling.
enum class VoiceGapFillStatus {
    CanFill,
    AlreadyComplete,
    EmptyMeasureRest,
    Overfull,
    UnfillableGap,
    OutOfRange,
};

template <>
struct EnumNames<VoiceGapFillStatus> {
    static constexpr std::array<std::string_view, 6> kNames{{
        "can-fill",
        "already-complete",
        "empty-measure-rest",
        "overfull",
        "unfillable-gap",
        "out-of-range",
    }};
};
static_assert(namesEnd(VoiceGapFillStatus::OutOfRange));

/// Preview of what filling an incomplete voice (and optionally appending a
/// trailing measure on the final bar) will do.
struct VoiceGapFillPreview {
    VoiceGapFillStatus status = VoiceGapFillStatus::OutOfRange;
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    bool isFinalMeasure = false;
    Fraction gap{0};
    std::vector<Duration> rests{};
    bool willAppendMeasure = false;
    std::string summary{};

    friend bool operator==(const VoiceGapFillPreview&, const VoiceGapFillPreview&) = default;
};

/// Result of planning a single-voice gap fill: carries the preview and an
/// undoable Command (or CommandGroup when filling + appending) when CanFill.
struct VoiceGapFillPlan {
    VoiceGapFillPreview preview{};
    std::unique_ptr<Command> command{};
};

/// Inspects a single voice in a measure and builds a non-mutating preview of the
/// rests needed to complete it (and optional trailing measure append if final).
[[nodiscard]] VoiceGapFillPreview previewVoiceGapFill(const Song& song, std::size_t track,
                                                      std::size_t staff, std::size_t measure,
                                                      std::size_t voice,
                                                      bool appendNextMeasureOnFinal = false);

/// Plans an explicit single-voice gap fill limited to `voice` in `measure`,
/// leaving every other voice and measure untouched. When
/// `appendNextMeasureOnFinal` is true on an incomplete final measure, combines
/// fill and measure append into one undoable CommandGroup.
[[nodiscard]] VoiceGapFillPlan planVoiceGapFill(const Song& song, std::size_t track,
                                                std::size_t staff, std::size_t measure,
                                                std::size_t voice,
                                                bool appendNextMeasureOnFinal = false);

/// Opt-in completion on deliberate advance in Write mode. Plain navigation
/// (`writeMode == false`) or disabled opt-in returns a null command and never
/// modifies the song.
[[nodiscard]] VoiceGapFillPlan
planDeliberateAdvanceFill(const Song& song, std::size_t track, std::size_t staff,
                          std::size_t measure, std::size_t voice, bool autoFillOnWriteAdvance,
                          bool writeMode, bool appendOnFinalMeasure = false);

} // namespace ghostnote::core
