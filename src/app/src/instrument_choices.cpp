// SPDX-License-Identifier: AGPL-3.0-or-later
#include "instrument_choices.hpp"

#include <ghostnote/core/instrument.hpp>

#include "instrument_catalogue.hpp"
#include <QSettings>

#include <algorithm>
#include <memory>

namespace ghostnote::app {

namespace {

const QString kFavouritesKey = QStringLiteral("instruments/favourites");
const QString kRecentKey = QStringLiteral("instruments/recent");

bool isKnownPreset(const QString& presetId) {
    return core::findInstrumentPreset(presetId.toUtf8().toStdString()) != nullptr;
}

QStringList sanitiseIds(const QStringList& raw, qsizetype limit = -1) {
    QStringList out;
    for (const QString& id : raw) {
        if (!isKnownPreset(id) || out.contains(id)) {
            continue;
        }
        out.append(id);
        if (limit > 0 && out.size() >= limit) {
            break;
        }
    }
    return out;
}

QVariantList resolveEntries(const QStringList& ids) {
    QVariantList result;
    result.reserve(ids.size());
    for (const QString& id : ids) {
        const QVariantMap entry = instrumentCataloguePreset(id);
        if (!entry.isEmpty()) {
            result.append(entry);
        }
    }
    return result;
}

std::unique_ptr<QSettings> openSettings(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

} // namespace

InstrumentChoices::InstrumentChoices(QObject* parent) : QObject(parent) {}

void InstrumentChoices::setSettingsFile(const QString& file) {
    if (file == settingsFile_) {
        return;
    }
    settingsFile_ = file;
    if (remember_) {
        const auto settings = openSettings(settingsFile_);
        favourites_ = sanitiseIds(settings->value(kFavouritesKey).toStringList());
        recent_ = sanitiseIds(settings->value(kRecentKey).toStringList(), kRecentLimit);
        emit favouritesChanged();
        emit recentChanged();
    }
    emit settingsFileChanged();
}

void InstrumentChoices::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        const auto settings = openSettings(settingsFile_);
        favourites_ = sanitiseIds(settings->value(kFavouritesKey).toStringList());
        recent_ = sanitiseIds(settings->value(kRecentKey).toStringList(), kRecentLimit);
        emit favouritesChanged();
        emit recentChanged();
    }
    emit rememberChanged();
}

QVariantList InstrumentChoices::families() {
    QVariantList all{QVariantMap{
        {QStringLiteral("id"), QStringLiteral("usual")},
        {QStringLiteral("name"), tr("Usual", "instruments")},
        {QStringLiteral("icon"), QString()},
    }};
    all += instrumentCatalogueFamilies();
    all.append(QVariantMap{
        {QStringLiteral("id"), QStringLiteral("midi")},
        {QStringLiteral("name"), QStringLiteral("MIDI")},
        {QStringLiteral("icon"), QString()},
    });
    return all;
}

QVariantList InstrumentChoices::entries(const QString& family) const {
    if (family != u"usual") {
        return instrumentCatalogueFamily(family);
    }
    constexpr qsizetype kMost = 12;
    constexpr qsizetype kRecent = 6;
    QStringList ids = favourites_ + recent_.first(std::min(recent_.size(), kRecent));
    for (const char* common :
         {"electric-guitar", "distortion-guitar", "acoustic-guitar", "electric-bass", "drum-kit",
          "piano", "voice", "classical-guitar", "violin", "ukulele", "electric-piano", "trumpet"}) {
        ids.append(QString::fromLatin1(common));
    }
    ids.removeDuplicates();
    return resolveEntries(
        ids.first(std::clamp(ids.size(), qsizetype{0}, std::max(favourites_.size(), kMost))));
}

QVariantList InstrumentChoices::search(const QString& query) const {
    return searchInstrumentCatalogue(query);
}

bool InstrumentChoices::isFavourite(const QString& presetId) const {
    return favourites_.contains(presetId);
}

void InstrumentChoices::addFavourite(const QString& presetId) {
    if (!isKnownPreset(presetId) || favourites_.contains(presetId)) {
        return;
    }
    favourites_.append(presetId);
    saveFavourites();
}

void InstrumentChoices::removeFavourite(const QString& presetId) {
    if (favourites_.removeAll(presetId) > 0) {
        saveFavourites();
    }
}

bool InstrumentChoices::toggleFavourite(const QString& presetId) {
    if (!isKnownPreset(presetId)) {
        return false;
    }
    if (favourites_.removeAll(presetId) > 0) {
        saveFavourites();
        return false;
    }
    favourites_.append(presetId);
    saveFavourites();
    return true;
}

void InstrumentChoices::clearFavourites() {
    if (!favourites_.isEmpty()) {
        favourites_.clear();
        saveFavourites();
    }
}

void InstrumentChoices::recordRecent(const QString& presetId) {
    if (!isKnownPreset(presetId)) {
        return;
    }
    recent_.removeAll(presetId);
    recent_.prepend(presetId);
    if (recent_.size() > kRecentLimit) {
        recent_.resize(kRecentLimit);
    }
    saveRecent();
}

void InstrumentChoices::removeRecent(const QString& presetId) {
    if (recent_.removeAll(presetId) > 0) {
        saveRecent();
    }
}

void InstrumentChoices::clearRecent() {
    if (!recent_.isEmpty()) {
        recent_.clear();
        saveRecent();
    }
}

void InstrumentChoices::saveFavourites() {
    if (remember_) {
        openSettings(settingsFile_)->setValue(kFavouritesKey, favourites_);
    }
    emit favouritesChanged();
}

void InstrumentChoices::saveRecent() {
    if (remember_) {
        openSettings(settingsFile_)->setValue(kRecentKey, recent_);
    }
    emit recentChanged();
}

} // namespace ghostnote::app
