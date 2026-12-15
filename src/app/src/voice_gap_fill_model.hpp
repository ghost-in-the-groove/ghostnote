// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive gap-marker and Write-advance single-voice fill model (SE-15).
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/voice_gap_fill.hpp>

#include <QObject>
#include <QString>
#include <QStringList>

namespace ghostnote::app {

/// Exposes explicit gap-marker filling for a single voice, opt-in completion on
/// deliberate advance in Write mode (leaving plain navigation read-only), and
/// preview metadata when an incomplete final measure will append a bar.
class VoiceGapFillModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool autoFillOnWriteAdvance READ autoFillOnWriteAdvance WRITE
                   setAutoFillOnWriteAdvance NOTIFY settingsChanged)
    Q_PROPERTY(QString status READ status NOTIFY previewChanged)
    Q_PROPERTY(bool canFill READ canFill NOTIFY previewChanged)
    Q_PROPERTY(bool isFinalMeasure READ isFinalMeasure NOTIFY previewChanged)
    Q_PROPERTY(bool willAppendMeasure READ willAppendMeasure NOTIFY previewChanged)
    Q_PROPERTY(int gapNumerator READ gapNumerator NOTIFY previewChanged)
    Q_PROPERTY(int gapDenominator READ gapDenominator NOTIFY previewChanged)
    Q_PROPERTY(QStringList restDurations READ restDurations NOTIFY previewChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY previewChanged)
    Q_PROPERTY(int targetVoice READ targetVoice NOTIFY previewChanged)

public:
    explicit VoiceGapFillModel(QObject* parent = nullptr);

    [[nodiscard]] bool autoFillOnWriteAdvance() const noexcept { return autoFillOnWriteAdvance_; }
    Q_INVOKABLE void setAutoFillOnWriteAdvance(bool enabled);

    [[nodiscard]] QString status() const;
    [[nodiscard]] bool canFill() const noexcept {
        return preview_.status == core::VoiceGapFillStatus::CanFill;
    }
    [[nodiscard]] bool isFinalMeasure() const noexcept { return preview_.isFinalMeasure; }
    [[nodiscard]] bool willAppendMeasure() const noexcept { return preview_.willAppendMeasure; }
    [[nodiscard]] int gapNumerator() const noexcept {
        return static_cast<int>(preview_.gap.numerator());
    }
    [[nodiscard]] int gapDenominator() const noexcept {
        return static_cast<int>(preview_.gap.denominator());
    }
    [[nodiscard]] QStringList restDurations() const;
    [[nodiscard]] QString summary() const { return QString::fromStdString(preview_.summary); }
    [[nodiscard]] int targetVoice() const noexcept { return static_cast<int>(preview_.voice); }

    /// Inspects a gap marker cleanly without mutating the song.
    void inspectGapMarker(const core::Song& song, int track, int staff, int measure, int voice,
                          bool appendOnFinalMeasure = false);

    /// Explicitly fills the gap marker for `voice` (one undo step, combined with
    /// appending a final measure when requested).
    bool fillGapMarker(core::Document& document, int track, int staff, int measure, int voice,
                       bool appendOnFinalMeasure = false);

    /// Called on deliberate advance: read-only unless `writeMode` and opt-in
    /// `autoFillOnWriteAdvance` are both active.
    bool onDeliberateAdvance(core::Document& document, int track, int staff, int measure, int voice,
                             bool writeMode, bool appendOnFinalMeasure = false);

signals:
    void settingsChanged();
    void previewChanged();

private:
    void setPreview(core::VoiceGapFillPreview next);

    core::VoiceGapFillPreview preview_{};
    bool autoFillOnWriteAdvance_ = false;
};

} // namespace ghostnote::app
