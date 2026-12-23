// SPDX-License-Identifier: AGPL-3.0-or-later
// Favourite chords, personal chord libraries, and tuning/instrument recall
// exposed to the app and tests (Milestone 9E, CH-14).
#pragma once

#include <ghostnote/core/chord_library.hpp>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <filesystem>

namespace ghostnote::app {

/// Exposes built-in starter chords, editable personal chord entries, favourites,
/// search/tag filtering, and tuning/instrument recall to QML and app tests.
class ChordLibraryModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(QVariantList favourites READ favourites NOTIFY itemsChanged)
    Q_PROPERTY(QStringList tags READ tags NOTIFY itemsChanged)
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY filterChanged)
    Q_PROPERTY(QString tagFilter READ tagFilter WRITE setTagFilter NOTIFY filterChanged)
    Q_PROPERTY(bool favouritesOnly READ favouritesOnly WRITE setFavouritesOnly NOTIFY filterChanged)
    Q_PROPERTY(bool personalOnly READ personalOnly WRITE setPersonalOnly NOTIFY filterChanged)
    Q_PROPERTY(int stringCountFilter READ stringCountFilter WRITE setStringCountFilter NOTIFY
                   filterChanged)
    Q_PROPERTY(QString tuningFilter READ tuningFilter WRITE setTuningFilter NOTIFY filterChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)

public:
    explicit ChordLibraryModel(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    /// Overrides the JSON storage path (primarily for tests); reloads if `remember` is on.
    void setFilePath(const QString& path);
    [[nodiscard]] QString filePath() const { return filePath_; }

    [[nodiscard]] QVariantList items() const;
    [[nodiscard]] QVariantList favourites() const;
    [[nodiscard]] QStringList tags() const;

    [[nodiscard]] QString query() const { return query_; }
    void setQuery(const QString& query);

    [[nodiscard]] QString tagFilter() const { return tagFilter_; }
    void setTagFilter(const QString& tag);

    [[nodiscard]] bool favouritesOnly() const noexcept { return favouritesOnly_; }
    void setFavouritesOnly(bool favouritesOnly);

    [[nodiscard]] bool personalOnly() const noexcept { return personalOnly_; }
    void setPersonalOnly(bool personalOnly);

    [[nodiscard]] int stringCountFilter() const noexcept { return stringCountFilter_; }
    void setStringCountFilter(int stringCount);

    [[nodiscard]] QString tuningFilter() const { return tuningFilter_; }
    void setTuningFilter(const QString& tuning);

    [[nodiscard]] QString lastError() const { return lastError_; }

    Q_INVOKABLE [[nodiscard]] QVariantMap saveItem(const QString& name, const QString& chordSymbol,
                                                   const QString& shapeText,
                                                   const QStringList& tags, const QString& tuning,
                                                   int capo = 0, bool favourite = false,
                                                   bool replaceExisting = false);

    /// Keeps a voicing as a favourite (ChordLibrary::saveFavourite()).
    Q_INVOKABLE [[nodiscard]] QVariantMap saveFavourite(const QString& name,
                                                        const QString& chordSymbol,
                                                        const QString& shapeText,
                                                        const QString& tuning, int capo);

    Q_INVOKABLE [[nodiscard]] QVariantMap updateItem(const QString& id, const QString& name,
                                                     const QString& chordSymbol,
                                                     const QString& shapeText,
                                                     const QStringList& tags, const QString& tuning,
                                                     int capo = 0, bool favourite = false);

    Q_INVOKABLE [[nodiscard]] QVariantMap duplicateItem(const QString& sourceId,
                                                        const QString& newName = {});

    Q_INVOKABLE bool toggleFavourite(const QString& id);
    Q_INVOKABLE [[nodiscard]] QVariantMap removeItem(const QString& id);

    Q_INVOKABLE [[nodiscard]] QVariantMap
    recallForTuning(const QString& id, const QString& tuning, int capo = 0,
                    int maxPhysicalFret = 24,
                    const QString& mode = QStringLiteral("physical-shape")) const;

    Q_INVOKABLE [[nodiscard]] QVariantMap
    recallForInstrument(const QString& id, const QString& instrumentPresetId,
                        const QString& tuningOverride = {}, int capo = 0,
                        const QString& mode = QStringLiteral("physical-shape")) const;

    [[nodiscard]] const core::ChordLibrary& library() const noexcept { return library_; }

signals:
    void rememberChanged();
    void itemsChanged();
    void filterChanged();
    void errorChanged();

private:
    [[nodiscard]] QString resolvedStoragePath() const;
    [[nodiscard]] std::filesystem::path storageFsPath() const;
    void reloadFromDisk();
    void persistIfRemembering();
    void setLastError(const QString& message);

    core::ChordLibrary library_{true};
    bool remember_ = false;
    // The file could not be read: it is kept aside before the next save rather
    // than written over.
    bool unreadable_ = false;
    QString filePath_;
    QString query_;
    QString tagFilter_;
    bool favouritesOnly_ = false;
    bool personalOnly_ = false;
    int stringCountFilter_ = 0;
    QString tuningFilter_;
    QString lastError_;
};

} // namespace ghostnote::app
