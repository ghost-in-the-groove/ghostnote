// SPDX-License-Identifier: AGPL-3.0-or-later
// End-of-song Write extension preference and provisional "Add measure" target
// model (Milestone 9C, SE-13).
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song_extend.hpp>

#include <QObject>
#include <QString>

namespace ghostnote::app {

/// Controls the UX-14 preference for extending the song on single Right
/// advance past a completed final measure in Write mode, plus provisional "Add
/// measure" target visibility, dismissal and click execution.
class SongExtendModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool extendOnWriteAdvance READ extendOnWriteAdvance WRITE setExtendOnWriteAdvance
                   NOTIFY preferenceChanged)
    Q_PROPERTY(bool showProvisionalTarget READ showProvisionalTarget NOTIFY targetChanged)
    Q_PROPERTY(bool targetDismissed READ targetDismissed NOTIFY targetChanged)
    Q_PROPERTY(QString lastOutcome READ lastOutcome NOTIFY stateChanged)
    Q_PROPERTY(QString lastMessage READ lastMessage NOTIFY stateChanged)

public:
    explicit SongExtendModel(QObject* parent = nullptr);

    [[nodiscard]] bool extendOnWriteAdvance() const noexcept { return extendOnWriteAdvance_; }
    Q_INVOKABLE void setExtendOnWriteAdvance(bool enabled);

    [[nodiscard]] bool showProvisionalTarget() const noexcept { return showProvisionalTarget_; }
    [[nodiscard]] bool targetDismissed() const noexcept { return targetDismissed_; }
    [[nodiscard]] QString lastOutcome() const { return lastOutcome_; }
    [[nodiscard]] QString lastMessage() const { return lastMessage_; }

    Q_INVOKABLE void dismissTarget();
    Q_INVOKABLE void resetDismissal();

    /// Refreshes `showProvisionalTarget` from current caret/mode/playback state.
    void updateTargetState(const core::Song& song, int track, int staff, int measure, int voice,
                           bool writeMode, bool playing);

    /// Handles pressing Right past the end; ignores auto-repeat (`isAutoRepeat`),
    /// Select mode, playback, empty/incomplete bars, disabled preference or
    /// dismissed targets.
    bool advanceRight(core::Document& document, int track, int staff, int measure, int voice,
                      bool writeMode, bool playing, bool isAutoRepeat);

    /// Appends one continuation measure when the provisional target is clicked.
    bool clickProvisionalTarget(core::Document& document, int track, int staff, int measure,
                                int voice, bool writeMode, bool playing);

signals:
    void preferenceChanged();
    void targetChanged();
    void stateChanged();

private:
    bool runExtend(core::Document& document, int track, int staff, int measure, int voice,
                   bool writeMode, bool playing, core::SongExtendTrigger trigger);

    bool extendOnWriteAdvance_ = false;
    bool showProvisionalTarget_ = false;
    bool targetDismissed_ = false;
    QString lastOutcome_{QStringLiteral("not-write-mode")};
    QString lastMessage_{};
};

} // namespace ghostnote::app
