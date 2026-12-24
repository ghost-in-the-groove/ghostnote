// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recent_scores.hpp"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QVariantMap>

#include <memory>

namespace ghostnote::app {

namespace {

const QString kKey = QStringLiteral("recentScores");

// Paths name the same file whatever their separators; on Windows, whatever
// their case.
constexpr Qt::CaseSensitivity kPathCase =
#ifdef Q_OS_WIN
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

QString pathOf(const QUrl& file) {
    return file.isLocalFile() ? QDir::cleanPath(file.toLocalFile()) : QString();
}

// A file's format as a short badge: its extension in capitals, MusicXML's
// as XML.
QString formatOf(const QFileInfo& info) {
    const QString suffix = info.suffix().toUpper();
    return suffix == QStringLiteral("MUSICXML") ? QStringLiteral("XML") : suffix;
}

std::unique_ptr<QSettings> settingsAt(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

} // namespace

RecentScores::RecentScores(QObject* parent) : QObject(parent) {}

void RecentScores::setSettingsFile(const QString& file) {
    settingsFile_ = file;
}

void RecentScores::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        read();
        emit scoresChanged();
    }
    emit rememberChanged();
}

QVariantList RecentScores::scores() const {
    QVariantList result;
    for (const QString& path : files_) {
        const QFileInfo info(path);
        if (!info.isFile()) {
            continue;
        }
        result.append(QVariantMap{
            {QStringLiteral("url"), QUrl::fromLocalFile(path)},
            {QStringLiteral("name"), info.completeBaseName()},
            {QStringLiteral("format"), formatOf(info)},
            {QStringLiteral("folder"), QDir::toNativeSeparators(info.absolutePath())},
        });
    }
    return result;
}

void RecentScores::add(const QUrl& file) {
    const QString path = pathOf(file);
    if (path.isEmpty()) {
        return;
    }
    read(); // another program open at once may have added its own
    files_.removeIf([&path](const QString& other) { return other.compare(path, kPathCase) == 0; });
    files_.prepend(path);
    if (files_.size() > kLimit) {
        files_.resize(kLimit);
    }
    changed();
}

void RecentScores::remove(const QUrl& file) {
    const QString path = pathOf(file);
    read();
    if (files_.removeIf(
            [&path](const QString& other) { return other.compare(path, kPathCase) == 0; }) > 0) {
        changed();
    }
}

void RecentScores::clear() {
    if (!files_.isEmpty()) {
        files_.clear();
        changed();
    }
}

void RecentScores::read() {
    if (remember_) {
        files_ = settingsAt(settingsFile_)->value(kKey).toStringList().mid(0, kLimit);
    }
}

void RecentScores::changed() {
    if (remember_) {
        settingsAt(settingsFile_)->setValue(kKey, files_);
    }
    emit scoresChanged();
}

} // namespace ghostnote::app
