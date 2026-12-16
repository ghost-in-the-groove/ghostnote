// SPDX-License-Identifier: AGPL-3.0-or-later
// The list of the rig browser (ADR-0441, section 4): the rigs that come with
// the program, then the player's own, one list, searched and filtered by style,
// gain, cost, favourites and recents. It joins what the library model lists
// and what the program carries, works out each rig's cost from this machine's
// timings, and knows nothing of a window.
#pragma once

#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/rig.hpp>

#include "job_lane.hpp"
#include "rig_library_model.hpp"
#include <QAbstractListModel>
#include <QHash>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::app {

/// The cost of a rig as the list says it: the share of one core it takes, when
/// every block that costs enough to be timed has been, and how that reads.
struct RigCostReading {
    /// The sum of the shares, valid when `timed`.
    double share = 0.0;
    /// Every block that has a cost was timed on this machine.
    bool timed = false;
    /// Nothing is known yet: the rig of a file is still being read.
    bool pending = true;
};

/// The keys of the blocks of a file's rig that cost enough to be timed
/// (audio::costKey()), at the rate they were made for; `readable` is false for a
/// file that would not open.
struct RigFileKeys {
    std::vector<std::string> keys;
    bool readable = true;
};

/// Light under 2 % of a core, medium to 5 %, heavy above; "untimed" for a rig
/// with a block this machine has not timed (never guessed), "pending" while a
/// file's rig is read, "" for none.
[[nodiscard]] QString costClassOf(const RigCostReading& reading);

