// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recovery_store.hpp"

#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QUuid>

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <set>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace ghostnote::app {

namespace {

constexpr char kSongExtension[] = "ghost";  // the song
constexpr char kSourceExtension[] = "json"; // where it came from
constexpr char kLockExtension[] = "lock";   // held by the run that writes it
// Added to the files a write prepares before renaming them into place.
constexpr char kPreparing[] = ".part";
constexpr char kPreviousSong[] = "previous.ghost";
constexpr char kPreviousSource[] = "previous.json";

// Only names written by recovery belong to it, even in a user-selected folder.
constexpr std::array kCopyExtensions{
    kSongExtension, kSourceExtension, kPreviousSong,       kPreviousSource,
    "ghost.part",   "json.part",      "ghost.part.saving", "ghost.saving",
};

bool isCopyExtension(const QString& extension) {
    return std::ranges::any_of(kCopyExtensions, [&extension](const char* owned) {
        return extension == QLatin1StringView(owned);
    });
}

QJsonObject readSource(const QString& file) {
    QFile source(file);
    if (!source.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QJsonDocument::fromJson(source.readAll()).object();
}

std::filesystem::path pathFrom(const QString& file) {
    return {file.toStdU16String()};
}

bool renameOver(const QString& from, const QString& to) {
    std::error_code error;
    std::filesystem::rename(pathFrom(from), pathFrom(to), error);
    return !error;
}

#if defined(_WIN32)
bool syncFile(const QString& file) {
    const auto path = pathFrom(file);
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool synced = FlushFileBuffers(handle) != 0;
    CloseHandle(handle);
    return synced;
}
#else
bool syncPath(const QString& path, int flags) {
    const int file = ::open(pathFrom(path).c_str(), flags | O_CLOEXEC);
    if (file < 0) {
        return false;
    }
#if defined(__APPLE__)
    if ((flags & O_DIRECTORY) == 0 && ::fcntl(file, F_FULLFSYNC) == 0) {
        ::close(file);
        return true;
    }
#endif
    int result = 0;
    do {
        result = ::fsync(file);
    } while (result < 0 && errno == EINTR);
    ::close(file);
    return result == 0;
}

bool syncFile(const QString& file) {
    return syncPath(file, O_RDWR);
}
#endif

QByteArray encodeSource(const QUrl& source, const QString& title) {
    const QJsonObject about{{QStringLiteral("source"), source.toString(QUrl::FullyEncoded)},
                            {QStringLiteral("title"), title}};
    return QJsonDocument(about).toJson(QJsonDocument::Compact);
}

// Writes the description to a preparation file and syncs it before rename.
// Keeps the prepare-and-rename split outside RecoveryStore::mutex_ (ADR-0106)
// instead of calling io::detail::writeFileAtomically directly, so remove() on
// the interface thread never waits for the disk and the previous generation
// stays intact across both renames.
bool prepareSource(const QString& prepared, const QByteArray& json) {
    QFile file(prepared);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const bool written = file.write(json) == json.size() && file.flush();
    file.close();
    if (!written || file.error() != QFile::NoError || !syncFile(prepared)) {
        QFile::remove(prepared);
        return false;
    }
    return true;
}

// The temporary names were already durable. The second rename needs a
// durability barrier of its own, on the worker and outside the name lock.
bool syncPublication(const QString& folder, const QString& source, const QString& song = {},
                     const QString& newFolderParent = {}) {
#if defined(_WIN32)
    static_cast<void>(folder);
    static_cast<void>(newFolderParent);
    return (source.isEmpty() || syncFile(source)) && (song.isEmpty() || syncFile(song));
#else
    static_cast<void>(source);
    static_cast<void>(song);
    if (!syncPath(folder, O_RDONLY | O_DIRECTORY)) {
        return false;
    }
    if (newFolderParent.isEmpty()) {
        return true;
    }
    QString parent = QFileInfo(QDir(folder).absolutePath()).absolutePath();
    for (;;) {
        if (!syncPath(parent, O_RDONLY | O_DIRECTORY)) {
            return false;
        }
        if (parent == newFolderParent) {
            return true;
        }
        const QString next = QFileInfo(parent).absolutePath();
        if (next == parent) {
            return false;
        }
        parent = next;
    }
#endif
}

} // namespace

RecoveryStore::RecoveryStore(QString folder)
    : folder_(std::move(folder)), id_(QUuid::createUuid().toString(QUuid::WithoutBraces)) {}

RecoveryStore::~RecoveryStore() = default;

QString RecoveryStore::pathOf(const QString& id, const char* extension) const {
    return QDir(folder_).filePath(id + QLatin1Char('.') + QLatin1StringView(extension));
}

std::uint64_t RecoveryStore::removals() const {
    const std::scoped_lock guard(mutex_);
    return removals_;
}

std::chrono::milliseconds RecoveryStore::lastWriteDuration() const noexcept {
    return std::chrono::milliseconds{lastWriteDurationMs_.load(std::memory_order_relaxed)};
}

bool RecoveryStore::write(const core::Song& song, const QUrl& source, const QString& title,
                          std::uint64_t removals) {
    const std::scoped_lock writing(writing_);
    const QByteArray sourceJson = encodeSource(source, title);
    bool sourceUnchanged = false;
    {
        const std::scoped_lock guard(mutex_);
        if (removals != removals_) {
            return false;
        }
        // The lock comes first: a copy on the disk without it is a left one.
        if (!lock_) {
#if !defined(_WIN32)
            if (!QDir(folder_).exists()) {
                // Commit names of directories created for the first copy as
                // well as the copy's own name.
                newFolderParent_ = QFileInfo(QDir(folder_).absolutePath()).absolutePath();
                while (!QDir(newFolderParent_).exists()) {
                    newFolderParent_ = QFileInfo(newFolderParent_).absolutePath();
                }
            }
#endif
            if (!QDir().mkpath(folder_)) {
                return false;
            }
            auto lock = std::make_unique<QLockFile>(pathOf(id_, kLockExtension));
            lock->setStaleLockTime(0); // stale only once its run is gone, however long it runs
            if (!lock->tryLock(0)) {
                return false;
            }
            lock_ = std::move(lock);
        }
        sourceUnchanged = !lastSourceJson_.isEmpty() && lastSourceJson_ == sourceJson;
    }
    const auto started = std::chrono::steady_clock::now();
    const auto recordDuration = [this, started] {
        const auto elapsed = std::chrono::steady_clock::now() - started;
        lastWriteDurationMs_.store(std::chrono::ceil<std::chrono::milliseconds>(elapsed).count(),
                                   std::memory_order_relaxed);
    };

    // Prepared beside the copy, without the mutex, so that a removal on the
    // interface thread never waits for the disk; then renamed into place.
    const QString songFile = pathOf(id_, kSongExtension);
    const QString sourceFile = pathOf(id_, kSourceExtension);
    const QString songPrepared = songFile + QLatin1StringView(kPreparing);
    const QString sourcePrepared = sourceFile + QLatin1StringView(kPreparing);
    const QString previousSong = pathOf(id_, kPreviousSong);
    const QString previousSource = pathOf(id_, kPreviousSource);
    if (sourceUnchanged) {
        sourceUnchanged = QFileInfo(sourceFile).isFile();
    }
    bool prepared = false;
    try {
        io::saveNative(song, pathFrom(songPrepared));
        prepared = sourceUnchanged || prepareSource(sourcePrepared, sourceJson);
    } catch (const std::exception&) {
        prepared = false;
    }

    bool published = false;
    if (prepared) {
        const auto preserve = [](const QString& file, const QString& previous) {
            const QFileInfo original(file);
            return !original.exists() || (original.isFile() && (QFileInfo::exists(previous) ||
                                                                renameOver(file, previous)));
        };
        const std::scoped_lock guard(mutex_);
        // The last acknowledged generation stays recoverable through the
        // change of names, including if this process stops between renames.
        if (removals == removals_) {
            if (!sourceUnchanged) {
                lastSourceJson_.clear();
            }
            published = (sourceUnchanged || preserve(sourceFile, previousSource)) &&
                        preserve(songFile, previousSong) && renameOver(songPrepared, songFile) &&
                        (sourceUnchanged || renameOver(sourcePrepared, sourceFile));
        }
    }
    bool ok = false;
    const QString syncedSource = sourceUnchanged ? QString() : sourceFile;
    if (published && syncPublication(folder_, syncedSource, songFile, newFolderParent_)) {
        const std::scoped_lock guard(mutex_);
        if (removals == removals_) {
            QFile::remove(previousSong);
            QFile::remove(previousSource);
            newFolderParent_.clear();
            lastSourceJson_ = sourceJson;
            ok = true;
        }
    }
    if (!ok) {
        QFile::remove(songPrepared);
        if (!sourceUnchanged) {
            QFile::remove(sourcePrepared);
        }
    }
    recordDuration();
    return ok;
}

bool RecoveryStore::updateSource(const QUrl& source, const QString& title, std::uint64_t removals) {
    const std::scoped_lock writing(writing_);
    const QByteArray sourceJson = encodeSource(source, title);
    const QString file = pathOf(id_, kSourceExtension);
    bool sourceUnchanged = false;
    {
        const std::scoped_lock guard(mutex_);
        if (removals != removals_) {
            return false;
        }
        sourceUnchanged = !lastSourceJson_.isEmpty() && lastSourceJson_ == sourceJson;
    }
    if (sourceUnchanged && QFileInfo(copyFile()).isFile() && QFileInfo(file).isFile()) {
        const std::scoped_lock guard(mutex_);
        return removals == removals_ && lastSourceJson_ == sourceJson;
    }
    const QString prepared = file + QLatin1StringView(kPreparing);
    if (!prepareSource(prepared, sourceJson)) {
        return false;
    }
    bool published = false;
    {
        const std::scoped_lock guard(mutex_);
        if (removals == removals_ && QFileInfo::exists(copyFile())) {
            lastSourceJson_.clear();
            published = renameOver(prepared, file);
        }
    }
    if (!published) {
        QFile::remove(prepared);
        return false;
    }
    if (syncPublication(folder_, file)) {
        const std::scoped_lock guard(mutex_);
        if (removals == removals_) {
            lastSourceJson_ = sourceJson;
            return true;
        }
    }
    return false;
}

void RecoveryStore::remove() {
    const std::scoped_lock guard(mutex_);
    ++removals_;
    lastSourceJson_.clear();
    QFile::remove(pathOf(id_, kSongExtension));
    QFile::remove(pathOf(id_, kSourceExtension));
    QFile::remove(pathOf(id_, kPreviousSong));
    QFile::remove(pathOf(id_, kPreviousSource));
}

bool RecoveryStore::hasCopy() const {
    return QFileInfo::exists(copyFile()) || QFileInfo::exists(pathOf(id_, kPreviousSong));
}

QString RecoveryStore::copyFile() const {
    return pathOf(id_, kSongExtension);
}

void RecoveryStore::removeFilesOf(const QString& id) const {
    for (const char* extension : kCopyExtensions) {
        QFile::remove(pathOf(id, extension));
    }
}

std::vector<RecoveryStore::Copy> RecoveryStore::left() {
    const std::scoped_lock guard(mutex_);
    std::set<QString> ids;
    for (const QFileInfo& file : QDir(folder_).entryInfoList(QDir::Files)) {
        const QString extension = file.completeSuffix();
        if (extension != QLatin1StringView(kLockExtension) && !isCopyExtension(extension)) {
            continue;
        }
        const QString id = file.baseName();
        if (!QUuid::fromString(id).isNull()) {
            ids.insert(id);
        }
    }
    std::vector<Copy> copies;
    for (const QString& id : ids) {
        if (id == id_) {
            continue;
        }
        std::unique_ptr<QLockFile> lock;
        if (!taken_.contains(id)) {
            lock = std::make_unique<QLockFile>(pathOf(id, kLockExtension));
            lock->setStaleLockTime(0);
            if (!lock->tryLock(0)) {
                continue; // its run still goes on
            }
        }
        if (auto copy = copyOf(id)) {
            if (lock) {
                taken_.emplace(id, std::move(lock));
            }
            copies.push_back(std::move(*copy));
        } else if (lock) {
            // A run that ended before writing a recoverable generation.
            removeFilesOf(id);
        }
    }
    std::ranges::sort(copies, [](const Copy& a, const Copy& b) {
        return a.written != b.written ? a.written > b.written : a.file < b.file;
    });
    return copies;
}

std::optional<RecoveryStore::Copy> RecoveryStore::copyOf(const QString& id) const {
    QFileInfo file(pathOf(id, kSongExtension));
    const QFileInfo last(pathOf(id, kPreviousSong));
    const bool previous =
        last.isFile() && (!file.isFile() || !QFileInfo::exists(pathOf(id, kSourceExtension)));
    if (previous) {
        file = last;
    }
    if (!file.isFile()) {
        return std::nullopt;
    }
    QJsonObject about = readSource(pathOf(id, previous ? kPreviousSource : kSourceExtension));
    if (about.isEmpty()) {
        about = readSource(pathOf(id, previous ? kSourceExtension : kPreviousSource));
    }
    return Copy{.file = file.absoluteFilePath(),
                .source = QUrl(about.value(QStringLiteral("source")).toString()),
                .title = about.value(QStringLiteral("title")).toString(),
                .written = file.lastModified()};
}

bool RecoveryStore::discard(const QString& file) {
    const std::scoped_lock guard(mutex_);
    const auto taken = takenCopy(file);
    if (taken == taken_.end()) {
        return false;
    }
    for (const char* extension : {kPreviousSong, kSongExtension}) {
        const QString copy = pathOf(taken->first, extension);
        if (QFileInfo::exists(copy) && !QFile::remove(copy)) {
            return false;
        }
    }
    removeFilesOf(taken->first);
    taken_.erase(taken); // and with it the lock file
    return true;
}

bool RecoveryStore::release(const QString& file) {
    const std::scoped_lock guard(mutex_);
    const auto taken = takenCopy(file);
    if (taken == taken_.end()) {
        return false;
    }
    taken_.erase(taken); // the lock file goes, the copy stays
    return true;
}

bool RecoveryStore::transfer(const QString& file, RecoveryStore& to) {
    if (&to == this) {
        const std::scoped_lock guard(mutex_);
        return takenCopy(file) != taken_.end();
    }
    if (folder_ != to.folder_) {
        return false;
    }
    const std::scoped_lock guard(mutex_, to.mutex_);
    const auto claim = takenCopy(file);
    if (claim == taken_.end() || to.taken_.contains(claim->first)) {
        return false;
    }
    to.taken_.insert(taken_.extract(claim));
    return true;
}

RecoveryStore::Taken::iterator RecoveryStore::takenCopy(const QString& file) {
    const QFileInfo info(file);
    const QString id = info.baseName();
    const auto taken = taken_.find(id);
    const QString absolute = info.absoluteFilePath();
    if (taken == taken_.end() ||
        (absolute != QFileInfo(pathOf(id, kSongExtension)).absoluteFilePath() &&
         absolute != QFileInfo(pathOf(id, kPreviousSong)).absoluteFilePath())) {
        return taken_.end();
    }
    return taken;
}

} // namespace ghostnote::app
