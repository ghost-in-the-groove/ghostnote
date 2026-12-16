// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's own rigs as a list model (ADR-0441, section 4): the rig files
// of a folder with their names, tags, favourites and recents, searched and
// filtered, for the rig browser. Listing opens only the files that changed
// since the index was written, and runs on a worker so that a folder of many
// rigs never holds the interface.
#pragma once

#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>

#include "job_lane.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {

/// What a listing of the library gave, handed from the worker to the model.
struct RigLibraryListed {
    core::RigLibraryIndex index;
    std::size_t opened = 0;
    bool rebuilt = false;
    /// What was wrong with the index, or why the folder could not be listed.
    std::string problem;
    /// The folder could not be listed at all: `index` is the one asked from.
    bool failed = false;
};

/// The rig files of one folder, one row each, in the order the filter gives:
/// by name, or the latest chosen first for the recent.
///
/// Rows hold what the index holds, so that nothing is read to show them. The
/// edits (favourite, recent, rename, tags, remove, save) write the file or the
/// index at once and change the rows; refresh() lists the folder again off the
/// interface's thread, starting from the index in memory, and replaces the
/// rows when it ends, unless an edit was made meanwhile, in which case it asks
/// again. A file that cannot be read is a row with an `error` and no tags.
class RigLibraryModel : public QAbstractListModel {
    Q_OBJECT
    /// The folder of the rig files and their index; the rigs folder of the
    /// app's data folder until set.
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    /// Words to find in a rig's name or file name.
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY filterChanged)
    /// A style (clean, crunch, lead, metal, bass, acoustic) or "" for any.
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY filterChanged)
    /// A gain (low, medium, high) or "" for any.
    Q_PROPERTY(QString gain READ gain WRITE setGain NOTIFY filterChanged)
    Q_PROPERTY(bool favouritesOnly READ favouritesOnly WRITE setFavouritesOnly NOTIFY filterChanged)
    Q_PROPERTY(bool recentOnly READ recentOnly WRITE setRecentOnly NOTIFY filterChanged)
    /// The rows shown, and the rigs of the library.
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    /// A listing runs on the worker.
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    /// What the last listing found wrong with the index or the folder; empty
    /// when nothing.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    /// What the last edit that failed said; empty after one that did not.
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    /// How many files the last listing opened (none when the index was up to date).
    Q_PROPERTY(int lastOpened READ lastOpened NOTIFY countChanged)

public:
    enum Role : int {
        NameRole = Qt::UserRole +
            1,       ///< what the list shows: the rig's name, told apart from others
        RigNameRole, ///< the rig's name as its file holds it ("" if unreadable)
        FileRole,    ///< the file's name in the folder
        StyleRole,   ///< "clean" ... "acoustic", or ""
        GainRole,    ///< "low", "medium", "high", or ""
        FavouriteRole,
        RecentRole,   ///< 0 never chosen; larger is later
        ErrorRole,    ///< why the file cannot be read; "" when it can
        SizeRole,     ///< the file's bytes
        ModifiedRole, ///< the file's date as the index keeps it
    };

    explicit RigLibraryModel(QObject* parent = nullptr);
    ~RigLibraryModel() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] QString folder() const;
    /// Sets the folder and lists it.
    void setFolder(const QString& folder);

    [[nodiscard]] QString searchText() const { return searchText_; }
    void setSearchText(const QString& text);
    [[nodiscard]] QString style() const { return style_; }
    void setStyle(const QString& style);
    [[nodiscard]] QString gain() const { return gain_; }
    void setGain(const QString& gain);
    [[nodiscard]] bool favouritesOnly() const noexcept { return filter_.favouritesOnly; }
    void setFavouritesOnly(bool on);
    [[nodiscard]] bool recentOnly() const noexcept { return filter_.recentOnly; }
    void setRecentOnly(bool on);

    [[nodiscard]] int count() const noexcept { return static_cast<int>(shown_.size()); }
    [[nodiscard]] int total() const noexcept { return static_cast<int>(index_.entries.size()); }
    [[nodiscard]] bool loading() const noexcept { return lane_.busy(); }
    [[nodiscard]] QString problem() const { return problem_; }
    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] int lastOpened() const noexcept { return static_cast<int>(opened_); }

    /// Lists the folder on a worker; the rows change when it ends.
    Q_INVOKABLE void refresh();
    /// The same, on this thread, for the command line's sake and tests.
    Q_INVOKABLE void refreshNow();

    /// The file name of the row `row` of the list shown, "" outside it.
    Q_INVOKABLE [[nodiscard]] QString fileAt(int row) const;
    /// The row shown of `file`, or -1.
    Q_INVOKABLE [[nodiscard]] int rowOf(const QString& file) const;

    /// The edits: each is true when it was done, else lastError says why.
    Q_INVOKABLE bool setFavourite(const QString& file, bool favourite);
    /// Marks `file` as the rig chosen last (the recents).
    Q_INVOKABLE bool noteRecent(const QString& file);
    Q_INVOKABLE bool rename(const QString& file, const QString& name);
    /// Tags `file`; "" for a tag takes it away.
    Q_INVOKABLE bool setTags(const QString& file, const QString& style, const QString& gain);
    Q_INVOKABLE bool remove(const QString& file);

    /// Saves `rig` and the files it carries as a new file of the library, or
    /// over `replace`; the file's name, or "" with lastError saying why. A
    /// built-in rig is saved this way as a copy (core::tagsOf()).
    [[nodiscard]] QString saveRig(const core::Rig& rig, const core::RigTags& tags,
                                  const QString& replace = {});
    /// The rig of `file`, with what was lost on reading it in `warnings`.
    [[nodiscard]] std::optional<core::Rig> openRig(const QString& file, QStringList* warnings);

signals:
    void folderChanged();
    void filterChanged();
    void countChanged();
    void loadingChanged();
    void problemChanged();
    void lastErrorChanged();
    /// A listing ended and its rows are shown.
    void refreshed();

private:
    void listed(const RigLibraryListed& result);
    void takeIndex(core::RigLibraryIndex index);
    /// Shows the index the folder kept, before the first listing has looked at
    /// the files: the rows are there at once and the listing corrects them.
    void showSavedIndex();
    void refilter();
    void fail(const QString& why);
    bool afterEdit(const std::expected<void, std::string>& done);
    [[nodiscard]] std::filesystem::path folderPath() const;

    QString folder_;
    QString searchText_;
    QString style_;
    QString gain_;
    core::RigLibraryFilter filter_;
    core::RigLibraryIndex index_;
    std::vector<std::string> labels_;
    std::vector<std::size_t> shown_;
    std::size_t opened_ = 0;
    QString problem_;
    QString lastError_;
    // Edits made since the listing in flight was asked for.
    std::uint64_t edits_ = 0;
    // The index has been listed once: later listings start from it.
    bool listedOnce_ = false;
    JobLane<RigLibraryListed> lane_;
};

} // namespace ghostnote::app
