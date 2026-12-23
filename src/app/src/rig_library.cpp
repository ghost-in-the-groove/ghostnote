// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_library.hpp"

#include <ghostnote/core/ascii.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "failure_text.hpp"
#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include <algorithm>
#include <numeric>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

std::string utf8(const QString& text) {
    return text.toUtf8().toStdString();
}

QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

RigLibraryListed listFolder(const std::filesystem::path& folder,
                            const std::optional<core::RigLibraryIndex>& known) {
    auto listing = io::listRigLibrary(folder, {}, known ? &*known : nullptr);
    if (!listing) {
        RigLibraryListed failed;
        failed.problemKind = listing.error().problem;
        failed.problem = std::move(listing.error().message);
        failed.failed = true;
        return failed;
    }
    RigLibraryListed out;
    out.index = std::move(listing->index);
    out.opened = listing->opened;
    out.rebuilt = listing->rebuilt;
    out.problem = std::move(listing->indexProblem);
    out.problemKind = listing->indexProblemKind;
    return out;
}

std::optional<core::RigStyle> styleNamed(const QString& name) {
    return core::parseName<core::RigStyle>(utf8(name));
}

std::optional<core::RigGain> gainNamed(const QString& name) {
    return core::parseName<core::RigGain>(utf8(name));
}

} // namespace

RigLibrary::RigLibrary(QObject* parent)
    : QObject(parent), lane_(this, [this] { emit loadingChanged(); }) {}

RigLibrary::~RigLibrary() = default;

QString RigLibrary::folder() const {
    if (!folder_.isEmpty()) {
        return folder_;
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("rigs"));
}

std::filesystem::path RigLibrary::folderPath() const {
    return files::pathFromUtf8(utf8(folder()));
}

void RigLibrary::setFolder(const QString& folder) {
    if (folder == folder_) {
        return;
    }
    folder_ = folder;
    // Another folder is another library: nothing of the last one carries over.
    listedOnce_ = false;
    ++edits_;
    takeIndex({});
    emit folderChanged();
    refresh();
}

const RigLibrary::Entry* RigLibrary::find(const QString& file) const {
    const auto it = std::ranges::find(entries_, file, &Entry::file);
    return it == entries_.end() ? nullptr : &*it;
}

