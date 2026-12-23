// SPDX-License-Identifier: AGPL-3.0-or-later
// Built-in and personal song template chooser and management model
// (Milestone 9D, IT-11 & IT-12, ADR-0439).
#pragma once

#include <ghostnote/core/personal_templates.hpp>
#include <ghostnote/core/song_templates.hpp>
#include <ghostnote/io/song_template_io.hpp>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>

namespace ghostnote::app {

/// The names and descriptions of core's built-in templates, their tracks and
/// their sections, listed for translation: the window shows a built-in and
/// makes a song from it in its own language.
[[nodiscard]] std::span<const char* const> builtInTemplateWords();

/// Exposes shipped built-in templates beside editable personal templates with
/// ensemble, key, time, tempo, section and inclusion-flag previews, atomic
/// persistence, duplicate/rename/replace/remove management, and structured
/// warnings for missing optional sounds, unsupported versions and damaged files.
class SongTemplateChooser : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    Q_PROPERTY(QString storageDirectory READ storageDirectory WRITE setStorageDirectory NOTIFY
                   storageDirectoryChanged)
    Q_PROPERTY(QVariantList templates READ templates NOTIFY templatesChanged)
    Q_PROPERTY(QVariantList builtInTemplates READ builtInTemplates CONSTANT)
    Q_PROPERTY(QVariantList personalTemplates READ personalTemplates NOTIFY templatesChanged)
    Q_PROPERTY(QVariantList templateIssues READ templateIssues NOTIFY templatesChanged)
    Q_PROPERTY(QString selectedTemplateId READ selectedTemplateId WRITE setSelectedTemplateId NOTIFY
                   selectionChanged)
    Q_PROPERTY(QVariantMap selectedSummary READ selectedSummary NOTIFY selectionChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY feedbackChanged)
    Q_PROPERTY(QString lastMessage READ lastMessage NOTIFY feedbackChanged)
    Q_PROPERTY(QStringList lastWarnings READ lastWarnings NOTIFY feedbackChanged)
    Q_PROPERTY(QString pendingReplaceId READ pendingReplaceId NOTIFY feedbackChanged)
    Q_PROPERTY(QString lastSavedTemplateId READ lastSavedTemplateId NOTIFY feedbackChanged)
    Q_PROPERTY(bool hasSourceSong READ hasSourceSong NOTIFY sourceSongChanged)
    Q_PROPERTY(QString sourceSongTitle READ sourceSongTitle NOTIFY sourceSongChanged)

public:
    explicit SongTemplateChooser(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    [[nodiscard]] QString storageDirectory() const { return storageDirectory_; }
    void setStorageDirectory(const QString& directory);

    [[nodiscard]] QVariantList templates() const;
    [[nodiscard]] QVariantList builtInTemplates() const;
    [[nodiscard]] QVariantList personalTemplates() const;
    [[nodiscard]] QVariantList templateIssues() const;

    [[nodiscard]] QString selectedTemplateId() const { return selectedTemplateId_; }
    void setSelectedTemplateId(const QString& id);
    [[nodiscard]] QVariantMap selectedSummary() const;

    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] QString lastMessage() const { return lastMessage_; }
    [[nodiscard]] QStringList lastWarnings() const { return lastWarnings_; }
    [[nodiscard]] QString pendingReplaceId() const { return pendingReplaceId_; }
    [[nodiscard]] QString lastSavedTemplateId() const { return lastSavedTemplateId_; }
    [[nodiscard]] bool hasSourceSong() const noexcept { return sourceSong_.has_value(); }
    [[nodiscard]] QString sourceSongTitle() const;

    /// Attaches a snapshot of an open song and its presentation hints so QML
    /// can preview, save, and replace personal templates without mutating the
    /// open document.
    void setSourceSong(core::Song source, core::TemplateViewHints viewHints = {});
    Q_INVOKABLE void clearSourceSong();

    /// Direct blank-song path independent of presets.
    [[nodiscard]] core::Song createBlankSong() const;

    /// Instantiates a fresh independent Song copy from built-in or personal
    /// template `templateId`.
    [[nodiscard]] std::optional<core::Song> createSong(const QString& templateId) const;

