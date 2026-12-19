// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive library model for built-in and personal tuning presets (IT-09).
#pragma once

#include <ghostnote/core/personal_tuning.hpp>

#include <QObject>
#include <QString>
#include <QVariantList>

namespace ghostnote::app {

/// Exposes personal tuning preset creation, duplication, renaming, replacement
/// confirmation, deletion, and Add-track filtering while keeping built-in
/// presets read-only and open strings separate from track capo.
class PersonalTuningsModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    Q_PROPERTY(QString storagePath READ storagePath WRITE setStoragePath NOTIFY storagePathChanged)
    Q_PROPERTY(QVariantList allPresets READ allPresets NOTIFY presetsChanged)
    Q_PROPERTY(QVariantList personalPresets READ personalPresets NOTIFY presetsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY feedbackChanged)
    Q_PROPERTY(QString lastMessage READ lastMessage NOTIFY feedbackChanged)
    Q_PROPERTY(QString pendingReplaceId READ pendingReplaceId NOTIFY feedbackChanged)

public:
    explicit PersonalTuningsModel(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    [[nodiscard]] QString storagePath() const { return storagePath_; }
    void setStoragePath(const QString& path);

    [[nodiscard]] QVariantList allPresets() const;
    [[nodiscard]] QVariantList personalPresets() const;
    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] QString lastMessage() const { return lastMessage_; }
    [[nodiscard]] QString pendingReplaceId() const { return pendingReplaceId_; }

    Q_INVOKABLE bool reload();
    Q_INVOKABLE [[nodiscard]] QVariantList presetsForFamily(const QString& familyId) const;
    Q_INVOKABLE [[nodiscard]] QVariantList
    presetsForAddTrack(const QString& instrumentPresetId) const;

    Q_INVOKABLE bool saveTuning(const QString& name, const QString& familyId,
                                const QString& openStringsText,
                                const QString& stringOrder = QStringLiteral("lowest-to-highest"),
                                bool confirmReplace = false, int trackCapo = 0);
    Q_INVOKABLE bool duplicatePreset(const QString& sourceId, const QString& newName = {});
    Q_INVOKABLE bool renamePreset(const QString& id, const QString& newName);
    Q_INVOKABLE bool removePreset(const QString& id);

signals:
    void rememberChanged();
    void storagePathChanged();
    void presetsChanged();
    void feedbackChanged();

private:
    bool persistIfEnabled(QString& note);
    void applyMutationResult(const core::TuningPresetOperationResult& result);
    void setFeedback(const QString& error, const QString& message, const QString& replaceId = {});

    core::PersonalTuningLibrary library_{};
    bool remember_ = false;
    // The file at storagePath_ could not be read: it is kept aside before the
    // next save rather than written over.
    bool unreadable_ = false;
    QString storagePath_{};
    QString lastError_{};
    QString lastMessage_{};
    QString pendingReplaceId_{};
};

} // namespace ghostnote::app
