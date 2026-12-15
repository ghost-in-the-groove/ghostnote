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

[[nodiscard]] TempoEditStatus validateSpec(const Song& song, const TempoPointSpec& spec) {
    if (song.measureCount() == 0 || spec.at.measure >= song.measureCount()) {
        return TempoEditStatus::InvalidMeasure;
    }
    const Fraction measureLength =
        song.measureHeader(spec.at.measure).timeSignature.measureLength();
    if (spec.at.offset < Fraction{} || spec.at.offset >= measureLength) {
        return TempoEditStatus::InvalidOffset;
    }
    if (!std::isfinite(spec.bpm) || !Tempo::inRange(spec.bpm)) {
        return TempoEditStatus::InvalidBpm;
    }
    if (!isValidBeatUnit(spec.beatUnit)) {
        return TempoEditStatus::InvalidBeatUnit;
    }
    return TempoEditStatus::Ok;
}

void appendStartTempoSteps(const Song& song, const Tempo& tempo, bool gradual,
                           std::vector<std::unique_ptr<Command>>& steps) {
    if (song.startTempo() != tempo) {
        steps.push_back(std::make_unique<SetStartTempo>(tempo));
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
    if (song.measureCount() == 0 || at.measure >= song.measureCount()) {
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
    const TempoEditStatus validity = validateSpec(song, spec);
    if (validity != TempoEditStatus::Ok) {
        return TempoEditResult{.status = validity};
    }
    if (!replaceExisting) {
        if (const std::optional<TempoPointSummary> existing = findTempoPoint(song, spec.at)) {
            return TempoEditResult{
                .status = TempoEditStatus::PositionOccupied,
                .existingAtTarget = existing,
            };
        }
    }
    const Tempo tempo(spec.bpm, spec.beatUnit);
    std::vector<std::unique_ptr<Command>> steps;
    if (isInitialTempoPoint(spec.at)) {
        appendStartTempoSteps(song, tempo, spec.gradual, steps);
        return finishSteps(std::move(steps));
    }
    MeasureHeader header = song.measureHeader(spec.at.measure);
    setHeaderTempoAt(header, spec.at.offset, tempo, spec.gradual);
    if (header != song.measureHeader(spec.at.measure)) {
        steps.push_back(std::make_unique<SetMeasureHeader>(spec.at.measure, std::move(header)));
    }
    return finishSteps(std::move(steps));
}

TempoEditResult planEditTempoPoint(const Song& song, const TempoPointKey& original,
                                   const TempoPointSpec& updated, bool replaceExisting) {
    if (song.measureCount() == 0 || original.measure >= song.measureCount()) {
        return TempoEditResult{.status = TempoEditStatus::InvalidMeasure};
    }
    const std::optional<TempoPointSummary> source = findTempoPoint(song, original);
    if (!source) {
        return TempoEditResult{.status = TempoEditStatus::PointNotFound};
    }
    if (isInitialTempoPoint(original) && !isInitialTempoPoint(updated.at)) {
        return TempoEditResult{.status = TempoEditStatus::CannotMoveInitial};
    }
    const TempoEditStatus validity = validateSpec(song, updated);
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
    const Tempo tempo(updated.bpm, updated.beatUnit);
    std::vector<std::unique_ptr<Command>> steps;

    if (isInitialTempoPoint(original)) {
        appendStartTempoSteps(song, tempo, updated.gradual, steps);
        return finishSteps(std::move(steps));
    }

    if (original.measure == updated.at.measure) {
        MeasureHeader header = song.measureHeader(original.measure);
        removeHeaderTempoAt(header, original.offset);
        setHeaderTempoAt(header, updated.at.offset, tempo, updated.gradual);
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
        appendStartTempoSteps(song, tempo, updated.gradual, steps);
    } else {
        MeasureHeader targetHeader = song.measureHeader(updated.at.measure);
        setHeaderTempoAt(targetHeader, updated.at.offset, tempo, updated.gradual);
        if (targetHeader != song.measureHeader(updated.at.measure)) {
            steps.push_back(
                std::make_unique<SetMeasureHeader>(updated.at.measure, std::move(targetHeader)));
        }
    }
    return finishSteps(std::move(steps));
}

TempoEditResult planRemoveTempoPoint(const Song& song, const TempoPointKey& at) {
    if (isInitialTempoPoint(at)) {
        return TempoEditResult{.status = TempoEditStatus::CannotRemoveInitial};
    }
    if (song.measureCount() == 0 || at.measure >= song.measureCount()) {
        return TempoEditResult{.status = TempoEditStatus::InvalidMeasure};
    }
    if (!findTempoPoint(song, at)) {
        return TempoEditResult{.status = TempoEditStatus::PointNotFound};
    }
    MeasureHeader header = song.measureHeader(at.measure);
    removeHeaderTempoAt(header, at.offset);
    if (header == song.measureHeader(at.measure)) {
        return TempoEditResult{.status = TempoEditStatus::NoChange};
    }
    std::vector<std::unique_ptr<Command>> steps;
    steps.push_back(std::make_unique<SetMeasureHeader>(at.measure, std::move(header)));
    return finishSteps(std::move(steps));
}

} // namespace ghostnote::core
