// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_library_model.hpp"

#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include <QDir>
#include <QFile>
#include <QStandardPaths>

#include <algorithm>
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
        failed.problem = std::move(listing.error());
        failed.failed = true;
        return failed;
    }
    RigLibraryListed out;
    out.index = std::move(listing->index);
    out.opened = listing->opened;
    out.rebuilt = listing->rebuilt;
    out.problem = std::move(listing->indexProblem);
    return out;
}

std::optional<core::RigStyle> styleNamed(const QString& name) {
    return core::parseName<core::RigStyle>(utf8(name));
}

std::optional<core::RigGain> gainNamed(const QString& name) {
    return core::parseName<core::RigGain>(utf8(name));
}

} // namespace

RigLibraryModel::RigLibraryModel(QObject* parent)
    : QAbstractListModel(parent), lane_(this, [this] { emit loadingChanged(); }) {}

RigLibraryModel::~RigLibraryModel() = default;

int RigLibraryModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant RigLibraryModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const std::size_t place = shown_[static_cast<std::size_t>(index.row())];
    const core::RigLibraryEntry& entry = index_.entries[place];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return qstring(labels_[place]);
    case RigNameRole:
        return qstring(entry.name);
    case FileRole:
        return qstring(entry.file);
    case StyleRole:
        return entry.tags.style ? qstring(core::nameOf(*entry.tags.style)) : QString();
    case GainRole:
        return entry.tags.gain ? qstring(core::nameOf(*entry.tags.gain)) : QString();
    case FavouriteRole:
        return entry.favourite;
    case RecentRole:
        return static_cast<qulonglong>(entry.recent);
    case ErrorRole:
        return qstring(entry.error);
    case SizeRole:
        return static_cast<qulonglong>(entry.size);
    case ModifiedRole:
        return static_cast<qlonglong>(entry.modified);
    default:
        return {};
    }
}

QHash<int, QByteArray> RigLibraryModel::roleNames() const {
    return {{NameRole, "name"},        {RigNameRole, "rigName"}, {FileRole, "file"},
            {StyleRole, "style"},      {GainRole, "gain"},       {FavouriteRole, "favourite"},
            {RecentRole, "recent"},    {ErrorRole, "error"},     {SizeRole, "size"},
            {ModifiedRole, "modified"}};
}

