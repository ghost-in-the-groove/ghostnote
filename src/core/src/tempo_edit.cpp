// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_edit.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

[[nodiscard]] bool isValidBeatUnit(const Duration& unit) noexcept {
    if (unit.dots() < 0 || unit.dots() > 1 || unit.tuplet() != Tuplet{}) {
        return false;
    }
    return unit.value() >= NoteValue::Whole && unit.value() <= NoteValue::SixtyFourth;
}

[[nodiscard]] TempoEditStatus validatePosition(const Song& song, const TempoPointKey& at) {
    // The song's own tempo is there before it has any measure (ADR-0042).
    if (song.measureCount() == 0 && at.measure == 0) {
        return at.offset.isZero() ? TempoEditStatus::Ok : TempoEditStatus::InvalidOffset;
    }
    if (at.measure >= song.measureCount()) {
        return TempoEditStatus::InvalidMeasure;
    }
    const Fraction measureLength = song.measureHeader(at.measure).timeSignature.measureLength();
    if (at.offset < Fraction{} || at.offset >= measureLength) {
        return TempoEditStatus::InvalidOffset;
    }
    return TempoEditStatus::Ok;
}

// Only what the caller gives is checked: what a point keeps is the song's.
[[nodiscard]] TempoEditStatus validateValues(const Song& song, const TempoPointSpec& spec) {
    if (spec.bpm && (!std::isfinite(*spec.bpm) || !Tempo::inRange(*spec.bpm))) {
        return TempoEditStatus::InvalidBpm;
    }
    if (spec.beatUnit && !isValidBeatUnit(*spec.beatUnit)) {
        return TempoEditStatus::InvalidBeatUnit;
    }
    // A ramp is written on a measure (ADR-0082).
    if (spec.gradual.value_or(false) && song.measureCount() == 0) {
        return TempoEditStatus::InvalidMeasure;
    }
    return TempoEditStatus::Ok;
}

struct PointValue {
    Tempo tempo{};
    bool gradual = false;

    friend bool operator==(const PointValue&, const PointValue&) = default;
};

[[nodiscard]] PointValue merged(const PointValue& base, const TempoPointSpec& spec) {
    return PointValue{
        .tempo = Tempo(spec.bpm.value_or(base.tempo.bpm()),
                       spec.beatUnit.value_or(base.tempo.beatUnit())),
        .gradual = spec.gradual.value_or(base.gradual),
    };
}

void appendStartTempoSteps(const Song& song, const Tempo& tempo, bool gradual,
                           std::vector<std::unique_ptr<Command>>& steps) {
    if (song.startTempo() != tempo) {
        steps.push_back(std::make_unique<SetStartTempo>(tempo));
    }
    if (song.measureCount() == 0) {
        return;
    }
    MeasureHeader firstHeader = song.measureHeader(0);
    const auto hasZeroOffset = [](const TempoChange& change) {
        return change.offset.isZero();
    };
    if (gradual) {
        std::erase_if(firstHeader.tempoChanges, hasZeroOffset);
        firstHeader.tempoChanges.insert(firstHeader.tempoChanges.begin(),
                                        TempoChange{.offset = {}, .tempo = tempo, .gradual = true});
    } else {
        std::erase_if(firstHeader.tempoChanges, hasZeroOffset);
    }
    if (firstHeader != song.measureHeader(0)) {
        steps.push_back(std::make_unique<SetMeasureHeader>(0, std::move(firstHeader)));
    }
}

void setHeaderTempoAt(MeasureHeader& header, const Fraction& offset, const Tempo& tempo,
                      bool gradual) {
    std::erase_if(header.tempoChanges,
                  [&offset](const TempoChange& change) { return change.offset == offset; });
    const auto pos =
        std::ranges::upper_bound(header.tempoChanges, offset, {}, &TempoChange::offset);
    header.tempoChanges.insert(pos,
                               TempoChange{.offset = offset, .tempo = tempo, .gradual = gradual});
}

void removeHeaderTempoAt(MeasureHeader& header, const Fraction& offset) {
    std::erase_if(header.tempoChanges,
                  [&offset](const TempoChange& change) { return change.offset == offset; });
}

