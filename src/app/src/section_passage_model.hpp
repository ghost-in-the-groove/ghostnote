// SPDX-License-Identifier: AGPL-3.0-or-later
// Editor model for turning a selected passage into a named section (SE-17).
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/section_passage.hpp>

#include <QObject>
#include <QString>
#include <QVariantList>

namespace ghostnote::app {

/// Exposes SE-17 passage-to-section preview, boundary explanation, replace
/// confirmation, shared canonical section spans and cancellation without
/// mutating the document until confirmed.
class SectionPassageModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool valid READ valid NOTIFY stateChanged)
    Q_PROPERTY(int boundaryMeasure READ boundaryMeasure NOTIFY stateChanged)
    Q_PROPERTY(int selectionEndMeasure READ selectionEndMeasure NOTIFY stateChanged)
    Q_PROPERTY(int effectiveEndMeasure READ effectiveEndMeasure NOTIFY stateChanged)
    Q_PROPERTY(QString existingBoundaryName READ existingBoundaryName NOTIFY stateChanged)
    Q_PROPERTY(
        bool requiresReplaceConfirmation READ requiresReplaceConfirmation NOTIFY stateChanged)
    Q_PROPERTY(QString explanation READ explanation NOTIFY stateChanged)
    Q_PROPERTY(QVariantList interiorBoundaries READ interiorBoundaries NOTIFY stateChanged)
    Q_PROPERTY(QVariantList sections READ sections NOTIFY stateChanged)
    Q_PROPERTY(QString draftName READ draftName WRITE setDraftName NOTIFY draftChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY stateChanged)
    Q_PROPERTY(QString lastStatus READ lastStatus NOTIFY stateChanged)

public:
    explicit SectionPassageModel(QObject* parent = nullptr);

    [[nodiscard]] bool valid() const noexcept { return preview_.valid; }
    [[nodiscard]] int boundaryMeasure() const noexcept {
        return static_cast<int>(preview_.boundaryMeasure);
    }
    [[nodiscard]] int selectionEndMeasure() const noexcept {
        return static_cast<int>(preview_.selectionEndMeasure);
    }
    [[nodiscard]] int effectiveEndMeasure() const noexcept {
        return static_cast<int>(preview_.effectiveEndMeasure);
    }
    [[nodiscard]] QString existingBoundaryName() const {
        return QString::fromStdString(preview_.existingBoundaryName);
    }
    [[nodiscard]] bool requiresReplaceConfirmation() const noexcept {
        return preview_.requiresReplaceConfirmation;
    }
    [[nodiscard]] QString explanation() const {
        return QString::fromStdString(preview_.explanation);
    }
    [[nodiscard]] QVariantList interiorBoundaries() const;
    [[nodiscard]] QVariantList sections() const;
    [[nodiscard]] QString draftName() const { return draftName_; }
    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] QString lastStatus() const { return lastStatus_; }

    /// Loads selection bounds and section spans from `song` for previewing.
    void openForSelection(const core::Song& song, int firstMeasure, int lastMeasure);

    /// Refreshes preview and canonical section spans after external edits/undo.
    void refreshFromSong(const core::Song& song);

    /// Applies `name` at `boundaryMeasure` through `document.execute(...)`,
    /// returning true when committed cleanly.
    bool applyTo(core::Document& document, const QString& name, bool confirmReplace = false);

    Q_INVOKABLE void setDraftName(const QString& name);
    Q_INVOKABLE void cancel();

signals:
    void stateChanged();
    void draftChanged();

private:
    static QVariantList spansToVariantList(const std::vector<core::SectionSpan>& spans);

    core::SectionPassagePreview preview_{};
    QVariantList sections_{};
    QString draftName_{};
    QString lastError_{};
    QString lastStatus_{QStringLiteral("out-of-range")};
};

} // namespace ghostnote::app
