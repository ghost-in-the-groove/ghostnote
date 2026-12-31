// SPDX-License-Identifier: AGPL-3.0-or-later
#include "included_sound.hpp"

#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace ghostnote::app {

QString includedSoundFont(const QString& appDir) {
    const QStringList folders{QStringLiteral("../share/ghostnote/soundfonts"),
                              QStringLiteral("../Resources/soundfonts")};
    for (const QString& folder : folders) {
        const QDir dir(QDir(appDir).filePath(folder));
        const QStringList fonts = dir.entryList({QStringLiteral("*.sf2"), QStringLiteral("*.sf3")},
                                                QDir::Files, QDir::Name | QDir::IgnoreCase);
        if (!fonts.isEmpty()) {
            return QDir::cleanPath(dir.absoluteFilePath(fonts.front()));
        }
    }
    return {};
}

QString includedGuitarSfz(const QString& appDir) {
    const QStringList folders{QStringLiteral("../share/ghostnote/sfz"),
                              QStringLiteral("../Resources/sfz")};
    for (const QString& folder : folders) {
        const QDir dir(QDir(appDir).filePath(folder));
        const QStringList instruments =
            dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString& instrument : instruments) {
            const QDir files(dir.filePath(instrument));
            const QStringList sfz = files.entryList({QStringLiteral("*.sfz")}, QDir::Files,
                                                    QDir::Name | QDir::IgnoreCase);
            if (!sfz.isEmpty()) {
                return QDir::cleanPath(files.absoluteFilePath(sfz.front()));
            }
        }
    }
    return {};
}

QString startingSoundFont(const std::optional<QString>& saved, const QString& included) {
    if (!saved) {
        return included; // never chosen
    }
    if (saved->isEmpty()) {
        return {}; // the built-in synthesizer, chosen
    }
    return QFileInfo::exists(*saved) ? *saved : included;
}

QString includedCaptures(const QString& appDir) {
    for (const QString& folder :
         {QStringLiteral("captures"), QStringLiteral("../../../captures")}) {
        const QDir dir(QDir(appDir).filePath(folder));
        if (dir.exists()) {
            return QDir::cleanPath(dir.absolutePath());
        }
    }
    return {};
}

} // namespace ghostnote::app
