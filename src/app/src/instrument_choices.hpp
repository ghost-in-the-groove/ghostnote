// SPDX-License-Identifier: AGPL-3.0-or-later
// User favourites and recent instrument preset choices, stored separately from
// the read-only instrument catalogue (IT-01).
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

namespace ghostnote::app {

/// Stores the player's favourite and recently chosen instrument presets by
/// stable preset id, independent of the built-in catalogue. Persisted in
/// settings only while `remember` is on (off for checks and tests unless set).
class InstrumentChoices : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    Q_PROPERTY(
        QString settingsFile READ settingsFile WRITE setSettingsFile NOTIFY settingsFileChanged)
    Q_PROPERTY(QStringList favouriteIds READ favouriteIds NOTIFY favouritesChanged)
    Q_PROPERTY(QVariantList favourites READ favourites NOTIFY favouritesChanged)
    Q_PROPERTY(QStringList recentIds READ recentIds NOTIFY recentChanged)
    Q_PROPERTY(QVariantList recent READ recent NOTIFY recentChanged)

public:
    /// Maximum number of recent instrument choices kept, latest first.
    static constexpr qsizetype kRecentLimit = 8;

    explicit InstrumentChoices(QObject* parent = nullptr);

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);

    /// Keeps choices in this INI file instead of the app's settings (tests).
    [[nodiscard]] QString settingsFile() const { return settingsFile_; }
    void setSettingsFile(const QString& file);

    [[nodiscard]] QStringList favouriteIds() const { return favourites_; }
    [[nodiscard]] QVariantList favourites() const;
    [[nodiscard]] QStringList recentIds() const { return recent_; }
    [[nodiscard]] QVariantList recent() const;

    Q_INVOKABLE [[nodiscard]] bool isFavourite(const QString& presetId) const;
    Q_INVOKABLE void addFavourite(const QString& presetId);
    Q_INVOKABLE void removeFavourite(const QString& presetId);
    /// Toggles `presetId` in favourites and returns its new favourite state
    /// (false for unknown preset ids).
    Q_INVOKABLE bool toggleFavourite(const QString& presetId);
    Q_INVOKABLE void clearFavourites();

    /// Moves `presetId` to the front of recent choices (unknown ids ignored).
    Q_INVOKABLE void recordRecent(const QString& presetId);
    Q_INVOKABLE void removeRecent(const QString& presetId);
    Q_INVOKABLE void clearRecent();

signals:
    void rememberChanged();
    void settingsFileChanged();
    void favouritesChanged();
    void recentChanged();

private:
    void saveFavourites();
    void saveRecent();

    QStringList favourites_;
    QStringList recent_;
    bool remember_ = false;
    QString settingsFile_;
};

} // namespace ghostnote::app