/// One list of the rigs of the program and the player's, filtered. Rows hold what
/// the library's index holds, so that nothing is read to show them. A player's
/// rig costs the sum of its blocks' timings, found by the keys of the blocks that
/// cost enough to be timed: the keys of each file are kept in the library's
/// folder (cost_keys.json) while its size and date stay, so that a file is opened
/// to cost it only once, on a worker, and the costs come back at once after a new
/// timing or on the next opening. A row shows "pending" until its keys are known.
class RigBrowserList : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY filterChanged)
    /// A style (clean, crunch, lead, metal, bass, acoustic) or "" for any.
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY filterChanged)
    /// A gain (low, medium, high) or "" for any.
    Q_PROPERTY(QString gain READ gain WRITE setGain NOTIFY filterChanged)
    /// A cost class (light, medium, heavy) or "" for any.
    Q_PROPERTY(QString cost READ cost WRITE setCost NOTIFY filterChanged)
    Q_PROPERTY(bool favouritesOnly READ favouritesOnly WRITE setFavouritesOnly NOTIFY filterChanged)
    Q_PROPERTY(bool recentOnly READ recentOnly WRITE setRecentOnly NOTIFY filterChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    /// The chips: each a map of `value` and `title`.
    Q_PROPERTY(QVariantList styles READ styles CONSTANT)
    Q_PROPERTY(QVariantList gains READ gains CONSTANT)
    Q_PROPERTY(QVariantList costs READ costs CONSTANT)

public:
    enum Role : int {
        NameRole = Qt::UserRole + 1, ///< what the list shows
        KeyRole,                     ///< "builtin:crunch" or "file:Name.ghostrig"
        BuiltinRole,                 ///< a rig that comes with the program
        FileRole,                    ///< the library file, "" for a built-in
        StyleRole,                   ///< "clean" ... "acoustic" or ""
        GainRole,                    ///< "low", "medium", "high" or ""
        TagsRole,                    ///< the tags as the row writes them
        DescriptionRole,             ///< a built-in's line on how it sounds
        FavouriteRole,
        RecentRole,
        ProblemRole,   ///< why the file cannot be read, translated; "" when it can
        CostClassRole, ///< "light", "medium", "heavy", "untimed", "pending" or ""
        CostShareRole, ///< the share of a core, -1 when not timed
        CostTextRole,  ///< the cost as the row writes it
        SpeechRole,    ///< the row as a screen reader reads it
    };

    explicit RigBrowserList(QObject* parent = nullptr);
    ~RigBrowserList() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    /// The library whose rigs follow the program's; it must outlive the list and
    /// should have no filter of its own.
    void setLibrary(RigLibraryModel* library);
    [[nodiscard]] RigLibraryModel* library() const noexcept { return library_; }
    /// The timings costs are worked out from, at `rate`; none means no block is
    /// timed. Rigs are costed again.
    void setCosts(std::shared_ptr<const audio::CostStore> store, double rate = 48000.0);

    [[nodiscard]] QString searchText() const { return searchText_; }
    void setSearchText(const QString& text);
    [[nodiscard]] QString style() const { return style_; }
    void setStyle(const QString& style);
    [[nodiscard]] QString gain() const { return gain_; }
    void setGain(const QString& gain);
    [[nodiscard]] QString cost() const { return cost_; }
    void setCost(const QString& cost);
    [[nodiscard]] bool favouritesOnly() const noexcept { return favouritesOnly_; }
    void setFavouritesOnly(bool on);
    [[nodiscard]] bool recentOnly() const noexcept { return recentOnly_; }
    void setRecentOnly(bool on);

    [[nodiscard]] int count() const noexcept { return static_cast<int>(shown_.size()); }
    [[nodiscard]] int total() const noexcept { return static_cast<int>(all_.size()); }
    [[nodiscard]] static QVariantList styles();
    [[nodiscard]] static QVariantList gains();
    [[nodiscard]] static QVariantList costs();

    /// The key of row `row` ("" outside), and the row of `key` or -1.
    Q_INVOKABLE [[nodiscard]] QString keyAt(int row) const;
    Q_INVOKABLE [[nodiscard]] int rowOf(const QString& key) const;
    Q_INVOKABLE [[nodiscard]] bool builtinAt(int row) const;
    Q_INVOKABLE [[nodiscard]] QString fileAt(int row) const;
    /// Whether row `row` can be chosen (a built-in, or a file that reads).
    Q_INVOKABLE [[nodiscard]] bool usableAt(int row) const;
    /// The rig of row `row` with its tags, as it is to be heard or chosen: a
    /// copy of the program's, or the file opened (its warnings in `warnings`).
    /// None, with the library's lastError, when the file cannot be opened.
    [[nodiscard]] std::optional<core::Rig> rigAt(int row, QStringList* warnings = nullptr);
    /// The cost the list gives row `row`.
    [[nodiscard]] RigCostReading costAt(int row) const;

    /// Whether the worker that costs files runs.
    [[nodiscard]] bool costing() const noexcept { return lane_.busy(); }
    /// How many files the costs' worker has opened since the list was made.
    [[nodiscard]] int filesCosted() const noexcept { return filesCosted_; }

signals:
    void filterChanged();
    void countChanged();
    /// The costs of some rows were worked out.
    void costsChanged();

private:
    struct Entry {
        bool builtin = false;
        std::size_t builtinPlace = 0;
        QString key;
        QString label;
        QString file;
        QString description;
        QString style;
        QString gain;
        bool favourite = false;
        std::uint64_t recent = 0;
        QString problem;
        std::uint64_t size = 0;
        std::int64_t modified = 0;
        RigCostReading cost;
    };

    /// What the worker made of the files it costed: the file's key and its keys.
    struct Costed {
        std::vector<std::pair<QString, RigFileKeys>> rigs;
        int opened = 0;
    };

    void rebuild();
    void refilter();
    void costBuiltins();
    void costFiles();
    /// Gives every file row the cost its keys and the timings say.
    void applyFileCosts();
    /// Takes what the folder kept of the keys (cost_keys.json), once.
    void readKeptKeys();
    [[nodiscard]] bool passes(const Entry& entry, const QStringList& words) const;
    [[nodiscard]] QString speech(const Entry& entry) const;

    QPointer<RigLibraryModel> library_;
    std::shared_ptr<const audio::CostStore> store_;
    double rate_ = 48000.0;
    QString searchText_;
    QString style_;
    QString gain_;
    QString cost_;
    bool favouritesOnly_ = false;
    bool recentOnly_ = false;
    std::vector<Entry> all_;
    std::vector<std::size_t> shown_;
    // The keys of the files' rigs, by file, size and date.
    QHash<QString, RigFileKeys> fileKeys_;
    bool keysRead_ = false;
    // The folder the keys were read from.
    QString keysFolder_;
    // The files the worker in flight opens, so that a rebuild meanwhile does not ask again.
    QStringList inFlight_;
    QString inFlightFolder_;
    int filesCosted_ = 0;
    JobLane<Costed> lane_;
};

} // namespace ghostnote::app
