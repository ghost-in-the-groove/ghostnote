// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive batch measure insertion, last-bar duplication and repeat selection
// model (Milestone 9C, SE-16).
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/measure_batch.hpp>

#include <QObject>
#include <QString>

namespace ghostnote::app {

/// Exposes SE-16 batch measure previews (including resulting measure count and
/// physical-copy distinction), pre-allocation overflow guards, and single-undo
/// execution.
class MeasureBatchModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY previewChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY previewChanged)
    Q_PROPERTY(int insertAt READ insertAt NOTIFY previewChanged)
    Q_PROPERTY(int addedMeasures READ addedMeasures NOTIFY previewChanged)
    Q_PROPERTY(int currentMeasureCount READ currentMeasureCount NOTIFY previewChanged)
    Q_PROPERTY(int resultingMeasureCount READ resultingMeasureCount NOTIFY previewChanged)
    Q_PROPERTY(bool isPhysicalCopy READ isPhysicalCopy NOTIFY previewChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY previewChanged)

public:
    explicit MeasureBatchModel(QObject* parent = nullptr);

    [[nodiscard]] QString status() const;
    [[nodiscard]] bool ready() const noexcept {
        return preview_.status == core::MeasureBatchStatus::Ready;
    }
    [[nodiscard]] int insertAt() const noexcept { return static_cast<int>(preview_.insertAt); }
    [[nodiscard]] int addedMeasures() const noexcept {
        return static_cast<int>(preview_.addedMeasures);
    }
    [[nodiscard]] int currentMeasureCount() const noexcept {
        return static_cast<int>(preview_.currentMeasureCount);
    }
    [[nodiscard]] int resultingMeasureCount() const noexcept {
        return static_cast<int>(preview_.resultingMeasureCount);
    }
    [[nodiscard]] bool isPhysicalCopy() const noexcept { return preview_.isPhysicalCopy; }
    [[nodiscard]] QString summary() const { return QString::fromStdString(preview_.summary); }

    void previewInsert(const core::Song& song, int anchorMeasure, bool after, int count,
                       int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));
    bool applyInsert(core::Document& document, int anchorMeasure, bool after, int count,
                     int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));

    void previewDuplicateLast(const core::Song& song, int copyCount = 1,
                              int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));
    bool applyDuplicateLast(core::Document& document, int copyCount = 1,
                            int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));

    void previewRepeatSelection(const core::Song& song, int firstMeasure, int lastMeasure,
                                int copyCount,
                                int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));
    bool applyRepeatSelection(core::Document& document, int firstMeasure, int lastMeasure,
                              int copyCount,
                              int maxSongMeasures = static_cast<int>(core::kMaxSongMeasures));

signals:
    void previewChanged();

private:
    void setPreview(core::MeasureBatchPreview next);

    core::MeasureBatchPreview preview_{};
};

} // namespace ghostnote::app
