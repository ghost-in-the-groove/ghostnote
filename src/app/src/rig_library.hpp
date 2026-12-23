// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's own rigs as a typed store (ADR-0441, section 4): the rig files
// of a folder with their names, tags, favourites and recents. Listing opens
// only the files that changed since the index was written, and runs on a
// worker so that a folder of many rigs never holds the interface.
#pragma once

#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/io/rig_library_io.hpp>

#include "job_lane.hpp"
#include <QObject>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {

/// What a listing of the library gave, handed from the worker to the store.
struct RigLibraryListed {
    core::RigLibraryIndex index;
    std::size_t opened = 0;
    bool rebuilt = false;
    /// What was wrong with the index, or why the folder could not be listed.
    std::string problem;
    io::RigLibraryProblem problemKind = io::RigLibraryProblem::Other;
    /// The folder could not be listed at all: `index` is the one asked from.
    bool failed = false;
};

/// The rig files of one folder, ordered by label (ASCII case ignored, then by
/// file name).
///
/// Entries hold what the index holds, so that nothing is read to show them.
/// The edits (favourite, recent, rename, tags, remove, save) write the file or
/// the index at once and update `entries()`; refresh() lists the folder again
/// off the interface's thread, starting from the index in memory, and replaces
/// `entries()` when it ends, unless an edit was made meanwhile, in which case
/// it asks again. A file that cannot be read stays in `entries()` with an
/// `error` and no tags.
class RigLibrary : public QObject {
    Q_OBJECT

public:
    struct Entry {
        QString name;    ///< what the list shows: the rig's name, told apart from others
        QString rigName; ///< the rig's name as its file holds it ("" if unreadable)
        QString file;    ///< the file's name in the folder
        QString style;   ///< "clean" ... "acoustic", or ""
        QString gain;    ///< "low", "medium", "high", or ""
        bool favourite = false;
        std::uint64_t recent = 0;  ///< 0 never chosen; larger is later
        QString error;             ///< why the file cannot be read; "" when it can
        std::uint64_t size = 0;    ///< the file's bytes
        std::int64_t modified = 0; ///< the file's date as the index keeps it

        friend bool operator==(const Entry&, const Entry&) = default;
    };

    explicit RigLibrary(QObject* parent = nullptr);
    ~RigLibrary() override;

    [[nodiscard]] QString folder() const;
    /// Sets the folder and lists it.
    void setFolder(const QString& folder);

    [[nodiscard]] const std::vector<Entry>& entries() const noexcept { return entries_; }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(entries_.size()); }
    [[nodiscard]] const Entry* find(const QString& file) const;
    [[nodiscard]] bool loading() const noexcept { return lane_.busy(); }
    [[nodiscard]] QString problem() const { return problem_; }
    [[nodiscard]] QString lastError() const { return lastError_; }
    /// The kinds of problem() and lastError(), for the window's words.
    [[nodiscard]] io::RigLibraryProblem problemKind() const { return problemKind_; }
    [[nodiscard]] io::RigLibraryProblem lastErrorKind() const { return lastErrorKind_; }
    [[nodiscard]] int lastOpened() const noexcept { return static_cast<int>(opened_); }

    /// Lists the folder on a worker; entries() changes when it ends.
    void refresh();
    /// The same, on this thread, for the command line's sake and tests.
    void refreshNow();

    /// The edits: each is true when it was done, else lastError says why.
    bool setFavourite(const QString& file, bool favourite);
    /// Marks `file` as the rig chosen last (the recents).
    bool noteRecent(const QString& file);
    bool rename(const QString& file, const QString& name);
    /// Tags `file`; "" for a tag takes it away.
    bool setTags(const QString& file, const QString& style, const QString& gain);
    bool remove(const QString& file);

    /// Saves `rig` and the files it carries as a new file of the library, or
    /// over `replace`; the file's name, or "" with lastError saying why. A
    /// built-in rig is saved this way as a copy (core::tagsOf()).
    [[nodiscard]] QString saveRig(const core::Rig& rig, const core::RigTags& tags,
                                  const QString& replace = {});
    /// The rig of `file`, with what was lost on reading it in `warnings`.
    [[nodiscard]] std::optional<core::Rig> openRig(const QString& file, QStringList* warnings);

signals:
    void folderChanged();
    void entriesChanged();
    void loadingChanged();
    void problemChanged();
    void lastErrorChanged();
    /// A listing ended and its entries are ready.
    void refreshed();

private:
    void listed(const RigLibraryListed& result);
    void takeIndex(core::RigLibraryIndex index);
    /// Shows the index the folder kept, before the first listing has looked at
    /// the files: the entries are there at once and the listing corrects them.
    void showSavedIndex();
    void rebuildEntries();
    void fail(const QString& why, io::RigLibraryProblem kind = io::RigLibraryProblem::Other);
    bool afterEdit(const std::expected<void, io::RigLibraryError>& done);
    [[nodiscard]] std::filesystem::path folderPath() const;

    QString folder_;
    core::RigLibraryIndex index_;
    std::vector<Entry> entries_;
    std::size_t opened_ = 0;
    QString problem_;
    QString lastError_;
    io::RigLibraryProblem problemKind_ = io::RigLibraryProblem::Other;
    io::RigLibraryProblem lastErrorKind_ = io::RigLibraryProblem::Other;
    // Edits made since the listing in flight was asked for.
    std::uint64_t edits_ = 0;
    // The index has been listed once: later listings start from it.
    bool listedOnce_ = false;
    JobLane<RigLibraryListed> lane_;
};

} // namespace ghostnote::app