QString RigLibraryModel::folder() const {
    if (!folder_.isEmpty()) {
        return folder_;
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(QStringLiteral("rigs"));
}

std::filesystem::path RigLibraryModel::folderPath() const {
    return files::pathFromUtf8(utf8(folder()));
}

void RigLibraryModel::setFolder(const QString& folder) {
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

void RigLibraryModel::setSearchText(const QString& text) {
    if (text == searchText_) {
        return;
    }
    searchText_ = text;
    filter_.text = utf8(text);
    refilter();
    emit filterChanged();
}

void RigLibraryModel::setStyle(const QString& style) {
    if (style == style_) {
        return;
    }
    style_ = style;
    filter_.style = styleNamed(style);
    refilter();
    emit filterChanged();
}

void RigLibraryModel::setGain(const QString& gain) {
    if (gain == gain_) {
        return;
    }
    gain_ = gain;
    filter_.gain = gainNamed(gain);
    refilter();
    emit filterChanged();
}

void RigLibraryModel::setFavouritesOnly(bool on) {
    if (on == filter_.favouritesOnly) {
        return;
    }
    filter_.favouritesOnly = on;
    refilter();
    emit filterChanged();
}

void RigLibraryModel::setRecentOnly(bool on) {
    if (on == filter_.recentOnly) {
        return;
    }
    filter_.recentOnly = on;
    refilter();
    emit filterChanged();
}

void RigLibraryModel::showSavedIndex() {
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

void RigLibraryModel::refresh() {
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

void RigLibraryModel::refreshNow() {
    lane_.drop();
    std::optional<core::RigLibraryIndex> known;
    if (listedOnce_) {
        known = index_;
    }
    listed(listFolder(folderPath(), known));
}

void RigLibraryModel::listed(const RigLibraryListed& result) {
    const QString problem = qstring(result.problem);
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

void RigLibraryModel::takeIndex(core::RigLibraryIndex index) {
    index_ = std::move(index);
    labels_ = core::rigLibraryLabels(index_);
    refilter();
}

void RigLibraryModel::refilter() {
    std::vector<std::size_t> shown = core::filterRigLibrary(index_, labels_, filter_);
    if (shown != shown_) {
        beginResetModel();
        shown_ = std::move(shown);
        endResetModel();
    } else if (!shown_.empty()) {
        emit dataChanged(createIndex(0, 0), createIndex(count() - 1, 0));
    }
    emit countChanged();
}

QString RigLibraryModel::fileAt(int row) const {
    if (row < 0 || row >= count()) {
        return {};
    }
    return qstring(index_.entries[shown_[static_cast<std::size_t>(row)]].file);
}

int RigLibraryModel::rowOf(const QString& file) const {
    const std::string wanted = utf8(file);
    for (std::size_t row = 0; row < shown_.size(); ++row) {
        if (index_.entries[shown_[row]].file == wanted) {
            return static_cast<int>(row);
        }
    }
    return -1;
}

void RigLibraryModel::fail(const QString& why) {
    if (why != lastError_) {
        lastError_ = why;
        emit lastErrorChanged();
    }
}

bool RigLibraryModel::afterEdit(const std::expected<void, std::string>& done) {
    ++edits_;
    labels_ = core::rigLibraryLabels(index_);
    refilter();
    fail(done ? QString() : qstring(done.error()));
    return done.has_value();
}

bool RigLibraryModel::setFavourite(const QString& file, bool favourite) {
    return afterEdit(io::setRigLibraryFavourite(folderPath(), index_, utf8(file), favourite));
}

bool RigLibraryModel::noteRecent(const QString& file) {
    return afterEdit(io::noteRigLibraryRecent(folderPath(), index_, utf8(file)));
}

bool RigLibraryModel::rename(const QString& file, const QString& name) {
    return afterEdit(io::renameRigInLibrary(folderPath(), index_, utf8(file), utf8(name)));
}

bool RigLibraryModel::setTags(const QString& file, const QString& style, const QString& gain) {
    if ((!style.isEmpty() && !styleNamed(style)) || (!gain.isEmpty() && !gainNamed(gain))) {
        fail(QStringLiteral("not a style or a gain of rigs"));
        return false;
    }
    const core::RigTags tags{.style = styleNamed(style), .gain = gainNamed(gain)};
    return afterEdit(io::setRigLibraryTags(folderPath(), index_, utf8(file), tags));
}

bool RigLibraryModel::remove(const QString& file) {
    return afterEdit(io::removeRigFromLibrary(folderPath(), index_, utf8(file)));
}

QString RigLibraryModel::saveRig(const core::Rig& rig, const core::RigTags& tags,
                                 const QString& replace) {
    const std::string replaceText = utf8(replace);
    auto saved = io::saveRigInLibrary(folderPath(), index_, rig, tags,
                                      replace.isEmpty() ? nullptr : &replaceText);
    const bool ok = saved.has_value();
    afterEdit(ok ? std::expected<void, std::string>{}
                 : std::expected<void, std::string>(std::unexpected(saved.error())));
    return ok ? qstring(*saved) : QString();
}

std::optional<core::Rig> RigLibraryModel::openRig(const QString& file, QStringList* warnings) {
    auto opened = io::openRigFromLibrary(folderPath(), index_, utf8(file));
    if (!opened) {
        fail(qstring(opened.error()));
        return std::nullopt;
    }
    fail({});
    if (warnings != nullptr) {
        warnings->clear();
        for (const std::string& warning : opened->warnings) {
            warnings->push_back(qstring(warning));
        }
    }
    return std::move(opened->rig);
}

} // namespace ghostnote::app
