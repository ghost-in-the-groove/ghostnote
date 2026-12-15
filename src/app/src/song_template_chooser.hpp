// SPDX-License-Identifier: AGPL-3.0-or-later
// Built-in template chooser model for New and the welcome pane (IT-11).
#pragma once

#include <ghostnote/core/song_templates.hpp>

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

namespace ghostnote::app {

/// Exposes all shipped built-in templates with ensemble, key, time, tempo and
/// section previews, plus direct blank-song creation and preset-independent
/// instantiation summaries.
class SongTemplateChooser : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList templates READ templates CONSTANT)
    Q_PROPERTY(QString selectedTemplateId READ selectedTemplateId WRITE setSelectedTemplateId NOTIFY
                   selectionChanged)
    Q_PROPERTY(QVariantMap selectedSummary READ selectedSummary NOTIFY selectionChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)

public:
    explicit SongTemplateChooser(QObject* parent = nullptr);

    [[nodiscard]] QVariantList templates() const;
    [[nodiscard]] QString selectedTemplateId() const { return selectedTemplateId_; }
    void setSelectedTemplateId(const QString& id);
    [[nodiscard]] QVariantMap selectedSummary() const;
    [[nodiscard]] QString lastError() const { return lastError_; }

    /// Direct blank-song path independent of presets.
    [[nodiscard]] core::Song createBlankSong() const;

    /// Instantiates a fresh Song copy from built-in template `templateId`.
    [[nodiscard]] std::optional<core::Song> createSong(const QString& templateId) const;

    Q_INVOKABLE [[nodiscard]] QVariantMap previewTemplate(const QString& templateId) const;
    Q_INVOKABLE QVariantMap instantiateSummary(const QString& templateId);

signals:
    void selectionChanged();
    void errorChanged();

private:
    QString selectedTemplateId_{QStringLiteral("blank-score")};
    QString lastError_{};
};

} // namespace ghostnote::app
