// SPDX-License-Identifier: AGPL-3.0-or-later
#include "measure_batch_model.hpp"

namespace ghostnote::app {

namespace {

core::MeasureBatchPreview rejectInvalid(core::MeasureBatchStatus status, std::size_t currentCount,
                                        bool physicalCopy, std::string summary) {
    core::MeasureBatchPreview out;
    out.status = status;
    out.currentMeasureCount = currentCount;
    out.resultingMeasureCount = currentCount;
    out.isPhysicalCopy = physicalCopy;
    out.summary = std::move(summary);
    return out;
}

} // namespace

MeasureBatchModel::MeasureBatchModel(QObject* parent) : QObject(parent) {}

QString MeasureBatchModel::status() const {
    const std::string_view name = core::nameOf(preview_.status);
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

void MeasureBatchModel::previewInsert(const core::Song& song, int anchorMeasure, bool after,
                                      int count, int maxSongMeasures) {
    if (count <= 0 || maxSongMeasures <= 0) {
        setPreview(rejectInvalid(core::MeasureBatchStatus::InvalidCount, song.measureCount(), false,
                                 "Measure count and limit must be positive."));
        return;
    }
    if (anchorMeasure < 0) {
        setPreview(rejectInvalid(core::MeasureBatchStatus::OutOfRange, song.measureCount(), false,
                                 "Anchor measure must be non-negative."));
        return;
    }
    setPreview(core::previewInsertMeasuresBatch(
        song, static_cast<std::size_t>(anchorMeasure),
        after ? core::MeasureInsertSide::After : core::MeasureInsertSide::Before,
        static_cast<std::size_t>(count), static_cast<std::size_t>(maxSongMeasures)));
}

bool MeasureBatchModel::applyInsert(core::Document& document, int anchorMeasure, bool after,
                                    int count, int maxSongMeasures) {
    if (count <= 0 || maxSongMeasures <= 0 || anchorMeasure < 0) {
        previewInsert(document.song(), anchorMeasure, after, count, maxSongMeasures);
        return false;
    }
    core::MeasureBatchPlan planned = core::planInsertMeasuresBatch(
        document.song(), static_cast<std::size_t>(anchorMeasure),
        after ? core::MeasureInsertSide::After : core::MeasureInsertSide::Before,
        static_cast<std::size_t>(count), static_cast<std::size_t>(maxSongMeasures));
    setPreview(planned.preview);
    if (!planned.command) {
        return false;
    }
    document.execute(std::move(planned.command));
    return true;
}

void MeasureBatchModel::previewDuplicateLast(const core::Song& song, int copyCount,
                                             int maxSongMeasures) {
    if (copyCount <= 0 || maxSongMeasures <= 0) {
        setPreview(rejectInvalid(core::MeasureBatchStatus::InvalidCount, song.measureCount(), true,
                                 "Copy count and limit must be positive."));
        return;
    }
    setPreview(core::previewDuplicateLastMeasure(song, static_cast<std::size_t>(copyCount),
                                                 static_cast<std::size_t>(maxSongMeasures)));
}

bool MeasureBatchModel::applyDuplicateLast(core::Document& document, int copyCount,
                                           int maxSongMeasures) {
    if (copyCount <= 0 || maxSongMeasures <= 0) {
        previewDuplicateLast(document.song(), copyCount, maxSongMeasures);
        return false;
    }
    core::MeasureBatchPlan planned =
        core::planDuplicateLastMeasure(document.song(), static_cast<std::size_t>(copyCount),
                                       static_cast<std::size_t>(maxSongMeasures));
    setPreview(planned.preview);
    if (!planned.command) {
        return false;
    }
    document.execute(std::move(planned.command));
    return true;
}

void MeasureBatchModel::previewRepeatSelection(const core::Song& song, int firstMeasure,
                                               int lastMeasure, int copyCount,
                                               int maxSongMeasures) {
    if (copyCount <= 0 || maxSongMeasures <= 0) {
        setPreview(rejectInvalid(core::MeasureBatchStatus::InvalidCount, song.measureCount(), true,
                                 "Copy count and limit must be positive."));
        return;
    }
    if (firstMeasure < 0 || lastMeasure < 0) {
        setPreview(rejectInvalid(core::MeasureBatchStatus::OutOfRange, song.measureCount(), true,
                                 "Selection bounds must be non-negative."));
        return;
    }
    setPreview(core::previewRepeatSelectionMeasures(
        song, static_cast<std::size_t>(firstMeasure), static_cast<std::size_t>(lastMeasure),
        static_cast<std::size_t>(copyCount), static_cast<std::size_t>(maxSongMeasures)));
}

bool MeasureBatchModel::applyRepeatSelection(core::Document& document, int firstMeasure,
                                             int lastMeasure, int copyCount, int maxSongMeasures) {
    if (copyCount <= 0 || maxSongMeasures <= 0 || firstMeasure < 0 || lastMeasure < 0) {
        previewRepeatSelection(document.song(), firstMeasure, lastMeasure, copyCount,
                               maxSongMeasures);
        return false;
    }
    core::MeasureBatchPlan planned = core::planRepeatSelectionMeasures(
        document.song(), static_cast<std::size_t>(firstMeasure),
        static_cast<std::size_t>(lastMeasure), static_cast<std::size_t>(copyCount),
        static_cast<std::size_t>(maxSongMeasures));
    setPreview(planned.preview);
    if (!planned.command) {
        return false;
    }
    document.execute(std::move(planned.command));
    return true;
}

void MeasureBatchModel::setPreview(core::MeasureBatchPreview next) {
    if (preview_ == next) {
        return;
    }
    preview_ = std::move(next);
    emit previewChanged();
}

} // namespace ghostnote::app