void RigLibrary::showSavedIndex() {
    constexpr qint64 kLargest = 16LL << 20;
    QFile file(QDir(folder()).filePath(QString::fromUtf8(
        io::kRigIndexFile.data(), static_cast<qsizetype>(io::kRigIndexFile.size()))));
    if (!file.exists() || file.size() > kLargest || !file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray bytes = file.readAll();
    auto parsed = io::parseRigLibraryIndex(
        std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    if (parsed && !parsed->entries.empty()) {
        takeIndex(std::move(*parsed));
    }
}

void RigLibrary::refresh() {
    if (!listedOnce_ && index_.entries.empty()) {
        showSavedIndex();
    }
    const std::filesystem::path path = folderPath();
    std::optional<core::RigLibraryIndex> known;
    if (listedOnce_) {
        known = index_;
    }
    const std::uint64_t asked = edits_;
    lane_.request([path, known = std::move(known)] { return listFolder(path, known); },
                  [this, asked](const RigLibraryListed& result) {
                      if (asked != edits_) {
                          refresh(); // an edit came meanwhile: list again over it
                          return;
                      }
                      listed(result);
                  });
}

void RigLibrary::refreshNow() {
    lane_.drop();
    std::optional<core::RigLibraryIndex> known;
    if (listedOnce_) {
        known = index_;
    }
    listed(listFolder(folderPath(), known));
}

void RigLibrary::listed(const RigLibraryListed& result) {
    const QString problem = qstring(result.problem);
    problemKind_ = result.problemKind;
    if (problem != problem_) {
        problem_ = problem;
        emit problemChanged();
    }
    if (!result.failed) {
        listedOnce_ = true;
        opened_ = result.opened;
        takeIndex(result.index);
    }
    emit refreshed();
}

void RigLibrary::takeIndex(core::RigLibraryIndex index) {
    index_ = std::move(index);
    rebuildEntries();
}

void RigLibrary::rebuildEntries() {
    const std::vector<std::string> labels = core::rigLibraryLabels(index_);
    std::vector<std::size_t> order(index_.entries.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    // Index entries are already ordered by core::rigFileBefore(file), so
    // stable_sort by ASCII-lowercased label preserves that tie-breaker.
    std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) {
        const std::string_view la = labels[a];
        const std::string_view lb = labels[b];
        const std::size_t n = std::min(la.size(), lb.size());
        for (std::size_t i = 0; i < n; ++i) {
            const char ca = core::asciiLower(la[i]);
            const char cb = core::asciiLower(lb[i]);
            if (ca != cb) {
                return static_cast<unsigned char>(ca) < static_cast<unsigned char>(cb);
            }
        }
        return la.size() < lb.size();
    });
    std::vector<Entry> next;
    next.reserve(index_.entries.size());
    for (const std::size_t at : order) {
        const core::RigLibraryEntry& src = index_.entries[at];
        Entry entry;
        entry.name = qstring(labels[at]);
        entry.rigName = qstring(src.name);
        entry.file = qstring(src.file);
        entry.style = src.tags.style ? qstring(core::nameOf(*src.tags.style)) : QString();
        entry.gain = src.tags.gain ? qstring(core::nameOf(*src.tags.gain)) : QString();
        entry.favourite = src.favourite;
        entry.recent = src.recent;
        entry.error = qstring(src.error);
        entry.size = src.size;
        entry.modified = src.modified;
        next.push_back(std::move(entry));
    }
    if (next != entries_) {
        entries_ = std::move(next);
        emit entriesChanged();
    }
}

void RigLibrary::fail(const QString& why, io::RigLibraryProblem kind) {
    lastErrorKind_ = kind;
    if (why != lastError_) {
        lastError_ = why;
        emit lastErrorChanged();
    }
}

bool RigLibrary::afterEdit(const std::expected<void, io::RigLibraryError>& done) {
    ++edits_;
    rebuildEntries();
    if (done) {
        fail({});
    } else {
        fail(qstring(done.error().message), done.error().problem);
    }
    return done.has_value();
}

bool RigLibrary::setFavourite(const QString& file, bool favourite) {
    return afterEdit(io::setRigLibraryFavourite(folderPath(), index_, utf8(file), favourite));
}

bool RigLibrary::noteRecent(const QString& file) {
    return afterEdit(io::noteRigLibraryRecent(folderPath(), index_, utf8(file)));
}

bool RigLibrary::rename(const QString& file, const QString& name) {
    return afterEdit(io::renameRigInLibrary(folderPath(), index_, utf8(file), utf8(name)));
}

bool RigLibrary::setTags(const QString& file, const QString& style, const QString& gain) {
    if ((!style.isEmpty() && !styleNamed(style)) || (!gain.isEmpty() && !gainNamed(gain))) {
        fail(QStringLiteral("not a style or a gain of rigs"), io::RigLibraryProblem::BadTag);
        return false;
    }
    const core::RigTags tags{.style = styleNamed(style), .gain = gainNamed(gain)};
    return afterEdit(io::setRigLibraryTags(folderPath(), index_, utf8(file), tags));
}

bool RigLibrary::remove(const QString& file) {
    return afterEdit(io::removeRigFromLibrary(folderPath(), index_, utf8(file)));
}

QString RigLibrary::saveRig(const core::Rig& rig, const core::RigTags& tags,
                            const QString& replace) {
    const std::string replaceText = utf8(replace);
    auto saved = io::saveRigInLibrary(folderPath(), index_, rig, tags,
                                      replace.isEmpty() ? nullptr : &replaceText);
    const bool ok = saved.has_value();
    afterEdit(ok ? std::expected<void, io::RigLibraryError>{}
                 : std::expected<void, io::RigLibraryError>(std::unexpected(saved.error())));
    return ok ? qstring(*saved) : QString();
}

std::optional<core::Rig> RigLibrary::openRig(const QString& file, QStringList* warnings) {
    auto opened = io::openRigFromLibrary(folderPath(), index_, utf8(file));
    if (!opened) {
        fail(qstring(opened.error().message), opened.error().problem);
        return std::nullopt;
    }
    fail({});
    if (warnings != nullptr) {
        *warnings = lossTexts(opened->warnings);
    }
    return std::move(opened->rig);
}

} // namespace ghostnote::app