[[nodiscard]] TempoEditResult finishSteps(std::vector<std::unique_ptr<Command>> steps) {
    if (steps.empty()) {
        return TempoEditResult{.status = TempoEditStatus::NoChange};
    }
    return TempoEditResult{
        .status = TempoEditStatus::Ok,
        .command =
            std::make_unique<CommandGroup>(std::string(edit_names::kChangeTempo), std::move(steps)),
    };
}

} // namespace

bool isInitialTempoPoint(const TempoPointKey& at) noexcept {
    return at.measure == 0 && at.offset.isZero();
}

std::optional<Duration> tempoBeatUnitFromDenominator(int denominator, bool dotted) noexcept {
    const int dots = dotted ? 1 : 0;
    switch (denominator) {
    case 1:
        return Duration{NoteValue::Whole, dots};
    case 2:
        return Duration{NoteValue::Half, dots};
    case 4:
        return Duration{NoteValue::Quarter, dots};
    case 8:
        return Duration{NoteValue::Eighth, dots};
    case 16:
        return Duration{NoteValue::Sixteenth, dots};
    case 32:
        return Duration{NoteValue::ThirtySecond, dots};
    case 64:
        return Duration{NoteValue::SixtyFourth, dots};
    default:
        return std::nullopt;
    }
}

std::optional<TempoPointSummary> findTempoPoint(const Song& song, const TempoPointKey& at) {
    if (song.measureCount() == 0 && isInitialTempoPoint(at)) {
        return TempoPointSummary{.at = at, .tempo = song.startTempo(), .initial = true};
    }
    if (at.measure >= song.measureCount()) {
        return std::nullopt;
    }
    const auto& changes = song.measureHeader(at.measure).tempoChanges;
    if (isInitialTempoPoint(at)) {
        for (const TempoChange& change : changes) {
            if (change.offset.isZero()) {
                return TempoPointSummary{
                    .at = at,
                    .tempo = change.tempo,
                    .gradual = change.gradual,
                    .initial = true,
                };
            }
        }
        return TempoPointSummary{
            .at = at,
            .tempo = song.startTempo(),
            .gradual = false,
            .initial = true,
        };
    }
    for (const TempoChange& change : changes) {
        if (change.offset == at.offset) {
            return TempoPointSummary{
                .at = at,
                .tempo = change.tempo,
                .gradual = change.gradual,
                .initial = false,
            };
        }
    }
    return std::nullopt;
}

TempoEditResult planAddTempoPoint(const Song& song, const TempoPointSpec& spec,
                                  bool replaceExisting) {
    TempoEditStatus validity = validatePosition(song, spec.at);
    if (validity == TempoEditStatus::Ok) {
        validity = validateValues(song, spec);
    }
    if (validity != TempoEditStatus::Ok) {
        return TempoEditResult{.status = validity};
    }
    const std::optional<TempoPointSummary> existing = findTempoPoint(song, spec.at);
    if (existing && !replaceExisting) {
        return TempoEditResult{
            .status = TempoEditStatus::PositionOccupied,
            .existingAtTarget = existing,
        };
    }
    if (!existing && !spec.bpm && !spec.beatUnit && !spec.gradual.value_or(false)) {
        return TempoEditResult{.status = TempoEditStatus::NoChange};
    }
    const PointValue before =
        existing ? PointValue{.tempo = existing->tempo, .gradual = existing->gradual}
                 : PointValue{.tempo = song.tempoAt(spec.at.measure, spec.at.offset)};
    const PointValue after = merged(before, spec);
    if (existing && after == before) {
        return TempoEditResult{.status = TempoEditStatus::NoChange};
    }
    std::vector<std::unique_ptr<Command>> steps;
    if (isInitialTempoPoint(spec.at)) {
        appendStartTempoSteps(song, after.tempo, after.gradual, steps);
        return finishSteps(std::move(steps));
    }
    MeasureHeader header = song.measureHeader(spec.at.measure);
    setHeaderTempoAt(header, spec.at.offset, after.tempo, after.gradual);
    steps.push_back(std::make_unique<SetMeasureHeader>(spec.at.measure, std::move(header)));
    return finishSteps(std::move(steps));
}