    /// Builds a preview map (including IT-10 flags and omitted/missing optional
    /// sound warnings) for extracting `source` without mutating `source` or
    /// writing to disk.
    [[nodiscard]] QVariantMap previewFromSong(const core::Song& source,
                                              const core::SongTemplateOptions& options = {},
                                              const core::TemplateViewHints& viewHints = {},
                                              const QString& name = {},
                                              const QString& description = {}) const;

    /// Extracts and saves a personal template from `source`. Requires
    /// `confirmReplace` when a personal template with the same name exists.
    bool savePersonalTemplateFromSong(const core::Song& source, const QString& name,
                                      const core::SongTemplateOptions& options = {},
                                      const core::TemplateViewHints& viewHints = {},
                                      const QString& description = {}, bool confirmReplace = false);

    /// Replaces an existing personal template `id` from `source`. Requires
    /// `confirmReplace` to confirm the destructive overwrite.
    bool replacePersonalTemplateFromSong(const QString& id, const core::Song& source,
                                         const core::SongTemplateOptions& options = {},
                                         const core::TemplateViewHints& viewHints = {},
                                         const QString& description = {},
                                         bool confirmReplace = false);

    /// Overrides the atomic writer used when persisting templates (for tests).
    void setAtomicWriterForTesting(io::AtomicTemplateWriter writer);

    Q_INVOKABLE [[nodiscard]] QVariantMap
    previewSourceSong(bool includeEnsemble, bool includeScoreSetup, bool includeStructure,
                      bool includeSound, bool includeMusic, const QString& name,
                      const QString& description = {}) const;
    Q_INVOKABLE bool saveSourceSong(const QString& name, bool includeEnsemble,
                                    bool includeScoreSetup, bool includeStructure,
                                    bool includeSound, bool includeMusic,
                                    const QString& description = {}, bool confirmReplace = false);
    Q_INVOKABLE bool replaceFromSourceSong(const QString& id, bool includeEnsemble,
                                           bool includeScoreSetup, bool includeStructure,
                                           bool includeSound, bool includeMusic,
                                           const QString& description = {},
                                           bool confirmReplace = false);

    Q_INVOKABLE bool reload();
    Q_INVOKABLE [[nodiscard]] QVariantMap previewTemplate(const QString& templateId) const;
    Q_INVOKABLE QVariantMap instantiateSummary(const QString& templateId);
    Q_INVOKABLE bool duplicateTemplate(const QString& sourceId, const QString& newName = {});
    Q_INVOKABLE bool renameTemplate(const QString& id, const QString& newName);
    Q_INVOKABLE bool removeTemplate(const QString& id, bool confirm = true);
    Q_INVOKABLE void clearFeedback();

signals:
    void rememberChanged();
    void storageDirectoryChanged();
    void templatesChanged();
    void selectionChanged();
    void errorChanged();
    void feedbackChanged();
    void sourceSongChanged();

private:
    struct SourceSongSnapshot {
        core::Song song;
        core::TemplateViewHints viewHints{};
    };

    [[nodiscard]] bool persistenceEnabled() const noexcept;
    [[nodiscard]] std::filesystem::path resolvedStorageDirectory() const;
    [[nodiscard]] std::filesystem::path targetPathForId(std::string_view id) const;
    // Whether a personal template cannot be called `name`, a built-in's as the
    // list shows it; says so.
    bool refusesName(const QString& name);
    bool commitSave(core::PersonalTemplateLibrary candidate,
                    const core::PersonalTemplateOperationResult& result);
    void setFeedback(const QString& error, const QString& message, const QStringList& warnings = {},
                     const QString& replaceId = {}, const QString& savedId = {});

    core::PersonalTemplateLibrary library_{};
    std::unordered_map<std::string, std::filesystem::path> filePaths_{};
    std::vector<io::TemplateFileProblem> issues_{};
    io::AtomicTemplateWriter atomicWriter_{};
    std::optional<SourceSongSnapshot> sourceSong_{};
    bool remember_ = false;
    QString storageDirectory_{};
    QString selectedTemplateId_{QStringLiteral("blank-score")};
    QString lastError_{};
    QString lastMessage_{};
    QStringList lastWarnings_{};
    QString pendingReplaceId_{};
    QString lastSavedTemplateId_{};
};

} // namespace ghostnote::app
