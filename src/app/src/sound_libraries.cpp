// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sound_libraries.hpp"

#include <ghostnote/audio/library_scan.hpp>

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace ghostnote::app {
namespace {
const auto kFolders = QStringLiteral("Sound/libraryFolders");
constexpr int kMaxFolders = 32;
} // namespace

SoundLibraries::SoundLibraries(QObject* parent)
    : QObject(parent), lane_(this, [this] { emit busyChanged(); }) {}

SoundLibraries::~SoundLibraries() {
    if (stop_) {
        stop_->store(true, std::memory_order_relaxed);
    }
}

void SoundLibraries::openLibrary(bool remember) {
    remember_ = remember;
    if (remember_) {
        folders_ = QSettings().value(kFolders).toStringList().mid(0, kMaxFolders);
        emit foldersChanged();
    }
    rescan();
}

void SoundLibraries::addFolder(const QUrl& folder) {
    const auto path = QDir::cleanPath(folder.toLocalFile());
    if (!folder.isLocalFile() || !folder.host().isEmpty() || !QDir::isAbsolutePath(path) ||
        path.startsWith(QStringLiteral("//")) || folders_.contains(path) ||
        folders_.size() >= kMaxFolders) {
        return;
    }
    folders_.append(path);
    saveFolders();
}

void SoundLibraries::forgetFolder(const QString& folder) {
    if (folders_.removeAll(folder) > 0) {
        saveFolders();
    }
}

void SoundLibraries::saveFolders() {
    if (remember_) {
        QSettings().setValue(kFolders, folders_);
    }
    emit foldersChanged();
    rescan();
}

void SoundLibraries::rescan() {
    if (stop_) {
        stop_->store(true, std::memory_order_relaxed);
    }
    stop_ = std::make_shared<std::atomic<bool>>(false);
    lane_.request(
        [folders = folders_, token = stop_] {
            auto roots = audio::libraryRoots();
            for (const auto& folder : folders) {
                roots.push_back(QFileInfo(folder).filesystemFilePath());
            }
            const auto scan = audio::scanLibraries(roots, token.get());
            Result result;
            result.partial = scan.truncated || scan.unavailable != 0;
            result.entries.reserve(static_cast<qsizetype>(scan.entries.size()));
            for (const auto& entry : scan.entries) {
                if (token->load(std::memory_order_relaxed)) {
                    break;
                }
                const QFileInfo file(entry.path);
                result.entries.append(QVariantMap{
                    {QStringLiteral("path"), QDir::fromNativeSeparators(file.filePath())},
                    {QStringLiteral("name"), file.fileName()},
                    {QStringLiteral("version"), QString::fromStdString(entry.version)},
                    {QStringLiteral("format"),
                     QString::fromLatin1(entry.format.data(),
                                         static_cast<qsizetype>(entry.format.size()))}});
            }
            return result;
        },
        [this](const Result& result) {
            result_ = result;
            emit resultsChanged();
        },
        [this](std::exception_ptr) {
            result_ = Result{.entries = {}, .partial = true};
            emit resultsChanged();
        });
}

} // namespace ghostnote::app