TempoEditResult planEditTempoPoint(const Song& song, const TempoPointKey& original,
                                   const TempoPointSpec& updated, bool replaceExisting) {
    if (original.measure >= song.measureCount() && !isInitialTempoPoint(original)) {
        return TempoEditResult{.status = TempoEditStatus::InvalidMeasure};
    }
    const std::optional<TempoPointSummary> source = findTempoPoint(song, original);
    if (!source) {
        return TempoEditResult{.status = TempoEditStatus::PointNotFound};
    }
    if (isInitialTempoPoint(original) && !isInitialTempoPoint(updated.at)) {
        return TempoEditResult{.status = TempoEditStatus::CannotMoveInitial};
    }
    TempoEditStatus validity = validatePosition(song, updated.at);
    if (validity == TempoEditStatus::Ok) {
        validity = validateValues(song, updated);
    }
    if (validity != TempoEditStatus::Ok) {
        return TempoEditResult{.status = validity};
    }
    if (updated.at != original && !replaceExisting) {
        if (const std::optional<TempoPointSummary> existing = findTempoPoint(song, updated.at)) {
            return TempoEditResult{
                .status = TempoEditStatus::PositionOccupied,
                .existingAtTarget = existing,
            };
        }
    }
    const PointValue before{.tempo = source->tempo, .gradual = source->gradual};
    const auto [tempo, gradual] = merged(before, updated);
    if (updated.at == original && PointValue{.tempo = tempo, .gradual = gradual} == before) {
        return TempoEditResult{.status = TempoEditStatus::NoChange};
    }
    std::vector<std::unique_ptr<Command>> steps;

    if (isInitialTempoPoint(original)) {
        appendStartTempoSteps(song, tempo, gradual, steps);
        return finishSteps(std::move(steps));
    }

    if (original.measure == updated.at.measure) {
        MeasureHeader header = song.measureHeader(original.measure);
        removeHeaderTempoAt(header, original.offset);
        setHeaderTempoAt(header, updated.at.offset, tempo, gradual);
        if (header != song.measureHeader(original.measure)) {
            steps.push_back(
                std::make_unique<SetMeasureHeader>(original.measure, std::move(header)));
        }
        return finishSteps(std::move(steps));
    }

    MeasureHeader sourceHeader = song.measureHeader(original.measure);
    removeHeaderTempoAt(sourceHeader, original.offset);
    if (sourceHeader != song.measureHeader(original.measure)) {
        steps.push_back(
            std::make_unique<SetMeasureHeader>(original.measure, std::move(sourceHeader)));
    }

    if (isInitialTempoPoint(updated.at)) {
        appendStartTempoSteps(song, tempo, gradual, steps);
    } else {
        MeasureHeader targetHeader = song.measureHeader(updated.at.measure);
        setHeaderTempoAt(targetHeader, updated.at.offset, tempo, gradual);
        if (targetHeader != song.measureHeader(updated.at.measure)) {
            steps.push_back(
                std::make_unique<SetMeasureHeader>(updated.at.measure, std::move(targetHeader)));
        }
    }
    return finishSteps(std::move(steps));
}

TempoEditResult planRemoveTempoPoint(const Song& song, const TempoPointKey& at) {
    const TempoEditStatus validity = validatePosition(song, at);
    if (validity != TempoEditStatus::Ok) {
        return TempoEditResult{.status = validity};
    }
    const std::optional<TempoPointSummary> point = findTempoPoint(song, at);
    if (!point) {
        return TempoEditResult{.status = TempoEditStatus::PointNotFound};
    }
    // The first measure always has a tempo (ADR-0042).
    if (isInitialTempoPoint(at) && point->tempo == song.startTempo()) {
        return TempoEditResult{.status = TempoEditStatus::CannotRemoveInitial};
    }
    MeasureHeader header = song.measureHeader(at.measure);
    removeHeaderTempoAt(header, at.offset);
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(at.measure, std::move(header)));
    return finishSteps(std::move(steps));
}

} // namespace ghostnote::core
